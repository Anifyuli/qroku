#include "publish.h"
#include "connection.h"
#include "markdown.h"
#include <QBuffer>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QImageReader>
#include <QMimeDatabase>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QSqlRecord>
#include <QTextCursor>
#include <QTextList>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>
#include <QTimeZone>
#include <QUrl>

namespace Joplin {
namespace {
// A name every file system takes, Windows' and Android's too.
QString fileName(QString title)
{
    static const QRegularExpression bad(R"re([\x00-\x1f\x7f<>:"/\\|?*]+)re"), ends("\\A[. ]+|[. ]+\\z"), device("\\A(con|prn|aux|nul|com\\d|lpt\\d)\\z", QRegularExpression::CaseInsensitiveOption);
    title = title.simplified().replace(bad, "_").remove(ends);
    while (title.toUtf8().size() > 180) title.chop(title.back().isLowSurrogate() ? 2 : 1); // 255 bytes, less an ending
    title.remove(ends);
    if (device.match(title).hasMatch()) title += '_';
    return title.isEmpty() ? "Untitled" : title;
}
QString encoded(const QString &path) { return QString::fromLatin1(QUrl::toPercentEncoding(path, "/")); }

class Publisher : Connection {
public:
    Publisher(const QString &database, const QString &resourceDir) : Connection(database), m_files(resourceDir)
    {
        if (!m_db.transaction()) throw Failure{m_db.lastError().text()}; // one state of the notes throughout
        for (auto q = exec("SELECT id, title, file_extension, mime FROM resources"); q.next();) {
            const QString id = q.value(0).toString(), ext = q.value(2).toString();
            m_resources.insert(id, {id, q.value(1).toString(), q.value(3).toString(), m_files.filePath(ext.isEmpty() ? id : id + '.' + ext), {}});
        }
    }

    ExportResult all(const QString &target, Format format)
    {
        if (!QFileInfo(target).isDir()) throw Failure{"not a folder: " + target};
        const QString day = "Qroku " + QDate::currentDate().toString(Qt::ISODate);
        QString name = day;
        for (int n = 2; !QDir(target).mkdir(name); ++n) {
            if (!QFileInfo::exists(target + '/' + name) || n > 999) throw Failure{"cannot write to " + target};
            name = day + " (" + QString::number(n) + ')';
        }
        m_root = QDir(target + '/' + name);
        const QString ext = format == Format::Html ? ".html" : format == Format::Pdf ? ".pdf" : ".md";

        for (auto q = exec("SELECT id, title, parent_id FROM folders WHERE deleted_time = 0 ORDER BY title, id"); q.next();)
            m_folders.insert(q.value(0).toString(), {q.value(1).toString(), q.value(2).toString(), {}});
        m_result.folders = int(m_folders.size());
        const auto ids = m_folders.keys();
        for (const QString &id : ids) if (!m_root.mkpath("./" + folder(id))) throw Failure{"cannot create " + folder(id)};

        // All names first: notes link to one another.
        QStringList order;
        for (auto q = exec("SELECT id, title, parent_id, substr(body, 1, 400) FROM notes WHERE deleted_time = 0 ORDER BY title, id"); q.next();) {
            const QString dir = folder(q.value(2).toString()), title = q.value(1).toString().trimmed();
            m_notes.insert(q.value(0).toString(), unique(dir, fileName(title.isEmpty() ? Markdown::firstLine(q.value(3).toString()) : title), ext));
            order << q.value(0).toString();
        }
        for (const QString &id : std::as_const(order)) {
            const QString path = m_notes[id];
            m_up = QString("../").repeated(path.count('/'));
            note(id, m_root.filePath(path), format, false);
        }
        m_result.where = m_root.path();
        return m_result;
    }

    ExportResult one(const QString &id, const QString &target, Format format)
    {
        note(id, target, format, true);
        return m_result;
    }

private:
    struct Attachment { QString id, title, mime, file, copy; };
    struct Dir { QString title, parent, path; };

    // dir is "" or ends with a slash.
    QString unique(const QString &dir, const QString &name, const QString &ext)
    {
        for (int n = 1;; ++n) {
            const QString path = dir + name + (n > 1 ? " (" + QString::number(n) + ')' : QString()) + ext;
            if (!m_taken.contains(path.toLower())) { m_taken.insert(path.toLower()); return path; }
        }
    }
    QString folder(const QString &id, int depth = 0)
    {
        const auto it = m_folders.find(id);
        if (it == m_folders.end() || depth > 50) return {}; // of a notebook that is gone, or a loop
        if (it->path.isEmpty()) {
            const QString path = unique(folder(it->parent, depth + 1), fileName(it->title), "") + '/';
            m_folders[id].path = path;
        }
        return m_folders[id].path;
    }

    // An attachment's place next to the notes, copied there when first asked for.
    QString copyOf(const QString &id)
    {
        Attachment &a = m_resources[id];
        if (!a.copy.isEmpty()) return a.copy;
        QFile in(a.file);
        if (!in.exists()) { if (!m_missing.contains(id)) { m_missing << id; ++m_result.missing; } return {}; }
        if (!m_root.mkpath("_resources")) throw Failure{"cannot write to " + m_root.path()};
        const QString suffix = QFileInfo(a.file).suffix(), title = QFileInfo(a.title).suffix().toLower() == suffix ? QFileInfo(a.title).completeBaseName() : a.title;
        const QString to = unique("_resources/", fileName(title.isEmpty() ? id : title), suffix.isEmpty() ? QString() : '.' + suffix);
        if (!in.copy(m_root.filePath(to))) throw Failure{in.errorString()};
        ++m_result.resources;
        return a.copy = to;
    }

    // ":/id" as something the reader's program can follow.
    QString relink(const QString &body, bool alone)
    {
        static const QRegularExpression link(R"re((!?)\[((?:[^\[\]\\]|\\.)*)\]\(:/([0-9a-fA-F]{32})(#[^\s)]*)?((?:\s+(?:"[^"\n]*"|'[^'\n]*'))?)\)|(src|href)\s*=\s*(["']?):/([0-9a-fA-F]{32})(?=["'\s>]))re");
        QStringList lines = body.split('\n');
        Markdown::Fence fence;
        for (QString &line : lines) {
            if (fence.inside(line)) continue;
            QString out;
            qsizetype at = 0;
            for (auto it = link.globalMatch(line); it.hasNext();) {
                const auto m = it.next();
                const bool html = !m.captured(6).isEmpty();
                const QString id = (html ? m.captured(8) : m.captured(3)).toLower();
                QString to;
                if (alone) to = !m.captured(1).isEmpty() || m.captured(6) == "src" ? ":/" + id : QString();
                else if (m_notes.contains(id)) to = m_up + encoded(m_notes[id]);
                else if (m_resources.contains(id)) if (const QString copy = copyOf(id); !copy.isEmpty()) to = m_up + encoded(copy);
                out += line.mid(at, m.capturedStart() - at);
                if (html) out += to.isEmpty() ? m.captured() : m.captured(6) + '=' + (m.captured(7).isEmpty() ? to : m.captured(7) + to);
                else out += to.isEmpty() ? m.captured(2) : m.captured(1) + '[' + m.captured(2) + "](" + to + m.captured(5) + ')'; // no target: just its name
                at = m.capturedEnd();
            }
            line = out + line.mid(at);
        }
        return lines.join('\n');
    }

    static void write(const QString &path, const QByteArray &data)
    {
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(data) != data.size() || !out.flush()) throw Failure{out.errorString()};
    }

    void note(const QString &id, const QString &path, Format format, bool alone)
    {
        auto q = exec("SELECT * FROM notes WHERE id = ?", {id});
        if (!q.next()) throw Failure{"the note is gone"};
        const Item item = fromRow(Note, q.record());
        q.finish();
        const QString body = item.body, name = item.title.trimmed(), title = name.isEmpty() ? Markdown::firstLine(body) : name;
        ++m_result.notes;
        if (format == Format::Markdown || format == Format::FrontMatter) {
            const QString text = relink(body, false);
            write(path, (format == Format::FrontMatter ? frontMatter(item) + text : text).toUtf8());
            return;
        }
        // In a PDF pictures are drawn, so they keep pointing at the attachment.
        const bool own = alone || format == Format::Pdf;
        QTextDocument doc;
        QFont font("Roboto");
        font.setPointSizeF(10.5);
        doc.setDefaultFont(font);
        static const QRegularExpression box("\\[(\\x{2610}\\x{FE0E}|\\x{2611}\\x{FE0E})\\]\\(qroku-check:\\d+\\)");
        doc.setMarkdown(Markdown::preview(relink(body, own)).replace(box, "\\1"));
        if (!name.isEmpty()) heading(doc, name);
        if (format == Format::Html) { write(path, html(doc, title, alone).toUtf8()); return; }

        dress(doc);
        QBuffer out;
        out.open(QIODevice::WriteOnly);
        {
            QPdfWriter pdf(&out);
            pdf.setTitle(title);
            pdf.setCreator("Qroku Calmnote");
            pdf.setResolution(300);
            pdf.setPageSize(QPageSize(QPageSize::A4));
            pdf.setPageMargins(QMarginsF(0, 0, 0, 0)); // print() has margins of its own, 2 cm, and numbers the pages
            QTemporaryDir turned;
            pictures(doc, turned);
            doc.print(&pdf);
        }
        write(path, out.data());
    }

    static void heading(QTextDocument &doc, const QString &title)
    {
        QTextCursor c(&doc);
        const QTextBlockFormat was = doc.begin().blockFormat();
        const QTextCharFormat wasChar = doc.begin().charFormat();
        QTextList *list = doc.begin().textList();
        QTextBlockFormat h;
        h.setHeadingLevel(1);
        h.setBottomMargin(10);
        QTextCharFormat big;
        big.setFontWeight(QFont::Bold);
        big.setProperty(QTextFormat::FontSizeAdjustment, 3);
        c.insertBlock(was, wasChar); // what came first moves down a line, list and all
        QTextCursor top(doc.begin());
        if (list) list->remove(doc.begin());
        top.setBlockFormat(h);
        top.insertText(title, big);
    }

    // For paper: lines around tables, a grey ground and fixed width for code.
    static void dress(QTextDocument &doc)
    {
        const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        for (QTextBlock b = doc.begin(); b.isValid(); b = b.next()) {
            QTextCursor c(b);
            QTextBlockFormat f;
            const bool code = b.blockFormat().hasProperty(QTextFormat::BlockCodeFence) || b.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage);
            if (code) { f.setBackground(QColor("#f2f2f2")); f.setNonBreakableLines(false); f.setLeftMargin(6); f.setRightMargin(6); }
            if (b.blockFormat().headingLevel() > 0) f.setTopMargin(b == doc.begin() ? 0 : 12);
            c.mergeBlockFormat(f);
            for (auto it = b.begin(); !it.atEnd(); ++it) {
                const QTextFragment part = it.fragment();
                if (!part.charFormat().fontFixedPitch()) continue;
                QTextCursor p(&doc);
                p.setPosition(part.position());
                p.setPosition(part.position() + part.length(), QTextCursor::KeepAnchor);
                QTextCharFormat mono;
                mono.setFontFamilies(fixed.families());
                if (!code) mono.setBackground(QColor("#f2f2f2"));
                p.mergeCharFormat(mono);
                if (part.length() >= b.length() - 1) break; // the iterator is stale once fragments change
            }
        }
        tables(doc.rootFrame());
    }
    static void tables(QTextFrame *frame)
    {
        const auto children = frame->childFrames();
        for (QTextFrame *child : children) {
            if (auto *table = qobject_cast<QTextTable *>(child)) {
                QTextTableFormat f = table->format();
                f.setBorder(1);
                f.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                f.setBorderBrush(QColor("#999999"));
                f.setBorderCollapse(true);
                f.setCellSpacing(0);
                f.setCellPadding(4);
                f.setTopMargin(6);
                f.setBottomMargin(6);
                table->setFormat(f);
                for (int c = 0; c < table->columns(); ++c) {
                    QTextTableCell cell = table->cellAt(0, c);
                    QTextCharFormat head = cell.format();
                    head.setBackground(QColor("#f2f2f2"));
                    cell.setFormat(head);
                }
            }
            tables(child);
        }
    }

    // Gives the document its pictures, no wider than the page.
    void pictures(QTextDocument &doc, const QTemporaryDir &turned)
    {
        constexpr qreal width = 624, height = 900; // an A4 page less its margins, at the 96 dpi a document counts in
        struct Place { int at; QTextImageFormat format; };
        QList<Place> places;
        for (QTextBlock b = doc.begin(); b.isValid(); b = b.next())
            for (auto it = b.begin(); !it.atEnd(); ++it)
                if (const auto f = it.fragment().charFormat(); f.isImageFormat())
                    for (int i = 0; i < it.fragment().length(); ++i) places << Place{it.fragment().position() + i, f.toImageFormat()};
        for (const Place &p : std::as_const(places)) {
            const auto a = m_resources.constFind(p.format.name().mid(2).toLower());
            QImage image;
            QString file;
            if (p.format.name().startsWith(":/") && a != m_resources.cend()) {
                QImageReader in(a->file);
                in.setAutoTransform(true);
                image = in.read();
                file = a->file;
                if (in.transformation() != QImageIOHandler::TransformationNone) { // a phone's photo, lying on its side
                    file = turned.filePath(a->id + ".png");
                    if (!image.save(file)) image = {};
                }
            }
            QTextCursor c(&doc);
            c.setPosition(p.at);
            c.setPosition(p.at + 1, QTextCursor::KeepAnchor);
            if (image.isNull()) { // from the web, or gone: its name says at least that it was there
                if (a != m_resources.cend() && !QFile::exists(a->file)) ++m_result.missing;
                c.insertText('[' + (a != m_resources.cend() ? a->title : p.format.name()) + ']', QTextCharFormat());
                continue;
            }
            QSizeF size = image.size();
            if (p.format.width() > 0) size *= p.format.width() / size.width();
            if (size.width() > width || size.height() > height) size.scale(width, height, Qt::KeepAspectRatio);
            QTextImageFormat f = p.format;
            f.setName(QUrl::fromLocalFile(file).toString()); // print() works on a copy, which has no resources but files
            f.setWidth(size.width());
            f.setHeight(size.height());
            c.setCharFormat(f);
        }
    }

    QString html(const QTextDocument &doc, const QString &title, bool alone)
    {
        QString text = doc.toHtml();
        const qsizetype from = text.indexOf("<body");
        text = text.mid(text.indexOf('>', from) + 1);
        text.truncate(text.lastIndexOf("</body>"));
        // Qt writes its layout into every tag; keep only what carries meaning.
        static const QRegularExpression style(" style=\"([^\"]*)\""), keep("(?:font-weight|font-style|text-decoration|vertical-align|white-space|background-color):[^;]*;?|margin-left:(?!0px)[^;]*;?");
        QString out;
        qsizetype at = 0;
        for (auto it = style.globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            QStringList kept;
            for (auto k = keep.globalMatch(m.captured(1)); k.hasNext();) kept << k.next().captured().trimmed();
            if (m.captured(1).contains("monospace")) kept << "font-family:monospace;";
            out += text.mid(at, m.capturedStart() - at);
            if (!kept.isEmpty()) out += " style=\"" + kept.join(' ') + '"';
            at = m.capturedEnd();
        }
        out += text.mid(at);
        if (alone) {
            static const QRegularExpression src("src=\":/([0-9a-fA-F]{32})\"");
            QString whole;
            at = 0;
            for (auto it = src.globalMatch(out); it.hasNext();) {
                const auto m = it.next();
                whole += out.mid(at, m.capturedStart() - at);
                at = m.capturedEnd();
                const auto a = m_resources.constFind(m.captured(1).toLower());
                QFile f(a == m_resources.cend() ? QString() : a->file);
                if (f.fileName().isEmpty() || !f.open(QIODevice::ReadOnly)) { ++m_result.missing; whole += "src=\"\""; continue; }
                whole += "src=\"data:" + QMimeDatabase().mimeTypeForFile(a->file).name() + ";base64," + QString::fromLatin1(f.readAll().toBase64()) + '"';
            }
            out = whole + out.mid(at);
        }
        return "<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>" + title.toHtmlEscaped()
             + "</title>\n<style>\nbody { font: 16px/1.6 Roboto, system-ui, sans-serif; max-width: 48rem; margin: 2rem auto; padding: 0 1rem; color: #1d1b20; background: #fff; }\n"
               "p { margin: 0 0 .8em; } img { max-width: 100%; height: auto; } pre, code { background: #f2f2f2; } pre { margin: 0; padding: 0 .6em; white-space: pre-wrap; }\n"
               "table { border-collapse: collapse; margin: 0 0 .8em; } td, th { border: 1px solid #999; padding: .3em .6em; } td p, th p, li p { margin: 0; }\n"
               "</style>\n</head>\n<body>"
             + out + "</body>\n</html>\n";
    }

    QString frontMatter(const Item &item)
    {
        const auto quoted = [](const QString &v) {
            static const QRegularExpression safe("\\A[\\p{L}\\p{N}][\\p{L}\\p{N} ()/._+-]*\\z"), other("\\A([\\d. ]+|true|false|yes|no|null|on|off)\\z", QRegularExpression::CaseInsensitiveOption);
            return safe.match(v).hasMatch() && !v.endsWith(' ') && !other.match(v).hasMatch() ? v : '"' + QString(v).replace('\\', "\\\\").replace('"', "\\\"") + '"';
        };
        const auto when = [](qint64 ms) { return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC).toString("yyyy-MM-dd HH:mm:ss'Z'"); };
        QStringList l{"---", "title: " + quoted(item.title.simplified()), "updated: " + when(item.time("user_updated_time")), "created: " + when(item.time("user_created_time"))};
        if (const QString v = item.props.value("source_url"); !v.isEmpty()) l << "source: " + quoted(v);
        if (const QString v = item.props.value("author"); !v.isEmpty()) l << "author: " + quoted(v);
        if (item.props.value("latitude").toDouble() != 0 || item.props.value("longitude").toDouble() != 0)
            for (const char *key : {"latitude", "longitude", "altitude"}) l << QString(key) + ": " + item.props.value(key, "0");
        if (item.props.value("is_todo").toInt()) {
            l << QString("completed?: ") + (item.props.value("todo_completed").toLongLong() ? "yes" : "no");
            if (const qint64 due = item.props.value("todo_due").toLongLong()) l << "due: " + when(due);
        }
        QStringList tags;
        for (auto q = exec("SELECT t.title FROM tags t JOIN note_tags nt ON nt.tag_id = t.id WHERE nt.note_id = ? ORDER BY t.title", {item.props["id"]}); q.next();) tags << "  - " + quoted(q.value(0).toString());
        if (!tags.isEmpty()) l << "tags:" << tags;
        return l.join('\n') + "\n---\n\n";
    }

    QDir m_files, m_root;
    QString m_up;
    QHash<QString, Attachment> m_resources;
    QHash<QString, Dir> m_folders;
    QHash<QString, QString> m_notes; // id → path below m_root
    QSet<QString> m_taken, m_missing;
    ExportResult m_result;
};

template <typename Work> ExportResult guarded(const Work &work)
{
    try {
        return work();
    } catch (const Failure &f) {
        ExportResult r;
        r.error = f.message;
        return r;
    }
}
}

ExportResult exportNotes(const QString &target, Format format, const QString &database, const QString &resourceDir)
{
    if (format == Format::Jex) return exportJex(target, database, resourceDir);
    if (format == Format::Raw) return exportRaw(target, database, resourceDir);
    return guarded([&] { return Publisher(database, resourceDir).all(target, format); });
}

ExportResult exportNote(const QString &id, const QString &target, Format format, const QString &database, const QString &resourceDir)
{
    return guarded([&] { return Publisher(database, resourceDir).one(id, target, format); });
}
}

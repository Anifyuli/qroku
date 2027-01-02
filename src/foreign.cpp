#include "foreign.h"
#include "connection.h"
#include "markdown.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QStringDecoder>
#include <QTimeZone>
#include <QUrl>
#include <QUuid>
#include <QXmlStreamReader>

namespace Joplin {
namespace {
QString newId() { return QUuid::createUuid().toString(QUuid::Id128); }
QString iso(const QDateTime &t) { return t.toUTC().toString(Qt::ISODateWithMs); }

QString decode(const QByteArray &data)
{
    const auto bom = QStringConverter::encodingForData(data); // only by its byte order mark
    QStringDecoder in(bom.value_or(QStringConverter::Utf8));
    QString text = in(data);
    if (in.hasError()) text = QString::fromLatin1(data);
    return text.replace("\r\n", "\n").replace('\r', '\n');
}

// ------------------------------------------------------------------ HTML

QString entity(const QString &name)
{
    if (name.startsWith('#')) {
        bool ok = false;
        const uint code = name.size() > 1 && name[1].toLower() == 'x' ? name.mid(2).toUInt(&ok, 16) : name.mid(1).toUInt(&ok);
        return ok && code && code <= 0x10ffff ? QString::fromUcs4(reinterpret_cast<const char32_t *>(&code), 1) : QString();
    }
    // ponytail: the usual ones; a rare name stays as it was written.
    static const QHash<QString, QString> names{
        {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "}, {"ndash", "–"}, {"mdash", "—"}, {"hellip", "…"},
        {"lsquo", "‘"}, {"rsquo", "’"}, {"ldquo", "“"}, {"rdquo", "”"}, {"laquo", "«"}, {"raquo", "»"}, {"bull", "•"}, {"middot", "·"},
        {"copy", "©"}, {"reg", "®"}, {"trade", "™"}, {"deg", "°"}, {"plusmn", "±"}, {"times", "×"}, {"divide", "÷"}, {"euro", "€"}, {"pound", "£"},
        {"yen", "¥"}, {"cent", "¢"}, {"sect", "§"}, {"para", "¶"}, {"rarr", "→"}, {"larr", "←"}, {"uarr", "↑"}, {"darr", "↓"}, {"frac12", "½"},
        {"frac14", "¼"}, {"eacute", "é"}, {"egrave", "è"}, {"agrave", "à"}, {"aacute", "á"}, {"iacute", "í"}, {"oacute", "ó"}, {"uacute", "ú"},
        {"ntilde", "ñ"}, {"ccedil", "ç"}, {"auml", "ä"}, {"ouml", "ö"}, {"uuml", "ü"}, {"Auml", "Ä"}, {"Ouml", "Ö"}, {"Uuml", "Ü"}, {"szlig", "ß"}, {"shy", ""}, {"zwnj", ""}, {"zwj", ""}};
    const auto it = names.find(name);
    return it == names.end() ? '&' + name + ';' : it->isNull() ? QString("") : *it;
}
QString unescape(const QString &text)
{
    static const QRegularExpression re("&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|[A-Za-z][A-Za-z0-9]{1,30});");
    QString out;
    qsizetype at = 0;
    for (auto it = re.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        out += text.mid(at, m.capturedStart() - at) + entity(m.captured(1));
        at = m.capturedEnd();
    }
    return out + text.mid(at);
}

class Html {
public:
    Html(const Media &media, const QUrl &base = {}) : m_media(media), m_base(base) {}
    QString run(QString html, QString *title)
    {
        // Qt checks the whole text anew for every match, which takes minutes for a long page. Once is enough.
        if (!html.isValidUtf16()) html = QString::fromUtf8(html.toUtf8());
        static const QRegularExpression token(R"re(<!--.*?(?:-->|\z)|<!\[CDATA\[(.*?)\]\]>|<[!?][^>]*>|<(/?)([A-Za-z][A-Za-z0-9:-]*)((?:[^>"']|"[^"]*"|'[^']*')*)>)re", QRegularExpression::DotMatchesEverythingOption);
        static const QRegularExpression link("<a\\s", QRegularExpression::CaseInsensitiveOption);
        qsizetype links = 0;
        for (auto it = link.globalMatch(html, 0, QRegularExpression::NormalMatch, QRegularExpression::DontCheckSubjectStringMatchOption); it.hasNext(); it.next()) ++links;
        m_closed = html.count("</a>", Qt::CaseInsensitive) >= links;
        qsizetype at = 0;
        for (auto it = token.globalMatch(html, 0, QRegularExpression::NormalMatch, QRegularExpression::DontCheckSubjectStringMatchOption); it.hasNext();) {
            const auto m = it.next();
            text(unescape(html.mid(at, m.capturedStart() - at)));
            at = m.capturedEnd();
            if (m.hasCaptured(1)) text(m.captured(1));
            const QString tag = m.captured(3).toLower();
            if (tag.isEmpty()) continue;
            if (!m.captured(2).isEmpty()) close(tag);
            else {
                open(tag, attributes(m.captured(4)));
                static const QSet<QString> empty{"br", "hr", "img", "en-media", "en-todo", "input", "meta", "link"};
                if (m.captured(4).endsWith('/') && !empty.contains(tag)) close(tag);
            }
        }
        text(unescape(html.mid(at)));
        flush();
        if (title) *title = m_title.simplified();
        return m_out.join("\n");
    }

private:
    static QHash<QString, QString> attributes(const QString &text)
    {
        static const QRegularExpression re(R"re(([^\s=/"']+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s"'>]+)))?)re");
        QHash<QString, QString> out;
        for (auto it = re.globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            out.insert(m.captured(1).toLower(), unescape(m.captured(2) + m.captured(3) + m.captured(4)));
        }
        return out;
    }
    static QString heading(const QString &tag) { return tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6' ? QString(tag[1].digitValue(), '#') + ' ' : QString(); }
    static bool block(const QString &tag)
    {
        static const QSet<QString> tags{"p", "div", "ul", "ol", "li", "blockquote", "section", "article", "header", "footer", "main", "figure", "figcaption", "dl", "dt", "dd", "address", "form", "table", "tr", "en-note", "body"};
        return tags.contains(tag) || !heading(tag).isEmpty();
    }

    void text(QString t)
    {
        if (m_inTitle) { m_title += t; return; }
        if (m_hidden || t.isEmpty()) return;
        if (m_pre) { m_line += t; return; }
        static const QRegularExpression space("[ \\t\\n\\r\\f]+");
        t.replace(space, " ");
        if (t.startsWith(' ') && (m_line.isEmpty() || m_line.endsWith(' ') || m_line.endsWith('\n'))) t.remove(0, 1);
        if (t.isEmpty()) return;
        if (!m_code) {
            static const QRegularExpression special(R"re(([\\`*\[\]<]|(?<![A-Za-z0-9])_|_(?![A-Za-z0-9])))re");
            t.replace(special, "\\\\1");
            static const QRegularExpression start(R"re(\A(#{1,6} |[-+] |>|~~~|---))re"), number(R"re(\A(\d{1,9})([.)] ))re");
            if (m_line.isEmpty()) t.replace(start, "\\\\1").replace(number, "\\1\\\\2");
        }
        if (m_row) t.replace('|', "\\|");
        m_line += t;
    }

    void space() { if (!m_line.isEmpty() && !m_line.endsWith(' ')) m_line += ' '; }
    void trim() { while (m_line.endsWith(' ')) m_line.chop(1); }

    // Ends the line being built. A gap is a blank line before the next one.
    void flush(bool gap = false)
    {
        QString line = m_line;
        m_line.clear();
        if (!m_pre) while (line.endsWith(' ') || line.endsWith('\n')) line.chop(1);
        if (line.isEmpty() || line == m_heading) { m_gap |= gap; return; }
        QString first, rest;
        for (int i = 0; i < m_quote; ++i) rest += "> ";
        first = rest;
        if (!m_lists.isEmpty()) {
            QString indent;
            for (qsizetype i = 0; i + 1 < m_lists.size(); ++i) indent += QString(m_lists[i].width, ' ');
            first += indent + (m_bullet.isEmpty() ? QString(m_lists.last().width, ' ') : m_bullet);
            rest += indent + QString(m_lists.last().width, ' ');
        }
        const bool item = !m_bullet.isEmpty();
        if (!m_out.isEmpty() && ((m_gap && !(item && m_wasItem)) || (item != m_wasItem && m_lists.isEmpty()))) m_out << QString("> ").repeated(m_quote).trimmed();
        m_out << first + m_heading + line.replace('\n', '\n' + rest);
        m_wasItem = item || !m_lists.isEmpty();
        m_bullet.clear();
        m_gap = gap;
    }

    void open(const QString &tag, const QHash<QString, QString> &a)
    {
        if (tag == "title") { m_inTitle = true; return; }
        if (tag == "script" || tag == "style" || tag == "head" || tag == "template" || tag == "noscript" || tag == "svg") { ++m_hidden; return; }
        if (m_hidden) return;
        if (tag == "td" || tag == "th") {
            if (!m_row) flush(true); // see below
            else if (++m_cells > 1) { trim(); m_line += " | "; }
            return;
        }
        // A row is one line in Markdown. Code and tables do not fit in there, so such a row becomes paragraphs.
        if (m_row && (tag == "pre" || tag == "table")) { m_row = false; if (m_line.endsWith(" | ")) m_line.chop(3); flush(true); }
        if (linked() && (tag == "br" || block(tag))) { if (!m_line.isEmpty() && !m_line.endsWith(' ') && !m_line.endsWith('[')) m_line += ' '; return; }
        if (m_row && (tag == "br" || tag == "hr" || block(tag)) && tag != "tr") { space(); return; }
        if (block(tag)) flush(tag != "li" && tag != "div");
        if (tag == "table") { m_rows = 0; m_gap = true; }
        else if (tag == "tr") { m_row = true; m_cells = 0; }
        else if (tag == "ul" || tag == "ol") {
            static const QRegularExpression todo("--en-todo\\s*:\\s*true");
            m_lists << List{tag == "ol", qMax(1, a.value("start", "1").toInt()), 2, a.value("style").contains(todo)};
        } else if (tag == "li" && !m_lists.isEmpty()) {
            List &l = m_lists.last();
            m_bullet = l.ordered ? QString::number(l.next++) + ". " : "- ";
            l.width = int(m_bullet.size());
            static const QRegularExpression checked("--en-checked\\s*:\\s*true");
            if (l.todo) m_bullet += a.value("style").contains(checked) ? "[x] " : "[ ] ";
        }
        else if (tag == "blockquote") ++m_quote;
        else if (!heading(tag).isEmpty()) m_heading = heading(tag);
        else if (tag == "pre") { flush(true); m_pre = true; }
        else if (tag == "br") { if (m_pre) m_line += '\n'; else if (m_heading.isEmpty()) { while (m_line.endsWith(' ')) m_line.chop(1); if (!m_line.isEmpty()) m_line += "  \n"; } else m_line += ' '; }
        else if (tag == "hr") { flush(true); m_line = "---"; flush(true); }
        else if (tag == "code" || tag == "tt" || tag == "kbd") { if (!m_pre && !m_code++) m_line += '`'; }
        else if (tag == "b" || tag == "strong") mark("**", true);
        else if (tag == "i" || tag == "em") mark("*", true);
        else if (tag == "s" || tag == "del" || tag == "strike") mark("~~", true);
        else if (tag == "a") {
            const QString href = m_base.isValid() && !a.value("href").isEmpty() && QUrl(a["href"]).isRelative() ? m_base.resolved(QUrl(a["href"])).toString(QUrl::FullyEncoded) : a.value("href");
            m_links << (href.startsWith("javascript:", Qt::CaseInsensitive) ? QString() : href);
            m_linkAt << m_line.size();
            if (!m_links.last().isEmpty()) m_line += '[';
        }
        else if (tag == "en-todo" || (tag == "input" && a.value("type").toLower() == "checkbox")) {
            const bool done = a.contains("checked") && a.value("checked") != "false";
            if (m_bullet.isEmpty() && m_line.isEmpty()) m_line += "- ";
            m_line += done ? "[x] " : "[ ] ";
        }
        else if (tag == "en-media" || tag == "img") {
            if (const QString made = m_media ? m_media(tag, a) : QString(); !made.isEmpty()) m_line += made;
            else if (tag == "img" && !a.value("src").isEmpty() && !a.value("src").startsWith("data:")) m_line += "![" + a.value("alt") + "](" + target(a.value("src")) + ')';
        }
    }

    void close(const QString &tag)
    {
        if (tag == "title") { m_inTitle = false; return; }
        if (tag == "script" || tag == "style" || tag == "head" || tag == "template" || tag == "noscript" || tag == "svg") { m_hidden = qMax(0, m_hidden - 1); return; }
        if (m_hidden || tag == "td" || tag == "th") return;
        if (tag == "tr") {
            if (!m_row) { flush(true); return; }
            m_row = false;
            trim();
            if (m_cells) { m_line = "| " + m_line + " |"; m_gap = m_gap && m_rows == 0; flush(); if (m_rows++ == 0) { m_line = '|' + QString(" --- |").repeated(m_cells); flush(); } }
            return;
        }
        if (m_row && block(tag)) space();
        if ((m_row || linked()) && block(tag)) return;
        if (tag == "pre" && m_pre) {
            QString code = m_line;
            while (code.endsWith('\n')) code.chop(1);
            if (code.startsWith('\n')) code.remove(0, 1);
            QString fence = "```";
            while (code.contains(fence)) fence += '`';
            m_line = fence + '\n' + code + '\n' + fence;
            flush(true);
            m_pre = false;
        }
        else if (tag == "code" || tag == "tt" || tag == "kbd") { if (!m_pre && m_code && !--m_code) m_line += '`'; }
        else if (tag == "b" || tag == "strong") mark("**", false);
        else if (tag == "i" || tag == "em") mark("*", false);
        else if (tag == "s" || tag == "del" || tag == "strike") mark("~~", false);
        else if (tag == "a" && !m_links.isEmpty()) {
            const QString href = m_links.takeLast();
            if (const qsizetype at = m_linkAt.takeLast(); !href.isEmpty() && at < m_line.size() && m_line[at] == '[') { // "a<a> b </a>c": the spaces belong around it
                const QString inner = m_line.mid(at + 1);
                if (!inner.trimmed().isEmpty() && inner.trimmed() != inner) {
                    m_line.truncate(at);
                    if (inner[0].isSpace() && at && !m_line.endsWith(' ')) m_line += ' ';
                    m_line += '[' + inner.trimmed() + "](" + target(href) + ')' + (inner.back().isSpace() ? " " : "");
                    return;
                }
            }
            if (!href.isEmpty()) { if (m_line.endsWith('[')) m_line.chop(1); else m_line += "](" + target(href) + ')'; }
        }
        else if (block(tag)) {
            flush(tag != "li" && tag != "div");
            if ((tag == "ul" || tag == "ol") && !m_lists.isEmpty()) { m_lists.removeLast(); m_bullet.clear(); }
            if (tag == "li") m_bullet.clear();
            if (tag == "blockquote") m_quote = qMax(0, m_quote - 1);
            if (!heading(tag).isEmpty()) m_heading.clear();
        }
    }

    static QString target(QString url) { return url.replace(' ', "%20").replace('(', "%28").replace(')', "%29").replace('|', "%7C"); }

    // Emphasis must hug its words: "<b>bold </b>" becomes "**bold** ".
    void mark(const QString &sign, bool begin)
    {
        if (m_pre || m_code) return;
        if (begin) { m_marks << sign; m_line += sign; return; }
        if (!m_marks.removeOne(sign)) return;
        if (m_line.endsWith(sign)) { m_line.chop(sign.size()); return; }
        qsizetype end = m_line.size();
        while (end > 0 && m_line[end - 1].isSpace()) --end;
        m_line.insert(end, sign);
    }

    struct List { bool ordered; int next, width; bool todo; };
    // Within a link that ends: what would be paragraphs of its own stays one line.
    bool linked() const { return m_closed && !m_links.isEmpty() && !m_links.last().isEmpty(); }
    Media m_media;
    QUrl m_base;
    bool m_closed = false;
    QStringList m_out, m_links, m_marks;
    QList<List> m_lists;
    QList<qsizetype> m_linkAt; // where in m_line each of m_links begins
    QString m_line, m_bullet, m_heading, m_title;
    int m_quote = 0, m_hidden = 0, m_code = 0, m_cells = 0, m_rows = 0;
    bool m_pre = false, m_gap = false, m_row = false, m_wasItem = false, m_inTitle = false;
};

// ------------------------------------------------------------------ files

class Reader {
public:
    Reader(const std::function<QString(const QString &, QIODevice &)> &stage) : m_stage(stage) {}

    Foreign run(const QString &path)
    {
        const QFileInfo info(path);
        m_isFolder = info.isDir();
        if (m_isFolder) {
            m_root = info.canonicalFilePath();
            QStringList files = filesBelow();
            files.removeIf([](const QString &f) { return kind(f) == None; });
            files.sort();
            for (const QString &f : std::as_const(files)) if (kind(f) != Enex) m_notes.insert(f, newId());
            for (const QString &f : std::as_const(files)) read(f, kind(f));
        } else {
            m_root = info.canonicalPath(); // empty for Android's content://…
            Kind k = kind(info.fileName());
            if (k == None || path.startsWith("content:")) {
                QFile f(path);
                if (!f.open(QIODevice::ReadOnly)) throw Failure{f.errorString()};
                const QByteArray head = f.peek(2048).toLower();
                if (head.contains("<en-export")) k = Enex;
                else if (head.contains("<!doctype html") || head.contains("<html")) k = Html_;
            }
            if (k == None) throw Failure{"not a kind of file that can be imported"};
            m_notes.insert(info.canonicalFilePath(), newId());
            read(path, k);
        }
        return m_result;
    }

private:
    enum Kind { None, Text, Mark, Html_, Enex };
    static Kind kind(const QString &name)
    {
        const QString ext = name.section('/', -1).section('.', 1).section('.', -1).toLower();
        return ext == "md" || ext == "markdown" || ext == "mdown" || ext == "mkd" ? Mark : ext == "txt" ? Text
             : ext == "html" || ext == "htm" ? Html_ : ext == "enex" ? Enex : None;
    }

    // Neither hidden ones nor links to folders. Windows and macOS do not hide .obsidian or .trash by their name.
    QStringList filesBelow() const
    {
        QStringList out;
        QDirIterator it(m_root, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
        while (it.hasNext()) if (const QString f = it.next(); !f.mid(m_root.size()).contains("/.")) out << f;
        return out;
    }

    QString add(int type, const QString &title, QHash<QString, QString> props, const QString &body = {}, const QString &id = newId())
    {
        const QString now = iso(QDateTime::currentDateTimeUtc());
        props["id"] = id;
        for (const char *key : {"created_time", "updated_time"}) if (props.value(key).isEmpty()) props[key] = now;
        m_result.items << Item{type, title, body, props};
        return id;
    }
    void tag(const QString &note, const QString &title)
    {
        const QString name = title.trimmed();
        if (name.isEmpty()) return;
        QString &id = m_tags[name.toLower()];
        if (id.isEmpty()) id = add(Tag, name, {});
        add(NoteTag, {}, {{"note_id", note}, {"tag_id", id}});
    }
    // The notebook for a folder, and those above it.
    QString folder(const QString &dir)
    {
        QString &id = m_folders[dir];
        if (!id.isEmpty()) return id;
        const QString made = newId();
        id = made;
        const QString parent = dir == m_root ? QString() : folder(QFileInfo(dir).path());
        return add(Folder, QFileInfo(dir).fileName(), {{"parent_id", parent}}, {}, made);
    }
    QString resource(QIODevice &data, const QString &name, qint64 size, QString mime = {})
    {
        const QString id = newId();
        if (const QString error = m_stage(id, data); !error.isEmpty()) throw Failure{error};
        const QMimeDatabase db;
        if (mime.isEmpty()) mime = db.mimeTypeForFile(name, QMimeDatabase::MatchExtension).name();
        QString ext = QFileInfo(name).suffix().toLower();
        if (ext.isEmpty()) ext = db.mimeTypeForName(mime).preferredSuffix();
        return add(Resource, name, {{"mime", mime}, {"file_extension", ext}, {"size", QString::number(size)}}, {}, id);
    }
    static bool isImage(const QString &name) { return QMimeDatabase().mimeTypeForFile(name, QMimeDatabase::MatchExtension).name().startsWith("image/"); }

    // The id a file has or gets here; "" if it is not one of ours. Only files below the imported
    // folder: a note from elsewhere must not pull in, say, ../../.ssh/id_ed25519.
    QString idOf(const QString &path)
    {
        const QString file = QFileInfo(path).canonicalFilePath();
        if (file.isEmpty() || m_root.isEmpty() || !file.startsWith(m_root == "/" ? m_root : m_root + '/') || !QFileInfo(file).isFile()) return {};
        if (const auto note = m_notes.constFind(file); note != m_notes.cend()) return *note;
        QString &id = m_files[file];
        if (id.isEmpty()) {
            QFile f(file);
            if (!f.open(QIODevice::ReadOnly)) return {};
            id = resource(f, QFileInfo(file).fileName(), f.size());
        }
        return id;
    }
    QString idOfLink(const QString &dir, QString target)
    {
        target = target.section('#', 0, 0);
        static const QRegularExpression scheme("\\A([A-Za-z][A-Za-z0-9+.-]*:|/|:/)");
        if (target.isEmpty() || scheme.match(target).hasMatch()) return {};
        const QString found = idOf(dir + '/' + QUrl::fromPercentEncoding(target.toUtf8()));
        return found.isEmpty() ? idOf(dir + '/' + target) : found;
    }
    // Obsidian finds "[[Name]]" anywhere in the vault.
    QString idOfName(const QString &dir, const QString &name)
    {
        for (const QString &base : {dir, m_root})
            for (const char *ext : {"", ".md"})
                if (const QString id = idOf(base + '/' + name + ext); !id.isEmpty()) return id;
        if (m_names.isEmpty() && !m_root.isEmpty()) {
            for (const QString &f : filesBelow()) m_names.insert(QFileInfo(f).fileName().toLower(), f);
        }
        const QString last = name.section('/', -1).toLower();
        for (const char *ext : {"", ".md"})
            if (const QString f = m_names.value(last + ext); !f.isEmpty()) return idOf(f);
        return {};
    }

    QString relink(const QString &body, const QString &dir)
    {
        static const QRegularExpression link(R"re((!?\[(?:[^\[\]\\]|\\.)*\]\()(?:<([^<>\n]+)>|([^\s()<>]+(?:\([^\s()]*\)[^\s()<>]*)*))((?:\s+(?:"[^"\n]*"|'[^'\n]*'))?\)))re"
                                             R"re(|(!?)\[\[([^\[\]|#\n]+)(#[^\[\]|\n]*)?(?:\|([^\[\]\n]*))?\]\])re");
        QStringList lines = body.split('\n');
        Markdown::Fence fence;
        for (QString &line : lines) {
            if (fence.inside(line)) continue;
            QString out;
            qsizetype at = 0;
            for (auto it = link.globalMatch(line); it.hasNext();) {
                const auto m = it.next();
                out += line.mid(at, m.capturedStart() - at);
                at = m.capturedEnd();
                QString made;
                if (const QString name = m.captured(6).trimmed(); !name.isEmpty()) {
                    if (const QString id = idOfName(dir, name); !id.isEmpty()) {
                        static const QRegularExpression size("\\A\\d+(x\\d+)?\\z"); // ![[picture.png|300]]
                        const QString alias = m.captured(8), label = alias.isEmpty() || size.match(alias).hasMatch() ? name + m.captured(7) : alias;
                        made = (!m.captured(5).isEmpty() && isImage(name) ? "![" : "[") + label + "](:/" + id + ')';
                    }
                } else if (const QString id = idOfLink(dir, m.captured(2) + m.captured(3)); !id.isEmpty()) {
                    made = m.captured(1) + ":/" + id + m.captured(4);
                }
                out += made.isEmpty() ? m.captured() : made;
            }
            line = out + line.mid(at);
        }
        return lines.join('\n');
    }

    static QString date(QString value)
    {
        value = value.trimmed();
        QDateTime t = QDateTime::fromString(value, Qt::ISODateWithMs);
        if (!t.isValid()) t = QDateTime::fromString(QString(value).replace(' ', 'T').replace("TZ", "Z"), Qt::ISODateWithMs);
        if (!t.isValid()) { t = QDateTime::fromString(value, "yyyyMMdd'T'HHmmss'Z'"); t.setTimeZone(QTimeZone::UTC); }
        if (!t.isValid()) t = QDate::fromString(value.left(10), Qt::ISODate).startOfDay();
        return t.isValid() ? iso(t) : QString();
    }
    static QString millis(const QString &when) { return when.isEmpty() ? QString() : QString::number(QDateTime::fromString(when, Qt::ISODateWithMs).toMSecsSinceEpoch()); }

    // ponytail: the flat YAML that Joplin and Obsidian write, not all of YAML. Lines it does not know stay in the note.
    static QString frontMatter(QString body, QString &title, QHash<QString, QString> &props, QStringList &tags)
    {
        static const QRegularExpression block(R"re(\A---[ \t]*\n((?:.*\n)*?)(?:---|\.\.\.)[ \t]*(?:\n|\z))re");
        const auto m = block.match(body);
        if (!m.hasMatch()) return body;
        const auto plain = [](QString v) {
            v = v.trimmed();
            if (v.size() > 1 && v[0] == '"' && v.endsWith('"')) return v.mid(1, v.size() - 2).replace("\\\"", "\"").replace("\\\\", "\\");
            if (v.size() > 1 && v[0] == '\'' && v.endsWith('\'')) return v.mid(1, v.size() - 2).replace("''", "'");
            return v;
        };
        static const QHash<QString, QString> fields{{"author", "author"}, {"source", "source_url"}, {"latitude", "latitude"}, {"longitude", "longitude"}, {"altitude", "altitude"}};
        static const QRegularExpression pair(R"re(\A([A-Za-z_][\w ?-]*):(?:[ \t]+(.*))?\z)re");
        QStringList left;
        bool inTags = false;
        const QStringList lines = m.captured(1).split('\n', Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            const auto p = pair.match(line);
            if (!p.hasMatch()) {
                const QString item = line.trimmed();
                if (inTags && item.startsWith('-')) tags << plain(item.mid(1));
                else left << line;
                continue;
            }
            const QString key = p.captured(1).toLower().trimmed(), value = plain(p.captured(2));
            inTags = key == "tags" || key == "tag";
            const QString when = date(value);
            if (inTags) {
                QString list = value;
                if (list.startsWith('[') && list.endsWith(']')) list = list.mid(1, list.size() - 2);
                for (const QString &t : list.split(',', Qt::SkipEmptyParts)) tags << plain(t);
            }
            else if (key == "title" && !value.isEmpty()) title = value;
            else if ((key == "created" || key == "date") && !when.isEmpty()) props["created_time"] = when;
            else if ((key == "updated" || key == "modified") && !when.isEmpty()) props["updated_time"] = when;
            else if (key == "completed?") { props["is_todo"] = "1"; if (value == "yes" || value == "true") props["todo_completed"] = "1"; }
            else if (key == "due" && !when.isEmpty()) { props["is_todo"] = "1"; props["todo_due"] = millis(when); }
            else if (fields.contains(key)) props[fields[key]] = value;
            else left << line;
        }
        for (QString &t : tags) while (t.startsWith('#')) t.remove(0, 1);
        body = body.mid(m.capturedEnd());
        if (!left.isEmpty()) return "---\n" + left.join('\n') + "\n---\n" + body;
        while (body.startsWith('\n')) body.remove(0, 1);
        return body;
    }

    void read(const QString &path, Kind k)
    {
        QFile f(path);
        const QFileInfo info(path);
        if (!f.open(QIODevice::ReadOnly) || (k != Enex && f.size() > (64 << 20))) {
            if (!m_isFolder) throw Failure{f.errorString()};
            ++m_result.skipped;
            return;
        }
        if (k == Enex) { enex(f, info); return; }
        const QString dir = info.canonicalPath(), name = info.completeBaseName();
        QHash<QString, QString> props{{"markup_language", "1"}};
        if (const QDateTime t = info.lastModified(); t.isValid()) props["updated_time"] = iso(t);
        const QDateTime born = info.birthTime();
        props["created_time"] = born.isValid() && born <= info.lastModified() ? iso(born) : props["updated_time"];
        QString body = decode(f.readAll()), title = name;
        QStringList tags;
        if (k == Html_) {
            QString own;
            body = htmlToMarkdown(body, [&](const QString &tag, const QHash<QString, QString> &a) {
                const QString id = tag == "img" ? idOfLink(dir, a.value("src")) : QString();
                return id.isEmpty() ? QString() : "![" + a.value("alt") + "](:/" + id + ')';
            }, &own);
            if (!own.isEmpty()) title = own;
        }
        if (k == Mark) body = frontMatter(body, title, props, tags);
        if (k != Text) body = relink(body, dir);
        if (m_isFolder) props["parent_id"] = folder(dir);
        const QString id = add(Note, title, props, body, m_notes.value(info.canonicalFilePath(), newId()));
        tags.removeDuplicates();
        for (const QString &t : std::as_const(tags)) tag(id, t);
    }

    void enex(QFile &f, const QFileInfo &info)
    {
        QXmlStreamReader xml(&f);
        QString parent;
        while (!xml.atEnd()) {
            if (xml.readNext() != QXmlStreamReader::StartElement || xml.name() != u"note") continue;
            if (parent.isEmpty()) parent = add(Folder, info.completeBaseName(), {{"parent_id", m_isFolder ? folder(info.canonicalPath()) : QString()}});
            enexNote(xml, parent);
        }
        if (!xml.hasError()) return;
        const QString why = "damaged Evernote file: " + xml.errorString();
        if (!m_isFolder) throw Failure{why};
        ++m_result.skipped;
    }
    void enexNote(QXmlStreamReader &xml, const QString &parent)
    {
        QString title, content;
        QStringList tags;
        QHash<QString, QString> props{{"markup_language", "1"}, {"parent_id", parent}, {"source", "evernote"}};
        struct Media_ { QString id, name; bool image; };
        QHash<QString, Media_> media;
        QStringList order;
        while (xml.readNextStartElement()) {
            const auto name = xml.name();
            if (name == u"title") title = xml.readElementText();
            else if (name == u"content") content = xml.readElementText();
            else if (name == u"created") props["created_time"] = date(xml.readElementText());
            else if (name == u"updated") props["updated_time"] = date(xml.readElementText());
            else if (name == u"tag") tags << xml.readElementText();
            else if (name == u"note-attributes") {
                while (xml.readNextStartElement()) {
                    const QString key = xml.name().toString(), value = xml.readElementText(QXmlStreamReader::SkipChildElements);
                    if (key == "latitude" || key == "longitude" || key == "altitude" || key == "author") props[key] = value;
                    else if (key == "source-url") props["source_url"] = value;
                    else if (key == "reminder-order" && value != "0") props["is_todo"] = "1";
                    else if (key == "reminder-time") { props["is_todo"] = "1"; props["todo_due"] = millis(date(value)); }
                    else if (key == "reminder-done-time") { props["is_todo"] = "1"; props["todo_completed"] = millis(date(value)); }
                }
            } else if (name == u"resource") {
                QByteArray data;
                QString mime, file;
                while (xml.readNextStartElement()) {
                    if (xml.name() == u"data") data = QByteArray::fromBase64(xml.readElementText().toLatin1());
                    else if (xml.name() == u"mime") mime = xml.readElementText();
                    else if (xml.name() == u"resource-attributes") {
                        while (xml.readNextStartElement())
                            if (xml.name() == u"file-name") file = xml.readElementText(); else xml.skipCurrentElement();
                    } else xml.skipCurrentElement();
                }
                const QString hash = QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex();
                if (media.contains(hash)) continue;
                if (file.isEmpty()) file = hash.left(8) + '.' + QMimeDatabase().mimeTypeForName(mime).preferredSuffix();
                QBuffer in(&data);
                in.open(QIODevice::ReadOnly);
                media[hash] = {resource(in, file.section('/', -1), data.size(), mime), file, mime.startsWith("image/")};
                order << hash;
            } else xml.skipCurrentElement();
        }
        if (props["updated_time"].isEmpty()) props["updated_time"] = props["created_time"];
        QSet<QString> used;
        const auto link = [&](const QString &hash) {
            const auto m = media.constFind(hash.toLower());
            if (m == media.cend()) return QString();
            used << hash.toLower();
            return (m->image ? "![" : "[") + m->name + "](:/" + m->id + ')';
        };
        QString body = htmlToMarkdown(content, [&](const QString &tag, const QHash<QString, QString> &a) { return tag == "en-media" ? link(a.value("hash")) : QString(); });
        for (const QString &hash : std::as_const(order)) if (!used.contains(hash)) body += "\n\n" + link(hash);
        const QString id = add(Note, title.simplified(), props, body);
        for (const QString &t : std::as_const(tags)) tag(id, t);
    }

    bool m_isFolder = false;
    std::function<QString(const QString &, QIODevice &)> m_stage;
    Foreign m_result;
    QString m_root;
    QHash<QString, QString> m_notes, m_files, m_folders, m_tags, m_names; // path or name → id; m_names: name → path
};
}

QString htmlToMarkdown(const QString &html, const Media &media, QString *title, const QUrl &base) { return Html(media, base).run(html, title); }

Foreign readForeign(const QString &path, const std::function<QString(const QString &, QIODevice &)> &stage)
{
    try {
        return Reader(stage).run(path);
    } catch (const Failure &f) {
        Foreign r;
        r.error = f.message;
        return r;
    }
}
}

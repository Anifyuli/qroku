#include "richtext.h"
#include "markdown.h"
#include "render.h"
#include <QAbstractTextDocumentLayout>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImageReader>
#include <QPalette>
#include <QQuickTextDocument>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>
#include <QUrl>

namespace {
enum Property { ChunkIndex = QTextFormat::UserProperty + 1, Raw, ImageSource };
using Re = QRegularExpression;

QTextCharFormat mono()
{
    QTextCharFormat f;
    f.setFontFamilies({QFontDatabase::systemFont(QFontDatabase::FixedFont).family(), "monospace"});
    f.setFontFixedPitch(true);
    return f;
}

bool isCode(const QTextBlock &b) { return b.blockFormat().hasProperty(QTextFormat::BlockCodeFence) || b.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage); }
bool isRaw(const QTextBlock &b) { return b.blockFormat().boolProperty(Raw); }
int quote(const QTextBlock &b) { return b.blockFormat().intProperty(QTextFormat::BlockQuoteLevel); }
bool isRule(const QTextBlock &b) { return b.blockFormat().hasProperty(QTextFormat::BlockTrailingHorizontalRulerWidth); }
int chunk(const QTextBlock &b) { return b.blockFormat().hasProperty(ChunkIndex) ? b.blockFormat().intProperty(ChunkIndex) : -1; }

QString escape(const QString &s, bool lineStart)
{
    QString out;
    for (qsizetype i = 0; i < s.size(); ++i) {
        const QChar c = s[i], before = i ? s[i - 1] : QChar(' '), after = i + 1 < s.size() ? s[i + 1] : QChar(' ');
        bool special = false;
        if (c == '\\') special = after.unicode() < 128 && after.isPrint() && !after.isLetterOrNumber() && !after.isSpace();
        else if (c == '`') special = true;
        else if (c == '*') special = !before.isSpace() || !after.isSpace();
        else if (c == '_') special = !(before.isSpace() && after.isSpace()) && !(before.isLetterOrNumber() && after.isLetterOrNumber());
        else if (c == '~') special = before == '~' || after == '~';
        else if (c == '[') { static const Re link(R"(\G\[[^\]]*\][(\[])"); special = link.match(s, i, Re::NormalMatch, Re::AnchorAtOffsetMatchOption).hasMatch(); }
        else if (c == '<') special = after.isLetter() || after == '/' || after == '!';
        else if (c == '&') { static const Re entity(R"(&#?\w+;)"); special = entity.match(s, i, Re::NormalMatch, Re::AnchorAtOffsetMatchOption).hasMatch(); }
        if (special) out += '\\';
        out += c;
    }
    if (lineStart) {
        static const Re mark(R"(\A(?:#{1,6}(?=\s|$)|[-+](?=\s|$)|>|\d+(?=[.)](?:\s|$))|(?:-\s*){3,}$|=+\s*$))");
        if (const auto m = mark.match(out); m.hasMatch()) out.insert(m.captured()[0].isDigit() ? m.capturedLength() : 0, '\\');
    }
    return out;
}

// The text of a block with its bold, links and so on.
QString inlineMarkdown(const QTextBlock &b)
{
    struct Span { QString text; QStringList marks; bool verbatim = false; };
    QList<Span> spans;
    const bool heading = b.blockFormat().headingLevel() > 0; // bold by itself
    for (auto it = b.begin(); !it.atEnd(); ++it) {
        const QTextFragment part = it.fragment();
        const QTextCharFormat f = part.charFormat();
        if (f.isImageFormat()) {
            const auto image = f.toImageFormat();
            const QString source = image.hasProperty(ImageSource) ? image.stringProperty(ImageSource) : image.name();
            const QString title = image.stringProperty(QTextFormat::ImageTitle);
            const QString text = "![" + image.stringProperty(QTextFormat::ImageAltText).remove(QChar(0x2060)) + "](" + source + (title.isEmpty() ? "" : " \"" + title + '"') + ')';
            for (int n = part.length(); n > 0; --n) spans.append({text, {}, true});
            continue;
        }
        QString text = part.text();
        QStringList marks;
        QString href = f.isAnchor() ? f.anchorHref() : QString();
        if (!href.isEmpty() && href == text && href.contains("://")) { // Joplin links bare addresses
            spans.append({text, {}, true});
            continue;
        }
        if (!href.isEmpty()) {
            static const Re odd("[\\s()]");
            if (href.contains(odd)) href = '<' + href + '>';
            marks << "](" + href + (f.toolTip().isEmpty() ? "" : " \"" + f.toolTip() + '"') + ')';
        }
        if (!heading && f.fontWeight() > QFont::Medium) marks << "**";
        if (f.fontItalic()) marks << "*";
        if (f.fontStrikeOut()) marks << "~~";
        if (f.fontFixedPitch()) {
            const QString fence = text.contains('`') ? "``" : "`", pad = text.contains('`') ? " " : "";
            spans.append({fence + pad + text + pad + fence, marks, true});
            continue;
        }
        // Marks hold only next to the text: "**bold **" is none.
        qsizetype a = 0, z = text.size();
        while (a < z && text[a].isSpace()) ++a;
        while (z > a && text[z - 1].isSpace()) --z;
        if (a) spans.append({text.left(a), {"?"}});
        if (z > a) spans.append({text.mid(a, z - a), marks});
        if (z < text.size()) spans.append({text.mid(z), {"?"}});
    }
    // Space belongs to the marks on both of its sides.
    for (qsizetype i = 0; i < spans.size(); ++i) {
        if (spans[i].marks != QStringList{"?"}) continue;
        qsizetype next = i + 1;
        while (next < spans.size() && spans[next].marks == QStringList{"?"}) ++next;
        QStringList both;
        if (i > 0 && next < spans.size())
            for (const QString &m : std::as_const(spans[i - 1].marks))
                if (spans[next].marks.contains(m)) both << m;
        spans[i].marks = both;
    }
    QString out;
    QStringList open;
    const auto close = [&](qsizetype keep) { while (open.size() > keep) { const QString m = open.takeLast(); out += m; } };
    for (const Span &s : std::as_const(spans)) {
        qsizetype same = 0;
        while (same < open.size() && same < s.marks.size() && open[same] == s.marks[same]) ++same;
        close(same);
        for (const QString &m : s.marks.sliced(same)) { out += m.startsWith("](") ? "[" : m; open << m; }
        out += s.verbatim ? s.text : escape(s.text, out.isEmpty());
    }
    close(0);
    return out;
}

int listLevel(const QTextBlock &b) { return b.textList() ? qMax(0, b.textList()->format().indent() - 1) : -1; }

// The blocks from first to last (included) as Markdown.
QString write(const QTextBlock &first, const QTextBlock &last)
{
    QString out;
    enum Kind { Start, Paragraph, List, Quote, RawText, Other };
    Kind before = Start;
    int level = -1;
    for (QTextBlock b = first; b.isValid(); b = b.next()) {
        Kind kind = Other;
        QString text;
        if (isRaw(b)) {
            kind = RawText;
            text = b.text();
        } else if (isCode(b)) {
            QString code = b.text();
            const QTextBlock start = b;
            while (b != last && isCode(b.next()) && chunk(b.next()) == chunk(start)
                   && b.next().blockFormat().property(QTextFormat::BlockCodeLanguage) == start.blockFormat().property(QTextFormat::BlockCodeLanguage)) {
                b = b.next();
                code += '\n' + b.text();
            }
            QString fence = "```";
            while (code.contains(fence)) fence += '`';
            text = fence + start.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage) + '\n' + code + '\n' + fence;
        } else if (isRule(b)) {
            text = "---";
        } else {
            QStringList lines = inlineMarkdown(b).split(QChar::LineSeparator); // Shift+Enter
            for (QString &l : lines) l = l.trimmed();
            QString prefix, more;
            if (const int h = b.blockFormat().headingLevel()) {
                prefix = QString(h, '#') + ' ';
                lines = {lines.join(' ')};
            } else if (QTextList *list = b.textList()) {
                kind = List;
                level = qMin(listLevel(b), before == List ? level + 1 : 0);
                const auto style = list->format().style();
                const bool bullet = style == QTextListFormat::ListDisc || style == QTextListFormat::ListCircle || style == QTextListFormat::ListSquare;
                prefix = QString(level * 4, ' ') + (bullet ? QString("- ") : QString("%1. ").arg(list->format().start() + list->itemNumber(b)));
                more = QString(prefix.size(), ' ');
                const auto marker = b.blockFormat().marker();
                if (marker != QTextBlockFormat::MarkerType::NoMarker) prefix += marker == QTextBlockFormat::MarkerType::Checked ? "[x] " : "[ ] ";
            } else if (quote(b)) {
                kind = Quote;
                prefix = more = QString("> ").repeated(quote(b));
            } else {
                kind = Paragraph;
            }
            text = prefix + lines.join('\n' + more);
        }
        const bool close = kind == before && kind != Other; // a single line break
        out += (before == Start ? "" : close ? "\n" : "\n\n") + text;
        before = kind;
        if (b == last) break;
    }
    return out;
}

// What Qt's Markdown reader drops or mangles.
bool beyondQt(const QString &source)
{
    static const Re code("(`+)[^`].*?\\1", Re::DotMatchesEverythingOption);
    static const Re odd(R"re(<(?!https?:|mailto:)[A-Za-z/!?][^>]*>|\[\^|^\s{0,3}\[[^\]]+\]:|\]\[|\$\$|^\s*\|?[ :|-]*-[ :|-]*\|[ :|-]*$|^\s*>\s*(?:[-*+#>|]|`{3}|\d+[.)])|\A(?: {4}|\t))re", Re::MultilineOption);
    QString plain = source;
    return plain.remove(code).contains(odd);
}

constexpr QChar NoText(0x2060); // Qt drops a picture without a description: this one shows as nothing
QString hardBreaks(const QString &source) { return QString(source).replace('\n', "  \n").replace("![](", QString("![") + NoText + "]("); }

QString html(const QString &source)
{
    QTextDocument d;
    d.setMarkdown(hardBreaks(source));
    return d.toHtml();
}

bool isFence(const QString &source) { return source.startsWith("```") || source.startsWith("~~~"); }

bool faithful(const QString &source, const QString &written)
{
    if (isFence(source)) return true;
    return html(source) == html(written);
}

QTextBlockFormat plain(const QTextBlock &b)
{
    QTextBlockFormat f;
    if (b.blockFormat().hasProperty(ChunkIndex)) f.setProperty(ChunkIndex, chunk(b));
    return f;
}

QTextCharFormat withoutLink(QTextCharFormat f)
{
    for (const auto p : {QTextFormat::IsAnchor, QTextFormat::AnchorHref, QTextFormat::ForegroundBrush, QTextFormat::TextToolTip, QTextFormat::TextUnderlineStyle}) f.clearProperty(p);
    return f;
}

void setHeading(QTextCursor c, int level)
{
    QTextBlockFormat f = plain(c.block());
    if (c.currentList()) c.currentList()->remove(c.block());
    f.setHeadingLevel(level);
    c.setBlockFormat(f);
    QTextCharFormat t;
    t.setProperty(QTextFormat::FontSizeAdjustment, level ? 4 - level : 0);
    t.setFontWeight(level ? QFont::Bold : QFont::Normal);
    c.movePosition(QTextCursor::StartOfBlock);
    c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    c.mergeCharFormat(t);
    c.mergeBlockCharFormat(t);
}

template<class F> void eachBlock(QTextDocument *doc, int from, int to, F f)
{
    const int last = doc->findBlock(to).blockNumber();
    for (int i = doc->findBlock(from).blockNumber(); i <= last; ++i)
        if (const QTextBlock b = doc->findBlockByNumber(i); !isRaw(b) && !isCode(b)) f(QTextCursor(b));
}
}

void RichText::load(QTextDocument *doc, const QString &markdown, const QString &resourceDir)
{
    doc->setUndoRedoEnabled(false);
    doc->clear();
    m_chunks.clear();
    m_nextAt = -1;

    // Cut at blank lines, except inside code; what is indented after one belongs to the text above.
    m_lead.clear();
    Markdown::Fence fence;
    bool blank = true;
    static const Re heading("\\A {0,3}#{1,6}(?:\\s|\\z)");
    const QStringList lines = markdown.split('\n');
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString &l = lines[i];
        const bool wasOpen = fence.open(), code = fence.inside(l);
        const QString end = i + 1 < lines.size() ? "\n" : "";
        if (!code && l.trimmed().isEmpty()) {
            (m_chunks.isEmpty() ? m_lead : m_chunks.last().gap) += l + end;
            blank = true;
            continue;
        }
        const bool indented = !m_chunks.isEmpty() && (l.startsWith("  ") || l.startsWith('\t')) && !isFence(m_chunks.last().source);
        const bool newFence = code && !wasOpen, afterFence = !m_chunks.isEmpty() && !code && isFence(m_chunks.last().source);
        if (m_chunks.isEmpty() || (!wasOpen && !indented && (blank || newFence || afterFence || heading.match(l).hasMatch() || heading.match(m_chunks.last().source).hasMatch()))) m_chunks.append(Chunk{l, end, {}});
        else { m_chunks.last().source += m_chunks.last().gap + l; m_chunks.last().gap = end; }
        blank = false;
    }

    QTextCursor to(doc);
    to.beginEditBlock();
    bool used = false;
    const auto addBlock = [&](const QTextBlockFormat &f, const QTextCharFormat &t) {
        if (used) to.insertBlock(f, t);
        else { to.setBlockFormat(f); to.setBlockCharFormat(t); }
        used = true;
    };
    for (int i = 0; i < m_chunks.size(); ++i) {
        Chunk &c = m_chunks[i];
        QTextDocument part;
        bool raw = beyondQt(c.source) && !isFence(c.source);
        if (!raw) {
            part.setMarkdown(isFence(c.source) ? c.source : hardBreaks(c.source));
            raw = !faithful(c.source, write(part.begin(), part.lastBlock()));
        }
        if (raw) {
            QTextBlockFormat f;
            f.setProperty(ChunkIndex, i);
            f.setProperty(Raw, true);
            f.setBackground(QColor(128, 128, 128, 40));
            const auto rows = c.source.split('\n');
            for (const QString &row : rows) { addBlock(f, mono()); to.insertText(row, mono()); }
            continue;
        }
        QHash<QTextList *, QTextList *> lists;
        for (QTextBlock b = part.begin(); b.isValid(); b = b.next()) {
            QTextBlockFormat f = b.blockFormat();
            f.setObjectIndex(-1);
            f.setProperty(ChunkIndex, i);
            if (isCode(b)) f.setBackground(QColor(128, 128, 128, 40));
            addBlock(f, b.charFormat());
            if (QTextList *l = b.textList()) {
                if (lists.contains(l)) lists[l]->add(to.block());
                else lists[l] = to.createList(l->format());
            }
            for (auto it = b.begin(); !it.atEnd(); ++it) {
                QTextCharFormat t = it.fragment().charFormat();
                if (!t.isImageFormat()) { to.insertText(it.fragment().text(), t); continue; }
                QTextImageFormat image = t.toImageFormat();
                const QString source = image.name(), id = source.mid(2);
                static const Re resource("\\A:/[0-9a-fA-F]{32}\\z");
                if (resource.match(source).hasMatch()) {
                    image.setProperty(ImageSource, source);
                    const QDir dir(resourceDir);
                    const auto files = resourceDir.isEmpty() ? QStringList() : dir.entryList({id + ".*", id}, QDir::Files);
                    if (!files.isEmpty()) {
                        const QString path = dir.filePath(files[0]);
                        image.setName(QUrl::fromLocalFile(path).toString());
                        // ponytail: a fixed limit; follow the editor's width if it bothers on phones
                        if (const int w = QImageReader(path).size().width(); w > 320) image.setWidth(320);
                    }
                }
                for (int n = it.fragment().length(); n > 0; --n) to.insertImage(image);
            }
        }
    }
    to.endEditBlock();

    for (QTextBlock b = doc->begin(); b.isValid() && !m_chunks.isEmpty();) {
        QTextBlock last = b;
        while (last.next().isValid() && chunk(last.next()) == chunk(b)) last = last.next();
        m_chunks[chunk(b)].pristine = write(b, last);
        b = last.next();
    }
    doc->setUndoRedoEnabled(true);
    doc->setModified(false);
}

QString RichText::markdown(const QTextDocument *doc) const
{
    if (doc->isEmpty()) return {};
    QString out = m_lead;
    int before = -2;
    for (QTextBlock b = doc->begin(); b.isValid();) {
        const int c = chunk(b);
        QTextBlock last = b;
        while (last.next().isValid() && chunk(last.next()) == c) last = last.next();
        const bool known = c >= 0 && c < m_chunks.size();
        const QString now = write(b, last);
        if (before != -2) out += before >= 0 && before < m_chunks.size() && c == before + 1 ? m_chunks[before].gap : "\n\n";
        out += known && now == m_chunks[c].pristine ? m_chunks[c].source : now;
        before = c;
        b = last.next();
    }
    if (before >= 0 && before == m_chunks.size() - 1) out += m_chunks.last().gap;
    return out;
}

void RichText::toggle(QTextDocument *doc, int from, int to, const QString &what)
{
    if (from > to) qSwap(from, to);
    QTextCursor c(doc);
    c.beginEditBlock();
    if (what == "bold" || what == "italic" || what == "strike" || what == "code") {
        c.setPosition(from);
        c.setPosition(to, QTextCursor::KeepAnchor);
        QTextCursor probe(doc);
        probe.setPosition(from == to ? from : from + 1);
        QTextCharFormat now = from == to && from == m_nextAt ? m_next : probe.charFormat();
        const bool off = what == "bold" ? now.fontWeight() > QFont::Medium : what == "italic" ? now.fontItalic() : what == "strike" ? now.fontStrikeOut() : now.fontFixedPitch();
        const auto change = [&](QTextCharFormat f) {
            if (what == "bold") f.setFontWeight(off ? QFont::Normal : QFont::Bold);
            else if (what == "italic") f.setFontItalic(!off);
            else if (what == "strike") f.setFontStrikeOut(!off);
            else if (!off) f.merge(mono());
            else for (const auto p : {QTextFormat::FontFamilies, QTextFormat::FontFixedPitch, QTextFormat::FontStyleHint}) f.clearProperty(p);
            return f;
        };
        if (from == to) { m_nextAt = from; m_next = change(now); }
        else if (what == "code" && off) c.setCharFormat(change(now)); // merging cannot take a font off
        else c.mergeCharFormat(change({}));
    } else if (what == "heading" || what == "h1" || what == "h2" || what == "h3") {
        const int level = what == "heading" ? 2 : what.last(1).toInt(), had = doc->findBlock(from).blockFormat().headingLevel();
        const bool off = what == "heading" ? had > 0 : had == level;
        eachBlock(doc, from, to, [&](QTextCursor b) { setHeading(b, off ? 0 : level); });
    } else if (what == "quote") {
        const bool off = quote(doc->findBlock(from)) > 0;
        eachBlock(doc, from, to, [&](QTextCursor b) {
            if (b.blockFormat().headingLevel()) setHeading(b, 0);
            if (b.currentList()) b.currentList()->remove(b.block());
            QTextBlockFormat f = plain(b.block());
            if (!off) { f.setProperty(QTextFormat::BlockQuoteLevel, 1); f.setLeftMargin(24); }
            b.setBlockFormat(f);
        });
    } else if (what == "list" || what == "numbers" || what == "checklist") {
        const auto first = doc->findBlock(from);
        const auto none = QTextBlockFormat::MarkerType::NoMarker;
        const bool check = what == "checklist", numbers = what == "numbers",
                   off = first.textList() && (first.blockFormat().marker() != none) == check && (first.textList()->format().style() == QTextListFormat::ListDecimal) == numbers;
        QTextList *list = nullptr;
        eachBlock(doc, from, to, [&](QTextCursor b) {
            if (b.blockFormat().headingLevel()) setHeading(b, 0);
            if (off) {
                if (b.currentList()) b.currentList()->remove(b.block());
                b.setBlockFormat(plain(b.block()));
                return;
            }
            QTextBlockFormat f = b.blockFormat();
            f.setMarker(!check ? none : f.marker() == none ? QTextBlockFormat::MarkerType::Unchecked : f.marker());
            b.setBlockFormat(f);
            if (b.currentList() && (b.currentList()->format().style() == QTextListFormat::ListDecimal) != numbers) b.currentList()->remove(b.block());
            if (b.currentList()) return;
            if (list) list->add(b.block());
            else list = b.createList(numbers ? QTextListFormat::ListDecimal : QTextListFormat::ListDisc);
        });
    }
    c.endEditBlock();
}

void RichText::link(QTextDocument *doc, int from, int to, const QString &url)
{
    QTextCursor c(doc);
    c.setPosition(from);
    c.setPosition(to, QTextCursor::KeepAnchor);
    QTextCharFormat f;
    f.setAnchor(true);
    f.setAnchorHref(url);
    f.setForeground(QGuiApplication::palette().link());
    if (c.hasSelection()) c.mergeCharFormat(f);
    else c.insertText(url, f);
}

void RichText::newLine(QTextDocument *doc, int from, int to)
{
    QTextCursor c(doc);
    c.setPosition(from);
    c.setPosition(to, QTextCursor::KeepAnchor);
    c.beginEditBlock();
    c.removeSelectedText();
    const QTextBlock b = c.block();
    if (b.textList() && b.text().isEmpty()) {
        b.textList()->remove(b);
        c.setBlockFormat(plain(b));
    } else if (b.blockFormat().headingLevel() && c.atBlockEnd()) {
        c.insertBlock(plain(b), QTextCharFormat());
    } else {
        if (from == m_nextAt) c.insertBlock(b.blockFormat(), b.charFormat());
        else if (c.atBlockEnd() && c.charFormat().isAnchor()) c.insertBlock(b.blockFormat(), withoutLink(c.charFormat()));
        else c.insertBlock();
        if (c.blockFormat().marker() == QTextBlockFormat::MarkerType::Checked) {
            QTextBlockFormat f;
            f.setMarker(QTextBlockFormat::MarkerType::Unchecked);
            c.mergeBlockFormat(f);
        }
    }
    c.endEditBlock();
}

bool RichText::autoformat(QTextDocument *doc, int position, int added)
{
    QTextCursor c(doc);
    c.setPosition(position);
    const QTextBlock b = c.block();
    if (isRaw(b) || isCode(b)) return false;
    if (m_nextAt >= 0 && position == m_nextAt + added) {
        QTextCursor next(doc);
        next.setPosition(m_nextAt);
        next.setPosition(position, QTextCursor::KeepAnchor);
        next.setCharFormat(m_next);
    }
    m_nextAt = -1;
    // Text typed at the end of a link is not part of it.
    if (const int from = position - added; from > b.position()) {
        const auto href = [doc](int at) { QTextCursor i(doc); i.setPosition(at); return i.charFormat().anchorHref(); }; // of the character before
        const QString link = href(from);
        if (!link.isEmpty() && href(position) == link && (c.atBlockEnd() || href(position + 1) != link)) {
            QTextCursor typed(doc);
            typed.setPosition(from);
            typed.setPosition(position, QTextCursor::KeepAnchor);
            typed.setCharFormat(withoutLink(typed.charFormat()));
        }
    }
    if (added != 1) return false; // pasted, or a whole word from a phone's keyboard
    const QString before = b.text().left(c.positionInBlock());

    static const Re start(R"(\A(?:(#{1,6})|([-*+])|(\d{1,9})[.)]|(>)|\[([ xX]?)\]) \z)");
    if (const auto m = start.match(before); m.hasMatch()) {
        if (b.textList() && m.capturedStart(5) < 0) return false;
        c.beginEditBlock();
        c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        if (m.capturedLength(1) > 0) {
            setHeading(c, int(m.capturedLength(1)));
        } else if (m.capturedLength(4) > 0) {
            QTextBlockFormat f = plain(c.block());
            f.setProperty(QTextFormat::BlockQuoteLevel, 1);
            f.setLeftMargin(24);
            c.setBlockFormat(f);
        } else {
            if (!c.currentList()) {
                QTextListFormat l;
                l.setStyle(m.capturedLength(3) > 0 ? QTextListFormat::ListDecimal : QTextListFormat::ListDisc);
                if (m.capturedLength(3) > 0) l.setStart(m.captured(3).toInt());
                c.createList(l);
            }
            if (m.capturedStart(5) >= 0) {
                QTextBlockFormat f;
                f.setMarker(m.captured(5).trimmed().isEmpty() ? QTextBlockFormat::MarkerType::Unchecked : QTextBlockFormat::MarkerType::Checked);
                c.mergeBlockFormat(f);
            }
        }
        c.endEditBlock();
        return true;
    }

    static const Re span(R"((?:(\*\*|__|~~)(?=\S)(.+?)(?<=\S)\1|(?<![\w*])([*_])(?=[^\s*_])([^*_]*?)(?<=[^\s*_])\3|`([^`]+)`)\z)");
    const auto m = span.match(before);
    if (!m.hasMatch()) return false;
    const int group = m.capturedStart(2) >= 0 ? 2 : m.capturedStart(4) >= 0 ? 4 : 5;
    QTextCharFormat f;
    if (group == 2 && m.captured(1) == "~~") f.setFontStrikeOut(true);
    else if (group == 2) f.setFontWeight(QFont::Bold);
    else if (group == 4) f.setFontItalic(true);
    else f = mono();
    const int from = b.position() + int(m.capturedStart()), marks = int(m.capturedStart(group) - m.capturedStart());
    const int length = int(m.capturedLength(group));
    c.beginEditBlock();
    c.setPosition(position - marks);
    c.setPosition(position, QTextCursor::KeepAnchor);
    c.removeSelectedText();
    c.setPosition(from);
    c.setPosition(from + marks, QTextCursor::KeepAnchor);
    c.removeSelectedText();
    c.setPosition(from + length, QTextCursor::KeepAnchor);
    c.mergeCharFormat(f);
    c.endEditBlock();
    m_nextAt = from + length;
    m_next = b.charFormat();
    return true;
}

// ------------------------------------------------------------------ source colours

void Highlighter::highlightBlock(const QString &text)
{
    QTextCharFormat faint, codeFormat = mono();
    faint.setForeground(dim);
    codeFormat.setForeground(code);

    // The state is the length of the open fence, negative for ~~~.
    const int open = previousBlockState() == -1 ? 0 : previousBlockState();
    static const Re fence("\\A {0,3}(`{3,}|~{3,})(.*)\\z");
    const auto f = fence.match(text);
    const int mark = !f.hasMatch() ? 0 : int(f.capturedLength(1)) * (f.captured(1)[0] == '`' ? 2 : -2);
    setCurrentBlockState(open);
    if (open) {
        const bool closes = mark && (mark > 0) == (open > 0) && qAbs(mark) >= qAbs(open) && f.captured(2).trimmed().isEmpty();
        setFormat(0, int(text.size()), codeFormat);
        if (closes) { setCurrentBlockState(0); setFormat(0, int(text.size()), faint); }
        return;
    }
    if (mark && !(mark > 0 && f.captured(2).contains('`'))) {
        setCurrentBlockState(mark);
        setFormat(0, int(text.size()), faint);
        return;
    }

    QTextCharFormat base;
    static const Re heading("\\A {0,3}(#{1,6})(?:\\s|\\z)"), quoted("\\A\\s*>+"), item("\\A\\s*(?:[-*+]|\\d+[.)])(?=\\s)(?:\\s+\\[[ xX]\\](?=\\s))?"), rule("\\A {0,3}(?:(?:\\*\\s*){3,}|(?:-\\s*){3,}|(?:_\\s*){3,})\\z");
    if (rule.match(text).hasMatch()) { setFormat(0, int(text.size()), faint); return; }
    const auto paint = [&](qsizetype from, qsizetype length, auto change) {
        for (qsizetype i = from; i < from + length; ++i) { QTextCharFormat t = format(int(i)); change(t); setFormat(int(i), 1, t); }
    };
    if (const auto m = heading.match(text); m.hasMatch()) {
        base.setFontWeight(QFont::Bold);
        base.setForeground(accent);
        base.setProperty(QTextFormat::FontSizeAdjustment, qMax(0, 4 - int(m.capturedLength(1))));
        setFormat(0, int(text.size()), base);
        paint(m.capturedStart(1), m.capturedLength(1), [&](QTextCharFormat &t) { t.setForeground(dim); });
    } else if (const auto q = quoted.match(text); q.hasMatch()) {
        base.setForeground(dim);
        base.setFontItalic(true);
        setFormat(0, int(text.size()), base);
    } else if (const auto l = item.match(text); l.hasMatch()) {
        base.setForeground(accent);
        base.setFontWeight(QFont::Bold);
        setFormat(0, int(l.capturedLength()), base);
    }

    QString rest = text; // what is inside code or an address is no mark
    static const Re codeSpan("(`+)(?!`).+?(?<!`)\\1(?!`)");
    for (auto it = codeSpan.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        paint(m.capturedStart(), m.capturedLength(), [&](QTextCharFormat &t) { t.merge(codeFormat); });
        for (qsizetype i = m.capturedStart(); i < m.capturedEnd(); ++i) rest[i] = ' ';
    }
    static const Re link("!?\\[([^\\]]*)\\](\\([^)]*\\))"), address("https?://[^\\s)>\\]]+");
    for (const Re &re : {link, address}) {
        for (auto it = re.globalMatch(rest); it.hasNext();) {
            const auto m = it.next();
            const bool bare = m.lastCapturedIndex() == 0;
            paint(m.capturedStart(), m.capturedLength(), [&](QTextCharFormat &t) { t.setForeground(bare ? accent : dim); });
            if (!bare) paint(m.capturedStart(1), m.capturedLength(1), [&](QTextCharFormat &t) { t.setForeground(accent); });
            for (qsizetype i = bare ? m.capturedStart() : m.capturedStart(2); i < m.capturedEnd(); ++i) rest[i] = ' ';
        }
    }
    static const Re marked("==(?=[^\\s=]).+?(?<=\\S)==(?!=)");
    for (auto it = marked.globalMatch(rest); it.hasNext();) {
        const auto m = it.next();
        QColor back = accent;
        back.setAlphaF(0.18f);
        paint(m.capturedStart(), m.capturedLength(), [&](QTextCharFormat &t) { t.setBackground(back); });
    }
    static const Re bold("(\\*\\*|__)(?=\\S)(.+?)(?<=\\S)\\1"), strike("(~~)(?=\\S)(.+?)(?<=\\S)\\1"),
        italic("(?<![\\w*\\\\])([*_])(?=[^\\s*_])(.+?)(?<=[^\\s*_])\\1(?![\\w*])");
    int kind = 0;
    for (const Re &re : {bold, strike, italic}) {
        for (auto it = re.globalMatch(rest); it.hasNext();) {
            const auto m = it.next();
            paint(m.capturedStart(), m.capturedLength(), [&](QTextCharFormat &t) {
                if (kind == 0) t.setFontWeight(QFont::Bold);
                else if (kind == 1) t.setFontStrikeOut(true);
                else t.setFontItalic(true);
            });
            for (const qsizetype at : {m.capturedStart(), m.capturedEnd() - m.capturedLength(1)}) {
                paint(at, m.capturedLength(1), [&](QTextCharFormat &t) { t.setForeground(dim); });
                for (qsizetype i = at; i < at + m.capturedLength(1); ++i) rest[i] = ' ';
            }
        }
        ++kind;
    }
}

// ------------------------------------------------------------------ for QML

void Editor::load(QQuickTextDocument *doc, const QString &markdown) { m_rich.load(doc->textDocument(), markdown, m_resourceDir); }
QString Editor::markdown(QQuickTextDocument *doc) const { return m_rich.markdown(doc->textDocument()); }
void Editor::toggle(QQuickTextDocument *doc, int from, int to, const QString &what) { m_rich.toggle(doc->textDocument(), from, to, what); }
void Editor::link(QQuickTextDocument *doc, int from, int to, const QString &url) { RichText::link(doc->textDocument(), from, to, url); }
void Editor::newLine(QQuickTextDocument *doc, int from, int to) { m_rich.newLine(doc->textDocument(), from, to); }
bool Editor::autoformat(QQuickTextDocument *doc, int position, int added) { return m_rich.autoformat(doc->textDocument(), position, added); }

void Editor::show(QQuickTextDocument *doc, const QString &markdown, qreal width, bool dark, const QVariantList &colors, const QVariantList &toggled)
{
    Markdown::Look look;
    look.screen = true;
    look.dark = dark;
    look.width = qMax<qreal>(40, width);
    QColor *const to[] = {&look.ink, &look.dim, &look.line, &look.code, &look.link};
    for (int i = 0; i < int(std::size(to)) && i < colors.size(); ++i) *to[i] = colors[i].value<QColor>();
    for (const auto &line : toggled) look.toggled.insert(line.toInt());
    look.file = [this](const QString &id) {
        const QDir dir(m_resourceDir);
        const auto files = dir.entryList({id + ".*", id}, QDir::Files);
        return files.isEmpty() ? QString() : dir.filePath(files[0]);
    };
    Markdown::render(*doc->textDocument(), markdown, look);
    Markdown::dress(*doc->textDocument(), look);
}
QVariantList Editor::grounds(QQuickTextDocument *quick) const
{
    const QTextDocument *doc = quick->textDocument();
    QVariantList out;
    for (QTextBlock b = doc->begin(); b.isValid();) {
        const QBrush back = b.blockFormat().background();
        const int level = quote(b);
        const QColor bar = b.blockFormat().property(Markdown::BarColor).value<QColor>();
        QRectF all;
        const QTextBlock first = b;
        // As far as it looks the same; a callout's title starts a new one.
        do { all |= doc->documentLayout()->blockBoundingRect(b); b = b.next(); }
        while (b.isValid() && b.blockFormat().background() == back && quote(b) == level && isCode(b) == isCode(first) && !b.blockFormat().boolProperty(Markdown::CalloutTitle));
        if (back.style() == Qt::NoBrush && level == 0) continue;
        out << QVariantMap{{"y", all.y()}, {"height", all.height()}, {"color", back.style() == Qt::NoBrush ? QColor(Qt::transparent) : back.color()},
                           {"bar", bar.isValid() ? bar : QColor(Qt::transparent)}, {"quote", level > 0}};
    }
    return out;
}
int Editor::anchor(QQuickTextDocument *doc, const QString &name) const { return Markdown::anchor(*doc->textDocument(), name); }

void Editor::highlight(QQuickTextDocument *doc, const QColor &accent, const QColor &dim, const QColor &code)
{
    if (!m_highlighter) m_highlighter = new Highlighter(doc->textDocument());
    m_highlighter->accent = accent;
    m_highlighter->dim = dim;
    m_highlighter->code = code;
    m_highlighter->rehighlight();
}

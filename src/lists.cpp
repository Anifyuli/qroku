#include "lists.h"
#include "markdown.h"
#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>

namespace Lists {
namespace {
using Re = QRegularExpression;
// Ancient editors' signs, not to be met in notes. A space goes with each, so that *this* still works after it.
constexpr QChar kSigns[]{QChar(0x2E0E), QChar(0x2E0F), QChar(0x2E10), QChar(0x2E11)}; // for a. A. a) A)
constexpr int kLetters = QTextFormat::UserProperty + 40;

int columns(const QString &indent) { int n = 0; for (const QChar c : indent) n += c == '\t' ? 4 - n % 4 : 1; return n; }

struct Line {
    QString indent, mark, delimiter, space, box, rest;
    bool item = false, ordered = false, letter = false, fixed = false, first = false, moved = false;
    int width = 0;
    int value() const { return letter ? mark[0].toLower().unicode() - 'a' + 1 : mark.toInt(); }
    void setValue(int n)
    {
        if (!letter) mark = QString::number(n);
        else if (n <= 26) mark = QChar(ushort((mark[0].isUpper() ? 'A' : 'a') + n - 1)); // ponytail: ends at z
    }
    QString prefix() const { return indent + mark + delimiter + space + box; }
    QString text() const { return prefix() + rest; }
    bool like(const Line &o) const { return width == o.width && ordered == o.ordered && letter == o.letter && delimiter == o.delimiter && (!letter || mark[0].isUpper() == o.mark[0].isUpper()); }
};

const Re &itemMarks()
{
    static const Re re(R"(^(\s*)(?:([-*+])|(\d{1,9}|[A-Za-z])([.)]))(\s+|$)(\[[ xX]\](?:\s+|$))?(.*)$)");
    return re;
}

QList<Line> parse(const QString &markdown)
{
    static const Re rule(R"(^ {0,3}(?:(?:\*\s*){3,}|(?:-\s*){3,})$)");
    const QStringList raw = markdown.split('\n'), numbered = lettersToNumbers(markdown).split('\n');
    QList<Line> out;
    Markdown::Fence fence;
    for (qsizetype i = 0; i < raw.size(); ++i) {
        Line l;
        const auto m = itemMarks().match(raw[i]);
        const bool letter = m.hasMatch() && m.capturedLength(3) == 1 && m.capturedView(3)[0].isLetter();
        if (!fence.inside(raw[i]) && m.hasMatch() && !rule.match(raw[i]).hasMatch() && (!letter || raw[i] != numbered[i])) {
            l.item = true;
            l.ordered = m.capturedLength(3) > 0;
            l.letter = letter;
            l.indent = m.captured(1);
            l.mark = l.ordered ? m.captured(3) : m.captured(2);
            l.delimiter = m.captured(4);
            l.space = m.captured(5);
            l.box = m.captured(6);
            l.rest = m.captured(7);
        } else {
            l.rest = raw[i];
            const auto text = std::find_if(raw[i].cbegin(), raw[i].cend(), [](QChar c) { return !c.isSpace(); });
            l.indent = raw[i].left(text - raw[i].cbegin());
            l.rest.remove(0, l.indent.size());
        }
        l.width = columns(l.indent);
        out << l;
    }
    return out;
}

// Finds the list that each item belongs to: what(line, the item before it there, or null).
template <typename What> void walk(QList<Line> &lines, const What &what)
{
    QList<qsizetype> open; // the last item at each depth
    bool blank = false;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        Line &l = lines[i];
        if (!l.item) {
            const bool nothing = l.rest.isEmpty();
            if (!nothing && blank && l.width == 0) open.clear(); // a paragraph of its own
            blank = nothing;
            continue;
        }
        blank = false;
        while (!open.isEmpty() && lines[open.last()].width > l.width) open.removeLast();
        const bool goesOn = !open.isEmpty() && l.like(lines[open.last()]);
        what(l, goesOn ? &lines[open.last()] : nullptr);
        if (!open.isEmpty() && lines[open.last()].width == l.width) open.removeLast();
        open << i;
    }
}

void survey(QList<Line> &lines)
{
    walk(lines, [](Line &l, Line *before) {
        l.first = !before;
        // "1. 1. 1." is a way to write a list as well: it stays so.
        if (before && l.ordered) { if (before->first) before->fixed = l.value() == before->value(); l.fixed = before->fixed; }
    });
}

// From that line on, every list counts up, and one that begins there because of a change begins at 1.
void count(QList<Line> &lines, qsizetype from)
{
    walk(lines, [&](Line &l, Line *before) {
        if (!l.ordered || &l - lines.data() < from) return;
        if (before) { l.fixed = before->fixed; l.setValue(before->value() + (before->fixed ? 0 : 1)); }
        else if (!l.first || l.moved) l.setValue(1);
    });
}

struct Place { qsizetype line; qsizetype back; }; // back: characters to the line's end
Place place(const QList<Line> &lines, qsizetype at)
{
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const qsizetype size = lines[i].text().size();
        if (at <= size || i == lines.size() - 1) return {i, size - qMin(at, size)};
        at -= size + 1;
    }
    return {0, 0};
}

Edit result(const QString &old, const QList<Line> &lines, Place a, Place b)
{
    QString now;
    int at[2] = {0, 0};
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (i) now += '\n';
        const QString text = lines[i].text();
        if (a.line == i) at[0] = int(now.size() + qMax<qsizetype>(0, text.size() - a.back));
        if (b.line == i) at[1] = int(now.size() + qMax<qsizetype>(0, text.size() - b.back));
        now += text;
    }
    // Only what differs, so that undoing and the colours have little to do.
    qsizetype start = 0, end = 0;
    const qsizetype least = qMin(old.size(), now.size());
    while (start < least && old[start] == now[start]) ++start;
    while (end < least - start && old[old.size() - 1 - end] == now[now.size() - 1 - end]) ++end;
    return {true, int(start), int(old.size() - start - end), now.mid(start, now.size() - start - end), at[0], at[1]};
}

// Items from first to last, with all that is below the last. False if there is no room that way.
bool shift(QList<Line> &lines, qsizetype first, qsizetype last, int by)
{
    const int width = lines[first].width;
    qsizetype above = -1, like = -1; // the item that these go under, or that they hang under now
    int target = -1;
    for (qsizetype i = first - 1; i >= 0 && above < 0; --i) {
        const Line &l = lines[i];
        if (!l.item) { if (!l.rest.isEmpty() && l.width == 0 && i + 1 < first && lines[i + 1].rest.isEmpty()) break; continue; }
        if (by > 0 && l.width > width) { if (target < 0 || l.width < target) { target = l.width; like = i; } } // it has some already: beside them
        else if (by > 0 ? l.width == width : l.width < width) above = i;
        else if (by > 0) return false; // the first one below its parent
    }
    if (by > 0) {
        if (above < 0) return false;
        // At least as far as the text of the item above, else it would not be below it.
        if (target < 0) target = width + qMax(4, int(lines[above].mark.size() + lines[above].delimiter.size()) + 1);
    } else {
        if (width == 0) return false;
        target = above < 0 ? 0 : lines[above].width;
        like = above;
    }
    for (qsizetype i = last + 1; i < lines.size() && (lines[i].rest.isEmpty() ? !lines[i].item : lines[i].width > lines[last].width); ++i) last = i;
    const int delta = target - width;
    for (qsizetype i = first; i <= last; ++i) {
        Line &l = lines[i];
        if (!l.item && l.rest.isEmpty()) continue;
        l.moved = l.item && l.width <= width;
        if (l.moved && like >= 0) { // bullets among bullets, numbers among numbers
            const Line &o = lines[like];
            l.mark = o.mark; l.delimiter = o.delimiter; l.ordered = o.ordered; l.letter = o.letter;
        }
        l.width = qMax(0, l.width + delta);
        l.indent = QString(l.width, ' ');
    }
    return true;
}
}

QString lettersToNumbers(const QString &markdown)
{
    static const Re letterItem(R"(^(\s*)([A-Za-z])([.)])(\s+|$)(\[[ xX]\]\s+)?(.*)$)");
    static const Re quick(R"((?:^|\n)\s*[aA][.)](?:\s|$))");
    if (!quick.match(markdown).hasMatch()) return markdown;
    QStringList lines = markdown.split('\n');
    struct Open { int width; ushort letter; QChar delimiter, written; };
    QList<Open> open;
    QHash<int, QChar> numbers; // the sign after the last number at each width
    Markdown::Fence fence;
    bool list = false, blank = true;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (fence.inside(lines[i])) { blank = false; continue; }
        if (lines[i].trimmed().isEmpty()) { blank = true; continue; }
        const auto m = letterItem.match(lines[i]);
        const bool other = !m.hasMatch() && itemMarks().match(lines[i]).hasMatch();
        const int width = columns(m.hasMatch() ? m.captured(1) : lines[i].left(lines[i].indexOf(lines[i].trimmed())));
        if (other) {
            while (!open.isEmpty() && open.last().width >= width) open.removeLast();
            list = true;
            if (const QString d = itemMarks().match(lines[i]).captured(4); !d.isEmpty()) numbers[width] = d[0];
        } else if (!m.hasMatch()) {
            if (blank && width == 0) { open.clear(); numbers.clear(); list = false; }
        } else {
            const ushort letter = m.capturedView(2)[0].unicode();
            const QChar delimiter = m.capturedView(3)[0];
            while (!open.isEmpty() && open.last().width > width) open.removeLast();
            const bool goesOn = !open.isEmpty() && open.last().width == width && open.last().delimiter == delimiter && open.last().letter + 1 == letter;
            bool begins = letter == 'a' && (width < 4 || list);
            if (letter == 'A' && (width < 4 || list))
                for (qsizetype j = i + 1; j < lines.size() && !begins; ++j) {
                    const auto next = letterItem.match(lines[j]);
                    if (next.hasMatch() && columns(next.captured(1)) == width) { begins = next.captured(2) == "B" && next.capturedView(3)[0] == delimiter; break; }
                    if (!lines[j].trimmed().isEmpty() && !lines[j][0].isSpace()) break;
                }
            if (goesOn || begins) {
                // Numbers right before or after with the same sign would be the same list.
                QChar written = goesOn ? open.last().written : delimiter;
                if (!goesOn) {
                    QChar beside = numbers.value(width);
                    for (qsizetype j = i + 1; j < lines.size() && beside.isNull(); ++j) {
                        const auto next = itemMarks().match(lines[j]);
                        if (next.hasMatch() ? columns(next.captured(1)) < width : !lines[j].trimmed().isEmpty() && !lines[j][0].isSpace()) break;
                        if (next.hasMatch() && columns(next.captured(1)) == width && !next.captured(4).isEmpty() && next.capturedView(3)[0].isDigit()) beside = next.capturedView(4)[0];
                    }
                    if (beside == written) written = written == '.' ? ')' : '.';
                }
                if (!open.isEmpty() && open.last().width == width) open.removeLast();
                open << Open{width, letter, delimiter, written};
                numbers[width] = written;
                list = true;
                const bool upper = letter < 'a';
                lines[i] = m.captured(1) + QString::number(letter - (upper ? 'A' : 'a') + 1) + written + (m.capturedLength(4) ? m.captured(4) : QString(" ")) + m.captured(5) + kSigns[(upper ? 1 : 0) + (delimiter == ')' ? 2 : 0)] + ' ' + m.captured(6);
            }
        }
        blank = false;
    }
    return lines.join('\n');
}

bool ordered(const QTextListFormat &f) { return f.style() <= QTextListFormat::ListDecimal; } // the bullets are -1 to -3
int letters(const QTextListFormat &f) { return f.intProperty(kLetters); }
void setLetters(QTextListFormat &f, int first)
{
    if (first) f.setProperty(kLetters, first);
    else f.clearProperty(kLetters);
}

void dress(QTextDocument *doc)
{
    QTextCursor edit(doc);
    edit.beginEditBlock();
    struct Open { int level; bool ordered; int look; }; // look: 0 to 2, the next one in takes the next
    QList<Open> open;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        QTextList *list = b.textList();
        if (!list) { if (b.blockFormat().indent() == 0) open.clear(); continue; }
        QTextListFormat f = list->format();
        const QString text = b.text();
        for (int sign = 0; sign < 4; ++sign)
            if (const auto at = text.indexOf(kSigns[sign]); at >= 0 && at < 4) {
                setLetters(f, sign % 2 ? 'A' : 'a');
                f.setNumberSuffix(sign < 2 ? "." : ")");
                QTextCursor c(b);
                c.setPosition(b.position() + int(at));
                c.deleteChar();
                if (b.text().mid(at, 1) == " ") c.deleteChar();
            }
        const int level = f.indent();
        while (!open.isEmpty() && open.last().level >= level) open.removeLast();
        const bool counts = ordered(f);
        int depth = letters(f) ? 1 : 0;
        for (auto o = open.crbegin(); o != open.crend() && !letters(f); ++o) if (o->ordered == counts) { depth = (o->look + 1) % 3; break; }
        open << Open{level, counts, depth};
        if (letters(f)) f.setStyle(letters(f) == 'a' ? QTextListFormat::ListLowerAlpha : QTextListFormat::ListUpperAlpha);
        else if (counts) f.setStyle(depth == 0 ? QTextListFormat::ListDecimal : depth == 1 ? QTextListFormat::ListLowerAlpha : QTextListFormat::ListLowerRoman);
        else f.setStyle(depth == 0 ? QTextListFormat::ListDisc : depth == 1 ? QTextListFormat::ListCircle : QTextListFormat::ListSquare);
        if (f != list->format()) list->setFormat(f);
    }
    edit.endEditBlock();
}

Edit enter(const QString &old, int from, int to)
{
    const QString markdown = QString(old).remove(from, to - from);
    auto lines = parse(markdown);
    survey(lines);
    const Place at = place(lines, from);
    Line &l = lines[at.line];
    if (!l.item || at.back > l.rest.size()) return {}; // in front of the text: that moves the whole item down
    if (l.rest.trimmed().isEmpty()) { // nothing in it: out of this list
        if (shift(lines, at.line, at.line, -1)) count(lines, at.line);
        else l = Line();
        return result(old, lines, {at.line, 0}, {at.line, 0});
    }
    Line next = l;
    next.rest = l.rest.right(at.back);
    while (!next.rest.isEmpty() && next.rest[0].isSpace()) next.rest.remove(0, 1);
    next.first = false;
    if (!l.box.isEmpty()) next.box = "[ ] ";
    l.rest.chop(at.back);
    const qsizetype back = next.rest.size();
    lines.insert(at.line + 1, next);
    count(lines, at.line + 1);
    return result(old, lines, {at.line + 1, back}, {at.line + 1, back});
}

Edit indent(const QString &markdown, int from, int to, int by)
{
    auto lines = parse(markdown);
    survey(lines);
    const Place a = place(lines, from), b = place(lines, to);
    if (!lines[a.line].item) return {};
    if (shift(lines, a.line, b.line, by)) count(lines, a.line);
    return result(markdown, lines, a, b);
}

Edit restart(const QString &markdown, int at)
{
    auto lines = parse(markdown);
    survey(lines);
    const Place p = place(lines, at);
    if (!lines[p.line].item || !lines[p.line].ordered) return {};
    // Markdown starts a new list where the sign after the number changes; Joplin follows that, too.
    const Line was = lines[p.line];
    bool on = false; // begins here already, right after another: go on with that one
    for (qsizetype i = p.line - 1; was.first && i >= 0 && (lines[i].item || lines[i].rest.isEmpty() || lines[i].width > 0); --i)
        if (lines[i].item && lines[i].width <= was.width) { on = lines[i].width == was.width && lines[i].ordered && lines[i].letter == was.letter; break; }
    const bool only = was.first && !on; // nothing before it: just count from 1
    for (qsizetype i = p.line; i < lines.size(); ++i) {
        Line &l = lines[i];
        if (!l.item) { if (!l.rest.isEmpty() && l.width == 0 && lines[i - 1].rest.isEmpty()) break; continue; }
        if (l.width < was.width || (l.width == was.width && !l.like(was))) break;
        if (l.width == was.width && !only) l.delimiter = was.delimiter == "." ? ")" : ".";
    }
    lines[p.line].moved = true;
    count(lines, p.line);
    return result(markdown, lines, p, p);
}
}

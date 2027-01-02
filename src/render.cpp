#include "render.h"
#include "lists.h"
#include "markdown.h"
#include <QCoreApplication>
#include <QFile>
#include <QFontDatabase>
#include <QHash>
#include <QImageReader>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>
#include <QTextTable>
#include <QUrl>

// First the source is rewritten into Markdown that Qt reads, with marks where it has no word for
// something; then the marks in the finished document become formats. They are Unicode noncharacters,
// which no text may contain, so nothing a person writes can be mistaken for one.
namespace {
using Re = QRegularExpression;
constexpr QChar Open(0xFDD2), Number(0xFDD3), Close(0xFDD4), Block(0xFDD5), BlockEnd(0xFDD6), Break(0xFDD7);
constexpr auto Ci = Re::CaseInsensitiveOption;

const QHash<QString, QString> &emoji()
{
    static const auto all = [] {
        QHash<QString, QString> out;
        QFile f(":/qt/qml/Qroku/data/emoji/shortcodes.tsv");
        if (f.open(QIODevice::ReadOnly))
            for (const QByteArray &line : f.readAll().split('\n'))
                if (const auto tab = line.indexOf('\t'); tab > 0) out.insert(QString::fromUtf8(line.first(tab)), QString::fromUtf8(line.mid(tab + 1)));
        return out;
    }();
    return all;
}

QString slug(const QString &heading)
{
    static const Re drop("[^\\w\\- ]", Re::UseUnicodePropertiesOption);
    return heading.trimmed().toLower().remove(drop).replace(' ', '-');
}

struct Callout { const char *name, *title, *icon; QRgb light, dark; };
const Callout kCallouts[] = {
    {"note", QT_TRANSLATE_NOOP("Markdown", "Note"), "ℹ️", 0xff0969da, 0xff58a6ff}, {"tip", QT_TRANSLATE_NOOP("Markdown", "Tip"), "💡", 0xff1a7f37, 0xff3fb950},
    {"important", QT_TRANSLATE_NOOP("Markdown", "Important"), "💬", 0xff8250df, 0xffa371f7}, {"warning", QT_TRANSLATE_NOOP("Markdown", "Warning"), "⚠️", 0xff9a6700, 0xffd29922},
    {"caution", QT_TRANSLATE_NOOP("Markdown", "Caution"), "🛑", 0xffcf222e, 0xfff85149}, {"success", QT_TRANSLATE_NOOP("Markdown", "Success"), "✅", 0xff1a7f37, 0xff3fb950},
    {"question", QT_TRANSLATE_NOOP("Markdown", "Question"), "❓", 0xff9a6700, 0xffd29922}, {"example", QT_TRANSLATE_NOOP("Markdown", "Example"), "📋", 0xff8250df, 0xffa371f7},
    {"quote", QT_TRANSLATE_NOOP("Markdown", "Quote"), "❝", 0xff656d76, 0xff8b949e},
};
int callout(QString type)
{
    static const QHash<QString, QString> same{{"info", "note"}, {"abstract", "note"}, {"summary", "note"}, {"todo", "note"}, {"hint", "tip"}, {"attention", "warning"},
        {"danger", "caution"}, {"error", "caution"}, {"failure", "caution"}, {"bug", "caution"}, {"check", "success"}, {"done", "success"}, {"help", "question"}, {"faq", "question"}, {"cite", "quote"}};
    type = same.value(type.toLower(), type.toLower());
    for (int i = 0; i < int(std::size(kCallouts)); ++i) if (type == kCallouts[i].name) return i;
    return 0;
}

class Source {
public:
    Source(const QString &body, const Markdown::Look &look) : m_look(look)
    {
        static const Re marks("[\\x{FDD0}-\\x{FDEF}]");
        m_in = QString(body).remove(marks).remove('\r').split('\n');
    }
    QList<QTextCharFormat> formats; // what Open <n> Number stands for

    QString rewrite()
    {
        frontMatter();
        scan();
        comments();
        QStringList out;
        bool centred = false, folded = false;
        for (int i = 0; i < m_in.size(); ++i) {
            QString l = m_in[i];
            if (m_kind[i] == Gone) continue;
            if (m_kind[i] == Code) { if (!folded) out << l; continue; }
            const QString t = l.trimmed();
            if (t.isEmpty()) { m_html = false; if (!folded) out << l; continue; }

            // <details>, <summary>, centring: tags on lines of their own
            static const Re details("^\\s*<details(\\s+open(?:\\s*=[^>]*)?)?\\s*>\\s*", Ci), summary("^\\s*<summary[^>]*>(.*?)(?:</summary>|$)", Ci);
            static const Re centre("^\\s*<(?:center|(?:div|p)\\s[^>]*(?:align\\s*=\\s*[\"']?center|text-align:\\s*center)[^>]*)>\\s*", Ci), uncentre("\\s*</(?:center|div|p)>\\s*$", Ci);
            if (const auto m = details.match(l); m.hasMatch()) {
                m_fold = i;
                m_shut = m_look.screen && m.captured(1).isEmpty() != m_look.toggled.contains(i);
                l = l.mid(m.capturedEnd());
                if (l.isEmpty()) continue;
            }
            if (const auto m = summary.match(l); m.hasMatch() && m_fold >= 0) {
                const QString sign = m_shut ? "▸" : "▾", title = inlines(m.captured(1));
                out << "" << (m_look.screen ? "[" + sign + "](qroku-fold:" + QString::number(m_fold) + ") " : sign + ' ') + "**" + title + "**" << "";
                folded = m_shut;
                l = l.mid(m.capturedEnd());
                if (l.trimmed().isEmpty()) continue;
            }
            static const Re undetails("</details>\\s*", Ci);
            if (const auto m = undetails.match(l); m.hasMatch() && m_fold >= 0) {
                const QString before = folded ? QString() : l.first(m.capturedStart());
                m_fold = -1;
                folded = m_shut = false;
                if (!before.isEmpty()) out << inlines(before);
                out << "" << l.mid(m.capturedEnd());
                continue;
            }
            if (folded) continue;
            bool last = false;
            if (const auto m = centre.match(l); m.hasMatch()) { centred = true; l = l.mid(m.capturedEnd()); }
            if (centred) if (const auto m = uncentre.match(l); m.hasMatch()) { last = true; l.truncate(m.capturedStart()); }
            if (centred && l.trimmed().isEmpty()) { out << ""; centred = !last; continue; }

            static const Re html("^ {0,3}<(?:/?(?:address|article|aside|blockquote|body|dd|div|dl|dt|fieldset|figure|footer|form|h[1-6]|head|header|hr|html|li|main|nav|ol|p|pre|script|section|style|table|tbody|td|tfoot|th|thead|title|tr|ul)\\b|[!?])", Ci);
            if (!centred && (m_html || html.match(l).hasMatch())) { m_html = true; out << l; continue; }

            static const Re toc("^\\s*\\[(?:TOC|\\[toc\\])\\]\\s*$", Ci);
            if (toc.match(l).hasMatch()) { out << "" << contents() << ""; continue; }
            if (t.startsWith("$$")) { mathBlock(i, out); continue; }

            static const Re note("^(\\s*(?:>\\s*)+)\\[!([\\w-]+)\\][+-]?[ \\t]*(.*)$"), bangs("^!!!\\s+([\\w-]+)(?:\\s+\"([^\"]*)\")?\\s*$");
            if (const auto m = note.match(l); m.hasMatch()) {
                title(out, m.captured(1), m.captured(2), m.captured(3));
                continue;
            }
            if (const auto m = bangs.match(l); m.hasMatch()) {
                title(out, "> ", m.captured(1), m.captured(2));
                for (int j = i + 1; j < m_in.size() && (m_in[j].trimmed().isEmpty() || m_in[j].startsWith("    ") || m_in[j].startsWith('\t')); ++j) {
                    const QString in = m_in[j].startsWith('\t') ? m_in[j].mid(1) : m_in[j].mid(4);
                    m_in[j] = "> " + in;
                    m_kind[j] = Text;
                }
                out << ">";
                continue;
            }

            static const Re definition("^\\s{0,3}:\\s+(.*)$");
            if (const auto m = definition.match(l); m.hasMatch() && !out.isEmpty()) {
                QString &term = out.last();
                if (term.endsWith(Break)) { term.chop(2); term = block('t') + term; }
                out << "" << block('d') + inlines(m.captured(1)) + (follows(i) ? QString(' ') + Break : QString());
                continue;
            }

            static const Re box(R"(^(\s*(?:>\s*)*(?:[-*+]|\d+[.)])\s+)\[([ xX])\](?=\s))"), prefix(R"(^\s*(?:>\s*|(?:[-*+]|\d+[.)])\s+|#{1,6}\s+)*)");
            QString lead;
            if (const auto m = box.match(l); m.hasMatch()) {
                const QString sign = QString(m.captured(2) == " " ? u'☐' : u'☑') + QChar(0xFE0E); // the plain sign, not the emoji
                lead = m.captured(1) + (m_look.screen ? '[' + sign + "](qroku-check:" + QString::number(i) + ')' : sign);
                l = l.mid(m.capturedEnd());
            } else {
                lead = prefix.match(l).captured();
                l = l.mid(lead.size());
            }
            if (centred) lead += block('c');
            static const Re id("\\s*\\{#([\\w:.-]+)\\}\\s*#*\\s*$");
            if (lead.contains('#')) if (const auto m = id.match(l); m.hasMatch()) { l.truncate(m.capturedStart()); lead += block('i', m.captured(1)); }
            if (m_kind[i] == Row) { out << lead + inlines(l); continue; }
            if (follows(i)) { // "\\" or two spaces at the end say the same
                while (l.endsWith(' ')) l.chop(1);
                if (l.endsWith('\\') && !l.endsWith("\\\\")) l.chop(1);
                l += QString(' ') + Break; // the space: or "(x)**" would end nothing, with a sign right after it
            }
            out << lead + inlines(l);
            if (last) { centred = false; out << ""; }
        }
        for (int n = 0; n < m_used.size(); ++n) {
            if (n == 0) out << "" << "***";
            const QString name = m_used[n], text = m_footnotes[name];
            m_abbr = false;
            out << "" << block('f', "fn-" + name) + QString::number(n + 1) + ". " + inlines(text) + (m_look.screen ? " [↩](#fnref-" + name + ")" : QString());
        }
        return out.join('\n');
    }

private:
    enum Kind { Text, Code, Row, Gone };

    static QString block(QChar kind, const QString &value = {}) { return QString(Block) + kind + value + BlockEnd; }
    QString mark(const QTextCharFormat &f, const QString &text)
    {
        formats << f;
        return Open + QString::number(formats.size() - 1) + Number + text + Close;
    }
    // Does the paragraph go on after this line? Then the line's end shows, as in Joplin.
    bool follows(int i) const
    {
        static const Re single(R"(^\s*(?:>\s*)*(?:#{1,6}\s|(?:[-*_]\s*){3,}$|=+\s*$))");
        if (i + 1 >= m_in.size() || single.match(m_in[i]).hasMatch() || single.match(m_in[i + 1]).hasMatch()) return false;
        static const Re nothing("^[\\s>]*$"); // but quote marks
        return m_kind[i + 1] == Text && !nothing.match(m_in[i + 1]).hasMatch() && !nothing.match(m_in[i]).hasMatch();
    }

    void frontMatter()
    {
        m_kind.fill(Text, m_in.size());
        if (m_in.isEmpty() || (m_in[0].trimmed() != "---" && m_in[0].trimmed() != "+++")) return;
        static const Re field("^(?:[\\w-]+\\s*[:=]|\\s+\\S|-\\s|#|\\[|\\s*$)");
        const QString end = m_in[0].trimmed();
        for (int i = 1; i < m_in.size(); ++i) {
            if (m_in[i].trimmed() == end) {
                if (i > 1) for (int j = 0; j <= i; ++j) m_kind[j] = Gone;
                return;
            }
            if (!field.match(m_in[i]).hasMatch()) return;
        }
    }

    // What each line is, and the definitions that may stand anywhere.
    void scan()
    {
        static const Re footnote("^ {0,3}\\[\\^([^\\]\\s]+)\\]:\\s*(.*)$"), abbreviation("^\\*\\[([^\\]]+)\\]:\\s*(.*)$"), item("^\\s*(?:[-*+]|\\d+[.)])\\s"),
            delimiter("^\\s*(?:>\\s*)*\\|?\\s*:?-+:?\\s*(?:\\|\\s*:?-+:?\\s*)*\\|?\\s*$"), reference("^ {0,3}\\[[^\\]^]+\\]:\\s*\\S"), quoted("^\\s*(?:>\\s?)*");
        Markdown::Fence fence;
        bool list = false, blank = true, indented = false;
        for (int i = 0; i < m_in.size(); ++i) {
            if (m_kind[i] == Gone) continue;
            const QString &l = m_in[i];
            const bool deep = l.startsWith("    ") || l.startsWith('\t');
            const bool was = fence.open();
            if (fence.inside(QString(l).remove(0, quoted.match(l).capturedLength() * l.trimmed().startsWith('>')))) {
                static const Re mermaid("^([ >]*(?:`{3,}|~{3,}) *mermaid)(?=\\s*$)", Re::CaseInsensitiveOption);
                if (!was) m_in[i].replace(mermaid, "\\1-" + QString::number(i)); // or two of them in a row would look like one
                m_kind[i] = Code;
                blank = indented = false;
                continue;
            }
            if (l.trimmed().isEmpty()) { blank = true; continue; }
            if (deep && !list && (blank || indented)) { m_kind[i] = Code; indented = true; blank = false; continue; }
            indented = false;
            if (item.match(l).hasMatch()) list = true;
            else if (!deep && blank && !l.startsWith(' ')) list = false;
            if (const auto m = footnote.match(l); m.hasMatch()) {
                QString text = m.captured(2);
                m_kind[i] = Gone;
                for (int j = i + 1; j < m_in.size() && (m_in[j].startsWith("  ") || m_in[j].startsWith('\t')) && !m_in[j].trimmed().isEmpty(); ++j) { text += ' ' + m_in[j].trimmed(); m_kind[j] = Gone; i = j; }
                m_footnotes.insert(m.captured(1), text);
            } else if (const auto a = abbreviation.match(l); a.hasMatch()) {
                m_abbreviations.insert(a.captured(1), a.captured(2).trimmed());
                m_kind[i] = Gone;
            } else if (reference.match(l).hasMatch()) {
                m_kind[i] = Row;
            } else if (i + 1 < m_in.size() && l.contains('|') && m_in[i + 1].contains('-') && m_in[i + 1].contains('|') && delimiter.match(m_in[i + 1]).hasMatch()) {
                for (; i < m_in.size() && !m_in[i].trimmed().isEmpty(); ++i) m_kind[i] = Row;
                blank = true;
                continue;
            }
            blank = false;
        }
    }

    void comments()
    {
        bool in = false;
        for (int i = 0; i < m_in.size(); ++i) {
            if (m_kind[i] == Code && !in) continue;
            QString &l = m_in[i];
            const bool was = !l.trimmed().isEmpty();
            for (qsizetype at = 0;;) {
                if (in) {
                    const auto end = l.indexOf("-->", at);
                    l.remove(at, end < 0 ? l.size() : end + 3 - at);
                    if (end < 0) break;
                    in = false;
                }
                const auto from = l.indexOf("<!--", at);
                if (from < 0) break;
                if (l.first(from).count('`') % 2) { at = from + 4; continue; } // in `code`
                at = from;
                in = true;
                if (l.indexOf("-->", from) < 0 && !std::any_of(m_in.cbegin() + i + 1, m_in.cend(), [](const QString &s) { return s.contains("-->"); })) { in = false; at = from + 4; }
            }
            if (was && l.trimmed().isEmpty()) m_kind[i] = Gone;
        }
    }

    QStringList contents()
    {
        static const Re heading("^ {0,3}(#{1,6})\\s+(.*?)\\s*#*\\s*$"), id("\\s*\\{#([\\w:.-]+)\\}$"), plain("[*_`~=\\[\\]]|\\([^)]*\\)");
        struct Entry { int level; QString text, to; };
        QList<Entry> all;
        int top = 6;
        QHash<QString, int> seen;
        for (int i = 0; i < m_in.size(); ++i) {
            if (m_kind[i] != Text) continue;
            const auto m = heading.match(m_in[i]);
            if (!m.hasMatch()) continue;
            QString text = m.captured(2), to;
            if (const auto a = id.match(text); a.hasMatch()) { to = a.captured(1); text.truncate(a.capturedStart()); }
            text.remove(plain);
            if (to.isEmpty()) { to = slug(text); if (const int n = seen[to]++) to += '-' + QString::number(n); }
            top = qMin(top, int(m.capturedLength(1)));
            all << Entry{int(m.capturedLength(1)), text, to};
        }
        QStringList out;
        for (const Entry &e : std::as_const(all)) out << QString("  ").repeated(e.level - top) + "- [" + e.text + "](#" + QString::fromLatin1(QUrl::toPercentEncoding(e.to)) + ')';
        return out;
    }

    void title(QStringList &out, const QString &quote, const QString &type, const QString &own)
    {
        const int n = callout(type);
        const QString name = own.trimmed().isEmpty() ? QCoreApplication::translate("Markdown", kCallouts[n].title) : inlines(own.trimmed());
        out << (quote.contains('>') && !out.isEmpty() && !out.last().trimmed().isEmpty() && !out.last().startsWith('>') ? QString() : quote.trimmed())
            << quote.trimmed() + ' ' + block('q', QString::number(n)) + QString::fromUtf8(kCallouts[n].icon) + ' ' + name << quote.trimmed();
    }

    void mathBlock(int &i, QStringList &out)
    {
        QString tex = m_in[i].trimmed().mid(2);
        int end = i;
        while (!tex.contains("$$") && end + 1 < m_in.size()) tex += '\n' + m_in[++end];
        const auto close = tex.indexOf("$$");
        if (close < 0) { out << m_in[i]; return; }
        i = end;
        out << "";
        for (const QString &row : tex.first(close).split(Re("\\\\\\\\|\\n(?=\\s*\\n)"))) if (!row.trimmed().isEmpty()) out << block('c') + formula(row) << "";
    }
    QString formula(const QString &tex)
    {
        QTextCharFormat italic;
        italic.setFontItalic(true);
        QString text;
        // Its marks for raised and lowered text, and everything Markdown would read as its own.
        for (const QChar c : Markdown::math(tex)) {
            if (c == u'\x01' || c == u'\x02') {
                QTextCharFormat f;
                f.setVerticalAlignment(c == u'\x01' ? QTextCharFormat::AlignSuperScript : QTextCharFormat::AlignSubScript);
                formats << f;
                text += Open + QString::number(formats.size() - 1) + Number;
            } else if (c == u'\x03') text += Close;
            else if (QStringLiteral("\\`*_{}[]()#+-.!|<>&~$").contains(c)) text += QString("\\") + c;
            else text += c;
        }
        return mark(italic, text);
    }

    // One line: everything outside of code, links' targets and tags.
    QString inlines(const QString &s)
    {
        static const Re web("\\G<(?:https?|mailto|ftp):[^>\\s]*>|\\G<[^>\\s@]+@[^>\\s]+>", Ci), bare("\\Ghttps?://[^\\s<>]+", Ci), target("\\G\\]\\([^()\\s]*(?:\\([^()\\s]*\\)[^()\\s]*)*(?:\\s+(?:\"[^\"]*\"|'[^']*'))?\\)");
        static const Re escaped(R"(\G!\[((?:\\.|[^\[\]\\\n])*\\[\[\]](?:\\.|[^\[\]\\\n])*)(?=\]\())");
        static const Re code("\\G:([\\w+-]+):"), foot("\\G\\[\\^([^\\]\\s]+)\\]"), tag("\\G<(/?)([a-zA-Z][a-zA-Z0-9]*)((?:\\s[^<>]*)?)/?>"), word("\\G[\\p{L}\\p{N}_]+", Re::UseUnicodePropertiesOption);
        QString out;
        QStringList open; // HTML tags not closed yet
        for (qsizetype i = 0; i < s.size();) {
            const QChar c = s[i];
            const auto take = [&](const Re &re) { return re.match(s, i); };
            if (c == '\\' && i + 1 < s.size()) { out += s.mid(i, 2); i += 2; continue; }
            if (c == '`') {
                qsizetype n = 1;
                while (i + n < s.size() && s[i + n] == '`') ++n;
                qsizetype end = i + n;
                while ((end = s.indexOf(QString(n, '`'), end)) >= 0 && ((end + n < s.size() && s[end + n] == '`') || s[end - 1] == '`')) ++end;
                const qsizetype to = end < 0 ? i + n : end + n;
                out += s.mid(i, to - i);
                i = to;
                continue;
            }
            if (c == '<') {
                if (const auto m = take(web); m.hasMatch()) { out += m.captured(); i = m.capturedEnd(); continue; }
                if (const auto m = take(tag); m.hasMatch() && html(m, open, out)) { i = m.capturedEnd(); continue; }
            }
            if (c == '!' && s.mid(i, 4) == "![](") { out += "![\u2060"; i += 2; continue; } // Qt drops a picture without a description
            if (c == '!') if (const auto m = take(escaped); m.hasMatch()) { out += "![" + m.captured(1).remove(Re("[\\[\\]\\\\]")); i = m.capturedEnd(1); continue; } // nor one with an escaped bracket in it
            if (c == ']') if (const auto m = take(target); m.hasMatch()) { out += m.captured(); i = m.capturedEnd(); continue; }
            if (c == 'h') if (const auto m = take(bare); m.hasMatch()) { // Qt would strike ~this~ out in it
                const QString url = m.captured();
                out += url.contains('~') && !out.endsWith('[') ? '<' + url + '>' : url;
                i = m.capturedEnd();
                continue;
            }
            if (c == '[') if (const auto m = take(foot); m.hasMatch() && m_footnotes.contains(m.captured(1))) {
                const QString name = m.captured(1);
                const bool first = !m_used.contains(name);
                if (first) m_used << name;
                QTextCharFormat f;
                f.setVerticalAlignment(QTextCharFormat::AlignSuperScript);
                if (first) f.setAnchorNames({"fnref-" + name});
                const QString n = QString::number(m_used.indexOf(name) + 1);
                out += mark(f, "[" + n + "](#fn-" + name + ")");
                i = m.capturedEnd();
                continue;
            }
            if (c == ':') if (const auto m = take(code); m.hasMatch() && emoji().contains(m.captured(1))) { out += emoji()[m.captured(1)]; i = m.capturedEnd(); continue; }
            if (c == '$' && i + 1 < s.size() && !s[i + 1].isSpace() && s[i + 1] != '$') {
                qsizetype end = i + 1;
                do end = s.indexOf('$', end + 1); while (end > 0 && s[end - 1] == '\\');
                if (end > 0 && !s[end - 1].isSpace() && (end + 1 == s.size() || !s[end + 1].isDigit())) { out += formula(s.mid(i + 1, end - i - 1)); i = end + 1; continue; }
            }
            // ==marked==, H~2~O and x^2^; ~~ is Qt's.
            if (c == '=' || c == '~' || c == '^') {
                qsizetype n = 1;
                while (i + n < s.size() && s[i + n] == c) ++n;
                const int want = c == '=' ? 2 : 1;
                if (n == want && i + n < s.size() && !s[i + n].isSpace()) {
                    const qsizetype end = s.indexOf(QString(want, c), i + n + 1);
                    const QString in = end < 0 ? QString() : s.mid(i + n, end - i - n);
                    static const Re space("\\s");
                    if (end > 0 && !in.back().isSpace() && (end + want >= s.size() || s[end + want] != c) && (c == '=' || !in.contains(space))) {
                        QTextCharFormat f;
                        if (c == '=') f = marker();
                        else f.setVerticalAlignment(c == '~' ? QTextCharFormat::AlignSubScript : QTextCharFormat::AlignSuperScript);
                        out += mark(f, inlines(in));
                        i = end + want;
                        continue;
                    }
                }
                out += c == '~' && n == 1 ? QString("\\~") : s.mid(i, n); // Qt would strike ~this~ out
                i += n;
                continue;
            }
            if (const auto m = take(word); m.hasMatch()) {
                const QString w = m.captured();
                if (m_abbr && m_look.screen && m_abbreviations.contains(w)) {
                    QTextCharFormat f;
                    f.setAnchor(true);
                    f.setAnchorHref("qroku-abbr:" + m_abbreviations[w]);
                    f.setUnderlineStyle(QTextCharFormat::DotLine);
                    out += mark(f, w);
                } else out += w;
                i = m.capturedEnd();
                continue;
            }
            out += c;
            ++i;
        }
        while (!open.isEmpty()) { out += Close; open.removeLast(); }
        return out;
    }

    QTextCharFormat marker() const
    {
        QTextCharFormat f;
        f.setBackground(QColor(m_look.dark ? "#6b5a00" : "#fff176"));
        return f;
    }

    // Tags as formats. Unlike Qt's own reading of them, Markdown between them still works.
    bool html(const QRegularExpressionMatch &m, QStringList &open, QString &out)
    {
        const QString name = m.captured(2).toLower(), attributes = m.captured(3);
        if (name == "br") { out += QString(' ') + Break + ' '; return true; }
        if (name == "img") { // on a line of its own Qt would drop it
            const auto value = [&](const QString &key) {
                const auto v = Re("(?:^|\\s)" + key + "\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s\"'/]+))", Ci).match(attributes);
                return v.captured(1) + v.captured(2) + v.captured(3);
            };
            const QString src = value("src");
            if (src.isEmpty()) return false;
            QTextCharFormat f;
            if (const double w = value("width").remove("px").toDouble(); w > 0) f.setProperty(QTextFormat::ImageWidth, w);
            out += mark(f, "![" + value("alt").remove(Re("[\\[\\]\\\\]")) + QChar(0x2060) + "](<" + QString(src).remove(Re("[<>\\n]")) + ">)");
            return true;
        }
        static const QStringList known{"u", "ins", "kbd", "samp", "sub", "sup", "mark", "span", "font", "s", "del", "strike", "small", "big", "b", "strong", "i", "em", "cite", "var"};
        if (!known.contains(name)) return false;
        if (!m.captured(1).isEmpty()) { // closes what was opened after it, too
            if (!open.contains(name)) return true;
            while (!open.isEmpty()) { out += Close; if (open.takeLast() == name) break; }
            return true;
        }
        QTextCharFormat f;
        if (name == "u" || name == "ins") f.setFontUnderline(true);
        else if (name == "s" || name == "del" || name == "strike") f.setFontStrikeOut(true);
        else if (name == "b" || name == "strong") f.setFontWeight(QFont::Bold);
        else if (name == "i" || name == "em" || name == "cite" || name == "var") f.setFontItalic(true);
        else if (name == "sub") f.setVerticalAlignment(QTextCharFormat::AlignSubScript);
        else if (name == "sup") f.setVerticalAlignment(QTextCharFormat::AlignSuperScript);
        else if (name == "mark") f = marker();
        else if (name == "small" || name == "big") f.setProperty(QTextFormat::FontSizeAdjustment, name == "small" ? -1 : 1);
        else if (name == "kbd" || name == "samp") {
            f.setFontFamilies(QFontDatabase::systemFont(QFontDatabase::FixedFont).families());
            f.setBackground(m_look.code);
        } else {
            static const Re colour("(?:^|[\\s;\"'])(background-|background|)color\\s*[:=]\\s*[\"']?\\s*([#\\w]+(?:\\([^)]*\\))?)", Ci), ground("background\\s*:\\s*([#\\w]+)", Ci), rgb("^rgba?\\(\\s*(\\d+)[\\s,]+(\\d+)[\\s,]+(\\d+)", Ci);
            const auto parse = [](const QString &v) { const auto n = rgb.match(v); return n.hasMatch() ? QColor(n.captured(1).toInt(), n.captured(2).toInt(), n.captured(3).toInt()) : QColor::fromString(v); };
            for (auto it = colour.globalMatch(attributes); it.hasNext();) {
                const auto v = it.next();
                if (const QColor c = parse(v.captured(2)); c.isValid()) { if (v.captured(1).isEmpty()) f.setForeground(c); else f.setBackground(c); }
            }
            if (const auto v = ground.match(attributes); v.hasMatch()) if (const QColor c = parse(v.captured(1)); c.isValid()) f.setBackground(c);
            if (attributes.contains("underline")) f.setFontUnderline(true);
        }
        open << name;
        formats << f;
        out += Open + QString::number(formats.size() - 1) + Number;
        return true;
    }

    Markdown::Look m_look;
    QStringList m_in, m_used; // m_used: footnotes in the order they are referred to
    QList<Kind> m_kind;
    QHash<QString, QString> m_footnotes, m_abbreviations;
    int m_fold = -1;
    bool m_shut = false, m_html = false, m_abbr = true;
};

void quoteGround(QTextBlock b, const Callout &c, const Markdown::Look &look)
{
    const QColor hue = look.dark ? c.dark : c.light, back = look.dark ? QColor("#121212") : QColor("#ffffff");
    const auto mix = [](int from, int to) { return from + (to - from) * 14 / 100; };
    const int level = b.blockFormat().intProperty(QTextFormat::BlockQuoteLevel);
    for (; b.isValid() && b.blockFormat().intProperty(QTextFormat::BlockQuoteLevel) >= level; b = b.next()) {
        QTextBlockFormat f;
        f.setBackground(QColor(mix(back.red(), hue.red()), mix(back.green(), hue.green()), mix(back.blue(), hue.blue())));
        f.setProperty(Markdown::BarColor, hue);
        QTextCursor(b).mergeBlockFormat(f);
        if (b.next().text().startsWith(QString(Block) + 'q')) break; // the next one follows without a gap
    }
}

// Marks into formats, from the last to the first, so that positions stay true.
void apply(QTextDocument &doc, QTextBlock b, const QList<QTextCharFormat> &formats, const Markdown::Look &look)
{
    const QString text = b.text();
    static const Re any("[\\x{FDD2}-\\x{FDD7}]");
    if (!text.contains(any)) return;
    const int start = b.position();
    struct Cut { int from, to; bool line; };
    QList<Cut> cuts;
    QList<QPair<int, int>> open; // format, position
    const auto select = [&](int from, int to) { QTextCursor c(&doc); c.setPosition(start + from); c.setPosition(start + to, QTextCursor::KeepAnchor); return c; };
    const auto whole = [&](const QTextBlockFormat &f) { select(0, 0).mergeBlockFormat(f); };
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c == Open) {
            const int end = int(text.indexOf(Number, i));
            if (end < 0) break;
            open << qMakePair(text.mid(i + 1, end - i - 1).toInt(), end + 1);
            cuts << Cut{i, end + 1, false};
            i = end;
        } else if (c == Close) {
            if (!open.isEmpty()) {
                const auto [format, from] = open.takeLast();
                if (format >= 0 && format < formats.size() && i > from) select(from, i).mergeCharFormat(formats[format]);
            }
            cuts << Cut{i, i + 1, false};
        } else if (c == Break) {
            // Spaces stand around it: source() put them there, or the source had a line's end.
            int from = i, to = i + 1;
            while (from > 0 && text[from - 1] == ' ') --from;
            while (to < text.size() && text[to] == ' ') ++to;
            cuts << Cut{from, to, to < text.size()};
            i = to - 1;
        } else if (c == Block) {
            const int end = int(text.indexOf(BlockEnd, i));
            if (end < 0) break;
            const QString value = text.mid(i + 2, end - i - 2);
            QTextBlockFormat f;
            QTextCharFormat p;
            switch (text[i + 1].unicode()) {
            case 'c': f.setAlignment(Qt::AlignHCenter); whole(f); break;
            case 'd': f.setLeftMargin(28); f.setTopMargin(0); f.setBottomMargin(2); whole(f); break;
            case 't': f.setBottomMargin(0); whole(f); p.setFontWeight(QFont::Bold); select(end + 1, int(text.size())).mergeCharFormat(p); break;
            case 'i': case 'f': p.setAnchorNames({value}); select(end + 1, int(text.size())).mergeCharFormat(p);
                if (text[i + 1] == 'f') { p.setProperty(QTextFormat::FontSizeAdjustment, -1); select(end + 1, int(text.size())).mergeCharFormat(p); }
                break;
            case 'q': {
                const Callout &kind = kCallouts[qBound(0, value.toInt(), int(std::size(kCallouts)) - 1)];
                p.setFontWeight(QFont::Bold);
                p.setForeground(QColor(look.dark ? kind.dark : kind.light));
                select(end + 1, int(text.size())).mergeCharFormat(p);
                quoteGround(b, kind, look);
                f.setProperty(Markdown::CalloutTitle, true);
                whole(f);
                break;
            }
            }
            cuts << Cut{i, end + 1, false};
            i = end;
        }
    }
    for (auto it = cuts.crbegin(); it != cuts.crend(); ++it) {
        QTextCursor c = select(it->from, it->to);
        if (it->line) c.insertText(QString(QChar::LineSeparator)); else c.removeSelectedText();
    }
}

// Fenced blocks of Mermaid as what Qt makes of them: paragraphs with that language, one a line.
struct Run { int from, to; QString source; };
QList<Run> mermaid(const QTextDocument &doc)
{
    QList<Run> out;
    QString before;
    for (QTextBlock b = doc.begin(); b.isValid(); b = b.next()) {
        const QString language = b.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage).toLower();
        const bool is = language == "mermaid" || language.startsWith("mermaid-");
        if (is && language == before) { out.last().source += '\n' + b.text(); out.last().to = b.position() + b.length() - 1; }
        else if (is) out << Run{b.position(), b.position() + b.length() - 1, b.text()};
        before = language;
    }
    return out;
}

void drawings(QTextDocument &doc, const Markdown::Look &look)
{
    const auto runs = mermaid(doc);
    for (auto it = runs.crbegin(); it != runs.crend(); ++it) {
        const auto p = look.diagram(it->source);
        if (p.url.isEmpty()) continue;
        QSizeF size = p.size;
        const qreal width = look.width > 0 ? look.width : 624; // or that of a page
        if (size.width() > width) size *= width / size.width();
        if (look.width <= 0 && size.height() > 900) size *= 900 / size.height();
        QTextImageFormat f;
        f.setName(p.url);
        f.setWidth(qRound(size.width()));
        f.setHeight(qRound(size.height()));
        f.setProperty(QTextFormat::ImageAltText, "Diagram");
        f.setProperty(Markdown::DiagramPicture, true);
        QTextCursor c(&doc);
        c.setPosition(it->from);
        c.setPosition(it->to, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        QTextBlockFormat b = c.blockFormat();
        for (const int code : {QTextFormat::BlockCodeFence, QTextFormat::BlockCodeLanguage}) b.clearProperty(code);
        b.setNonBreakableLines(false);
        c.setBlockFormat(b);
        c.insertImage(f);
    }
}

void pictures(QTextDocument &doc, const Markdown::Look &look)
{
    struct Place { int at; QTextImageFormat format; };
    QList<Place> places;
    for (QTextBlock b = doc.begin(); b.isValid(); b = b.next())
        for (auto it = b.begin(); !it.atEnd(); ++it)
            if (const auto f = it.fragment().charFormat(); f.isImageFormat())
                for (int i = 0; i < it.fragment().length(); ++i) places << Place{it.fragment().position() + i, f.toImageFormat()};
    for (const Place &p : std::as_const(places)) {
        QTextImageFormat f = p.format;
        if (!f.name().startsWith(":/")) continue; // from the web: Qt fetches it
        const QString file = look.file ? look.file(f.name().mid(2).toLower()) : QString();
        QImageReader in(file);
        in.setAutoTransform(true);
        QSizeF size = in.size();
        QTextCursor c(&doc);
        c.setPosition(p.at);
        c.setPosition(p.at + 1, QTextCursor::KeepAnchor);
        if (file.isEmpty() || size.isEmpty()) {
            const QString alt = f.stringProperty(QTextFormat::ImageAltText);
            c.insertText("[" + (alt.isEmpty() || alt == QChar(0x2060) ? f.name() : alt) + "]", QTextCharFormat());
            continue;
        }
        if (in.transformation() & QImageIOHandler::TransformationRotate90) size.transpose();
        if (f.width() > 0) size *= f.width() / size.width();
        if (size.width() > look.width) size *= look.width / size.width();
        f.setName(QUrl::fromLocalFile(file).toString());
        f.setWidth(size.width());
        f.setHeight(size.height());
        c.mergeCharFormat(f);
    }
}
}

void Markdown::render(QTextDocument &doc, const QString &body, const Look &look)
{
    Source source(Lists::lettersToNumbers(body), look);
    const QString text = source.rewrite();
    doc.setUndoRedoEnabled(false);
    QTextCursor edit(&doc);
    edit.beginEditBlock(); // laid out only at the end, when pictures() has put the files in: before, Qt would look for ":/id" in the app
    doc.setMarkdown(text);
    Lists::dress(&doc);
    for (QTextBlock b = doc.begin(); b.isValid(); b = b.next()) apply(doc, b, source.formats, look);
    if (look.width > 0) pictures(doc, look);
    if (look.diagram) drawings(doc, look);
    edit.endEditBlock();
}

QStringList Markdown::diagrams(const QString &body)
{
    static const Re any("^[ >]*(?:```+|~~~+) *mermaid", Re::CaseInsensitiveOption | Re::MultilineOption);
    if (!any.match(body).hasMatch()) return {};
    QTextDocument doc;
    render(doc, body, {}); // the same lines as there
    QStringList out;
    for (const auto &run : mermaid(doc)) out << run.source;
    return out;
}

int Markdown::anchor(const QTextDocument &doc, const QString &name)
{
    QHash<QString, int> seen;
    int heading = -1;
    for (QTextBlock b = doc.begin(); b.isValid(); b = b.next()) {
        for (auto it = b.begin(); !it.atEnd(); ++it) if (it.fragment().charFormat().anchorNames().contains(name)) return it.fragment().position();
        if (b.blockFormat().headingLevel() == 0 || heading >= 0) continue;
        QString own = slug(b.text());
        if (const int n = seen[own]++) own += '-' + QString::number(n);
        if (own == name.toLower()) heading = b.position();
    }
    return heading;
}

// Paragraphs with a ground, together in a box with room inside.
static void boxes(QTextDocument &doc)
{
    struct Box { int from, to; QBrush back; };
    QList<Box> all;
    for (QTextBlock b = doc.begin(); b.isValid(); b = b.next()) {
        const QBrush back = b.blockFormat().background();
        if (back.style() == Qt::NoBrush || QTextCursor(b).currentTable()) continue;
        const bool goesOn = !all.isEmpty() && all.last().back == back && all.last().to == b.position() - 1 && !b.blockFormat().boolProperty(Markdown::CalloutTitle);
        if (goesOn) all.last().to = b.position() + b.length() - 1;
        else all << Box{b.position(), b.position() + b.length() - 1, back};
    }
    for (auto it = all.crbegin(); it != all.crend(); ++it) {
        QTextCursor c(&doc);
        c.setPosition(it->from);
        c.setPosition(it->to, QTextCursor::KeepAnchor);
        for (QTextBlock b = doc.findBlock(it->from); b.isValid() && b.position() <= it->to; b = b.next()) {
            QTextBlockFormat f = b.blockFormat();
            f.clearBackground();
            f.setLeftMargin(0);
            f.setRightMargin(0);
            f.setTopMargin(0);
            f.setBottomMargin(b.position() + b.length() - 1 == it->to || b.blockFormat().hasProperty(QTextFormat::BlockCodeFence) ? 0 : 4);
            QTextCursor(b).setBlockFormat(f);
        }
        QTextFrameFormat box;
        box.setBackground(it->back);
        box.setPadding(8);
        box.setTopMargin(4);
        box.setBottomMargin(8);
        const QTextFrame *made = c.insertFrame(box);
        // Qt puts an empty paragraph on either side: take their height away.
        for (const int at : {made->firstPosition() - 1, made->lastPosition() + 1}) {
            const QTextBlock b = doc.findBlock(at);
            if (!b.isValid() || b.length() > 1) continue;
            QTextBlockFormat none;
            none.setLineHeight(1, QTextBlockFormat::FixedHeight);
            QTextCursor(b).setBlockFormat(none);
        }
    }
}

void Markdown::dress(QTextDocument &doc, const Look &look)
{
    const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    QTextCursor edit(&doc);
    edit.beginEditBlock();
    for (QTextBlock b = doc.begin(); b.isValid(); b = b.next()) {
        QTextBlockFormat f;
        const bool code = b.blockFormat().hasProperty(QTextFormat::BlockCodeFence) || b.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage);
        if (code) { f.setBackground(look.code); f.setNonBreakableLines(false); f.setLeftMargin(6); f.setRightMargin(6); }
        if (b.blockFormat().headingLevel() > 0) f.setTopMargin(b == doc.begin() ? 0 : 12);
        if (look.screen) { // room between paragraphs, little between the parts of a list or of code
            const QTextBlock next = b.next();
            const auto fence = [](const QTextBlock &x) { return x.blockFormat().hasProperty(QTextFormat::BlockCodeFence) || x.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage); };
            const bool tight = (b.textList() && next.textList()) || (code && next.isValid() && fence(next)) || b.blockFormat().hasProperty(QTextFormat::BlockTrailingHorizontalRulerWidth);
            if (QTextCursor(b).currentTable()) f.setBottomMargin(0);
            else if (b.blockFormat().leftMargin() != 28) f.setBottomMargin(tight ? 2 : code ? 10 : 8);
            if (code) { f.setLeftMargin(12); f.setRightMargin(12); f.setBackground(look.code); }
            if (code && !(b.previous().isValid() && fence(b.previous()))) f.setTopMargin(6);
        }
        QTextCursor(b).mergeBlockFormat(f);
        struct Part { int from, length; bool link; };
        QList<Part> parts;
        for (auto it = b.begin(); !it.atEnd(); ++it) {
            const QTextCharFormat had = it.fragment().charFormat();
            const bool link = had.isAnchor() && !had.anchorHref().isEmpty() && look.link.isValid();
            if (had.fontFixedPitch() || link) parts << Part{it.fragment().position(), it.fragment().length(), link};
        }
        for (const Part &part : std::as_const(parts)) {
            QTextCursor p(&doc);
            p.setPosition(part.from);
            p.setPosition(part.from + part.length, QTextCursor::KeepAnchor);
            QTextCharFormat c;
            if (part.link) c.setForeground(look.link);
            else c.setFontFamilies(fixed.families());
            if (!part.link && !code) c.setBackground(look.code);
            p.mergeCharFormat(c);
        }
    }
    const std::function<void(QTextFrame *)> tables = [&](QTextFrame *frame) {
        for (QTextFrame *child : frame->childFrames()) {
            if (auto *table = qobject_cast<QTextTable *>(child)) {
                QTextTableFormat f = table->format();
                f.setBorder(1);
                f.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                f.setBorderBrush(look.line);
                f.setBorderCollapse(true);
                f.setCellSpacing(0);
                f.setCellPadding(4);
                f.setTopMargin(6);
                f.setBottomMargin(6);
                table->setFormat(f);
                for (int c = 0; c < table->columns(); ++c) {
                    QTextTableCell cell = table->cellAt(0, c);
                    QTextCharFormat head = cell.format();
                    head.setBackground(look.code);
                    cell.setFormat(head);
                }
            }
            tables(child);
        }
    };
    tables(doc.rootFrame());
    if (!look.screen) boxes(doc); // on the screen the page draws them
    edit.endEditBlock();
}

QString Markdown::math(const QString &tex)
{
    static const QHash<QString, QString> words = [] {
        QHash<QString, QString> w;
        const auto greek = QStringLiteral("alpha α beta β gamma γ delta δ epsilon ε varepsilon ε zeta ζ eta η theta θ vartheta ϑ iota ι kappa κ lambda λ mu μ nu ν xi ξ pi π rho ρ sigma σ tau τ upsilon υ phi φ varphi φ chi χ psi ψ omega ω "
            "Gamma Γ Delta Δ Theta Θ Lambda Λ Xi Ξ Pi Π Sigma Σ Upsilon Υ Phi Φ Psi Ψ Omega Ω "
            "int ∫ iint ∬ oint ∮ sum ∑ prod ∏ infty ∞ partial ∂ nabla ∇ pm ± mp ∓ times × div ÷ cdot · ast ∗ circ ∘ bullet • le ≤ leq ≤ ge ≥ geq ≥ ne ≠ neq ≠ approx ≈ equiv ≡ sim ∼ simeq ≃ propto ∝ ll ≪ gg ≫ "
            "in ∈ notin ∉ ni ∋ subset ⊂ supset ⊃ subseteq ⊆ supseteq ⊇ cup ∪ cap ∩ setminus ∖ emptyset ∅ varnothing ∅ forall ∀ exists ∃ neg ¬ land ∧ wedge ∧ lor ∨ vee ∨ oplus ⊕ otimes ⊗ perp ⊥ parallel ∥ angle ∠ "
            "to → rightarrow → leftarrow ← leftrightarrow ↔ Rightarrow ⇒ implies ⇒ Leftarrow ⇐ Leftrightarrow ⇔ iff ⇔ mapsto ↦ uparrow ↑ downarrow ↓ ldots … dots … cdots ⋯ vdots ⋮ prime ′ hbar ℏ ell ℓ Re ℜ Im ℑ aleph ℵ "
            "langle ⟨ rangle ⟩ lfloor ⌊ rfloor ⌋ lceil ⌈ rceil ⌉ mid ∣ vert | Vert ‖ degree °").split(' ');
        for (int i = 0; i + 1 < greek.size(); i += 2) w.insert(greek[i], greek[i + 1]);
        return w;
    }();
    QString out;
    qsizetype i = 0;
    // The next {group}, \word or character.
    const auto group = [&]() -> QString {
        while (i < tex.size() && tex[i].isSpace()) ++i;
        if (i >= tex.size()) return {};
        const qsizetype from = i;
        if (tex[i] == '{') {
            int depth = 0;
            for (; i < tex.size(); ++i) {
                if (tex[i] == '\\') { ++i; continue; }
                if (tex[i] == '{') ++depth;
                else if (tex[i] == '}' && --depth == 0) { ++i; return tex.mid(from + 1, i - from - 2); }
            }
            return tex.mid(from + 1);
        }
        if (tex[i++] == '\\') while (i < tex.size() && tex[i].isLetter()) ++i;
        return tex.mid(from, i - from);
    };
    const auto part = [&](const QString &g) { const QString m = math(g); return m.size() > 1 && m.contains(Re("[^\\w\\p{L}\\x01-\\x03]", Re::UseUnicodePropertiesOption)) ? '(' + m + ')' : m; };
    while (i < tex.size()) {
        const QChar c = tex[i];
        if (c == '^' || c == '_') { ++i; out += QChar(c == '^' ? 1 : 2) + math(group()) + QChar(3); continue; }
        if (c == '{' || c == '}' || c == '&') { ++i; continue; }
        if (c == '~') { ++i; out += QChar(0xA0); continue; }
        if (c != '\\') { out += c.isSpace() ? QChar(' ') : c == '-' ? QChar(0x2212) : c; ++i; continue; }
        if (i + 1 < tex.size() && !tex[i + 1].isLetter()) { // \, \; \{ …
            const QChar n = tex[i + 1];
            out += n == '!' ? QString() : QStringLiteral(",;: ").contains(n) ? QString(" ") : QString(n);
            i += 2;
            continue;
        }
        const qsizetype from = ++i;
        while (i < tex.size() && tex[i].isLetter()) ++i;
        const QString word = tex.mid(from, i - from);
        if (word == "frac" || word == "dfrac" || word == "tfrac") { const QString a = part(group()); out += a + u'⁄' + part(group()); }
        else if (word == "sqrt") {
            if (i < tex.size() && tex[i] == '[') { const auto end = tex.indexOf(']', i); if (end > 0) { out += QChar(1) + math(tex.mid(i + 1, end - i - 1)) + QChar(3); i = end + 1; } }
            out += u'√' + part(group());
        }
        else if (word == "text" || word == "textsf" || word == "textbf" || word == "mathrm" || word == "operatorname") out += group();
        else if (word == "color" || word == "begin" || word == "end") group();
        else if (word == "left" || word == "right" || word == "big" || word == "Big" || word == "limits" || word == "displaystyle" || word.startsWith("math")) { if (i < tex.size() && tex[i] == '.') ++i; }
        else if (word == "quad" || word == "qquad") out += "  ";
        else out += words.value(word, word); // \sin, \lim: their names
    }
    return out.trimmed();
}

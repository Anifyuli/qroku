// Vi's keys: text and cursor before and after, as Vim has them. | is the cursor.
#include "../src/vi.h"
#include <QAbstractTextDocumentLayout>
#include <QClipboard>
#include <QGuiApplication>
#include <QTextCursor>
#include <QTextDocument>
#include <cstdio>

static int s_bad = 0;
struct Pad {
    QTextDocument doc;
    Vi vi;
    Vi::Place at{0, 0};
    explicit Pad(QString text)
    {
        const int p = int(text.indexOf('|'));
        doc.setPlainText(text.remove(p, 1));
        at = {p, p};
        doc.documentLayout(); // without one it tells nobody of its changes
    }
    Pad &type(const QString &keys) // ⎋ Escape, ↵ Return, ® Ctrl+R
    {
        for (const QChar k : keys) {
            const QChar key = k == QChar(u'⎋') ? QChar(0x1b) : k == QChar(u'®') ? QChar(0x12) : k == QChar(u'↵') ? QChar('\r') : k;
            if (vi.key(&doc, at, key)) continue;
            QTextCursor c(&doc); // what the editor does in insert mode
            c.setPosition(at.cursor);
            if (key == '\b') c.deletePreviousChar(); else c.insertText(key == '\r' ? QString('\n') : QString(key));
            at = {c.position(), c.position()};
        }
        return *this;
    }
    QString now() const { QString t = doc.toPlainText(); return t.insert(at.cursor, '|'); }
};
static void is(const char *from, const char *keys, const char *to, int line)
{
    Pad p(QString::fromUtf8(from));
    const QString got = p.type(QString::fromUtf8(keys)).now();
    if (got == QString::fromUtf8(to)) return;
    ++s_bad;
    fprintf(stderr, "line %d: %s\n  from %s\n  got  %s\n  want %s\n", line, keys, qPrintable(QString(from).replace('\n', "\\n")), qPrintable(QString(got).replace('\n', "\\n")), qPrintable(QString::fromUtf8(to).replace('\n', "\\n")));
}
#define IS(from, keys, to) is(from, keys, to, __LINE__)
#define OK(x) do { if (!(x)) { ++s_bad; fprintf(stderr, "line %d: %s\n", __LINE__, #x); } } while (false)

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    // Motions
    IS("|one two, three", "w", "one |two, three");
    IS("|one two, three", "3w", "one two, |three");
    IS("|one two, three", "2W", "one two, |three");
    IS("one two, thr|ee", "2b", "one two|, three");
    IS("|one two", "e", "on|e two");
    IS("|one two", "2e", "one tw|o");
    IS("one |two", "w", "one tw|o");
    IS("one\n|two", "h", "one\n|two");
    IS("on|e\ntwo", "l", "on|e\ntwo");
    IS("  one t|wo", "0", "|  one two");
    IS("  one t|wo", "^", "  |one two");
    IS("|one two\nx", "$", "one tw|o\nx");
    IS("one t|wo\nx\nlonger line", "jj", "one two\nx\nlonge|r line");
    IS("|one two\nlonger line\nx", "$j", "one two\nlonger| line\nx");
    IS("a\nb\n|c", "gg", "|a\nb\nc");
    IS("|a\nb\nc", "G", "a\nb\n|c");
    IS("|a\nb\nc", "2G", "a\n|b\nc");
    IS("|a\nb\n\nc\nd", "}", "a\nb\n|\nc\nd");
    IS("a\nb\n\nc\n|d", "{", "a\nb\n|\nc\nd");
    IS("|a.b.c", "f.;", "a.b|.c");
    IS("a.b.|c", "2F.", "a|.b.c");
    IS("|ab.c", "t.", "a|b.c");
    IS("|one two one Two", "/two↵", "one |two one Two");
    IS("|one two one Two", "/two↵n", "one two one |Two");
    IS("|one two one Two", "/two↵nn", "one |two one Two");
    IS("|one two one Two", "/two↵N", "one two one |Two");
    IS("|one two one Two", "/Two↵", "one two one |Two");
    IS("|one two one Two", "/twx\bo↵", "one |two one Two");
    IS("one two one |Two", "?one↵n", "|one two one Two");
    IS("|one", "/none↵", "|one");
    IS("|one two one", "*", "one two |one");
    IS("|🚀🚀x", "l", "🚀|🚀x");
    // Operators
    IS("|one two three", "dw", "|two three");
    IS("|one two three", "d2w", "|three");
    IS("|one two three", "2dw", "|three");
    IS("one |two\nthree", "dw", "one| \nthree");
    IS("one |two three", "db", "|two three");
    IS("|one two", "de", "| two");
    IS("one |two three", "d$", "one| ");
    IS("one |two\nx", "D", "one| \nx");
    IS("|one two", "cwtwo⎋", "tw|o two");
    IS("one t|wo three", "ciwfour⎋", "one fou|r three");
    IS("one t|wo three", "daw", "one |three");
    IS("one t|wo", "daw", "on|e");
    IS("say \"on|e two\" x", "ci\"no⎋", "say \"n|o\" x");
    IS("|say \"one\" x", "di\"", "say \"|\" x");
    IS("f(a, (b|), c)", "di(", "f(a, (|), c)");
    IS("f(a|, (b), c)", "da(", "|f");
    IS("one\nt|wo\nthree", "dd", "one\n|three");
    IS("one\nt|wo", "dd", "|one");
    IS("|one", "dd", "|");
    IS("|a\nb\nc\nd", "3dd", "|d");
    IS("|a\nb\nc\nd", "dj", "|c\nd");
    IS("a\nb\n|c\nd", "dgg", "|d");
    IS("a\n|b\nc\nd", "dG", "|a");
    IS("a\n  b|b\nc", "ccx⎋", "a\n|x\nc");
    IS("|one two", "dtw", "|wo");
    IS("|one two", "df ", "|two");
    IS("|one two three", "d/thr↵", "|three");
    IS("|one", "x", "|ne");
    IS("on|e", "x", "o|n");
    IS("|one", "2x", "|e");
    IS("on|e", "X", "o|e");
    IS("|🚀x", "x", "|x");
    IS("|", "x", "|");
    IS("|ab", "rx", "|xb");
    IS("|abc", "2rx", "x|xc");
    IS("|abc", "~~", "AB|c");
    IS("|a\n  b\nc", "J", "a| b\nc");
    IS("|a\nb\nc", "3J", "a b| c");
    // Yank and put
    IS("|a\nb", "yyp", "a\n|a\nb");
    IS("|a\nb", "yyP", "|a\na\nb");
    IS("|a\nb", "ddp", "b\n|a");
    IS("|ab", "xp", "b|a");
    IS("|a\nb", "yy3p", "a\n|a\na\na\nb");
    IS("|one two", "yww3P", "one one one one| two");
    IS("a\n|b", "yyjp", "a\nb\n|b");
    IS("|one two", "ywwviwp", "one |one ");
    // Insert
    IS("o|ne", "ix⎋", "o|xne");
    IS("o|ne", "ax⎋", "on|xe");
    IS("  o|ne", "Ix⎋", "  |xone");
    IS("o|ne\nb", "Ax⎋", "one|x\nb");
    IS("o|ne\nb", "ox⎋", "one\n|x\nb");
    IS("a\nb|b", "Ox⎋", "a\n|x\nbb");
    IS("|", "3ix⎋", "xx|x");
    IS("|abc", "sxy⎋", "x|ybc");
    IS("a|bc\nd", "Cx⎋", "a|x\nd");
    // Visual
    IS("|one two", "ved", "| two");
    IS("one tw|o", "vbd", "one| ");
    IS("|a\nb\nc", "Vjd", "|c");
    IS("|one two", "vlly$p", "one twoon|e");
    IS("a\n|b\nc", "Vcx⎋", "a\n|x\nc");
    IS("|abc", "vlU", "|ABc");
    IS("|a\nb\nc", "VGJ", "a b| c");
    IS("|one two", "vwocx⎋", "|xwo");
    IS("|one", "v⎋x", "|ne");
    // Again, back, and back again
    IS("|one two three", "dw.", "|three");
    IS("|a b c", "cwx⎋w.", "x |x c");
    IS("|a\nb", "Ax⎋j.", "ax\nb|x");
    IS("|a\nb\nc\nd", "Vjd.", "|");
    IS("|abcdef", "vld.", "|ef");
    IS("|a\nb\nc", "dduu", "|a\nb\nc");
    IS("|one two", "dwu", "|one two");
    IS("|one two three", "dwdwu", "|two three");
    IS("|one two three", "dwdwuu®", "|two three");
    IS("|one", "ix y z⎋u", "|one");
    OK(Pad("|one").type("ofoo⎋obar⎋u").doc.toPlainText() == "one\nfoo" && Pad("|one").type("ix y z⎋u®").doc.toPlainText() == "x y zone");
    // Half a command does nothing, and Escape forgets it
    IS("|one two", "d⎋w", "one |two");
    IS("|one two", "dqw", "one |two");
    IS("|one two", "2⎋x", "|ne two");

    Pad p("|one two");
    p.type("2d");
    OK(p.vi.pending() == "2d" && p.vi.mode() == "normal");
    p.type("⎋v");
    OK(p.vi.pending().isEmpty() && p.vi.mode() == "visual" && p.at.anchor == 0 && p.at.cursor == 1);
    p.at = {5, 5}; // a click
    p.type("x");
    OK(p.doc.toPlainText() == "one to" && p.vi.mode() == "normal");
    p.at = {0, 3}; // drawn with the mouse
    p.type("y");
    OK(QGuiApplication::clipboard()->text() == "one" && p.at.cursor == 0);
    // Any keys at all: no crash, and the cursor stays in the text
    const QString all = "hjklwbeWBE0^$gGftFT;,{}/?nN*dcyxXsSDCYpPJriaIAoOvVu.~123 \"(w⎋®↵\bqz🚀";
    quint32 r = 7;
    for (int round = 0; round < 300; ++round) {
        Pad q(round % 3 ? "one |two, (three)\n\n  four \"five\" 🚀\nsix" : "|");
        for (int i = 0; i < 80; ++i) {
            r = r * 1664525 + 1013904223;
            q.type(QString(all[(r >> 16) % all.size()]));
            const int size = int(q.doc.toPlainText().size());
            if (q.at.cursor < 0 || q.at.cursor > size || q.at.anchor < 0 || q.at.anchor > size) { ++s_bad; fprintf(stderr, "round %d: out of the text\n", round); break; }
            if (size > 100000) break;
        }
    }
    puts(s_bad ? "bad" : "ok");
    return s_bad != 0;
}

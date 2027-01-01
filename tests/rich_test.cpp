// Markdown <-> formatted text: nothing may get lost on the way.
#include "../src/lists.h"
#include "../src/render.h"
#include "../src/richtext.h"
#include <QGuiApplication>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>
#include <cstdio>
#include <cstdlib>

static void same(const QString &got, const QString &want, int line)
{
    if (got == want) return;
    fprintf(stderr, "line %d\n--- got\n%s\n--- want\n%s\n", line, qPrintable(got), qPrintable(want));
    exit(1);
}
#define SAME(got, want) same(got, QStringLiteral(want), __LINE__)

static QTextCursor find(QTextDocument &d, const QString &text)
{
    const QTextCursor c = d.find(text);
    if (c.isNull()) { fprintf(stderr, "no \"%s\" in it\n", qPrintable(text)); exit(1); }
    return c;
}
// Types text one key at a time, as the editor does.
static QString typed(const QString &keys)
{
    QTextDocument d;
    RichText r;
    r.load(&d, "");
    QTextCursor c(&d);
    for (const QChar k : keys) {
        if (k == '\n') r.newLine(&d, c.position(), c.position());
        else if (k == '\t') r.indent(&d, c.position(), c.position(), 1);
        else if (k == u'\2') r.indent(&d, c.position(), c.position(), -1); // Shift+Tab
        else if (k == u'\3') r.restart(&d, c.position());
        else if (k == u'\1') r.toggle(&d, c.position(), c.position(), "bold"); // Ctrl+B
        else c.insertText(k);
        if (k > u'\3' && k != '\n' && k != '\t') r.autoformat(&d, c.position());
    }
    return r.markdown(&d);
}

// The same in Markdown source: | is the cursor.
static QString source(const QString &text, const char *keys)
{
    QString t = text;
    int at = int(t.indexOf('|'));
    t.remove(at, 1);
    for (const char *k = keys; *k; ++k) {
        const auto e = *k == '\n' ? Lists::enter(t, at, at) : *k == '\t' ? Lists::indent(t, at, at, 1) : *k == '\2' ? Lists::indent(t, at, at, -1) : *k == '\3' ? Lists::restart(t, at) : Lists::Edit();
        if (e.handled) { t.replace(e.from, e.length, e.text); at = e.cursor; }
        else t.insert(at++, QChar::fromLatin1(*k));
    }
    return t.insert(at, '|');
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    { // a picture without a description is still a picture, and stays as written
        QTextDocument d;
        RichText r;
        r.load(&d, "![](:/0123456789abcdef0123456789abcdef)");
        if (!d.toHtml().contains("<img")) { fprintf(stderr, "picture lost: %s\n", qPrintable(d.toPlainText())); return 1; }
        QTextCursor(&d).insertText("x ");
        SAME(r.markdown(&d), "x ![](:/0123456789abcdef0123456789abcdef)");
    }
    { // brackets in its description, as Joplin writes "Photo [1].jpg"
        QTextDocument d;
        RichText r;
        const QString text = "![Photo \\[1\\].jpg](:/0123456789abcdef0123456789abcdef)";
        r.load(&d, text);
        if (!d.toHtml().contains("<img")) { fprintf(stderr, "picture lost: %s\n", qPrintable(d.toPlainText())); return 1; }
        SAME(r.markdown(&d), "![Photo \\[1\\].jpg](:/0123456789abcdef0123456789abcdef)");
        QTextCursor c(&d);
        c.movePosition(QTextCursor::End);
        c.insertText("x"); // written anew, not as it was read
        SAME(r.markdown(&d), "![Photo \\[1\\].jpg](:/0123456789abcdef0123456789abcdef)x");
    }
    const QString note = QStringLiteral(
        "\n# Head *x*\nright below\n\nsingle\nbreaks `code *x*`   \n\n\n* star\n* [ ] box\n    * nested\n\n3) three\n4) four\n\n"
        "> quote\n> more\n\n```js\nlet a = 1;\n\n  b\n```\nafter\n\n| a | b |\n|---|--:|\n| 1 | 2 |\n\n"
        "a <b>html</b>\n\n<div>\nblock</div>\n\n$$\nx^2\n$$\n\nfoot[^1]\n\n[^1]: text\n\n- item\n\n  more of it\n\n"
        "C:\\new\\report 2 * 3 \\* snake_case ==mark==\n\n![pic](:/61321915357443cabe3fa907d3e40ff5) [l](https://x.y/z \"t\") https://c.d/_e_\n\n"
        "Setext\n===\n\n***\n\n日本語 **太字**\n\nend\n\n");
    QTextDocument d;
    RichText r;
    r.load(&d, note);
    same(r.markdown(&d), note, __LINE__); // to the letter

    // An edit changes its own paragraph and nothing else.
    find(d, "end").insertText("END **x**");
    same(r.markdown(&d), QString(note).replace("\nend\n", "\nEND \\*\\*x\\*\\*\n"), __LINE__);
    find(d, "1 | 2").insertText("1 | 3"); // a table is its source
    find(d, "right").insertText("left");
    same(r.markdown(&d), QString(note).replace("\nend\n", "\nEND \\*\\*x\\*\\*\n").replace("1 | 2", "1 | 3").replace("\nright", "\nleft"), __LINE__);

    for (const QString &s : {QStringLiteral(""), QStringLiteral("x"), QStringLiteral("\n\n"), QStringLiteral("```\nopen"), QStringLiteral("a\r\nb"), QStringLiteral("- "), QStringLiteral("    code\n\ntext")}) {
        QTextDocument e;
        RichText q;
        q.load(&e, s);
        if (!e.isEmpty()) same(q.markdown(&e), s, __LINE__);
    }

    // Edited text with formats
    const auto edited = [](const QString &source, const QString &at, const auto &change) {
        QTextDocument e;
        RichText q;
        q.load(&e, source);
        const QTextCursor c = find(e, at);
        change(&e, c.selectionStart(), c.selectionEnd());
        return q.markdown(&e);
    };
    const auto toggle = [](const char *what) { return [what](QTextDocument *e, int a, int b) { RichText().toggle(e, a, b, what); }; };
    SAME(edited("one two three", "two ", toggle("bold")), "one **two** three");
    SAME(edited("one **two** three", "two", toggle("bold")), "one two three");
    SAME(edited("**one two**", "two", toggle("italic")), "**one *two***");
    SAME(edited("a b", "b", toggle("code")), "a `b`");
    SAME(edited("a `b`", "b", toggle("code")), "a b");
    SAME(edited("a\n\nb", "b", toggle("heading")), "a\n\n## b");
    SAME(edited("a\n\n# b", "b", toggle("heading")), "a\n\nb");
    SAME(edited("a\nb", "b", toggle("list")), "a\n\n- b");
    SAME(edited("- a\n- b", "b", toggle("checklist")), "- a\n- [ ] b");
    SAME(edited("1. a\n    - b\n2. c", "b", toggle("bold")), "1. a\n    - **b**\n2. c");
    SAME(edited("see here", "here", [](QTextDocument *e, int a, int b) { RichText::link(e, a, b, "https://x.y"); }), "see [here](https://x.y)");
    SAME(edited("a [b](https://x.y)", "b", [](QTextDocument *e, int, int b) { QTextCursor c(e); c.setPosition(b); c.insertText("!"); RichText().autoformat(e, c.position()); }), "a [b](https://x.y)!");
    SAME(edited("a [bc](https://x.y)", "b", [](QTextDocument *e, int, int b) { QTextCursor c(e); c.setPosition(b); c.insertText("!"); RichText().autoformat(e, c.position()); }), "a [b!c](https://x.y)");
    SAME(edited("a [b](https://x.y)", "b", [](QTextDocument *e, int, int b) { RichText().newLine(e, b, b); QTextCursor c(e); c.movePosition(QTextCursor::End); c.insertText("d"); }), "a [b](https://x.y)\nd");
    const QString longLine = QString("word ").repeated(60) + "end"; // Qt would wrap it
    same(edited(longLine, "end", toggle("bold")), QString(longLine).replace("end", "**end**"), __LINE__);

    // Markdown as it is typed, and what only looks like it
    SAME(typed("# Title\ntext **bold** and *it* `c`"), "# Title\n\ntext **bold** and *it* `c`");
    SAME(typed("- a\nb\n\nend"), "- a\n- b\n\nend");
    SAME(typed("[ ] a\nb"), "- [ ] a\n- [ ] b");
    SAME(typed("3. a\nb"), "3. a\n4. b");
    SAME(typed("> q"), "> q");
    SAME(typed("last \1fat\1 thin"), "last **fat** thin");
    SAME(typed("2 * 3 * 4, a_b_c, 1 < 2"), "2 * 3 * 4, a_b_c, 1 < 2");
    SAME(typed("<b> x"), "\\<b> x");

    // Lists as in a word processor, typed as formatted text
    SAME(typed("- a\n\tb\nc\n\nd"), "- a\n    - b\n    - c\n- d"); // Enter in an empty item: one level out
    SAME(typed("1. a\n\tb\nc\n\2d\ne"), "1. a\n    1. b\n    2. c\n2. d\n3. e");
    SAME(typed("a. x\ny\n\nend"), "a. x\nb. y\n\nend");
    SAME(typed("1. a\nb\nc\3\nd"), "1. a\n2. b\n1) c\n2) d");
    SAME(typed("1. a\nb\3\3\nc"), "1. a\n2. b\n3. c");
    SAME(typed("[ ] a\n\tb"), "- [ ] a\n    - [ ] b");
    SAME(edited("1. a\n2. b\n    1. c\n3. d", "b", [](QTextDocument *e, int a, int b) { RichText().indent(e, a, b, 1); }), "1. a\n    1. b\n        1. c\n2. d");
    SAME(edited("- a\n    - b\n    - c", "b", [](QTextDocument *e, int a, int b) { RichText().indent(e, a, b, -1); }), "- a\n- b\n    - c");
    SAME(edited("- a\n    - b", "b", toggle("numbers")), "- a\n    1. b");
    SAME(edited("a. x\nb. y", "y", toggle("bold")), "a. x\nb. **y**");
    for (const QString &s : {QStringLiteral("a. x\nb. *y*\n    1. z"), QStringLiteral("1. a\n2. b\n1) c"), QStringLiteral("A. Einstein wrote"), QStringLiteral("A) x\nB) y")}) {
        QTextDocument e;
        RichText q;
        q.load(&e, s);
        same(q.markdown(&e), s, __LINE__);
        const bool list = !s.contains("Einstein");
        if ((e.begin().textList() != nullptr) != list || e.toPlainText().contains(QChar(0x2E0E))) { fprintf(stderr, "read wrong: %s\n", qPrintable(s)); return 1; }
    }

    { // lists side by side stay apart, whatever their signs
        for (const QString &s : {QStringLiteral("1. a\n2. b\n\na. x\nb. y"), QStringLiteral("a) x\n\n1) a\n2) b")}) {
            QTextDocument e;
            Markdown::render(e, s, {});
            QSet<QTextList *> lists;
            for (QTextBlock b = e.begin(); b.isValid(); b = b.next()) if (b.textList()) lists << b.textList();
            if (lists.size() != 2) { fprintf(stderr, "%d lists: %s\n", int(lists.size()), qPrintable(s)); return 1; }
        }
    }
    // And in the source
    SAME(source("- a|", "\nb"), "- a\n- b|");
    SAME(source("- [x] a|", "\nb"), "- [x] a\n- [ ] b|");
    SAME(source("1. a|b\n2. c", "\n"), "1. a\n2. |b\n3. c");
    SAME(source("a. x|\nb. y", "\nz"), "a. x\nb. z|\nc. y");
    SAME(source("- a|", "\n\n"), "- a\n|");
    SAME(source("1. a\n    - b|\n2. c", "\n\nd"), "1. a\n    - b\n2. d|\n3. c");
    SAME(source("1. a\n2. b|\n    1. c\n3. d", "\t"), "1. a\n    1. b|\n        1. c\n2. d");
    SAME(source("1. a\n    1. b|\n    2. c\n2. d", "\2"), "1. a\n2. b|\n    1. c\n3. d");
    SAME(source("- a\n    - b\n- c|", "\t"), "- a\n    - b\n    - c|");
    SAME(source("- a|", "\t"), "- a|"); // nothing to go under
    SAME(source("1. a\n2. b\n3. c|\n4. d", "\3"), "1. a\n2. b\n1) c|\n2) d");
    SAME(source("1. a\n2. b\n1) c|\n2) d", "\3"), "1. a\n2. b\n3. c|\n4. d");
    SAME(source("5. a|\n6. b", "\3"), "1. a|\n2. b");
    SAME(source("1. a|\n1. b\n1. c", "\nx"), "1. a\n1. x|\n1. b\n1. c");
    SAME(source("text|", "\n\tx"), "text\n\tx|");
    SAME(source("```\n- a|\n```", "\n"), "```\n- a\n|\n```");
    SAME(source("A. Einstein|", "\n"), "A. Einstein\n|");
    SAME(source("---|", "\n"), "---\n|");
    puts("ok");
}

// Markdown <-> formatted text: nothing may get lost on the way.
#include "../src/richtext.h"
#include <QGuiApplication>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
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
        else if (k == u'\1') r.toggle(&d, c.position(), c.position(), "bold"); // Ctrl+B
        else c.insertText(k);
        if (k != u'\1' && k != '\n') r.autoformat(&d, c.position());
    }
    return r.markdown(&d);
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
    puts("ok");
}

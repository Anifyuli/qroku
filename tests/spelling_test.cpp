// Spell checking: which words are wrong, in the text and in both editors.
#include "../src/richtext.h"
#include <QGuiApplication>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextLayout>
#undef NDEBUG
#include <cassert>

static QStringList wrong(const QTextDocument &d)
{
    QStringList out;
    for (QTextBlock b = d.begin(); b.isValid(); b = b.next()) {
        int end = -1;
        for (const auto &r : b.layout()->formats()) {
            if (r.format.underlineStyle() != QTextCharFormat::SpellCheckUnderline) continue;
            if (r.start == end) out.last() += b.text().mid(r.start, r.length); else out << b.text().mid(r.start, r.length);
            end = r.start + r.length;
        }
    }
    return out;
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    { // the system's own checker
        QStringList ids;
        for (const auto &l : Spelling::available()) ids << l.id;
        printf("%s\n", qPrintable(ids.join(' ')));
        const QString en = ids.contains("en_US") ? "en_US" : ids.contains("en") ? "en" : QString();
        if (en.isEmpty()) { puts("no English here: skipped"); return 0; }
        Spelling s;
        s.use({en}, {"Qroku"});
        assert(s.on() && s.knows("hello") && !s.knows("helllo") && s.knows("Qroku") && s.suggest("helllo").contains("hello") && s.unknown("hello helllo").size() == 1);
    }
#else
    qputenv("DICPATH", TEST_DATA "/dict");
    for (const QString &id : Spelling::usual()) assert(!id.isEmpty());
    Spelling s;
    assert(!s.on());
    bool have = false;
    for (const auto &l : Spelling::available()) have |= l.id == "en_QK";
    if (!have) { puts("no Hunspell here: skipped"); return 0; }

    const auto words = [&](const QString &text) { QStringList out; for (const auto &[from, n] : s.unknown(text)) out << text.mid(from, n); return out; };
    s.use({"en_QK"}, {"qroku"});
    assert(s.on() && words("Hello wrld, don’t dont! Qroku catatan") == (QStringList{"wrld", "dont", "catatan"}));
    assert(words("HTTP QtQuick x86 a_bcd me@exmple.org exmple.org main.cpp v2x 日本語 привет").isEmpty()); // not for us to judge
    assert(words("naïve naive") == QStringList{"naive"} && s.suggest("wrld").contains("world"));
    s.use({"en_QK", "id_QK"}, {});
    assert(words("hello buku-buku catatan café cafe qroku") == (QStringList{"cafe", "qroku"}));
    assert(s.suggest("bukku").contains("buku") && s.suggest("caffé").contains("café"));

    { // Markdown: the words, and nothing that is none
        QTextDocument d;
        d.documentLayout(); // without one, nobody is told of changes
        Highlighter h(&d, &s, true);
        d.setPlainText("# Helo **wrld**\n\n`codde` <spann> :smiile: [lnk](adress/foo) https://exmple.org/baad $alfa$ [^noot]\n```\nfooo\n```\nquiet worrd");
        h.cursorAt(0);
        assert(wrong(d) == (QStringList{"Helo", "wrld", "lnk", "worrd"}));
        // While a word is being typed it is not wrong yet.
        QTextCursor c(&d);
        c.movePosition(QTextCursor::End);
        c.insertText(" hel");
        h.cursorAt(c.position());
        assert(wrong(d).last() == "worrd");
        c.insertText(" ");
        assert(wrong(d).last() == "hel");
        c.insertText("wo");
        assert(wrong(d).last() == "hel");
        h.cursorAt(0);
        assert(wrong(d).last() == "wo");
    }
    { // formatted text, which stays as it was
        QTextDocument d;
        RichText rich;
        const QString text = "Helo **wr**ld `codde` [lnk](https://a.b)\n\n| tabl |\n|---|\n| a |\n\n- hello worrd\n";
        rich.load(&d, text);
        Highlighter h(&d, &s, false);
        h.rehighlight();
        h.cursorAt(0);
        assert(wrong(d) == (QStringList{"Helo", "wrld", "worrd"}));
        assert(rich.markdown(&d) == text && !d.isUndoAvailable());
    }
    s.use({}, {});
    assert(!s.on());
#endif
    puts("ok");
}

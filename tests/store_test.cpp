#include "../src/crypt.h"
#include "../src/foreign.h"
#include "../src/diff.h"
#include "../src/joplin.h"
#include "../src/markdown.h"
#include "../src/publish.h"
#include "../src/board.h"
#include "../src/connection.h"
#include "../src/render.h"
#include "../src/store.h"
#include "../src/sync.h"
#include <QBuffer>
#include <QGuiApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QRegularExpression>
#include <QEventLoop>
#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <cassert>

static void testSeveral()
{
    QTemporaryDir dir;
    const QString db = dir.filePath("t.sqlite"), files = dir.filePath("resources");
    Store s(db);
    const QString top = s.newFolder("Top"), sub = s.newFolder("Sub", top), other = s.newFolder("Other");
    const QString a = s.newNote(sub, false), b = s.newNote(sub, true), c = s.newNote(other, false);
    assert(s.saveNote(a, "A", "to [c](:/" + c + ")") && s.saveNote(b, "B", "") && s.saveNote(c, "C", "") && s.setTags(a, {"x", "y"}) && s.setTags(b, {"y"}));

    assert(s.tagNotes({a, b}, {"New"}, {"y"}) && s.tagsOf(a) == QStringList({"new", "x"}) && s.tagsOf(b) == QStringList{"new"} && s.tagsOf(c).isEmpty());
    auto r = Joplin::exportJex(dir.filePath("x.jex"), db, files, {a, b});
    assert(r.error.isEmpty() && r.notes == 2 && r.folders == 2 && r.tags == 2);
    r = Joplin::exportNotes(dir.path(), Joplin::Format::Markdown, db, files, {a, b});
    QFile f(r.where + "/Top/Sub/A.md");
    assert(r.error.isEmpty() && r.notes == 2 && f.open(QIODevice::ReadOnly) && f.readAll().contains("to c") && !QFile::exists(r.where + "/Other"));
    assert(Joplin::exportJex(dir.filePath("all.jex"), db, files).notes == 3); // the next one sees everything again

    assert(s.moveNotes({a, b}, other) && s.notes(other, "", "title").size() == 3);
    assert(s.trashNotes({a, b}) && s.notes("trash", "", "title").size() == 2 && s.restoreNotes({b}) && s.notes("all", "", "title").size() == 2);
    { // one that fails undoes the others
        QSqlDatabase d = QSqlDatabase::addDatabase("QSQLITE", "several");
        d.setDatabaseName(db);
        assert(d.open() && QSqlQuery(d).exec("CREATE TRIGGER no BEFORE DELETE ON notes WHEN OLD.id = '" + c + "' BEGIN SELECT RAISE(ABORT, 'no'); END"));
        assert(!s.deleteNotes({b, c}) && !s.note(b).isEmpty() && s.tagsOf(b) == QStringList{"new"});
        assert(QSqlQuery(d).exec("DROP TRIGGER no"));
        d.close();
    }
    QSqlDatabase::removeDatabase("several");
    assert(s.deleteNotes({b, c}) && s.notes("all", "", "title").isEmpty() && s.note(b).isEmpty());
}

// tests/joplin.jex was exported by Joplin CLI 3.7.1.
static void testImport()
{
    QTemporaryDir dir;
    const QString db = dir.filePath("t.sqlite"), files = dir.filePath("resources"), jex = TEST_DATA "/joplin.jex";
    QFile in(jex);
    assert(in.open(QIODevice::ReadOnly));
    const QByteArray bytes = in.readAll();
    const auto variant = [&](const QByteArray &data) {
        QFile f(dir.filePath("v.jex"));
        assert(f.open(QIODevice::WriteOnly) && f.write(data) == data.size());
        return f.fileName();
    };
    Store s(db);
    assert(s.ready());

    // Damaged archives leave nothing behind.
    assert(!Joplin::importNotes(variant(bytes.left(bytes.size() / 2 + 100)), db, files, "Imported").error.isEmpty());
    assert(!Joplin::importNotes(variant("not a tar"), db, files, "Imported").error.isEmpty());
    assert(!Joplin::importNotes(dir.filePath("missing"), db, files, "Imported").error.isEmpty());
    assert(s.folders().isEmpty() && s.notes("all", "", "title").isEmpty() && QDir(files).isEmpty());

    QVariantMap r;
    QEventLoop loop;
    QObject::connect(&s, &Store::imported, &loop, [&](const QVariantMap &result) { r = result; loop.quit(); });
    s.importNotes(QUrl::fromLocalFile(jex), "Imported");
    loop.exec();
    assert(r["error"] == "" && r["notes"] == 3 && r["folders"] == 3 && r["tags"] == 2 && r["resources"] == 1);
    assert(r["kept"] == 0 && r["skipped"] == 0 && r["missing"] == 0);

    const auto folders = s.folders();
    assert(folders.size() == 3 && folders[1].toMap()["title"] == "Work" && folders[2].toMap()["title"] == "Meetings" && folders[2].toMap()["depth"] == 1);
    const auto minutes = s.note(s.notes("all", "Minutes", "title").value(0).toMap()["id"].toString());
    const QString body = minutes["body"].toString();
    assert(body.startsWith("# Agenda 日本語\n\n- [ ] Budget\n\nid: not a property\n\nC:\\new\\report"));
    assert(minutes["updated"].toDateTime().toUTC().date().year() == 2026);
    assert(s.notes("all", "Pay", "title").value(0).toMap()["done"].toBool());
    const auto tags = s.tags();
    assert(tags.size() == 2 && tags[1].toMap()["title"] == "urgent" && tags[1].toMap()["count"] == 2);
    assert(s.notes("tag:" + tags[1].toMap()["id"].toString(), "", "title").size() == 2);
    const auto pictures = QDir(files).entryList(QDir::Files);
    assert(pictures.size() == 1 && pictures[0].endsWith(".png") && body.contains(":/" + pictures[0].left(32)));
    assert(QDir(files).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty()); // staging is gone

    // Again: nothing doubles, and what changed here stays.
    assert(s.saveNote(minutes["id"].toString(), "Mine", "edited"));
    const auto again = Joplin::importNotes(jex, db, files, "Imported");
    assert(again.error.isEmpty() && again.notes == 0 && again.kept == 9 && s.folders().size() == 3 && s.tags()[1].toMap()["count"] == 2);
    assert(s.note(minutes["id"].toString())["body"] == "edited");

    // Out and into an empty collection: everything arrives, the trash stays behind.
    const QString pay = s.notes("all", "Pay", "title").value(0).toMap()["id"].toString();
    assert(s.trashNote(pay));
    const QString out = dir.filePath("out.jex"), db2 = dir.filePath("t2/t.sqlite");
    const auto ex = Joplin::exportJex(out, db, files);
    assert(ex.error.isEmpty() && ex.notes == 2 && ex.folders == 3 && ex.missing == 0);
    assert(QDir(dir.path()).mkdir("t2"));
    Store s2(db2);
    const auto back = Joplin::importNotes(out, db2, dir.filePath("t2/resources"), "Imported");
    assert(back.error.isEmpty() && back.notes == 2 && back.folders == 3 && back.tags == ex.tags && back.resources == ex.resources && back.skipped == 0);
    for (const auto &n : s.notes("all", "", "title")) {
        const auto a = s.note(n.toMap()["id"].toString()), b = s2.note(n.toMap()["id"].toString());
        assert(a["body"] == b["body"] && a["title"] == b["title"] && a["updated"] == b["updated"] && a["folder"] == b["folder"]);
    }
    assert(!Joplin::exportJex(dir.filePath("no/such/dir.jex"), db, files).error.isEmpty());
    assert(s.restoreNote(pay));

    // Text and escapes
    const QString id(32, 'a');
    const auto item = Joplin::parse("T\n\nid: " + id + "\nauthor: a\\nb\\\\nc\ntype_: 1");
    assert(item && item->title == "T" && item->body.isEmpty() && item->props["author"] == "a\nb\\nc");
    assert(Joplin::parse(Joplin::serialize(*item))->props == item->props);
    Joplin::Item odd{Joplin::Note, "T", "\nbody\n\nid: x\n", {{"id", id}, {"a", "x\ny\\nz"}}};
    assert(Joplin::parse(Joplin::serialize(odd))->body == odd.body && Joplin::parse(Joplin::serialize(odd))->props == odd.props);
    assert(!Joplin::parse("T\n\nid: ../../x\ntype_: 1") && !Joplin::parse("just text") && !Joplin::parse(""));
}

static QStringList titles(const QVariantList &l)
{
    QStringList out;
    for (const auto &v : l) out << v.toMap()["title"].toString();
    return out;
}

static void put(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    assert(f.open(QIODevice::WriteOnly) && f.write(data) == data.size());
}
static QByteArray get(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// What https://markdown.org/ lists beyond Qt's own Markdown.
#define CHECK(x) ((x) ? void() : void((++wrong, qWarning("line %d: %s", __LINE__, #x))))
static void testRender()
{
    Markdown::Look look;
    int wrong = 0; // all of them at once
    look.screen = true;
    const auto show = [&](const QString &md) { auto *d = new QTextDocument(qApp); Markdown::render(*d, md, look); return d; };
    const auto text = [&](const QString &md) { return show(md)->toPlainText(); };
    const auto format = [&](const QString &md, const QString &word) {
        const QTextCursor c = show(md)->find(word);
        if (c.isNull()) ++wrong, qWarning("no %s in: %s", qPrintable(word), qPrintable(text(md)));
        return c.charFormat();
    };
    const auto is = [&](const QString &md, const QString &want) { if (const QString got = text(md); got != want) ++wrong, qWarning("%s\n--- gives\n%s\n--- not\n%s", qPrintable(md), qPrintable(got), qPrintable(want)); };

    // What Qt does by itself still works.
    is("# T\n\n**b** *i* ~~s~~ `c` &copy; \\*", "T\nb i s c © *");
    CHECK(format("**b** x", "b").fontWeight() > QFont::Medium && format("~~s~~", "s").fontStrikeOut() && format("***x***", "x").fontItalic());
    is("Set\n===\n\nx\n\n---\n\ny", "Set\nx\n\ny");
    for (const char *md : {"1. **Money (crypto)**  \n   - one", "**Money (crypto)**\nnext", "**Note:**\nnext", "**Note:**<br>next", "a<br>**(Note)** b", "*Why?*\nnext", "- ~~gone.~~\n  next"}) // the line's end is no part of it
        if (const QString got = text(md); got.contains('*') || got.contains('~') || got.contains(" \u2028") || got.contains("\u2028 ")) ++wrong, qWarning("%s gives %s", md, qPrintable(got));
    CHECK(format("1. **Money (crypto)**  \n   - one", "crypto").fontWeight() > QFont::Medium);
    is("one\ntwo\\\nthree<br>four", "one\ntwo\nthree\nfour"); // a line's end shows, as in Joplin
    is("| a | b |\n|:--|--:|\n| ==x== | H~2~O |", text("| a | b |\n|:--|--:|\n| x | H2O |"));

    is("==mark== H~2~O x^2^ :rocket: :nope:", "mark H2O x2 🚀 :nope:");
    CHECK(format("==mark==", "mark").background().style() != Qt::NoBrush);
    CHECK(format("H~2~O", "2").verticalAlignment() == QTextCharFormat::AlignSubScript && format("x^2^", "2").verticalAlignment() == QTextCharFormat::AlignSuperScript);
    CHECK(format("==a **b** c==", "b").fontWeight() > QFont::Medium && format("==a **b** c==", "b").background().style() != Qt::NoBrush);
    is("`==a== ~b~ :rocket: $x$`\n\n```\n==a== [^1] <!-- c -->\n- [ ] code\n```", "==a== ~b~ :rocket: $x$\n==a== [^1] <!-- c -->\n- [ ] code");
    is("a == b == c ~5 ^ $5 and $6 10:30:45", "a == b == c ~5 ^ $5 and $6 10:30:45");
    is("[x](https://a.b/~c~?q==1==) https://a.b/~c~/x^2^", "x https://a.b/~c~/x^2^");
    is("<u>u</u> <kbd>Ctrl</kbd> <span style=\"color:#c0392b\">red **b**</span> a<!-- no\nno -->z", "u Ctrl red b a\nz");
    CHECK(format("<span style=\"color:#c0392b\">red</span>", "red").foreground().color() == QColor("#c0392b") && format("<u>uu</u>", "uu").fontUnderline());
    is("<u>open\n\nnext", "open\nnext");
    CHECK(!format("<u>open\n\nnext", "next").fontUnderline());

    // Checkboxes know their line; code is no checkbox.
    CHECK(format("# T\n- [ ] a\n```\n- [ ] code\n```\n1. [x] b", "☑").anchorHref() == "qroku-check:5" && format("> - [ ] q", "☐").anchorHref() == "qroku-check:0");

    is("A[^n] b[^n] c[^gone]\n\n[^n]: The *note*\n  goes on", "A1 b1 c[^gone]\n\n1. The note goes on ↩");
    auto *d = show("A[^n]\n\n## My Title!\n\n## Own {#me}\n\n## My title\n\n[^n]: x");
    CHECK(Markdown::anchor(*d, "fn-n") > Markdown::anchor(*d, "me") && Markdown::anchor(*d, "my-title") > 0 && Markdown::anchor(*d, "my-title-1") > Markdown::anchor(*d, "me") && Markdown::anchor(*d, "none") < 0);
    CHECK(!d->toPlainText().contains('{'));
    is("[TOC]\n\n# A\n\n## B *c*\n\n```\n# no\n```", "A\nB c\nA\nB c\n# no");
    is("---\ntitle: x\ntags: [a]\n---\nbody", "body");
    is("---\n\nnot front matter\n\n---", "\n\nnot front matter\n");
    is("Term\n: Says so\n: Twice", "Term\nSays so\nTwice");
    is("*[HTML]: Hyper Text\n\nHTML XHTML", "HTML XHTML");
    CHECK(format("*[HTML]: Hyper Text\n\nHTML", "HTML").anchorHref() == "qroku-abbr:Hyper Text");

    CHECK(text("> [!WARNING]\n> Careful **now**").contains("Warning\nCareful now") && text("> [!tip]- Own title\n> x").contains("Own title\nx"));
    is("!!! note \"Hey\"\n    in *it*\n\nout", "ℹ️ Hey\nin it\nout");
    CHECK(show("> [!NOTE]\n> x\n\ny")->find("x").blockFormat().background().style() != Qt::NoBrush && show("> [!NOTE]\n> x\n\ny")->find("y").blockFormat().background().style() == Qt::NoBrush);
    const QString fold = "<details>\n<summary>More</summary>\n\nin **it**\n\n</details>\n\nafter";
    CHECK(!text(fold).contains("in it") && text(fold).contains("▸ More") && text(fold).contains("after"));
    look.toggled = {0};
    CHECK(text(fold).contains("▾ More\nin it\nafter"));
    look.toggled = {};
    look.screen = false;
    CHECK(text(fold).contains("in it") && format("- [x] a", "☑").anchorHref().isEmpty()); // on paper all of it shows
    look.screen = true;
    is("<div align=\"center\">\n\nmid\n\n</div>\n\nx", "mid\nx");
    CHECK(show("<div align=\"center\">\n\nmid\n\n</div>")->find("mid").blockFormat().alignment() & Qt::AlignHCenter);

    look.width = 100;
    look.file = [](const QString &) { return QString(TEST_DATA "/../data/emoji/1f680.png"); };
    for (const char *md : {"![](:/0123456789abcdef0123456789abcdef)", "x ![alt](:/0123456789abcdef0123456789abcdef)", "![a \\[1\\].jpg](:/0123456789abcdef0123456789abcdef)", "<img src=\":/0123456789abcdef0123456789abcdef\" width=\"40\">"})
        CHECK((show(md)->toHtml().contains("1f680.png") && show(md)->toHtml().contains(QString(md).contains("40") ? "width=\"40\"" : "width=\"96\"")) || (qWarning("%s", qPrintable(show(md)->toHtml().section("<body", 1))), false));
    look.width = 0;
    CHECK(Markdown::math("\\alpha \\leq \\frac{1}{2}") == "α ≤ 1⁄2" && Markdown::math("\\sqrt{a+b}") == "√(a+b)");
    is("$E = mc^2$ and\n\n$$\n\\int_0^\\infty e^{-x}\\,dx = 1\n$$", "E = mc2 and\n∫0∞ e−x dx = 1");
    for (const char *odd : {"$$", "<details>", "</details>", "<summary>x", "[^a]: [^a]", "[^a]\n\n[^a]: [^a]", "!!!", "> [!", "==", "~", "^", "<!--", "`", "\\", "$\\frac{$", "$\\sqrt[$", "\uFDD2x\uFDD3\uFDD5q", ": x", "|a|\n|-|", "{#a}", "# {#a}", "<br>", "<center>"}) text(odd); // no crash, no hang
    assert(!wrong);
}
#undef CHECK

static void testBoard()
{
    Board::Page page{"grid", {{"pen", {{0, 0}, {10.5, 3}, {20, 30}}, "#ff0000", 3, {}}, {"arrow", {{5, 5}, {90, 40}}, "#00aa00", 2, {}},
        {"note", {{100, 0}, {280, 140}}, "#fff176", 3, "a <b> & \"c\"\n日本語 " + QString("long ").repeated(30)}, {"text", {{0, 200}, {50, 220}}, "#0000ff", 3, "hi"}}}, back;
    const QByteArray svg = Board::toSvg(page);
    assert(Board::fromSvg(svg, back) && back.paper == "grid" && back.items == page.items);
    QImage image;
    assert(image.loadFromData(svg, "svg") && image.width() > 300 && image.pixelColor(image.width() - 40, 40) == QColor("#fff176")); // any program sees the note
    assert(!Board::fromSvg("<svg xmlns=\"http://www.w3.org/2000/svg\"/>", back) && !Board::fromSvg(svg.first(250), back) && back.items == page.items);
    assert(Board::fromSvg(Board::toSvg({}), back) && back.items.isEmpty());
}

// Looks, pictures and whiteboards in the store, and across Joplin's format.
static void testStyle()
{
    QTemporaryDir dir;
    const QString db = dir.filePath("t.sqlite"), files = dir.filePath("resources");
    QImage photo(40, 20, QImage::Format_RGB32);
    photo.fill(Qt::red);
    photo.save(dir.filePath("a.bin"), "PNG");
    QVariantMap style{{"icon", "🚀"}, {"card", "#ff8800"}, {"back", ""}, {"pattern", "dots"}}, want = style;
    want.remove("back");
    QString note;
    {
        Store s(db);
        note = s.newNote(s.newFolder("F"), false);
        const QString folder = s.folders()[0].toMap()["id"].toString();
        assert(s.setFolderIcon(folder, "🎨") && s.setFolderIcon(folder, "") && s.folders()[0].toMap()["icon"] == "" && s.setFolderIcon(folder, "📚"));
        assert(s.setStyle(note, style) && s.note(note)["style"] == want && s.notes("all", "", "title")[0].toMap()["style"] == want);
        assert(s.setStyle(note, {}) && s.note(note)["style"].toMap().isEmpty() && s.setStyle(note, style));
        const QString pic = s.addPicture(QUrl::fromLocalFile(dir.filePath("a.bin"))), board = s.addBoard(Board::toSvg({}), "Board");
        assert(QFile::exists(files + '/' + pic + ".png") && s.addPicture(QUrl::fromLocalFile(db)).isEmpty() && s.addPicture(QUrl::fromLocalFile("/nope.png")).isEmpty());
        const QString body = "![](:/" + pic + ")\n![b](:/" + board + ")";
        assert(s.saveNote(note, "N", body) && s.boards(body).size() == 1 && s.boards(body)[0].toMap()["id"] == board);
        s.dropUnused({pic, board, "../x"});
        assert(QFile::exists(files + '/' + board + ".svg"));
        assert(s.saveNote(note, "N", "![](:/" + pic + ")"));
        s.dropUnused({pic, board});
        assert(!QFile::exists(files + '/' + board + ".svg") && QFile::exists(files + '/' + pic + ".png"));
    }
    assert(Joplin::exportNotes(dir.filePath("x.jex"), Joplin::Format::Jex, db, files).error.isEmpty());
    QDir().mkpath(dir.filePath("two"));
    { Store make(dir.filePath("two/t.sqlite")); }
    assert(Joplin::importNotes(dir.filePath("x.jex"), dir.filePath("two/t.sqlite"), dir.filePath("two/resources"), "I").error.isEmpty());
    Store t(dir.filePath("two/t.sqlite"));
    assert(t.note(note)["style"] == want);
    const auto had = t.folders();
    assert(std::any_of(had.begin(), had.end(), [](const QVariant &f) { return f.toMap()["icon"] == "📚"; }));
}

// Two devices and a folder between them.
static void testSync()
{
    using Joplin::SyncResult;
    QTemporaryDir dir;
    const QString shared = dir.filePath("shared");
    QDir().mkpath(shared);
    struct Device {
        QString db, files, shared;
        Store s;
        Device(const QString &d, const QString &shared) : db((QDir().mkpath(d), d + "/t.sqlite")), files(d + "/resources"), shared(shared), s(db) {}
        SyncResult sync()
        {
            int last = 0, of = 0; // the progress ends at its total, and never runs backwards
            const auto r = Joplin::sync(*Joplin::folderTarget(shared), "x", db, files, "Conflicts", [&](int done, int total) { assert(done == last + 1 && total >= done); last = done; of = total; });
            assert(!r.error.isEmpty() || last == of);
            assert(!r.error.isEmpty() || last >= r.uploaded + r.downloaded);
            return r;
        }
        QString id(const QString &title) { return s.notes("all", '"' + title + '"', "title").value(0).toMap()["id"].toString(); }
        QString body(const QString &title) { return s.note(id(title))["body"].toString(); }
    };
    Device a(dir.filePath("a"), shared), b(dir.filePath("b"), shared);
    const auto is = [](const SyncResult &r, int up, int down, int there, int here, int conflicts = 0) {
        if (!r.error.isEmpty() || r.uploaded != up || r.downloaded != down || r.removedThere != there || r.removedHere != here || r.conflicts != conflicts)
            qFatal("sync: %s up %d down %d there %d here %d conflicts %d, not %d %d %d %d %d", qPrintable(r.error), r.uploaded, r.downloaded, r.removedThere, r.removedHere, r.conflicts, up, down, there, here, conflicts);
    };
    assert(Joplin::importNotes(TEST_DATA "/joplin.jex", a.db, a.files, "Imported").error.isEmpty());
    is(a.sync(), 12, 0, 0, 0);
    is(a.sync(), 0, 0, 0, 0);
    assert(QFile::exists(shared + "/info.json") && QDir(shared + "/.resource").count() == 3);
    is(b.sync(), 0, 12, 0, 0);
    is(b.sync(), 0, 0, 0, 0);
    assert(b.s.folders() == a.s.folders() && b.s.tags() == a.s.tags() && b.body("Minutes") == a.body("Minutes") && QDir(b.files).entryList(QDir::Files) == QDir(a.files).entryList(QDir::Files));

    // Changes on both sides, of different notes; a deletion.
    const QString minutes = a.id("Minutes"), pay = a.id("Pay"), water = a.id("Water");
    assert(a.s.saveNote(minutes, "Minutes", "from a") && b.s.setDone(water, true) && b.s.deleteNote(pay));
    is(a.sync(), 1, 0, 0, 0);
    const auto r = b.sync(); // Pay goes, with its tags
    assert(r.error.isEmpty() && r.uploaded == 1 && r.downloaded == 1 && r.removedThere >= 1);
    is(a.sync(), 0, 1, 0, r.removedThere);
    assert(b.s.history(minutes).size() == 2); // what a sync replaces is kept
    assert(b.body("Minutes") == "from a" && a.id("Pay").isEmpty() && a.s.note(water)["done"].toBool());

    // The same note on both sides: b is later, its text goes to Conflicts, on both devices in the end.
    assert(a.s.saveNote(minutes, "Minutes", "a again") && b.s.saveNote(minutes, "Minutes", "b again"));
    is(a.sync(), 1, 0, 0, 0);
    is(b.sync(), 2, 1, 0, 0, 1);
    is(a.sync(), 0, 2, 0, 0);
    assert(a.s.note(minutes)["body"] == "a again" && a.s.notes(Joplin::kConflictFolder, "", "title").size() == 1);
    assert(a.s.note(a.s.notes(Joplin::kConflictFolder, "", "title")[0].toMap()["id"].toString())["body"] == "b again");

    // Deleted here, changed there: the change stays. Deleted there, changed here: a copy stays.
    assert(a.s.deleteNote(minutes) && b.s.saveNote(minutes, "Minutes", "still wanted"));
    assert(b.sync().error.isEmpty() && a.sync().error.isEmpty() && a.s.note(minutes)["body"] == "still wanted");
    assert(a.s.deleteNote(minutes) && a.sync().error.isEmpty() && b.s.saveNote(minutes, "Minutes", "edited in vain?"));
    auto conflict = b.sync();
    assert(conflict.conflicts == 1 && b.s.note(minutes).isEmpty() && b.s.notes(Joplin::kConflictFolder, "vain", "title").size() == 1);

    // A notebook deleted there with a new note in it here: it stays, and comes back there.
    assert(a.sync().error.isEmpty());
    const QString book = a.s.newFolder("Book");
    assert(a.sync().error.isEmpty() && b.sync().error.isEmpty());
    const QString late = b.s.newNote(book, false);
    assert(b.s.saveNote(late, "Late", "x") && a.s.trashFolder(book) && a.s.emptyTrash() && a.sync().error.isEmpty() && b.sync().error.isEmpty() && a.sync().error.isEmpty());
    assert(a.body("Late") == "x" && a.s.note(late)["folder"] == book && b.s.folders() == a.s.folders());

    // An open editor whose note a sync changes, then removes.
    assert(a.s.saveNote(late, "Late", "x2") && a.sync().error.isEmpty() && b.sync().error.isEmpty());
    assert(b.s.saveEdited(late, "Late", "x mine", "Late", "x", "Conflicts") && b.s.note(late)["body"] == "x mine" && b.s.notes("all", "x2", "title").size() == 1);
    assert(b.s.saveEdited(late, "Late", "x more", "Late", "x mine", "Conflicts") && b.s.notes("all", "x2", "title").size() == 1);
    assert(b.s.deleteNote(late) && b.s.saveEdited(late, "Late", "x last", "Late", "x more", "Conflicts") && b.s.notes("all", "\"x last\"", "title").size() == 1);
    assert(b.sync().error.isEmpty() && a.sync().error.isEmpty() && a.s.notes("all", "", "title").size() == b.s.notes("all", "", "title").size());

    // Items Qroku does not know stay as they are.
    const QString odd = shared + "/0123456789abcdef0123456789abcdef.md";
    put(odd, "id: 0123456789abcdef0123456789abcdef\nencryption_applied: 1\ntype_: 1");
    assert(a.sync().unreadable == 1 && a.sync().unreadable == 1 && QFile::exists(odd));
    put(odd, "id: 0123456789abcdef0123456789abcdef\ntype_: 13");
    assert(a.sync().skipped == 1 && a.sync().skipped == 1 && QFile::exists(odd));

    // Targets that are gone, emptied, too new or encrypted change nothing here.
    const auto count = a.s.notes("all", "", "title").size();
    const QByteArray info = get(shared + "/info.json");
    put(shared + "/info.json", QByteArray(info).replace("\"version\": 3", "\"version\": 4"));
    assert(a.sync().error.contains("newer"));
    put(shared + "/info.json", "{\"version\": 3, \"e2ee\": {\"value\": true}}");
    assert(a.sync().error.contains("encrypted"));
    put(shared + "/info.json", info);
    for (const QString &name : QDir(shared).entryList({"*.md"})) QFile::remove(shared + '/' + name);
    assert(!a.sync().error.isEmpty());
    QDir(shared).removeRecursively();
    QDir().mkpath(shared);
    assert(!a.sync().error.isEmpty() && a.s.notes("all", "", "title").size() == count);
    bool thrown = false;
    try { Joplin::folderTarget(dir.filePath("gone")); } catch (const Joplin::Failure &) { thrown = true; }
    assert(thrown);
}

static void testEncryption()
{
    // Made by Joplin 3.7.1, and by the library of older ones.
    QFile f(TEST_DATA "/encrypted.json");
    assert(f.open(QIODevice::ReadOnly));
    const auto o = QJsonDocument::fromJson(f.readAll()).object();
    const auto masters = o["masterKeys"].toArray();
    const QString password = o["password"].toString(), text = o["text"].toString(), id(32, 'a');
    Joplin::Keys keys, none;
    none.open(masters, password + "x");
    keys.open(masters, password);
    assert(none.opened().isEmpty() && none.knows(id) && keys.has(id) && keys.has(masters[0].toObject()["id"].toString()));
    assert(!keys.has(QString(32, 'b')) && keys.why(QString(32, 'b')).contains("2020"));
    for (const char *old : {"sjcl1a", "sjcl1b", "sjcl3"}) assert(keys.decrypt(o[QLatin1String(old)].toString()) == text);
    assert(keys.decrypt(o["tag"].toString()).startsWith("merah\n\nid: "));
    const auto file = [&](const QByteArray &from, bool encrypt) {
        QBuffer in, out;
        in.setData(from);
        in.open(QIODevice::ReadOnly);
        out.open(QIODevice::WriteOnly);
        if (encrypt) keys.encrypt(in, out, id); else keys.decrypt(in, out);
        return out.data();
    };
    assert(file(o["file"].toString().toLatin1(), false) == QByteArray::fromBase64(o["bytes"].toString().toLatin1()));
    // There and back, across the borders of the chunks, half characters included.
    const QString lone = QString(65535, 'x') + "😀" + QChar(0xD800) + "é";
    const QByteArray big = QByteArray(300000, 'y') + '\0';
    assert(keys.decrypt(keys.encrypt(lone, id)) == lone && keys.decrypt(keys.encrypt("", id)).isEmpty() && file(file(big, true), false) == big && file(file({}, true), false).isEmpty());
    assert(keys.encrypt("x", id) != keys.encrypt("x", id));
    // Anything altered or cut short is refused.
    const QString good = keys.encrypt("secret", id);
    const auto refused = [&](const QString &t) { try { keys.decrypt(t); } catch (const Joplin::Failure &) { return true; } return false; };
    const auto at = good.indexOf("\"ct\":\"") + 6;
    assert(refused(QString(good).replace(at, 1, good[at] == 'A' ? 'B' : 'A')) && refused(good.chopped(3)) && refused(good.left(48)) && refused("JED01") && refused({}));

    // Two devices and a target
    QTemporaryDir dir;
    const QString shared = dir.filePath("shared");
    QDir().mkpath(shared);
    struct Device {
        QString db, files, shared;
        Store s;
        Device(const QString &d, const QString &t) : db((QDir().mkpath(d), d + "/t.sqlite")), files(d + "/resources"), shared(t), s(db) {}
        Joplin::SyncResult sync(const QString &secret = {}, decltype(Joplin::Encryption::change) change = Joplin::Encryption::Keep) { return Joplin::sync(*Joplin::folderTarget(shared), "x", db, files, "Conflicts", {}, {secret, change}); }
    } a(dir.filePath("a"), shared), b(dir.filePath("b"), shared);
    // How many files there are encrypted: all or none.
    const auto sealed = [&] {
        int n = 0, all = 0;
        for (const QString &sub : {QString(), QString("/.resource")})
            for (const QFileInfo &i : QDir(shared + sub).entryInfoList({"????????????????????????????????*"}, QDir::Files)) { QFile in(i.filePath()); assert(in.open(QIODevice::ReadOnly)); ++all; n += in.readAll().contains("JED0100002"); }
        return n == all ? 1 : n ? -1 : 0;
    };
    assert(Joplin::importNotes(TEST_DATA "/joplin.jex", a.db, a.files, "Imported").error.isEmpty());
    assert(a.sync().encrypted == 0 && b.sync().downloaded == 12 && sealed() == 0);
    assert(a.sync({}, Joplin::Encryption::On).locked && sealed() == 0);
    auto r = a.sync("pw", Joplin::Encryption::On);
    assert(r.error.isEmpty() && r.encrypted == 1 && r.uploaded == 12 && sealed() == 1 && a.sync("pw").uploaded == 0);
    r = b.sync();
    assert(r.locked && r.encrypted == 1 && r.downloaded == 0);
    assert(b.sync("other").locked);
    r = b.sync("pw");
    assert(r.error.isEmpty() && r.conflicts == 0 && r.uploaded == 0 && b.sync("pw").downloaded == 0 && a.s.folders() == b.s.folders());
    const auto hashes = [](const QString &d) { QList<QByteArray> out; for (const QFileInfo &i : QDir(d).entryInfoList(QDir::Files, QDir::Name)) { QFile in(i.filePath()); assert(in.open(QIODevice::ReadOnly)); out << in.readAll(); } return out; };
    assert(hashes(a.files) == hashes(b.files));
    const QString note = a.s.notes("all", "Minutes", "title")[0].toMap()["id"].toString();
    assert(b.s.saveNote(note, "Minutes", "from b") && b.sync("pw").uploaded == 1 && a.sync("pw").downloaded == 1 && a.s.note(note)["body"] == "from b" && sealed() == 1);
    assert(b.s.setDue(note, 1800000000000.) && b.sync("pw").uploaded == 1 && a.sync("pw").downloaded == 1 && a.s.note(note)["due"] == 1800000000000.); // its alarm too

    // One item in another's place is not taken.
    const QString path = shared + '/' + note + ".md", other = a.s.notes("all", "-Minutes", "title")[0].toMap()["id"].toString();
    QFile was(path), swap(shared + '/' + other + ".md");
    assert(was.open(QIODevice::ReadOnly) && swap.open(QIODevice::ReadOnly));
    const QByteArray original = was.readAll();
    was.close();
    put(path, swap.readAll().replace(other.toLatin1(), note.toLatin1()));
    swap.close(); // Windows replaces no file that is open
    r = a.sync("pw");
    assert(r.error.isEmpty() && r.unreadable == 1 && a.sync("pw").unreadable == 1 && a.s.note(note)["body"] == "from b");
    put(path, original);
    assert(a.sync("pw").conflicts == 0 && a.sync("pw").unreadable == 0);

    // A target that says encryption is off gets nothing, until it is switched off here.
    QFile info(shared + "/info.json");
    assert(info.open(QIODevice::ReadOnly));
    auto json = QJsonDocument::fromJson(info.readAll()).object();
    info.close();
    json["e2ee"] = QJsonObject{{"value", false}, {"updatedTime", 9e12}};
    put(shared + "/info.json", QJsonDocument(json).toJson());
    assert(a.s.saveNote(note, "Minutes", "for my eyes") && a.sync("pw").error.contains("switched off") && sealed() == 1);
    r = a.sync("pw", Joplin::Encryption::Off);
    assert(r.error.isEmpty() && r.encrypted == 0 && r.uploaded == 12 && sealed() == 0);
    assert(b.sync("pw").error.contains("switched off") && b.sync("pw", Joplin::Encryption::Off).error.isEmpty() && b.s.note(note)["body"] == "for my eyes" && sealed() == 0);
    assert(b.sync("pw", Joplin::Encryption::On).encrypted == 1 && sealed() == 1); // with the key from before
    assert(info.open(QIODevice::ReadOnly) && QJsonDocument::fromJson(info.readAll())["masterKeys"].toArray().size() == 1);
}

static void testHistory()
{
    const auto shown = [](const QString &a, const QString &b, int context = 3) {
        QString out;
        for (const auto &l : Diff::lines(a, b, context)) {
            out += QChar(l.kind);
            if (l.kind == '@') out += QString::number(l.before);
            for (const auto &p : l.parts) out += p.changed ? '[' + p.text + ']' : p.text;
            out += '|';
        }
        return out;
    };
    assert(shown("a\nb\nc", "a\nx\nc") == " a|-b|+x| c|");
    assert(shown("same", "same").isEmpty() && shown("", "new") == "+new|" && shown("old", "") == "-old|");
    assert(shown("1\n2\n3\n4\n5\n6", "1\n2\n3\n4\n5\n6\n7", 1) == "@5| 6|+7|");
    assert(shown("the quick brown fox", "the slow brown fox") == "-the [quick] brown fox|+the [slow] brown fox|");
    // Any two texts: the lines give back both.
    quint32 seed = 7;
    const auto random = [&](int n) { return int((seed = seed * 1664525 + 1013904223) >> 16) % n; };
    for (int round = 0; round < 300; ++round) {
        QStringList a, b;
        for (int i = random(12) + 1; i > 0; --i) a << QString(QChar('a' + random(4)));
        for (int i = random(12) + 1; i > 0; --i) b << QString(QChar('a' + random(4)));
        QStringList was, is;
        const auto all = Diff::lines(a.join('\n'), b.join('\n'), 99);
        for (const auto &l : all) { if (l.kind != '+') was << l.parts[0].text; if (l.kind != '-') is << l.parts[0].text; }
        assert(a == b ? all.isEmpty() : was == a && is == b);
    }
    QStringList far, away;
    for (int i = 0; i < 4000; ++i) { far << "a" + QString::number(i); away << "b" + QString::number(i); }
    assert(Diff::count(far.join('\n'), away.join('\n')).added == 4000);

    QTemporaryDir dir;
    Store s(dir.filePath("t.sqlite"));
    const QString folder = s.newFolder("F"), id = s.newNote(folder, false), text = QString("long line\n").repeated(40);
    assert(s.saveNote(id, "T", "one") && s.history(id).size() == 1); // there was nothing before
    assert(s.saveNote(id, "T", "one\n" + text) && s.history(id).size() == 2); // the first change is kept
    assert(s.saveNote(id, "T", "one\n" + text + "x") && s.history(id).size() == 2); // the next, a moment later, is not
    assert(s.saveNote(id, "T2", "two") && s.history(id).size() == 3); // much is gone: kept
    const auto h = s.history(id);
    assert(h[0].toMap()["id"].toLongLong() == 0 && h[0].toMap()["removed"].toInt() > 40 && h[2].toMap()["added"].toInt() == 1);
    const auto c = s.changes(id, h[2].toMap()["id"].toLongLong(), 0, "green", "red");
    assert(c.size() == 4 && c[0].toMap()["text"].toString().contains("T") && c[3].toMap()["text"] == "two");
    assert(s.restoreVersion(id, h[1].toMap()["id"].toLongLong()) && s.note(id)["title"] == "T" && s.note(id)["body"] == "one\n" + text + "x");
    assert(s.history(id).size() == 4 && !s.changes(id, -1, 0, "green", "red").isEmpty());
    const QString other = s.newNote(folder, false);
    assert(s.saveNote(other, "O", "<b>&") && s.changes(other, -1, 0, "green", "red")[1].toMap()["text"] == "&lt;b&gt;&amp;");
    assert(!s.restoreVersion(other, h[1].toMap()["id"].toLongLong()) || s.note(other)["body"] == "<b>&"); // another note's version
    assert(s.deleteNote(id) && s.history(id).isEmpty()); // forgotten with the note
}

static void testOrder()
{
    QTemporaryDir dir;
    Store s(dir.filePath("t.sqlite"));
    const QString a = s.newFolder("Work"), b = s.newFolder("Deep", a), c = s.newFolder("Home");
    assert(!s.moveFolder(a, b) && !s.moveFolder(a, a) && s.moveFolder(b, c) && s.moveFolder(a, b) && !s.moveFolder(c, a) && s.moveFolder(a, "") && s.moveFolder(b, a));
    const QString one = s.newNote(a, false), two = s.newNote(b, true), three = s.newNote(c, false);
    assert(s.saveNote(one, "One 100%", "see https://x.y/z") && s.saveNote(two, "Two", "links [One](:/" + one + ")") && s.saveNote(three, "Three", "ÄPFEL note:taking"));
    assert(s.setTags(one, {" Big  Idea ", "x", "X", ""}) && s.tagsOf(one) == (QStringList{"big idea", "x"}) && s.setTags(two, {"x"}) && s.tags().size() == 2);
    assert(s.setTags(one, {"big idea"}) && s.tagsOf(one) == QStringList{"big idea"} && s.tagsOf(two) == QStringList{"x"} && s.setTags(one, {"big idea"}) && s.tagsOf(one).size() == 1);
    const auto found = [&](const QString &q) { QStringList out; for (const auto &n : s.notes("all", q, "title")) out << n.toMap()["title"].toString().left(3); out.sort(); return out.join(' '); };
    const auto is = [&](const char *q, const char *want) { if (found(q) != want) qFatal("search %s: \"%s\", not \"%s\"", q, qPrintable(found(q)), want); };
    is("tag:x", "Two"); is("tag:\"big idea\"", "One"); is("tag:b*", "One"); is("-tag:x", "One Thr");
    is("notebook:work", "One Two"); is("notebook:deep", "Two"); is("type:todo", "Two"); is("type:note", "One Thr");
    is("iscompleted:0", "Two"); is("iscompleted:1", ""); is("title:t*o", "Two"); is("body:links", "Two");
    is("any:1 tag:x title:three", "Thr Two"); is("created:day-1", "One Thr Two"); is("-created:day-1", ""); is("updated:2020 one", "One Two"); is("created:29990101", "");
    is("https://x.y", "One"); is("note:taking", "Thr"); is("100%", "One"); is("a%b", ""); is("' OR 1=1 --", ""); is("-one", "Thr"); is("any:1", "One Thr Two");
    assert(s.find("tw").size() == 1 && s.find("").size() == 3 && s.linksTo(one).size() == 1 && s.linksTo(one)[0].toMap()["title"] == "Two" && s.linksTo(two).isEmpty());

    assert(s.setStyle(two, {{"icon", "🚀"}}));
    const QString copy = s.duplicateNote(two);
    const auto n = s.note(copy), o = s.note(two);
    assert(copy != two && n["title"] == "Two (copy)" && n["body"] == o["body"] && n["folder"] == b && n["todo"].toBool() && n["style"] == o["style"] && s.tagsOf(copy) == QStringList{"x"} && s.duplicateNote("nothing").isEmpty());
    assert(s.setTags(copy, {}) && s.tagsOf(two) == QStringList{"x"});

    const QString file = dir.filePath("Report 1.pdf"), script = dir.filePath("run.sh"), back = dir.filePath("back.pdf");
    put(file, "%PDF-1.4 x"); put(script, "#!/bin/sh\n");
    const auto f = s.addFile(QUrl::fromLocalFile(file)), g = s.addFile(QUrl::fromLocalFile(script));
    assert(f["title"] == "Report 1.pdf" && !f["picture"].toBool() && s.attachment(f["id"].toString())["safe"].toBool() && !s.attachment(g["id"].toString())["safe"].toBool());
    assert(s.saveAttachment(f["id"].toString(), QUrl::fromLocalFile(back)) && get(back) == "%PDF-1.4 x" && s.attachment("0123456789abcdef0123456789abcdef").isEmpty());
}

static void testHtml()
{
    const auto md = [](const QString &html) { return Joplin::htmlToMarkdown(html); };
    const auto is = [&](const QString &html, const QString &want) {
        if (md(html) != want) qFatal("%s\ngave:\n%s\nnot:\n%s", qPrintable(html), qPrintable(md(html)), qPrintable(want));
    };
    is("<h2>Head</h2><p>a <b>bold </b>and <i>it</i> &amp; &#x65E5;&eacute;</p><p>two</p>", "## Head\n\na **bold** and *it* & 日é\n\ntwo");
    is("<div>one</div><div>two</div><div><br/></div><div>three</div>", "one\ntwo\nthree");
    is("<ul><li>a</li><li>b<ol><li>c</li><li>d</li></ol></li><li>e</li></ul><p>f</p>", "- a\n- b\n  1. c\n  2. d\n- e\n\nf");
    is("<ul style=\"--en-todo:true;\"><li style=\"--en-checked:true;\"><div>x</div></li><li style=\"--en-checked:false;\"><div>y</div></li></ul>", "- [x] x\n- [ ] y");
    is("<div><en-todo checked=\"true\"/>done</div><div><en-todo/>open</div>", "- [x] done\n- [ ] open");
    is("<pre>if (a &lt; b)\n  *p = 1;</pre>", "```\nif (a < b)\n  *p = 1;\n```");
    is("<table><tr><th>A</th><th>B</th></tr><tr><td>1</td><td><div>2</div></td></tr></table>", "| A | B |\n| --- | --- |\n| 1 | 2 |");
    // What a cell holds stays in its cell, and nothing of it goes on after the table
    is("<table><tr><td><h3>A</h3>x</td><td><ul><li>one</li><li>two</li></ul></td></tr><tr><td><blockquote>q|r</blockquote></td><td>2<hr></td></tr></table><p>after</p><ul><li>item</li></ul>",
       "| A x | one two |\n| --- | --- |\n| q\\|r | 2 |\n\nafter\n\n- item");
    is("<table><tr><td>1<br>2</td><td><pre>a = 1\nb | 2</pre></td></tr></table><p>after</p>", "1 2\n\n```\na = 1\nb | 2\n```\n\nafter");
    is("<table><tr><td><table><tr><td>in</td></tr></table></td><td>out</td></tr></table><p>after</p>", "| in |\n| --- |\n\nout\n\nafter");
    { // any muddle of tags: no crash (with sanitizers, no step outside either), and the words are all there
        const QStringList tags{"table", "tr", "td", "th", "pre", "ul", "ol", "li", "blockquote", "h2", "p", "div", "a href='x|y'", "a", "b", "i", "code", "br", "hr", "img src='p'", "input type='checkbox'", "s"};
        QRandomGenerator r(7);
        for (int i = 0; i < 3000; ++i) {
            QString soup;
            for (int k = 0; k < 40; ++k) soup += (r.bounded(3) ? "<" + tags[r.bounded(tags.size())] : "</" + tags[r.bounded(tags.size())].section(' ', 0, 0)) + "> w" + QString::number(k) + "w ";
            const QString made = Joplin::htmlToMarkdown(soup);
            for (int k = 0; k < 40; ++k) if (!made.contains("w" + QString::number(k) + "w")) qFatal("w%dw is lost: %s\n%s", k, qPrintable(soup), qPrintable(made));
        }
    }
    is("<a href=\"https://e.org/a b(c)\">link</a> <a href=\"javascript:x()\">no</a><script>evil()</script>", "[link](https://e.org/a%20b%28c%29) no");
    is("1. not a list, *not bold*, snake_case <br>- nor this", "1\\. not a list, \\*not bold\\*, snake_case  \n- nor this");
    is("<blockquote><p>q1</p><p>q2</p></blockquote>", "> q1\n>\n> q2");
    is("plain < text & more", "plain \\< text & more");
}

static void testForeign()
{
    QTemporaryDir dir;
    const QString db = dir.filePath("t.sqlite"), files = dir.filePath("resources"), vault = dir.filePath("My vault");
    Store s(db);
    const auto body = [&](const QString &title) { return s.note(s.notes("all", '"' + title + '"', "title").value(0).toMap()["id"].toString())["body"].toString(); };
    const QByteArray png = QByteArray::fromBase64("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==");
    put(dir.filePath("secret.txt"), "outside");
    put(vault + "/.obsidian/hidden.md", "no");
    put(vault + "/pics/a b.png", png);
    put(vault + "/Alpha.md", "---\ntitle: \"Alpha: one\"\ncreated: 2020-01-02 03:04:05Z\nupdated: 2021-01-02T03:04:05Z\ntags:\n  - Work\n  - \"two words\"\ncssclass: wide\n---\n\n"
                             "[[Beta|see]] ![[a b.png|300]] ![x](pics/a%20b.png \"t\") [out](../secret.txt) [web](https://e.org) [[Nowhere]]\n```\n[[Beta]]\n```\n");
    put(vault + "/sub/Beta.md", "back to [Alpha](../Alpha.md#top)\r\nnext");
    put(vault + "/sub/deep/page.html", "<html><head><title>Page</title></head><body><p>hi <img src='../../pics/a b.png' alt=pic></p></body></html>");
    put(vault + "/list.txt", "\xEF\xBB\xBF" "plain ünï");
    auto r = Joplin::importNotes(vault, db, files, "Imported");
    qInfo("vault: \"%s\" notes %d folders %d tags %d resources %d missing %d", qPrintable(r.error), int(r.notes), int(r.folders), int(r.tags), int(r.resources), int(r.missing));
    for (const auto &n : s.notes("all", "", "title")) qInfo("  %s", qPrintable(n.toMap()["title"].toString()));
    assert(r.error.isEmpty() && r.notes == 4 && r.folders == 3 && r.tags == 2 && r.resources == 1 && r.missing == 0);
    const auto alpha = s.note(s.notes("all", "\"Alpha: one\"", "title").value(0).toMap()["id"].toString());
    const QString beta = s.notes("all", "next", "title").value(0).toMap()["id"].toString(), pic = QDir(files).entryList(QDir::Files).value(0).left(32);
    assert(alpha["body"] == QString("---\ncssclass: wide\n---\n\n[see](:/%1) ![a b.png](:/%2) ![x](:/%2 \"t\") [out](../secret.txt) [web](https://e.org) [[Nowhere]]\n```\n[[Beta]]\n```\n").arg(beta, pic));
    assert(alpha["updated"].toDateTime().toUTC().toString(Qt::ISODate) == "2021-01-02T03:04:05Z");
    assert(body("back to") == QString("back to [Alpha](:/%1)\nnext").arg(alpha["id"].toString()) || body("back to").startsWith("back to [Alpha](:/"));
    assert(body("Page") == QString("hi ![pic](:/%1)").arg(pic) && body("plain") == "plain ünï");
    assert(s.folders()[0].toMap()["title"] == "My vault" && s.folders()[2].toMap()["depth"] == 2);

    // Evernote. The second import finds the tag "work" again.
    const QByteArray hash = QCryptographicHash::hash(png, QCryptographicHash::Md5).toHex();
    put(dir.filePath("Ever.enex"), "<?xml version=\"1.0\"?><!DOCTYPE en-export SYSTEM \"x.dtd\"><en-export><note><title>Trip</title><content><![CDATA[<?xml version=\"1.0\"?><!DOCTYPE en-note SYSTEM \"y\"><en-note><div>Go <b>now</b></div><en-media type=\"image/png\" hash=\"" + hash
        + "\"/></en-note>]]></content><created>20190203T040506Z</created><tag>work</tag><note-attributes><source-url>https://e.org</source-url><reminder-order>1</reminder-order><reminder-done-time>20190204T000000Z</reminder-done-time></note-attributes><resource><data encoding=\"base64\">\n" + png.toBase64()
        + "\n</data><mime>image/png</mime><resource-attributes><file-name>p.png</file-name></resource-attributes></resource></note></en-export>");
    r = Joplin::importNotes(dir.filePath("Ever.enex"), db, files, "Imported");
    assert(r.error.isEmpty() && r.notes == 1 && r.resources == 1 && r.tags == 0 && s.tags().size() == 2);
    assert(body("Trip").startsWith("Go **now**\n![p.png](:/") && s.notes("all", "Trip", "title")[0].toMap()["done"].toBool());
    put(dir.filePath("cut.enex"), "<en-export><note><title>x</title>");
    assert(!Joplin::importNotes(dir.filePath("cut.enex"), db, files, "Imported").error.isEmpty());
    assert(!Joplin::importNotes(dir.filePath("t.sqlite"), db, files, "Imported").error.isEmpty());

    // Out and in again: the same notes. The other formats: one file for each, links that lead somewhere.
    const QString out = dir.filePath("out");
    QDir().mkpath(out);
    auto e = Joplin::exportNotes(out, Joplin::Format::FrontMatter, db, files);
    assert(e.error.isEmpty() && e.notes == 5 && e.resources == 2 && e.missing == 0);
    const QByteArray text = get(e.where + "/My vault/Alpha_ one.md");
    assert(text.startsWith("---\ntitle: \"Alpha: one\"\n") && text.contains("  - Work\n") && text.contains("](../My%20vault/sub/Beta.md)") && text.contains("(../_resources/a%20b.png \"t\")"));
    {
        Store again(dir.filePath("again.sqlite"));
        const auto back = Joplin::importNotes(e.where, dir.filePath("again.sqlite"), dir.filePath("resources2"), "Imported");
        assert(back.error.isEmpty() && back.notes == 5 && back.resources == 2 && back.tags == 2);
        const auto n = again.note(again.notes("all", "\"Alpha: one\"", "title").value(0).toMap()["id"].toString());
        static const QRegularExpression id(":/[0-9a-f]{32}");
        assert(n["title"] == "Alpha: one" && n["updated"] == alpha["updated"] && n["body"].toString().replace(id, ":/") == alpha["body"].toString().replace(id, ":/"));
        assert(again.notes("all", "Trip", "title")[0].toMap()["done"].toBool());
    }
    e = Joplin::exportNotes(out, Joplin::Format::Html, db, files);
    assert(e.error.isEmpty() && e.where.endsWith("(2)") && get(e.where + "/My vault/Alpha_ one.html").contains("href=\"../My%20vault/sub/Beta.html\"") && QFile::exists(e.where + "/_resources/a b.png"));
    e = Joplin::exportNotes(out, Joplin::Format::Pdf, db, files);
    assert(e.error.isEmpty() && e.notes == 5 && get(e.where + "/Ever/Trip.pdf").startsWith("%PDF"));
    e = Joplin::exportNotes(out, Joplin::Format::Raw, db, files);
    assert(e.error.isEmpty() && QDir(e.where + "/resources").count() == 4);
    const auto raw = Joplin::importNotes(e.where, db, files, "Imported");
    assert(raw.error.isEmpty() && raw.notes == 0 && raw.kept == 13);
    assert(Joplin::exportNote(alpha["id"].toString(), dir.filePath("one.html"), Joplin::Format::Html, db, files).error.isEmpty());
    assert(get(dir.filePath("one.html")).contains("src=\"data:image/png;base64,") && !get(dir.filePath("one.html")).contains(":/" + pic.toLatin1()));
    // One note as Markdown: its pictures beside it, once, and never over a file that was there.
    QDir().mkpath(dir.filePath("My one_files"));
    for (int n = 0; n < 2; ++n) assert(Joplin::exportNote(alpha["id"].toString(), dir.filePath("My one.md"), Joplin::Format::Markdown, db, files).error.isEmpty());
    const QStringList beside = QDir(dir.filePath("My one_files")).entryList(QDir::Files);
    assert(beside.size() == 1 && get(dir.filePath("My one.md")).contains("](My%20one_files/") && !get(dir.filePath("My one.md")).contains(":/" + pic.toLatin1()));
    { QFile other(dir.filePath("My one_files/" + beside[0])); assert(other.open(QIODevice::WriteOnly) && other.write("mine") == 4); }
    assert(Joplin::exportNote(alpha["id"].toString(), dir.filePath("My one.md"), Joplin::Format::Markdown, db, files).error.isEmpty());
    assert(get(dir.filePath("My one_files/" + beside[0])) == "mine" && QDir(dir.filePath("My one_files")).entryList(QDir::Files).size() == 2);
    assert(!Joplin::exportNotes(dir.filePath("none"), Joplin::Format::Pdf, db, files).error.isEmpty());
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);

    testRender();
    testBoard();
    testStyle();
    testHtml();
    testForeign();
    testSeveral();
    testImport();
    testSync();
    testEncryption();
    testHistory();
    testOrder();

    // Markdown
    const QString md = "# T\n- [ ] a\n```\n- [ ] code\n```\n1. [x] b\n\nend";
    assert(Markdown::toggleCheckbox(md, 1).contains("- [x] a"));
    assert(Markdown::toggleCheckbox(Markdown::toggleCheckbox(md, 5), 5) == md);
    assert(Markdown::toggleCheckbox(md, 0) == md && Markdown::toggleCheckbox(md, 99) == md);
    assert(Markdown::firstLine("\n\n## - [ ] Hello\nx") == "Hello");
    assert(Markdown::firstLine("![Whiteboard](:/0123456789abcdef0123456789abcdef)") == "Whiteboard" && Markdown::firstLine("![](:/a)\nSee [this](https://e.org/a) [x]") == "See this [x]");

    QTemporaryDir dir;
    const QString path = dir.filePath("t.sqlite");
    QString keep;
    {
        Store s(path);
        assert(s.ready());
        const QString work = s.newFolder("Work"), sub = s.newFolder("Sub", work), home = s.newFolder("Home");
        assert(titles(s.folders()) == QStringList({"Home", "Work", "Sub"}));
        assert(s.folders()[2].toMap()["depth"] == 1);

        const QString a = s.newNote(work, false), b = s.newNote(sub, true);
        assert(s.saveNote(a, "Alpha", "100% catalogue 日本語"));
        assert(s.saveNote(b, "", "# Beta\ncat"));
        assert(titles(s.notes("all", "", "title")) == QStringList({"Beta", "Alpha"})); // open to-do first
        // An alarm rings for a to-do that is still to be done; Joplin reads the same property.
        assert(s.alarms().isEmpty() && s.note(b)["due"] == 0 && s.setDue(b, 1800000000000.) && s.setDue(a, 5)); // a is no to-do
        assert(s.alarms().size() == 1 && s.alarms()[0].toMap() == QVariantMap({{"id", b}, {"title", "Beta"}, {"due", 1800000000000LL}}) && s.note(b)["due"] == 1800000000000.);
        assert(s.trashNote(b) && s.alarms().isEmpty() && s.restoreNote(b) && s.alarms().size() == 1);
        assert(s.setDue(b, 0) && s.alarms().isEmpty() && s.setDue(b, 7) && s.setTodo(b, false) && s.setTodo(b, true) && s.alarms().isEmpty());
        assert(s.setDue(b, 7) && s.alarms().size() == 1);
        assert(s.setDone(b, true) && s.note(b)["done"].toBool());
        assert(s.alarms().isEmpty() && s.setDue(b, 0));

        assert(s.notes("all", "cat", "updated").size() == 2);
        assert(titles(s.notes("all", "cat -logue", "updated")) == QStringList{"Beta"});
        assert(titles(s.notes("all", "0%", "updated")) == QStringList{"Alpha"}); // % is no wildcard
        assert(s.notes("all", "1_0", "updated").isEmpty());
        assert(s.notes("all", "本語", "updated").size() == 1);
        assert(s.notes("all", "\"100% cat\"", "updated").size() == 1);

        // A trashed notebook takes everything along; restoring a note brings its notebooks back.
        assert(s.trashFolder(work));
        assert(titles(s.folders()) == QStringList{"Home"});
        assert(s.notes("trash", "", "updated").size() == 2 && s.notes("all", "cat", "updated").isEmpty());
        assert(s.restoreNote(b));
        assert(titles(s.folders()) == QStringList({"Home", "Work", "Sub"}));
        assert(s.emptyTrash() && s.note(a).isEmpty() && !s.note(b).isEmpty());
        assert(s.moveNote(b, home) && s.notes(home, "", "updated").size() == 1);

        // Saving the same text again does not touch the note.
        int changes = 0;
        QObject::connect(&s, &Store::changed, [&] { ++changes; });
        assert(s.saveNote(b, "", "# Beta\ncat") && changes == 0);
        keep = b;
    }
    {
        Store s(path); // still there after a restart
        assert(s.ready() && s.note(keep)["body"] == "# Beta\ncat");
    }
    {
        const QString name = "newer";
        { auto db = QSqlDatabase::addDatabase("QSQLITE", name); db.setDatabaseName(path); assert(db.open()); QSqlQuery(db).exec("PRAGMA user_version = 99"); }
        QSqlDatabase::removeDatabase(name);
        const QString newer = dir.filePath("newer.sqlite"); // as another program left it, without our WAL mode
        { auto db = QSqlDatabase::addDatabase("QSQLITE", name); db.setDatabaseName(newer); assert(db.open()); QSqlQuery(db).exec("PRAGMA user_version = 99"); }
        QSqlDatabase::removeDatabase(name);
        const auto bytes = [&] { QFile f(newer); assert(f.open(QIODevice::ReadOnly)); return f.readAll(); };
        const QByteArray before = bytes();
        assert(!Store(path).ready() && !Store(newer).ready()); // written by a newer version: refuse
        assert(bytes() == before); // and leave alone
    }
    assert(!Store("/nonexistent/x.sqlite").ready());
    puts("ok");
}

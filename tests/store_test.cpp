#include "../src/foreign.h"
#include "../src/joplin.h"
#include "../src/markdown.h"
#include "../src/publish.h"
#include "../src/connection.h"
#include "../src/store.h"
#include "../src/sync.h"
#include <QGuiApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QRegularExpression>
#include <QEventLoop>
#include <QFile>
#include <QTemporaryDir>
#include <cassert>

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
        SyncResult sync() { return Joplin::sync(*Joplin::folderTarget(shared), "x", db, files, "Conflicts"); }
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
    assert(!Joplin::exportNotes(dir.filePath("none"), Joplin::Format::Pdf, db, files).error.isEmpty());
}

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);

    testHtml();
    testForeign();
    testImport();
    testSync();

    // Markdown
    const QString md = "# T\n- [ ] a\n```\n- [ ] code\n```\n1. [x] b\n\nend";
    const QString p = Markdown::preview(md);
    assert(p.contains("- [☐\uFE0E](qroku-check:1) a"));
    assert(p.contains("```\n- [ ] code\n```")); // code stays as written
    assert(p.contains("1. [☑\uFE0E](qroku-check:5) b"));
    assert(Markdown::toggleCheckbox(md, 1).contains("- [x] a"));
    assert(Markdown::toggleCheckbox(Markdown::toggleCheckbox(md, 5), 5) == md);
    assert(Markdown::toggleCheckbox(md, 0) == md && Markdown::toggleCheckbox(md, 99) == md);
    assert(Markdown::firstLine("\n\n## - [ ] Hello\nx") == "Hello");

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
        assert(s.setDone(b, true) && s.note(b)["done"].toBool());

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

#include "../src/joplin.h"
#include "../src/markdown.h"
#include "../src/store.h"
#include <QCoreApplication>
#include <QDir>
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
    assert(!Joplin::importJex(variant(bytes.left(bytes.size() / 2 + 100)), db, files, "Imported").error.isEmpty());
    assert(!Joplin::importJex(variant("not a tar"), db, files, "Imported").error.isEmpty());
    assert(!Joplin::importJex(dir.filePath("missing"), db, files, "Imported").error.isEmpty());
    assert(s.folders().isEmpty() && s.notes("all", "", "title").isEmpty() && QDir(files).isEmpty());

    QVariantMap r;
    QEventLoop loop;
    QObject::connect(&s, &Store::imported, &loop, [&](const QVariantMap &result) { r = result; loop.quit(); });
    s.importJex(QUrl::fromLocalFile(jex), "Imported");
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
    const auto again = Joplin::importJex(jex, db, files, "Imported");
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
    const auto back = Joplin::importJex(out, db2, dir.filePath("t2/resources"), "Imported");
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

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    testImport();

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

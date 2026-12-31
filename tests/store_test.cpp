#include "../src/markdown.h"
#include "../src/store.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cassert>

static QStringList titles(const QVariantList &l)
{
    QStringList out;
    for (const auto &v : l) out << v.toMap()["title"].toString();
    return out;
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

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
        assert(!Store(path).ready()); // written by a newer version: refuse
    }
    assert(!Store("/nonexistent/x.sqlite").ready());
    puts("ok");
}

// What every sync target has to do. make() gives a new one, on a place that may be emptied.
#pragma once
#include "server.h"
#include "../src/joplin.h"
#include "../src/store.h"
#include "../src/sync.h"
#include <QBuffer>
#include <QDir>
#include <QTemporaryDir>

using Make = std::function<std::unique_ptr<Joplin::Target>()>;

static void emptied(const Make &make)
{
    const auto t = make();
    const auto had = t->list();
    for (auto it = had.cbegin(); it != had.cend(); ++it) t->remove(it.key());
}

static void check(const Make &make)
{
    emptied(make);
    {
        const auto t = make();
        const QString a = QString(31, '0') + "1.md";
        const QByteArray rest = "\n\nid: " + a.left(32).toUtf8() + "\nparent_id: \ncreated_time: 2026-01-01T00:00:00.000Z\nupdated_time: 2026-01-01T00:00:00.000Z\ntype_: 1"; // Joplin Server reads it
        QBuffer in, out;
        in.setData("one" + rest); in.open(QIODevice::ReadOnly);
        out.open(QIODevice::ReadWrite);
        assert(t->list().isEmpty() && !t->read(a, out));
        const QString v1 = t->write(a, in, "");
        assert(!v1.isEmpty() && t->list() == (QHash<QString, QString>{{a, v1}}));
        assert(t->write(a, in, "").isNull() && t->write(a, in, "\"other\"").isNull());
        in.close(); in.setData("three" + rest); in.open(QIODevice::ReadOnly);
        const QString v2 = t->write(a, in, v1);
        assert(!v2.isEmpty() && v2 != v1 && t->write(a, in, v1).isNull() && t->list()[a] == v2);
        assert(!t->write(".resource/x", in, {}).isNull() && !t->write(".resource/x", in, {}).isNull() && t->list().size() == 1);
        assert(t->read(a, out) && out.data().startsWith("three") && t->read(".resource/x", out));
        t->remove(a);
        t->remove(a);
        assert(t->list().isEmpty());
    }

    // Two devices
    QTemporaryDir dir;
    struct Device {
        QString db, files;
        Make make;
        Store s;
        Device(const QString &d, const Make &m) : db((QDir().mkpath(d), d + "/t.sqlite")), files(d + "/resources"), make(m), s(db) {}
        Joplin::SyncResult sync() { return Joplin::sync(*make(), "x", db, files, "Conflicts"); }
    } a(dir.filePath("a"), make), b(dir.filePath("b"), make);
    assert(Joplin::importNotes(TEST_DATA "/joplin.jex", a.db, a.files, "Imported").error.isEmpty());
    auto r = a.sync();
    if (!r.error.isEmpty()) qFatal("%s", qPrintable(r.error));
    assert(r.uploaded == 12);
    r = b.sync();
    assert(r.error.isEmpty() && r.downloaded == 12 && a.s.folders() == b.s.folders());
    assert(QDir(a.files).entryList(QDir::Files) == QDir(b.files).entryList(QDir::Files));
    r = b.sync();
    assert(r.error.isEmpty() && r.downloaded + r.uploaded == 0);
    const QString id = a.s.notes("all", "Minutes", "title")[0].toMap()["id"].toString();
    assert(a.s.saveNote(id, "Minutes", "from a") && b.s.saveNote(id, "Minutes", "from b") && a.sync().uploaded == 1);
    r = b.sync();
    assert(r.error.isEmpty() && r.conflicts == 1 && b.s.note(id)["body"] == "from a");
    assert(a.sync().downloaded == 2 && a.s.deleteNote(id) && a.sync().removedThere >= 1 && b.sync().removedHere >= 1 && b.s.note(id).isEmpty());

    // An emptied folder changes nothing here.
    const auto count = a.s.notes("all", "", "title").size();
    emptied(make);
    assert(a.sync().error.contains("lost") && a.s.notes("all", "", "title").size() == count);
}

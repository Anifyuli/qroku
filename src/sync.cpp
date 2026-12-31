#include "sync.h"
#include "connection.h"
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSqlRecord>
#include <QTemporaryDir>
#include <QVersionNumber>

// How it works. sync_items remembers, for every item that both sides had after the last run, the
// target's version of the file and the local updated_time. Comparing both with the present tells who
// changed what since, deletions included. Joplin compares times instead, but it accepts any order.
// Joplin takes no locks on file targets, so neither does this (joplinserver.cpp has one): write() refuses to replace a file that
// changed since it was listed, and the next run sorts it out.

namespace Joplin {
namespace {
class FolderTarget : public Target {
public:
    explicit FolderTarget(const QString &path) : m_dir(path)
    {
        // Not created: a folder that is gone may be a drive that is not plugged in.
        if (path.isEmpty() || !m_dir.exists()) throw Failure{"the folder is not there: " + path};
    }
    QHash<QString, QString> list() override
    {
        QHash<QString, QString> out;
        for (const QFileInfo &f : m_dir.entryInfoList(QDir::Files)) out.insert(f.fileName(), version(f));
        return out;
    }
    bool read(const QString &name, QIODevice &out) override
    {
        QFile in(m_dir.filePath(name));
        if (!in.exists()) return false;
        if (!in.open(QIODevice::ReadOnly)) throw Failure{in.errorString()};
        copy(in, out);
        if (in.error() != QFile::NoError) throw Failure{in.errorString()};
        return true;
    }
    QString write(const QString &name, QIODevice &in, const QString &expected) override
    {
        const QString path = m_dir.filePath(name);
        if (!expected.isNull() && version(QFileInfo(path)) != expected) return {};
        if (name.contains('/') && !m_dir.mkpath(name.section('/', 0, -2))) throw Failure{"cannot write to " + m_dir.path()};
        QSaveFile out(path); // whole or not at all
        if (!out.open(QIODevice::WriteOnly)) throw Failure{out.errorString()};
        copy(in, out);
        if (!out.commit()) throw Failure{out.errorString()};
        return version(QFileInfo(path));
    }
    void remove(const QString &name) override
    {
        QFile f(m_dir.filePath(name));
        if (f.exists() && !f.remove()) throw Failure{f.errorString()};
    }
private:
    // ponytail: two changes within a millisecond that keep the size look like one.
    static QString version(const QFileInfo &f) { return f.exists() ? QString::number(f.lastModified().toMSecsSinceEpoch()) + '-' + QString::number(f.size()) : QString(""); }
    static void copy(QIODevice &in, QIODevice &out)
    {
        for (;;) {
            const QByteArray part = in.read(1 << 16);
            if (part.isEmpty()) return;
            if (out.write(part) != part.size()) throw Failure{out.errorString()};
        }
    }
    QDir m_dir;
};

const QList<QPair<int, QString>> kTables{{Folder, "folders"}, {Resource, "resources"}, {Tag, "tags"}, {Note, "notes"}, {NoteTag, "note_tags"}};
QString tableOf(int type) { for (const auto &t : kTables) if (t.first == type) return t.second; return {}; }

class Synchronizer : Connection {
public:
    Synchronizer(Target &target, const QString &key, const QString &database, const QString &resourceDir, const QString &conflictFolder, const SyncProgress &progress)
        : Connection(database), m_target(target), m_key(key), m_files(resourceDir), m_conflictFolder(conflictFolder), m_progress(progress) {}

    void run(SyncResult &result)
    {
        m_result = &result;
        for (auto q = exec("SELECT item_id, item_type, sync_time, version FROM sync_items WHERE target = ?", {m_key}); q.next();)
            m_known.insert(q.value(0).toString(), {q.value(1).toInt(), q.value(2).toLongLong(), q.value(3).toString()});
        prepare();
        const auto files = m_target.list();
        for (auto it = files.cbegin(); it != files.cend(); ++it)
            if (it.key().size() == 35 && it.key().endsWith(".md") && validId(it.key().left(32))) m_remote.insert(it.key().left(32), it.value());
        // A drive swapped or a folder emptied by accident must not empty the notes here too.
        const bool synced = std::any_of(m_known.cbegin(), m_known.cend(), [](const Known &k) { return k.type > 0; });
        if (!files.contains("info.json") || (synced && m_remote.isEmpty())) throw Failure{"the target has lost its notes. Nothing was changed here"};

        if (!m_files.mkpath(".")) throw Failure{"cannot create " + m_files.path()};
        m_total = int(pendingHere().size());
        for (auto it = m_remote.cbegin(); it != m_remote.cend(); ++it) m_total += isNew(it.key(), it.value());
        download();
        removeHere();
        m_total = m_done + int(pendingHere().size()); // conflicts add some, and what came down may settle others
        upload();
        removeThere();
        if (!m_refused.isEmpty()) throw Failure{m_refused}; // told, but the rest is done
    }

private:
    struct Known { int type; qint64 time; QString version; }; // type 0: not ours to touch

    bool isNew(const QString &id, const QString &version) const
    {
        const auto known = m_known.constFind(id);
        return known == m_known.cend() || known->version != version;
    }
    // What changed here since the last run, in the order in which it goes up.
    QList<QPair<int, QString>> pendingHere()
    {
        QList<QPair<int, QString>> out;
        for (const auto &[type, table] : kTables)
            for (auto q = exec("SELECT id, updated_time FROM " + table); q.next();) {
                const auto known = m_known.constFind(q.value(0).toString());
                if (known == m_known.cend() || (known->type > 0 && known->time != q.value(1).toLongLong())) out.append({type, q.value(0).toString()});
            }
        return out;
    }
    void step()
    {
        ++m_done;
        if (m_progress) m_progress(m_done, qMax(m_done, m_total));
    }

    void prepare()
    {
        QBuffer data;
        data.open(QIODevice::ReadWrite);
        if (!m_target.read("info.json", data)) {
            const auto files = m_target.list();
            if (!m_known.isEmpty()) throw Failure{"the target has lost its notes. Nothing was changed here"};
            for (const QString &name : files.keys())
                if (name.size() == 35 && name.endsWith(".md")) throw Failure{"the target was made by an old Joplin. Upgrade it with a current one first"};
            // What Joplin 3.7 writes to a new target. Times of 0 let any client's own settings win.
            const auto unset = [](const QJsonValue &v) { return QJsonObject{{"value", v}, {"updatedTime", 0}}; };
            write("info.json", QJsonDocument(QJsonObject{{"version", 3}, {"e2ee", unset(false)}, {"activeMasterKeyId", unset("")}, {"masterKeys", QJsonArray()}, {"ppk", unset(QJsonValue::Null)}, {"appMinVersion", "3.0.0"}}).toJson(), "");
            write(".sync/version.txt", "2", {}); // tells Joplin 1.x that it is too old
            return;
        }
        const auto info = QJsonDocument::fromJson(data.data()).object();
        const int version = info["version"].toInt();
        if (version < 1) throw Failure{"the target's info.json is damaged"};
        if (version < 3) throw Failure{"the target was made by an old Joplin. Upgrade it with a current one first"};
        if (version > 3 || QVersionNumber::fromString(info["appMinVersion"].toString()) >= QVersionNumber(3, 8)) throw Failure{"the target needs a newer version of Qroku"};
        if (info["e2ee"].toObject()["value"].toBool()) throw Failure{"the target is encrypted, which Qroku cannot do yet"};
    }

    QString write(const QString &name, const QByteArray &bytes, const QString &expected)
    {
        QBuffer in;
        in.setData(bytes);
        in.open(QIODevice::ReadOnly);
        return m_target.write(name, in, expected);
    }

    // The store writes at the same time: every change here is one short transaction.
    template <typename Work> void atomically(const Work &work)
    {
        exec("BEGIN IMMEDIATE");
        try {
            work();
            exec("COMMIT");
        } catch (...) {
            m_db.rollback();
            throw;
        }
    }
    void know(const QString &id, int type, qint64 time, const QString &version)
    {
        exec("INSERT OR REPLACE INTO sync_items (target, item_id, item_type, sync_time, version) VALUES (?, ?, ?, ?, ?)", {m_key, id, type, time, version});
        m_known.insert(id, {type, time, version});
    }
    void forget(const QString &id)
    {
        exec("DELETE FROM sync_items WHERE target = ? AND item_id = ?", {m_key, id});
        m_known.remove(id);
    }
    // updated_time, or -1 if it is not here.
    qint64 localTime(int type, const QString &id)
    {
        auto q = exec("SELECT updated_time FROM " + tableOf(type) + " WHERE id = ?", {id});
        return q.next() ? q.value(0).toLongLong() : -1;
    }

    void download()
    {
        QTemporaryDir staging(m_files.filePath("sync-XXXXXX")); // same file system: moving is a rename
        if (!staging.isValid()) throw Failure{staging.errorString()};
        for (auto it = m_remote.cbegin(); it != m_remote.cend(); ++it) {
            const QString id = it.key(), version = it.value();
            if (!isNew(id, version)) { m_result->skipped += m_known[id].type == 0; continue; }
            step();
            QBuffer data;
            data.open(QIODevice::ReadWrite);
            if (!m_target.read(id + ".md", data)) continue; // removed since it was listed: next time
            auto item = parse(QString::fromUtf8(data.data()));
            const auto on = [&](const char *key) { return item->props.value(key).toInt() != 0; };
            if (!item || tableOf(item->type).isEmpty() || item->props["id"].toLower() != id || on("encryption_applied") || on("is_locked") || on("is_conflict")) {
                atomically([&] { know(id, 0, 0, version); });
                ++m_result->skipped;
                continue;
            }
            const QString file = staging.filePath(id);
            bool haveFile = false;
            if (item->type == Resource) {
                QFile out(file);
                if (!out.open(QIODevice::WriteOnly)) throw Failure{out.errorString()};
                haveFile = m_target.read(".resource/" + id, out);
                if (!out.flush()) throw Failure{out.errorString()};
                if (!haveFile) ++m_result->missing;
            }
            atomically([&] { take(*item, version, haveFile ? file : QString()); });
        }
    }

    // The target has something new; what is here may have changed as well.
    void take(const Item &item, const QString &version, const QString &file)
    {
        const QString id = item.props["id"].toLower();
        const qint64 here = localTime(item.type, id);
        const auto known = m_known.constFind(id);
        const bool changedHere = here >= 0 && (known == m_known.cend() || known->time != here);
        if (changedHere && item.type == Note) {
            auto q = exec("SELECT title, body FROM notes WHERE id = ?", {id});
            q.next();
            const QString title = q.value(0).toString(), body = q.value(1).toString();
            q.finish();
            if (title != item.title || body != item.body) keepCopy(id);
        } else if (changedHere && here > item.time("updated_time")) {
            // Nothing a person wrote at length: the later change wins, and goes up below.
            know(id, item.type, item.time("updated_time"), version);
            return;
        }
        if (!file.isEmpty()) {
            const QString to = resourceFile(item);
            QFile::remove(to);
            if (!QFile::rename(file, to)) throw Failure{"cannot write " + to};
        }
        Row row = toRow(item);
        if (item.type == Note) // replacing a row is no update: its text would not be kept by itself
            exec("INSERT INTO versions (note_id, time, taken, title, body) SELECT id, updated_time, ?, title, body FROM notes WHERE id = ? AND (title <> ? OR body <> ?)",
                 {QDateTime::currentMSecsSinceEpoch(), id, item.title.isNull() ? "" : item.title, item.body.isNull() ? "" : item.body});
        exec("INSERT OR REPLACE INTO " + tableOf(item.type) + " (" + row.columns.join(", ") + ") VALUES (" + QStringList(row.columns.size(), "?").join(", ") + ")", row.values);
        know(id, item.type, item.time("updated_time"), version);
        ++m_result->downloaded;
    }

    QString resourceFile(const Item &item) const
    {
        const Row row = toRow(item);
        const QString ext = row.values[row.columns.indexOf("file_extension")].toString(), id = item.props["id"].toLower();
        return m_files.filePath(ext.isEmpty() ? id : id + '.' + ext);
    }

    void keepCopy(const QString &id)
    {
        const QString folder = kConflictFolder;
        const qint64 t = QDateTime::currentMSecsSinceEpoch();
        if (localTime(Folder, folder) < 0) exec("INSERT INTO folders (id, title, created_time, updated_time, user_created_time, user_updated_time) VALUES (?, ?, ?, ?, ?, ?)", {folder, m_conflictFolder, t, t, t, t});
        else exec("UPDATE folders SET deleted_time = 0, updated_time = ? WHERE id = ? AND deleted_time > 0", {t, folder});
        exec("INSERT INTO notes (id, parent_id, title, body, is_todo, todo_completed, created_time, updated_time, user_created_time, user_updated_time, extra)"
             " SELECT ?, ?, title, body, is_todo, todo_completed, ?, ?, user_created_time, user_updated_time, extra FROM notes WHERE id = ?", {QUuid::createUuid().toString(QUuid::Id128), folder, t, t, id});
        ++m_result->conflicts;
    }

    // Items that both sides had and the target has no more.
    void removeHere()
    {
        for (const int type : {int(NoteTag), int(Note), int(Tag), int(Resource), int(Folder), 0}) {
            QStringList gone;
            for (auto it = m_known.cbegin(); it != m_known.cend(); ++it) if (it->type == type && !m_remote.contains(it.key())) gone << it.key();
            // Notebooks from the inside out: one that still holds something stays, and goes up again.
            for (bool again = true; again;) {
                again = false;
                for (const QString &id : QStringList(gone))
                    atomically([&] {
                        const qint64 here = type ? localTime(type, id) : -1;
                        if (here >= 0) {
                            const bool changed = here != m_known[id].time;
                            if (type == Folder && exec("SELECT 1 FROM notes WHERE parent_id = ? UNION SELECT 1 FROM folders WHERE parent_id = ?", {id, id}).next()) return;
                            if (type == Resource && exec("SELECT 1 FROM notes WHERE instr(body, ?) > 0", {":/" + id}).next()) { forget(id); gone.removeOne(id); return; }
                            if (changed && type == Note) keepCopy(id);
                            if (type == Note) exec("DELETE FROM note_tags WHERE note_id = ?", {id});
                            if (type == Resource) {
                                auto q = exec("SELECT * FROM resources WHERE id = ?", {id});
                                q.next();
                                QFile::remove(resourceFile(fromRow(Resource, q.record())));
                            }
                            exec("DELETE FROM " + tableOf(type) + " WHERE id = ?", {id});
                            ++m_result->removedHere;
                        }
                        forget(id);
                        gone.removeOne(id);
                        again = type == Folder;
                    });
            }
            for (const QString &id : std::as_const(gone)) atomically([&] { forget(id); });
        }
    }

    void upload()
    {
        const auto pending = pendingHere();
        for (const auto &[type, id] : pending) {
            step();
            auto q = exec("SELECT * FROM " + tableOf(type) + " WHERE id = ?", {id});
            if (!q.next()) continue;
            const Item item = fromRow(type, q.record());
            const qint64 time = q.value("updated_time").toLongLong();
            q.finish();
            const auto known = m_known.constFind(id);
            const bool fresh = known == m_known.cend();
            if (type == Note && fresh && item.title.isEmpty() && item.body.isEmpty()) continue; // just made, nothing in it yet
            QString version;
            try {
                if (type == Resource && fresh) { // its bytes never change here
                    QFile in(resourceFile(item));
                    if (!in.open(QIODevice::ReadOnly)) { ++m_result->missing; continue; }
                    m_target.write(".resource/" + id, in, {});
                }
                version = write(id + ".md", serialize(item).toUtf8(), fresh ? QString("") : known->version);
            } catch (const Refused &f) {
                m_refused = '"' + item.title + "\": " + f.message;
                continue;
            }
            if (version.isNull()) continue; // someone else was faster
            atomically([&] { know(id, type, time, version); });
            ++m_result->uploaded;
        }
    }

    // Items that both sides had and that were deleted here.
    void removeThere()
    {
        const auto ids = m_known.keys();
        for (const QString &id : ids) {
            const Known known = m_known[id];
            if (known.type == 0 || !m_remote.contains(id) || localTime(known.type, id) >= 0) continue;
            m_target.remove(id + ".md");
            if (known.type == Resource) m_target.remove(".resource/" + id);
            atomically([&] { forget(id); });
            ++m_result->removedThere;
        }
    }

    Target &m_target;
    QString m_key;
    QDir m_files;
    QString m_conflictFolder;
    SyncProgress m_progress;
    int m_done = 0, m_total = 0;
    QString m_refused; // why, for the last one
    QHash<QString, Known> m_known;
    QHash<QString, QString> m_remote; // id → version
    SyncResult *m_result = nullptr;
};
}

std::unique_ptr<Target> folderTarget(const QString &path) { return std::make_unique<FolderTarget>(path); }

SyncResult sync(Target &target, const QString &key, const QString &database, const QString &resourceDir, const QString &conflictFolder, const SyncProgress &progress)
{
    SyncResult result;
    try {
        Synchronizer(target, key, database, resourceDir, conflictFolder, progress).run(result);
    } catch (const Failure &f) {
        result.error = f.message;
    }
    return result;
}
}

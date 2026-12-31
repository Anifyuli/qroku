#include "sync.h"
#include "connection.h"
#include "crypt.h"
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
#include <QTemporaryFile>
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
    Synchronizer(Target &target, const QString &key, const QString &database, const QString &resourceDir, const QString &conflictFolder, const SyncProgress &progress, const Encryption &encryption)
        : Connection(database), m_target(target), m_key(key), m_files(resourceDir), m_conflictFolder(conflictFolder), m_progress(progress), m_encryption(encryption) {}

    void run(SyncResult &result)
    {
        m_result = &result;
        for (auto q = exec("SELECT item_id, item_type, sync_time, version, key FROM sync_items WHERE target = ?", {m_key}); q.next();)
            m_known.insert(q.value(0).toString(), {q.value(1).toInt(), q.value(2).toLongLong(), q.value(3).toString(), q.value(4).toString()});
        prepare();
        const auto files = m_target.list();
        for (auto it = files.cbegin(); it != files.cend(); ++it)
            if (it.key().size() == 35 && it.key().endsWith(".md") && validId(it.key().left(32))) m_remote.insert(it.key().left(32), it.value());
        // A drive swapped or a folder emptied by accident must not empty the notes here too.
        const bool synced = std::any_of(m_known.cbegin(), m_known.cend(), [](const Known &k) { return k.type > 0; });
        if (!files.contains("info.json") || (synced && m_remote.isEmpty())) throw Failure{"the target has lost its notes. Nothing was changed here"};
        settleEncryption(files["info.json"]);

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
    // key: the one it is encrypted with there, "" for none. Type 0: not ours to touch; if only because
    // it could not be decrypted, key is kTried and the keys that were open.
    struct Known { int type; qint64 time; QString version, key; };
    static inline const QString kTried = "tried:";

    bool isNew(const QString &id, const QString &version) const
    {
        const auto known = m_known.constFind(id);
        return known == m_known.cend() || known->version != version || (known->key.startsWith(kTried) && known->key != kTried + m_keys.opened());
    }
    // What changed here since the last run, in the order in which it goes up.
    QList<QPair<int, QString>> pendingHere()
    {
        QList<QPair<int, QString>> out;
        for (const auto &[type, table] : kTables)
            for (auto q = exec("SELECT id, updated_time, extra LIKE '%\"share_id\":%' OR extra LIKE '%\"is_shared\":\"1\"%' FROM " + table); q.next();) {
                const auto known = m_known.constFind(q.value(0).toString());
                // Not changed, but still there as it was before encryption was switched on or off: again.
                // What is shared with others stays as it is, or they could not read it.
                if (known == m_known.cend() || (known->type > 0 && (known->time != q.value(1).toLongLong() || (known->key.isEmpty() != m_active.isEmpty() && !q.value(2).toBool())))) out.append({type, q.value(0).toString()});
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
    }

    // Finds the key to encrypt with, or switches encryption on or off if that is asked.
    void settleEncryption(const QString &version)
    {
        QBuffer data;
        data.open(QIODevice::ReadWrite);
        if (!m_target.read("info.json", data)) throw Failure{"the target has lost its notes. Nothing was changed here"};
        auto info = QJsonDocument::fromJson(data.data()).object();
        auto keys = info["masterKeys"].toArray();
        QString active = info["activeMasterKeyId"].toObject()["value"].toString();
        const bool was = info["e2ee"].toObject()["value"].toBool();
        const bool on = m_encryption.change == Encryption::Keep ? was : m_encryption.change == Encryption::On;
        // Whoever has the target in their hands must not be able to have the notes sent in the clear.
        if (!on && m_encryption.change == Encryption::Keep && std::any_of(m_known.cbegin(), m_known.cend(), [](const Known &k) { return k.type > 0 && !k.key.isEmpty(); })) {
            m_result->encrypted = 1;
            throw Failure{"encryption was switched off on the target. If that was you, switch it off in Qroku's settings too"};
        }
        m_result->encrypted = was;
        m_keys.open(keys, m_encryption.password);
        if (on && !was && !m_keys.has(active)) {
            bool any = false; // keys in use that this password does not open
            active.clear();
            for (const auto &k : std::as_const(keys)) {
                const QString id = k.toObject()["id"].toString();
                if (k.toObject()["enabled"].toInt(1) == 0) continue;
                if (m_keys.has(id)) active = id; else any = true;
            }
            if (active.isEmpty()) {
                if (any || m_encryption.password.isEmpty()) lock("the target has a key already, and this master password does not fit");
                keys.append(Keys::make(m_encryption.password));
                active = keys.last().toObject()["id"].toString();
                m_keys.open({keys.last()}, m_encryption.password);
            }
        }
        if (on && !m_keys.has(active)) lock("the target is encrypted: " + m_keys.why(active));
        if (on != was) {
            const auto now = double(QDateTime::currentMSecsSinceEpoch());
            info["e2ee"] = QJsonObject{{"value", on}, {"updatedTime", now}};
            if (on) info["activeMasterKeyId"] = QJsonObject{{"value", active}, {"updatedTime", now}};
            info["masterKeys"] = keys;
            if (write("info.json", QJsonDocument(info).toJson(), version).isNull()) throw Failure{"another device changed the target at the same time. Try again"};
            m_result->encrypted = on;
        }
        if (on) m_active = active;
    }
    [[noreturn]] void lock(const QString &why)
    {
        m_result->locked = true;
        throw Failure{why};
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
    void know(const QString &id, int type, qint64 time, const QString &version, const QString &key)
    {
        exec("INSERT OR REPLACE INTO sync_items (target, item_id, item_type, sync_time, version, key) VALUES (?, ?, ?, ?, ?, ?)", {m_key, id, type, time, version, key.isNull() ? QString("") : key});
        m_known.insert(id, {type, time, version, key});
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
            if (!isNew(id, version)) { if (m_known[id].type == 0) ++(m_known[id].key.isEmpty() ? m_result->skipped : m_result->unreadable); continue; }
            step();
            QBuffer data;
            data.open(QIODevice::ReadWrite);
            if (!m_target.read(id + ".md", data)) continue; // removed since it was listed: next time
            auto item = parse(QString::fromUtf8(data.data()));
            const auto on = [&](const char *key) { return item->props.value(key).toInt() != 0; };
            if (!item || tableOf(item->type).isEmpty() || item->props["id"].toLower() != id || on("is_locked") || on("is_conflict")) {
                atomically([&] { know(id, 0, 0, version, {}); });
                ++m_result->skipped;
                continue;
            }
            const auto unreadable = [&] {
                atomically([&] { know(id, 0, 0, version, kTried + m_keys.opened()); });
                ++m_result->unreadable;
            };
            QString key;
            if (on("encryption_applied")) {
                const QString sealed = item->props["encryption_cipher_text"];
                key = Keys::keyOf(sealed.left(64).toLatin1());
                std::optional<Item> plain;
                try { plain = parse(m_keys.decrypt(sealed)); } catch (const Failure &) {}
                // It has to be this very item: whoever has the target could have swapped them.
                if (!plain || plain->type != item->type || plain->props["id"].toLower() != id) { unreadable(); continue; }
                plain->props["updated_time"] = item->props["updated_time"];
                item = plain;
            }
            const QString file = staging.filePath(id);
            bool haveFile = false;
            if (item->type == Resource) {
                QFile out(file);
                if (!out.open(QIODevice::WriteOnly)) throw Failure{out.errorString()};
                haveFile = m_target.read(".resource/" + id, out);
                if (!out.flush()) throw Failure{out.errorString()};
                out.close();
                if (!haveFile) ++m_result->missing;
                else if (!decryptFile(file, item->props.take("encryption_blob_encrypted").toInt() != 0)) { unreadable(); continue; }
            }
            atomically([&] { take(*item, version, haveFile ? file : QString(), key); });
        }
    }

    // In place, if it is encrypted. The item may say otherwise: it and its file do not change at the same moment.
    bool decryptFile(const QString &file, bool said)
    {
        QFile in(file), out(file + ".plain");
        if (!in.open(QIODevice::ReadOnly)) throw Failure{in.errorString()};
        const QString key = Keys::keyOf(in.peek(64));
        if (key.isEmpty() || (!said && !m_keys.knows(key))) return true;
        if (!m_keys.has(key)) return false;
        if (!out.open(QIODevice::WriteOnly)) throw Failure{out.errorString()};
        try {
            m_keys.decrypt(in, out);
        } catch (const Failure &) {
            if (out.error() != QFile::NoError) throw; // the disk is full
            return false;
        }
        if (!out.flush()) throw Failure{out.errorString()};
        in.close();
        out.close();
        if (!QFile::remove(file) || !QFile::rename(out.fileName(), file)) throw Failure{"cannot write " + file};
        return true;
    }

    // The target has something new; what is here may have changed as well.
    void take(const Item &item, const QString &version, const QString &file, const QString &key)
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
            know(id, item.type, item.time("updated_time"), version, key);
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
        know(id, item.type, item.time("updated_time"), version, key);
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

    // What the others need without the key, to know which item it is, stays readable, as in Joplin.
    Item sealed(const Item &item, const QString &key) const
    {
        Item out;
        out.type = item.type;
        // The other lines have to be there, empty: Joplin takes a missing one for NULL, and its database refuses that.
        static const QHash<int, QStringList> lines{
            {Folder, {"created_time", "user_created_time", "user_updated_time", "is_shared", "master_key_id", "icon", "user_data"}},
            {Resource, {"mime", "filename", "created_time", "user_created_time", "user_updated_time", "file_extension", "encryption_blob_encrypted", "size", "is_shared", "master_key_id", "user_data", "blob_updated_time", "ocr_text", "ocr_details", "ocr_status", "ocr_error", "ocr_driver_id"}},
            {Tag, {"created_time", "user_created_time", "user_updated_time", "is_shared", "parent_id", "user_data"}},
            {Note, {"created_time", "is_conflict", "latitude", "longitude", "altitude", "author", "source_url", "is_todo", "todo_due", "todo_completed", "source", "source_application", "application_data", "order", "user_created_time", "user_updated_time", "markup_language", "is_shared", "share_id", "conflict_original_id", "master_key_id", "user_data"}},
            {NoteTag, {"created_time", "user_created_time", "user_updated_time", "is_shared"}}};
        for (const QString &name : lines[item.type]) out.props[name] = "";
        for (const char *name : {"id", "note_id", "tag_id", "parent_id", "share_id", "updated_time", "deleted_time", "is_locked", "extracted_resource_ids"})
            if (item.props.contains(name)) out.props[name] = item.props[name];
        out.props["encryption_applied"] = "1";
        out.props["encryption_cipher_text"] = m_keys.encrypt(serialize(item), key);
        return out;
    }

    void upload()
    {
        const auto pending = pendingHere();
        for (const auto &[type, id] : pending) {
            step();
            auto q = exec("SELECT * FROM " + tableOf(type) + " WHERE id = ?", {id});
            if (!q.next()) continue;
            Item item = fromRow(type, q.record());
            const qint64 time = q.value("updated_time").toLongLong();
            q.finish();
            const auto known = m_known.constFind(id);
            const bool fresh = known == m_known.cend();
            if (type == Note && fresh && item.title.isEmpty() && item.body.isEmpty()) continue; // just made, nothing in it yet
            const QString was = fresh ? QString() : known->key;
            const bool shared = !fresh && (!item.props["share_id"].isEmpty() || item.props["is_shared"].toInt());
            const QString key = shared ? was : m_active;
            if (shared && was.isEmpty() && !m_active.isEmpty()) { m_refused = '"' + item.title + "\": it is shared or published without encryption, and Qroku sends nothing unencrypted while encryption is on"; continue; }
            if (!key.isEmpty() && !m_keys.has(key)) { m_refused = '"' + item.title + "\": " + m_keys.why(key); continue; }
            QString version;
            try {
                if (type == Resource && (fresh || was != key)) { // its bytes never change here
                    QFile in(resourceFile(item));
                    if (!in.open(QIODevice::ReadOnly)) { ++m_result->missing; continue; }
                    QTemporaryFile sealed(m_files.filePath("sync-XXXXXX"));
                    if (!key.isEmpty()) {
                        if (!sealed.open()) throw Failure{sealed.errorString()};
                        m_keys.encrypt(in, sealed, key);
                        if (!sealed.seek(0)) throw Failure{sealed.errorString()};
                    }
                    m_target.write(".resource/" + id, key.isEmpty() ? static_cast<QIODevice &>(in) : sealed, {});
                }
                if (type == Resource) item.props["encryption_blob_encrypted"] = key.isEmpty() ? "0" : "1";
                version = write(id + ".md", serialize(key.isEmpty() ? item : sealed(item, key)).toUtf8(), fresh ? QString("") : known->version);
            } catch (const Refused &f) {
                m_refused = '"' + item.title + "\": " + f.message;
                continue;
            }
            if (version.isNull()) continue; // someone else was faster
            atomically([&] { know(id, type, time, version, key); });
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
    Encryption m_encryption;
    Keys m_keys;
    QString m_active; // the key to encrypt with, "" for none
    int m_done = 0, m_total = 0;
    QString m_refused; // why, for the last one
    QHash<QString, Known> m_known;
    QHash<QString, QString> m_remote; // id → version
    SyncResult *m_result = nullptr;
};
}

std::unique_ptr<Target> folderTarget(const QString &path) { return std::make_unique<FolderTarget>(path); }

SyncResult sync(Target &target, const QString &key, const QString &database, const QString &resourceDir, const QString &conflictFolder, const SyncProgress &progress, const Encryption &encryption)
{
    SyncResult result;
    try {
        Synchronizer(target, key, database, resourceDir, conflictFolder, progress, encryption).run(result);
    } catch (const Failure &f) {
        result.error = f.message;
    }
    return result;
}
}

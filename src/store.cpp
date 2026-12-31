#include "store.h"
#include "connection.h"
#include "joplin.h"
#include "markdown.h"
#include "publish.h"
#include "sync.h"
#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QMimeDatabase>
#include <QSaveFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QThread>
#include <QUuid>

static QString newId() { return QUuid::createUuid().toString(QUuid::Id128); }
static QString path(const QUrl &file) { return file.isLocalFile() ? file.toLocalFile() : file.toString(); } // Android: content://…
static qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }

static const int kSchema = 3;

Store::Store(const QString &path, QObject *parent) : QObject(parent)
{
    m_db = QSqlDatabase::addDatabase("QSQLITE", newId());
    m_db.setDatabaseName(path);
    if (!m_db.open()) {
        qCritical("cannot open %s: %s", qPrintable(path), qPrintable(m_db.lastError().text()));
        return;
    }
    bool ok = true;
    auto version = query("PRAGMA user_version", {}, &ok);
    const int have = ok && version.next() ? version.value(0).toInt() : -1;
    version.finish();
    if (have < 0 || have > kSchema) { // unreadable, or written by a newer Qroku: hands off
        qCritical("%s has schema %d, this version knows %d", qPrintable(path), have, kSchema);
        return;
    }
    query("PRAGMA journal_mode=WAL"); // writes to the file, so only now
    // Each step brings the file from version i to i + 1.
    static const QList<QStringList> steps{
        {
            "CREATE TABLE folders (id TEXT PRIMARY KEY, title TEXT NOT NULL DEFAULT '', parent_id TEXT NOT NULL DEFAULT '',"
            " created_time INT NOT NULL, updated_time INT NOT NULL, deleted_time INT NOT NULL DEFAULT 0)",
            "CREATE TABLE notes (id TEXT PRIMARY KEY, parent_id TEXT NOT NULL DEFAULT '', title TEXT NOT NULL DEFAULT '',"
            " body TEXT NOT NULL DEFAULT '', created_time INT NOT NULL, updated_time INT NOT NULL,"
            " is_todo INT NOT NULL DEFAULT 0, todo_completed INT NOT NULL DEFAULT 0, deleted_time INT NOT NULL DEFAULT 0)",
            "CREATE INDEX notes_parent ON notes (parent_id)",
        },
        { // Joplin's other items; "extra" holds its properties that have no column here, as JSON
            "ALTER TABLE folders ADD COLUMN user_created_time INT NOT NULL DEFAULT 0",
            "ALTER TABLE folders ADD COLUMN user_updated_time INT NOT NULL DEFAULT 0",
            "ALTER TABLE folders ADD COLUMN extra TEXT NOT NULL DEFAULT '{}'",
            "UPDATE folders SET user_created_time = created_time, user_updated_time = updated_time",
            "ALTER TABLE notes ADD COLUMN user_created_time INT NOT NULL DEFAULT 0",
            "ALTER TABLE notes ADD COLUMN user_updated_time INT NOT NULL DEFAULT 0",
            "ALTER TABLE notes ADD COLUMN extra TEXT NOT NULL DEFAULT '{}'",
            "UPDATE notes SET user_created_time = created_time, user_updated_time = updated_time",
            "CREATE TABLE tags (id TEXT PRIMARY KEY, title TEXT NOT NULL DEFAULT '', created_time INT NOT NULL, updated_time INT NOT NULL,"
            " user_created_time INT NOT NULL, user_updated_time INT NOT NULL, extra TEXT NOT NULL DEFAULT '{}')",
            "CREATE TABLE note_tags (id TEXT PRIMARY KEY, note_id TEXT NOT NULL, tag_id TEXT NOT NULL, created_time INT NOT NULL, updated_time INT NOT NULL,"
            " user_created_time INT NOT NULL, user_updated_time INT NOT NULL, extra TEXT NOT NULL DEFAULT '{}')",
            "CREATE INDEX note_tags_note ON note_tags (note_id)",
            "CREATE INDEX note_tags_tag ON note_tags (tag_id)",
            "CREATE TABLE resources (id TEXT PRIMARY KEY, title TEXT NOT NULL DEFAULT '', mime TEXT NOT NULL DEFAULT '', file_extension TEXT NOT NULL DEFAULT '',"
            " size INT NOT NULL DEFAULT 0, created_time INT NOT NULL, updated_time INT NOT NULL,"
            " user_created_time INT NOT NULL, user_updated_time INT NOT NULL, extra TEXT NOT NULL DEFAULT '{}')",
        },
        { // what sync.cpp knows about each target
            "CREATE TABLE sync_items (target TEXT NOT NULL, item_id TEXT NOT NULL, item_type INT NOT NULL, sync_time INT NOT NULL, version TEXT NOT NULL,"
            " PRIMARY KEY (target, item_id)) WITHOUT ROWID",
        },
    };
    Q_ASSERT(steps.size() == kSchema);
    ok = have == kSchema || transaction([&] {
        for (int i = have; i < kSchema; ++i)
            for (const QString &sql : steps[i])
                if (!write(sql, {})) return false;
        return write(QString("PRAGMA user_version = %1").arg(kSchema), {});
    });
    m_ready = ok;
}

Store::~Store()
{
    if (m_worker) m_worker->wait();
    const QString name = m_db.connectionName();
    m_db.close();
    m_db = {};
    QSqlDatabase::removeDatabase(name);
}

QSqlQuery Store::query(const QString &sql, const QVariantList &args, bool *ok)
{
    QSqlQuery q(m_db);
    bool good = q.prepare(sql);
    for (const auto &a : args) q.addBindValue(a);
    good = good && q.exec();
    if (!good) {
        qWarning("%s: %s", qPrintable(sql), qPrintable(q.lastError().text()));
        emit failed(q.lastError().text());
    }
    if (ok) *ok = good;
    return q;
}

bool Store::write(const QString &sql, const QVariantList &args)
{
    bool ok = false;
    query(sql, args, &ok);
    return ok;
}

// All of the work or none of it.
bool Store::transaction(const std::function<bool()> &work)
{
    if (!write("BEGIN IMMEDIATE", {})) return false; // at once: a sync may be writing too
    if (work()) {
        if (m_db.commit()) return true;
        emit failed(m_db.lastError().text());
    }
    m_db.rollback();
    return false;
}

// A note's own look, out of its "extra" column.
static const QString kSpace = "io.github.anifyuli.qroku";
static QVariantMap styleOf(const QString &extra)
{
    static const QRegularExpression colour("^#[0-9a-fA-F]{6}$");
    if (!extra.contains(kSpace)) return {};
    const auto own = QJsonDocument::fromJson(QJsonDocument::fromJson(extra.toUtf8())["user_data"].toString().toUtf8())[kSpace];
    const auto get = [&](const char *key) { return own[QLatin1String(key)]["v"].toString(); };
    QVariantMap out;
    for (const char *key : {"card", "back"}) if (colour.match(get(key)).hasMatch()) out[key] = get(key);
    if (const QString icon = get("icon"); !icon.isEmpty() && icon.size() <= 16) out["icon"] = icon;
    if (const QString pattern = get("pattern"); QStringList{"lines", "grid", "dots"}.contains(pattern)) out["pattern"] = pattern;
    return out;
}

// Joplin's icon of a notebook: an emoji, or a small picture as a data: address.
// ponytail: its third kind, a Font Awesome name (old Evernote imports), shows as the usual folder.
static QString folderIcon(const QString &extra)
{
    if (!extra.contains("\"icon\"")) return {};
    const auto icon = QJsonDocument::fromJson(QJsonDocument::fromJson(extra.toUtf8())["icon"].toString().toUtf8());
    const QString emoji = icon["emoji"].toString(), picture = icon["dataUrl"].toString();
    if (icon["type"].toInt(1) == 1) return emoji.size() <= 16 ? emoji : QString();
    return picture.startsWith("data:image/") && picture.size() < 1 << 20 ? picture : QString();
}

QVariantList Store::folders()
{
    struct Row { QString id, title, parent; int count; QString icon; };
    QList<Row> rows;
    QSet<QString> ids;
    auto q = query("SELECT f.id, f.title, f.parent_id, (SELECT count(*) FROM notes n WHERE n.parent_id = f.id AND n.deleted_time = 0), f.extra"
                   " FROM folders f WHERE f.deleted_time = 0");
    while (q.next()) {
        rows.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toInt(), folderIcon(q.value(4).toString())});
        ids.insert(rows.last().id);
    }
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.title.localeAwareCompare(b.title) < 0; });
    QHash<QString, QList<Row>> children;
    for (const Row &r : std::as_const(rows)) children[ids.contains(r.parent) ? r.parent : QString()].append(r); // orphans at the top
    QVariantList out;
    QSet<QString> shown;
    const std::function<void(const QString &, int)> add = [&](const QString &parent, int depth) {
        for (const Row &r : children.value(parent)) {
            if (shown.contains(r.id)) continue;
            shown.insert(r.id);
            out.append(QVariantMap{{"id", r.id}, {"title", r.title}, {"depth", depth}, {"count", r.count}, {"icon", r.icon}});
            add(r.id, depth + 1);
        }
    };
    add({}, 0);
    for (const Row &r : std::as_const(rows)) { // notebooks inside each other in a loop: cut it somewhere
        if (shown.contains(r.id)) continue;
        shown.insert(r.id);
        out.append(QVariantMap{{"id", r.id}, {"title", r.title}, {"depth", 0}, {"count", r.count}});
        add(r.id, 1);
    }
    return out;
}

QVariantList Store::tags()
{
    QVariantList out;
    auto q = query("SELECT t.id, t.title, count(*) FROM tags t JOIN note_tags nt ON nt.tag_id = t.id"
                   " JOIN notes n ON n.id = nt.note_id AND n.deleted_time = 0 GROUP BY t.id ORDER BY t.title COLLATE NOCASE");
    while (q.next()) out.append(QVariantMap{{"id", q.value(0)}, {"title", q.value(1)}, {"count", q.value(2)}});
    return out;
}

void Store::inBackground(const QString &what, const std::function<QVariantMap()> &work)
{
    if (!m_ready || m_worker) return;
    m_worker = QThread::create([=, this] {
        const QVariantMap result = work();
        QMetaObject::invokeMethod(this, [=, this] {
            m_worker->wait();
            m_worker->deleteLater();
            m_worker = nullptr;
            m_busy.clear();
            emit busyChanged();
            if (what == "export") { emit exported(result); return; }
            if (what == "sync") {
                if (result["changed"].toBool()) emit changed();
                emit synced(result);
                return;
            }
            if (result["error"].toString().isEmpty()) emit changed();
            emit imported(result);
        });
    });
    m_busy = what;
    m_worker->start();
    emit busyChanged();
}


void Store::importNotes(const QUrl &file, const QString &orphanFolder)
{
    inBackground("import", [source = path(file), database = m_db.databaseName(), orphanFolder]() -> QVariantMap {
        const auto r = Joplin::importNotes(source, database, QFileInfo(database).path() + "/resources", orphanFolder);
        return {{"error", r.error}, {"notes", r.notes}, {"folders", r.folders}, {"tags", r.tags}, {"resources", r.resources},
                {"kept", r.kept}, {"skipped", r.skipped}, {"missing", r.missing}};
    });
}

void Store::exportNotes(const QUrl &target, const QString &format, const QString &noteId)
{
    static const QHash<QString, Joplin::Format> formats{{"jex", Joplin::Format::Jex}, {"raw", Joplin::Format::Raw}, {"md", Joplin::Format::Markdown},
        {"frontmatter", Joplin::Format::FrontMatter}, {"html", Joplin::Format::Html}, {"pdf", Joplin::Format::Pdf}};
    inBackground("export", [=, target = path(target), database = m_db.databaseName(), kind = formats.value(format)]() -> QVariantMap {
        const QString files = QFileInfo(database).path() + "/resources";
        const auto r = noteId.isEmpty() ? Joplin::exportNotes(target, kind, database, files) : Joplin::exportNote(noteId, target, kind, database, files);
        return {{"error", r.error}, {"notes", r.notes}, {"folders", r.folders}, {"tags", r.tags}, {"resources", r.resources}, {"missing", r.missing}, {"where", r.where}};
    });
}

void Store::sync(const QUrl &folder, const QString &conflictFolder)
{
    inBackground("sync", [=, path = path(folder), database = m_db.databaseName()]() -> QVariantMap {
        Joplin::SyncResult r;
        try {
            const auto target = Joplin::folderTarget(path);
            r = Joplin::sync(*target, "folder:" + path, database, QFileInfo(database).path() + "/resources", conflictFolder);
        } catch (const Joplin::Failure &f) {
            r.error = f.message;
        }
        return {{"error", r.error}, {"uploaded", r.uploaded}, {"downloaded", r.downloaded}, {"removedThere", r.removedThere}, {"removedHere", r.removedHere},
                {"conflicts", r.conflicts}, {"skipped", r.skipped}, {"missing", r.missing}, {"changed", r.downloaded + r.removedHere + r.conflicts > 0}};
    });
}

void Store::resetSync(const QUrl &folder) { write("DELETE FROM sync_items WHERE target = ?", {"folder:" + path(folder)}); }

// ponytail: LIKE scans every body, and folds case for ASCII only. It finds substrings in any script,
// which FTS does not; add an FTS5 index when a real collection searches too slowly.
QVariantList Store::notes(const QString &view, const QString &search, const QString &sort)
{
    QString where;
    QVariantList args;
    if (!search.trimmed().isEmpty()) {
        where = "n.deleted_time = 0";
        static const QRegularExpression term(R"re((-?)(?:"([^"]+)"|(\S+)))re");
        for (auto it = term.globalMatch(search); it.hasNext();) {
            const auto m = it.next();
            QString t = m.captured(2).isEmpty() ? m.captured(3) : m.captured(2);
            t.replace('\\', "\\\\").replace('%', "\\%").replace('_', "\\_");
            where += QString(" AND %1(n.title LIKE ? ESCAPE '\\' OR n.body LIKE ? ESCAPE '\\')").arg(m.captured(1).isEmpty() ? "" : "NOT ");
            args << '%' + t + '%' << '%' + t + '%';
        }
    } else if (view == "trash") {
        where = "n.deleted_time > 0";
    } else if (view == "all") {
        where = "n.deleted_time = 0";
    } else if (view.startsWith("tag:")) {
        where = "n.deleted_time = 0 AND n.id IN (SELECT note_id FROM note_tags WHERE tag_id = ?)";
        args << view.mid(4);
    } else {
        where = "n.deleted_time = 0 AND n.parent_id = ?";
        args << view;
    }
    const QString order = sort == "title" ? "n.title COLLATE NOCASE, n.id" : sort == "created" ? "n.user_created_time DESC" : "n.user_updated_time DESC";
    QVariantList out;
    auto q = query("SELECT n.id, n.title, substr(n.body, 1, 400), n.user_updated_time, n.is_todo, n.todo_completed, coalesce(f.title, ''), n.extra"
                   " FROM notes n LEFT JOIN folders f ON f.id = n.parent_id WHERE " + where +
                   " ORDER BY (n.is_todo AND n.todo_completed = 0) DESC, " + order, args); // open to-dos first, as Joplin does
    while (q.next()) {
        const QString title = q.value(1).toString(), body = q.value(2).toString();
        out.append(QVariantMap{{"id", q.value(0)}, {"title", title.trimmed().isEmpty() ? Markdown::firstLine(body) : title},
                               {"updated", QDateTime::fromMSecsSinceEpoch(q.value(3).toLongLong())},
                               {"todo", q.value(4).toBool()}, {"done", q.value(5).toLongLong() > 0}, {"folder", q.value(6)}, {"style", styleOf(q.value(7).toString())}});
    }
    return out;
}

QVariantMap Store::note(const QString &id)
{
    auto q = query("SELECT title, body, parent_id, user_created_time, user_updated_time, is_todo, todo_completed, deleted_time, extra FROM notes WHERE id = ?", {id});
    if (!q.next()) return {};
    return {{"id", id}, {"title", q.value(0)}, {"body", q.value(1)}, {"folder", q.value(2)},
            {"created", QDateTime::fromMSecsSinceEpoch(q.value(3).toLongLong())},
            {"updated", QDateTime::fromMSecsSinceEpoch(q.value(4).toLongLong())},
            {"todo", q.value(5).toBool()}, {"done", q.value(6).toLongLong() > 0}, {"trashed", q.value(7).toLongLong() > 0}, {"style", styleOf(q.value(8).toString())}};
}

QString Store::newFolder(const QString &title, const QString &parentId)
{
    const QString id = newId();
    const qint64 t = now();
    if (!write("INSERT INTO folders (id, title, parent_id, created_time, updated_time, user_created_time, user_updated_time) VALUES (?, ?, ?, ?, ?, ?, ?)", {id, title.trimmed(), parentId.isNull() ? "" : parentId, t, t, t, t})) return {};
    emit changed();
    return id;
}

QString Store::newNote(const QString &folderId, bool todo)
{
    const QString id = newId();
    const qint64 t = now();
    if (!write("INSERT INTO notes (id, parent_id, is_todo, created_time, updated_time, user_created_time, user_updated_time) VALUES (?, ?, ?, ?, ?, ?, ?)", {id, folderId, int(todo), t, t, t, t})) return {};
    emit changed();
    return id;
}

bool Store::saveNote(const QString &id, const QString &title, const QString &body)
{
    bool ok = false;
    // A null QString would be stored as NULL.
    const QString t = title.isNull() ? "" : title, b = body.isNull() ? "" : body;
    const qint64 at = now();
    const auto q = query("UPDATE notes SET title = ?, body = ?, updated_time = ?, user_updated_time = ? WHERE id = ? AND (title <> ? OR body <> ?)", {t, b, at, at, id, t, b}, &ok);
    if (ok && q.numRowsAffected() > 0) emit changed();
    return ok;
}

bool Store::saveEdited(const QString &id, const QString &title, const QString &body, const QString &oldTitle, const QString &oldBody, const QString &conflictFolder)
{
    const auto text = [](const QString &s) { return s.isNull() ? QString("") : s; };
    bool ok = true;
    auto same = query("SELECT 1 FROM notes WHERE id = ? AND title = ? AND body = ?", {id, text(oldTitle), text(oldBody)}, &ok);
    if (!ok) return false;
    const bool untouched = same.next();
    same.finish();
    if (untouched) return saveNote(id, title, body);
    ok = transaction([&] {
        const qint64 t = now();
        const QString folder = Joplin::kConflictFolder;
        auto here = query("SELECT title, body FROM notes WHERE id = ?", {id}, &ok);
        if (!ok) return false;
        const bool exists = here.next();
        if (exists && here.value(0) == title && here.value(1) == body) return true;
        here.finish();
        if (!write("INSERT OR IGNORE INTO folders (id, title, created_time, updated_time, user_created_time, user_updated_time) VALUES (?, ?, ?, ?, ?, ?)", {folder, conflictFolder, t, t, t, t})
            || !write("UPDATE folders SET deleted_time = 0, updated_time = ? WHERE id = ? AND deleted_time > 0", {t, folder})) return false;
        if (!exists) return write("INSERT INTO notes (id, parent_id, title, body, created_time, updated_time, user_created_time, user_updated_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?)", {newId(), folder, text(title), text(body), t, t, t, t});
        return write("INSERT INTO notes (id, parent_id, title, body, is_todo, todo_completed, created_time, updated_time, user_created_time, user_updated_time, extra)"
                     " SELECT ?, ?, title, body, is_todo, todo_completed, ?, ?, user_created_time, user_updated_time, extra FROM notes WHERE id = ?", {newId(), folder, t, t, id})
            && write("UPDATE notes SET title = ?, body = ?, updated_time = ?, user_updated_time = ? WHERE id = ?", {text(title), text(body), t, t, id});
    });
    if (ok) emit changed();
    return ok;
}

bool Store::setStyle(const QString &id, const QVariantMap &style)
{
    const bool ok = transaction([&] {
        auto q = query("SELECT extra FROM notes WHERE id = ?", {id});
        if (!q.next()) return false;
        auto extra = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
        q.finish();
        const qint64 t = now();
        auto all = QJsonDocument::fromJson(extra["user_data"].toString().toUtf8()).object();
        auto own = all[kSpace].toObject();
        for (const char *key : {"icon", "card", "back", "pattern"}) {
            const QString value = style.value(key).toString();
            if (value != own.value(QLatin1String(key)).toObject()["v"].toString()) own[QLatin1String(key)] = QJsonObject{{"v", value}, {"t", t}};
        }
        all[kSpace] = own;
        extra["user_data"] = QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact));
        return write("UPDATE notes SET extra = ?, updated_time = ? WHERE id = ?", {QString::fromUtf8(QJsonDocument(extra).toJson(QJsonDocument::Compact)), t, id});
    });
    if (ok) emit changed();
    return ok;
}

QString Store::files() const { return QFileInfo(m_db.databaseName()).path() + "/resources"; }

QString Store::attach(const QByteArray &data, const QString &title, const QString &mime, const QString &extension)
{
    const QString id = newId();
    const qint64 t = now();
    QDir().mkpath(files());
    QSaveFile f(files() + '/' + id + '.' + extension);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) { emit failed(f.errorString()); return {}; }
    if (!write("INSERT INTO resources (id, title, mime, file_extension, size, created_time, updated_time, user_created_time, user_updated_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
               {id, title, mime, extension, data.size(), t, t, t, t})) {
        QFile::remove(f.fileName());
        return {};
    }
    return id;
}

QString Store::addPicture(const QUrl &file)
{
    QFile in(path(file)); // Android: content://…
    if (!in.open(QIODevice::ReadOnly)) { emit failed(in.errorString()); return {}; }
    if (in.size() > 200 * 1024 * 1024) { emit failed(tr("This picture is too large.")); return {}; }
    QByteArray data = in.readAll();
    QBuffer b(&data);
    b.open(QIODevice::ReadOnly);
    QImageReader reader(&b); // by what is in it, not by its name
    const QString kind = QString::fromLatin1(reader.format());
    if (!reader.canRead() || kind.isEmpty()) { emit failed(tr("Qroku cannot read this kind of picture.")); return {}; }
    const QString name = QFileInfo(in.fileName()).fileName();
    const auto mime = QMimeDatabase().mimeTypeForData(data);
    return attach(data, name.isEmpty() || !file.isLocalFile() ? tr("Photo") + '.' + mime.preferredSuffix() : name, mime.name(), mime.preferredSuffix().isEmpty() ? kind : mime.preferredSuffix());
}

bool Store::pictureCopied() const
{
    const auto *m = QGuiApplication::clipboard()->mimeData();
    return m && m->hasImage() && !m->hasText(); // a word processor copies text with a picture of it
}

QString Store::pastePicture()
{
    const QImage image = QGuiApplication::clipboard()->image();
    if (image.isNull()) return {};
    QByteArray data;
    QBuffer b(&data);
    b.open(QIODevice::WriteOnly);
    if (!image.save(&b, "PNG")) return {};
    return attach(data, tr("Photo") + ".png", "image/png", "png");
}

QString Store::addBoard(const QByteArray &svg, const QString &title) { return attach(svg, title + ".svg", "image/svg+xml", "svg"); }

QVariantList Store::boards(const QString &body)
{
    static const QRegularExpression link(":/([0-9a-f]{32})");
    QVariantList out;
    QStringList seen;
    for (auto it = link.globalMatch(body); it.hasNext();) {
        const QString id = it.next().captured(1);
        if (seen.contains(id)) continue;
        seen << id;
        QFile f(files() + '/' + id + ".svg");
        if (f.open(QIODevice::ReadOnly) && f.read(1000).contains("qroku-board")) out << QVariantMap{{"id", id}, {"url", QUrl::fromLocalFile(f.fileName())}};
    }
    return out;
}

void Store::dropUnused(const QStringList &ids)
{
    for (const QString &id : ids) {
        if (!Joplin::validId(id)) continue;
        bool ok = false;
        auto q = query("SELECT r.file_extension, EXISTS (SELECT 1 FROM notes WHERE instr(body, ?) > 0) FROM resources r WHERE r.id = ?", {":/" + id, id}, &ok);
        if (!ok || !q.next() || q.value(1).toBool()) continue;
        const QString ext = q.value(0).toString();
        q.finish();
        if (write("DELETE FROM resources WHERE id = ?", {id})) QFile::remove(files() + '/' + (ext.isEmpty() ? id : id + '.' + ext));
    }
}

bool Store::setTodo(const QString &id, bool todo)
{
    const bool ok = write("UPDATE notes SET is_todo = ?, todo_completed = 0, updated_time = ? WHERE id = ?", {int(todo), now(), id});
    if (ok) emit changed();
    return ok;
}

bool Store::setDone(const QString &id, bool done)
{
    const qint64 t = now();
    const bool ok = write("UPDATE notes SET todo_completed = ?, updated_time = ? WHERE id = ?", {done ? t : 0, t, id});
    if (ok) emit changed();
    return ok;
}

bool Store::moveNote(const QString &id, const QString &folderId)
{
    const bool ok = write("UPDATE notes SET parent_id = ?, updated_time = ? WHERE id = ?", {folderId, now(), id});
    if (ok) emit changed();
    return ok;
}

bool Store::trashNote(const QString &id)
{
    const qint64 t = now();
    const bool ok = write("UPDATE notes SET deleted_time = ?, updated_time = ? WHERE id = ?", {t, t, id});
    if (ok) emit changed();
    return ok;
}

bool Store::restoreNote(const QString &id)
{
    const qint64 t = now();
    const bool ok = transaction([&] {
        // UNION, not UNION ALL: ends even if the notebooks form a loop.
        return write("WITH RECURSIVE up(id) AS (SELECT parent_id FROM notes WHERE id = ? UNION SELECT f.parent_id FROM folders f JOIN up ON f.id = up.id)"
                     " UPDATE folders SET deleted_time = 0, updated_time = ? WHERE deleted_time > 0 AND id IN (SELECT id FROM up)", {id, t})
            && write("UPDATE notes SET deleted_time = 0, updated_time = ? WHERE id = ?", {t, id});
    });
    if (ok) emit changed();
    return ok;
}

bool Store::deleteNote(const QString &id)
{
    const bool ok = transaction([&] {
        return write("DELETE FROM note_tags WHERE note_id = ?", {id}) && write("DELETE FROM notes WHERE id = ?", {id});
    });
    if (ok) emit changed();
    return ok;
}

bool Store::renameFolder(const QString &id, const QString &title)
{
    const bool ok = write("UPDATE folders SET title = ?, updated_time = ? WHERE id = ?", {title.trimmed(), now(), id});
    if (ok) emit changed();
    return ok;
}

bool Store::setFolderIcon(const QString &id, const QString &emoji)
{
    const bool ok = transaction([&] {
        auto q = query("SELECT extra FROM folders WHERE id = ?", {id});
        if (!q.next()) return false;
        auto extra = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
        q.finish();
        if (emoji.isEmpty()) extra.remove("icon");
        else extra["icon"] = QString::fromUtf8(QJsonDocument(QJsonObject{{"type", 1}, {"emoji", emoji}, {"name", ""}, {"dataUrl", ""}}).toJson(QJsonDocument::Compact));
        return write("UPDATE folders SET extra = ?, updated_time = ? WHERE id = ?", {QString::fromUtf8(QJsonDocument(extra).toJson(QJsonDocument::Compact)), now(), id});
    });
    if (ok) emit changed();
    return ok;
}

bool Store::trashFolder(const QString &id)
{
    const qint64 t = now();
    const QString down = "WITH RECURSIVE down(id) AS (SELECT ? UNION SELECT f.id FROM folders f JOIN down ON f.parent_id = down.id) ";
    const bool ok = transaction([&] {
        return write(down + "UPDATE notes SET deleted_time = ?, updated_time = ? WHERE deleted_time = 0 AND parent_id IN (SELECT id FROM down)", {id, t, t})
            && write(down + "UPDATE folders SET deleted_time = ?, updated_time = ? WHERE deleted_time = 0 AND id IN (SELECT id FROM down)", {id, t, t});
    });
    if (ok) emit changed();
    return ok;
}

bool Store::emptyTrash()
{
    const bool ok = transaction([&] {
        return write("DELETE FROM note_tags WHERE note_id IN (SELECT id FROM notes WHERE deleted_time > 0)", {})
            && write("DELETE FROM notes WHERE deleted_time > 0", {}) && write("DELETE FROM folders WHERE deleted_time > 0", {});
    });
    if (ok) emit changed();
    return ok;
}

QString Store::toggleCheckbox(const QString &body, int line) const { return Markdown::toggleCheckbox(body, line); }

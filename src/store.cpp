#include "store.h"
#include "joplin.h"
#include "markdown.h"
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QThread>
#include <QUuid>

static QString newId() { return QUuid::createUuid().toString(QUuid::Id128); }
static qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }

static const int kSchema = 2;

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
    if (!m_db.transaction()) { emit failed(m_db.lastError().text()); return false; }
    if (work()) {
        if (m_db.commit()) return true;
        emit failed(m_db.lastError().text());
    }
    m_db.rollback();
    return false;
}

QVariantList Store::folders()
{
    struct Row { QString id, title, parent; int count; };
    QList<Row> rows;
    QSet<QString> ids;
    auto q = query("SELECT f.id, f.title, f.parent_id, (SELECT count(*) FROM notes n WHERE n.parent_id = f.id AND n.deleted_time = 0)"
                   " FROM folders f WHERE f.deleted_time = 0");
    while (q.next()) {
        rows.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toInt()});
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
            out.append(QVariantMap{{"id", r.id}, {"title", r.title}, {"depth", depth}, {"count", r.count}});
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
            if (result["error"].toString().isEmpty()) emit changed();
            emit imported(result);
        });
    });
    m_busy = what;
    m_worker->start();
    emit busyChanged();
}

static QString path(const QUrl &file) { return file.isLocalFile() ? file.toLocalFile() : file.toString(); } // Android: content://…

void Store::importJex(const QUrl &file, const QString &orphanFolder)
{
    inBackground("import", [source = path(file), database = m_db.databaseName(), orphanFolder]() -> QVariantMap {
        const auto r = Joplin::importJex(source, database, QFileInfo(database).path() + "/resources", orphanFolder);
        return {{"error", r.error}, {"notes", r.notes}, {"folders", r.folders}, {"tags", r.tags}, {"resources", r.resources},
                {"kept", r.kept}, {"skipped", r.skipped}, {"missing", r.missing}};
    });
}

void Store::exportJex(const QUrl &file)
{
    inBackground("export", [target = path(file), database = m_db.databaseName()]() -> QVariantMap {
        const auto r = Joplin::exportJex(target, database, QFileInfo(database).path() + "/resources");
        return {{"error", r.error}, {"notes", r.notes}, {"folders", r.folders}, {"tags", r.tags}, {"resources", r.resources}, {"missing", r.missing}};
    });
}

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
    auto q = query("SELECT n.id, n.title, substr(n.body, 1, 400), n.user_updated_time, n.is_todo, n.todo_completed, coalesce(f.title, '')"
                   " FROM notes n LEFT JOIN folders f ON f.id = n.parent_id WHERE " + where +
                   " ORDER BY (n.is_todo AND n.todo_completed = 0) DESC, " + order, args); // open to-dos first, as Joplin does
    while (q.next()) {
        const QString title = q.value(1).toString(), body = q.value(2).toString();
        out.append(QVariantMap{{"id", q.value(0)}, {"title", title.trimmed().isEmpty() ? Markdown::firstLine(body) : title},
                               {"updated", QDateTime::fromMSecsSinceEpoch(q.value(3).toLongLong())},
                               {"todo", q.value(4).toBool()}, {"done", q.value(5).toLongLong() > 0}, {"folder", q.value(6)}});
    }
    return out;
}

QVariantMap Store::note(const QString &id)
{
    auto q = query("SELECT title, body, parent_id, user_created_time, user_updated_time, is_todo, todo_completed, deleted_time FROM notes WHERE id = ?", {id});
    if (!q.next()) return {};
    return {{"id", id}, {"title", q.value(0)}, {"body", q.value(1)}, {"folder", q.value(2)},
            {"created", QDateTime::fromMSecsSinceEpoch(q.value(3).toLongLong())},
            {"updated", QDateTime::fromMSecsSinceEpoch(q.value(4).toLongLong())},
            {"todo", q.value(5).toBool()}, {"done", q.value(6).toLongLong() > 0}, {"trashed", q.value(7).toLongLong() > 0}};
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

QString Store::preview(const QString &body) const { return Markdown::preview(body); }
QString Store::toggleCheckbox(const QString &body, int line) const { return Markdown::toggleCheckbox(body, line); }

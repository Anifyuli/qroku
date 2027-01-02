#include "store.h"
#include "connection.h"
#include "diff.h"
#include "joplin.h"
#include "markdown.h"
#include "publish.h"
#include "dropbox.h"
#include "ocr.h"
#include "onedrive.h"
#include "sync.h"
#include "webdav.h"
#include "joplinserver.h"
#include "s3.h"
#include <QElapsedTimer>
#include <QBuffer>
#include <QClipboard>
#include <QDesktopServices>
#include <QSslSocket>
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
#include <QStandardPaths>
#include <QLockFile>
#include <QThread>
#include <QUuid>
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif

static QString newId() { return QUuid::createUuid().toString(QUuid::Id128); }
static QString path(const QUrl &file) { return file.isLocalFile() ? file.toLocalFile() : file.toString(); } // Android: content://…
static qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }

static const int kSchema = 5;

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
        { // earlier versions of notes. time: when that version was written; taken: when it was replaced
            "CREATE TABLE versions (id INTEGER PRIMARY KEY, note_id TEXT NOT NULL, time INT NOT NULL, taken INT NOT NULL, title TEXT NOT NULL, body TEXT NOT NULL)",
            "CREATE INDEX versions_note ON versions (note_id, taken)",
            "CREATE TRIGGER notes_keep BEFORE UPDATE OF title, body ON notes"
            " WHEN (old.title <> new.title OR old.body <> new.body) AND (old.title <> '' OR old.body <> '')"
            " AND (length(old.body) - length(new.body) > 200 OR NOT EXISTS (SELECT 1 FROM versions WHERE note_id = old.id AND taken > new.updated_time - 600000))"
            " BEGIN INSERT INTO versions (note_id, time, taken, title, body) VALUES (old.id, old.updated_time, new.updated_time, old.title, old.body); END",
            "CREATE TRIGGER notes_forget AFTER DELETE ON notes BEGIN DELETE FROM versions WHERE note_id = old.id; END",
        },
        { // encryption. What was skipped may have been encrypted: it gets another look
            "ALTER TABLE sync_items ADD COLUMN key TEXT NOT NULL DEFAULT ''",
            "DELETE FROM sync_items WHERE item_type = 0",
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
    if (ok) write("DELETE FROM versions WHERE taken < ?", {now() - 90LL * 24 * 3600 * 1000});
}

Store::~Store()
{
    stop();
    if (m_reader) { m_reader->requestInterruption(); m_reader->wait(); } // for one picture at most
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
    if (m_inside) return work();
    if (!write("BEGIN IMMEDIATE", {})) return false; // at once: a sync may be writing too
    m_inside = true;
    const bool ok = work();
    m_inside = false;
    if (ok) {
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

static double dueOf(const QString &extra) { return extra.contains("todo_due") ? QJsonDocument::fromJson(extra.toUtf8())["todo_due"].toString().toDouble() : 0; }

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
            if (what == "signin") { emit oneDriveChanged(); emit signedIn(result); return; }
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

void Store::exportNotes(const QUrl &target, const QString &format, const QStringList &ids)
{
    static const QHash<QString, Joplin::Format> formats{{"jex", Joplin::Format::Jex}, {"raw", Joplin::Format::Raw}, {"md", Joplin::Format::Markdown},
        {"frontmatter", Joplin::Format::FrontMatter}, {"html", Joplin::Format::Html}, {"pdf", Joplin::Format::Pdf}};
    inBackground("export", [=, target = path(target), database = m_db.databaseName(), kind = formats.value(format)]() -> QVariantMap {
        const QString files = QFileInfo(database).path() + "/resources";
        const auto r = ids.size() == 1 && (format == "md" || format == "html" || format == "pdf") ? Joplin::exportNote(ids[0], target, kind, database, files)
                                                                                                    : Joplin::exportNotes(target, kind, database, files, ids);
        return {{"error", r.error}, {"notes", r.notes}, {"folders", r.folders}, {"tags", r.tags}, {"resources", r.resources}, {"missing", r.missing}, {"where", r.where}};
    });
}

static const QString kOneDrive = "onedrive:", kDropbox = "dropbox:", kWebDav = "webdav:", kServer = "joplin:", kS3 = "s3:";
static QString inFolder(const QString &folder, const QString &name) { return folder + '/' + name + ".json"; }
QString Store::signInFile(const QString &name) const { return inFolder(signInFolder(), name); }
QString Store::signInFolder() const
{
#ifdef Q_OS_ANDROID
    // Android backs up the app's files to the user's Google account, but not this folder: Context.getNoBackupFilesDir().
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    return context.callObjectMethod("getNoBackupFilesDir", "()Ljava/io/File;").callObjectMethod<jstring>("getAbsolutePath").toString();
#else
    return QFileInfo(m_db.databaseName()).path();
#endif
}
QString Store::oneDrive() const { return OneDrive::account(signInFile()).name; }
QString Store::dropbox() const { return Dropbox::account(signInFile("dropbox")).name; }
bool Store::canSignIn() const { return QSslSocket::supportsSsl(); }
void Store::stop() { if (m_worker) m_worker->requestInterruption(); }
void Store::signOut()
{
    if (m_busy == "sync" || m_busy == "signin") return;
    QFile::remove(signInFile());
    QFile::remove(signInFile("dropbox"));
    QFile::remove(signInFile("webdav"));
    QFile::remove(signInFile("s3"));
    QFile::remove(signInFile("e2ee"));
    JoplinServer::signOut(signInFile("joplinserver"));
    emit oneDriveChanged();
}
void Store::signIn(const QString &server)
{
    inBackground("signin", [this, server, file = signInFile(server.isEmpty() ? "onedrive" : server == "dropbox" ? server : "joplinserver")]() -> QVariantMap {
        const auto open = [this](const QUrl &page) { QMetaObject::invokeMethod(this, [page] { QDesktopServices::openUrl(page); }); };
        try {
            if (server == "dropbox") return {{"error", ""}, {"folders", Dropbox::signIn(file, open)}, {"dropbox", true}};
            if (!server.isEmpty()) {
                const QString url = server == "cloud" ? JoplinServer::kCloud : JoplinServer::address(server);
                JoplinServer::signIn(file, url, open);
                return {{"error", ""}, {"where", kServer + url}};
            }
            return {{"error", ""}, {"folders", OneDrive::signIn(file, open)}};
        } catch (const Joplin::Failure &f) {
            return {{"error", f.message}, {"stopped", QThread::currentThread()->isInterruptionRequested()}};
        }
    });
}
// What sync_items files its knowledge under: another account is another target.
QString Store::syncKey(const QString &where) const
{
    if (where.startsWith(kWebDav)) return kWebDav + webDavUser() + '@' + where.mid(kWebDav.size());
    if (where.startsWith(kS3)) return where;
    if (where.startsWith(kServer)) return kServer + JoplinServer::account(signInFile("joplinserver")).id + '@' + where.mid(kServer.size());
    if (where.startsWith(kDropbox)) return kDropbox + Dropbox::account(signInFile("dropbox")).id + ':' + where.mid(kDropbox.size());
    if (!where.startsWith(kOneDrive)) return "folder:" + path(QUrl(where));
    return kOneDrive + OneDrive::account(signInFile()).drive + ':' + where.mid(kOneDrive.size());
}

QString Store::setWebDav(const QString &address, bool nextcloud, const QString &folder, const QString &user, const QString &password)
{
    const QString url = WebDav::address(address, nextcloud, folder), file = signInFile("webdav");
    if (url.isEmpty()) return {};
    try {
        const auto had = WebDav::login(file);
        WebDav::save(file, {url, user, password.isEmpty() && had.url == url && had.user == user ? had.password : password});
    } catch (const Joplin::Failure &f) { emit failed(f.message); return {}; }
    return kWebDav + url;
}
QString Store::webDavUser() const { return WebDav::login(signInFile("webdav")).user; }

QString Store::setS3(const QString &address, const QString &bucket, const QString &region, const QString &key, const QString &secret, bool pathStyle)
{
    const QString url = S3::address(address, bucket), file = signInFile("s3");
    if (url.isEmpty()) return {};
    try {
        const auto had = S3::login(file);
        S3::save(file, {url, bucket, region, key, secret.isEmpty() && had.url == url && had.key == key ? had.secret : secret, pathStyle});
    } catch (const Joplin::Failure &f) { emit failed(f.message); return {}; }
    return kS3 + url + '/' + bucket;
}
QVariantMap Store::s3() const
{
    const auto l = S3::login(signInFile("s3"));
    return {{"address", l.url}, {"bucket", l.bucket}, {"region", l.region}, {"key", l.key}, {"pathStyle", l.pathStyle}};
}
QString Store::serverUser() const { return JoplinServer::account(signInFile("joplinserver")).name; }
bool Store::isAddress(const QString &server) const { return !JoplinServer::address(server).isEmpty(); }

static std::unique_ptr<Joplin::Target> targetAt(const QString &where, const QString &signIns)
{
    if (where.startsWith(kServer)) {
        const QString server = inFolder(signIns, "joplinserver");
        if (JoplinServer::account(server).url != where.mid(kServer.size())) throw Joplin::Failure{"you are not signed in to this server. Set it up again"};
        return JoplinServer::target(server);
    }
    if (where.startsWith(kOneDrive)) return OneDrive::target(inFolder(signIns, "onedrive"), where.mid(kOneDrive.size()));
    if (where.startsWith(kDropbox)) return Dropbox::target(inFolder(signIns, "dropbox"), where.mid(kDropbox.size()));
    if (where.startsWith(kS3)) {
        const auto login = S3::login(inFolder(signIns, "s3"));
        if (login.url + '/' + login.bucket != where.mid(kS3.size())) throw Joplin::Failure{"the keys for this bucket are gone. Set it up again"};
        return S3::target(login);
    }
    if (!where.startsWith(kWebDav)) return Joplin::folderTarget(path(QUrl(where)));
    const auto login = WebDav::login(inFolder(signIns, "webdav"));
    if (login.url != where.mid(kWebDav.size())) throw Joplin::Failure{"the password for this server is gone. Set it up again"}; // it goes nowhere else
    return WebDav::target(login);
}

QVariantList Store::readerLanguages() const
{
    QVariantList out;
    for (const auto &l : Ocr::languages()) out << QVariantMap{{"id", l.id}, {"name", l.name}};
    return out;
}
QStringList Store::usualReading() const { return Ocr::usual(); }
void Store::readPictures(const QStringList &languages)
{
    if (m_reader && languages.isEmpty()) m_reader->requestInterruption();
    if (!m_ready || m_reader || languages.isEmpty()) return;
    m_reader = QThread::create([=, this, database = m_db.databaseName(), files = files()] {
        int read = 0;
        try {
            read = Ocr::readAll(database, files, languages, [this](int left) { QMetaObject::invokeMethod(this, [=, this] { m_unread = left; emit unreadChanged(); }); });
        } catch (const Joplin::Failure &f) { qWarning("pictures: %s", qPrintable(f.message)); } // tried again after the next change
        QMetaObject::invokeMethod(this, [=, this] {
            m_reader->wait();
            m_reader->deleteLater();
            m_reader = nullptr;
            m_unread = 0;
            emit unreadChanged();
            if (read) emit changed();
        });
    });
    m_reader->start(QThread::LowestPriority);
}

bool Store::setMasterPassword(const QString &password)
{
    try { Http::saveSecret(signInFile("e2ee"), {{"password", password}}); } catch (const Joplin::Failure &f) { emit failed(f.message); return false; }
    return true;
}

void Store::sync(const QString &where, const QString &conflictFolder, const QString &encryption)
{
    m_done = m_total = 0;
    emit progressed();
    inBackground("sync", [=, this, key = syncKey(where), signIns = signInFolder(), database = m_db.databaseName()]() -> QVariantMap {
        Joplin::SyncResult r;
        try {
#ifdef Q_OS_ANDROID
            // The app and its background job are two processes: one after the other. What a killed one left is void after a while.
            QLockFile lock(QFileInfo(database).path() + "/sync.lock");
            lock.setStaleLockTime(std::chrono::minutes(15));
            if (!lock.tryLock(30000)) throw Joplin::Failure{"Qroku is synchronising in the background already"};
#endif
            const auto target = targetAt(where, signIns);
            QElapsedTimer since;
            r = Joplin::sync(*target, key, database, QFileInfo(database).path() + "/resources", conflictFolder, [&](int done, int total) {
                if (since.isValid() && since.elapsed() < 80 && done < total) return; // no faster than the eye
                since.start();
                QMetaObject::invokeMethod(this, [=, this] { m_done = done; m_total = total; emit progressed(); });
            }, {Http::loadSecret(inFolder(signIns, "e2ee"))["password"].toString(), encryption == "on" ? Joplin::Encryption::On : encryption == "off" ? Joplin::Encryption::Off : Joplin::Encryption::Keep});
        } catch (const Joplin::Failure &f) {
            r.error = f.message;
        }
        return {{"error", r.error}, {"uploaded", r.uploaded}, {"downloaded", r.downloaded}, {"removedThere", r.removedThere}, {"removedHere", r.removedHere},
                {"conflicts", r.conflicts}, {"skipped", r.skipped}, {"missing", r.missing}, {"unreadable", r.unreadable}, {"encrypted", r.encrypted}, {"locked", r.locked}, {"changed", r.downloaded + r.removedHere + r.conflicts > 0}};
    });
}

void Store::resetSync(const QString &where) { write("DELETE FROM sync_items WHERE target = ?", {syncKey(where)}); }

namespace {
QString like(QString text)
{
    return '%' + text.replace('\\', "\\\\").replace('%', "\\%").replace('_', "\\_").replace('*', '%') + '%';
}

// "2026", "202612", "20261231", "day-1", "week-2", "month-1", "year-1": the start of that time, or -1.
qint64 dateOf(const QString &text)
{
    static const QRegularExpression ago("^(day|week|month|year)-(\\d{1,4})$"), date("^(\\d{4})(\\d{2})?(\\d{2})?$");
    const QDate today = QDate::currentDate();
    QDate d;
    if (const auto m = ago.match(text); m.hasMatch()) {
        const int n = m.captured(2).toInt();
        const QString unit = m.captured(1);
        d = unit == "day" ? today.addDays(-n) : unit == "week" ? today.addDays(-7 * n) : unit == "month" ? today.addMonths(-n) : today.addYears(-n);
    } else if (const auto day = date.match(text); day.hasMatch()) {
        d = QDate(day.captured(1).toInt(), day.capturedLength(2) ? day.captured(2).toInt() : 1, day.capturedLength(3) ? day.captured(3).toInt() : 1);
    }
    return d.isValid() ? d.startOfDay().toMSecsSinceEpoch() : -1;
}

// Joplin's search: words, "phrases", -not, any:1, and the filters below. What is no filter is text.
QString searched(const QString &search, QVariantList &args)
{
    static const QRegularExpression term(R"re((-?)(?:([a-z]+):)?(?:"([^"]+)"|(\S+)))re");
    QStringList parts;
    bool any = false;
    for (auto it = term.globalMatch(search); it.hasNext();) {
        const auto m = it.next();
        const QString key = m.captured(2), value = m.capturedLength(3) ? m.captured(3) : m.captured(4);
        const bool flag = value == "1" || value == "0";
        QString sql;
        if (key == "any" && flag) { any = value == "1"; continue; }
        if (key == "tag") {
            sql = "n.id IN (SELECT nt.note_id FROM note_tags nt JOIN tags t ON t.id = nt.tag_id WHERE t.title LIKE ? ESCAPE '\\')";
            args << like(value).mid(1).chopped(1);
        } else if (key == "notebook") { // with those in it
            sql = "n.parent_id IN (WITH RECURSIVE down(id) AS (SELECT id FROM folders WHERE title LIKE ? ESCAPE '\\' UNION SELECT f.id FROM folders f JOIN down ON f.parent_id = down.id) SELECT id FROM down)";
            args << like(value).mid(1).chopped(1);
        } else if (key == "title" || key == "body") {
            sql = "n." + key + " LIKE ? ESCAPE '\\'";
            args << like(value);
        } else if (key == "type" && (value == "note" || value == "todo")) {
            sql = value == "todo" ? "n.is_todo = 1" : "n.is_todo = 0";
        } else if (key == "iscompleted" && flag) {
            sql = value == "1" ? "(n.is_todo = 1 AND n.todo_completed > 0)" : "(n.is_todo = 1 AND n.todo_completed = 0)";
        } else if ((key == "created" || key == "updated") && dateOf(value) >= 0) { // from then on; with a minus: before
            sql = "n.user_" + key + "_time >= ?";
            args << dateOf(value);
        } else {
            const QString text = key.isEmpty() ? value : key + ':' + value;
            sql = "(n.title LIKE ? ESCAPE '\\' OR n.body LIKE ? ESCAPE '\\'"
                  " OR EXISTS (SELECT 1 FROM resources r WHERE json_extract(r.extra, '$.ocr_text') LIKE ? ESCAPE '\\' AND instr(n.body, r.id)))"; // in its pictures
            args << like(text) << like(text) << like(text);
        }
        parts << (m.captured(1).isEmpty() ? "" : "NOT ") + sql;
    }
    return parts.isEmpty() ? "1" : '(' + parts.join(any ? " OR " : " AND ") + ')';
}
}

// ponytail: LIKE scans every body, and folds case for ASCII only. It finds substrings in any script,
// which FTS does not; add an FTS5 index when a real collection searches too slowly.
QVariantList Store::notes(const QString &view, const QString &search, const QString &sort)
{
    QString where;
    QVariantList args;
    if (!search.trimmed().isEmpty()) {
        where = "n.deleted_time = 0 AND " + searched(search, args);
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
                               {"todo", q.value(4).toBool()}, {"done", q.value(5).toLongLong() > 0}, {"folder", q.value(6)}, {"style", styleOf(q.value(7).toString())}, {"due", dueOf(q.value(7).toString())}});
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
            {"todo", q.value(5).toBool()}, {"done", q.value(6).toLongLong() > 0}, {"trashed", q.value(7).toLongLong() > 0}, {"style", styleOf(q.value(8).toString())}, {"due", dueOf(q.value(8).toString())},
            {"source", QJsonDocument::fromJson(q.value(8).toString().toUtf8()).object()["source_url"].toString()}}; // the web page it came from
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

QString Store::duplicateNote(const QString &id)
{
    const QString copy = newId();
    const qint64 t = now();
    const bool ok = transaction([&] {
        auto q = query("SELECT title, body FROM notes WHERE id = ?", {id});
        if (!q.next()) return false;
        const QString title = q.value(0).toString().trimmed().isEmpty() ? Markdown::firstLine(q.value(1).toString()) : q.value(0).toString();
        q.finish();
        // The copy is nobody's share and no conflict.
        if (!write("INSERT INTO notes (id, parent_id, title, body, is_todo, todo_completed, created_time, updated_time, user_created_time, user_updated_time, extra)"
                   " SELECT ?, parent_id, ?, body, is_todo, todo_completed, ?, ?, ?, ?, json_remove(extra, '$.share_id', '$.is_shared', '$.is_conflict', '$.conflict_original_id') FROM notes WHERE id = ?",
                   {copy, tr("%1 (copy)").arg(title), t, t, t, t, id})) return false;
        QStringList tags;
        for (q = query("SELECT DISTINCT tag_id FROM note_tags WHERE note_id = ?", {id}); q.next();) tags << q.value(0).toString();
        for (const QString &tag : std::as_const(tags))
            if (!write("INSERT INTO note_tags (id, note_id, tag_id, created_time, updated_time, user_created_time, user_updated_time) VALUES (?, ?, ?, ?, ?, ?, ?)", {newId(), copy, tag, t, t, t, t})) return false;
        return true;
    });
    if (!ok) return {};
    emit changed();
    return copy;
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

QVariantList Store::history(const QString &id)
{
    struct Version { qint64 id, time; QString title, body; };
    QList<Version> all;
    for (auto q = query("SELECT 0, updated_time, title, body, 1 AS present, 0 AS taken FROM notes WHERE id = ?"
                        " UNION ALL SELECT id, time, title, body, 0, taken FROM versions WHERE note_id = ? ORDER BY present DESC, taken DESC, 1 DESC", {id, id}); q.next();)
        all << Version{q.value(0).toLongLong(), q.value(1).toLongLong(), q.value(2).toString(), q.value(3).toString()};
    QVariantList out;
    for (qsizetype i = 0; i < all.size(); ++i) {
        const bool oldest = i == all.size() - 1;
        auto c = Diff::count(oldest ? QString() : all[i + 1].body, all[i].body);
        if (!oldest && all[i].title != all[i + 1].title) { ++c.added; ++c.removed; }
        out << QVariantMap{{"id", all[i].id}, {"time", QDateTime::fromMSecsSinceEpoch(all[i].time)}, {"added", c.added}, {"removed", c.removed}};
    }
    return out;
}

QVariantList Store::changes(const QString &id, qint64 from, qint64 to, const QString &strongAdded, const QString &strongRemoved)
{
    struct Text { QString title, body; };
    const auto text = [&](qint64 version) {
        if (version < 0) return Text();
        auto q = version ? query("SELECT title, body FROM versions WHERE id = ? AND note_id = ?", {version, id}) : query("SELECT title, body FROM notes WHERE id = ?", {id});
        return q.next() ? Text{q.value(0).toString(), q.value(1).toString()} : Text();
    };
    const Text a = text(from), b = text(to);
    QVariantList out;
    const auto add = [&](const Diff::Line &l) {
        QString html;
        for (const auto &p : l.parts) {
            const QString plain = p.text.toHtmlEscaped();
            html += p.changed ? "<span style=\"background-color:" + (l.kind == '+' ? strongAdded : strongRemoved) + "\">" + plain + "</span>" : plain;
        }
        out << QVariantMap{{"kind", QString(QChar(l.kind))}, {"before", l.before}, {"after", l.after}, {"text", html}};
    };
    if (a.title != b.title) // the title is no line of the text: without a number
        for (Diff::Line l : Diff::lines(a.title, b.title)) { l.before = l.after = 0; add(l); }
    for (const auto &l : Diff::lines(a.body, b.body)) add(l);
    return out;
}

bool Store::restoreVersion(const QString &id, qint64 version)
{
    const bool ok = transaction([&] {
        const qint64 t = now();
        // The present text first, whenever the last one was kept, so that this can be undone.
        if (!write("INSERT INTO versions (note_id, time, taken, title, body) SELECT id, updated_time, ?, title, body FROM notes WHERE id = ?", {t, id})) return false;
        return write("UPDATE notes SET title = v.title, body = v.body, updated_time = ?, user_updated_time = ? FROM versions v WHERE v.id = ? AND v.note_id = notes.id AND notes.id = ?", {t, t, version, id});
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
    const QString id = keepPicture(in.readAll(), file.isLocalFile() ? QFileInfo(in.fileName()).fileName() : QString());
    if (id.isEmpty()) emit failed(tr("Qroku cannot read this kind of picture."));
    return id;
}

QString Store::keepPicture(const QByteArray &data, const QString &name)
{
    QBuffer b;
    b.setData(data);
    b.open(QIODevice::ReadOnly);
    QImageReader reader(&b); // by what is in it, not by its name
    const QString kind = QString::fromLatin1(reader.format());
    if (!reader.canRead() || kind.isEmpty()) return {};
    const auto mime = QMimeDatabase().mimeTypeForData(data);
    return attach(data, name.isEmpty() ? tr("Photo") + '.' + mime.preferredSuffix() : name, mime.name(), mime.preferredSuffix().isEmpty() ? kind : mime.preferredSuffix());
}

QString Store::addClip(const QString &folderId, const QString &title, const QString &body, const QStringList &tags, const QString &source)
{
    const QString id = newId();
    const qint64 t = now();
    const bool ok = transaction([&] {
        QString folder;
        if (auto q = query("SELECT id FROM folders WHERE id = ? AND deleted_time = 0", {folderId}); q.next()) folder = q.value(0).toString();
        else if (const auto all = folders(); !all.isEmpty()) folder = all[0].toMap()["id"].toString();
        else if (folder = newFolder(tr("Web clips")); folder.isEmpty()) return false;
        const QString extra = source.isEmpty() ? "{}" : QString::fromUtf8(QJsonDocument(QJsonObject{{"source_url", source}}).toJson(QJsonDocument::Compact));
        return write("INSERT INTO notes (id, parent_id, title, body, created_time, updated_time, user_created_time, user_updated_time, extra) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)", {id, folder, title, body, t, t, t, t, extra})
            && setTags(id, tags);
    });
    if (!ok) return {};
    emit changed();
    return id;
}

QVariantMap Store::addFile(const QUrl &file)
{
    QFile in(path(file));
    if (!in.open(QIODevice::ReadOnly)) { emit failed(in.errorString()); return {}; }
    if (in.size() > 200 * 1024 * 1024) { emit failed(tr("This file is too large.")); return {}; }
    const QByteArray data = in.readAll();
    QString name = QFileInfo(in.fileName()).fileName();
    const auto mime = QMimeDatabase().mimeTypeForFileNameAndData(name, data);
    if (name.isEmpty()) name = tr("File") + (mime.preferredSuffix().isEmpty() ? "" : '.' + mime.preferredSuffix());
    static const QRegularExpression odd("[^A-Za-z0-9]");
    const QString extension = QFileInfo(name).suffix().remove(odd).toLower();
    const QString id = attach(data, name, mime.name(), extension);
    if (id.isEmpty()) return {};
    return {{"id", id}, {"title", name}, {"picture", mime.name().startsWith("image/") && QImageReader::supportedMimeTypes().contains(mime.name().toLatin1())}};
}

QString Store::fileOf(const QString &id, QString *title)
{
    auto q = query("SELECT file_extension, title FROM resources WHERE id = ?", {id});
    if (!q.next()) return {};
    const QString ext = q.value(0).toString(), file = files() + '/' + (ext.isEmpty() ? id : id + '.' + ext);
    if (title) {
        *title = QFileInfo(q.value(1).toString().replace('\\', '/')).fileName(); // no way out of a folder
#ifdef Q_OS_WIN
        static const QRegularExpression bad(R"re([\x00-\x1f<>:"|?*]|[. ]+\z)re"); // not allowed, or another file than it looks like
        title->replace(bad, "_");
#endif
        if (title->isEmpty() || title->startsWith('.')) *title = QFileInfo(file).fileName();
        else if (QFileInfo(*title).suffix().isEmpty() && !ext.isEmpty()) *title += '.' + ext;
    }
    return QFile::exists(file) ? file : QString();
}

QVariantMap Store::attachment(const QString &id)
{
    QString title;
    const QString file = fileOf(id, &title);
    if (file.isEmpty()) return {};
    // By what the desktop will make of it: its name.
    const QString mime = QMimeDatabase().mimeTypeForFile(title, QMimeDatabase::MatchExtension).name();
    static const QRegularExpression harmless("^(?:(?:image|audio|video|font)/.+|text/(?:plain|markdown|csv|calendar)|application/(?:pdf|epub\\+zip|zip|json|vnd\\.oasis\\.opendocument\\..+|vnd\\.openxmlformats-.+))$");
    return {{"title", title}, {"safe", harmless.match(mime).hasMatch()}};
}

bool Store::saveAttachment(const QString &id, const QUrl &to)
{
    QFile in(fileOf(id)), out(path(to));
    bool ok = !in.fileName().isEmpty() && in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly | QIODevice::Truncate);
    while (ok && !in.atEnd()) { const QByteArray part = in.read(1 << 20); ok = !part.isEmpty() && out.write(part) == part.size(); }
    ok = ok && out.flush();
    if (!ok) emit failed(tr("The file could not be saved."));
    return ok;
}

bool Store::openAttachment(const QString &id)
{
    // A copy under its own name: what another app does to it must not change the note's.
    QString title;
    const QString file = fileOf(id, &title), dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/open/" + id;
    if (file.isEmpty()) return false;
    QDir(dir).removeRecursively();
    return QDir().mkpath(dir) && saveAttachment(id, QUrl::fromLocalFile(dir + '/' + title)) && QDesktopServices::openUrl(QUrl::fromLocalFile(dir + '/' + title));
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
    const bool ok = write("UPDATE notes SET is_todo = ?, todo_completed = 0, extra = json_remove(extra, '$.todo_due'), updated_time = ? WHERE id = ?", {int(todo), now(), id});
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

bool Store::setDue(const QString &id, double due)
{
    const bool ok = write("UPDATE notes SET extra = json_set(extra, '$.todo_due', ?), updated_time = ? WHERE id = ?", {QString::number(qint64(due)), now(), id});
    if (ok) emit changed();
    return ok;
}

QVariantList Store::alarms()
{
    QVariantList out;
    auto q = query("SELECT id, title, CAST(json_extract(extra, '$.todo_due') AS INT) AS due, substr(body, 1, 400) FROM notes WHERE is_todo = 1 AND todo_completed = 0 AND deleted_time = 0"
                   " AND due > 0 AND coalesce(json_extract(extra, '$.is_conflict'), '0') <> '1' ORDER BY due");
    while (q.next()) {
        const QString title = q.value(1).toString();
        out.append(QVariantMap{{"id", q.value(0)}, {"title", title.trimmed().isEmpty() ? Markdown::firstLine(q.value(3).toString()) : title}, {"due", q.value(2).toLongLong()}});
    }
    return out;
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

bool Store::moveFolder(const QString &id, const QString &parentId)
{
    const QString to = parentId.isNull() ? "" : parentId;
    bool inside = id == to;
    if (!to.isEmpty()) {
        auto q = query("WITH RECURSIVE up(id) AS (SELECT ? UNION SELECT f.parent_id FROM folders f JOIN up ON f.id = up.id) SELECT 1 FROM up WHERE id = ?", {to, id});
        inside = inside || q.next();
    }
    const bool ok = !inside && write("UPDATE folders SET parent_id = ?, updated_time = ? WHERE id = ? AND parent_id <> ?", {to, now(), id, to});
    if (ok) emit changed();
    return ok;
}

QStringList Store::tagsOf(const QString &noteId)
{
    QStringList out;
    for (auto q = query("SELECT DISTINCT t.title FROM tags t JOIN note_tags nt ON nt.tag_id = t.id WHERE nt.note_id = ? ORDER BY t.title COLLATE NOCASE", {noteId}); q.next();) out << q.value(0).toString();
    return out;
}

bool Store::each(const QStringList &ids, const std::function<bool(const QString &)> &work)
{
    return transaction([&] { return std::all_of(ids.cbegin(), ids.cend(), work); });
}
bool Store::moveNotes(const QStringList &ids, const QString &folderId) { return each(ids, [&](const QString &id) { return moveNote(id, folderId); }); }
bool Store::trashNotes(const QStringList &ids) { return each(ids, [&](const QString &id) { return trashNote(id); }); }
bool Store::restoreNotes(const QStringList &ids) { return each(ids, [&](const QString &id) { return restoreNote(id); }); }
bool Store::deleteNotes(const QStringList &ids) { return each(ids, [&](const QString &id) { return deleteNote(id); }); }
bool Store::tagNotes(const QStringList &ids, const QStringList &add, const QStringList &remove)
{
    return each(ids, [&](const QString &id) {
        QStringList tags = tagsOf(id);
        for (const QString &t : remove) tags.removeAll(t);
        return setTags(id, tags + add);
    });
}

bool Store::setTags(const QString &noteId, const QStringList &titles)
{
    QStringList want;
    for (const QString &t : titles) if (const QString clean = t.simplified().toLower(); !clean.isEmpty() && !want.contains(clean)) want << clean; // lower case, as in Joplin
    const bool ok = transaction([&] {
        const qint64 t = now();
        QHash<QString, QString> had; // title → the link's id
        for (auto q = query("SELECT nt.id, t.title FROM note_tags nt JOIN tags t ON t.id = nt.tag_id WHERE nt.note_id = ?", {noteId}); q.next();) {
            const QString title = q.value(1).toString().toLower();
            if (!want.contains(title) || had.contains(title)) had.insert(q.value(0).toString(), q.value(0).toString()); // to go
            else had.insert(title, {});
        }
        for (auto it = had.cbegin(); it != had.cend(); ++it) if (!it.value().isEmpty() && !write("DELETE FROM note_tags WHERE id = ?", {it.value()})) return false;
        for (const QString &title : std::as_const(want)) {
            if (had.contains(title)) continue;
            QString tag;
            for (auto q = query("SELECT id, title FROM tags"); q.next() && tag.isEmpty();) if (q.value(1).toString().toLower() == title) tag = q.value(0).toString(); // SQLite folds only ASCII
            if (tag.isEmpty()) {
                tag = newId();
                if (!write("INSERT INTO tags (id, title, created_time, updated_time, user_created_time, user_updated_time) VALUES (?, ?, ?, ?, ?, ?)", {tag, title, t, t, t, t})) return false;
            }
            if (!write("INSERT INTO note_tags (id, note_id, tag_id, created_time, updated_time, user_created_time, user_updated_time) VALUES (?, ?, ?, ?, ?, ?, ?)", {newId(), noteId, tag, t, t, t, t})) return false;
        }
        return true;
    });
    if (ok) emit changed();
    return ok;
}

QVariantList Store::titles(QSqlQuery &&q)
{
    QVariantList out;
    while (q.next()) {
        const QString title = q.value(1).toString();
        out << QVariantMap{{"id", q.value(0)}, {"title", title.trimmed().isEmpty() ? Markdown::firstLine(q.value(2).toString()) : title}, {"folder", q.value(3)}};
    }
    return out;
}

QVariantList Store::find(const QString &words)
{
    QString where;
    QVariantList args;
    for (const QString &w : words.split(' ', Qt::SkipEmptyParts)) { where += " AND n.title LIKE ? ESCAPE '\\'"; args << like(w); }
    return titles(query("SELECT n.id, n.title, substr(n.body, 1, 400), coalesce(f.title, '') FROM notes n LEFT JOIN folders f ON f.id = n.parent_id WHERE n.deleted_time = 0" + where + " ORDER BY n.user_updated_time DESC LIMIT 50", args));
}

QVariantList Store::linksTo(const QString &id)
{
    return titles(query("SELECT n.id, n.title, substr(n.body, 1, 400), coalesce(f.title, '') FROM notes n LEFT JOIN folders f ON f.id = n.parent_id WHERE n.deleted_time = 0 AND n.id <> ? AND instr(n.body, ?) > 0 ORDER BY n.user_updated_time DESC", {id, ":/" + id}));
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

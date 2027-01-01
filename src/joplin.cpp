#include "joplin.h"
#include "connection.h"
#include "foreign.h"
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QUuid>
#include <QVariant>
#include <memory>

namespace Joplin {

bool validId(const QString &id)
{
    static const QRegularExpression re("\\A[0-9a-fA-F]{32}\\z");
    return re.match(id).hasMatch();
}

qint64 Item::time(const QString &key) const
{
    const auto t = QDateTime::fromString(props.value(key), Qt::ISODateWithMs);
    return t.isValid() ? t.toMSecsSinceEpoch() : 0;
}

std::optional<Item> parse(const QString &text)
{
    // From the end: "key: value" lines up to the first blank one. Before it, title, blank line, body.
    const QStringList lines = text.split('\n');
    Item item;
    qsizetype i = lines.size() - 1;
    for (; i >= 0; --i) {
        const QString line = lines[i].trimmed();
        if (line.isEmpty()) break;
        const qsizetype colon = line.indexOf(':');
        if (colon < 0) return {};
        QString value = line.mid(colon + 1).trimmed();
        // Line breaks are written as \n, and a literal \n as \\n.
        value.replace("\\n", "\n").replace("\\r", "\r").replace("\\\n", "\\n").replace("\\\r", "\\r");
        item.props.insert(line.left(colon).trimmed(), value);
    }
    item.type = item.props.take("type_").toInt();
    if (item.type <= 0 || !validId(item.props.value("id"))) return {};
    if (i > 0) {
        item.title = lines[0];
        if (item.type == Note && i > 2) item.body = lines.sliced(2, i - 2).join('\n');
    }
    return item;
}

QString serialize(const Item &item)
{
    QStringList parts;
    if (!item.title.isNull()) parts << QString(item.title).replace('\n', ' ');
    if (!item.body.isEmpty()) parts << item.body;
    QStringList props;
    for (auto it = item.props.cbegin(); it != item.props.cend(); ++it) {
        QString value = it.value();
        value.replace("\\n", "\\\\n").replace("\\r", "\\\\r").replace("\n", "\\n").replace("\r", "\\r");
        props << it.key() + ": " + value;
    }
    props.sort();
    props << "type_: " + QString::number(item.type);
    parts << props.join('\n');
    return parts.join("\n\n");
}

Item fromRow(int type, const QSqlRecord &row)
{
    Item item;
    item.type = type;
    if (type == Note) item.props["markup_language"] = "1"; // Markdown, unless "extra" knows better
    const auto extra = QJsonDocument::fromJson(row.value("extra").toString().toUtf8()).object();
    for (auto it = extra.begin(); it != extra.end(); ++it) item.props[it.key()] = it.value().toString();
    for (int i = 0; i < row.count(); ++i) {
        const QString key = row.fieldName(i), value = row.value(i).toString();
        if (key == "title") item.title = value.isNull() ? "" : value;
        else if (key == "body") item.body = value;
        else if (key.endsWith("d_time") && key != "deleted_time") item.props[key] = QDateTime::fromMSecsSinceEpoch(value.toLongLong(), QTimeZone::UTC).toString(Qt::ISODateWithMs);
        else if (key != "extra") item.props[key] = value;
    }
    return item;
}

Row toRow(const Item &item)
{
    QHash<QString, QString> rest = item.props;
    Row row;
    const auto set = [&](const char *column, const QVariant &v) { row.columns << column; row.values << v; };
    // A null QString would be stored as NULL.
    const auto text = [&](const char *key) { const QString v = rest.take(key); return v.isNull() ? QString("") : v; };
    set("id", text("id").toLower());
    const qint64 created = item.time("created_time"), updated = item.time("updated_time");
    const qint64 userCreated = item.time("user_created_time"), userUpdated = item.time("user_updated_time");
    for (const char *key : {"created_time", "updated_time", "user_created_time", "user_updated_time"}) rest.remove(key);
    set("created_time", created);
    set("updated_time", updated);
    set("user_created_time", userCreated ? userCreated : created);
    set("user_updated_time", userUpdated ? userUpdated : updated);
    if (item.type != NoteTag) set("title", item.title.isNull() ? "" : item.title);
    if (item.type == Note) {
        set("body", item.body.isNull() ? "" : item.body);
        set("is_todo", text("is_todo").toInt());
        set("todo_completed", text("todo_completed").toLongLong());
    }
    if (item.type == Note || item.type == Folder) {
        set("parent_id", text("parent_id").toLower());
        set("deleted_time", text("deleted_time").toLongLong());
    }
    if (item.type == NoteTag) {
        set("note_id", text("note_id").toLower());
        set("tag_id", text("tag_id").toLower());
    }
    if (item.type == Resource) {
        QString ext = text("file_extension");
        static const QRegularExpression safe("\\A[A-Za-z0-9_-]{0,20}\\z"); // it becomes part of a path
        if (!safe.match(ext).hasMatch()) { rest.insert("file_extension", ext); ext = ""; }
        set("mime", text("mime"));
        set("file_extension", ext);
        set("size", text("size").toLongLong());
    }
    // What Qroku has no column for is kept for the day it is written back to Joplin.
    QJsonObject extra;
    for (auto it = rest.cbegin(); it != rest.cend(); ++it)
        if (!it.value().isEmpty()) extra.insert(it.key(), it.value());
    set("extra", QString::fromUtf8(QJsonDocument(extra).toJson(QJsonDocument::Compact)));
    return row;
}

// ------------------------------------------------------------------ tar

namespace {
// The part of the archive that belongs to one file.
class Slice : public QIODevice {
public:
    Slice(QIODevice &in, qint64 size) : m_in(in), m_left(size) { open(ReadOnly | Unbuffered); }
    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return m_left + QIODevice::bytesAvailable(); }
    qint64 left() const { return m_left; }
protected:
    qint64 readData(char *data, qint64 max) override
    {
        const qint64 n = m_in.read(data, qMin(max, m_left));
        if (n > 0) m_left -= n;
        return n == 0 && m_left == 0 ? -1 : n;
    }
    qint64 writeData(const char *, qint64) override { return -1; }
private:
    QIODevice &m_in;
    qint64 m_left;
};

QByteArray readFully(QIODevice &in, qint64 size)
{
    QByteArray out;
    while (out.size() < size) {
        const QByteArray part = in.read(size - out.size());
        if (part.isEmpty()) break;
        out += part;
    }
    return out;
}

bool drop(QIODevice &in, qint64 size)
{
    while (size > 0) {
        const qint64 n = in.read(qMin<qint64>(size, 1 << 16)).size();
        if (n <= 0) return false;
        size -= n;
    }
    return true;
}

QByteArray field(const QByteArray &header, int at, int size)
{
    const QByteArray f = header.mid(at, size);
    const qsizetype end = f.indexOf('\0');
    return end < 0 ? f : f.left(end);
}

// Octal, or base 256 for sizes over 8 GiB. -1 if neither.
qint64 number(const QByteArray &header, int at, int size)
{
    if (uchar(header[at]) == 0x80) {
        qint64 n = 0;
        for (int i = at + size - 8; i < at + size; ++i) n = (n << 8) | uchar(header[i]);
        return n;
    }
    bool ok = false;
    const qint64 n = field(header, at, size).trimmed().toLongLong(&ok, 8);
    return ok ? n : -1;
}

constexpr qint64 kMaxItem = 64 << 20; // a note's text, or a tar extension header
}

QString readTar(QIODevice &in, const std::function<QString(const QString &, qint64, QIODevice &)> &file)
{
    const QString damaged = "damaged or incomplete archive";
    QString longName;
    qint64 longSize = -1;
    for (;;) {
        const QByteArray h = readFully(in, 512);
        if (h.isEmpty()) return in.atEnd() ? QString() : damaged; // some writers leave out the end marker
        if (h.size() < 512) return damaged;
        if (h.count('\0') == 512) return {};
        qint64 sum = 0;
        for (int i = 0; i < 512; ++i) sum += i >= 148 && i < 156 ? ' ' : uchar(h[i]);
        if (number(h, 148, 8) != sum) return damaged;

        const char type = h[156];
        qint64 size = number(h, 124, 12);
        if (longSize >= 0 && type != 'x' && type != 'g' && type != 'L') size = longSize;
        if (size < 0) return damaged;
        const qint64 padding = (512 - size % 512) % 512;

        if (type == 'x' || type == 'g' || type == 'L') { // names and sizes too long for the next header
            if (size > kMaxItem) return damaged;
            const QByteArray data = readFully(in, size);
            if (data.size() < size || !drop(in, padding)) return damaged;
            if (type == 'L') longName = QString::fromUtf8(field(data, 0, data.size()));
            for (qsizetype at = 0; type == 'x' && at < data.size();) { // "<length> <key>=<value>\n"
                const qsizetype space = data.indexOf(' ', at);
                const qsizetype length = space < 0 ? 0 : data.mid(at, space - at).toLongLong();
                if (length <= space - at || length > data.size() - at) return damaged;
                const QByteArray record = data.mid(space + 1, length - (space - at) - 2);
                if (record.startsWith("path=")) longName = QString::fromUtf8(record.mid(5));
                if (record.startsWith("size=")) longSize = record.mid(5).toLongLong();
                at += length;
            }
            continue;
        }
        if (type == '0' || type == '\0') {
            QString name = longName;
            if (name.isEmpty()) {
                const QByteArray prefix = h.mid(257, 5) == "ustar" ? field(h, 345, 155) : QByteArray();
                name = QString::fromUtf8(prefix.isEmpty() ? field(h, 0, 100) : prefix + '/' + field(h, 0, 100));
            }
            Slice data(in, size);
            if (const QString error = file(name, size, data); !error.isEmpty()) return error;
            if (!drop(in, data.left())) return damaged;
        } else if (!drop(in, size)) {
            return damaged;
        }
        if (!drop(in, padding)) return damaged;
        longName.clear();
        longSize = -1;
    }
}

// ------------------------------------------------------------------ import

namespace {
class Importer : Connection {
public:
    Importer(const QString &database, const QString &resourceDir) : Connection(database), m_files(resourceDir) {}
    ~Importer() { for (const QString &path : std::as_const(m_moved)) QFile::remove(path); }

    ImportResult run(const QString &source, const QString &orphanFolder)
    {
        if (!QDir().mkpath(m_files.path())) throw Failure{"cannot create " + m_files.path()};
        QTemporaryDir staging(m_files.filePath("import-XXXXXX")); // same file system: moving is a rename
        if (!staging.isValid()) throw Failure{staging.errorString()};

        // Reading takes long, so it comes first, without locking the database.
        QList<Item> items;
        QSet<QString> staged;
        const auto stage = [&](const QString &id, QIODevice &data) -> QString {
            QFile out(staging.filePath(id));
            if (!out.open(QIODevice::WriteOnly)) return out.errorString();
            for (;;) {
                const QByteArray part = data.read(1 << 16);
                if (part.isEmpty()) break;
                if (out.write(part) != part.size()) return out.errorString(); // disk full
            }
            if (!out.flush()) return out.errorString();
            staged.insert(id);
            return {};
        };
        const auto joplinFile = [&](const QString &name, qint64 size, QIODevice &data) -> QString {
            const QString base = name.section('/', -1);
            const QString id = base.section('.', 0, 0).toLower();
            if (!validId(id)) return {};
            if (name.section('/', -2, -2) == "resources") {
                if (const QString error = stage(id, data); !error.isEmpty()) return error;
                if (QFileInfo(staging.filePath(id)).size() != size) return "damaged or incomplete archive";
            } else if (base.endsWith(".md", Qt::CaseInsensitive)) {
                auto item = size <= kMaxItem ? parse(QString::fromUtf8(readFully(data, size))) : std::nullopt;
                const auto on = [&](const char *key) { return item->props.value(key).toInt() != 0; };
                if (!item || item->type > NoteTag || item->type == 3 || on("encryption_applied") || on("is_locked")) ++m_result.skipped;
                else items.append(*item);
            }
            return {};
        };
        QString error;
        if (isRaw(source)) {
            for (const char *sub : {"", "/resources"})
                for (const QFileInfo &f : QDir(source + sub).entryInfoList(QDir::Files, QDir::Name)) {
                    QFile in(f.filePath());
                    if (error.isEmpty()) error = in.open(QIODevice::ReadOnly) ? joplinFile(QString(sub).mid(1) + '/' + f.fileName(), f.size(), in) : in.errorString();
                }
        } else {
            QFile in(source);
            const bool folder = QFileInfo(source).isDir();
            if (!folder && !in.open(QIODevice::ReadOnly)) throw Failure{in.errorString()};
            if (!folder && (in.peek(262).mid(257, 5) == "ustar" || source.endsWith(".jex", Qt::CaseInsensitive))) {
                error = readTar(in, joplinFile);
            } else {
                in.close();
                Foreign f = readForeign(source, stage);
                error = f.error;
                items = f.items;
                m_result.skipped = f.skipped;
                m_foreign = true;
            }
        }
        if (!error.isEmpty()) throw Failure{error};
        if (items.isEmpty()) throw Failure{m_result.skipped ? "nothing in it could be read" : "no notes in it"};

        if (!m_db.transaction()) throw Failure{m_db.lastError().text()};
        // Notebooks and tags come before what refers to them.
        for (const int type : {int(Folder), int(Tag), int(Resource), int(Note), int(NoteTag)})
            for (const Item &item : std::as_const(items))
                if (item.type == type) add(item, staging, staged, orphanFolder);
        if (!m_db.commit()) throw Failure{m_db.lastError().text()};
        m_moved.clear(); // they belong to the database now
        return m_result;
    }

private:
    // Joplin's export to a folder: the same files as in the archive.
    static bool isRaw(const QString &dir)
    {
        if (!QFileInfo(dir).isDir()) return false;
        for (const QString &name : QDir(dir).entryList({"*.md"}, QDir::Files))
            if (name.size() == 35 && validId(name.left(32))) return true;
        return false;
    }
    bool exists(const QString &table, const QString &id) { return exec("SELECT 1 FROM " + table + " WHERE id = ?", {id}).next(); }

    void add(const Item &item, const QTemporaryDir &staging, const QSet<QString> &staged, const QString &orphanFolder)
    {
        static const QHash<int, QString> tables{{Note, "notes"}, {Folder, "folders"}, {Resource, "resources"}, {Tag, "tags"}, {NoteTag, "note_tags"}};
        const QString table = tables[item.type];
        const QString id = item.props["id"].toLower();
        if (exists(table, id)) {
            if (item.type != NoteTag) ++m_result.kept;
            return;
        }
        Row row = toRow(item);
        const auto cell = [&](const char *column) -> QVariant & { return row.values[row.columns.indexOf(column)]; };
        switch (item.type) {
        case Note:
            if (!exists("folders", cell("parent_id").toString())) cell("parent_id") = orphans(orphanFolder);
            ++m_result.notes;
            break;
        case Folder:
            ++m_result.folders;
            break;
        case Tag:
            if (m_foreign) // its id is made up: use the tag of that name, if there is one
                if (auto q = exec("SELECT id FROM tags WHERE title = ? COLLATE NOCASE", {cell("title")}); q.next()) { m_tags[id] = q.value(0).toString(); return; }
            ++m_result.tags;
            break;
        case NoteTag: {
            const QString note = cell("note_id").toString(), own = cell("tag_id").toString(), tag = m_tags.value(own, own);
            if (!exists("notes", note) || !exists("tags", tag)) return; // of a note that was skipped
            if (exec("SELECT 1 FROM note_tags WHERE note_id = ? AND tag_id = ?", {note, tag}).next()) return;
            cell("tag_id") = tag;
            break;
        }
        case Resource:
            if (staged.contains(id)) {
                const QString ext = cell("file_extension").toString(), to = m_files.filePath(ext.isEmpty() ? id : id + '.' + ext);
                QFile::remove(to); // left over: the database does not know this id
                if (!QFile::rename(staging.filePath(id), to)) throw Failure{"cannot write " + to};
                m_moved << to;
            } else {
                ++m_result.missing;
            }
            ++m_result.resources;
            break;
        }
        exec("INSERT INTO " + table + " (" + row.columns.join(", ") + ") VALUES (" + QStringList(row.columns.size(), "?").join(", ") + ")", row.values);
    }

    QString orphans(const QString &title)
    {
        if (m_orphans.isEmpty()) {
            m_orphans = QUuid::createUuid().toString(QUuid::Id128);
            const qint64 t = QDateTime::currentMSecsSinceEpoch();
            exec("INSERT INTO folders (id, title, created_time, updated_time, user_created_time, user_updated_time) VALUES (?, ?, ?, ?, ?, ?)", {m_orphans, title, t, t, t, t});
            ++m_result.folders;
        }
        return m_orphans;
    }

    QDir m_files;
    QStringList m_moved;
    QString m_orphans;
    QHash<QString, QString> m_tags;
    bool m_foreign = false;
    ImportResult m_result;
};
}

ImportResult importNotes(const QString &source, const QString &database, const QString &resourceDir, const QString &orphanFolder)
{
    try {
        return Importer(database, resourceDir).run(source, orphanFolder);
    } catch (const Failure &f) {
        ImportResult r;
        r.error = f.message;
        return r;
    }
}

// ------------------------------------------------------------------ export

namespace {
class Exporter : Connection {
public:
    Exporter(const QString &database, const QString &resourceDir, const QStringList &only) : Connection(database), m_files(resourceDir) { if (!only.isEmpty()) onlySee(only); }

    ExportResult run(const QString &target, bool raw)
    {
        if (raw) {
            if (!QFileInfo(target).isDir()) throw Failure{"not a folder: " + target};
            const QString day = "Qroku " + QDate::currentDate().toString(Qt::ISODate) + " RAW";
            QString name = day;
            for (int n = 2; !QDir(target).mkdir(name); ++n) {
                if (!QFileInfo::exists(target + '/' + name) || n > 999) throw Failure{"cannot write to " + target};
                name = day + " (" + QString::number(n) + ')';
            }
            m_raw = target + '/' + name;
            if (!QDir(m_raw).mkdir("resources") || !m_db.transaction()) throw Failure{"cannot write to " + m_raw};
            writeAll();
            m_file.close();
            m_result.where = m_raw;
            return m_result;
        }
        // Android's documents cannot be replaced in one go.
        std::unique_ptr<QFileDevice> out;
        const bool document = target.startsWith("content:");
        if (document) out = std::make_unique<QFile>(target);
        else out = std::make_unique<QSaveFile>(target);
        if (!out->open(QIODevice::WriteOnly | QIODevice::Truncate)) throw Failure{out->errorString()};
        m_out = out.get();
        try {
            if (!m_db.transaction()) throw Failure{m_db.lastError().text()}; // one state of the notes throughout
            writeAll();
            m_out->write(QByteArray(1024, '\0'));
            if (!m_out->flush() || m_out->error() != QFileDevice::NoError) throw Failure{m_out->errorString()};
            if (auto *save = qobject_cast<QSaveFile *>(m_out); save && !save->commit()) throw Failure{save->errorString()};
        } catch (const Failure &) {
            if (document) QFile::remove(target); // half an archive helps nobody
            throw;
        }
        return m_result;
    }

private:
    void writeAll()
    {
        QSet<QString> resources, tags;
        static const QRegularExpression link(":/([0-9a-fA-F]{32})");
        m_result.folders = items(Folder, "SELECT * FROM folders WHERE deleted_time = 0", {});
        m_result.notes = items(Note, "SELECT * FROM notes WHERE deleted_time = 0", [&](const Item &note) {
            for (auto it = link.globalMatch(note.body); it.hasNext();) resources << it.next().captured(1).toLower();
        });
        items(NoteTag, "SELECT nt.* FROM note_tags nt JOIN notes n ON n.id = nt.note_id JOIN tags t ON t.id = nt.tag_id WHERE n.deleted_time = 0",
              [&](const Item &i) { tags << i.props["tag_id"]; });
        for (const QString &id : std::as_const(tags)) m_result.tags += items(Tag, "SELECT * FROM tags WHERE id = ?", {}, {id});
        for (const QString &id : std::as_const(resources))
            m_result.resources += items(Resource, "SELECT * FROM resources WHERE id = ?", [&](const Item &r) {
                const QString ext = r.props["file_extension"], name = ext.isEmpty() ? id : id + '.' + ext;
                QFile in(m_files.filePath(name));
                if (!in.open(QIODevice::ReadOnly)) { ++m_result.missing; return; }
                const qint64 size = in.size();
                header("resources/" + name, size);
                for (qint64 left = size; left > 0;) {
                    const QByteArray part = in.read(qMin<qint64>(left, 1 << 16));
                    if (part.isEmpty()) throw Failure{"cannot read " + in.fileName()};
                    put(part);
                    left -= part.size();
                }
                pad(size);
            }, {id});
    }

    int items(int type, const QString &sql, const std::function<void(const Item &)> &also, const QVariantList &args = {})
    {
        int count = 0;
        for (auto q = exec(sql, args); q.next(); ++count) {
            const Item item = fromRow(type, q.record());
            const QByteArray text = serialize(item).toUtf8();
            header(item.props["id"] + ".md", text.size());
            put(text);
            pad(text.size());
            if (also) also(item);
        }
        return count;
    }

    void put(const QByteArray &data) { if (m_out->write(data) != data.size()) throw Failure{m_out->errorString()}; }
    void pad(qint64 size) { if (m_raw.isEmpty()) put(QByteArray((512 - size % 512) % 512, '\0')); }
    void header(const QString &name, qint64 size)
    {
        if (!m_raw.isEmpty()) {
            m_file.close();
            m_file.setFileName(m_raw + '/' + name);
            if (!m_file.open(QIODevice::WriteOnly)) throw Failure{m_file.errorString()};
            m_out = &m_file;
            return;
        }
        QByteArray h(512, '\0');
        const auto set = [&](int at, const QByteArray &v) { h.replace(at, v.size(), v); };
        const auto octal = [](qint64 n, int digits) { return QByteArray::number(n, 8).rightJustified(digits, '0'); };
        set(0, name.toUtf8()); // an id and a short extension: always under 100
        set(100, "0000644");
        set(108, "0000000");
        set(116, "0000000");
        if (size < (1LL << 33)) set(124, octal(size, 11));
        else { h[124] = char(0x80); for (int i = 0; i < 8; ++i) h[135 - i] = char(size >> (8 * i)); }
        set(136, octal(QDateTime::currentSecsSinceEpoch(), 11));
        h[156] = '0';
        set(257, QByteArray("ustar\00000", 8));
        qint64 sum = 8 * ' '; // the sum counts its own field as spaces
        for (const char c : std::as_const(h)) sum += uchar(c);
        set(148, octal(sum, 6) + QByteArray("\0 ", 2));
        put(h);
    }

    QDir m_files;
    QFileDevice *m_out = nullptr;
    QString m_raw; // the folder, when not writing an archive
    QFile m_file;
    ExportResult m_result;
};
}

static ExportResult exportItems(const QString &target, const QString &database, const QString &resourceDir, const QStringList &only, bool raw)
{
    try {
        return Exporter(database, resourceDir, only).run(target, raw);
    } catch (const Failure &f) {
        ExportResult r;
        r.error = f.message;
        return r;
    }
}
ExportResult exportJex(const QString &target, const QString &database, const QString &resourceDir, const QStringList &only) { return exportItems(target, database, resourceDir, only, false); }
ExportResult exportRaw(const QString &target, const QString &database, const QString &resourceDir, const QStringList &only) { return exportItems(target, database, resourceDir, only, true); }
}

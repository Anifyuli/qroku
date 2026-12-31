// Joplin's item format and its JEX archive (a tar of <id>.md items and resources/<id>.<ext> files).
// Written from the format's behaviour, https://github.com/laurent22/joplin
#pragma once
#include <QHash>
#include <QIODevice>
#include <QString>
#include <functional>
#include <optional>

namespace Joplin {
enum Type { Note = 1, Folder = 2, Resource = 4, Tag = 5, NoteTag = 6 };

struct Item {
    int type = 0;
    QString title, body;
    QHash<QString, QString> props; // everything else, "type_" excluded
    qint64 time(const QString &key) const; // ms since the epoch, 0 if missing
};
// Nothing if it is not an item, or its id is not 32 hex digits.
std::optional<Item> parse(const QString &text);
bool validId(const QString &id);
QString serialize(const Item &item); // the reverse of parse()

// Calls file(name, size, data) for each regular file; data ends where the file does, and may be
// left unread. Returns an error message, or "" if the archive was read to its end.
QString readTar(QIODevice &in, const std::function<QString(const QString &name, qint64 size, QIODevice &data)> &file);

struct ImportResult {
    QString error; // if set, nothing was imported
    int notes = 0, folders = 0, tags = 0, resources = 0;
    int kept = 0;    // already here: left as they are
    int skipped = 0; // locked, encrypted, damaged or of an unknown kind
    int missing = 0; // attachments whose file is not in the archive
};
// Opens its own connection to the database, so it can run in a thread. All or nothing. Notes whose
// notebook is neither in the archive nor in the database go to a new one, orphanFolder.
ImportResult importJex(const QString &source, const QString &database, const QString &resourceDir, const QString &orphanFolder);

struct ExportResult {
    QString error; // if set, there is no usable archive
    int notes = 0, folders = 0, tags = 0, resources = 0;
    int missing = 0; // attachments whose file is gone
};
// Everything but the trash, and what only the trash uses. target: a path, or Android's content://…
ExportResult exportJex(const QString &target, const QString &database, const QString &resourceDir);
}

// Reads notes other programs wrote: Markdown (with front matter, or an Obsidian vault), plain text,
// HTML and Evernote's ENEX, as single files or as a folder of them.
#pragma once
#include "joplin.h"
#include <QList>
#include <QUrl>

namespace Joplin {
struct Foreign {
    QString error;
    QList<Item> items;
    int skipped = 0; // files that could not be read
};
// stage(id, data) keeps an attachment's bytes; it returns an error message, or "".
Foreign readForeign(const QString &path, const std::function<QString(const QString &id, QIODevice &data)> &stage);

// media(tag, attributes) gives the Markdown for Evernote's <en-media> and for <img>.
using Media = std::function<QString(const QString &tag, const QHash<QString, QString> &attributes)>;
QString htmlToMarkdown(const QString &html, const Media &media = {}, QString *title = nullptr, const QUrl &base = {}); // base: what links in it are relative to
}

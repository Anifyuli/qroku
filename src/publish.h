// Writes notes for people and other programs to read: Markdown, HTML and PDF.
#pragma once
#include "joplin.h"

namespace Joplin {
enum class Format { Jex, Raw, Markdown, FrontMatter, Html, Pdf };

// Everything but the trash, or only these notes. Jex: target is the file, or Android's content://…. The others: target is
// an existing folder, and a new one named after the day is made in it, so nothing is overwritten.
ExportResult exportNotes(const QString &target, Format format, const QString &database, const QString &resourceDir, const QStringList &only = {});
// One note as one file; Html (pictures inside it) or Pdf.
ExportResult exportNote(const QString &id, const QString &target, Format format, const QString &database, const QString &resourceDir);
}

// The text in pictures, so that the search finds them: read by Tesseract, if the system has it, and kept as Joplin
// keeps it, so that one of the two apps has to read each picture, and the others get it with the synchronisation.
#pragma once
#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

namespace Ocr {
struct Language { QString id, name; }; // such as "eng"
QList<Language> languages(); // empty: no Tesseract here
QStringList usual(); // those of them that the system's languages call for

class Reader { // throws Joplin::Failure
public:
    explicit Reader(const QStringList &languages);
    ~Reader();
    QString text(const QImage &picture);
private:
    void *m_handle;
};

// Reads the pictures in this folder that nobody has read yet, and returns how many. For a worker thread;
// QThread::requestInterruption() stops it after the current one. left: how many there are still.
int readAll(const QString &database, const QString &files, const QStringList &languages, const std::function<void(int left)> &left = {});
}

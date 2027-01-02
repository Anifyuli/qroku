// The text in pictures, so that the search finds them: read by Tesseract on Linux, and by what Windows and macOS bring along; kept as Joplin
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
QList<Language> languages(); // empty: nothing here that could read
QStringList usual(); // those of them that the system's languages call for

class Engine { // one for each system: ocr_tesseract.cpp, ocr_windows.cpp, ocr_mac.mm
public:
    virtual ~Engine() = default;
    virtual QString read(const QImage &paper) = 0; // RGB32, white where the picture was clear
};
QStringList installed(); // the ids of its languages
std::unique_ptr<Engine> engine(const QStringList &languages); // throws Joplin::Failure
QString text(Engine &engine, const QImage &picture);

// Reads the pictures in this folder that nobody has read yet, and returns how many. For a worker thread;
// QThread::requestInterruption() stops it after the current one. left: how many there are still.
int readAll(const QString &database, const QString &files, const QStringList &languages, const std::function<void(int left)> &left = {});
}

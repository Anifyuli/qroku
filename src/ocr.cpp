#include "ocr.h"
#include "connection.h"
#include <QDateTime>
#include <QDir>
#include <QHash>
#include <QImageReader>
#include <QLocale>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>
#include <QThread>
#include <algorithm>

namespace {
QLocale::Language language(const QString &id) { return QLocale::codeToLanguage(id.left(id.indexOf(QRegularExpression("[-_]")))); }

class Pictures : Joplin::Connection {
public:
    explicit Pictures(const QString &database) : Connection(database) {}
    int read(const QDir &files, const QStringList &languages, const std::function<void(int)> &left)
    {
        struct Picture { QString id, file; qint64 updated; };
        QList<Picture> todo;
        // Joplin's states: 0 to do, 1 at it, 2 done, 3 failed. Empty strings are zeros that were never set.
        for (auto q = exec("SELECT id, file_extension, updated_time FROM resources WHERE mime IN ('image/png', 'image/jpeg', 'image/jpg', 'image/webp', 'image/bmp', 'image/tiff', 'image/gif')"
                           " AND CAST(coalesce(json_extract(extra, '$.ocr_status'), '0') AS INT) < 2 ORDER BY updated_time DESC"); q.next();) {
            const QString ext = q.value(1).toString(), file = files.filePath(q.value(0).toString() + (ext.isEmpty() ? QString() : '.' + ext));
            if (QFile::exists(file)) todo << Picture{q.value(0).toString(), file, q.value(2).toLongLong()}; // or it is still to come
        }
        if (todo.isEmpty()) return 0;
        const auto engine = Ocr::engine(languages);
        int done = 0;
        for (qsizetype i = 0; i < todo.size() && !QThread::currentThread()->isInterruptionRequested(); ++i) {
            if (left) left(int(todo.size() - i));
            QImageReader in(todo[i].file);
            in.setAutoTransform(true);
            const QImage image = in.read();
            QString text, error = image.isNull() ? in.errorString() : QString();
            if (!image.isNull()) try { text = Ocr::text(*engine, image); } catch (const Joplin::Failure &f) { error = f.message; }
            // Only if nothing else has changed it meanwhile; else the next time.
            auto q = exec("UPDATE resources SET extra = json_set(extra, '$.ocr_text', ?, '$.ocr_status', ?, '$.ocr_error', ?, '$.ocr_driver_id', '1'), updated_time = max(?, updated_time + 1) WHERE id = ? AND updated_time = ?",
                          {text.isNull() ? "" : text, error.isEmpty() ? "2" : "3", error.isEmpty() ? "" : error, QDateTime::currentMSecsSinceEpoch(), todo[i].id, todo[i].updated});
            done += q.numRowsAffected();
        }
        return done;
    }
};
}

QList<Ocr::Language> Ocr::languages()
{
    QList<Language> out;
    const QStringList ids = installed();
    QHash<int, int> same;
    for (const QString &id : ids) ++same[::language(id)];
    for (const QString &id : ids) {
        const auto l = ::language(id);
        QString name = l == QLocale::AnyLanguage ? id : l == QLocale::English ? QStringLiteral("English") : l == QLocale::Chinese && (id.contains("Hant") || id.contains("tra")) ? QLocale("zh_Hant").nativeLanguageName() : QLocale(l).nativeLanguageName();
        if (name.isEmpty()) name = id;
        if (l != QLocale::AnyLanguage && same[l] > 1) name += " · " + id; // as in chi_sim and chi_tra
        name[0] = name[0].toUpper();
        out << Language{id, name};
    }
    std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) { return a.name.localeAwareCompare(b.name) < 0; });
    return out;
}

QStringList Ocr::usual()
{
    QSet<int> spoken{QLocale::system().language()};
    for (const QString &l : QLocale::system().uiLanguages()) spoken << QLocale(l).language();
    QStringList out;
    for (const auto &l : languages()) if (!l.id.contains('_') && spoken.contains(::language(l.id))) out << l.id;
    return out;
}

QString Ocr::text(Engine &engine, const QImage &picture)
{
    static const QRegularExpression gaps("(?<=[\\x{2E80}-\\x{9FFF}\\x{F900}-\\x{FAFF}\\x{FF00}-\\x{FFEF}]) +(?=[\\x{2E80}-\\x{9FFF}\\x{F900}-\\x{FAFF}\\x{FF00}-\\x{FFEF}])");
    // Letters of some 30 dots are read best: a screenshot has half of that, a phone's photo too many.
    QSize size = picture.size();
    const int most = qMax(size.width(), size.height());
    if (most > 3000) size.scale(3000, 3000, Qt::KeepAspectRatio);
    else if (most <= 1500) size *= 2;
    size = size.expandedTo({1, 1});
    QImage paper(size, QImage::Format_RGB32);
    paper.fill(Qt::white);
    QPainter p(&paper);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRect({}, size), picture);
    p.end();
    return engine.read(paper).trimmed().remove(gaps); // between Chinese and Japanese letters, where nobody would search for them
}

int Ocr::readAll(const QString &database, const QString &files, const QStringList &languages, const std::function<void(int)> &left) { return Pictures(database).read(QDir(files), languages, left); }

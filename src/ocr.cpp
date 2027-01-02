#include "ocr.h"
#include "connection.h"
#include <QDateTime>
#include <QDir>
#include <QHash>
#include <QImageReader>
#include <QLibrary>
#include <QLocale>
#include <QPainter>
#include <QSet>
#include <QThread>
#include <algorithm>

// Loaded while running, as Hunspell is. This is its C interface, tesseract/capi.h.
namespace {
struct Tesseract {
    void *(*create)();
    void (*destroy)(void *);
    int (*init)(void *, const char *data, const char *languages);
    void (*image)(void *, const uchar *, int width, int height, int bytesPerPixel, int bytesPerLine);
    void (*resolution)(void *, int);
    char *(*text)(void *);
    void (*free)(const char *);
    int (*confidence)(void *);
    bool there = false;

    Tesseract()
    {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
        if (!qEnvironmentVariableIsSet("OMP_THREAD_LIMIT")) qputenv("OMP_THREAD_LIMIT", "1"); // it is no hurry: leave the other cores alone
        QLibrary lib;
        for (const char *version : {"5", "5.5", "5.6", "5.7", "5.4", "5.3"}) { // each distro has its own idea
            lib.setFileNameAndVersion("tesseract", version);
            if (lib.load()) break;
        }
        if (!lib.isLoaded()) return;
        const auto get = [&](auto &f, const char *name) { f = reinterpret_cast<std::decay_t<decltype(f)>>(lib.resolve(name)); return f != nullptr; };
        there = get(create, "TessBaseAPICreate") && get(destroy, "TessBaseAPIDelete") && get(init, "TessBaseAPIInit3") && get(image, "TessBaseAPISetImage")
             && get(resolution, "TessBaseAPISetSourceResolution") && get(text, "TessBaseAPIGetUTF8Text") && get(free, "TessDeleteText") && get(confidence, "TessBaseAPIMeanTextConf");
#endif
    }
};
const Tesseract &api() { static const Tesseract t; return t; }

QString folder()
{
    const QString own = qEnvironmentVariable("TESSDATA_PREFIX");
    for (const QString &f : {own, own + "/tessdata", QStringLiteral("/usr/share/tesseract/tessdata"), QStringLiteral("/usr/share/tessdata"), QStringLiteral("/usr/share/tesseract-ocr/5/tessdata"), QStringLiteral("/app/share/tessdata")})
        if (!f.isEmpty() && !QDir(f).entryList({"*.traineddata"}, QDir::Files).isEmpty()) return f;
    return {};
}
QLocale::Language language(const QString &id) { return QLocale::codeToLanguage(id.section('_', 0, 0)); }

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
        Ocr::Reader reader(languages);
        int done = 0;
        for (qsizetype i = 0; i < todo.size() && !QThread::currentThread()->isInterruptionRequested(); ++i) {
            if (left) left(int(todo.size() - i));
            QImageReader in(todo[i].file);
            in.setAutoTransform(true);
            const QImage image = in.read();
            const QString text = image.isNull() ? QString() : reader.text(image);
            // Only if nothing else has changed it meanwhile; else the next time.
            auto q = exec("UPDATE resources SET extra = json_set(extra, '$.ocr_text', ?, '$.ocr_status', ?, '$.ocr_error', ?, '$.ocr_driver_id', '1'), updated_time = max(?, updated_time + 1) WHERE id = ? AND updated_time = ?",
                          {text.isNull() ? "" : text, image.isNull() ? "3" : "2", image.isNull() ? in.errorString() : "", QDateTime::currentMSecsSinceEpoch(), todo[i].id, todo[i].updated});
            done += q.numRowsAffected();
        }
        return done;
    }
};
}

QList<Ocr::Language> Ocr::languages()
{
    QList<Language> out;
    if (!api().there || folder().isEmpty()) return out;
    const QStringList files = QDir(folder()).entryList({"*.traineddata"}, QDir::Files);
    QHash<int, int> same;
    for (const QString &f : files) ++same[::language(f.chopped(12))];
    for (const QString &f : files) {
        const QString id = f.chopped(12);
        if (id == "osd" || id == "equ") continue; // no languages
        const auto l = ::language(id);
        QString name = l == QLocale::AnyLanguage ? id : l == QLocale::English ? QStringLiteral("English") : QLocale(l).nativeLanguageName();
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

Ocr::Reader::Reader(const QStringList &languages)
{
    if (!api().there) throw Joplin::Failure{"Tesseract is not installed"};
    m_handle = api().create();
    if (api().init(m_handle, QFile::encodeName(folder()).constData(), languages.join('+').toLatin1().constData()) == 0) return;
    api().destroy(m_handle);
    throw Joplin::Failure{"Tesseract cannot read its data for " + languages.join(", ")};
}
Ocr::Reader::~Reader() { api().destroy(m_handle); }

QString Ocr::Reader::text(const QImage &picture)
{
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
    const QImage grey = paper.convertToFormat(QImage::Format_Grayscale8);
    api().image(m_handle, grey.constBits(), grey.width(), grey.height(), 1, int(grey.bytesPerLine()));
    api().resolution(m_handle, 300);
    char *read = api().text(m_handle);
    const QString out = QString::fromUtf8(read).trimmed();
    if (read) api().free(read);
    return api().confidence(m_handle) < 40 ? QString() : out; // leaves and faces, taken for letters
}

int Ocr::readAll(const QString &database, const QString &files, const QStringList &languages, const std::function<void(int)> &left) { return Pictures(database).read(QDir(files), languages, left); }

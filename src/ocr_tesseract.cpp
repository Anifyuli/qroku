#include "ocr.h"
#include "connection.h"
#include <QDir>
#include <QLibrary>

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

class Reader : public Ocr::Engine {
public:
    explicit Reader(const QStringList &languages)
    {
        if (!api().there) throw Joplin::Failure{"Tesseract is not installed"};
        m_handle = api().create();
        if (api().init(m_handle, QFile::encodeName(folder()).constData(), languages.join('+').toLatin1().constData()) == 0) return;
        api().destroy(m_handle);
        throw Joplin::Failure{"Tesseract cannot read its data for " + languages.join(", ")};
    }
    ~Reader() override { api().destroy(m_handle); }
    QString read(const QImage &paper) override
    {
        const QImage grey = paper.convertToFormat(QImage::Format_Grayscale8);
        api().image(m_handle, grey.constBits(), grey.width(), grey.height(), 1, int(grey.bytesPerLine()));
        api().resolution(m_handle, 300);
        char *read = api().text(m_handle);
        const QString out = QString::fromUtf8(read);
        if (read) api().free(read);
        return api().confidence(m_handle) < 40 ? QString() : out; // leaves and faces, taken for letters
    }
private:
    void *m_handle;
};
}

QStringList Ocr::installed()
{
    QStringList out;
    if (!api().there || folder().isEmpty()) return out;
    for (const QString &f : QDir(folder()).entryList({"*.traineddata"}, QDir::Files))
        if (f != "osd.traineddata" && f != "equ.traineddata") out << f.chopped(12); // those are no languages
    return out;
}
std::unique_ptr<Ocr::Engine> Ocr::engine(const QStringList &languages) { return std::make_unique<Reader>(languages); }

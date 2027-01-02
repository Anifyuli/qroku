#include "ocr.h"
#include "connection.h"
#include <cstring>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>
#pragma comment(lib, "windowsapp")

// The reader of Windows itself, with the languages that are installed in its settings.
using winrt::Windows::Media::Ocr::OcrEngine;
using namespace winrt::Windows::Graphics::Imaging;
namespace {
QString plain(const winrt::hstring &s) { return QString::fromWCharArray(s.c_str(), qsizetype(s.size())); }
Joplin::Failure failure(const winrt::hresult_error &e) { return {plain(e.message())}; }

class Reader : public Ocr::Engine {
public:
    explicit Reader(const QStringList &languages)
    {
        for (const QString &l : languages)
            if (const auto e = OcrEngine::TryCreateFromLanguage(winrt::Windows::Globalization::Language(winrt::hstring(l.toStdWString())))) m_engines.push_back(e);
        if (m_engines.empty()) throw Joplin::Failure{"Windows cannot read " + languages.join(", ")};
    }
    QString read(const QImage &paper) override
    {
        const int most = int(OcrEngine::MaxImageDimension());
        const QImage image = (qMax(paper.width(), paper.height()) > most ? paper.scaled(most, most, Qt::KeepAspectRatio, Qt::SmoothTransformation) : paper).convertToFormat(QImage::Format_RGB32);
        try {
            const auto size = uint32_t(image.sizeInBytes()); // four bytes a dot: no gaps at the line ends
            winrt::Windows::Storage::Streams::Buffer bytes(size);
            std::memcpy(bytes.data(), image.constBits(), size);
            bytes.Length(size);
            const auto bitmap = SoftwareBitmap::CreateCopyFromBuffer(bytes, BitmapPixelFormat::Bgra8, image.width(), image.height(), BitmapAlphaMode::Premultiplied);
            // Each engine knows one language and does not say how sure it is.
            // ponytail: the one that reads most wins; pictures with two scripts lose one of them.
            QString best;
            for (const auto &engine : m_engines) {
                QStringList lines;
                for (const auto &line : engine.RecognizeAsync(bitmap).get().Lines()) lines << plain(line.Text());
                if (const QString all = lines.join('\n'); all.size() > best.size()) best = all;
            }
            return best;
        } catch (const winrt::hresult_error &e) { throw failure(e); }
    }
private:
    std::vector<OcrEngine> m_engines;
};
}

QStringList Ocr::installed()
{
    QStringList out;
    try {
        for (const auto &l : OcrEngine::AvailableRecognizerLanguages()) out << plain(l.LanguageTag());
    } catch (const winrt::hresult_error &e) { qWarning("pictures: %s", qPrintable(failure(e).message)); }
    return out;
}
std::unique_ptr<Ocr::Engine> Ocr::engine(const QStringList &languages)
{
    try { winrt::init_apartment(); } catch (const winrt::hresult_error &) {} // the thread has one already
    try { return std::make_unique<Reader>(languages); } catch (const winrt::hresult_error &e) { throw failure(e); }
}

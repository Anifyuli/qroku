#include "ocr.h"
#include "connection.h"
#import <Vision/Vision.h>

// The reader of macOS itself, as in its own Photos and Preview. No ARC here.
namespace {
class Reader : public Ocr::Engine {
public:
    explicit Reader(const QStringList &languages) : m_languages(languages) {}
    QString read(const QImage &paper) override
    {
        @autoreleasepool {
            VNRecognizeTextRequest *request = [[[VNRecognizeTextRequest alloc] init] autorelease];
            NSMutableArray<NSString *> *languages = [NSMutableArray array];
            for (const QString &l : m_languages) [languages addObject:l.toNSString()];
            request.recognitionLanguages = languages;
            CGImageRef image = paper.convertToFormat(QImage::Format_RGBA8888).toCGImage();
            if (!image) return {};
            VNImageRequestHandler *handler = [[[VNImageRequestHandler alloc] initWithCGImage:image options:@{}] autorelease];
            NSError *error = nil;
            const bool ok = [handler performRequests:@[request] error:&error];
            CGImageRelease(image);
            if (!ok) throw Joplin::Failure{QString::fromNSString(error.localizedDescription)};
            QStringList out;
            for (VNRecognizedTextObservation *line in request.results) {
                VNRecognizedText *best = [line topCandidates:1].firstObject;
                if (best && best.confidence >= 0.3f) out << QString::fromNSString(best.string);
            }
            return out.join('\n');
        }
    }
private:
    QStringList m_languages;
};
}

QStringList Ocr::installed()
{
    @autoreleasepool {
        QStringList out;
        VNRecognizeTextRequest *request = [[[VNRecognizeTextRequest alloc] init] autorelease];
        for (NSString *l in [request supportedRecognitionLanguagesAndReturnError:nil]) out << QString::fromNSString(l);
        return out;
    }
}
std::unique_ptr<Ocr::Engine> Ocr::engine(const QStringList &languages)
{
    const QStringList known = installed();
    for (const QString &l : languages) if (!known.contains(l)) throw Joplin::Failure{"macOS cannot read " + l};
    return std::make_unique<Reader>(languages);
}

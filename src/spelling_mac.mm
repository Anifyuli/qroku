#include "spelling.h"
#import <AppKit/NSSpellChecker.h>

// The checker of macOS itself, as in its own Notes.
namespace {
class Checker : public Spelling::Dictionary {
public:
    explicit Checker(const QString &language) : m_language(language) {}
    bool knows(const QString &word) override
    {
        @autoreleasepool {
            return [[NSSpellChecker sharedSpellChecker] checkSpellingOfString:word.toNSString() startingAt:0 language:m_language.toNSString()
                                                                        wrap:NO inSpellDocumentWithTag:0 wordCount:nullptr].length == 0;
        }
    }
    QStringList suggest(const QString &word) override
    {
        @autoreleasepool {
            NSArray<NSString *> *list = [[NSSpellChecker sharedSpellChecker] guessesForWordRange:NSMakeRange(0, word.size()) inString:word.toNSString()
                                                                                       language:m_language.toNSString() inSpellDocumentWithTag:0];
            QStringList out;
            for (NSString *s in list) out << QString::fromNSString(s);
            return out;
        }
    }
private:
    QString m_language;
};
}

QStringList SpellingSystem::languages()
{
    @autoreleasepool {
        QStringList out;
        for (NSString *s in [[NSSpellChecker sharedSpellChecker] availableLanguages]) out << QString::fromNSString(s);
        return out;
    }
}

std::unique_ptr<Spelling::Dictionary> SpellingSystem::open(const QString &language)
{
    return languages().contains(language) ? std::make_unique<Checker>(language) : nullptr;
}

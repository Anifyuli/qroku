// Spell checking with what the system has: Hunspell on Linux, and the checkers that come with Windows and macOS.
// Nothing is loaded before a language is chosen. Phones have it in their keyboard.
#pragma once
#include <QHash>
#include <QList>
#include <QSet>
#include <QStringList>
#include <memory>
#include <vector>

class Spelling {
public:
    class Dictionary {
    public:
        virtual ~Dictionary() = default;
        virtual bool knows(const QString &word) = 0;
        virtual QStringList suggest(const QString &word) = 0;
        QChar::Script script = QChar::Script_Latin; // what it can judge
    };
    struct Language { QString id, name; }; // such as "en_US"

    static QList<Language> available(); // empty: no checker here
    static QStringList usual(); // those of them that the system's languages call for

    // words: the user's own, always right.
    void use(const QStringList &languages, const QStringList &words);
    bool on() const { return !m_dictionaries.empty(); }
    bool knows(const QString &word); // if any of the languages does
    QStringList suggest(const QString &word) const;
    // The unknown words in a text as {from, length}. Abbreviations, names like "QtQuick" and words with digits are left alone.
    QList<std::pair<int, int>> unknown(const QString &text);

private:
    QStringList m_languages;
    std::vector<std::unique_ptr<Dictionary>> m_dictionaries;
    QSet<QString> m_words;
    QHash<QString, bool> m_seen;
};

// The system's part: one of spelling_hunspell.cpp, spelling_windows.cpp and spelling_mac.mm.
namespace SpellingSystem {
QStringList languages();
std::unique_ptr<Spelling::Dictionary> open(const QString &language); // null if it cannot be read
}

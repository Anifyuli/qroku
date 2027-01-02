#include "spelling.h"
#include <QLocale>
#include <QRegularExpression>
#include <algorithm>

QList<Spelling::Language> Spelling::available()
{
    const QStringList ids = SpellingSystem::languages();
    const auto language = [](const QString &id) { const QLocale l(id); return l.language() == QLocale::C || l.nativeLanguageName().isEmpty() ? id : l.nativeLanguageName(); };
    QHash<QString, int> same;
    for (const QString &id : ids) ++same[language(id)];
    QList<Language> out;
    QSet<QString> names;
    for (const QString &id : ids) {
        QString name = language(id);
        if (same[name] > 1 && id.contains('_')) name += " (" + QLocale(id).nativeTerritoryName() + ')'; // where one language has several
        if (names.contains(name)) name += " · " + id; // as in ca_ES and ca_ES-valencia
        names << name;
        name[0] = name[0].toUpper();
        out << Language{id, name};
    }
    std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) { return a.name.localeAwareCompare(b.name) < 0; });
    return out;
}

QStringList Spelling::usual()
{
    const QStringList there = SpellingSystem::languages();
    QStringList out;
    const QStringList wanted = QLocale::system().uiLanguages(QLocale::TagSeparator::Underscore) + QStringList(QLocale::system().name());
    for (QString want : wanted) {
        if (!there.contains(want)) { // "id" is as good as "id_ID"
            const auto near = std::find_if(there.begin(), there.end(), [&](const QString &id) { return !want.contains('_') && id.section('_', 0, 0) == want; });
            const bool had = std::any_of(out.begin(), out.end(), [&](const QString &id) { return id.section('_', 0, 0) == want; });
            if (near == there.end() || had) continue;
            want = *near;
        }
        if (!out.contains(want)) out << want;
    }
    return out;
}

void Spelling::use(const QStringList &languages, const QStringList &words)
{
    m_words = QSet<QString>(words.begin(), words.end());
    m_seen.clear();
    if (languages == m_languages) return;
    m_languages = languages;
    m_dictionaries.clear();
    for (const QString &id : languages) {
        auto d = SpellingSystem::open(id);
        if (!d) continue;
        for (const QChar c : QLocale(id).nativeLanguageName()) if (c.isLetter()) { d->script = c.script(); break; }
        m_dictionaries.push_back(std::move(d));
    }
}

bool Spelling::knows(const QString &word)
{
    if (const auto it = m_seen.constFind(word); it != m_seen.constEnd()) return *it;
    bool judged = false, known = m_words.contains(word) || m_words.contains(word.toLower());
    for (const auto &d : m_dictionaries) {
        if (known) break;
        if (d->script != word[0].script()) continue;
        judged = true;
        known = d->knows(word);
    }
    if (m_seen.size() > 100000) m_seen.clear();
    return m_seen[word] = known || !judged;
}

QStringList Spelling::suggest(const QString &word) const
{
    QList<QStringList> all;
    for (const auto &d : m_dictionaries) if (d->script == word[0].script()) all << d->suggest(word);
    QStringList out;
    for (int i = 0; i < 6; ++i) for (const auto &some : all) if (i < some.size() && !out.contains(some[i])) out << some[i]; // the best of each first
    return out.mid(0, 6);
}

QList<std::pair<int, int>> Spelling::unknown(const QString &text)
{
    QList<std::pair<int, int>> out;
    static const QRegularExpression words("(?<![\\w@#\\\\.])[\\p{L}\\p{M}]++(?:['’][\\p{L}\\p{M}]++)*+(?![\\w@]|[.:]\\w)", QRegularExpression::UseUnicodePropertiesOption);
    for (auto it = words.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const QString word = m.captured().replace(QChar(0x2019), '\'');
        if (word.size() < 2 || std::any_of(word.begin() + 1, word.end(), [](QChar c) { return c.isUpper(); })) continue;
        if (!knows(word)) out << std::pair(int(m.capturedStart()), int(m.capturedLength()));
    }
    return out;
}

#include "spelling.h"
#include <QDir>
#include <QFile>
#include <QLibrary>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QStringEncoder>

// Loaded while running, so that Qroku works without it, too. This is its C interface, hunspell.h.
namespace {
struct Hunspell {
    void *(*create)(const char *aff, const char *dic);
    void (*destroy)(void *);
    int (*spell)(void *, const char *);
    int (*suggest)(void *, char ***, const char *);
    void (*free)(void *, char ***, int);
    const char *(*encoding)(void *);
    bool there = false;

    Hunspell()
    {
#ifndef Q_OS_ANDROID
        QLibrary lib("hunspell-1.7", 0);
        if (!lib.load()) return;
        const auto get = [&](auto &f, const char *name) { f = reinterpret_cast<std::decay_t<decltype(f)>>(lib.resolve(name)); return f != nullptr; };
        there = get(create, "Hunspell_create") && get(destroy, "Hunspell_destroy") && get(spell, "Hunspell_spell") && get(suggest, "Hunspell_suggest")
             && get(free, "Hunspell_free_list") && get(encoding, "Hunspell_get_dic_encoding");
#endif
    }
};
const Hunspell &api() { static const Hunspell h; return h; }

QStringList folders()
{
    QStringList out = qEnvironmentVariable("DICPATH").split(':', Qt::SkipEmptyParts);
    out << QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, "hunspell", QStandardPaths::LocateDirectory);
    out << "/usr/share/hunspell" << "/usr/share/myspell" << "/usr/share/myspell/dicts";
    return out;
}

class File : public Spelling::Dictionary {
public:
    explicit File(void *h) : m_h(h), m_to(api().encoding(h)), m_from(api().encoding(h)) {}
    ~File() override { api().destroy(m_h); }
    bool valid() const { return m_to.isValid() && m_from.isValid(); }
    bool knows(const QString &word) override
    {
        const QByteArray w = encode(word);
        return !w.isEmpty() && api().spell(m_h, w.constData());
    }
    QStringList suggest(const QString &word) override
    {
        const QByteArray w = encode(word);
        QStringList out;
        if (w.isEmpty()) return out;
        char **list = nullptr;
        const int n = api().suggest(m_h, &list, w.constData());
        for (int i = 0; i < n; ++i) out << QString(m_from.decode(QByteArrayView(list[i])));
        if (list) api().free(m_h, &list, n);
        return out;
    }

private:
    QByteArray encode(const QString &word) // empty if it has letters that the dictionary cannot write
    {
        m_to.resetState();
        const QByteArray w = m_to.encode(word);
        return m_to.hasError() ? QByteArray() : w;
    }
    void *m_h;
    QStringEncoder m_to;
    QStringDecoder m_from;
};
}

QStringList SpellingSystem::languages()
{
    QStringList out;
    if (!api().there) return out;
    QSet<QString> files;
    for (const QString &folder : folders()) {
        for (const QFileInfo &f : QDir(folder).entryInfoList({"*.dic"}, QDir::Files)) {
            const QString id = f.completeBaseName();
            // Many are links to another one: en_AU may be en_GB. Both stay, as the user looks for their own.
            if (!out.contains(id) && QFile::exists(folder + '/' + id + ".aff")) out << id;
        }
    }
    return out;
}

std::unique_ptr<Spelling::Dictionary> SpellingSystem::open(const QString &language)
{
    if (!api().there || language.contains('/')) return {};
    for (const QString &folder : folders()) {
        const QString base = folder + '/' + language;
        if (!QFile::exists(base + ".aff") || !QFile::exists(base + ".dic")) continue;
        void *h = api().create(QFile::encodeName(base + ".aff").constData(), QFile::encodeName(base + ".dic").constData());
        if (!h) continue;
        auto d = std::make_unique<File>(h);
        if (d->valid()) return d;
    }
    return {};
}

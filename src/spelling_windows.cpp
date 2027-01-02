#include "spelling.h"
#include <QString>
#include <objbase.h>
#include <spellcheck.h>
#include <wrl/client.h>

// The checker of Windows itself, with the languages that are installed in its settings.
using Microsoft::WRL::ComPtr;
namespace {
ISpellCheckerFactory *factory()
{
    static const ComPtr<ISpellCheckerFactory> f = [] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // Qt has done so in the app; a second time does no harm
        ComPtr<ISpellCheckerFactory> made;
        CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&made));
        return made;
    }();
    return f.Get();
}
const wchar_t *wide(const QString &s) { return reinterpret_cast<const wchar_t *>(s.utf16()); }
QStringList all(IEnumString *list)
{
    QStringList out;
    LPOLESTR one = nullptr;
    while (list && list->Next(1, &one, nullptr) == S_OK) { out << QString::fromWCharArray(one); CoTaskMemFree(one); }
    return out;
}

class Checker : public Spelling::Dictionary {
public:
    explicit Checker(ComPtr<ISpellChecker> c) : m_c(std::move(c)) {}
    bool knows(const QString &word) override
    {
        ComPtr<IEnumSpellingError> errors;
        ComPtr<ISpellingError> first;
        return FAILED(m_c->Check(wide(word), &errors)) || errors->Next(&first) != S_OK;
    }
    QStringList suggest(const QString &word) override
    {
        ComPtr<IEnumString> list;
        return SUCCEEDED(m_c->Suggest(wide(word), &list)) ? all(list.Get()) : QStringList();
    }
private:
    ComPtr<ISpellChecker> m_c;
};
}

QStringList SpellingSystem::languages()
{
    ComPtr<IEnumString> list;
    if (!factory() || FAILED(factory()->get_SupportedLanguages(&list))) return {};
    return all(list.Get()).replaceInStrings("-", "_");
}

std::unique_ptr<Spelling::Dictionary> SpellingSystem::open(const QString &language)
{
    ComPtr<ISpellChecker> c;
    const QString tag = QString(language).replace('_', '-');
    if (!factory() || FAILED(factory()->CreateSpellChecker(wide(tag), &c))) return {};
    return std::make_unique<Checker>(c);
}

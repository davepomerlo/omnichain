#include "I18n.h"
#include <atomic>
#include <unordered_map>

namespace oc_i18n
{
namespace
{
std::atomic<int> lang { English };
struct Row { const char* lang; const char* en; const char* tr; };
const Row kRows[] = {
#include "I18nData.inc"
};

const std::unordered_map<std::string, juce::String>& table()
{
    static const auto t = []
    {
        std::unordered_map<std::string, juce::String> m;
        for (const auto& r : kRows) if (juce::String (r.lang) == "ja") m.emplace (r.en, juce::String::fromUTF8 (r.tr));
        return m;
    }();
    return t;
}
}

Language current() { return (Language) lang.load(); }

Language fromSetting (const juce::String& s)
{
    if (s == "ja") return Japanese;
    if (s == "auto") return juce::SystemStats::getUserLanguage().startsWithIgnoreCase ("ja") ? Japanese : English;
    return English;
}

void set (Language l)
{
    lang = (int) l;
    // the default font has no Japanese characters on Windows; these do (and look fine for English too)
    static const juce::String cjk = []
    {
       #if JUCE_WINDOWS
        const char* wanted[] = { "Yu Gothic UI", "Meiryo UI", "Meiryo", "MS UI Gothic" };
       #elif JUCE_MAC
        const char* wanted[] = { "Hiragino Sans", "Hiragino Kaku Gothic ProN", "Osaka" };
       #else
        const char* wanted[] = { "Noto Sans JP", "IPAPGothic", "IPAGothic", "TakaoPGothic", "VL PGothic", "Noto Sans CJK JP", "Droid Sans Fallback" };
       #endif
        const auto installed = juce::Font::findAllTypefaceNames();
        for (auto* w : wanted) if (installed.contains (w)) return juce::String (w);
        return juce::String();
    }();
    auto& lf = juce::LookAndFeel::getDefaultLookAndFeel();
    lf.setDefaultSansSerifTypefaceName (l == Japanese ? cjk : juce::String());
    juce::Typeface::clearTypefaceCache();
}

// exact match first; otherwise numbers become "#" and are put back into the translated template
juce::String tr (const juce::String& s)
{
    if (lang.load() == English || s.isEmpty()) return s;
    const auto& t = table();
    if (auto it = t.find (s.toStdString()); it != t.end()) return it->second;
    juce::String tmpl; juce::StringArray nums;
    for (auto p = s.getCharPointer(); ! p.isEmpty();)
    {
        if (juce::CharacterFunctions::isDigit (*p))
        {
            juce::String n;
            while (! p.isEmpty() && (juce::CharacterFunctions::isDigit (*p) || (*p == '.' && juce::CharacterFunctions::isDigit (*(p + 1))))) n += *p++;
            nums.add (n); tmpl += "#";
        }
        else tmpl += *p++;
    }
    if (nums.isEmpty()) return s;
    auto it = t.find (tmpl.toStdString());
    if (it == t.end()) return s;
    juce::String out; int k = 0;
    for (auto p = it->second.getCharPointer(); ! p.isEmpty(); ++p)
        if (*p == '#' && k < nums.size()) out += nums[k++]; else out += *p;
    return out;
}
}

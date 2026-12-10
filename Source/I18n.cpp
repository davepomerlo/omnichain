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

// the default font has no Japanese characters on Windows; these do (and look fine for English too)
static const juce::String& japaneseFontName()
{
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
    return cjk;
}

juce::String japaneseFont() { return japaneseFontName(); }

// JUCE 7 keeps the glyph layout of the last 128 strings drawn by each of drawText, drawFittedText, drawSingleLineText
// and drawMultiLineText. The key is the font's name, size and style and the text, but not the typeface it ends up
// with, and clearTypefaceCache() doesn't empty it. So after switching the typeface, text drawn before the switch
// (numbers, effect and knob names, anything not translated) kept glyph numbers from the old font and was drawn with
// the new one. Hiragino numbers its glyphs two lower than the macOS system font, so on a Mac every Latin letter and
// digit came out two places along ("100%" as "322'"); fonts on Windows and Linux happen to number Latin alike.
// Drawing more than 128 throwaway strings through each call pushes all the old layouts out.
static void flushGlyphLayoutCaches()
{
    juce::Image img (juce::Image::ARGB, 16, 16, true, juce::SoftwareImageType());
    juce::Graphics g (img);
    g.setFont (juce::Font (4.0f));
    for (int i = 0; i < 140; ++i)
    {
        const auto s = "flush " + juce::String (i);
        g.drawSingleLineText (s, 0, 8);
        g.drawMultiLineText (s, 0, 8, 16);
        g.drawText (s, 0, 0, 16, 16, juce::Justification::left, false);
        g.drawFittedText (s, 0, 0, 16, 16, juce::Justification::left, 1);
    }
}

void set (Language l)
{
    lang = (int) l;
    auto& lf = juce::LookAndFeel::getDefaultLookAndFeel();
    lf.setDefaultSansSerifTypefaceName (l == Japanese ? japaneseFontName() : juce::String());
    juce::Typeface::clearTypefaceCache();
    flushGlyphLayoutCaches();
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
        if (*p == '%' && juce::CharacterFunctions::isDigit (*(p + 1)))   // a trf() placeholder, not a number
        {
            tmpl += *p++; tmpl += *p++;
        }
        else if (juce::CharacterFunctions::isDigit (*p))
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


juce::String trf (const juce::String& english, const juce::StringArray& args)
{
    auto out = tr (english);
    for (int i = args.size(); --i >= 0;) out = out.replace ("%" + juce::String (i + 1), args[i]);
    return out;
}


juce::Typeface::Ptr typefaceFor (const juce::Font& f)
{
   #if JUCE_MAC
    // Hiragino names its weights W0-W9, so JUCE's "Regular" and "Bold" match nothing and it takes the first style it
    // finds: hairline W0, for bold text too. Ask for W3 (regular) and W6 (bold) by name instead.
    const auto& cjk = japaneseFontName();
    if (current() == Japanese && cjk.isNotEmpty() && f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
    {
        const juce::String want (f.isBold() ? "W6" : "W3");
        if (juce::Font::findAllTypefaceStyles (cjk).contains (want))
            return juce::Typeface::createSystemTypefaceFor (juce::Font (cjk, want, f.getHeight()));
    }
   #endif
    juce::ignoreUnused (f);
    return nullptr;
}
}

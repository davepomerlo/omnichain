#include "I18n.h"
#include <atomic>
#include <unordered_map>
#if JUCE_MAC
 #define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
 #include <CoreText/CoreText.h>
 #include <mutex>
 #include <vector>
#endif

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

// Windows and Linux: the default font has no Japanese characters, so Japanese mode switches the default sans-serif font
// to one that has them (and looks fine for English too). macOS: see JapaneseTypeface below.
static const juce::String& japaneseFontName()
{
    static const juce::String cjk = []
    {
       #if JUCE_WINDOWS
        const char* wanted[] = { "Yu Gothic UI", "Meiryo UI", "Meiryo", "MS UI Gothic" };
       #elif JUCE_MAC
        const char* wanted[] = { "Hiragino Sans", "Hiragino Kaku Gothic ProN" };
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

void set (Language l)
{
    lang = (int) l;
    auto& lf = juce::LookAndFeel::getDefaultLookAndFeel();
   #if JUCE_MAC
    // Never name Hiragino as the default font on macOS: JUCE 7 then takes glyph numbers from Core Text's layout (which
    // swaps in the system font for Latin letters) and draws them with Hiragino, so every letter and digit came out
    // two places along ("OmniChain" -> "QOPKEJCKP"). typefaceFor() supplies a typeface that can't mix fonts up.
    lf.setDefaultSansSerifTypefaceName (juce::String());
   #else
    lf.setDefaultSansSerifTypefaceName (l == Japanese ? japaneseFontName() : juce::String());
   #endif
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

#if JUCE_MAC
//==============================================================================
// Japanese text on macOS. JUCE 7 lays text out with a Core Text line, which may use other fonts for some characters
// (with Hiragino it uses the system font for Latin letters), and then draws the glyph numbers with the requested font
// alone. Glyph numbers only mean something in the font they came from, so Latin text came out as the wrong letters.
// This typeface looks each character up in one font with Core Text's plain character-to-glyph call and draws the
// outline from that same font, so a glyph number can never be drawn with another font. Characters Hiragino lacks
// come from the font Core Text suggests for them; the glyph number then records which font it belongs to.
namespace
{
class JapaneseTypeface final : public juce::Typeface
{
public:
    JapaneseTypeface (CTFontRef primary, const juce::String& family, const juce::String& style, bool italic)
        : Typeface (family, style)
    {
        fonts.push_back (primary);
        const auto a = std::abs ((float) CTFontGetAscent (primary)), d = std::abs ((float) CTFontGetDescent (primary));
        total = a + d;
        ascent = a / total;
        shape = italic ? CGAffineTransformMake (1, 0, 0.15, 1, 0, 0) : CGAffineTransformIdentity;
    }

    ~JapaneseTypeface() override { for (auto f : fonts) CFRelease (f); }

    float getAscent() const override               { return ascent; }
    float getDescent() const override              { return 1.0f - ascent; }
    float getHeightToPointsFactor() const override { return refSize / total; }

    float getStringWidth (const juce::String& text) override
    {
        float w = 0;
        for (auto p = text.getCharPointer(); ! p.isEmpty();) w += lookup (p.getAndAdvance()).advance;
        return w;
    }

    void getGlyphPositions (const juce::String& text, juce::Array<int>& glyphs, juce::Array<float>& xOffsets) override
    {
        float x = 0;
        xOffsets.add (0);
        for (auto p = text.getCharPointer(); ! p.isEmpty();)
        {
            const auto g = lookup (p.getAndAdvance());
            x += g.advance;
            glyphs.add (g.glyph);
            xOffsets.add (x);
        }
    }

    bool getOutlineForGlyph (int glyph, juce::Path& path) override
    {
        CTFontRef font = nullptr;
        {
            const std::lock_guard<std::mutex> sl (lock);
            const auto index = (size_t) (glyph >> 16);
            if (index >= fonts.size()) return false;
            font = (CTFontRef) CFRetain (fonts[index]);
        }
        auto cgPath = CTFontCreatePathForGlyph (font, (CGGlyph) (glyph & 0xffff), &shape);
        CFRelease (font);
        if (cgPath == nullptr) return false;               // a space, for example
        CGPathApply (cgPath, &path, addElement);
        CGPathRelease (cgPath);
        path.applyTransform (juce::AffineTransform::scale (1.0f / total));
        return true;
    }

    static constexpr float refSize = 1024.0f;

private:
    struct Glyph { int glyph; float advance; };

    Glyph lookup (juce::juce_wchar c)
    {
        const std::lock_guard<std::mutex> sl (lock);
        if (auto it = cache.find (c); it != cache.end()) return it->second;

        UniChar u[2] = {};
        CFIndex n = 1;
        if (c >= 0x10000) { const auto v = (uint32_t) c - 0x10000; u[0] = (UniChar) (0xD800 + (v >> 10)); u[1] = (UniChar) (0xDC00 + (v & 0x3FF)); n = 2; }
        else u[0] = (UniChar) c;

        size_t index = 0;
        CGGlyph g[2] = {};
        if (c >= 0x20 && ! (CTFontGetGlyphsForCharacters (fonts[0], u, g, n) && g[0] != 0))
        {
            g[0] = 0;
            if (auto str = CFStringCreateWithCharacters (nullptr, u, n))
            {
                if (auto fallback = CTFontCreateForString (fonts[0], str, CFRangeMake (0, n)))
                {
                    CGGlyph fg[2] = {};
                    if (CTFontGetGlyphsForCharacters (fallback, u, fg, n) && fg[0] != 0)
                    {
                        index = adopt (fallback);
                        g[0] = fg[0];
                    }
                    else CFRelease (fallback);
                }
                CFRelease (str);
            }
        }

        CGSize advance {};
        if (c >= 0x20) CTFontGetAdvancesForGlyphs (fonts[index], kCTFontOrientationHorizontal, g, &advance, 1);
        const Glyph result { (int) ((index << 16) | g[0]), (float) advance.width / total };
        cache.emplace (c, result);
        return result;
    }

    size_t adopt (CTFontRef f)     // takes ownership of f
    {
        for (size_t i = 0; i < fonts.size(); ++i)
            if (CFEqual (fonts[i], f)) { CFRelease (f); return i; }
        if (fonts.size() >= 0x7fff) { CFRelease (f); return 0; }
        fonts.push_back (f);
        return fonts.size() - 1;
    }

    static void addElement (void* info, const CGPathElement* e)
    {
        auto& path = *static_cast<juce::Path*> (info);
        const auto* p = e->points;
        switch (e->type)
        {
            case kCGPathElementMoveToPoint:         path.startNewSubPath ((float) p[0].x, (float) -p[0].y); break;
            case kCGPathElementAddLineToPoint:      path.lineTo ((float) p[0].x, (float) -p[0].y); break;
            case kCGPathElementAddQuadCurveToPoint: path.quadraticTo ((float) p[0].x, (float) -p[0].y, (float) p[1].x, (float) -p[1].y); break;
            case kCGPathElementAddCurveToPoint:     path.cubicTo ((float) p[0].x, (float) -p[0].y, (float) p[1].x, (float) -p[1].y, (float) p[2].x, (float) -p[2].y); break;
            case kCGPathElementCloseSubpath:        path.closeSubPath(); break;
            default: break;
        }
    }

    std::mutex lock;
    std::vector<CTFontRef> fonts;                 // [0] is Hiragino; the rest are fallbacks, added as needed
    std::unordered_map<juce::juce_wchar, Glyph> cache;
    float total = 1, ascent = 0.8f;
    CGAffineTransform shape;
};

juce::Typeface::Ptr createMacJapaneseTypeface (bool bold, bool italic)
{
    const char* regular[] = { "HiraginoSans-W3", "HiraKakuProN-W3" };
    const char* heavy[]   = { "HiraginoSans-W6", "HiraKakuProN-W6" };
    for (auto* name : bold ? heavy : regular)
    {
        auto wanted = CFStringCreateWithCString (nullptr, name, kCFStringEncodingUTF8);
        auto font = CTFontCreateWithName (wanted, JapaneseTypeface::refSize, nullptr);
        bool found = false;
        if (font != nullptr)
            if (auto got = CTFontCopyPostScriptName (font)) { found = CFStringCompare (got, wanted, 0) == kCFCompareEqualTo; CFRelease (got); }
        CFRelease (wanted);
        if (! found) { if (font != nullptr) CFRelease (font); continue; }   // Core Text gives a stand-in for a missing font
        juce::String family;
        if (auto f = CTFontCopyFamilyName (font)) { family = juce::String::fromCFString (f); CFRelease (f); }
        return new JapaneseTypeface (font, family, juce::String (bold ? "Bold" : "Regular") + (italic ? " Italic" : ""), italic);
    }
    return nullptr;
}
}
#endif

juce::String trf (const juce::String& english, const juce::StringArray& args)
{
    auto out = tr (english);
    for (int i = args.size(); --i >= 0;) out = out.replace ("%" + juce::String (i + 1), args[i]);
    return out;
}

juce::Typeface::Ptr typefaceFor (const juce::Font& f)
{
   #if JUCE_MAC
    if (current() == Japanese && f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
        return createMacJapaneseTypeface (f.isBold(), f.isItalic());
   #endif
    juce::ignoreUnused (f);
    return nullptr;
}
}


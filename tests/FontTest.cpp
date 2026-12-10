// Draws letters, digits and Japanese in both interface languages, with this platform's own renderer (Core Graphics on
// macOS) and with JUCE's software renderer, and checks the ink has the right shape: "l" tall and thin, "." a small dot,
// "-" wide and flat. v2.7.1 on macOS drew every Latin character two places along in Japanese ("l" came out as "n").
#include <juce_gui_basics/juce_gui_basics.h>
#include "../Source/I18n.h"
#include <climits>
#include <cstdio>
#if JUCE_MAC
 #include <CoreText/CoreText.h>

// for the CI log: how Core Text maps a few characters in Hiragino (glyph from the font object, and the font + glyph
// a Core Text line uses)
static void describeHiragino()
{
    auto font = CTFontCreateWithName (CFSTR ("HiraginoSans-W3"), 100, nullptr);
    for (UniChar ch : { (UniChar) 'l', (UniChar) '.', (UniChar) 0x3042 })
    {
        CGGlyph direct = 0;
        CTFontGetGlyphsForCharacters (font, &ch, &direct, 1);
        auto str = CFStringCreateWithCharacters (nullptr, &ch, 1);
        const void* keys[] = { kCTFontAttributeName };
        const void* values[] = { font };
        auto atts = CFDictionaryCreate (nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        auto text = CFAttributedStringCreate (nullptr, str, atts);
        auto line = CTLineCreateWithAttributedString (text);
        auto runs = CTLineGetGlyphRuns (line);
        juce::String runInfo;
        for (CFIndex i = 0; i < CFArrayGetCount (runs); ++i)
        {
            auto run = (CTRunRef) CFArrayGetValueAtIndex (runs, i);
            auto rf = (CTFontRef) CFDictionaryGetValue (CTRunGetAttributes (run), kCTFontAttributeName);
            CGGlyph g = 0;
            CTRunGetGlyphs (run, CFRangeMake (0, 1), &g);
            auto ps = CTFontCopyPostScriptName (rf);
            runInfo << " run font " << juce::String::fromCFString (ps) << " glyph " << (int) g;
            CFRelease (ps);
        }
        std::printf ("  U+%04X: font object glyph %d,%s\n", (unsigned) ch, (int) direct, runInfo.toRawUTF8());
        CFRelease (line); CFRelease (text); CFRelease (atts); CFRelease (str);
    }
    CFRelease (font);
}
#endif

using namespace juce;

static int failures = 0;
#define CHECK(c, msg) do { if (! (c)) { std::printf ("FAIL: %s\n", msg); ++failures; } } while (0)

// the same hook as ocui::LookAndFeel (PluginEditor.h)
struct TestLookAndFeel : public LookAndFeel_V4
{
    Typeface::Ptr getTypefaceForFont (const Font& f) override
    {
        if (auto t = oc_i18n::typefaceFor (f)) return t;
        return LookAndFeel_V4::getTypefaceForFont (f);
    }
};

static Rectangle<int> ink (const Font& font, const String& text, bool native)
{
    Image img = native ? Image (Image::ARGB, 600, 260, true, NativeImageType())
                       : Image (Image::ARGB, 600, 260, true, SoftwareImageType());
    {
        Graphics g (img);
        g.setColour (Colours::white);
        g.setFont (font);
        g.drawSingleLineText (text, 40, 180);
    }
    int x0 = INT_MAX, y0 = INT_MAX, x1 = -1, y1 = -1;
    for (int y = 0; y < img.getHeight(); ++y)
        for (int x = 0; x < img.getWidth(); ++x)
            if (img.getPixelAt (x, y).getAlpha() > 100) { x0 = jmin (x0, x); y0 = jmin (y0, y); x1 = jmax (x1, x); y1 = jmax (y1, y); }
    return x1 < 0 ? Rectangle<int>() : Rectangle<int> (x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}

struct Shapes { Rectangle<int> l, dot, dash; };

static Shapes measure (const Font& f, bool native) { return { ink (f, "l", native), ink (f, ".", native), ink (f, "-", native) }; }

static bool looksRight (const Shapes& s)
{
    return s.l.getHeight() > 3 * s.l.getWidth()
        && ! s.dot.isEmpty() && s.dot.getWidth() < 30 && s.dot.getHeight() < 30
        && s.dash.getWidth() * 2 > s.dash.getHeight() * 3;
}

static void print (const char* what, const Shapes& s)
{
    std::printf ("  %-34s l %dx%d   . %dx%d   - %dx%d\n", what, s.l.getWidth(), s.l.getHeight(),
                 s.dot.getWidth(), s.dot.getHeight(), s.dash.getWidth(), s.dash.getHeight());
}

int main()
{
    ScopedJuceInitialiser_GUI init;
    TestLookAndFeel lf;
    LookAndFeel::setDefaultLookAndFeel (&lf);
    std::printf ("Japanese font on this computer: \"%s\"\n", oc_i18n::japaneseFont().toRawUTF8());

    for (auto lang : { oc_i18n::English, oc_i18n::Japanese })
    {
        oc_i18n::set (lang);
        const char* langName = lang == oc_i18n::English ? "English" : "Japanese";
        std::printf ("%s, typeface: %s\n", langName, Font (120.0f).getTypefacePtr()->getName().toRawUTF8());
        for (bool native : { true, false })
            for (bool bold : { false, true })
            {
                const Font f (120.0f, bold ? Font::bold : Font::plain);
                const auto s = measure (f, native);
                const auto what = String (langName) + (native ? ", native" : ", software") + (bold ? ", bold" : "");
                print (what.toRawUTF8(), s);
                CHECK (looksRight (s), ("Latin letters have the wrong shapes: " + what).toRawUTF8());

                if (lang == oc_i18n::Japanese && oc_i18n::japaneseFont().isNotEmpty())
                {
                    // a missing character draws the same box every time, so different characters must differ
                    const auto a = ink (f, String (CharPointer_UTF8 ("\xe3\x81\x82")), native);           // hiragana a
                    const auto k = ink (f, String (CharPointer_UTF8 ("\xe3\x82\xa2")), native);           // katakana a
                    const auto kanji = ink (f, String (CharPointer_UTF8 ("\xe9\x8c\xb2")), native);       // "record"
                    CHECK (! a.isEmpty() && a.getHeight() > 50 && a != k && a != kanji && k != kanji,
                           ("Japanese characters missing: " + what).toRawUTF8());
                }
            }
    }

   #if JUCE_MAC
    describeHiragino();
    // for the record: what v2.7.1 did (Hiragino named as the default font). Not a failure either way.
    {
        oc_i18n::set (oc_i18n::English);
        LookAndFeel_V4 stock;
        LookAndFeel::setDefaultLookAndFeel (&stock);
        stock.setDefaultSansSerifTypefaceName ("Hiragino Sans");
        Typeface::clearTypefaceCache();
        const auto s = measure (Font (120.0f), true);
        print ("v2.7.1 way (Hiragino as default)", s);
        std::printf ("  -> %s\n", looksRight (s) ? "looks right on this Mac" : "WRONG LETTERS (the bug this test guards against)");
        LookAndFeel::setDefaultLookAndFeel (&lf);
    }
   #endif

    oc_i18n::set (oc_i18n::English);
    LookAndFeel::setDefaultLookAndFeel (nullptr);
    Typeface::clearTypefaceCache();
    std::printf ("\n%s (%d failures)\n", failures ? "FAILED" : "ALL FONT TESTS OK", failures);
    return failures ? 1 : 0;
}

// Draws letters, digits and Japanese in English and then in Japanese, as a user switching language does, with this
// platform's own renderer (Core Graphics on macOS) and with JUCE's software renderer, and checks the ink has the right
// shape: "l" tall and thin, "." a small dot, "-" wide and flat. In v2.7.1, text already drawn in English was drawn with
// stale glyph numbers after switching to Japanese (see flushGlyphLayoutCaches in I18n.cpp); on macOS "l" came out as "n".
#include <juce_gui_basics/juce_gui_basics.h>
#include "../Source/I18n.h"
#include <climits>
#include <cstdio>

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
    return s.l.getHeight() > 3 * s.l.getWidth() && s.l.getWidth() >= 6     // not a hairline weight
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

               #if JUCE_MAC
                if (bold) CHECK (s.l.getWidth() > measure (Font (120.0f), native).l.getWidth(), ("bold is heavier than regular: " + what).toRawUTF8());
               #endif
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


    oc_i18n::set (oc_i18n::English);
    LookAndFeel::setDefaultLookAndFeel (nullptr);
    Typeface::clearTypefaceCache();
    std::printf ("\n%s (%d failures)\n", failures ? "FAILED" : "ALL FONT TESTS OK", failures);
    return failures ? 1 : 0;
}

#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

// Interface language. Strings are translated when they are drawn (buttons, labels, menus, tooltips), so most of the
// code keeps plain English; text that is painted directly or put together from pieces calls oc_i18n::tr().
namespace oc_i18n
{
enum Language { English = 0, Japanese = 1 };
Language current();
void set (Language l);            // also picks a font that has the language's characters
juce::String tr (const juce::String& english);
// tr() for text with names in it: "%1", "%2"... in the English (and in the translation) are replaced by args, in order
juce::String trf (const juce::String& english, const juce::StringArray& args);
// The typeface to draw a font with in the current language, or nullptr for JUCE's usual choice (any LookAndFeel used
// as the default must ask this first in getTypefaceForFont). Only macOS in Japanese mode needs one: see I18n.cpp.
juce::Typeface::Ptr typefaceFor (const juce::Font&);
juce::String japaneseFont();      // the font used for Japanese on this computer ("" if none is installed)
Language fromSetting (const juce::String& s);
}

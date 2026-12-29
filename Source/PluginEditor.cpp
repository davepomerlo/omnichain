#include "PluginEditor.h"
#include <array>
#include <map>
#if JucePlugin_Build_Standalone
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

using namespace juce;
using oc_i18n::tr;

// preset tags have their own translations ("tag:Delay"), so a slot showing the Delay effect keeps its English name
static String tagLabel (const String& tag)
{
    const auto t = tr ("tag:" + tag);
    return t.startsWith ("tag:") ? tag : t;
}

// =====================================================================================
namespace ocui
{
namespace
{
struct Theme { const char* name; uint32 c[8]; };
const Theme kThemes[] = {
    { "Graphite",      { 0xff111318, 0xff1a1d25, 0xff20242d, 0xff272c37, 0xff2b303b, 0xff3a404d, 0xffe6e9ef, 0xff8b93a5 } },
    { "Midnight",      { 0xff0a0f1e, 0xff111a31, 0xff16203b, 0xff1d2a4a, 0xff243152, 0xff334166, 0xffe8edfa, 0xff8f9cc0 } },
    { "Tweed",         { 0xff15100c, 0xff1f1812, 0xff2a2018, 0xff33271d, 0xff3b2f23, 0xff524333, 0xfff4e7d1, 0xffaa987f } },
    { "High contrast", { 0xff000000, 0xff060606, 0xff141414, 0xff1e1e1e, 0xff2a2a2a, 0xff555555, 0xffffffff, 0xffd0d0d0 } },
};
int themeNow = 0;
}

StringArray themeNames() { StringArray a; for (const auto& t : kThemes) a.add (t.name); return a; }
int currentTheme() { return themeNow; }
int savedTheme() { return jlimit (0, (int) std::size (kThemes) - 1, OmniChainProcessor::getGlobalSetting ("theme").getIntValue()); }

void setTheme (int t)
{
    themeNow = jlimit (0, (int) std::size (kThemes) - 1, t);
    const auto& c = kThemes[themeNow].c;
    bg0 = Colour (c[0]); bg1 = Colour (c[1]); card = Colour (c[2]); cardHi = Colour (c[3]);
    knobBody = Colour (c[4]); track = Colour (c[5]); text = Colour (c[6]); textDim = Colour (c[7]);
}

LookAndFeel::LookAndFeel() { refreshColours(); }

void LookAndFeel::refreshColours()
{
    setColour (ComboBox::backgroundColourId, knobBody);
    setColour (ComboBox::textColourId, text);
    setColour (ComboBox::outlineColourId, Colours::transparentBlack);
    setColour (ComboBox::arrowColourId, textDim);
    setColour (PopupMenu::backgroundColourId, bg1.interpolatedWith (card, 0.4f));
    setColour (PopupMenu::textColourId, text);
    setColour (PopupMenu::headerTextColourId, textDim.brighter (0.2f));
    setColour (PopupMenu::highlightedBackgroundColourId, track.interpolatedWith (Colour (0xff4a5a80), 0.4f));
    setColour (PopupMenu::highlightedTextColourId, Colours::white);
    setColour (TextButton::buttonColourId, knobBody);
    setColour (TextButton::textColourOffId, text);
    setColour (TextButton::textColourOnId, text);
    setColour (Label::textColourId, text);
    setColour (BubbleComponent::backgroundColourId, bg0.withAlpha (0.94f));
    setColour (BubbleComponent::outlineColourId, track);
    setColour (TooltipWindow::backgroundColourId, bg0.withAlpha (0.94f));
    setColour (TooltipWindow::textColourId, text);
    setColour (AlertWindow::backgroundColourId, bg1.interpolatedWith (card, 0.4f));
    setColour (AlertWindow::textColourId, text);
    setColour (TextEditor::backgroundColourId, knobBody);
    setColour (TextEditor::textColourId, text);
}

SharedLookAndFeel::SharedLookAndFeel()
{
    juce::LookAndFeel::setDefaultLookAndFeel (this);
    static bool first = true;                                   // the saved language once; after that, whatever is current
    oc_i18n::set (first ? oc_i18n::fromSetting (OmniChainProcessor::getGlobalSetting ("language")) : oc_i18n::current());
    setTheme (first ? savedTheme() : currentTheme());
    refreshColours();
    first = false;
}

SharedLookAndFeel::~SharedLookAndFeel()
{
    if (&juce::LookAndFeel::getDefaultLookAndFeel() == this) juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    Typeface::clearTypefaceCache();
}

void LookAndFeel::drawButtonText (Graphics& g, TextButton& button, bool, bool)
{
    Font font (getTextButtonFont (button, button.getHeight()));
    g.setFont (font);
    g.setColour (button.findColour (button.getToggleState() ? TextButton::textColourOnId : TextButton::textColourOffId).withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.5f));
    const int yIndent = jmin (4, button.proportionOfHeight (0.3f));
    const int cornerSize = jmin (button.getHeight(), button.getWidth()) / 2;
    const int fontHeight = roundToInt (font.getHeight() * 0.6f);
    const int leftIndent  = jmin (fontHeight, 2 + cornerSize / (button.isConnectedOnLeft() ? 4 : 2));
    const int rightIndent = jmin (fontHeight, 2 + cornerSize / (button.isConnectedOnRight() ? 4 : 2));
    const int textWidth = button.getWidth() - leftIndent - rightIndent;
    if (textWidth > 0)
        g.drawFittedText ((bool) button.getProperties().getWithDefault ("noTr", false) ? button.getButtonText() : tr (button.getButtonText()), leftIndent, yIndent, textWidth, button.getHeight() - yIndent * 2, Justification::centred, 2, 0.7f);
}

void LookAndFeel::drawLabel (Graphics& g, Label& label)
{
    g.fillAll (label.findColour (Label::backgroundColourId));
    if (! label.isBeingEdited())
    {
        const auto alpha = label.isEnabled() ? 1.0f : 0.5f;
        const Font font (getLabelFont (label));
        g.setColour (label.findColour (Label::textColourId).withMultipliedAlpha (alpha));
        g.setFont (font);
        auto textArea = getLabelBorderSize (label).subtractedFrom (label.getLocalBounds());
        auto* box = dynamic_cast<ComboBox*> (label.getParentComponent());
        const bool keep = (bool) label.getProperties().getWithDefault ("noTr", false) || (box != nullptr && (bool) box->getProperties().getWithDefault ("noTr", false));
        g.drawFittedText (keep ? label.getText() : tr (label.getText()), textArea, label.getJustificationType(),
                          jmax (1, (int) ((float) textArea.getHeight() / font.getHeight())), label.getMinimumHorizontalScale());
        g.setColour (label.findColour (Label::outlineColourId).withMultipliedAlpha (alpha));
    }
    else if (label.isEnabled())
        g.setColour (label.findColour (Label::outlineColourId));
    g.drawRect (label.getLocalBounds());
}

void LookAndFeel::drawPopupMenuItem (Graphics& g, const Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted, bool isTicked, bool hasSubMenu,
                                     const String& t, const String& shortcut, const Drawable* icon, const Colour* textColour)
{
    LookAndFeel_V4::drawPopupMenuItem (g, area, isSeparator, isActive, isHighlighted, isTicked, hasSubMenu, tr (t), shortcut, icon, textColour);
}

void LookAndFeel::drawPopupMenuSectionHeader (Graphics& g, const Rectangle<int>& area, const String& name)
{
    LookAndFeel_V4::drawPopupMenuSectionHeader (g, area, tr (name));
}

void LookAndFeel::getIdealPopupMenuItemSize (const String& t, bool isSeparator, int standardHeight, int& w, int& h)
{
    LookAndFeel_V4::getIdealPopupMenuItemSize (tr (t), isSeparator, standardHeight, w, h);
}

Rectangle<int> LookAndFeel::getTooltipBounds (const String& tip, Point<int> pos, Rectangle<int> parent)
{
    return LookAndFeel_V4::getTooltipBounds (tr (tip), pos, parent);
}

void LookAndFeel::drawTooltip (Graphics& g, const String& t, int w, int h)
{
    LookAndFeel_V4::drawTooltip (g, tr (t), w, h);
}

void LookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float start, float end, Slider& s)
{
    const auto accent = s.findColour (Slider::rotarySliderFillColourId);
    const float r = jmin (w, h) * 0.5f - 3.0f;
    const float cx = (float) x + (float) w * 0.5f, cy = (float) y + (float) h * 0.5f;
    const float ang = start + pos * (end - start);
    const bool bipolar = (bool) s.getProperties().getWithDefault ("bipolar", false);

    Path trackP; trackP.addCentredArc (cx, cy, r, r, 0.0f, start, end, true);
    g.setColour (track); g.strokePath (trackP, PathStrokeType (3.5f, PathStrokeType::curved, PathStrokeType::rounded));

    const float from = bipolar ? (start + end) * 0.5f : start;
    Path valP; valP.addCentredArc (cx, cy, r, r, 0.0f, jmin (from, ang), jmax (from, ang), true);
    g.setColour (s.isEnabled() ? accent : accent.withSaturation (0.1f));
    g.strokePath (valP, PathStrokeType (3.5f, PathStrokeType::curved, PathStrokeType::rounded));

    // modulation: a thin outer arc shows the range it sweeps, a dot shows where it is now
    if (const float mr = (float) (double) s.getProperties().getWithDefault ("modRange", 0.0); mr > 0.0f && s.isEnabled())
    {
        const Colour modCol (0xffffe066);
        const float a0 = start + jlimit (0.0f, 1.0f, pos - mr) * (end - start), a1 = start + jlimit (0.0f, 1.0f, pos + mr) * (end - start);
        Path mp; mp.addCentredArc (cx, cy, r + 3.0f, r + 3.0f, 0.0f, a0, jmax (a0 + 0.01f, a1), true);
        g.setColour (modCol.withAlpha (0.45f)); g.strokePath (mp, PathStrokeType (1.6f, PathStrokeType::curved, PathStrokeType::rounded));
        const float now = start + jlimit (0.0f, 1.0f, pos + (float) (double) s.getProperties().getWithDefault ("modOfs", 0.0)) * (end - start);
        const float dx = cx + (r + 3.0f) * std::sin (now), dy = cy - (r + 3.0f) * std::cos (now);
        g.setColour (modCol); g.fillEllipse (dx - 2.6f, dy - 2.6f, 5.2f, 5.2f);
    }

    const float br = r - 6.0f;
    ColourGradient grad (knobBody.brighter (0.25f), cx, cy - br, knobBody.darker (0.35f), cx, cy + br, false);
    g.setGradientFill (grad);
    g.fillEllipse (cx - br, cy - br, br * 2, br * 2);
    g.setColour (Colours::black.withAlpha (0.35f));
    g.drawEllipse (cx - br, cy - br, br * 2, br * 2, 1.0f);

    Path ptr;
    ptr.addRoundedRectangle (-1.6f, -br + 3.0f, 3.2f, br * 0.55f, 1.5f);
    g.setColour (text);
    g.fillPath (ptr, AffineTransform::rotation (ang).translated (cx, cy));
}

void LookAndFeel::drawLinearSlider (Graphics& g, int x, int y, int w, int h, float pos, float, float, Slider::SliderStyle, Slider& s)
{
    const auto accent = s.findColour (Slider::trackColourId);
    auto r = Rectangle<float> ((float) x, (float) y + (float) h * 0.5f - 3.0f, (float) w, 6.0f);
    g.setColour (track); g.fillRoundedRectangle (r, 3.0f);
    g.setColour (accent); g.fillRoundedRectangle (r.withRight (pos), 3.0f);
    g.setColour (text); g.fillEllipse (pos - 5.0f, r.getCentreY() - 5.0f, 10.0f, 10.0f);
}

void LookAndFeel::drawComboBox (Graphics& g, int w, int h, bool, int, int, int, int, ComboBox& box)
{
    auto r = Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    g.setColour (box.findColour (ComboBox::backgroundColourId));
    g.fillRoundedRectangle (r, 5.0f);
    if (box.isMouseOver (true)) { g.setColour (Colours::white.withAlpha (0.06f)); g.fillRoundedRectangle (r, 5.0f); }
    Path arrow;
    const float ax = (float) w - 14.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 4, ay - 2, ax + 4, ay - 2, ax, ay + 3);
    g.setColour (box.findColour (ComboBox::arrowColourId));
    g.fillPath (arrow);
}

void LookAndFeel::drawButtonBackground (Graphics& g, Button& b, const Colour&, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    if ((bool) b.getProperties().getWithDefault ("power", false))
    {
        const bool on = ! b.getToggleState(); // toggle = bypassed
        const auto accent = b.findColour (TextButton::buttonOnColourId);
        g.setColour (on ? accent.withAlpha (0.22f) : knobBody);
        g.fillRoundedRectangle (r, 5.0f);
        const float cx = r.getCentreX(), cy = r.getCentreY(), rad = jmin (r.getWidth(), r.getHeight()) * 0.27f;
        Path p; p.addCentredArc (cx, cy, rad, rad, 0.0f, 0.65f, MathConstants<float>::twoPi - 0.65f, true);
        g.setColour (on ? accent : textDim.withAlpha (0.6f));
        g.strokePath (p, PathStrokeType (1.8f, PathStrokeType::curved, PathStrokeType::rounded));
        g.drawLine (cx, cy - rad - 1.5f, cx, cy - 1.0f, 1.8f);
        return;
    }
    const bool on = b.getToggleState() && (b.getClickingTogglesState() || (bool) b.getProperties().getWithDefault ("showOn", false));
    g.setColour ((on ? b.findColour (TextButton::buttonOnColourId) : knobBody).brighter (down ? 0.3f : (over ? 0.15f : 0.0f)));
    g.fillRoundedRectangle (r, 5.0f);
}

Label* LookAndFeel::createSliderTextBox (Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setColour (Label::textColourId, text);
    return l;
}

Knob::Knob()
{
    slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (MathConstants<float>::pi * 1.25f, MathConstants<float>::pi * 2.75f, true);
    slider.setMouseDragSensitivity (180);
    slider.setVelocityModeParameters (0.2, 1, 0.0, true, ModifierKeys::shiftModifier);   // hold Shift while dragging for fine moves
    slider.setPopupDisplayEnabled (true, false, nullptr);
    slider.onValueChange = [this] { value.setText (slider.getTextFromValue (slider.getValue()), dontSendNotification); };
    name.setJustificationType (Justification::centred);
    name.setFont (Font (11.5f, Font::bold));
    name.setColour (Label::textColourId, textDim);
    value.setJustificationType (Justification::centred);
    value.setFont (Font (11.5f));
    name.setMinimumHorizontalScale (0.6f); value.setMinimumHorizontalScale (0.6f);
    name.setInterceptsMouseClicks (false, false);
    value.setEditable (true, false, false);
    value.setTooltip ("Click to type an exact value (units like ms, s, kHz, dB or % are understood)");
    value.setColour (Label::textWhenEditingColourId, text);
    value.setColour (Label::backgroundWhenEditingColourId, bg0);
    value.setColour (Label::outlineWhenEditingColourId, track);
    value.onTextChange = [this]
    {
        const auto t = value.getText().trim();
        double v = slider.getValue();
        const bool ok = parser ? parser (t, v) : (t.containsAnyOf ("0123456789") && (v = slider.getValueFromText (t), true));
        if (ok) slider.setValue (v, sendNotificationSync);
        value.setText (slider.getTextFromValue (slider.getValue()), dontSendNotification);
    };
    addAndMakeVisible (slider); addAndMakeVisible (name); addAndMakeVisible (value);
}

void Knob::resized()
{
    auto r = getLocalBounds();
    name.setBounds (r.removeFromTop (14));
    value.setBounds (r.removeFromBottom (15));
    slider.setBounds (r.reduced (2));
}

void Knob::setAccent (Colour c) { slider.setColour (Slider::rotarySliderFillColourId, c); }
} // namespace ocui

// =====================================================================================
// MIDI learn menu (standalone app and OmniChain MIDI): right-click a knob or button
void enableKnobMenu (OmniChainProcessor& proc, std::function<void()>& hook, int slot, int knob)
{
    auto* pp = &proc;
    const String target = "s" + String (slot + 1) + ".p" + String (knob + 1);
    hook = [pp, slot, knob, target]
    {
        auto& pr = *pp;
        const auto& pi = oc::getInfo (pr.getSlotType (slot)).params[knob];
        if (pi.name == nullptr) return;
        PopupMenu m;
        m.addSectionHeader (pr.describeModTarget (slot, knob));
        if (pi.curve != oc::Curve::Choice)
            for (int i = 0; i < oc::Engine::kNumMods; ++i)
            {
                const auto d = pr.getMod (i);
                int on = -1; for (int t = 0; t < 2; ++t) if (d.tSlot[t] == slot && d.tKnob[t] == knob) on = t;
                const String what = d.source == 0 ? String ("off") : String (OmniChainProcessor::kModSources[d.source]);
                if (on >= 0) m.addItem (200 + i, "Stop Mod " + String (i + 1) + " (" + what + ") moving this knob");
                else m.addItem (100 + i, "Modulate with Mod " + String (i + 1) + " (" + (d.source == 0 ? String ("starts as a slow LFO") : what) + ")");
            }
        else m.addItem (-1, "(switches can't be modulated)", false);
        if (pr.usesMidi())
        {
            m.addSeparator();
            const int idx = pr.midiMap.indexForTarget (target);
            if (idx >= 0) { m.addItem (1, oc_i18n::trf ("MIDI learn again (now: %1)", { MidiMap::describeSource (pr.midiMap.bindings.getReference (idx)) })); m.addItem (2, "Forget this MIDI mapping"); }
            else m.addItem (1, "MIDI learn: move an expression pedal or knob");
        }
        m.showMenuAsync (PopupMenu::Options(), [pp, slot, knob, target] (int r)
        {
            if (r == 1) pp->startMidiLearn (target);
            else if (r == 2) pp->forgetMidi (target);
            else if (r >= 100 && r < 100 + oc::Engine::kNumMods)
            {
                auto d = pp->getMod (r - 100);
                const int t = d.tSlot[0] < 0 ? 0 : (d.tSlot[1] < 0 ? 1 : 1);   // first free target, else the second
                d.tSlot[t] = slot; d.tKnob[t] = knob; d.depth[t] = 0.25f;
                if (d.source == 0) { d.source = 1; d.shape = 0; d.sync = 0; d.rateHz = 0.5f; }
                pp->setMod (r - 100, d);
                pp->historyTick (true);
            }
            else if (r >= 200 && r < 200 + oc::Engine::kNumMods)
            {
                auto d = pp->getMod (r - 200);
                for (int t = 0; t < 2; ++t) if (d.tSlot[t] == slot && d.tKnob[t] == knob) d.tSlot[t] = -1;
                if (d.tSlot[0] < 0 && d.tSlot[1] < 0) d.source = 0;
                pp->setMod (r - 200, d);
                pp->historyTick (true);
            }
        });
    };
}

void enableMidiLearn (OmniChainProcessor& proc, std::function<void()>& hook, String target)
{
    if (! proc.usesMidi()) return;
    auto* pp = &proc;
    hook = [pp, target]
    {
        auto& pr = *pp;
        const int idx = pr.midiMap.indexForTarget (target);
        const auto kind = MidiMap::kindOf (target);
        PopupMenu m;
        m.addSectionHeader (pr.describeMidiTarget (target));
        if (idx >= 0)
        {
            const auto& b = pr.midiMap.bindings.getReference (idx);
            m.addItem (1, oc_i18n::trf ("MIDI learn again (now: %1)", { MidiMap::describeSource (b) }));
            if (kind != MidiTargetKind::Continuous && b.source != MidiBinding::Program)
                m.addItem (3, "Latching pedal (sends on / off on alternate presses)", true, b.latching);
            m.addItem (2, "Forget this MIDI mapping");
        }
        else
            m.addItem (1, kind == MidiTargetKind::Continuous ? "MIDI learn: move an expression pedal or knob" : "MIDI learn: press a footswitch");
        m.showMenuAsync (PopupMenu::Options(), [pp, target] (int r)
        {
            if (r == 1) pp->startMidiLearn (target);
            else if (r == 2) pp->forgetMidi (target);
            else if (r == 3)
            {
                const int i = pp->midiMap.indexForTarget (target);
                if (i >= 0) { auto& b = pp->midiMap.bindings.getReference (i); b.latching = ! b.latching; b.last = -1.0f; pp->saveMidiMap(); }
            }
        });
    };
}

// =====================================================================================
SlotCard::SlotCard (OmniChainProcessor& p, OmniChainPanel& e, int i) : proc (p), editor (e), index (i)
{
    typeBox.getProperties().set ("noTr", true);
    typeBox.addItem (oc::getInfo (0).name, 1);
    for (int c = 1; c < oc::NumCategories; ++c)
    {
        typeBox.addSectionHeading (oc::categoryName ((oc::Category) c));
        for (int t = 1; t < oc::NumEffectTypes; ++t)
            if (oc::getInfo (t).category == c) typeBox.addItem (oc::getInfo (t).name, t + 1);
    }
    typeBox.setTooltip ("Choose the effect for this slot");
    typeBox.onChange = [this]
    {
        const int id = typeBox.getSelectedId();
        if (id > 0 && id - 1 != proc.getSlotType (index))
        {
            proc.setSlotType (index, id - 1, true);
            if (oc::typeUsesResource (id - 1)) showLoadMenu();
        }
    };
    addAndMakeVisible (typeBox);

    power.setClickingTogglesState (true);
    power.getProperties().set ("power", true);
    power.setTooltip ("Bypass on / off");
    addAndMakeVisible (power);
    for (auto* b : { &left, &right })
    {
        b->setTooltip (b == &left ? "Move earlier in the chain" : "Move later in the chain");
        addAndMakeVisible (*b);
    }
    left.onClick  = [this] { if (index > 0) proc.moveSlot (index, index - 1); };
    right.onClick = [this] { if (index < oc::kNumSlots - 1) proc.moveSlot (index, index + 1); };

    blurb.setFont (Font (11.0f));
    blurb.setColour (Label::textColourId, ocui::textDim);
    blurb.setJustificationType (Justification::centredLeft);
    blurb.setMinimumHorizontalScale (0.75f);
    blurb.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (blurb);

    fileLabel.setFont (Font (11.5f, Font::bold));
    fileLabel.setJustificationType (Justification::centredLeft);
    fileLabel.setMinimumHorizontalScale (0.6f);
    fileLabel.setInterceptsMouseClicks (false, false);
    addChildComponent (fileLabel);
    loadBtn.setTooltip ("Pick from the factory library or load your own file (you can also drag a file onto this slot)");
    filePrev.setTooltip ("Previous file in the same folder");
    fileNext.setTooltip ("Next file in the same folder");
    loadBtn.onClick = [this] { showLoadMenu(); };
    filePrev.onClick = [this] { proc.stepSlotFile (index, -1); };
    fileNext.onClick = [this] { proc.stepSlotFile (index, 1); };
    for (auto* b : { &loadBtn, &filePrev, &fileNext }) addChildComponent (*b);
    looperPanel = std::make_unique<LooperPanel> (proc, index);
    addChildComponent (*looperPanel);
    matchPanel = std::make_unique<ToneMatchPanel> (proc, index);
    addChildComponent (*matchPanel);
    micPanel = std::make_unique<MicPanel> (proc, index);
    addChildComponent (*micPanel);
    delayBar = std::make_unique<DelayBar> (proc, index);
    addChildComponent (*delayBar);

    for (auto* s : { &mix, &level })
    {
        s->setSliderStyle (Slider::LinearHorizontal);
        s->setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
        s->setPopupDisplayEnabled (true, false, nullptr);
        addAndMakeVisible (*s);
    }
    mix.setDoubleClickReturnValue (true, 100.0);
    level.setDoubleClickReturnValue (true, 0.0);
    for (auto* l : { &mixLabel, &levelLabel })
    {
        l->setFont (Font (11.0f, Font::bold));
        l->setColour (Label::textColourId, ocui::textDim);
        l->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (*l);
    }
    mix.onValueChange = [this] { updateMixLabel(); };
    level.onValueChange = [this] { levelLabel.setText ("LEVEL " + level.getTextFromValue (level.getValue()), dontSendNotification); };

    auto& st = proc.apvts;
    for (int k = 0; k < oc::kParamsPerSlot; ++k)
    {
        addAndMakeVisible (knobs[k]);
        knobAtt[k] = std::make_unique<SA> (st, OmniChainProcessor::pid (index, "p" + String (k + 1)), knobs[k].slider);
    }
    const String sl = "s" + String (index + 1);
    for (int k = 0; k < oc::kParamsPerSlot; ++k) enableKnobMenu (proc, knobs[k].slider.onRightClick, index, k);
    enableMidiLearn (proc, power.onRightClick, sl + ".byp");
    mixAtt = std::make_unique<SA> (st, OmniChainProcessor::pid (index, "mix"), mix);
    levelAtt = std::make_unique<SA> (st, OmniChainProcessor::pid (index, "lvl"), level);
    powerAtt = std::make_unique<BA> (st, OmniChainProcessor::pid (index, "byp"), power);
    mix.onValueChange(); level.onValueChange();
    refresh();
}

SlotCard::~SlotCard() = default;

void SlotCard::rebuildForType (int type)
{
    shownType = type;
    const auto& info = oc::getInfo (type);
    accent = Colour (0xff000000 | oc::categoryColour (info.category));
    typeBox.setSelectedId (type + 1, dontSendNotification);
    blurb.setText (info.blurb, dontSendNotification);
    const bool empty = type == oc::FxNone;
    const bool usesFile = oc::typeUsesResource (type);
    blurb.setVisible (! usesFile && type != oc::FxDelay);
    delayBar->setVisible (type == oc::FxDelay);
    for (Component* c : { (Component*) &fileLabel, (Component*) &loadBtn, (Component*) &filePrev, (Component*) &fileNext }) c->setVisible (usesFile);
    shownFileText = "\x01";
    looperPanel->setVisible (type == oc::FxLooper);
    matchPanel->setVisible (type == oc::FxToneMatch);
    micPanel->setVisible (type == oc::FxMicRoom);
    for (int k = 0; k < oc::kParamsPerSlot; ++k)
    {
        const auto& pi = info.params[k];
        auto& kn = knobs[k];
        kn.setVisible (pi.name != nullptr && ! (type == oc::FxLooper && (k == 0 || k == 6)) && ! (type == oc::FxMicRoom && (k == 1 || k == 2 || k == 4)));
        if (pi.name == nullptr) continue;
        kn.name.setText (String (pi.name).toUpperCase(), dontSendNotification);
        kn.setAccent (accent);
        kn.slider.getProperties().set ("bipolar", pi.min < 0.0f && pi.max > 0.0f && std::abs (pi.min + pi.max) < 1.0e-3f);
        kn.slider.setDoubleClickReturnValue (true, oc::paramToNorm (pi, pi.def));
        kn.slider.setTooltip (String (pi.name) + "  (Shift-drag for fine moves, double-click to reset, click the value below to type one)");
        kn.parser = [type, k] (const String& t, double& out)
        {
            const auto& p2 = oc::getInfo (type).params[k];
            float real = 0.0f;
            if (! oc::parseParam (p2, t.toStdString(), real)) return false;
            out = oc::paramToNorm (p2, real);
            return true;
        };
        kn.value.setText (kn.slider.getTextFromValue (kn.slider.getValue()), dontSendNotification);
        kn.slider.repaint();
    }
    mix.setDoubleClickReturnValue (true, info.defaultMix * 100.0);
    for (auto* s : { &mix, &level }) { s->setVisible (! empty); s->setColour (Slider::trackColourId, accent); }
    mixLabel.setVisible (! empty); levelLabel.setVisible (! empty);
    updateMixLabel();
    power.setColour (TextButton::buttonOnColourId, accent);
    power.setVisible (! empty);
    resized();
    repaint();
}

// Kill dry turns the Mix slider into the effect's level ("WET"); the tooltip also says how bypass treats its tail.
void SlotCard::updateMixLabel()
{
    const bool kd = proc.param (index, "kd")->getValue() > 0.5f;
    const int tail = roundToInt (proc.param (index, "tail")->getValue() * 2.0f);
    mixLabel.setText (String (kd ? "WET " : "MIX ") + mix.getTextFromValue (mix.getValue()) + (kd ? "  " + tr ("(DRY OFF)") : String()), dontSendNotification);
    mixLabel.setColour (Label::textColourId, kd ? accent.brighter (0.3f) : ocui::textDim);
    String tip = kd ? tr ("Kill dry is on: only the effect passes this slot, Mix sets its level.") : tr ("Wet / dry balance of this effect.");
    if (oc::typeHasTails (shownType))
        tip << "\n" << tr (tail == 1 ? "Switching it off lets the tail ring out." : tail == 2 ? "Switching it off cuts the tail at once."
                                                                                     : "Switching it off follows More > Delay & reverb trails after bypass.");
    tip << "\n" << tr ("Right-click the slot header to change.");
    mix.setTooltip (tip);
    shownKd = kd; shownTail = tail;
}

void SlotCard::refresh()
{
    if ((proc.param (index, "kd")->getValue() > 0.5f) != shownKd || roundToInt (proc.param (index, "tail")->getValue() * 2.0f) != shownTail) updateMixLabel();
    {
        const auto rt = proc.getRouting();
        const int lane = (rt.parallel && index >= rt.split && index < rt.merge) ? (int) ((rt.lanes >> index) & 1u) : -1;
        if (lane != shownLane) { shownLane = lane; resized(); repaint(); }
    }
    const int t = proc.getSlotType (index);
    if (t != shownType) rebuildForType (t);
    if (oc::typeUsesResource (t))
    {
        const int waiting = editor.getNewDownloadCount();
        if (waiting != shownInbox)
        {
            shownInbox = waiting;
            loadBtn.setColour (TextButton::buttonColourId, waiting > 0 ? Colour (0xff3f6fd1) : ocui::knobBody);
            loadBtn.setTooltip (waiting > 0 ? String (waiting) + " new download" + (waiting == 1 ? "" : "s") + " ready to import: click Load"
                                            : "Pick from the factory library or your own files, browse TONE3000, or import downloads (you can also drag a file onto this slot)");
        }
        int sev = 0;
        const auto txt = t3kStatus.isNotEmpty() ? t3kStatus : proc.getSlotFileText (index, sev);
        if (txt != shownFileText)
        {
            shownFileText = txt;
            fileLabel.setText (txt, dontSendNotification);
            fileLabel.setTooltip (proc.getSlotFile (index).getFullPathName());
            fileLabel.setColour (Label::textColourId, sev == 2 ? Colour (0xffff6b6b) : (sev == 1 ? Colour (0xffffc94d) : ocui::text));
        }
    }

    if (t == oc::FxHarmony)
    {
        // what Smart Harmony hears and plays, in place of its description while you play
        const float note = proc.engine.getSlotStatus (index, 0);
        static const char* names[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        auto nm = [] (int m) { return String (names[((m % 12) + 12) % 12]) + String (m / 12 - 1); };
        String txt = oc::getInfo (t).blurb;
        if (note > 0.0f)
        {
            const int m = (int) std::lround (note);
            txt = oc_i18n::trf ("Hearing %1", { nm (m) });
            for (int k = 0; k < 2; ++k)
                if (oc::getInfo (t).params[2 + k].name != nullptr && knobs[2 + k].slider.getValue() > 0.001)
                    txt << "   " << oc_i18n::trf ("Voice %1: %2", { String (k + 1), nm (m + (int) std::lround (proc.engine.getSlotStatus (index, 1 + k))) });
        }
        if (txt != blurb.getText()) blurb.setText (txt, dontSendNotification);
    }

    // dim the free-running rate/time knob while tempo sync is active
    int syncIdx = -1;
    if (t == oc::FxDelay) syncIdx = 1; else if (t == oc::FxFlanger) syncIdx = 5; else if (t == oc::FxTremolo) syncIdx = 4;
    const bool synced = syncIdx >= 0 && knobs[syncIdx].slider.getValue() > 0.001;
    const float alpha = synced ? 0.35f : 1.0f;
    if (std::abs (knobs[0].getAlpha() - alpha) > 0.01f) knobs[0].setAlpha (alpha);

    const float m = proc.engine.getSlotMeter (index);
    if (std::abs (m - meter) > 0.01f) { meter = m; repaint (headerArea().withTrimmedTop (31)); }

    // modulation ring on knobs that a modulator moves
    float range[oc::kParamsPerSlot] = {};
    for (auto& md : proc.engine.mods)
        if (md.source.load() != oc::Engine::ModOff)
            for (int t = 0; t < oc::Engine::kModTargets; ++t)
                if (md.tSlot[t].load() == index && isPositiveAndBelow (md.tKnob[t].load(), oc::kParamsPerSlot)) range[md.tKnob[t].load()] += std::abs (md.depth[t].load());
    for (int k = 0; k < oc::kParamsPerSlot; ++k)
    {
        auto& props = knobs[k].slider.getProperties();
        const float ofs = range[k] > 0.0f ? proc.engine.getModOffset (index, k) : 0.0f;
        if (std::abs ((float) (double) props.getWithDefault ("modRange", 0.0) - range[k]) > 1.0e-4f || std::abs ((float) (double) props.getWithDefault ("modOfs", 0.0) - ofs) > 0.003f)
        {
            props.set ("modRange", range[k]); props.set ("modOfs", ofs);
            knobs[k].slider.repaint();
        }
    }
}

void SlotCard::resized()
{
    auto r = getLocalBounds().reduced (6, 0);
    auto h = r.removeFromTop (34).reduced (0, 5);
    h.removeFromLeft (26);
    power.setBounds (h.removeFromRight (26));
    h.removeFromRight (4);
    right.setBounds (h.removeFromRight (20));
    left.setBounds (h.removeFromRight (20));
    h.removeFromRight (4);
    typeBox.setBounds (h);
    {
        auto row = r.removeFromTop (22).reduced (2, 1);
        if (shownLane >= 0) row.removeFromRight (54);                          // room for the PATH A / B tag
        blurb.setBounds (row);
        delayBar->setBounds (row);
        fileNext.setBounds (row.removeFromRight (20));
        filePrev.setBounds (row.removeFromRight (20));
        row.removeFromRight (3);
        loadBtn.setBounds (row.removeFromRight (46));
        fileLabel.setBounds (row.withTrimmedRight (4));
    }
    auto bottom = r.removeFromBottom (36).reduced (2, 2);
    auto bl = bottom.removeFromLeft (bottom.getWidth() / 2).reduced (2, 0);
    auto br = bottom.reduced (2, 0);
    mixLabel.setBounds (bl.removeFromTop (14)); mix.setBounds (bl);
    levelLabel.setBounds (br.removeFromTop (14)); level.setBounds (br);
    r.removeFromTop (2);
    if (shownType == oc::FxLooper)
    {
        // looper: transport panel on top, its six settings in one row underneath (Mode / Footswitch stay automatable)
        looperPanel->setBounds (r.removeFromTop (92).reduced (0, 2));
        const int order[6] = { 1, 2, 3, 4, 5, 7 };
        const int cw6 = r.getWidth() / 6;
        for (int j = 0; j < 6; ++j) knobs[order[j]].setBounds (r.getX() + j * cw6, r.getY() + 4, cw6, r.getHeight() - 4);
        return;
    }
    if (shownType == oc::FxMicRoom)
    {
        // Mic & Room: drag the mics on the speaker (Position, Position 2, Distance); the other five knobs in a row
        micPanel->setBounds (r.removeFromTop (92).reduced (0, 2));
        const int order[5] = { 0, 3, 5, 6, 7 };
        const int cw5 = r.getWidth() / 5;
        for (int j = 0; j < 5; ++j) knobs[order[j]].setBounds (r.getX() + j * cw5, r.getY() + 4, cw5, r.getHeight() - 4);
        return;
    }
    if (shownType == oc::FxToneMatch)
    {
        // Tone Match: curves and learn buttons on top, its six knobs in one row underneath
        matchPanel->setBounds (r.removeFromTop (92).reduced (0, 2));
        const int cw6 = r.getWidth() / 6;
        for (int j = 0; j < 6; ++j) knobs[j].setBounds (r.getX() + j * cw6, r.getY() + 4, cw6, r.getHeight() - 4);
        return;
    }
    // effects with 7 or 8 knobs use a 4-column grid; the rest keep the roomier 3 columns
    const auto& inf = oc::getInfo (shownType < 0 ? 0 : shownType);
    const int cols = (inf.params[6].name != nullptr || inf.params[7].name != nullptr) ? 4 : 3;
    const int cw = r.getWidth() / cols, ch = r.getHeight() / 2;
    for (int k = 0; k < oc::kParamsPerSlot; ++k)
        knobs[k].setBounds (r.getX() + (k % cols) * cw, r.getY() + (k / cols) * ch, cw, ch);
}

void SlotCard::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    const bool empty = shownType == oc::FxNone;
    g.setColour (empty ? ocui::card.darker (0.25f) : ocui::card);
    g.fillRoundedRectangle (r, 10.0f);

    auto head = r.removeFromTop (34.0f);
    Path hp; hp.addRoundedRectangle (head.getX(), head.getY(), head.getWidth(), head.getHeight(), 10.0f, 10.0f, true, true, false, false);
    g.setColour (accent.withAlpha (empty ? 0.06f : 0.16f));
    g.fillPath (hp);

    // meter strip under the header
    g.setColour (ocui::track.withAlpha (0.6f));
    g.fillRect (head.getX() + 8, head.getBottom() - 2.0f, head.getWidth() - 16, 2.0f);
    if (! empty && meter > 0.0f)
    {
        g.setColour (accent);
        g.fillRect (head.getX() + 8, head.getBottom() - 2.0f, (head.getWidth() - 16) * jlimit (0.0f, 1.0f, meter), 2.0f);
    }

    // parallel routing: a coloured edge and an A / B tag for slots in path A or B
    if (shownLane >= 0)
    {
        const Colour lc = shownLane == 0 ? Colour (0xff4f9dff) : Colour (0xffffa94d);
        g.setColour (lc.withAlpha (0.85f));
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.5f), 10.0f, 2.0f);
        auto tag = Rectangle<float> (head.getRight() - 54.0f, head.getBottom() + 4.0f, 46.0f, 14.0f);
        g.fillRoundedRectangle (tag, 4.0f);
        g.setColour (Colours::black.withAlpha (0.85f));
        g.setFont (Font (10.0f, Font::bold));
        g.drawText (tr (shownLane == 0 ? "PATH A" : "PATH B"), tag, Justification::centred);
    }

    // slot number badge
    auto badge = Rectangle<float> (head.getX() + 7, head.getCentreY() - 10, 20, 20);
    g.setColour (empty ? ocui::track : accent);
    g.fillEllipse (badge);
    g.setColour (empty ? ocui::text : Colours::black.withAlpha (0.8f));
    g.setFont (Font (12.0f, Font::bold));
    g.drawText (String (index + 1), badge, Justification::centred);

    if (empty)
    {
        g.setColour (ocui::textDim.withAlpha (0.7f));
        g.setFont (Font (14.0f));
        g.drawText (tr ("+  pick an effect above"), getLocalBounds().withTrimmedTop (40), Justification::centred);
        g.setFont (Font (11.0f));
        g.drawText (tr ("or drop a slot, a .wav IR or a .nam model here"), getLocalBounds().withTrimmedTop (80), Justification::centred);
    }

    g.setColour (dragOver ? Colours::white.withAlpha (0.8f) : accent.withAlpha (empty ? 0.15f : 0.45f));
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 10.0f, dragOver ? 2.0f : 1.0f);
}

void SlotCard::paintOverChildren (Graphics& g)
{
    if (shownType != oc::FxNone && power.getToggleState())
    {
        g.setColour (ocui::bg0.withAlpha (0.62f));
        g.fillRoundedRectangle (getLocalBounds().toFloat().withTrimmedTop (36).reduced (2.0f), 8.0f);
        auto pill = getLocalBounds().withTrimmedTop (36).toFloat().withSizeKeepingCentre (110.0f, 26.0f);
        g.setColour (ocui::bg1);
        g.fillRoundedRectangle (pill, 13.0f);
        g.setColour (accent.withAlpha (0.7f));
        g.drawRoundedRectangle (pill, 13.0f, 1.0f);
        g.setColour (ocui::text);
        g.setFont (Font (12.5f, Font::bold));
        g.drawText (tr ("BYPASSED"), pill, Justification::centred);
    }
}

void SlotCard::mouseDown (const MouseEvent& e)
{
    if (e.mods.isPopupMenu() && headerArea().contains (e.getPosition())) showMenu();
}

void SlotCard::mouseDrag (const MouseEvent& e)
{
    if (! headerArea().contains (e.getMouseDownPosition()) || e.getDistanceFromDragStart() < 5) return;
    if (auto* c = DragAndDropContainer::findParentDragContainerFor (this))
        if (! c->isDragAndDropActive()) c->startDragging ("slot:" + String (index), this);
}

bool SlotCard::isInterestedInDragSource (const SourceDetails& d) { return d.description.toString().startsWith ("slot:"); }

void SlotCard::itemDropped (const SourceDetails& d)
{
    dragOver = false; repaint();
    const int from = d.description.toString().fromFirstOccurrenceOf (":", false, false).getIntValue();
    proc.moveSlot (from, index);
}

bool SlotCard::isInterestedInFileDrag (const StringArray& files)
{
    for (auto& f : files)
        if (OmniChainProcessor::isIrFile (File (f)) || OmniChainProcessor::isNamFile (File (f)) || File (f).hasFileExtension ("ocslot;zip")) return true;
    return false;
}

void SlotCard::filesDropped (const StringArray& files, int, int)
{
    dragOver = false; repaint();
    for (auto& f : files)
    {
        if (File (f).hasFileExtension ("ocslot")) { proc.loadSlotPatch (index, File (f)); break; }
        if (File (f).hasFileExtension ("zip")) { importFiles ({ File (f) }); break; }
        if (OmniChainProcessor::isIrFile (File (f)) || OmniChainProcessor::isNamFile (File (f))) { proc.loadSlotFileFromUser (index, File (f)); break; }
    }
}

void SlotCard::addLibraryFolder (PopupMenu& m, const File& dir, bool nam, const File& current)
{
    auto dirs = dir.findChildFiles (File::findDirectories, false); dirs.sort();
    for (auto& d : dirs)
    {
        PopupMenu sub;
        addLibraryFolder (sub, d, nam, current);
        if (sub.getNumItems() > 0) m.addSubMenu (d.getFileName(), sub, true, nullptr, current.isAChildOf (d));
    }
    auto files = dir.findChildFiles (File::findFiles, false, nam ? "*.nam" : "*.wav"); files.sort();
    for (auto& f : files)
    {
        libraryFiles.add (f);
        m.addItem (100 + libraryFiles.size() - 1, f.getFileNameWithoutExtension(), true, f == current);
    }
}

void SlotCard::showLoadMenu()
{
    const bool nam = proc.getSlotType (index) == oc::FxNam;
    PopupMenu m;
    m.addItem (1, "Browse for your own file...");
    editor.rescanDownloads();
    const int waiting = editor.getNewDownloadCount();
    m.addSectionHeader ("TONE3000: download by hand, play offline");
    m.addItem (4, "Browse TONE3000 (opens your browser)");
    if (oc_t3k::isEnabled())
    {
        if (proc.getTone3000().isBusy()) m.addItem (31, "Stop waiting for TONE3000");
        else m.addItem (30, nam ? "Pick a capture on TONE3000 and download it here..." : "Pick an IR on TONE3000 and download it here...");
    }
    if (waiting > 0)
    {
        m.addItem (5, oc_i18n::trf ("Import " + String (waiting) + " new download" + (waiting == 1 ? "" : "s") + " from %1", { OmniChainProcessor::getInboxFolder().getFileName() }));
        m.addItem (7, "Ignore these downloads");
    }
    else m.addItem (5, oc_i18n::trf ("No new captures in %1 yet", { OmniChainProcessor::getInboxFolder().getFileName() }), false);
    m.addItem (3, "Import files by hand (.nam / .wav / .zip)...");
    const auto root = OmniChainProcessor::getLibraryFolder().getChildFile (nam ? "NAM" : "IR");
    const auto mine = OmniChainProcessor::getContentFolder (nam);
    libraryFiles.clear();
    m.addSeparator();
    if (root.isDirectory())
    {
        m.addSectionHeader (nam ? "Factory library: amp and pedal captures" : "Factory library: impulse responses");
        addLibraryFolder (m, root, nam, proc.getSlotFile (index));
    }
    else
    {
        m.addSectionHeader ("Factory library (58 captures + 102 IRs): not found");
        libraryZip = OmniChainProcessor::findLibraryZip();
        if (libraryZip.existsAsFile()) m.addItem (20, oc_i18n::trf ("Install it now from %1 (in your %2)", { libraryZip.getFileName(), libraryZip.getParentDirectory().getFileName() }));
        m.addItem (21, "I have it: pick the zip or the OmniChain Library folder...");
        m.addItem (2, "Download it (OmniChain-Library.zip, 10 MB), then come back here");
    }
    if (mine.getNumberOfChildFiles (File::findFiles, nam ? "*.nam" : "*.wav;*.aif;*.aiff;*.flac") > 0
        || mine.getNumberOfChildFiles (File::findDirectories) > 0)
    {
        m.addSectionHeader (nam ? "Your captures" : "Your IRs");
        addLibraryFolder (m, mine, nam, proc.getSlotFile (index));
    }
    // Cab IR Loader: a second IR (B) to blend with, from the library or your own files
    int bStart = -1;
    if (! nam && proc.getSlotType (index) == oc::FxCabIR && proc.engine.getSlotResource (index) != nullptr)
    {
        m.addSeparator();
        PopupMenu b;
        b.addItem (8, "Browse for your own file...");
        bStart = libraryFiles.size();
        if (root.isDirectory()) { b.addSeparator(); addLibraryFolder (b, root, false, proc.getSlotFileB (index)); }
        if (mine.isDirectory()) { PopupMenu y; addLibraryFolder (y, mine, false, proc.getSlotFileB (index)); if (y.getNumItems() > 0) b.addSubMenu ("Your IRs", y); }
        const bool hasB = proc.getSlotFileB (index) != File();
        m.addSubMenu (hasB ? "Second IR (B): " + proc.getSlotFileB (index).getFileNameWithoutExtension() : "Blend a second IR (B)...", b);
        if (hasB) m.addItem (9, "Remove the second IR (B)");
    }
    SafePointer<SlotCard> safe (this);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&loadBtn), [safe, nam, bStart] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r == 8) { safe->openFileChooser (true); return; }
        if (r == 9) { safe->proc.clearSlotFileB (safe->index); return; }
        if (bStart >= 0 && r - 100 >= bStart && isPositiveAndBelow (r - 100, safe->libraryFiles.size())) { safe->proc.loadSlotFileB (safe->index, safe->libraryFiles[r - 100]); return; }
        if (r == 1) safe->openFileChooser();
        else if (r == 2) URL ("https://github.com/davepomerlo/omnichain/releases/latest/download/OmniChain-Library.zip").launchInDefaultBrowser();
        else if (r == 20) safe->installLibraryFrom (safe->libraryZip);
        else if (r == 21) safe->pickLibrary();
        else if (r == 3) safe->openImportChooser();
        else if (r == 4) URL (nam ? "https://www.tone3000.com/neural-amp-modeler" : "https://www.tone3000.com").launchInDefaultBrowser();
        else if (r == 5) safe->importInbox();
        else if (r == 30) safe->pickFromTone3000();
        else if (r == 31) { safe->proc.getTone3000().cancel(); safe->t3kStatus = {}; }
        else if (r == 7) { OmniChainProcessor::markDownloadsSeen (safe->editor.getNewDownloads()); safe->editor.rescanDownloads(); }
        else if (isPositiveAndBelow (r - 100, safe->libraryFiles.size())) safe->proc.loadSlotFileFromUser (safe->index, safe->libraryFiles[r - 100]);
    });
}

void SlotCard::importFiles (const Array<File>& files)
{
    const bool nam = proc.getSlotType (index) == oc::FxNam || (proc.getSlotType (index) != oc::FxCabIR && proc.getSlotType (index) != oc::FxIrReverb
                     && std::any_of (files.begin(), files.end(), [] (const File& f) { return OmniChainProcessor::isNamFile (f) || f.hasFileExtension ("zip"); }));
    auto added = OmniChainProcessor::importToneFiles (files, nam);
    if (added.isEmpty() && ! nam) added = OmniChainProcessor::importToneFiles (files, true);
    if (added.isEmpty())
    {
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon, tr ("Nothing to import"),
                                          "No .nam captures or .wav impulse responses were found in what you picked.", "OK", this);
        return;
    }
    proc.loadSlotFileFromUser (index, added.getFirst());
    AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon, tr ("Imported " + String (added.size()) + (added.size() == 1 ? " file" : " files")),
                                      "Loaded \"" + added.getFirst().getFileName() + "\". The rest are in Load > "
                                      + (OmniChainProcessor::isNamFile (added.getFirst()) ? "Your captures." : "Your IRs.")
                                      + " Tip: lite / feather captures use a fraction of the CPU of standard ones.", "OK", this);
}

void SlotCard::installLibraryFrom (const File& src)
{
    String msg;
    const bool ok = OmniChainProcessor::installLibrary (src, msg);
    if (ok) proc.reloadMissingFiles();
    AlertWindow::showMessageBoxAsync (ok ? MessageBoxIconType::InfoIcon : MessageBoxIconType::WarningIcon,
                                      ok ? "Factory library ready" : "Library not installed",
                                      ok ? msg + "\n\nClick Load again: the captures and IRs are in the menu, sorted into folders. The \"Library: ...\" presets work too."
                                         : msg, "OK", this);
    shownFileText = "\x01";
}

void SlotCard::pickLibrary()
{
    chooser = std::make_unique<FileChooser> ("Pick OmniChain-Library.zip, the OmniChain download zip, or the OmniChain Library folder",
                                             File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Downloads"), "*.zip");
    SafePointer<SlotCard> safe (this);
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectDirectories,
                          [safe] (const FileChooser& fc)
    {
        if (safe != nullptr && fc.getResult() != File()) safe->installLibraryFrom (fc.getResult());
    });
}

void SlotCard::importInbox()
{
    const auto files = editor.getNewDownloads();
    const auto added = OmniChainProcessor::importDownloads (files);
    editor.rescanDownloads();
    if (added.isEmpty()) return;
    // load the first file that suits this slot (a capture into a NAM slot, an IR into an IR slot)
    const bool nam = proc.getSlotType (index) == oc::FxNam;
    File pick = added.getFirst();
    for (auto& f : added) if (nam ? OmniChainProcessor::isNamFile (f) : OmniChainProcessor::isIrFile (f)) { pick = f; break; }
    proc.loadSlotFileFromUser (index, pick);
    int nNam = 0; for (auto& f : added) if (OmniChainProcessor::isNamFile (f)) ++nNam;
    String msg;
    if (nNam > 0) msg << nNam << " capture" << (nNam == 1 ? "" : "s") << " in Load > Your captures. ";
    if (added.size() - nNam > 0) msg << (added.size() - nNam) << " IR" << (added.size() - nNam == 1 ? "" : "s") << " in Load > Your IRs. ";
    msg << "Loaded \"" << pick.getFileName() << "\". They're on your computer now, so they work offline. Your downloads were left where they are.";
    AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon, tr ("Imported " + String (added.size()) + (added.size() == 1 ? " file" : " files")), msg, "OK", this);
}

void SlotCard::pickFromTone3000()
{
    const bool nam = proc.getSlotType (index) == oc::FxNam;
    const int slot = index, type = proc.getSlotType (index);
    auto* p = &proc;     // the picker belongs to the processor, so p outlives every callback it makes
    SafePointer<SlotCard> safe (this);
    String why;
    const bool started = proc.getTone3000().start (nam,
        [safe] (const String& s) { if (safe != nullptr) safe->t3kStatus = s; },
        [p, slot, type, safe] (const oc_t3k::Result& r)
        {
            if (safe != nullptr) safe->t3kStatus = {};
            File pick;
            for (auto& f : r.files)
                if (type == oc::FxNam ? OmniChainProcessor::isNamFile (f) : OmniChainProcessor::isIrFile (f)) { pick = f; break; }
            if (pick != File() && p->getSlotType (slot) == type) p->loadSlotFileFromUser (slot, pick);
            if (safe == nullptr || r.canceled) return;
            String msg;
            if (r.ok)
            {
                msg << (r.files.size() == 1 ? oc_i18n::trf ("Downloaded \"%1\" from TONE3000.", { r.toneTitle })
                                            : oc_i18n::trf ("Downloaded \"%1\" from TONE3000 (%2 files).", { r.toneTitle, String (r.files.size()) })) << "\n\n";
                if (pick != File()) msg << tr ("The first one is loaded.") << " ";
                msg << tr ("They're in Load > Your captures / Your IRs > TONE3000, sorted by type, and work offline from now on.");
                if (r.message.isNotEmpty()) msg << "\n\n" << r.message;
            }
            else msg << r.message << "\n\n" << tr ("You can still download it by hand in your browser; OmniChain picks it up from your Downloads folder.");
            AlertWindow::showMessageBoxAsync (r.ok ? MessageBoxIconType::InfoIcon : MessageBoxIconType::WarningIcon,
                                              r.ok ? r.toneTitle : tr ("TONE3000 download didn't work"), msg, "OK", safe);
        }, why);
    if (! started)
    {
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, tr ("TONE3000 download didn't work"), why, "OK", this);
        return;
    }
    t3kStatus = tr ("Waiting for you to pick a tone on TONE3000 (in your browser)...");
}

void SlotCard::openImportChooser()
{
    chooser = std::make_unique<FileChooser> ("Import captures or impulse responses", File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Downloads"),
                                             "*.nam;*.wav;*.aif;*.aiff;*.flac;*.zip");
    SafePointer<SlotCard> safe (this);
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectMultipleItems,
                          [safe] (const FileChooser& fc)
    {
        if (safe != nullptr && ! fc.getResults().isEmpty()) safe->importFiles (fc.getResults());
    });
}

void SlotCard::openFileChooser (bool second)
{
    const bool nam = proc.getSlotType (index) == oc::FxNam;
    File start = proc.getSlotFile (index).getParentDirectory();
    if (! start.isDirectory()) start = proc.lastFileFolder;
    if (! start.isDirectory()) start = OmniChainProcessor::getContentFolder (nam);
    chooser = std::make_unique<FileChooser> (nam ? "Load a NAM model" : (second ? "Second impulse response to blend (B)" : proc.getSlotType (index) == oc::FxIrReverb ? "Load a reverb impulse response" : "Load a cabinet impulse response"), start,
                                             nam ? "*.nam" : "*.wav;*.aif;*.aiff;*.flac");
    SafePointer<SlotCard> safe (this);
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [safe, second] (const FileChooser& fc)
    {
        if (safe == nullptr) return;
        const auto f = fc.getResult();
        if (f.existsAsFile()) { if (second) safe->proc.loadSlotFileB (safe->index, f); else safe->proc.loadSlotFileFromUser (safe->index, f); }
    });
}

void SlotCard::saveSlotPatch()
{
    const int type = proc.getSlotType (index);
    auto* aw = new AlertWindow (tr ("Save effect patch"), String ("Save these ") + oc::getInfo (type).name + " settings so you can load them into any slot later.",
                                MessageBoxIconType::NoIcon, this);
    aw->addTextEditor ("name", "", "Name");
    aw->addButton (tr ("Save"), 1, KeyPress (KeyPress::returnKey));
    aw->addButton (tr ("Cancel"), 0, KeyPress (KeyPress::escapeKey));
    SafePointer<SlotCard> safe (this);
    aw->enterModalState (true, ModalCallbackFunction::create ([safe, aw, type] (int r)
    {
        if (safe == nullptr || r != 1) return;
        const auto name = File::createLegalFileName (aw->getTextEditorContents ("name").trim());
        if (name.isEmpty()) return;
        safe->proc.saveSlotPatch (safe->index, OmniChainProcessor::getSlotPatchFolder (type).getChildFile (name + ".ocslot"));
    }), true);
}

void SlotCard::showMenu()
{
    PopupMenu m, patches;
    slotPatchFiles.clear();
    auto addFolder = [this] (PopupMenu& pm, const File& dir)
    {
        auto fs = dir.findChildFiles (File::findFiles, false, "*.ocslot"); fs.sort();
        for (auto& f : fs) { slotPatchFiles.add (f); pm.addItem (1000 + slotPatchFiles.size() - 1, f.getFileNameWithoutExtension()); }
    };
    if (shownType != oc::FxNone) addFolder (patches, OmniChainProcessor::getSlotPatchFolder (shownType));
    else
    {
        auto dirs = OmniChainProcessor::getSlotPatchRoot().findChildFiles (File::findDirectories, false); dirs.sort();
        for (auto& d : dirs) { PopupMenu sub; addFolder (sub, d); if (sub.getNumItems() > 0) patches.addSubMenu (d.getFileName(), sub); }
    }
    m.addSectionHeader ("Slot " + String (index + 1));
    m.addItem (6, "Save effect patch...", shownType != oc::FxNone);
    m.addSubMenu ("Load effect patch", patches, patches.getNumItems() > 0);
    m.addItem (7, "Open effect patches folder");
    m.addSeparator();
    {
        // kill dry and what happens to the tail when the effect is switched off (saved with the slot, presets and snapshots)
        const bool fxOn = shownType != oc::FxNone;
        const bool kd = proc.param (index, "kd")->getValue() > 0.5f;
        m.addItem (8, "Kill dry (effect only, no dry signal)", fxOn, kd);
        const int tail = roundToInt (proc.param (index, "tail")->getValue() * 2.0f);
        const bool tails = oc::typeHasTails (shownType);
        PopupMenu tm;
        tm.addItem (20, String (tr ("Use the global setting")) + " (" + tr (proc.getTrails() ? "trails" : "cut") + ")", true, tail == 0);
        tm.addItem (21, "Trails: let the tail ring out", true, tail == 1);
        tm.addItem (22, "Hard cut: stop at once", true, tail == 2);
        m.addSubMenu ("When switched off", tm, fxOn && tails);
    }
    m.addSeparator();
    m.addItem (1, "Reset parameters", shownType != oc::FxNone);
    m.addItem (2, "Duplicate into next empty slot", shownType != oc::FxNone);
    m.addItem (3, "Move to start of chain", index > 0);
    m.addItem (4, "Move to end of chain", index < oc::kNumSlots - 1);
    m.addSeparator();
    m.addItem (5, "Clear slot", shownType != oc::FxNone);
    SafePointer<SlotCard> safe (this);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (this), [safe] (int r)
    {
        if (safe == nullptr) return;
        auto& proc = safe->proc; const int index = safe->index;
        switch (r)
        {
            case 1: proc.resetSlotParams (index); break;
            case 2:
                for (int s = 0; s < oc::kNumSlots; ++s)
                    if (s != index && proc.getSlotType (s) == oc::FxNone) { proc.copySlot (index, s); break; }
                break;
            case 3: proc.moveSlot (index, 0); break;
            case 4: proc.moveSlot (index, oc::kNumSlots - 1); break;
            case 5: proc.setSlotType (index, oc::FxNone, true); break;
            case 6: safe->saveSlotPatch(); break;
            case 8: { auto* p = proc.param (index, "kd"); p->beginChangeGesture(); p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.0f : 1.0f); p->endChangeGesture(); break; }
            case 20: case 21: case 22:
            {
                auto* p = proc.param (index, "tail");
                p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 ((float) (r - 20))); p->endChangeGesture();
                break;
            }
            case 7:
            {
                auto d = safe->shownType != oc::FxNone ? OmniChainProcessor::getSlotPatchFolder (safe->shownType) : OmniChainProcessor::getSlotPatchRoot();
                d.createDirectory(); d.startAsProcess(); break;
            }
            default:
                if (r >= 1000 && isPositiveAndBelow (r - 1000, safe->slotPatchFiles.size())) proc.loadSlotPatch (index, safe->slotPatchFiles[r - 1000]);
                break;
        }
    });
}

// =====================================================================================
LooperPanel::LooperPanel (OmniChainProcessor& p, int s) : proc (p), slot (s)
{
    for (auto* b : { &mainBtn, &playBtn, &undoBtn, &clearBtn }) addAndMakeVisible (*b);
    addAndMakeVisible (openBtn);
    openBtn.getProperties().set ("small", true);
    mainBtn.onClick  = [this] { proc.looperAction (slot, "main"); };
    playBtn.onClick  = [this] { proc.looperAction (slot, "play"); };
    undoBtn.onClick  = [this] { proc.looperAction (slot, "undo"); };
    clearBtn.onClick = [this] { proc.looperAction (slot, "clear"); };
    openBtn.onClick  = [this] { if (auto* pn = findParentComponentOfClass<OmniChainPanel>()) pn->showLooper (slot); };
    const String sl = "s" + String (slot + 1) + ".loop.";
    enableMidiLearn (proc, mainBtn.onRightClick, sl + "main");
    enableMidiLearn (proc, playBtn.onRightClick, sl + "play");
    enableMidiLearn (proc, undoBtn.onRightClick, sl + "undo");
    enableMidiLearn (proc, clearBtn.onRightClick, sl + "clear");
    mainBtn.setTooltip ("Record, then close the loop, then overdub. A MIDI footswitch on the Footswitch knob does the same: double-tap stops all, hold 1 s undoes, hold 3 s clears.");
    undoBtn.setTooltip ("Undo the last overdub (press again to redo)");
    clearBtn.setTooltip ("Erase the loop");
    openBtn.setTooltip ("The Looper: four tracks, waveforms, quantize, sync, fades, saving loops");
}

Rectangle<int> LooperPanel::trackBar (int t) const
{
    auto r = getLocalBounds().reduced (10, 0).withTrimmedTop (34).removeFromTop (12);
    const int w = (r.getWidth() - 3 * 5) / oc::loop::kTracks;
    return { r.getX() + t * (w + 5), r.getY(), w, r.getHeight() };
}

void LooperPanel::mouseUp (const MouseEvent& e)
{
    for (int t = 0; t < oc::loop::kTracks; ++t)
        if (trackBar (t).expanded (0, 4).contains (e.getPosition())) { proc.looperAction (slot, "select." + String (t + 1)); return; }
}

void LooperPanel::timerCallback()
{
    using namespace oc::loop;
    const int sl = jlimit (0, kTracks - 1, (int) proc.engine.getSlotStatusX (slot, StSelected));
    const int st = (int) proc.engine.getSlotStatusX (slot, trackStatus (sl, TsState));
    const float ln = proc.engine.getSlotStatusX (slot, trackStatus (sl, TsLen)), ps = proc.engine.getSlotStatusX (slot, trackStatus (sl, TsPos));
    const int un = (int) proc.engine.getSlotStatusX (slot, trackStatus (sl, TsUndo)), re = (int) proc.engine.getSlotStatusX (slot, trackStatus (sl, TsRedo));
    const int pd = (int) proc.engine.getSlotStatusX (slot, trackStatus (sl, TsPending));
    const int fl = (un > 0 || re > 0 ? 1 : 0) | (un == 0 && re > 0 ? 2 : 0) | ((int) proc.engine.getSlotStatusX (slot, trackStatus (sl, TsFlags)) << 2);
    bool dirty = false;
    for (int t = 0; t < kTracks; ++t)
    {
        const int s2 = (int) proc.engine.getSlotStatusX (slot, trackStatus (t, TsState));
        const float p2 = proc.engine.getSlotStatusX (slot, trackStatus (t, TsPos));
        if (s2 != tState[t] || std::abs (p2 - tPos[t]) > 0.004f) { tState[t] = s2; tPos[t] = p2; dirty = true; }
    }
    if (st != state || fl != flags || sl != sel || pd != pending)
    {
        state = st; flags = fl; sel = sl; pending = pd;
        static const char* main[6] = { "Record", "Start now", "Close loop", "Overdub", "Stop dub", "Play" };
        mainBtn.setButtonText (main[jlimit (0, 5, st)]);
        if (st == Armed && pd == PendRec) mainBtn.setButtonText ("Cancel");
        mainBtn.setColour (TextButton::buttonColourId, st == Recording ? Colour (0xffb3262e) : (st == Overdubbing ? Colour (0xffb36b1e) : (st == Armed ? Colour (0xff7a2a2a) : ocui::knobBody)));
        playBtn.setButtonText ((st == Playing || st == Overdubbing) ? "Stop" : "Play");
        playBtn.setEnabled (st >= Recording);
        undoBtn.setButtonText ((fl & 2) ? "Redo" : "Undo");
        undoBtn.setEnabled ((fl & 1) != 0);
        clearBtn.setEnabled (st != Empty);
        dirty = true;
    }
    if (std::abs (ln - len) > 0.01f || std::abs (ps - pos) > 0.002f) { len = ln; pos = ps; dirty = true; }
    if (dirty) repaint();
}

static Colour loopStateColour (int st)
{
    using namespace oc::loop;
    return st == Recording ? Colour (0xffff5a5a) : st == Overdubbing ? Colour (0xffffa94d) : st == Playing ? Colour (0xff4fd1a0)
         : st == Armed ? Colour (0xffd9534f) : st == Stopped ? Colour (0xff6c7a99) : ocui::textDim;
}

void LooperPanel::paint (Graphics& g)
{
    using namespace oc::loop;
    auto r = getLocalBounds().toFloat();
    g.setColour (ocui::bg0.withAlpha (0.6f));
    g.fillRoundedRectangle (r, 8.0f);
    auto top = r.reduced (10, 6).removeFromTop (22).withTrimmedRight (50);
    static const char* names[6] = { "Empty: press Record", "Waiting for your first note...", "Recording", "Playing", "Overdubbing", "Stopped" };
    const int st = jlimit (0, 5, state);
    String text = tr (names[st]);
    if (st == Armed && pending == PendRec) text = tr ("Waiting for the beat...");
    const Colour stc = loopStateColour (st);
    g.setColour (ocui::textDim);
    g.setFont (Font (12.0f, Font::bold));
    const String tn = oc_i18n::trf ("Track %1", { String (jmax (0, sel) + 1) });
    const float tw = (float) g.getCurrentFont().getStringWidth (tn) + 8.0f;
    g.drawText (tn, top.removeFromLeft (tw), Justification::centredLeft);
    if (st == Recording || st == Overdubbing) { g.setColour (stc); g.fillEllipse (top.getX(), top.getCentreY() - 4, 8, 8); top.removeFromLeft (12); }
    g.setColour (stc);
    g.setFont (Font (14.0f, Font::bold));
    if (len > 0.0f)
    {
        const int t10 = roundToInt (len * 10.0f);
        const String tm = String (t10 / 600) + ":" + String ((t10 / 10) % 60).paddedLeft ('0', 2) + "." + String (t10 % 10);
        g.setColour (ocui::text);
        g.drawText (tm, top, Justification::centredRight);
        top.removeFromRight (56);
    }
    g.setColour (stc);
    g.drawFittedText (text, top.toNearestInt(), Justification::centredLeft, 1, 0.7f);
    for (int t = 0; t < kTracks; ++t)
    {
        const auto b = trackBar (t).toFloat();
        g.setColour (ocui::track); g.fillRoundedRectangle (b, 3.0f);
        const int ts = tState[t];
        if (ts >= Recording && ts <= Overdubbing) { g.setColour (loopStateColour (ts)); g.fillRoundedRectangle (b.withWidth (jmax (3.0f, b.getWidth() * jlimit (0.0f, 1.0f, tPos[t]))), 3.0f); }
        else if (ts == Stopped) { g.setColour (loopStateColour (ts).withAlpha (0.6f)); g.fillRoundedRectangle (b, 3.0f); }
        else if (ts == Armed) { g.setColour (loopStateColour (ts).withAlpha (0.5f)); g.drawRoundedRectangle (b.reduced (0.5f), 3.0f, 1.0f); }
        if (t == sel) { g.setColour (ocui::text); g.drawRoundedRectangle (b.expanded (1.5f), 4.0f, 1.5f); }
    }
}

void LooperPanel::resized()
{
    openBtn.setBounds (getWidth() - 54, 6, 46, 20);
    auto r = getLocalBounds().reduced (8, 0).withTrimmedTop (54).removeFromTop (30);
    mainBtn.setBounds (r.removeFromLeft (r.getWidth() * 38 / 100)); r.removeFromLeft (5);
    const int w = (r.getWidth() - 10) / 3;
    playBtn.setBounds (r.removeFromLeft (w)); r.removeFromLeft (5);
    undoBtn.setBounds (r.removeFromLeft (w)); r.removeFromLeft (5);
    clearBtn.setBounds (r);
}

// =====================================================================================
ToneMatchPanel::ToneMatchPanel (OmniChainProcessor& p, int s) : proc (p), slot (s)
{
    for (auto* b : { &refBtn, &learnRefBtn, &mineBtn, &clearBtn }) addAndMakeVisible (*b);
    refBtn.onClick = [this] { chooseReference(); };
    learnRefBtn.onClick = [this] { proc.toneMatchAction (slot, learning == 2 ? "finish" : "learnref"); };
    mineBtn.onClick = [this] { proc.toneMatchAction (slot, learning == 1 ? "finish" : "learnmine"); };
    clearBtn.onClick = [this]
    {
        if (learning > 0) { proc.toneMatchAction (slot, "cancel"); return; }
        PopupMenu m;
        m.addItem (1, tr ("Clear the reference"), data.hasRef);
        m.addItem (2, tr ("Clear my tone"), data.hasMine);
        m.addItem (3, tr ("Clear both"), data.hasRef || data.hasMine);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&clearBtn), [this] (int r)
        {
            if (r > 0) { proc.toneMatchAction (slot, r == 1 ? "clearref" : r == 2 ? "clearmine" : "clear"); refreshData(); }
        });
    };
    enableMidiLearn (proc, mineBtn.onRightClick, "s" + String (slot + 1) + ".match.learn");
    refBtn.setTooltip ("Pick a song or recording whose guitar sound you want (WAV, AIFF, FLAC, Ogg or MP3). A part where the guitar is alone works best.");
    learnRefBtn.setTooltip ("Play for about 12 seconds through a sound you like (another preset, an amp, a capture) and it becomes the reference. Press again to finish early.");
    mineBtn.setTooltip ("Play for about 12 seconds with your own sound, before Tone Match. Then the EQ makes it match the reference. Press again to finish early. Right-click for MIDI learn.");
    clearBtn.setTooltip ("Forget the reference, your tone, or both");
}

void ToneMatchPanel::refreshData()
{
    data = proc.getToneMatch (slot);
    repaint();
}

void ToneMatchPanel::chooseReference()
{
    chooser = std::make_unique<FileChooser> (tr ("Pick a song or recording to match"), File::getSpecialLocation (File::userMusicDirectory), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    SafePointer<ToneMatchPanel> safe (this);
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [safe] (const FileChooser& fc)
    {
        if (safe == nullptr || fc.getResult() == File()) return;
        String err;
        if (safe->proc.loadToneMatchReference (safe->slot, fc.getResult(), err)) safe->message.clear();
        else safe->message = tr (err);
        safe->refreshData();
    });
}

void ToneMatchPanel::timerCallback()
{
    using namespace oc::match;
    const int ln = (int) proc.engine.getSlotStatusX (slot, StLearning);
    const float sec = proc.engine.getSlotStatusX (slot, StSeconds);
    const bool act = proc.engine.getSlotStatusX (slot, StActive) > 0.5f;
    if (ln != learning)
    {
        if (learning > 0 && ln == 0) refreshData();          // a curve was just learned
        learning = ln;
        learnRefBtn.setButtonText (ln == 2 ? "Finish" : "Reference");
        mineBtn.setButtonText (ln == 1 ? "Finish" : "My tone");
        clearBtn.setButtonText (ln > 0 ? "Cancel" : "Clear");
        learnRefBtn.setEnabled (ln != 1); mineBtn.setEnabled (ln != 2); refBtn.setEnabled (ln == 0);
        for (auto* b : { &learnRefBtn, &mineBtn })
            b->setColour (TextButton::buttonColourId, (b == &mineBtn ? ln == 1 : ln == 2) ? Colour (0xffb3262e) : ocui::knobBody);
    }
    const auto now = proc.getToneMatch (slot);
    if (now.hasRef != data.hasRef || now.hasMine != data.hasMine || now.refName != data.refName
        || std::memcmp (now.ref, data.ref, sizeof (data.ref)) != 0 || std::memcmp (now.mine, data.mine, sizeof (data.mine)) != 0) data = now;
    for (int b = 0; b < kBands; ++b) { corr[b] = proc.engine.getSlotStatusX (slot, StCorr + b); live[b] = proc.engine.getSlotStatusX (slot, StLive + b); }
    seconds = sec; active = act;
    repaint();
}

void ToneMatchPanel::paint (Graphics& g)
{
    using namespace oc::match;
    auto r = getLocalBounds().toFloat();
    g.setColour (ocui::bg0.withAlpha (0.6f));
    g.fillRoundedRectangle (r, 8.0f);
    auto top = r.reduced (10, 4).removeFromTop (16);
    String text;
    if (message.isNotEmpty()) text = message;
    else if (learning == 1) text = oc_i18n::trf ("Learning your tone: play... %1 s", { String (roundToInt (jmax (0.0f, kLearnSeconds - seconds))) });
    else if (learning == 2) text = oc_i18n::trf ("Learning the reference: play... %1 s", { String (roundToInt (jmax (0.0f, kLearnSeconds - seconds))) });
    else if (! data.hasRef) text = tr ("1. Pick a Song, or play a Reference");
    else if (! data.hasMine) text = tr ("2. Now press My tone and play your own sound");
    else text = oc_i18n::trf ("Matching: %1", { data.refName.isEmpty() ? tr ("reference") : data.refName });
    g.setColour (learning > 0 ? Colour (0xffff6b6b) : (active ? ocui::text : ocui::textDim));
    g.setFont (Font (12.0f, Font::bold));
    g.drawFittedText (text, top.toNearestInt(), Justification::centredLeft, 1, 0.7f);

    // the curves: dB per band, +-15 dB in view
    auto gr = r.reduced (10, 0).withTrimmedTop (22).withHeight (32.0f);
    g.setColour (ocui::track.withAlpha (0.6f));
    g.drawHorizontalLine ((int) gr.getCentreY(), gr.getX(), gr.getRight());
    auto xOf = [&] (int b) { return gr.getX() + gr.getWidth() * float (b) / float (kBands - 1); };
    auto yOf = [&] (float db) { return gr.getCentreY() - jlimit (-15.0f, 15.0f, db) / 15.0f * gr.getHeight() * 0.5f; };
    auto drawRel = [&] (const float* v, bool ok, Colour c, float th)
    {
        if (! ok) return;
        double m = 0; int n = 0;
        for (int b = 3; b < 27; ++b) if (v[b] > kNoBand + 1) { m += v[b]; ++n; }
        if (n == 0) return;
        Path p; bool started = false;
        for (int b = 0; b < kBands; ++b)
        {
            if (v[b] <= kNoBand + 1) continue;
            const float y = yOf ((v[b] - (float) (m / n)) * 0.5f);
            if (! started) { p.startNewSubPath (xOf (b), y); started = true; } else p.lineTo (xOf (b), y);
        }
        g.setColour (c); g.strokePath (p, PathStrokeType (th));
    };
    drawRel (data.ref, data.hasRef, Colour (0xff6c9bd2).withAlpha (0.8f), 1.2f);
    drawRel (data.mine, data.hasMine, ocui::textDim.withAlpha (0.8f), 1.2f);
    if (active)
    {
        Path p;
        for (int b = 0; b < kBands; ++b) { const float y = yOf (corr[b]); if (b == 0) p.startNewSubPath (xOf (b), y); else p.lineTo (xOf (b), y); }
        g.setColour (Colour (0xff4fd1a0)); g.strokePath (p, PathStrokeType (2.0f));
    }
}

void ToneMatchPanel::resized()
{
    auto r = getLocalBounds().reduced (8, 0).withTrimmedTop (58).removeFromTop (28);
    const int w = (r.getWidth() - 15) / 4;
    refBtn.setBounds (r.removeFromLeft (w)); r.removeFromLeft (5);
    learnRefBtn.setBounds (r.removeFromLeft (w)); r.removeFromLeft (5);
    mineBtn.setBounds (r.removeFromLeft (w)); r.removeFromLeft (5);
    clearBtn.setBounds (r);
}

// =====================================================================================
MicPanel::MicPanel (OmniChainProcessor& p, int s) : proc (p), slot (s)
{
    setRepaintsOnMouseActivity (true);
    setTooltip ("Drag a mic: up and down moves it across the speaker (centre = brightest, edge = darkest), left and right moves it closer or further away. Double-click resets.");
}

float MicPanel::value (int k) const
{
    const auto& pi = oc::getInfo (oc::FxMicRoom).params[k];
    if (auto* prm = proc.param (slot, "p" + String (k + 1))) return oc::paramToReal (pi, prm->getValue());
    return pi.def;
}

void MicPanel::setValue (int k, float real)
{
    const auto& pi = oc::getInfo (oc::FxMicRoom).params[k];
    if (auto* prm = proc.param (slot, "p" + String (k + 1))) prm->setValueNotifyingHost (oc::paramToNorm (pi, jlimit (pi.min, pi.max, real)));
}

Rectangle<float> MicPanel::stage() const { return getLocalBounds().toFloat().reduced (8, 6).removeFromLeft ((float) getWidth() * 0.6f); }

// the speaker's face is on the left of the stage; 1 cm .. 30 cm runs to the right (log), centre .. edge runs upwards
Point<float> MicPanel::micAt (float pos, float dist) const
{
    const auto r = stage();
    const float face = r.getX() + 22.0f, yc = r.getBottom() - 8.0f, rad = r.getHeight() - 14.0f;
    const float dx = std::log (jlimit (1.0f, 30.0f, dist)) / std::log (30.0f);
    return { face + 10.0f + dx * (r.getRight() - face - 22.0f), yc - jlimit (0.0f, 1.0f, pos) * rad };
}

void MicPanel::timerCallback()
{
    bool dirty = false;
    for (int k = 0; k < 8; ++k) { const float v = value (k); if (v != shown[k]) { shown[k] = v; dirty = true; } }
    if (dirty) repaint();
}

void MicPanel::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (ocui::bg0.withAlpha (0.6f));
    g.fillRoundedRectangle (r, 8.0f);
    const auto st = stage();
    const float face = st.getX() + 22.0f, yc = st.getBottom() - 8.0f, rad = st.getHeight() - 14.0f;
    // the speaker from the side, top half (its centre is at the bottom): baffle, cone and dust cap
    {
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (Rectangle<float> (st.getX(), st.getY(), st.getWidth(), yc - st.getY() + 1.0f).toNearestInt());
        Path cone;
        cone.startNewSubPath (face - 3.0f, yc - rad);
        cone.quadraticTo (face - 8.0f, yc - rad * 0.55f, face - 18.0f, yc - rad * 0.22f);
        cone.lineTo (face - 18.0f, yc);
        cone.lineTo (face - 3.0f, yc);
        cone.closeSubPath();
        g.setColour (ocui::track.brighter (0.15f)); g.fillPath (cone);
        g.setColour (ocui::textDim.withAlpha (0.6f)); g.strokePath (cone, PathStrokeType (1.0f));
        g.setColour (ocui::textDim.withAlpha (0.55f));
        g.fillEllipse (face - 11.0f, yc - rad * 0.24f, 12.0f, rad * 0.48f);              // the dust cap's dome
        g.setColour (ocui::track);
        g.fillRect (face - 3.0f, yc - rad - 5.0f, 3.0f, rad + 6.0f);                   // the baffle
    }
    g.setColour (ocui::textDim.withAlpha (0.6f));
    g.setFont (Font (9.5f));
    g.drawText ("1 cm", Rectangle<float> (face + 2.0f, st.getBottom() - 2.0f, 40.0f, 10.0f), Justification::centredLeft);
    g.drawText ("30 cm", Rectangle<float> (st.getRight() - 40.0f, st.getBottom() - 2.0f, 40.0f, 10.0f), Justification::centredRight);
    // the mics: a capsule pointing at the speaker
    const int m2 = (int) std::lround (shown[3]);
    auto drawMic = [&] (float pos, Colour c, const String& label, bool hot)
    {
        const auto p = micAt (pos, shown[2]);
        g.setColour (ocui::textDim.withAlpha (0.35f));
        g.drawLine (face, p.y, p.x - 6.0f, p.y, 1.0f);
        g.setColour (c.withAlpha (hot ? 1.0f : 0.85f));
        g.fillRoundedRectangle (p.x - 6.0f, p.y - 4.0f, 24.0f, 8.0f, 4.0f);
        g.setColour (c.brighter (0.4f)); g.fillEllipse (p.x - 7.0f, p.y - 5.0f, 10.0f, 10.0f);
        g.setColour (ocui::bg0); g.setFont (Font (8.5f, Font::bold));
        g.drawText (label, Rectangle<float> (p.x + 3.0f, p.y - 4.0f, 14.0f, 8.0f), Justification::centred);
    };
    const bool hover = isMouseOver();
    if (m2 > 0) drawMic (shown[4] * 0.01f, Colour (0xff6c9bd2), "2", hover && dragging == 1);
    drawMic (shown[0 + 1] * 0.01f, Colour (0xffffc94d), "1", hover && dragging == 0);
    // what's where, in words
    auto tx = r.reduced (8, 6).withTrimmedLeft ((float) getWidth() * 0.6f + 6.0f);
    const auto& info = oc::getInfo (oc::FxMicRoom);
    auto choice = [&] (int k) { const auto& pi = info.params[k]; const int i = jlimit (0, (int) pi.max, (int) std::lround (shown[k])); return String (pi.choices[i]); };
    auto where = [&] (float pct) { return pct < 15.0f ? tr ("on the cap") : pct < 45.0f ? tr ("cap edge") : pct < 75.0f ? tr ("on the cone") : tr ("cone edge"); };
    g.setFont (Font (11.0f, Font::bold));
    g.setColour (Colour (0xffffc94d));
    g.drawFittedText (choice (0), tx.removeFromTop (14).toNearestInt(), Justification::centredLeft, 1, 0.7f);
    g.setColour (ocui::textDim); g.setFont (Font (10.5f));
    g.drawFittedText (where (shown[1]) + ", " + String (shown[2], 1) + " cm", tx.removeFromTop (14).toNearestInt(), Justification::centredLeft, 1, 0.7f);
    tx.removeFromTop (4);
    if (m2 > 0)
    {
        g.setFont (Font (11.0f, Font::bold)); g.setColour (Colour (0xff6c9bd2));
        g.drawFittedText (choice (3), tx.removeFromTop (14).toNearestInt(), Justification::centredLeft, 1, 0.7f);
        g.setColour (ocui::textDim); g.setFont (Font (10.5f));
        g.drawFittedText (where (shown[4]) + oc_i18n::trf (", blend %1%", { String (roundToInt (shown[5])) }), tx.removeFromTop (14).toNearestInt(), Justification::centredLeft, 1, 0.7f);
    }
    else { g.setColour (ocui::textDim.withAlpha (0.7f)); g.setFont (Font (10.5f)); g.drawFittedText (tr ("Mic 2 is off"), tx.removeFromTop (14).toNearestInt(), Justification::centredLeft, 1, 0.7f); }
    if (shown[6] > 0.5f) { g.setColour (ocui::textDim); g.drawFittedText (oc_i18n::trf ("Room %1%", { String (roundToInt (shown[6])) }), tx.removeFromTop (14).toNearestInt(), Justification::centredLeft, 1, 0.7f); }
}

void MicPanel::mouseDown (const MouseEvent& e)
{
    dragging = -1;
    const auto p1 = micAt (shown[1] * 0.01f, shown[2]), p2 = micAt (shown[4] * 0.01f, shown[2]);
    const float d1 = e.position.getDistanceFrom (p1 + Point<float> (5, 0)), d2 = std::lround (shown[3]) > 0 ? e.position.getDistanceFrom (p2 + Point<float> (5, 0)) : 1.0e9f;
    if (std::min (d1, d2) < 18.0f) dragging = d2 < d1 ? 1 : 0;
    if (dragging < 0) return;
    if (e.getNumberOfClicks() == 2)
    {
        const auto& info = oc::getInfo (oc::FxMicRoom);
        setValue (dragging == 0 ? 1 : 4, info.params[dragging == 0 ? 1 : 4].def);
        setValue (2, info.params[2].def);
        dragging = -1;
        return;
    }
    for (const char* id : { dragging == 0 ? "p2" : "p5", "p3" }) if (auto* prm = proc.param (slot, id)) prm->beginChangeGesture();
}

void MicPanel::mouseDrag (const MouseEvent& e)
{
    if (dragging < 0) return;
    const auto st = stage();
    const float face = st.getX() + 22.0f, yc = st.getBottom() - 8.0f, rad = st.getHeight() - 14.0f;
    const float pos = jlimit (0.0f, 1.0f, (yc - e.position.y) / rad);
    const float dx = jlimit (0.0f, 1.0f, (e.position.x - 5.0f - face - 10.0f) / (st.getRight() - face - 22.0f));
    setValue (dragging == 0 ? 1 : 4, pos * 100.0f);
    setValue (2, std::exp (dx * std::log (30.0f)));
    timerCallback();
}

void MicPanel::mouseUp (const MouseEvent&)
{
    if (dragging >= 0)
        for (const char* id : { dragging == 0 ? "p2" : "p5", "p3" }) if (auto* prm = proc.param (slot, id)) prm->endChangeGesture();
    dragging = -1;
}

// =====================================================================================
DelayBar::DelayBar (OmniChainProcessor& p, int s) : proc (p), slot (s)
{
    addAndMakeVisible (tapBtn);
    addAndMakeVisible (twistBtn);
    tapBtn.setTooltip ("Tap two or more times. Free time: sets the delay time. Synced: sets the tempo (or the time, when your DAW owns the tempo).");
    twistBtn.setTooltip ("Hold for a performance swell: repeats run away into oscillation, freeze (Reverse, Glitch, Ping-Pong) or bloom into a wash (Crystal, Shimmer, Echo + Verb, Warp). Release to let go.");
    readout.setEditable (true, false, false);
    readout.setJustificationType (Justification::centredRight);
    readout.setFont (Font (12.5f, Font::bold));
    readout.setColour (Label::textColourId, ocui::text);
    readout.setColour (Label::textWhenEditingColourId, ocui::text);
    readout.setColour (Label::backgroundWhenEditingColourId, ocui::bg0);
    readout.setColour (Label::outlineWhenEditingColourId, ocui::track);
    readout.setMinimumHorizontalScale (0.7f);
    readout.setTooltip ("Click to type: a time (375, 375 ms, 1.25 s), a division (1/8D) or a tempo (92.5 bpm)");
    readout.onEditorShow = [this] { if (auto* ed = readout.getCurrentTextEditor()) { ed->setJustification (Justification::centredRight); ed->setText ({}, false); } };
    readout.onTextChange = [this]
    {
        if (! proc.setDelayFromText (slot, readout.getText()))
            readout.setColour (Label::textColourId, Colour (0xffff6b6b));
        shownText = "\x01";            // refresh on the next timer tick
    };
    addAndMakeVisible (readout);
    tapBtn.onClick = [this] { proc.tapDelay (slot); flash = 1.0f; };
    enableMidiLearn (proc, tapBtn.onRightClick, "s" + String (slot + 1) + ".tap");
    enableMidiLearn (proc, twistBtn.onRightClick, "s" + String (slot + 1) + ".twist");
    twistBtn.onHold = [this] (bool down) { proc.setTwist (slot, down); };
}

void DelayBar::visibilityChanged()
{
    if (isVisible()) startTimerHz (15);
    else { stopTimer(); proc.setTwist (slot, false); }
}

void DelayBar::timerCallback()
{
    if (readout.isBeingEdited()) return;
    const float ms = proc.engine.getSlotStatus (slot, 0), tw = proc.engine.getSlotStatus (slot, 1);
    const auto& info = oc::getInfo (oc::FxDelay);
    String txt;
    if (auto* sp = proc.param (slot, "p2"))
    {
        const int si = roundToInt (oc::paramToReal (info.params[1], sp->getValue()));
        if (si > 0)
        {
            const float bpm = proc.currentBpm.load();
            const bool whole = std::abs (bpm - std::round (bpm)) < 0.005f;
            txt << oc::kSyncNames[si - 1] << " @ " << (whole ? String (roundToInt (bpm)) : String (bpm, 2)) << " BPM = ";
        }
    }
    txt << (ms >= 1000.0f ? String (ms / 1000.0f, 3) + " s" : (ms < 100.0f ? String (ms, 1) : String (roundToInt (ms))) + " ms");
    if (ms <= 0.0f) txt = {};
    if (flash > 0.0f) flash = std::max (0.0f, flash - 0.2f);
    if (txt != shownText || std::abs (tw - shownTw) > 0.02f || flash > 0.0f)
    {
        if (txt != shownText) { readout.setText (txt, dontSendNotification); readout.setColour (Label::textColourId, ocui::text); }
        shownText = txt; shownTw = tw;
        twistBtn.setColour (TextButton::buttonColourId, ocui::knobBody.interpolatedWith (Colour (0xffb36b1e), jlimit (0.0f, 1.0f, tw)));
        tapBtn.setColour (TextButton::buttonColourId, ocui::knobBody.interpolatedWith (Colour (0xff4f7bd1), flash));
        repaint();
    }
}

void DelayBar::paint (Graphics&) {}

void DelayBar::resized()
{
    auto r = getLocalBounds();
    tapBtn.setBounds (r.removeFromLeft (48));
    r.removeFromLeft (6);
    twistBtn.setBounds (r.removeFromLeft (56));
    r.removeFromLeft (4);
    readout.setBounds (r);
}

// =====================================================================================
static const char* const kBrowserTags[] = { "All", "Favourites", "Mine", "Clean", "Drive", "High gain", "Ambient", "Delay",
                                            "Modulation", "Pitch", "Bass", "Lead", "Experimental", "Real amps", "Looper" };

StringArray PresetBrowser::tagsFor (const String& name, const Array<int>& types, const StringArray& files, float ampGain)
{
    StringArray t;
    auto has = [&] (std::initializer_list<int> l) { for (int x : l) if (types.contains (x)) return true; return false; };
    auto cat = [&] (oc::Category c) { for (int x : types) if (oc::getInfo (x).category == c) return true; return false; };
    const String n = name.toLowerCase();
    const bool hiFile = files.joinIntoString ("|").containsIgnoreCase ("High Gain");
    const bool driven = has ({ oc::FxOverdrive, oc::FxDistortion, oc::FxWavefolder }) || (types.contains (oc::FxAmp) && ampGain >= 35.0f)
                        || types.contains (oc::FxNam) || n.contains ("crunch") || n.contains ("lead") || n.contains ("metal");
    const bool high = types.contains (oc::FxDistortion) || hiFile || n.contains ("metal") || n.contains ("high gain") || n.contains ("djent") || n.contains ("5150");
    if (! driven || n.contains ("clean")) t.add ("Clean");
    if (driven) t.add ("Drive");
    if (high) t.add ("High gain");
    if (has ({ oc::FxReverb, oc::FxFreeze, oc::FxGranular, oc::FxGhostVerb, oc::FxDream, oc::FxMicroverse, oc::FxSwell, oc::FxIrReverb })
        || n.contains ("ambient") || n.contains ("shimmer") || n.contains ("pad") || n.contains ("cathedral") || n.contains ("bloom")) t.add ("Ambient");
    if (has ({ oc::FxDelay, oc::FxSpiral, oc::FxChaos })) t.add ("Delay");
    if (cat (oc::CatMod)) t.add ("Modulation");
    if (cat (oc::CatPitch) || types.contains (oc::FxPrism)) t.add ("Pitch");
    if (n.contains ("bass")) t.add ("Bass");
    if (n.contains ("lead") || n.contains ("solo")) t.add ("Lead");
    if (cat (oc::CatCreative)) t.add ("Experimental");
    if (has ({ oc::FxNam, oc::FxCabIR })) t.add ("Real amps");
    if (types.contains (oc::FxLooper)) t.add ("Looper");
    return t;
}

PresetBrowser::PresetBrowser (OmniChainProcessor& p) : proc (p)
{
    search.setTextToShowWhenEmpty (tr ("Search presets, effects or tags..."), ocui::textDim);
    search.setColour (TextEditor::backgroundColourId, ocui::bg0);
    search.setColour (TextEditor::outlineColourId, ocui::track);
    search.setFont (Font (15.0f));
    search.onTextChange = [this] { applyFilter(); };
    search.onEscapeKey = [this] { if (onClose) onClose(); };
    addAndMakeVisible (search);
    for (auto* t : kBrowserTags)
    {
        auto* b = tagButtons.add (new TextButton (tagLabel (t)));
        b->setName (t);                                  // the tag itself; the text is what you read
        b->setClickingTogglesState (false);
        b->setColour (TextButton::buttonOnColourId, Colour (0xff7c9cff));
        b->onClick = [this, b] { activeTag = b->getName(); applyFilter(); };
        addAndMakeVisible (b);
    }
    closeBtn.onClick = [this] { if (onClose) onClose(); };
    addAndMakeVisible (closeBtn);
    list.setRowHeight (34);
    list.setColour (ListBox::backgroundColourId, Colours::transparentBlack);
    addAndMakeVisible (list);
}

void PresetBrowser::refresh()
{
    favourites.clear();
    favourites.addLines (OmniChainProcessor::getGlobalSetting ("favourites"));
    favourites.removeEmptyStrings();
    all.clear();
    const auto& f = getFactoryPresets();
    for (int i = 0; i < (int) f.size(); ++i)
    {
        Entry e; e.name = f[(size_t) i].name; e.factoryIndex = i;
        Array<int> types; StringArray files; StringArray chain; float ampGain = 0;
        for (auto& ps : f[(size_t) i].slots)
        {
            if (ps.type == oc::FxNone) continue;
            types.add (ps.type); chain.add (oc::getInfo (ps.type).shortName);
            if (ps.file) files.add (ps.file);
            if (ps.type == oc::FxAmp && ! ps.values.empty() && ! std::isnan (ps.values[0])) ampGain = ps.values[0];
        }
        e.chain = chain.joinIntoString ("  >  ");
        e.tags = tagsFor (e.name, types, files, ampGain);
        all.add (e);
    }
    auto user = OmniChainProcessor::getUserPresetFolder().findChildFiles (File::findFiles, false, "*.ocpreset");
    user.sort();
    for (auto& file : user)
    {
        Entry e; e.name = file.getFileNameWithoutExtension(); e.file = file;
        Array<int> types; StringArray files; StringArray chain; float ampGain = 0;
        if (auto x = XmlDocument::parse (file))
        {
            int type[oc::kNumSlots] = {}; float gain[oc::kNumSlots] = {};
            for (auto* c : x->getChildIterator())
            {
                const auto id = c->getStringAttribute ("id");
                if (id.length() > 2 && id[0] == 's' && id.endsWith ("_type")) { const int s = id.substring (1).getIntValue() - 1; if (isPositiveAndBelow (s, oc::kNumSlots)) type[s] = jlimit (0, oc::NumEffectTypes - 1, c->getIntAttribute ("value")); }
                if (id.length() > 2 && id[0] == 's' && id.endsWith ("_p1"))   { const int s = id.substring (1).getIntValue() - 1; if (isPositiveAndBelow (s, oc::kNumSlots)) gain[s] = (float) c->getDoubleAttribute ("value"); }
            }
            for (int s = 0; s < oc::kNumSlots; ++s)
            {
                if (type[s] == oc::FxNone) continue;
                types.add (type[s]); chain.add (oc::getInfo (type[s]).shortName);
                if (type[s] == oc::FxAmp) ampGain = oc::paramToReal (oc::getInfo (oc::FxAmp).params[0], gain[s]);
                const auto r = x->getStringAttribute ("res" + String (s + 1)); if (r.isNotEmpty()) files.add (r);
            }
        }
        e.chain = chain.joinIntoString ("  >  ");
        e.tags = tagsFor (e.name, types, files, ampGain);
        e.tags.add ("Mine");
        all.add (e);
    }
    applyFilter();
}

void PresetBrowser::applyFilter()
{
    for (auto* b : tagButtons) b->setToggleState (b->getName() == activeTag, dontSendNotification);
    const auto words = StringArray::fromTokens (search.getText().toLowerCase(), " ", "\"");
    shown.clear();
    for (auto& e : all)
    {
        if (activeTag == "Favourites" ? ! favourites.contains (e.name) : (activeTag != "All" && ! e.tags.contains (activeTag))) continue;
        const String hay = (e.name + " " + e.chain + " " + e.tags.joinIntoString (" ")).toLowerCase();
        bool ok = true;
        for (auto& w : words) if (w.isNotEmpty() && ! hay.contains (w)) ok = false;
        if (ok) shown.add (e);
    }
    list.updateContent();
    for (int i = 0; i < shown.size(); ++i) if (shown.getReference (i).name == proc.currentPresetName) { list.selectRow (i, true, true); list.scrollToEnsureRowIsOnscreen (i); }
    list.repaint();
}

void PresetBrowser::load (int row)
{
    if (! isPositiveAndBelow (row, shown.size())) return;
    const auto& e = shown.getReference (row);
    if (e.factoryIndex >= 0) proc.setCurrentProgram (e.factoryIndex); else proc.loadPresetFile (e.file);
    proc.updateHostDisplay();
    list.repaint();
}

void PresetBrowser::listBoxItemClicked (int row, const MouseEvent& m)
{
    if (! isPositiveAndBelow (row, shown.size())) return;
    if (m.x < 34)                                          // the star: favourite on / off
    {
        const auto& n = shown.getReference (row).name;
        if (favourites.contains (n)) favourites.removeString (n); else favourites.add (n);
        OmniChainProcessor::setGlobalSetting ("favourites", favourites.joinIntoString ("\n"));
        if (activeTag == "Favourites") applyFilter(); else list.repaintRow (row);
        return;
    }
    load (row);
}

void PresetBrowser::listBoxItemDoubleClicked (int row, const MouseEvent& m) { if (m.x >= 34) { load (row); if (onClose) onClose(); } }

void PresetBrowser::paintListBoxItem (int row, Graphics& g, int w, int h, bool selected)
{
    if (! isPositiveAndBelow (row, shown.size())) return;
    const auto& e = shown.getReference (row);
    const bool current = e.name == proc.currentPresetName;
    if (selected || current) { g.setColour ((current ? Colour (0xff7c9cff) : ocui::text).withAlpha (current ? 0.22f : 0.08f)); g.fillRoundedRectangle (2.0f, 1.0f, (float) w - 4.0f, (float) h - 2.0f, 6.0f); }
    const bool fav = favourites.contains (e.name);
    Path star;                                                  // drawn, not a font glyph (not every font has a star)
    star.addStar ({ 18.0f, (float) h * 0.5f }, 5, 3.6f, 8.5f, -MathConstants<float>::halfPi * 0.0f);
    if (fav) { g.setColour (Colour (0xffffc94d)); g.fillPath (star); }
    else     { g.setColour (ocui::textDim.withAlpha (0.6f)); g.strokePath (star, PathStrokeType (1.2f)); }
    const int split = w * 2 / 5;
    g.setColour (ocui::text);
    g.setFont (Font (14.0f, Font::bold));
    g.drawText (e.name, 38, 2, split - 44, h - 4, Justification::centredLeft, true);
    g.setFont (Font (12.0f));
    g.setColour (ocui::textDim);
    g.drawText (e.chain, split, 2, w - split - 10, h / 2, Justification::centredLeft, true);
    g.setColour (ocui::textDim.withAlpha (0.8f));
    g.drawText ([&] { StringArray t; for (auto& x : e.tags) t.add (tagLabel (x)); return t.joinIntoString ("  "); }(), split, h / 2 - 1, w - split - 10, h / 2, Justification::centredLeft, true);
}

void PresetBrowser::paint (Graphics& g)
{
    g.setColour (ocui::bg0);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 14.0f);
    g.setColour (ocui::track);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 14.0f, 1.0f);
    g.setColour (ocui::textDim);
    g.setFont (Font (12.0f));
    g.drawText (tr (String (shown.size()) + " of " + String (all.size()) + " presets  |  click to load, double-click to load and close, click the star for favourites"),
                getLocalBounds().reduced (18, 10).removeFromBottom (18), Justification::centredLeft);
}

void PresetBrowser::resized()
{
    auto r = getLocalBounds().reduced (18, 14);
    auto top = r.removeFromTop (32);
    closeBtn.setBounds (top.removeFromRight (80));
    top.removeFromRight (10);
    search.setBounds (top);
    r.removeFromTop (10);
    auto tags = r.removeFromTop (26);
    const int tw = tags.getWidth() / jmax (1, tagButtons.size());
    for (auto* b : tagButtons) b->setBounds (tags.removeFromLeft (tw).reduced (2, 0));
    r.removeFromTop (10);
    r.removeFromBottom (24);
    list.setBounds (r);
}

// =====================================================================================
RoutingPanel::RoutingPanel (OmniChainProcessor& p) : proc (p)
{
    r = proc.getRouting();
    for (auto* b : { &serialBtn, &parallelBtn }) { b->setClickingTogglesState (false); b->setColour (TextButton::buttonOnColourId, Colour (0xff7c9cff)); addAndMakeVisible (*b); }
    serialBtn.onClick = [this] { r.parallel = false; store(); };
    parallelBtn.onClick = [this] { r.parallel = true; store(); };
    for (int s = 1; s <= oc::kNumSlots; ++s) { splitBox.addItem ("before slot " + String (s), s); mergeBox.addItem ("after slot " + String (s), s); }
    splitBox.onChange = [this] { r.split = splitBox.getSelectedId() - 1; r.merge = jmax (r.merge, r.split + 1); store(); };
    mergeBox.onChange = [this] { r.merge = mergeBox.getSelectedId(); r.split = jmin (r.split, r.merge - 1); store(); };
    splitLbl.setText ("Split", dontSendNotification); mergeLbl.setText ("Merge", dontSendNotification);
    byLbl.setText ("Paths get", dontSendNotification);
    splitByBox.addItem ("Everything (full range)", 1);
    splitByBox.addItem ("A: lows, B: highs (crossover)", 2);
    splitByBox.setTooltip ("Crossover: path A gets only the lows and path B only the highs, e.g. a clean bass low end with a drive on the highs");
    splitByBox.onChange = [this]
    {
        const bool byFreq = splitByBox.getSelectedId() == 2;
        if (byFreq == (r.xoverHz > 0.0f)) return;
        if (byFreq)
        {
            r.xoverHz = lastXover;
            if (r.levelA == -3.0f && r.levelB == -3.0f) r.levelA = r.levelB = 0.0f;   // the two halves add up to the whole at unity
        }
        else
        {
            lastXover = r.xoverHz; r.xoverHz = 0.0f;
            if (r.levelA == 0.0f && r.levelB == 0.0f) r.levelA = r.levelB = -3.0f;
        }
        store();
    };
    xoverSl.setSliderStyle (Slider::LinearHorizontal);
    xoverSl.setRange (OmniChainProcessor::kXoverMinHz, OmniChainProcessor::kXoverMaxHz, 1.0);
    xoverSl.setSkewFactorFromMidPoint (250.0);
    xoverSl.setTextValueSuffix (" Hz");
    xoverSl.setTextBoxStyle (Slider::TextBoxLeft, false, 64, 20); xoverSl.setDoubleClickReturnValue (true, 200.0);
    xoverSl.setTooltip ("Crossover frequency: below it goes to path A, above it to path B (150-250 Hz suits most basses)");
    xoverSl.onValueChange = [this] { if (r.xoverHz > 0.0f) { r.xoverHz = (float) xoverSl.getValue(); lastXover = r.xoverHz; store(); } };
    addAndMakeVisible (splitByBox); addAndMakeVisible (xoverSl);
    aLbl.setText ("Path A", dontSendNotification); bLbl.setText ("Path B", dontSendNotification);
    aLbl.setColour (Label::textColourId, Colour (0xff4f9dff)); bLbl.setColour (Label::textColourId, Colour (0xffffa94d));
    for (auto* l : { &splitLbl, &mergeLbl, &aLbl, &bLbl, &byLbl }) { l->setFont (Font (13.0f, Font::bold)); addAndMakeVisible (*l); }
    for (auto* c : { &splitBox, &mergeBox }) addAndMakeVisible (*c);
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        laneBtn[s].onClick = [this, s] { r.lanes ^= (1u << s); store(); };
        laneBtn[s].setTooltip ("Click to move this slot between path A and path B");
        addAndMakeVisible (laneBtn[s]);
    }
    for (auto* sl : { &levelA, &levelB })
    {
        sl->setSliderStyle (Slider::LinearHorizontal); sl->setRange (-60.0, 6.0, 0.1); sl->setTextValueSuffix (" dB");
        sl->setTextBoxStyle (Slider::TextBoxLeft, false, 64, 20); sl->setDoubleClickReturnValue (true, -3.0);
        sl->onValueChange = [this] { r.levelA = (float) levelA.getValue(); r.levelB = (float) levelB.getValue(); store(); };
        addAndMakeVisible (*sl);
    }
    for (auto* sl : { &panA, &panB })
    {
        sl->setSliderStyle (Slider::LinearHorizontal); sl->setRange (-100.0, 100.0, 1.0);
        sl->setTextBoxStyle (Slider::TextBoxLeft, false, 64, 20); sl->setDoubleClickReturnValue (true, 0.0);
        sl->textFromValueFunction = [] (double v) { return std::abs (v) < 0.5 ? String ("centre") : (v < 0 ? "L " + String (roundToInt (-v)) : "R " + String (roundToInt (v))); };
        sl->onValueChange = [this] { r.panA = (float) panA.getValue() * 0.01f; r.panB = (float) panB.getValue() * 0.01f; store(); };
        addAndMakeVisible (*sl);
    }
    load();
}

void RoutingPanel::load()
{
    serialBtn.setToggleState (! r.parallel, dontSendNotification);
    parallelBtn.setToggleState (r.parallel, dontSendNotification);
    splitBox.setSelectedId (r.split + 1, dontSendNotification);
    mergeBox.setSelectedId (r.merge, dontSendNotification);
    levelA.setValue (r.levelA, dontSendNotification); levelB.setValue (r.levelB, dontSendNotification);
    panA.setValue (r.panA * 100.0, dontSendNotification); panB.setValue (r.panB * 100.0, dontSendNotification);
    splitByBox.setSelectedId (r.xoverHz > 0.0f ? 2 : 1, dontSendNotification);
    if (r.xoverHz > 0.0f) lastXover = r.xoverHz;
    xoverSl.setValue (lastXover, dontSendNotification);
    for (auto* c : std::initializer_list<Component*> { &splitBox, &mergeBox, &levelA, &levelB, &panA, &panB, &splitLbl, &mergeLbl, &aLbl, &bLbl, &byLbl, &splitByBox }) c->setEnabled (r.parallel);
    xoverSl.setEnabled (r.parallel && r.xoverHz > 0.0f);
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        const bool in = r.parallel && s >= r.split && s < r.merge;
        const bool isB = ((r.lanes >> s) & 1u) != 0;
        const int type = proc.getSlotType (s);
        laneBtn[s].setButtonText (String (s + 1) + "  " + (type == oc::FxNone ? String ("-") : String (oc::getInfo (type).shortName)) + (in ? (isB ? "  (B)" : "  (A)") : ""));
        laneBtn[s].setEnabled (in);
        laneBtn[s].setColour (TextButton::buttonColourId, ! in ? ocui::knobBody : (isB ? Colour (0xff8a5a24) : Colour (0xff2c5aa0)));
    }
    repaint();
}

void RoutingPanel::store() { proc.setRouting (r); r = proc.getRouting(); load(); }

void RoutingPanel::paint (Graphics& g)
{
    g.fillAll (ocui::bg0);
    g.setColour (ocui::text); g.setFont (Font (15.0f, Font::bold));
    g.drawText (tr ("Signal routing"), 12, 8, 300, 22, Justification::centredLeft);
    // little flow diagram: main > split > A / B > merge > main
    auto d = diagram.toFloat();
    if (d.isEmpty()) return;
    g.setFont (Font (11.0f, Font::bold));
    auto box = [&] (Rectangle<float> b, Colour c, const String& t) { g.setColour (c.withAlpha (0.25f)); g.fillRoundedRectangle (b, 5.0f); g.setColour (c); g.drawRoundedRectangle (b, 5.0f, 1.2f); g.drawText (t, b, Justification::centred); };
    const auto dim = ocui::textDim;
    if (! r.parallel) { box (d.reduced (0, d.getHeight() * 0.3f), dim, "1  >  2  >  3  >  4  >  5  >  6  >  7  >  8"); return; }
    auto names = [&] (int lane) { StringArray n; for (int s = r.split; s < r.merge; ++s) if ((int) ((r.lanes >> s) & 1u) == lane) n.add (String (s + 1)); return n.isEmpty() ? String ("dry") : n.joinIntoString (" > "); };
    StringArray pre, post; for (int s = 0; s < r.split; ++s) pre.add (String (s + 1)); for (int s = r.merge; s < oc::kNumSlots; ++s) post.add (String (s + 1));
    const float w = d.getWidth(), y = d.getCentreY();
    auto preB = Rectangle<float> (d.getX(), y - 12, w * 0.22f, 24), postB = Rectangle<float> (d.getRight() - w * 0.22f, y - 12, w * 0.22f, 24);
    auto aB = Rectangle<float> (d.getX() + w * 0.3f, d.getY(), w * 0.4f, 24), bB = Rectangle<float> (d.getX() + w * 0.3f, d.getBottom() - 24, w * 0.4f, 24);
    box (preB, dim, pre.isEmpty() ? "in" : pre.joinIntoString (" > "));
    box (postB, dim, post.isEmpty() ? "out" : post.joinIntoString (" > "));
    const String xo = r.xoverHz > 0.0f ? String (roundToInt (r.xoverHz)) + " Hz" : String();
    box (aB, Colour (0xff4f9dff), (xo.isEmpty() ? String ("A:  ") : "A (< " + xo + "):  ") + names (0));
    box (bB, Colour (0xffffa94d), (xo.isEmpty() ? String ("B:  ") : "B (> " + xo + "):  ") + names (1));
    g.setColour (dim);
    for (auto& t : { aB, bB })
    {
        g.drawLine (preB.getRight(), y, t.getX(), t.getCentreY(), 1.2f);
        g.drawLine (t.getRight(), t.getCentreY(), postB.getX(), y, 1.2f);
    }
}

void RoutingPanel::resized()
{
    auto a = getLocalBounds().reduced (12);
    a.removeFromTop (26);
    auto modes = a.removeFromTop (28);
    serialBtn.setBounds (modes.removeFromLeft (120)); modes.removeFromLeft (8);
    parallelBtn.setBounds (modes.removeFromLeft (140));
    a.removeFromTop (10);
    diagram = a.removeFromTop (70);
    a.removeFromTop (10);
    auto sm = a.removeFromTop (26);
    splitLbl.setBounds (sm.removeFromLeft (50)); splitBox.setBounds (sm.removeFromLeft (150)); sm.removeFromLeft (20);
    mergeLbl.setBounds (sm.removeFromLeft (56)); mergeBox.setBounds (sm.removeFromLeft (150));
    a.removeFromTop (6);
    auto by = a.removeFromTop (26);
    byLbl.setBounds (by.removeFromLeft (76)); splitByBox.setBounds (by.removeFromLeft (230)); by.removeFromLeft (10); xoverSl.setBounds (by);
    a.removeFromTop (8);
    auto lanes1 = a.removeFromTop (26), lanes2 = a.removeFromTop (26);
    const int lw = lanes1.getWidth() / 4;
    for (int s = 0; s < oc::kNumSlots; ++s) laneBtn[s].setBounds ((s < 4 ? lanes1 : lanes2).withX (lanes1.getX() + (s % 4) * lw).withWidth (lw - 4));
    a.removeFromTop (10);
    auto ra = a.removeFromTop (24), rb = a.removeFromTop (24);
    aLbl.setBounds (ra.removeFromLeft (60)); levelA.setBounds (ra.removeFromLeft (ra.getWidth() / 2 - 6)); ra.removeFromLeft (12); panA.setBounds (ra);
    bLbl.setBounds (rb.removeFromLeft (60)); levelB.setBounds (rb.removeFromLeft (rb.getWidth() / 2 - 6)); rb.removeFromLeft (12); panB.setBounds (rb);
}

// =====================================================================================
void StepEditor::paint (Graphics& g)
{
    const float w = (float) getWidth() / 8.0f, h = (float) getHeight();
    g.setColour (ocui::knobBody); g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
    for (int i = 0; i < 8; ++i)
    {
        auto b = Rectangle<float> (i * w + 2.0f, 2.0f, w - 4.0f, h - 4.0f);
        g.setColour (i == playing ? Colour (0xffffe066) : Colour (0xffd9b84a).withAlpha (0.75f));
        g.fillRoundedRectangle (b.withTop (b.getBottom() - jmax (2.0f, b.getHeight() * values[i])), 2.0f);
    }
}

void StepEditor::set (const MouseEvent& e)
{
    const int i = jlimit (0, 7, (int) (e.position.x / ((float) getWidth() / 8.0f)));
    values[i] = jlimit (0.0f, 1.0f, 1.0f - e.position.y / (float) getHeight());
    repaint();
}

ModPanel::ModPanel (OmniChainProcessor& p) : proc (p)
{
    for (int i = 0; i < oc::Engine::kNumMods; ++i)
    {
        auto* c = cols.add (new Col());
        for (int k = 0; k < 5; ++k) c->source.addItem (OmniChainProcessor::kModSources[k], k + 1);
        for (int k = 0; k < 5; ++k) c->shape.addItem (OmniChainProcessor::kModShapes[k], k + 1);
        c->sync.addItem ("Free (Hz)", 1);
        for (int k = 0; k < oc::kNumSync; ++k) c->sync.addItem (String ("Sync ") + oc::kSyncNames[k], k + 2);
        c->source.setTooltip ("LFO: a steady wave.  Envelope: follows how hard you play.  Steps: an 8-step pattern.  Random: smooth random changes.");
        c->sync.setTooltip ("Free running in Hz, or locked to the tempo (one cycle per division; Steps: one step per division)");
        auto slider = [&] (Slider& sl, Label& l, const char* name, double lo, double hi, double mid, const char* suffix)
        {
            sl.setSliderStyle (Slider::LinearHorizontal); sl.setRange (lo, hi, 0.0); sl.setSkewFactorFromMidPoint (mid);
            sl.setTextBoxStyle (Slider::TextBoxRight, false, 62, 18); sl.setTextValueSuffix (suffix); sl.setNumDecimalPlacesToDisplay (2);
            l.setText (name, dontSendNotification); l.setFont (Font (11.0f, Font::bold)); l.setColour (Label::textColourId, ocui::textDim);
            addAndMakeVisible (sl); addAndMakeVisible (l);
        };
        slider (c->rate, c->rateLbl, "Rate", 0.02, 20.0, 1.0, " Hz");
        slider (c->attack, c->attackLbl, "Attack", 1.0, 500.0, 30.0, " ms");
        slider (c->release, c->releaseLbl, "Release", 10.0, 3000.0, 300.0, " ms");
        slider (c->sens, c->sensLbl, "Sensitivity", 0.0, 100.0, 50.0, " %");
        c->attack.setNumDecimalPlacesToDisplay (0); c->release.setNumDecimalPlacesToDisplay (0); c->sens.setNumDecimalPlacesToDisplay (0);
        for (int t = 0; t < 2; ++t)
        {
            slider (c->depth[t], c->depthLbl[t], "Depth", -100.0, 100.0, 0.0, " %");
            c->depth[t].setNumDecimalPlacesToDisplay (0); c->depth[t].setDoubleClickReturnValue (true, 25.0);
            c->depth[t].getProperties().set ("bipolar", true);
            c->target[t].onClick = [this, i, t] { pickTarget (i, t); };
            c->target[t].getProperties().set ("small", true);
            c->target[t].setTooltip ("The knob this modulator moves (you can also right-click any knob)");
            addAndMakeVisible (c->target[t]);
            c->depth[t].onValueChange = [this, i] { store (i); };
        }
        for (auto* cb : { &c->source, &c->shape, &c->sync }) { cb->onChange = [this, i] { store (i); }; addAndMakeVisible (*cb); }
        for (auto* sl : { &c->rate, &c->attack, &c->release, &c->sens }) sl->onValueChange = [this, i] { store (i); };
        c->steps.onChange = [this, i] { store (i); };
        addAndMakeVisible (c->steps);
        load (i);
    }
    addMouseListener (this, true);
    startTimerHz (30);
}

ModPanel::~ModPanel() { stopTimer(); }

void ModPanel::load (int i)
{
    auto& c = *cols[i];
    const auto d = proc.getMod (i);
    c.source.setSelectedId (d.source + 1, dontSendNotification);
    c.shape.setSelectedId (d.shape + 1, dontSendNotification);
    c.sync.setSelectedId (d.sync + 1, dontSendNotification);
    c.rate.setValue (d.rateHz, dontSendNotification);
    c.attack.setValue (d.attackMs, dontSendNotification);
    c.release.setValue (d.releaseMs, dontSendNotification);
    c.sens.setValue (d.sens * 100.0, dontSendNotification);
    for (int k = 0; k < 8; ++k) c.steps.values[k] = d.steps[k];
    for (int t = 0; t < 2; ++t)
    {
        c.depth[t].setValue (d.depth[t] * 100.0, dontSendNotification);
        c.target[t].setButtonText (d.tSlot[t] < 0 ? String ("Target ") + String (t + 1) + ": none" : proc.describeModTarget (d.tSlot[t], d.tKnob[t]));
    }
    const bool on = d.source != 0, env = d.source == 2, lfo = d.source == 1, steps = d.source == 3;
    const bool timed = on && ! env;
    c.shape.setVisible (lfo);
    for (Component* x : { (Component*) &c.sens, (Component*) &c.sensLbl, (Component*) &c.attack, (Component*) &c.attackLbl, (Component*) &c.release, (Component*) &c.releaseLbl }) x->setVisible (env);
    c.sync.setVisible (timed);
    const bool free = timed && d.sync == 0;
    c.rate.setVisible (free); c.rateLbl.setVisible (free);
    c.steps.setVisible (steps);
    for (int t = 0; t < 2; ++t) { c.target[t].setEnabled (on); c.depth[t].setEnabled (on && d.tSlot[t] >= 0); c.depthLbl[t].setEnabled (on); }
    resized();
    repaint();
}

void ModPanel::store (int i)
{
    auto& c = *cols[i];
    auto d = proc.getMod (i);
    d.source = jmax (0, c.source.getSelectedId() - 1);
    d.shape = jmax (0, c.shape.getSelectedId() - 1);
    d.sync = jmax (0, c.sync.getSelectedId() - 1);
    d.rateHz = (float) c.rate.getValue();
    d.attackMs = (float) c.attack.getValue();
    d.releaseMs = (float) c.release.getValue();
    d.sens = (float) c.sens.getValue() * 0.01f;
    for (int k = 0; k < 8; ++k) d.steps[k] = c.steps.values[k];
    for (int t = 0; t < 2; ++t) d.depth[t] = (float) c.depth[t].getValue() * 0.01f;
    proc.setMod (i, d);
    load (i);
}

void ModPanel::pickTarget (int i, int t)
{
    PopupMenu m;
    m.addItem (1, "None");
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        const int type = proc.getSlotType (s);
        if (type == oc::FxNone) continue;
        const auto& info = oc::getInfo (type);
        PopupMenu sub;
        for (int k = 0; k < oc::kParamsPerSlot; ++k)
            if (info.params[k].name != nullptr && info.params[k].curve != oc::Curve::Choice) sub.addItem (100 + s * 10 + k, info.params[k].name);
        m.addSubMenu (String (s + 1) + "  " + info.name, sub);
    }
    SafePointer<ModPanel> self (this);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (cols[i]->target[t]), [self, i, t] (int r)
    {
        if (self == nullptr || r <= 0) return;
        auto d = self->proc.getMod (i);
        if (r == 1) d.tSlot[t] = -1;
        else { d.tSlot[t] = (r - 100) / 10; d.tKnob[t] = (r - 100) % 10; if (std::abs (d.depth[t]) < 0.01f) d.depth[t] = 0.25f; }
        self->proc.setMod (i, d);
        self->load (i);
        if (self->onTouched) self->onTouched();
    });
}

void ModPanel::timerCallback()
{
    for (int i = 0; i < cols.size(); ++i)
    {
        const float v = proc.engine.getModValue (i);
        if (std::abs (v - shown[i]) > 0.004f) { shown[i] = v; repaint (cols[i]->meter.expanded (2)); }
        auto& st = cols[i]->steps;
        if (st.isVisible())
        {
            const int pl = jmin (7, (int) (proc.engine.getModPhase (i) * 8.0f));
            if (pl != st.playing) { st.playing = pl; st.repaint(); }
        }
    }
}

void ModPanel::paint (Graphics& g)
{
    g.fillAll (ocui::bg0);
    g.setColour (ocui::text); g.setFont (Font (15.0f, Font::bold));
    g.drawText (tr ("Modulation"), 12, 8, 300, 22, Justification::centredLeft);
    g.setColour (ocui::textDim); g.setFont (Font (11.5f));
    g.drawText (tr ("Each modulator moves up to two knobs around where you set them. Right-click any knob for a quick assign."), 120, 8, getWidth() - 130, 22, Justification::centredRight);
    for (int i = 0; i < cols.size(); ++i)
    {
        const auto& c = *cols[i];
        g.setColour (ocui::card); g.fillRoundedRectangle (c.area.toFloat(), 8.0f);
        g.setColour (ocui::text); g.setFont (Font (14.0f, Font::bold));
        g.drawText (tr ("Mod " + String (i + 1)), c.area.getX() + 10, c.area.getY() + 6, 80, 20, Justification::centredLeft);
        // live value: bipolar sources fill from the centre
        auto mr = c.meter.toFloat();
        g.setColour (ocui::track); g.fillRoundedRectangle (mr, 3.0f);
        const int src = c.source.getSelectedId() - 1;
        const bool bip = src == 1 || src == 4;
        const float v = jlimit (-1.0f, 1.0f, shown[i]);
        auto fill = bip ? Rectangle<float> (mr.getCentreX() + jmin (0.0f, v) * mr.getWidth() * 0.5f, mr.getY(), std::abs (v) * mr.getWidth() * 0.5f, mr.getHeight())
                        : mr.withWidth (jlimit (0.0f, 1.0f, v) * mr.getWidth());
        g.setColour (Colour (0xffffe066)); g.fillRoundedRectangle (fill, 3.0f);
    }
}

void ModPanel::resized()
{
    auto a = getLocalBounds().reduced (10);
    a.removeFromTop (30);
    const int w = (a.getWidth() - 3 * 8) / 4;
    for (int i = 0; i < cols.size(); ++i)
    {
        auto& c = *cols[i];
        c.area = Rectangle<int> (a.getX() + i * (w + 8), a.getY(), w, a.getHeight());
        auto r = c.area.reduced (8, 6);
        auto top = r.removeFromTop (22);
        top.removeFromLeft (64);
        c.meter = top.reduced (0, 7);
        r.removeFromTop (4);
        c.source.setBounds (r.removeFromTop (24)); r.removeFromTop (6);
        auto row = [&r] (Label& l, Slider& sl) { auto x = r.removeFromTop (34); l.setBounds (x.removeFromTop (14)); sl.setBounds (x); r.removeFromTop (2); };
        auto body = r.removeFromTop (110);
        {
            auto r2 = body;
            std::swap (r, r2);
            if (c.shape.isVisible()) { c.shape.setBounds (r.removeFromTop (24)); r.removeFromTop (6); }
            if (c.sync.isVisible()) { c.sync.setBounds (r.removeFromTop (24)); r.removeFromTop (6); }
            if (c.rate.isVisible()) row (c.rateLbl, c.rate);
            if (c.steps.isVisible()) c.steps.setBounds (r.removeFromTop (jmin (r.getHeight(), 50)));
            if (c.sens.isVisible()) { row (c.sensLbl, c.sens); row (c.attackLbl, c.attack); row (c.releaseLbl, c.release); }
            std::swap (r, r2);
        }
        r.removeFromTop (6);
        for (int t = 0; t < 2; ++t)
        {
            c.target[t].setBounds (r.removeFromTop (24)); r.removeFromTop (2);
            row (c.depthLbl[t], c.depth[t]);
            r.removeFromTop (4);
        }
    }
}

// =====================================================================================
// ---- tile knobs: which control each one shows, per effect type, in the global settings ("type:a,b;type:a,b")
static std::map<int, std::array<int, 2>> readKnobChoices()
{
    std::map<int, std::array<int, 2>> m;
    StringArray items; items.addTokens (OmniChainProcessor::getGlobalSetting ("liveKnobs"), ";", "");
    for (auto& it : items)
    {
        const int t = it.upToFirstOccurrenceOf (":", false, false).getIntValue();
        StringArray c; c.addTokens (it.fromFirstOccurrenceOf (":", false, false), ",", "");
        if (c.size() == 2) m[t] = { jlimit (-1, 9, c[0].getIntValue()), jlimit (-1, 9, c[1].getIntValue()) };
    }
    return m;
}

static bool knobCodeValid (int type, int code)
{
    if (code == LiveView::kCodeMix || code == LiveView::kCodeLevel) return type != oc::FxNone;
    return isPositiveAndBelow (code, oc::kParamsPerSlot) && oc::getInfo (type).params[code].name != nullptr;
}

int LiveView::knobChoice (int type, int which)
{
    const auto m = readKnobChoices();
    if (auto it = m.find (type); it != m.end() && knobCodeValid (type, it->second[(size_t) which])) return it->second[(size_t) which];
    // default: the effect's first two continuous knobs (the Looper's footswitch and record knobs aren't useful here),
    // then Mix
    const auto& info = oc::getInfo (type);
    int found = 0;
    for (int k = 0; k < oc::kParamsPerSlot; ++k)
    {
        const auto& pi = info.params[k];
        if (pi.name == nullptr || pi.curve == oc::Curve::Choice || (type == oc::FxLooper && (k == 0 || k == 6))) continue;
        if (found++ == which) return k;
    }
    return which == 0 || found == 1 ? kCodeMix : kCodeLevel;
}

void LiveView::setKnobChoice (int type, int which, int code)
{
    auto m = readKnobChoices();
    auto cur = m.count (type) ? m[type] : std::array<int, 2> { -1, -1 };
    cur[(size_t) which] = code;
    if (cur[0] < 0 && cur[1] < 0) m.erase (type); else m[type] = cur;
    StringArray out;
    for (auto& [t, c] : m) out.add (String (t) + ":" + String (c[0]) + "," + String (c[1]));
    OmniChainProcessor::setGlobalSetting ("liveKnobs", out.joinIntoString (";"));
}

LiveView::LiveView (OmniChainProcessor& p) : proc (p)
{
    setInterceptsMouseClicks (true, true);
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        boundType[s] = -2;
        for (int w = 0; w < kTileKnobs; ++w)
        {
            boundCode[s][w] = -2;
            auto& kn = knobs[s][w];
            kn.name.setFont (Font (13.0f, Font::bold));
            kn.value.setFont (Font (13.0f));
            kn.slider.onRightClick = [this, s, w] { showKnobMenu (s, w); };
            addChildComponent (kn);
        }
    }
}

LiveView::~LiveView() { stopTimer(); }

void LiveView::bindKnobs()
{
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        const int type = proc.getSlotType (s);
        const auto& info = oc::getInfo (type);
        const Colour acc = type == oc::FxNone ? ocui::track : Colour (0xff000000 | oc::categoryColour (info.category));
        for (int w = 0; w < kTileKnobs; ++w)
        {
            auto& kn = knobs[s][w];
            const int code = type == oc::FxNone ? -1 : knobChoice (type, w);
            kn.setVisible (code >= 0);
            if (type == boundType[s] && code == boundCode[s][w]) continue;
            boundCode[s][w] = code;
            att[s][w].reset();
            if (code < 0) continue;
            const String id = code == kCodeMix ? "mix" : (code == kCodeLevel ? "lvl" : "p" + String (code + 1));
            att[s][w] = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, OmniChainProcessor::pid (s, id), kn.slider);
            kn.setAccent (acc);
            if (code < oc::kParamsPerSlot)
            {
                const auto& pi = info.params[code];
                kn.name.setText (String (pi.name).toUpperCase(), dontSendNotification);
                kn.slider.getProperties().set ("bipolar", pi.min < 0.0f && pi.max > 0.0f && std::abs (pi.min + pi.max) < 1.0e-3f);
                kn.slider.setDoubleClickReturnValue (true, oc::paramToNorm (pi, pi.def));
                kn.parser = [type, code] (const String& t, double& out)
                {
                    float real = 0.0f;
                    if (! oc::parseParam (oc::getInfo (type).params[code], t.toStdString(), real)) return false;
                    out = oc::paramToNorm (oc::getInfo (type).params[code], real);
                    return true;
                };
            }
            else
            {
                kn.name.setText (code == kCodeMix ? "MIX" : "LEVEL", dontSendNotification);
                kn.slider.getProperties().set ("bipolar", false);
                kn.slider.setDoubleClickReturnValue (true, code == kCodeMix ? 100.0 : 0.0);
                kn.parser = nullptr;
            }
            kn.slider.setTooltip (kn.name.getText() + "  " + tr ("(right-click to choose what this knob controls)"));
            kn.value.setText (kn.slider.getTextFromValue (kn.slider.getValue()), dontSendNotification);
        }
        boundType[s] = type;
    }
}

void LiveView::showKnobMenu (int s, int w)
{
    const int type = proc.getSlotType (s);
    if (type == oc::FxNone) return;
    const auto& info = oc::getInfo (type);
    const int cur = knobChoice (type, w);
    PopupMenu m;
    m.addSectionHeader (String (info.name) + ": " + tr ("what this knob controls (in every preset)"));
    for (int k = 0; k < oc::kParamsPerSlot; ++k)
        if (info.params[k].name != nullptr) m.addItem (100 + k, info.params[k].name, true, cur == k);
    m.addItem (100 + kCodeMix, "Mix", true, cur == kCodeMix);
    m.addItem (100 + kCodeLevel, "Level", true, cur == kCodeLevel);
    m.addSeparator();
    m.addItem (1, "Back to the default");
    String target;
    if (cur < oc::kParamsPerSlot) target = "s" + String (s + 1) + ".p" + String (cur + 1);
    else if (cur == kCodeMix) target = "s" + String (s + 1) + ".mix";
    if (proc.usesMidi() && target.isNotEmpty())
    {
        m.addSeparator();
        m.addItem (2, proc.midiMap.indexForTarget (target) >= 0 ? "MIDI learn again" : "MIDI learn: move an expression pedal or knob");
    }
    SafePointer<LiveView> self (this);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (knobs[s][w].slider), [self, s, w, type, target] (int r)
    {
        if (self == nullptr || r <= 0) return;
        if (r == 2) { self->proc.startMidiLearn (target); return; }
        setKnobChoice (type, w, r == 1 ? -1 : r - 100);
        self->bindKnobs();
        self->repaint();
    });
}

void LiveView::timerCallback()
{
    bindKnobs();
    // modulation ring, as on the slot knobs
    for (int s = 0; s < oc::kNumSlots; ++s)
        for (int w = 0; w < kTileKnobs; ++w)
        {
            const int code = boundCode[s][w];
            float range = 0.0f;
            if (code >= 0 && code < oc::kParamsPerSlot)
                for (auto& md : proc.engine.mods)
                    if (md.source.load() != oc::Engine::ModOff)
                        for (int t = 0; t < oc::Engine::kModTargets; ++t)
                            if (md.tSlot[t].load() == s && md.tKnob[t].load() == code) range += std::abs (md.depth[t].load());
            auto& props = knobs[s][w].slider.getProperties();
            props.set ("modRange", range);
            props.set ("modOfs", range > 0.0f ? proc.engine.getModOffset (s, code) : 0.0f);
            if (range > 0.0f || (float) (double) props.getWithDefault ("modShown", 0.0) > 0.0f) knobs[s][w].slider.repaint();
            props.set ("modShown", range);
        }
    repaint();
}

void LiveView::resized()
{
    auto a = getLocalBounds().reduced (16);
    auto top = a.removeFromTop (64);
    closeR = top.removeFromRight (110).reduced (0, 10);
    top.removeFromRight (16);
    prevR = top.removeFromLeft (90);
    nextR = top.removeFromRight (90);
    nameR = top.reduced (12, 0);
    a.removeFromTop (14);
    auto snaps = a.removeFromBottom (96);
    a.removeFromBottom (16);
    const int gw = 12, tw = (a.getWidth() - 3 * gw) / 4, th = (a.getHeight() - gw) / 2;
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        slotTiles[s] = Rectangle<int> (a.getX() + (s % 4) * (tw + gw), a.getY() + (s / 4) * (th + gw), tw, th);
        auto k = slotTiles[s].reduced (12, 10);
        k.removeFromTop (22 + 38);                       // number row and effect name
        const int kw = jmin (k.getWidth() / kTileKnobs, k.getHeight() + 16);
        auto row = k.withSizeKeepingCentre (kw * kTileKnobs, k.getHeight());
        for (int w = 0; w < kTileKnobs; ++w) knobs[s][w].setBounds (row.removeFromLeft (kw).reduced (6, 0));
    }
    const int sw = (snaps.getWidth() - 7 * 8) / 8;
    for (int i = 0; i < 8; ++i) snapTiles[i] = Rectangle<int> (snaps.getX() + i * (sw + 8), snaps.getY(), sw, snaps.getHeight());
}

void LiveView::paint (Graphics& g)
{
    g.fillAll (ocui::bg0.withAlpha (0.97f));
    auto tile = [&g] (Rectangle<int> r, Colour fill, Colour edge)
    {
        g.setColour (fill); g.fillRoundedRectangle (r.toFloat(), 12.0f);
        g.setColour (edge); g.drawRoundedRectangle (r.toFloat().reduced (1.0f), 12.0f, 2.0f);
    };
    tile (prevR, ocui::knobBody, ocui::track); tile (nextR, ocui::knobBody, ocui::track); tile (closeR, ocui::knobBody, ocui::track);
    g.setColour (ocui::text);
    g.setFont (Font (34.0f, Font::bold));
    g.drawText ("<", prevR, Justification::centred); g.drawText (">", nextR, Justification::centred);
    g.setFont (Font (15.0f, Font::bold)); g.drawText (tr ("Close"), closeR, Justification::centred);
    g.setFont (Font (30.0f, Font::bold));
    g.drawFittedText (proc.currentPresetName, nameR, Justification::centred, 1, 0.6f);
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        const int type = proc.getSlotType (s);
        const bool empty = type == oc::FxNone;
        const bool on = ! empty && proc.param (s, "byp")->getValue() < 0.5f;
        const Colour acc = empty ? ocui::track : Colour (0xff000000 | oc::categoryColour (oc::getInfo (type).category));
        tile (slotTiles[s], on ? acc.withAlpha (0.35f) : ocui::card, on ? acc : ocui::track);
        auto r = slotTiles[s].reduced (16, 10);
        auto head = r.removeFromTop (22);
        g.setColour (on ? ocui::text : ocui::textDim);
        g.setFont (Font (16.0f, Font::bold));
        g.drawText (String (s + 1), head, Justification::centredLeft);
        if (! empty)
        {
            g.setColour (on ? acc.brighter (0.4f) : ocui::textDim);
            g.drawText (tr (on ? "ON" : "OFF"), head, Justification::centredRight);
        }
        g.setColour (on ? ocui::text : ocui::textDim);
        g.setFont (Font (24.0f, Font::bold));
        g.drawFittedText (empty ? String ("-") : String (oc::getInfo (type).name), r.removeFromTop (38), Justification::centred, 1, 0.6f);
        for (auto& kn : knobs[s]) kn.setAlpha (on ? 1.0f : 0.55f);
    }
    for (int i = 0; i < 8; ++i)
    {
        const bool cur = i == proc.activeSnap, used = proc.snapshotUsed (i) || i == 0;
        tile (snapTiles[i], cur ? Colour (0xff4fd1a0) : ocui::card, cur ? Colour (0xff4fd1a0) : ocui::track);
        g.setColour (cur ? Colours::black : (used ? ocui::text : ocui::textDim));
        g.setFont (Font (20.0f, Font::bold));
        g.drawFittedText (proc.getSnapshotName (i), snapTiles[i].reduced (6), Justification::centred, 2, 0.6f);
    }
}

// a click on a tile (anywhere but its knobs) switches the effect; the knobs take their own clicks
void LiveView::mouseUp (const MouseEvent& e)
{
    const auto pt = e.getEventRelativeTo (this).getPosition();
    if (closeR.contains (pt)) { if (onClose) onClose(); return; }
    if (prevR.contains (pt) || nextR.contains (pt)) { proc.stepPreset (prevR.contains (pt) ? -1 : 1); if (onPresetChanged) onPresetChanged(); bindKnobs(); repaint(); return; }
    for (int s = 0; s < oc::kNumSlots; ++s)
        if (slotTiles[s].contains (pt) && proc.getSlotType (s) != oc::FxNone)
        {
            auto* b = proc.param (s, "byp");
            b->beginChangeGesture(); b->setValueNotifyingHost (b->getValue() < 0.5f ? 1.0f : 0.0f); b->endChangeGesture();
            proc.historyTick (true);
            repaint();
            return;
        }
    for (int i = 0; i < 8; ++i)
        if (snapTiles[i].contains (pt)) { proc.historyTick (true); proc.selectSnapshot (i); repaint(); return; }
}

// =====================================================================================
TunerOverlay::TunerOverlay (OmniChainProcessor& p) : proc (p)
{
    setInterceptsMouseClicks (true, false);
}

void TunerOverlay::timerCallback()
{
    const double rate = proc.getSampleRate();
    scratch.resize ((size_t) oc::YinTuner::samplesNeeded (rate));   // more samples at 88.2-192 kHz, so low B still fits
    proc.copyTunerInput (scratch.data(), (int) scratch.size());
    const auto r = yin.detect (scratch.data(), (int) scratch.size(), rate);
    if (r.hz > 0.0f && r.clarity > 0.6f) { shown = r; holdFrames = 12; }
    else if (holdFrames > 0) --holdFrames;
    else shown = {};
    needle += ((shown.hz > 0 ? shown.cents : 0.0f) - needle) * 0.45f;
    repaint();
}

void TunerOverlay::paint (Graphics& g)
{
    g.setColour (ocui::bg0);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 14.0f);
    g.setColour (ocui::track);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 14.0f, 1.0f);
    auto r = getLocalBounds().reduced (30);
    const bool has = shown.hz > 0.0f;
    const bool inTune = has && std::abs (shown.cents) < 3.0f;
    const Colour good (0xff4fd1a0), off (0xffffc94d);

    g.setColour (has ? (inTune ? good : ocui::text) : ocui::textDim);
    g.setFont (Font (150.0f, Font::bold));
    auto noteArea = r.removeFromTop (r.getHeight() / 2);
    g.drawText (has ? String (oc::YinTuner::noteName (shown.midi)) : String ("--"), noteArea, Justification::centredBottom);
    if (has)
    {
        g.setFont (Font (28.0f, Font::bold));
        g.setColour (ocui::textDim);
        g.drawText (String (shown.midi / 12 - 1), noteArea.withTrimmedLeft (noteArea.getWidth() / 2 + 70).withTrimmedBottom (20), Justification::bottomLeft);
    }

    // cents scale
    auto scale = r.removeFromTop (70).reduced (jmax (40, r.getWidth() / 6), 10).toFloat();
    g.setColour (ocui::track);
    g.fillRoundedRectangle (scale.withSizeKeepingCentre (scale.getWidth(), 6.0f), 3.0f);
    for (int c = -50; c <= 50; c += 10)
    {
        const float x = scale.getX() + scale.getWidth() * (float) (c + 50) / 100.0f;
        const float h = c == 0 ? 34.0f : (c % 50 == 0 ? 22.0f : 14.0f);
        g.setColour (c == 0 ? good : ocui::textDim);
        g.fillRect (x - (c == 0 ? 1.5f : 0.75f), scale.getCentreY() - h * 0.5f, c == 0 ? 3.0f : 1.5f, h);
    }
    if (has)
    {
        const float x = scale.getX() + scale.getWidth() * (jlimit (-50.0f, 50.0f, needle) + 50.0f) / 100.0f;
        g.setColour (inTune ? good : off);
        g.fillRoundedRectangle (x - 4.0f, scale.getCentreY() - 24.0f, 8.0f, 48.0f, 4.0f);
    }
    g.setFont (Font (18.0f));
    g.setColour (ocui::textDim);
    String info = has ? (String (shown.cents >= 0 ? "+" : "") + String (shown.cents, 1) + " cents   |   " + String (shown.hz, 2) + " Hz")
                      : String ("Play a single open string");
    g.drawText (info, r.removeFromTop (40), Justification::centred);
    g.setFont (Font (13.0f));
    g.drawText (tr ("Output is muted while the tuner is on. Click anywhere here or press Tuner again to close."), r.removeFromTop (30), Justification::centred);
}

// =====================================================================================
// The input-channel choice, in More and on the app's toolbar
static void addInputModeItems (PopupMenu& m, OmniChainProcessor& proc, int firstId)
{
    const int cur = proc.inputMode.load();
    m.addSectionHeader ("Which inputs feed OmniChain");
    for (int k = 0; k < OmniChainProcessor::NumInputModes; ++k)
        m.addItem (firstId + k, OmniChainProcessor::inputModeName (k), true, cur == k);
    m.addItem (-1, "Guitar or mic in one input: choose that input, it plays in both ears", false);
    m.addItem (-1, "Stereo: keyboards, stereo pedals, a stereo track", false);
}

StandaloneBar::StandaloneBar (OmniChainProcessor& p) : proc (p)
{
    addAndMakeVisible (inModeBtn);
    inModeBtn.setTooltip ("Which input of your audio interface your guitar is in. Pick one input and you hear it in both ears, with no hiss from the other inputs.");
    inModeBtn.onClick = [this]
    {
        PopupMenu m;
        SafePointer<StandaloneBar> safe (this);
       #if JucePlugin_Build_Standalone
        // the interface's own inputs, one by one (whatever the driver shows, pairs or not): only the chosen ones are opened
        if (auto* h = StandalonePluginHolder::getInstance())
            if (auto* dev = h->deviceManager.getCurrentAudioDevice())
            {
                const auto names = dev->getInputChannelNames();
                const auto active = dev->getActiveInputChannels();
                const int nAct = active.countNumberOfSetBits(), im = proc.inputMode.load();
                const int nIn = jmin (names.size(), 32);
                m.addSectionHeader (dev->getName() + ": " + tr ("which input is your guitar in?"));
                for (int c = 0; c < nIn; ++c)
                {
                    String label = tr ("Input " + String (c + 1));
                    if (names[c].isNotEmpty() && ! names[c].equalsIgnoreCase (label)) label << "   (" << names[c] << ")";
                    m.addItem (100 + c, label, true, nAct == 1 && active[c] && im != OmniChainProcessor::InMono2);
                }
                if (nIn >= 2)
                {
                    m.addSeparator();
                    for (int c = 0; c + 1 < nIn; c += 2)
                    {
                        const bool both = nAct == 2 && active[c] && active[c + 1];
                        const String pair = String (c + 1) + " + " + String (c + 2);
                        m.addItem (300 + c, tr ("Inputs " + pair + " mixed (two guitars, or guitar + mic)"), true, both && im == OmniChainProcessor::InMonoMix);
                        m.addItem (200 + c, tr ("Inputs " + pair + " in stereo (keyboards, stereo pedals)"), true, both && im == OmniChainProcessor::InStereo);
                    }
                }
                m.addSeparator();
                m.addItem (-1, tr ("Only the inputs you pick are opened, so an empty input adds no hiss."), false);
                m.addItem (-1, tr ("Works with any audio interface. On Windows, its ASIO driver (Audio settings) gives the lowest latency."), false);
                PopupMenu adv;
                addInputModeItems (adv, proc, 1);
                m.addSubMenu (tr ("Advanced: how the open inputs are used"), adv);
            }
       #endif
        if (m.getNumItems() == 0) addInputModeItems (m, proc, 1);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&inModeBtn), [safe] (int r)
        {
            if (safe == nullptr) return;
            if (r >= 1 && r <= OmniChainProcessor::NumInputModes) { safe->proc.inputMode = r - 1; return; }
           #if JucePlugin_Build_Standalone
            if (r >= 100 && r < 400)
                if (auto* h = StandalonePluginHolder::getInstance())
                {
                    const int c = (r % 100);
                    BigInteger chans;
                    chans.setBit (c);
                    int mode = OmniChainProcessor::InMono1;           // the one open input arrives first
                    if (r >= 200) { chans.setBit (c + 1); mode = r >= 300 ? OmniChainProcessor::InMonoMix : OmniChainProcessor::InStereo; }
                    auto setup = h->deviceManager.getAudioDeviceSetup();
                    setup.inputChannels = chans;
                    setup.useDefaultInputChannels = false;
                    const auto err = h->deviceManager.setAudioDeviceSetup (setup, true);
                    if (err.isNotEmpty())
                    {
                        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, tr ("Input"), err);
                        return;
                    }
                    safe->proc.inputMode = mode;
                    h->saveAudioDeviceState();
                }
           #endif
        });
    };
    for (auto* b : { (Button*) &audioBtn, (Button*) &inputBtn, (Button*) &tapBtn, (Button*) &metroBtn, (Button*) &tunerBtn, (Button*) &recBtn, (Button*) &folderBtn, (Button*) &midiBtn }) addAndMakeVisible (*b);
    midiBtn.setTooltip ("MIDI footswitches and expression pedals: see and change your mappings. To map: right-click any knob or button.");
    midiBtn.onClick = [this]
    {
        SafePointer<StandaloneBar> safe (this);
        showMidiMenu (proc, &midiBtn, [safe] { if (safe != nullptr) safe->audioBtn.triggerClick(); },
                      [safe] { if (safe != nullptr && safe->onOpenMidiLayout) safe->onOpenMidiLayout(); });
    };
    enableMidiLearn (proc, tapBtn.onRightClick, "tempo.tap");
    enableMidiLearn (proc, metroBtn.onRightClick, "metronome");
    enableMidiLearn (proc, tunerBtn.onRightClick, "tuner");
    enableMidiLearn (proc, recBtn.onRightClick, "record");
    for (juce::TextButton* b : { (juce::TextButton*) &inputBtn, (juce::TextButton*) &metroBtn, (juce::TextButton*) &tunerBtn, (juce::TextButton*) &recBtn })
    {
        b->setClickingTogglesState (true);
        b->setColour (TextButton::buttonOnColourId, Colour (0xff35518a));
    }
    recBtn.setColour (TextButton::buttonOnColourId, Colour (0xffb3262e));
    inputBtn.setColour (TextButton::buttonOnColourId, Colour (0xff1f7a5a));
    audioBtn.setTooltip ("Choose your audio interface, inputs, sample rate and buffer size (smaller buffer = lower latency)");
    inputBtn.setTooltip ("Turn your guitar input on or off. It starts muted to avoid feedback through laptop speakers.");
    tapBtn.setTooltip ("Tap four times in time to set the tempo for synced delays, tremolos, glitches and arps");
    recBtn.setTooltip ("Record what you play (with all effects) to a WAV file in Documents/OmniChain Recordings, plus the dry DI so you can reamp it later");

    audioBtn.onClick = []
    {
       #if JucePlugin_Build_Standalone
        if (auto* h = StandalonePluginHolder::getInstance()) h->showAudioSettingsDialog();
       #endif
    };
    inputBtn.onClick = [this]
    {
       #if JucePlugin_Build_Standalone
        if (auto* h = StandalonePluginHolder::getInstance()) h->getMuteInputValue() = ! inputBtn.getToggleState();
       #endif
    };
    tapBtn.onClick = [this] { tap(); };
    metroBtn.onClick = [this] { proc.metronomeOn = metroBtn.getToggleState(); };
    tunerBtn.onClick = [this] { proc.tunerOn = tunerBtn.getToggleState(); };
    recBtn.onClick = [this]
    {
        if (recBtn.getToggleState()) { if (! proc.startRecording()) recBtn.setToggleState (false, dontSendNotification); }
        else proc.stopRecording();
    };
    folderBtn.onClick = [this] { showRecordingsMenu(); };
    folderBtn.setTooltip ("Open the recordings folder, reamp a DI file (play it through your sound) or render one to a WAV");

    bpm.setSliderStyle (Slider::LinearHorizontal);
    bpm.setTextBoxStyle (Slider::TextBoxLeft, false, 84, 22);
    bpm.setRange (30.0, 300.0, 0.01);
    bpm.setNumDecimalPlacesToDisplay (2);
    bpm.setTextValueSuffix (" BPM");
    bpm.setValue (proc.hostlessBpm.load(), dontSendNotification);
    bpm.setDoubleClickReturnValue (true, 120.0);
    bpm.setColour (Slider::trackColourId, Colour (0xff7c9cff));
    bpm.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    bpm.onValueChange = [this] { proc.hostlessBpm = (float) bpm.getValue(); };
    bpm.setTooltip ("Song tempo for tempo-synced effects. Click the number to type an exact tempo, e.g. 92.5");
    addAndMakeVisible (bpm);

    metroVol.setSliderStyle (Slider::LinearHorizontal);
    metroVol.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
    metroVol.setRange (0.0, 1.0);
    metroVol.setValue (proc.metronomeVol.load(), dontSendNotification);
    metroVol.setColour (Slider::trackColourId, Colour (0xff7c9cff));
    metroVol.onValueChange = [this] { proc.metronomeVol = (float) metroVol.getValue(); };
    metroVol.setTooltip ("Metronome volume");
    addAndMakeVisible (metroVol);

    recTime.setFont (Font (13.0f, Font::bold));
    recTime.setMinimumHorizontalScale (0.55f);
    recTime.setColour (Label::textColourId, Colour (0xffff6b6b));
    addAndMakeVisible (recTime);
    startTimerHz (10);
}

void StandaloneBar::tap()
{
    proc.tapTempo (Time::getMillisecondCounterHiRes());
    bpm.setValue (proc.hostlessBpm.load(), dontSendNotification);
}

// Everything about MIDI footswitches and pedals in one menu (the app's MIDI button, or More in OmniChain MIDI)
void showMidiMenu (OmniChainProcessor& proc, Component* target, std::function<void()> openMidiDevices, std::function<void()> openLayout)
{
    auto& mm = proc.midiMap;
    PopupMenu m;
    m.addSectionHeader ("MIDI footswitches and pedals");
    m.addItem (-1, "To map one: right-click any knob or button, choose MIDI learn, then press the switch", false);
    if (openLayout != nullptr) m.addItem (7, "Foot controller: layout, program changes, clock...");
    if (mm.learnTarget.isNotEmpty()) m.addItem (3, oc_i18n::trf ("Cancel MIDI learn (%1)", { proc.describeMidiTarget (mm.learnTarget) }));
    m.addSeparator();
    if (mm.bindings.isEmpty()) m.addItem (-1, "No mappings yet", false);
    for (int i = 0; i < mm.bindings.size(); ++i)
    {
        const auto& b = mm.bindings.getReference (i);
        PopupMenu sub;
        if (MidiMap::kindOf (b.target) != MidiTargetKind::Continuous && b.source != MidiBinding::Program)
            sub.addItem (1000 + i, "Latching pedal (on / off on alternate presses)", true, b.latching);
        sub.addItem (2000 + i, "Learn again");
        sub.addItem (3000 + i, "Remove");
        m.addSubMenu (MidiMap::describeSource (b) + "  >  " + proc.describeMidiTarget (b.target), sub);
    }
    m.addSeparator();
    m.addItem (4, "Program Change messages pick presets", true, mm.programChangeSelectsPresets);
    m.addItem (5, "Remove all mappings", ! mm.bindings.isEmpty());
    if (openMidiDevices != nullptr) m.addItem (6, "MIDI devices: Audio settings...");
    m.addItem (-1, "Last MIDI received: " + (mm.lastReceived.isEmpty() ? String ("nothing yet") : mm.lastReceived), false);
    Component::SafePointer<Component> safeTarget (target);
    auto opts = PopupMenu::Options();
    if (target != nullptr) opts = opts.withTargetComponent (target);
    auto* pp = &proc;
    m.showMenuAsync (opts, [pp, safeTarget, openMidiDevices, openLayout] (int r)
    {
        if (safeTarget == nullptr || r <= 0) return;   // the window closed
        auto& pr = *pp; auto& map = pr.midiMap;
        if (r == 3) map.learnTarget.clear();
        else if (r == 4) { map.programChangeSelectsPresets = ! map.programChangeSelectsPresets; pr.saveMidiMap(); }
        else if (r == 5) { map.bindings.clear(); pr.saveMidiMap(); }
        else if (r == 6) { if (openMidiDevices != nullptr) openMidiDevices(); }
        else if (r == 7) { if (openLayout != nullptr) openLayout(); }
        else if (r >= 1000 && r < 2000 && isPositiveAndBelow (r - 1000, map.bindings.size())) { auto& b = map.bindings.getReference (r - 1000); b.latching = ! b.latching; b.last = -1.0f; pr.saveMidiMap(); }
        else if (r >= 2000 && r < 3000 && isPositiveAndBelow (r - 2000, map.bindings.size())) pr.startMidiLearn (map.bindings.getReference (r - 2000).target);
        else if (r >= 3000 && isPositiveAndBelow (r - 3000, map.bindings.size())) { map.bindings.remove (r - 3000); pr.saveMidiMap(); }
    });
}

void StandaloneBar::showRecordingsMenu()
{
    PopupMenu m;
    m.addItem (1, tr ("Open the recordings folder"));
    m.addSeparator();
    m.addItem (2, tr ("Reamp: play a DI file through your sound..."));
    if (proc.isReamping()) m.addItem (3, tr ("Stop reamping"));
    m.addItem (4, tr ("Loop the DI file"), true, proc.reampLoop.load());
    m.addItem (5, tr ("Render a DI file through your sound to a WAV..."), ! proc.isRendering());
    m.addSeparator();
    m.addItem (6, tr ("Record the dry DI too"), true, proc.recordDI.load());
    m.addSeparator();
    m.addItem (7, tr ("Open the audio log"), oc_audio::logFile().existsAsFile());
    SafePointer<StandaloneBar> safe (this);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&folderBtn), [safe] (int r)
    {
        if (safe == nullptr) return;
        auto& p = safe->proc;
        if (r == 1) OmniChainProcessor::getRecordingsFolder().startAsProcess();
        else if (r == 2) safe->pickDI (false);
        else if (r == 3) p.stopReamp();
        else if (r == 4) p.reampLoop = ! p.reampLoop.load();
        else if (r == 5) safe->pickDI (true);
        else if (r == 6) p.recordDI = ! p.recordDI.load();
        else if (r == 7) oc_audio::logFile().startAsProcess();
    });
}

void StandaloneBar::pickDI (bool render)
{
    const File start = proc.lastDIRecording.existsAsFile() ? proc.lastDIRecording : OmniChainProcessor::getRecordingsFolder().getChildFile ("x");
    chooser = std::make_unique<FileChooser> (render ? tr ("Pick a DI file to render") : tr ("Pick a DI file to reamp"), start, "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    SafePointer<StandaloneBar> safe (this);
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [safe, render] (const FileChooser& fc)
    {
        if (safe == nullptr || fc.getResult() == File()) return;
        String err;
        const bool ok = render ? safe->proc.startRender (fc.getResult(), err) : safe->proc.startReamp (fc.getResult(), err);
        if (! ok) { safe->note = tr (err); safe->noteUntil = Time::getMillisecondCounterHiRes() + 5000.0; }
    });
}

// the sound stopped arriving from the device (see AudioWatchdog.h): restart it, and write down what happened
void StandaloneBar::watchAudio()
{
   #if JucePlugin_Build_Standalone
    auto* h = StandalonePluginHolder::getInstance();
    if (h == nullptr) return;
    auto& dm = h->deviceManager;
    auto* dev = dm.getCurrentAudioDevice();
    const String id = dev == nullptr ? String() : dev->getTypeName() + dev->getName() + String (dev->getCurrentSampleRate()) + "/" + String (dev->getCurrentBufferSizeSamples())
                                                    + dev->getActiveInputChannels().toString (2);
    const bool reopening = dev == nullptr && watchdog.isDown();     // our restart couldn't open it yet: keep trying
    if (id != watchedDevice && ! reopening)
    {
        watchedDevice = id; watchdog.rearm();
        oc_audio::log ("OmniChain " JucePlugin_VersionString " | " + SystemStats::getOperatingSystemName() + " | " + oc_audio::describeDevice (dm));
    }
    // leave the device alone while a dialog (Audio settings, the driver's own panel) is open
    const bool watch = (dev != nullptr || reopening) && Component::getNumCurrentlyModalComponents() == 0;
    const auto finished = proc.blocksFinished.load (std::memory_order_acquire);
    const auto started = proc.blocksStarted.load (std::memory_order_relaxed);
    auto say = [this] (const String& s) { note = tr (s); noteUntil = Time::getMillisecondCounterHiRes() + 10000.0; };
    auto warn = [this] { AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, tr ("The sound has stopped"),
        tr ("OmniChain can't restart the sound by itself. Save your preset, then close OmniChain and open it again.\n\nWhat happened is in the audio log (Recordings > Open the audio log).")); };
    switch (watchdog.tick (Time::getMillisecondCounterHiRes(), started, finished, watch))
    {
        case AudioWatchdog::Action::none: break;
        case AudioWatchdog::Action::restart:
        {
            // written before the restart, in case the driver hangs while closing
            oc_audio::log ("STOPPED: no audio for " + String (roundToInt (watchdog.stalledMs)) + " ms, after " + String (finished) + " blocks. Restart "
                           + String (watchdog.restarts) + " of " + String (AudioWatchdog::kMaxRestarts) + " | " + oc_audio::describeDevice (dm));
            const bool ok = oc_audio::restartAudio (dm);
            oc_audio::log (String (ok ? "device reopened" : "device did NOT reopen") + " | " + oc_audio::describeDevice (dm));
            break;
        }
        case AudioWatchdog::Action::recovered:
            oc_audio::log ("audio is running again");
            say ("Sound restarted");
            break;
        case AudioWatchdog::Action::stuckInside:
        {
            const int slot = proc.engine.getRunningSlot();
            oc_audio::log ("STUCK inside OmniChain's own processing, " + (slot >= 0 ? "slot " + String (slot + 1) + " (" + oc::getInfo (proc.getSlotType (slot)).name + ")" : String ("outside the slots"))
                           + ", preset " + proc.currentPresetName + " | " + oc_audio::describeDevice (dm));
            warn();
            break;
        }
        case AudioWatchdog::Action::gaveUp:
            oc_audio::log ("gave up restarting | " + oc_audio::describeDevice (dm));
            warn();
            break;
    }
   #endif
}

void StandaloneBar::timerCallback()
{
    watchAudio();
   #if JucePlugin_Build_Standalone
    if (auto* h = StandalonePluginHolder::getInstance())
    {
        const bool live = ! (bool) h->getMuteInputValue().getValue();
        inputBtn.setToggleState (live, dontSendNotification);
        inputBtn.setButtonText (live ? "Input: on" : "Input: muted");
    }
   #endif
    {
        const int im = proc.inputMode.load();
        String text = im == OmniChainProcessor::InMono1 ? "Mono 1" : im == OmniChainProcessor::InMono2 ? "Mono 2"
                    : im == OmniChainProcessor::InMonoMix ? "Mono 1+2" : "Stereo";   // "Stereo" stays English: knobs share that name
       #if JucePlugin_Build_Standalone
        // in the app, name the interface's real input(s)
        if (auto* h = StandalonePluginHolder::getInstance())
            if (auto* dev = h->deviceManager.getCurrentAudioDevice())
            {
                const auto active = dev->getActiveInputChannels();
                const int nAct = active.countNumberOfSetBits(), a = active.findNextSetBit (0), b = active.findNextSetBit (a + 1);
                if (nAct == 0) text = tr ("No input");
                else if (nAct == 1) text = tr ("In " + String (a + 1));
                else if (nAct == 2 && im == OmniChainProcessor::InMono1) text = tr ("In " + String (a + 1));
                else if (nAct == 2 && im == OmniChainProcessor::InMono2) text = tr ("In " + String (b + 1));
                else if (nAct == 2) text = "In " + String (a + 1) + "+" + String (b + 1) + (im == OmniChainProcessor::InStereo ? " St" : "");
            }
       #endif
        if (inModeBtn.getButtonText() != text) inModeBtn.setButtonText (text);
    }
    tunerBtn.setToggleState (proc.tunerOn.load(), dontSendNotification);
    recBtn.setToggleState (proc.isRecording(), dontSendNotification);
    recBtn.setButtonText (proc.isRecording() ? "Stop" : "Record");
    if (proc.isRecording())
    {
        const int t = (int) proc.getRecordingSeconds();
        recTime.setText (String (t / 60) + ":" + String (t % 60).paddedLeft ('0', 2), dontSendNotification);
    }
    else if (proc.isRendering()) recTime.setText (oc_i18n::trf ("Render %1%", { String (roundToInt (proc.getRenderProgress() * 100.0f)) }), dontSendNotification);
    else if (proc.isReamping())
    {
        const int t = (int) proc.getReampSeconds();
        recTime.setText (oc_i18n::trf ("Reamp %1", { String (t / 60) + ":" + String (t % 60).paddedLeft ('0', 2) }), dontSendNotification);
    }
    else if (Time::getMillisecondCounterHiRes() < noteUntil) recTime.setText (note, dontSendNotification);
    else recTime.setText (proc.lastRecording.existsAsFile() ? "Saved" : "", dontSendNotification);
    if (proc.renderSerial != shownRender)
    {
        shownRender = proc.renderSerial;
        note = proc.renderMessage; noteUntil = Time::getMillisecondCounterHiRes() + 6000.0;
        recTime.setTooltip (proc.lastRender.getFullPathName());
    }
    if (! bpm.isMouseButtonDown() && std::abs (bpm.getValue() - proc.hostlessBpm.load()) > 0.5) bpm.setValue (proc.hostlessBpm.load(), dontSendNotification);
}

void StandaloneBar::paint (Graphics& g)
{
    g.setColour (ocui::bg1.brighter (0.06f));
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    if (proc.isRecording())
    {
        g.setColour (Colour (0xffff4d4d));
        g.fillEllipse (recBtn.getRight() + 8.0f, (float) getHeight() * 0.5f - 5.0f, 10.0f, 10.0f);
    }
}

void StandaloneBar::resized()
{
    auto r = getLocalBounds().reduced (8, 6);
    audioBtn.setBounds (r.removeFromLeft (120)); r.removeFromLeft (8);
    inputBtn.setBounds (r.removeFromLeft (112)); r.removeFromLeft (4);
    inModeBtn.setBounds (r.removeFromLeft (86)); r.removeFromLeft (8);
    bpm.setBounds (r.removeFromLeft (140)); r.removeFromLeft (6);
    tapBtn.setBounds (r.removeFromLeft (52)); r.removeFromLeft (22);
    metroBtn.setBounds (r.removeFromLeft (96)); r.removeFromLeft (6);
    metroVol.setBounds (r.removeFromLeft (84)); r.removeFromLeft (22);
    tunerBtn.setBounds (r.removeFromLeft (72)); r.removeFromLeft (8);
    midiBtn.setBounds (r.removeFromLeft (64));
    folderBtn.setBounds (r.removeFromRight (100)); r.removeFromRight (6);
    recTime.setBounds (r.removeFromRight (64)); r.removeFromRight (22);
    recBtn.setBounds (r.removeFromRight (80));
}

// =====================================================================================
OmniChainPanel::OmniChainPanel (OmniChainProcessor& p) : proc (p)
{
    setLookAndFeel (&lnf);
    for (int i = 0; i < oc::kNumSlots; ++i)
    {
        cards[i] = std::make_unique<SlotCard> (proc, *this, i);
        addAndMakeVisible (*cards[i]);
    }

    rebuildPresetMenu();
    presetBox.onChange = [this]
    {
        const int id = presetBox.getSelectedId();
        if (id <= 0) return;
        if (id < 1000) { proc.setCurrentProgram (id - 1); proc.updateHostDisplay(); }
        else if (isPositiveAndBelow (id - 1001, userPresets.size())) proc.loadPresetFile (userPresets[id - 1001]);
        shownPreset = proc.currentPresetName;
    };
    presetBox.getProperties().set ("noTr", true);
    addAndMakeVisible (presetBox);
    prevBtn.onClick = [this] { stepPreset (-1); };
    nextBtn.onClick = [this] { stepPreset (1); };
    // undo / redo and A/B compare
    for (auto* b : { &undoBtn, &redoBtn, &aBtn, &bBtn, &abCopyBtn, &browseBtn, &routeBtn }) { b->getProperties().set ("small", oc_i18n::current() == oc_i18n::Japanese); addAndMakeVisible (*b); }
    routeBtn.setTooltip ("Signal routing: one chain, or split into two parallel paths (dual amps, wet/dry, parallel compression)");
    routeBtn.onClick = [this]
    {
        if (routeBox != nullptr) { routeBox->dismiss(); return; }
        auto c = std::make_unique<RoutingPanel> (proc);
        c->setSize (560, 364);
        routeBox = &CallOutBox::launchAsynchronously (std::move (c), routeBtn.getScreenBounds(), nullptr);
    };
    undoBtn.setTooltip ("Undo the last change (Ctrl+Z / Cmd+Z)");
    redoBtn.setTooltip ("Redo (Ctrl+Shift+Z or Ctrl+Y)");
    aBtn.setTooltip ("A/B compare: sound A");
    bBtn.setTooltip ("A/B compare: sound B (starts as a copy of A - change it, then flip between them)");
    abCopyBtn.setTooltip ("Copy the sound you hear now to the other A/B slot");
    for (auto* b : { &aBtn, &bBtn }) { b->setClickingTogglesState (false); b->getProperties().set ("showOn", true); b->setColour (TextButton::buttonOnColourId, Colour (0xff7c9cff)); }
    undoBtn.onClick = [this] { proc.undo(); };
    redoBtn.onClick = [this] { proc.redo(); };
    aBtn.onClick = [this] { proc.historyTick (true); proc.switchAB (0); };
    bBtn.onClick = [this] { proc.historyTick (true); proc.switchAB (1); };
    abCopyBtn.onClick = [this] { proc.copyABToOther(); };
    // snapshots: 8 variations of the knobs in this preset, switched without gaps
    snapLbl.setText ("Snapshots", dontSendNotification);
    snapLbl.setFont (Font (11.0f, Font::bold)); snapLbl.setColour (Label::textColourId, ocui::textDim);
    snapLbl.setJustificationType (Justification::centredRight);
    addAndMakeVisible (snapLbl);
    for (int i = 0; i < OmniChainProcessor::kNumSnaps; ++i)
    {
        auto* b = snapBtns.add (new RCButton (String (i + 1)));
        b->setColour (TextButton::buttonOnColourId, Colour (0xff4fd1a0));
        b->setColour (TextButton::textColourOnId, Colours::black);
        b->getProperties().set ("showOn", true);
        b->getProperties().set ("small", true);
        b->getProperties().set ("noTr", true);
        b->setTooltip ("Snapshot " + String (i + 1) + ": click to switch (delay and reverb tails carry on). Right-click to rename, copy or clear. A new snapshot starts as a copy of the one you're on.");
        b->onClick = [this, i] { userTouched = true; proc.historyTick (true); proc.selectSnapshot (i); };
        b->onRightClick = [this, i] { showSnapshotMenu (i); };
        addAndMakeVisible (b);
    }
    setWantsKeyboardFocus (true);
    addMouseListener (this, true);                       // any click in the window marks the next change as yours (undoable)
    refreshHeaderButtons();
    enableMidiLearn (proc, prevBtn.onRightClick, "preset.prev");
    enableMidiLearn (proc, nextBtn.onRightClick, "preset.next");
    enableMidiLearn (proc, inKnob.slider.onRightClick, "g.in");
    enableMidiLearn (proc, mixKnob.slider.onRightClick, "g.mix");
    enableMidiLearn (proc, outKnob.slider.onRightClick, "g.out");
    learnBanner.setJustificationType (Justification::centred);
    learnBanner.setFont (Font (13.0f, Font::bold));
    learnBanner.setMinimumHorizontalScale (0.75f);
    learnBanner.setColour (Label::backgroundColourId, Colour (0xff3f6fd1));
    learnBanner.setColour (Label::textColourId, Colours::white);
    learnBanner.setTooltip ("Click to cancel MIDI learn");
    learnBanner.addMouseListener (this, false);
    addChildComponent (learnBanner);
    inputBanner.setJustificationType (Justification::centred);
    inputBanner.setFont (Font (13.0f, Font::bold));
    inputBanner.setMinimumHorizontalScale (0.7f);
    inputBanner.setColour (Label::backgroundColourId, Colour (0xff1f7a5a));
    inputBanner.setColour (Label::textColourId, Colours::white);
    inputBanner.setTooltip (tr ("Click: play that input in both ears. Right-click: keep stereo."));
    inputBanner.addMouseListener (this, false);
    addChildComponent (inputBanner);
    saveBtn.onClick = [this] { savePreset(); };
    loadBtn.onClick = [this] { showMoreMenu(); };
    saveBtn.setTooltip ("Save this sound by name (it appears in the preset list)");
    loadBtn.setTooltip ("Rename, delete, import or export presets; delay trails and NAM CPU settings");
    for (juce::TextButton* b : { (juce::TextButton*) &prevBtn, (juce::TextButton*) &nextBtn, &saveBtn, &loadBtn }) addAndMakeVisible (*b);
    for (int pct : { 75, 90, 100, 115, 125, 150, 175, 200 }) sizeBox.addItem ("Size " + String (pct) + "%", pct);
    sizeBox.setTooltip ("Window size (you can also drag the bottom-right corner)");
    sizeBox.addSeparator();
    sizeBox.addItem ("Standard shape", 1000);
    sizeBox.addItem ("Wide (16:9)", 1001);
    sizeBox.addItem ("Full width (21:9)", 1002);
    sizeBox.onChange = [this]
    {
        const int id = sizeBox.getSelectedId();
        if (id >= 1000)
        {
            const int h = getHeight() > 0 ? getHeight() : 790;
            if (onShapeChosen) onShapeChosen (id == 1000 ? 0 : roundToInt (h * (id == 1001 ? 16.0 / 9.0 : 21.0 / 9.0)), id == 1000 ? 0 : h);
            return;
        }
        if (onScaleChosen && id > 0) onScaleChosen ((float) id / 100.0f);
    };
    addAndMakeVisible (sizeBox);

    const Colour gAcc (0xff7c9cff);
    struct G { ocui::Knob* k; const char* id; const char* name; bool bip; double def; };
    for (auto g : { G { &inKnob, "in", "INPUT", true, 0.0 }, G { &mixKnob, "mix", "MIX", false, 100.0 }, G { &outKnob, "out", "OUTPUT", true, 0.0 } })
    {
        g.k->name.setText (g.name, dontSendNotification);
        g.k->setAccent (gAcc);
        g.k->slider.getProperties().set ("bipolar", g.bip);
        g.k->slider.setDoubleClickReturnValue (true, g.def);
        addAndMakeVisible (*g.k);
    }
    inAtt  = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "in", inKnob.slider);
    mixAtt = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "mix", mixKnob.slider);
    outAtt = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "out", outKnob.slider);
    for (auto* k : { &inKnob, &mixKnob, &outKnob }) k->slider.onValueChange();

    if (proc.isStandalone())
    {
        standaloneBar = std::make_unique<StandaloneBar> (proc);
        addAndMakeVisible (*standaloneBar);
    }
    addChildComponent (tunerOverlay);
    addChildComponent (browser);
    addChildComponent (live);
    addChildComponent (looper);
    addChildComponent (practice);
    addChildComponent (meters);
    addChildComponent (stage);
    addChildComponent (midiLayout);
    midiLayout.onClose = [this] { showMidiLayout (false); };
    if (standaloneBar != nullptr) standaloneBar->onOpenMidiLayout = [this] { showMidiLayout (true); };
    stage.onClose = [this] { showStage (false); };
    stage.onPresetChanged = [this] { userTouched = true; };
    stageBtn.getProperties().set ("small", true);
    addAndMakeVisible (stageBtn);
    stageBtn.setTooltip ("Stage view: huge preset and snapshot names, big buttons and the tuner, for playing live (Esc to leave)");
    stageBtn.onClick = [this] { showStage (true); };
    meters.onClose = [this] { showMeters (false); };
    metersBtn.getProperties().set ("small", true);
    addAndMakeVisible (metersBtn);
    metersBtn.setTooltip ("Meters: spectrum analyser, loudness (LUFS) and true peak, input level guide, CPU per slot");
    metersBtn.onClick = [this] { showMeters (! meters.isVisible()); };
    practice.onClose = [this] { showPractice (false); };
    if (proc.isStandalone())
    {
        practiceBtn.getProperties().set ("small", true);
        addAndMakeVisible (practiceBtn);
        practiceBtn.setTooltip ("Practice: a drum machine, and a song player that slows down, changes key and loops a section");
        practiceBtn.onClick = [this] { showPractice (! practice.isVisible()); };
    }
    live.onClose = [this] { live.setVisible (false); };
    looper.onClose = [this] { looper.setVisible (false); };
    for (auto* b : { &modBtn, &liveBtn, &looperBtn }) { b->getProperties().set ("small", true); addAndMakeVisible (*b); }
    looperBtn.setTooltip ("The Looper: four tracks, waveforms, quantize, sync, fades, saving loops");
    looperBtn.onClick = [this] { if (looper.isVisible()) looper.setVisible (false); else showLooper (-1); };
    modBtn.setTooltip ("Modulation: LFOs, an envelope follower, step sequences and random movement for any knob");
    liveBtn.setTooltip ("Live view: big tiles to switch effects, snapshots and presets on stage, with two knobs per effect");
    modBtn.onClick = [this]
    {
        if (modBox != nullptr) { modBox->dismiss(); return; }
        auto c = std::make_unique<ModPanel> (proc);
        c->onTouched = [this] { userTouched = true; };
        c->setSize (900, 372);
        modBox = &CallOutBox::launchAsynchronously (std::move (c), modBtn.getScreenBounds(), nullptr);
    };
    liveBtn.onClick = [this] { live.setVisible (! live.isVisible()); if (live.isVisible()) live.toFront (true); };
    browser.onClose = [this] { browser.setVisible (false); };
    browseBtn.setTooltip ("Browse presets: search, tags, favourites and your own");
    browseBtn.onClick = [this] { if (browser.isVisible()) { browser.setVisible (false); return; } browser.refresh(); browser.setVisible (true); browser.toFront (true); };
    setSize (1220, proc.isStandalone() ? 836 : 790);
    startTimerHz (30);
}

OmniChainPanel::~OmniChainPanel()
{
    stopTimer();
    for (auto* box : { modBox.getComponent(), routeBox.getComponent() }) delete box;
    setLookAndFeel (nullptr);
}

void OmniChainPanel::rebuildPresetMenu()
{
    presetBox.clear (dontSendNotification);
    presetBox.addSectionHeading ("Factory");
    const auto& f = getFactoryPresets();
    for (int i = 0; i < (int) f.size(); ++i) presetBox.addItem (f[(size_t) i].name, i + 1);
    userPresets = OmniChainProcessor::getUserPresetFolder().findChildFiles (File::findFiles, false, "*.ocpreset");
    userPresets.sort();
    if (! userPresets.isEmpty())
    {
        presetBox.addSectionHeading ("User  (Documents/OmniChain Presets)");
        for (int i = 0; i < userPresets.size(); ++i) presetBox.addItem (userPresets[i].getFileNameWithoutExtension(), 1001 + i);
    }
    presetBox.setText (proc.currentPresetName, dontSendNotification);
    shownPreset = proc.currentPresetName;
}

void OmniChainPanel::stepPreset (int delta)
{
    const int nF = (int) getFactoryPresets().size(), total = nF + userPresets.size();
    int cur = -1;
    for (int i = 0; i < total; ++i)
    {
        const String n = i < nF ? String (getFactoryPresets()[(size_t) i].name) : userPresets[i - nF].getFileNameWithoutExtension();
        if (n == proc.currentPresetName) { cur = i; break; }
    }
    const int next = (cur < 0 ? 0 : (cur + delta + total) % total);
    presetBox.setSelectedId (next < nF ? next + 1 : 1001 + (next - nF), sendNotificationSync);
}

void OmniChainPanel::savePreset (bool askNewName)
{
    bool isFactory = false;
    for (auto& f : getFactoryPresets()) if (proc.currentPresetName == f.name) isFactory = true;
    const String suggestion = askNewName ? String() : (isFactory ? proc.currentPresetName + " (mine)" : proc.currentPresetName);
    auto* aw = new AlertWindow (tr ("Save preset"), tr ("Give this sound a name. It's saved in Documents > OmniChain Presets and appears in the preset list."),
                                MessageBoxIconType::NoIcon, this);
    aw->addTextEditor ("name", suggestion, "Name");
    aw->addButton (tr ("Save"), 1, KeyPress (KeyPress::returnKey));
    aw->addButton (tr ("Cancel"), 0, KeyPress (KeyPress::escapeKey));
    SafePointer<OmniChainPanel> safe (this);
    aw->enterModalState (true, ModalCallbackFunction::create ([safe, aw] (int r)
    {
        if (safe == nullptr || r != 1) return;
        const auto name = File::createLegalFileName (aw->getTextEditorContents ("name").trim());
        if (name.isEmpty()) return;
        if (safe->proc.userPresetFile (name).existsAsFile() && name != safe->proc.currentPresetName)
            AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, tr ("Replace preset?"), tr ("A preset called") + " \"" + name + "\" " + tr ("already exists. Replace it?"),
                                          "Replace", "Cancel", safe.getComponent(),
                                          ModalCallbackFunction::create ([safe, name] (int ok) { if (safe != nullptr && ok) safe->doSave (name); }));
        else safe->doSave (name);
    }), true);
}

void OmniChainPanel::doSave (const String& name)
{
    if (proc.saveUserPreset (name)) { rebuildPresetMenu(); shownPreset = {}; }
    else AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, tr ("Couldn't save"), tr ("The preset folder couldn't be written to:\n") + OmniChainProcessor::getUserPresetFolder().getFullPathName());
}

void OmniChainPanel::importPreset (const File& f)
{
    auto dst = OmniChainProcessor::getUserPresetFolder().getChildFile (f.getFileName());
    if (f.getParentDirectory() != OmniChainProcessor::getUserPresetFolder())
    {
        dst = dst.getNonexistentSibling (false);
        f.copyFileTo (dst);
    }
    proc.loadPresetFile (dst);
    rebuildPresetMenu();
}

void OmniChainPanel::showMoreMenu()
{
    const bool user = isUserPreset();
    PopupMenu m;
    m.addItem (1, "Save as a new preset...");
    m.addItem (2, "Rename this preset...", user);
    m.addItem (3, "Delete this preset", user);
    m.addItem (8, "Revert to saved version", proc.isModified() && proc.currentPresetName != "Custom");
    m.addSeparator();
    m.addItem (4, "Import preset file...");
    m.addItem (5, "Export this preset to a file...");
    m.addItem (6, "Open presets folder");
    m.addSeparator();
    {
        PopupMenu q;
        const int cur = proc.quality.load();
        q.addItem (40, "Eco: lightest on the CPU, for big live rigs", true, cur == 0);
        q.addItem (41, "High: clean, low CPU", true, cur == 1);
        q.addItem (42, "Ultra: cleanest drives and amps, more CPU", true, cur == 2);
        q.addItem (43, "Auto: High while playing, Ultra when your DAW renders", true, cur == 3);
        m.addSubMenu ("Sound quality", q);
    }
    {
        PopupMenu in;
        addInputModeItems (in, proc, 60);
        m.addSubMenu (oc_i18n::trf ("Input channels: %1", { tr (OmniChainProcessor::inputModeName (proc.inputMode.load())) }), in);
    }
    m.addItem (9, "Delay & reverb trails after bypass", true, proc.getTrails());
    m.addItem (10, "NAM: run A2 captures at their Lite size (less CPU)", true, OmniChainProcessor::getNamLight());
    m.addItem (11, oc_i18n::trf ("Downloads folder to watch for captures: %1...", { OmniChainProcessor::getInboxFolder().getFileName() }));
    if (oc_t3k::isBuiltIn())
        m.addItem (15, "TONE3000: allow downloads inside OmniChain (only when you pick a tone)", true, oc_t3k::isEnabled());
    const auto lib = OmniChainProcessor::getLibraryFolder();
    m.addItem (12, lib.isDirectory() ? "Open the factory library folder" : "Factory library not found: set it up from a NAM slot's Load menu", lib.isDirectory());
    if (proc.usesMidi() && standaloneBar == nullptr)    // OmniChain MIDI in Logic / MainStage (the app has its own MIDI button)
    {
        m.addSeparator();
        m.addItem (30, "MIDI footswitches and pedals...");
    }
    m.addSeparator();
    {
        PopupMenu lang;
        const auto curLang = OmniChainProcessor::getGlobalSetting ("language");
        lang.addItem (50, "English", true, curLang != "ja" && curLang != "auto");
        lang.addItem (51, String::fromUTF8 ("\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e (Japanese)"), true, curLang == "ja");
        lang.addItem (52, "Same as my computer", true, curLang == "auto");
        m.addSubMenu ("Language", lang);
        PopupMenu th;
        const auto names = ocui::themeNames();
        for (int i = 0; i < names.size(); ++i) th.addItem (70 + i, names[i], true, ocui::currentTheme() == i);
        m.addSubMenu ("Theme", th);
    }
    m.addItem (16, "Export a preset pack...");
    m.addItem (17, "Import a preset pack...");
    m.addSeparator();
    m.addItem (13, "User manual");
    m.addItem (14, "Community presets");
    SafePointer<OmniChainPanel> safe (this);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&loadBtn), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& pr = safe->proc;
        const auto cur = pr.userPresetFile (pr.currentPresetName);
        switch (r)
        {
            case 1: safe->savePreset (true); break;
            case 2:
            {
                auto* aw = new AlertWindow (tr ("Rename preset"), tr ("New name:"), MessageBoxIconType::NoIcon, safe.getComponent());
                aw->addTextEditor ("name", pr.currentPresetName);
                aw->addButton (tr ("Rename"), 1, KeyPress (KeyPress::returnKey)); aw->addButton (tr ("Cancel"), 0, KeyPress (KeyPress::escapeKey));
                aw->enterModalState (true, ModalCallbackFunction::create ([safe, aw, cur] (int ok)
                {
                    if (safe == nullptr || ! ok) return;
                    const auto name = File::createLegalFileName (aw->getTextEditorContents ("name").trim());
                    const auto dst = safe->proc.userPresetFile (name);
                    if (name.isEmpty() || dst.existsAsFile()) return;
                    if (cur.moveFileTo (dst)) { safe->proc.currentPresetName = name; safe->rebuildPresetMenu(); }
                }), true);
                break;
            }
            case 3:
                AlertWindow::showOkCancelBox (MessageBoxIconType::WarningIcon, tr ("Delete preset?"), tr ("Delete") + " \"" + pr.currentPresetName + "\"? " + tr ("This can't be undone."),
                                              tr ("Delete"), tr ("Cancel"), safe.getComponent(),
                                              ModalCallbackFunction::create ([safe, cur] (int ok)
                                              {
                                                  if (safe == nullptr || ! ok) return;
                                                  cur.moveToTrash();
                                                  safe->proc.currentPresetName = "Custom";
                                                  safe->rebuildPresetMenu();
                                              }));
                break;
            case 4:
                safe->chooser = std::make_unique<FileChooser> ("Import OmniChain preset", File::getSpecialLocation (File::userHomeDirectory), "*.ocpreset");
                safe->chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [safe] (const FileChooser& fc)
                {
                    if (safe != nullptr && fc.getResult().existsAsFile()) safe->importPreset (fc.getResult());
                });
                break;
            case 5:
                safe->chooser = std::make_unique<FileChooser> ("Export preset", File::getSpecialLocation (File::userDesktopDirectory).getChildFile (File::createLegalFileName (pr.currentPresetName) + ".ocpreset"), "*.ocpreset");
                safe->chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting, [safe] (const FileChooser& fc)
                {
                    if (safe == nullptr || fc.getResult() == File()) return;
                    const auto keepName = safe->proc.currentPresetName;
                    safe->proc.savePresetFile (fc.getResult().withFileExtension ("ocpreset"));
                    safe->proc.currentPresetName = keepName;
                });
                break;
            case 6: OmniChainProcessor::getUserPresetFolder().startAsProcess(); break;
            case 16: safe->showPackExport(); break;
            case 17:
                safe->chooser = std::make_unique<FileChooser> ("Import a preset pack", File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Downloads"), "*.ocpack");
                safe->chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [safe] (const FileChooser& fc)
                {
                    if (safe != nullptr && fc.getResult().existsAsFile()) safe->importPack (fc.getResult());
                });
                break;
            case 13: URL ("https://davepomerlo.github.io/omnichain/manual.html").launchInDefaultBrowser(); break;
            case 14: URL ("https://github.com/davepomerlo/omnichain/tree/main/community-presets").launchInDefaultBrowser(); break;
            case 50: case 51: case 52:
            {
                OmniChainProcessor::setGlobalSetting ("language", r == 50 ? "en" : (r == 51 ? "ja" : "auto"));
                oc_i18n::set (oc_i18n::fromSetting (OmniChainProcessor::getGlobalSetting ("language")));
                if (safe->onLanguageChanged) safe->onLanguageChanged();
                break;
            }
            case 70: case 71: case 72: case 73:
                OmniChainProcessor::setGlobalSetting ("theme", String (r - 70));
                ocui::setTheme (r - 70);
                safe->lnf.refreshColours();
                if (safe->onLanguageChanged) safe->onLanguageChanged();     // rebuilds the window in the new colours
                break;
            case 9: pr.setTrails (! pr.getTrails()); break;
            case 40: case 41: case 42: case 43: pr.quality = r - 40; break;
            case 60: case 61: case 62: case 63: pr.inputMode = r - 60; break;
            case 10: pr.setNamLight (! OmniChainProcessor::getNamLight()); break;
            case 12: OmniChainProcessor::getLibraryFolder().startAsProcess(); break;
            case 15: oc_t3k::setEnabled (! oc_t3k::isEnabled()); break;
            case 11:
                safe->chooser = std::make_unique<FileChooser> ("Folder where your browser saves downloads", OmniChainProcessor::getInboxFolder());
                safe->chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories, [safe] (const FileChooser& fc)
                {
                    if (safe != nullptr && fc.getResult().isDirectory()) { OmniChainProcessor::setInboxFolder (fc.getResult()); safe->rescanDownloads(); }
                });
                break;
            case 8:
                if (cur.existsAsFile()) pr.loadPresetFile (cur);
                else for (int i = 0; i < pr.getNumPrograms(); ++i) if (pr.getProgramName (i) == pr.currentPresetName) pr.setCurrentProgram (i);
                break;
            case 30: showMidiMenu (pr, &safe->loadBtn, nullptr, [safe] { if (safe != nullptr) safe->showMidiLayout (true); }); break;
            default: break;
        }
    });
}

bool OmniChainPanel::isInterestedInFileDrag (const StringArray& files)
{
    for (auto& f : files) if (File (f).hasFileExtension ("ocpreset;ocpack")) return true;
    return false;
}

void OmniChainPanel::filesDropped (const StringArray& files, int, int)
{
    for (auto& f : files) if (File (f).hasFileExtension ("ocpack")) { importPack (File (f)); return; }
    for (auto& f : files) if (File (f).hasFileExtension ("ocpreset")) { importPreset (File (f)); break; }
}

void OmniChainPanel::showScale (float sc)
{
    const int pct = roundToInt (sc * 100.0f);
    if (sizeBox.indexOfItemId (pct) >= 0) sizeBox.setSelectedId (pct, dontSendNotification);
    else sizeBox.setText ("Size " + String (pct) + "%", dontSendNotification);
}

void OmniChainPanel::refreshHeaderButtons()
{
    undoBtn.setEnabled (proc.canUndo()); redoBtn.setEnabled (proc.canRedo());
    aBtn.setToggleState (proc.abActive == 0, dontSendNotification);
    bBtn.setToggleState (proc.abActive == 1, dontSendNotification);
    const bool any = proc.apvts.state.getChildWithName ("Snapshots").isValid();
    for (int i = 0; i < snapBtns.size(); ++i)
    {
        auto* b = snapBtns[i];
        b->setToggleState (i == proc.activeSnap, dontSendNotification);
        const auto nm = any ? proc.getSnapshotName (i) : String (i + 1);
        if (b->getButtonText() != nm) b->setButtonText (nm);
        b->setColour (TextButton::textColourOffId, (any && proc.snapshotUsed (i)) ? ocui::text : ocui::textDim.withAlpha (0.6f));
    }
}

void OmniChainPanel::showSnapshotMenu (int i)
{
    PopupMenu m;
    m.addSectionHeader ("Snapshot " + proc.getSnapshotName (i));
    m.addItem (1, "Rename...");
    m.addItem (2, "Copy the sound you hear into this snapshot", i != proc.activeSnap);
    m.addItem (3, "Clear (it will start as a copy next time)", proc.snapshotUsed (i) && i != proc.activeSnap);
    if (proc.usesMidi()) m.addItem (4, "MIDI learn: press a footswitch for this snapshot");
    SafePointer<OmniChainPanel> safe (this);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (snapBtns[i]), [safe, i] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& pr = safe->proc;
        if (r == 1)
        {
            auto* aw = new AlertWindow (tr ("Rename snapshot"), tr ("Name (up to 10 characters):"), MessageBoxIconType::NoIcon, safe.getComponent());
            aw->addTextEditor ("name", pr.getSnapshotName (i));
            aw->addButton (tr ("OK"), 1, KeyPress (KeyPress::returnKey)); aw->addButton (tr ("Cancel"), 0, KeyPress (KeyPress::escapeKey));
            aw->enterModalState (true, ModalCallbackFunction::create ([safe, aw, i] (int ok) { if (safe != nullptr && ok) safe->proc.setSnapshotName (i, aw->getTextEditorContents ("name")); }), true);
        }
        else if (r == 2) pr.storeSnapshot (i);
        else if (r == 3) { auto t = pr.apvts.state.getChildWithName ("Snapshots"); if (t.isValid()) { const auto nm = t.getChild (i).getProperty ("name"); t.getChild (i).removeAllChildren (nullptr); t.getChild (i).removeAllProperties (nullptr); if (nm.toString().isNotEmpty()) t.getChild (i).setProperty ("name", nm, nullptr); } }
        else if (r == 4) pr.startMidiLearn ("snapshot." + String (i + 1));
    });
}

bool OmniChainPanel::keyPressed (const KeyPress& k)
{
    userTouched = true;
    const auto m = k.getModifiers();
    if (m.isCommandDown() && (k.getKeyCode() == 'Z' || k.getKeyCode() == 'z')) { if (m.isShiftDown()) proc.redo(); else proc.undo(); return true; }
    if (m.isCommandDown() && (k.getKeyCode() == 'Y' || k.getKeyCode() == 'y')) { proc.redo(); return true; }
    return false;
}

void OmniChainPanel::mouseUp (const MouseEvent& e)
{
    if (e.eventComponent == &learnBanner) proc.midiMap.learnTarget.clear();
    if (e.eventComponent == &inputBanner)
    {
        if (e.mods.isPopupMenu()) proc.oneSidedDismissed = true;
        else proc.inputMode = proc.oneSidedInput.load() == 2 ? OmniChainProcessor::InMono2 : OmniChainProcessor::InMono1;
        proc.oneSidedInput = 0;
        inputBanner.setVisible (false);
    }
}

void OmniChainPanel::timerCallback()
{
    // history: an edit becomes one undo step once it has settled (mouse released, ~0.3 s quiet)
    if (++historyTicks >= 10)
    {
        historyTicks = 0;
        if (! ModifierKeys::currentModifiers.isAnyMouseButtonDown()) { proc.historyTick (userTouched); userTouched = false; }
        refreshHeaderButtons();
    }
    // MIDI learn banner (standalone app and OmniChain MIDI)
    const auto& lt = proc.midiMap.learnTarget;
    if (lt.isNotEmpty() != learnBanner.isVisible() || (lt.isNotEmpty() && ! learnBanner.getText().contains (proc.describeMidiTarget (lt))))
    {
        if (lt.isNotEmpty())
        {
            const bool cont = MidiMap::kindOf (lt) == MidiTargetKind::Continuous;
            learnBanner.setText (String ("MIDI learn: ") + (cont ? "move a pedal or knob" : "press a footswitch") + " for \"" + proc.describeMidiTarget (lt) + "\"   (click to cancel)", dontSendNotification);
            learnBanner.setBounds (getLocalBounds().removeFromTop (32).reduced (370, 4));
            learnBanner.toFront (false);
        }
        learnBanner.setVisible (lt.isNotEmpty());
    }
    // a guitar heard in one ear only (stereo input, nothing on the other side): offer the fix
    {
        const int os = proc.oneSidedInput.load();
        const bool show = os != 0 && ! proc.oneSidedDismissed.load();
        if (show != inputBanner.isVisible())
        {
            if (show)
            {
                inputBanner.setText (tr ("Your guitar only comes in on input " + String (os) + ", so you hear it in one ear. Click to hear input "
                                         + String (os) + " in both ears (right-click: keep stereo)"), dontSendNotification);
                inputBanner.setBounds (getLocalBounds().removeFromTop (32).reduced (300, 4));
                inputBanner.toFront (false);
            }
            inputBanner.setVisible (show);
        }
    }
    // every ~4 s, while a NAM or IR slot is on screen, look for new captures in the Downloads folder (local only)
    if (++scanTicks >= 120)
    {
        scanTicks = 0;
        bool fileSlot = false;
        for (int s = 0; s < oc::kNumSlots; ++s) fileSlot |= oc::typeUsesResource (proc.getSlotType (s));
        if (fileSlot) rescanDownloads();
    }
    for (auto& c : cards) c->refresh();
    if (tunerOverlay.isVisible() != proc.tunerOn.load()) { tunerOverlay.setVisible (proc.tunerOn.load()); if (tunerOverlay.isVisible()) tunerOverlay.toFront (false); }
    const float decay = 0.86f;
    const float i = proc.engine.takeInPeak(), o = proc.engine.takeOutPeak();
    inLvl = jmax (i, inLvl * decay); outLvl = jmax (o, outLvl * decay);
    repaint (getWidth() - 46, 10, 40, 60);
    const String nm = proc.currentPresetName + (proc.isModified() ? "  (edited)" : "");
    if (nm != shownPreset) { shownPreset = nm; presetBox.setText (nm, dontSendNotification); }
}

void OmniChainPanel::paint (Graphics& g)
{
    g.setGradientFill (ColourGradient (ocui::bg1, 0, 0, ocui::bg0, 0, (float) getHeight(), false));
    g.fillAll();

    // title
    g.setColour (ocui::text);
    g.setFont (Font (28.0f, Font::bold));
    g.drawText ("OMNICHAIN", 20, 10, 260, 32, Justification::centredLeft);

    // meters
    auto drawMeter = [&] (int x, float lvl, const char* lbl)
    {
        const Rectangle<float> r ((float) x, 14.0f, 9.0f, 46.0f);
        g.setColour (ocui::track); g.fillRoundedRectangle (r, 3.0f);
        const float db = Decibels::gainToDecibels (lvl, -60.0f);
        const float frac = jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
        auto fill = r.withTop (r.getBottom() - r.getHeight() * frac);
        g.setColour (db > -0.5f ? Colour (0xffff5252) : (db > -9.0f ? Colour (0xffffc94d) : Colour (0xff4fd1a0)));
        g.fillRoundedRectangle (fill, 3.0f);
        g.setColour (ocui::textDim); g.setFont (Font (9.0f, Font::bold));
        g.drawText (lbl, x - 4, 61, 18, 10, Justification::centred);
    };
    drawMeter (getWidth() - 42, inLvl, "IN");
    drawMeter (getWidth() - 26, outLvl, "OUT");

    // signal-flow arrows between cards
    g.setColour (ocui::textDim.withAlpha (0.55f));
    for (int i = 0; i < oc::kNumSlots - 1; ++i)
    {
        const auto a = cards[i]->getBounds(), b = cards[i + 1]->getBounds();
        if (a.getY() == b.getY())
        {
            const float x = (float) (a.getRight() + b.getX()) * 0.5f, y = (float) a.getCentreY();
            Path p; p.addTriangle (x - 4, y - 6, x - 4, y + 6, x + 5, y);
            g.fillPath (p);
        }
        else
        {
            const float y = (float) (a.getBottom() + b.getY()) * 0.5f;
            Path p;
            p.startNewSubPath ((float) a.getCentreX(), (float) a.getBottom() + 2);
            p.lineTo ((float) a.getCentreX(), y);
            p.lineTo ((float) b.getCentreX(), y);
            p.lineTo ((float) b.getCentreX(), (float) b.getY() - 4);
            g.strokePath (p, PathStrokeType (1.5f, PathStrokeType::curved, PathStrokeType::rounded));
            Path t; const float bx = (float) b.getCentreX(), by = (float) b.getY() - 1;
            t.addTriangle (bx - 5, by - 7, bx + 5, by - 7, bx, by);
            g.fillPath (t);
        }
    }

    g.setColour (ocui::textDim.withAlpha (0.8f));
    g.setFont (Font (11.5f));
    const int hx = (practiceBtn.isVisible() ? practiceBtn.getRight() : stageBtn.getRight()) + 16;
    g.drawFittedText (tr ("Drag a slot header to reorder  |  right-click a header for patches / kill dry / tails, a knob for modulation  |  drop .nam / .wav / presets onto the window"),
                      hx, getHeight() - 22, getWidth() - 40 - hx, 16, Justification::centred, 1, 0.8f);
}

void OmniChainPanel::resized()
{
    auto area = getLocalBounds();
    auto header = area.removeFromTop (80).reduced (16, 8);
    header.removeFromLeft (360);
    header.removeFromRight (40);
    auto knobsArea = header.removeFromRight (3 * 70);
    inKnob.setBounds (knobsArea.removeFromLeft (70));
    mixKnob.setBounds (knobsArea.removeFromLeft (70));
    outKnob.setBounds (knobsArea.removeFromLeft (70));
    {
        // under the title: undo / redo, A/B compare, preset browser
        Rectangle<int> row (20, 50, 340, 22);
        undoBtn.setBounds (row.removeFromLeft (48)); row.removeFromLeft (4);
        redoBtn.setBounds (row.removeFromLeft (48)); row.removeFromLeft (12);
        aBtn.setBounds (row.removeFromLeft (26)); row.removeFromLeft (2);
        bBtn.setBounds (row.removeFromLeft (26)); row.removeFromLeft (4);
        abCopyBtn.setBounds (row.removeFromLeft (42)); row.removeFromLeft (10);
        browseBtn.setBounds (row.removeFromLeft (58)); row.removeFromLeft (4);
        routeBtn.setBounds (row.removeFromLeft (52));
    }
    auto pr = header.withSizeKeepingCentre (jmin (header.getWidth() - 10, 560), 30).translated (0, -8);
    const auto prFull = pr;
    sizeBox.setBounds (pr.removeFromRight (92)); pr.removeFromRight (6);
    loadBtn.setBounds (pr.removeFromRight (56)); pr.removeFromRight (6);
    saveBtn.setBounds (pr.removeFromRight (56)); pr.removeFromRight (6);
    {
        auto sr = Rectangle<int> (prFull.getX(), prFull.getBottom() + 3, prFull.getWidth(), 20);
        snapLbl.setBounds (sr.removeFromLeft (70)); sr.removeFromLeft (6);
        const int w = sr.getWidth() / OmniChainProcessor::kNumSnaps;
        for (int i = 0; i < snapBtns.size(); ++i) snapBtns[i]->setBounds (sr.getX() + i * w, sr.getY(), w - 3, sr.getHeight());
    }
    nextBtn.setBounds (pr.removeFromRight (28)); pr.removeFromRight (4);
    prevBtn.setBounds (pr.removeFromLeft (28));  pr.removeFromLeft (4);
    presetBox.setBounds (pr);

    if (standaloneBar != nullptr) standaloneBar->setBounds (area.removeFromTop (46).reduced (16, 2));
    {
        auto bottom = area.removeFromBottom (26).reduced (16, 3);
        modBtn.setBounds (bottom.removeFromLeft (92).withTrimmedBottom (1)); bottom.removeFromLeft (6);
        liveBtn.setBounds (bottom.removeFromLeft (80).withTrimmedBottom (1)); bottom.removeFromLeft (6);
        looperBtn.setBounds (bottom.removeFromLeft (70).withTrimmedBottom (1)); bottom.removeFromLeft (6);
        metersBtn.setBounds (bottom.removeFromLeft (70).withTrimmedBottom (1)); bottom.removeFromLeft (6);
        stageBtn.setBounds (bottom.removeFromLeft (64).withTrimmedBottom (1)); bottom.removeFromLeft (6);
        practiceBtn.setBounds (bottom.removeFromLeft (78).withTrimmedBottom (1));
    }
    area.reduce (16, 4);
    tunerOverlay.setBounds (area.reduced (60, 40));
    browser.setBounds (area.reduced (40, 10));
    live.setBounds (area);
    looper.setBounds (area);
    practice.setBounds (area);
    meters.setBounds (area);
    midiLayout.setBounds (area);
    stage.setBounds (getLocalBounds());
    const int gapX = 22, gapY = 26;
    const int cw = (area.getWidth() - 3 * gapX) / 4, ch = (area.getHeight() - gapY) / 2;
    for (int i = 0; i < oc::kNumSlots; ++i)
    {
        const int row = i / 4, col = i % 4;
        cards[i]->setBounds (area.getX() + col * (cw + gapX), area.getY() + row * (ch + gapY), cw, ch);
    }
}

// =====================================================================================
void OmniChainEditor::buildPanel()
{
    panel = std::make_unique<OmniChainPanel> (proc);
    baseW = panel->getWidth(); baseH = panel->getHeight();
    addAndMakeVisible (*panel);
    panel->onScaleChosen = [this] (float sc)
    {
        const auto logical = proc.getUiLogicalSize ({ baseW, baseH });
        setSize (roundToInt (logical.x * sc), roundToInt (logical.y * sc));
    };
    panel->onShapeChosen = [this] (int w, int h)       // a window shape at the current scale (w, h at 100 %; 0 = the design size)
    {
        const float sc = proc.getUiScale();
        proc.setUiLogicalSize ({ baseW, baseH }, { w > 0 ? w : baseW, h > 0 ? h : baseH });
        setSize (roundToInt ((w > 0 ? w : baseW) * sc), roundToInt ((h > 0 ? h : baseH) * sc));
    };
    panel->onLanguageChanged = [this]
    {
        // rebuild after the menu callback has returned (it belongs to the old panel)
        Component::SafePointer<OmniChainEditor> self (this);
        MessageManager::callAsync ([self] { if (self == nullptr) return; self->panel.reset(); self->buildPanel(); self->resized(); });
    };
}

OmniChainEditor::OmniChainEditor (OmniChainProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    buildPanel();
    // any shape (v2.10): the layout stretches; the size menu / corner sets the scale of everything in it
    setResizable (true, true);
    setResizeLimits (roundToInt (baseW * 0.6), roundToInt (baseH * 0.6), baseW * 4, baseH * 4);
    const float sc = proc.getUiScale();
    const auto logical = proc.getUiLogicalSize ({ baseW, baseH });
    ready = true;
    setSize (roundToInt (logical.x * sc), roundToInt (logical.y * sc));
}

void OmniChainEditor::resized()
{
    if (! ready || getWidth() <= 0) return;      // ignore the zero-size calls made while the window is being built
    // the scale fits the design size in the window; the other direction gets the extra room
    const float sc = jmin ((float) getWidth() / (float) baseW, (float) getHeight() / (float) baseH);
    const int lw = jmax (baseW, (int) std::floor (getWidth() / sc)), lh = jmax (baseH, (int) std::floor (getHeight() / sc));
    panel->setTransform (AffineTransform::scale (sc));
    panel->setBounds (0, 0, lw, lh);
    proc.setUiScale (sc);
    proc.setUiLogicalSize ({ baseW, baseH }, { lw, lh });
    panel->showScale (sc);
}

void OmniChainPanel::showLooper (int slot)
{
    if (! isPositiveAndBelow (slot, oc::kNumSlots) || proc.getSlotType (slot) != oc::FxLooper) slot = proc.findLooperSlot();
    looper.showFor (slot);
    looper.setVisible (true);
    looper.toFront (true);
}

void OmniChainPanel::showPractice (bool show)
{
    practice.setVisible (show);
    if (show) practice.toFront (true);
}

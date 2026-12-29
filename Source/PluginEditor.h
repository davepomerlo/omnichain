#pragma once
#include "I18n.h"
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "AudioWatchdog.h"
#include "dsp/Tuner.h"

// Any control with a right-click hook (used for MIDI learn); a right-click never changes the control itself
template <class Base>
class RightClickable : public Base
{
public:
    using Base::Base;
    std::function<void()> onRightClick;
    void mouseDown (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu() && onRightClick) { onRightClick(); return; } Base::mouseDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu() && onRightClick) return; Base::mouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override   { if (e.mods.isPopupMenu() && onRightClick) return; Base::mouseUp (e); }
};
using RCButton = RightClickable<juce::TextButton>;


namespace ocui
{
// The theme's colours (v2.10: themes). Set by setTheme(); the window is rebuilt after a change.
inline juce::Colour bg0 { 0xff111318 }, bg1 { 0xff1a1d25 }, card { 0xff20242d }, cardHi { 0xff272c37 },
                    knobBody { 0xff2b303b }, track { 0xff3a404d }, text { 0xffe6e9ef }, textDim { 0xff8b93a5 };
juce::StringArray themeNames();
int currentTheme();
void setTheme (int theme);                 // 0 Graphite, 1 Midnight, 2 Tweed, 3 High contrast
int savedTheme();                          // from the app's settings

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();
    void refreshColours();                 // after setTheme()
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::Font (13.0f, juce::Font::bold); }
    juce::Font getTextButtonFont (juce::TextButton& b, int h) override { return (bool) b.getProperties().getWithDefault ("small", false) ? juce::Font (11.0f, juce::Font::bold) : juce::LookAndFeel_V4::getTextButtonFont (b, h); }
    juce::Font getPopupMenuFont() override { return juce::Font (14.0f); }
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font& f) override { if (auto t = oc_i18n::typefaceFor (f)) return t; return juce::LookAndFeel_V4::getTypefaceForFont (f); }
    juce::Label* createSliderTextBox (juce::Slider&) override;
    // text is translated as it is drawn (see I18n.h)
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawLabel (juce::Graphics&, juce::Label&) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted, bool isTicked, bool hasSubMenu,
                            const juce::String& text, const juce::String& shortcutKeyText, const juce::Drawable* icon, const juce::Colour* textColour) override;
    void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>& area, const juce::String& sectionName) override;
    void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight, int& idealWidth, int& idealHeight) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
};

// One look shared by every OmniChain window, menu and dialog (set as the default while any editor is open)
struct SharedLookAndFeel : public LookAndFeel
{
    SharedLookAndFeel();
    ~SharedLookAndFeel() override;
};
using oc_i18n::tr;

class Knob : public juce::Component
{
public:
    Knob();
    void resized() override;
    RightClickable<juce::Slider> slider;
    juce::Label name, value;
    void setAccent (juce::Colour c);
    // click the value to type one; parser turns text into the slider's value (false = not understood)
    std::function<bool (const juce::String&, double&)> parser;
};
} // namespace ocui

class OmniChainPanel;

// right-click menu for MIDI learn (standalone app only); target as in MidiMap ("s3.byp", "s3.p2", "preset.next"...)
void enableMidiLearn (OmniChainProcessor& proc, std::function<void()>& hook, juce::String target);
// the MIDI mappings menu; openMidiDevices = nullptr hides the "MIDI devices" item (plugins: the host picks the devices)
void showMidiMenu (OmniChainProcessor& proc, juce::Component* target, std::function<void()> openMidiDevices, std::function<void()> openLayout = nullptr);
// right-click menu for an effect knob: modulation (Mod 1-4) and, in the standalone app, MIDI learn
void enableKnobMenu (OmniChainProcessor& proc, std::function<void()>& hook, int slot, int knob);

// The Looper on its slot card: the selected track's buttons, four small track bars (click to select) and Open
class LooperPanel : public juce::Component, private juce::Timer
{
public:
    LooperPanel (OmniChainProcessor& p, int slotIndex);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;
    void visibilityChanged() override { if (isVisible()) startTimerHz (20); else stopTimer(); }
private:
    void timerCallback() override;
    juce::Rectangle<int> trackBar (int t) const;
    OmniChainProcessor& proc;
    const int slot;
    RCButton mainBtn { "Record" }, playBtn { "Play" }, undoBtn { "Undo" }, clearBtn { "Clear" };
    juce::TextButton openBtn { "Open" };
    int state = -1, sel = -1, pending = 0; float len = 0, pos = 0; int flags = 0;
    float tPos[oc::loop::kTracks] = {}; int tState[oc::loop::kTracks] = {};
};

// Tone Match on its slot card: the curves, and buttons to load a reference and learn your own sound
class ToneMatchPanel : public juce::Component, private juce::Timer
{
public:
    ToneMatchPanel (OmniChainProcessor& p, int slotIndex);
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override { if (isVisible()) { refreshData(); startTimerHz (15); } else stopTimer(); }
private:
    void timerCallback() override;
    void refreshData();
    void chooseReference();
    OmniChainProcessor& proc;
    const int slot;
    RCButton refBtn { "Song..." }, learnRefBtn { "Reference" }, mineBtn { "My tone" }, clearBtn { "Clear" };
    std::unique_ptr<juce::FileChooser> chooser;
    OmniChainProcessor::ToneMatchData data;
    float corr[oc::match::kBands] = {}, live[oc::match::kBands] = {};
    int learning = -1; float seconds = 0; bool active = false;
    juce::String message;
};

// Mic & Room on its slot card: the speaker from the side, with the mics you can drag (up / down = where on the
// speaker, left / right = how far away)
class MicPanel : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    MicPanel (OmniChainProcessor& p, int slotIndex);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void visibilityChanged() override { if (isVisible()) startTimerHz (15); else stopTimer(); }
private:
    void timerCallback() override;
    float value (int k) const;
    void setValue (int k, float real);
    juce::Rectangle<float> stage() const;
    juce::Point<float> micAt (float pos, float dist) const;
    OmniChainProcessor& proc;
    const int slot;
    int dragging = -1;
    float shown[8] = {};
};

// The full Looper: four tracks with their waveforms and every setting (opened from the slot card or "Looper")
class LooperView : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit LooperView (OmniChainProcessor& p);
    ~LooperView() override;
    void showFor (int slot);
    int getSlot() const { return slot; }
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;
    void visibilityChanged() override { if (isVisible()) { refreshSettings(); startTimerHz (20); } else stopTimer(); }
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    void fileDragEnter (const juce::StringArray&, int, int y) override { dropLane = laneAt (y); repaint(); }
    void fileDragMove (const juce::StringArray&, int, int y) override { if (laneAt (y) != dropLane) { dropLane = laneAt (y); repaint(); } }
    void fileDragExit (const juce::StringArray&) override { dropLane = -1; repaint(); }
    std::function<void()> onClose;
    void saveTrack (int t);
    void loadTrack (int t);

    struct Lane
    {
        RCButton main { "Record" }, play { "Play" }, undo { "Undo" }, redo { "Redo" }, clear { "Clear" }, x2 { "x2" }, half { "1/2" },
                 reverse { "Reverse" }, oneShot { "1-shot" }, mute { "Mute" }, save { "Save" }, load { "Load" };
        juce::ComboBox speed;
        juce::Slider level, pan;
        juce::Rectangle<int> area, wave, info;
    };
private:
    void timerCallback() override;
    void refreshSettings();
    int laneAt (int y) const;
    bool valid() const;
    OmniChainProcessor& proc;
    int slot = -1, dropLane = -1, shownMsg = 0;
    Lane lanes[oc::loop::kTracks];
    RCButton playAll { "Play all" }, stopAll { "Stop all" }, clearAll { "Clear all" }, nextBtn { "Next track" };
    juce::TextButton saveAll { "Save all" }, folderBtn { "Loops folder" }, closeBtn { "Close" }, addBtn { "Add a Looper" };
    struct Setting { juce::Label label; juce::ComboBox box; int opt = 0; };
    juce::OwnedArray<Setting> settings;
    juce::Slider fade;
    juce::Label fadeLabel, message, hint;
    juce::Rectangle<int> header, memR;
    std::unique_ptr<juce::FileChooser> chooser;
    float st[oc::loop::kNumStatus] = {};
};

// Practice (app): a drum machine that follows the tempo, and a backing-track player that slows a song down or changes
// its key without changing the other, with an A-B loop for the hard bits
class PracticeView : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit PracticeView (OmniChainProcessor& p);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void visibilityChanged() override { if (isVisible()) { refresh(); startTimerHz (25); } else stopTimer(); }
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int, int) override;
    std::function<void()> onClose;
    bool openSong (const juce::File& f);
    void refresh();
private:
    void timerCallback() override;
    void chooseSong();
    double timeAt (int x) const;
    int xAt (double seconds) const;
    OmniChainProcessor& proc;
    RCButton drumsBtn { "Drums" }, playBtn { "Play" };
    juce::TextButton fillsBtn { "Fills" }, openBtn { "Open song..." }, startBtn { "To start" }, setA { "Set A" }, setB { "Set B" },
                     loopBtn { "Loop A-B" }, clearAB { "Clear A-B" }, closeBtn { "Close" };
    juce::ComboBox style, timeSig;
    juce::Slider tempo, drumVol, speed, semis, songVol;
    juce::Label tempoL, drumVolL, speedL, semisL, songVolL, message;
    juce::Rectangle<int> header, drumsR, songR, waveR, infoR;
    std::unique_ptr<juce::FileChooser> chooser;
    double shownPos = -1.0, dragFrom = -1.0;
    bool dragged = false;
};

// Meters: spectrum analyser, loudness (LUFS, true peak) against a target, an input level guide and CPU per slot
class MeterView : public juce::Component, private juce::Timer
{
public:
    explicit MeterView (OmniChainProcessor& p);
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    std::function<void()> onClose;
    static constexpr int kPoints = 320;
private:
    void timerCallback() override;
    OmniChainProcessor& proc;
    juce::TextButton closeBtn { "Close" }, resetBtn { "Reset" }, clipReset { "Reset clips" }, holdBtn { "Peak hold" };
    juce::ComboBox target;
    juce::Rectangle<int> header, specR, loudR, inR, cpuR;
    std::vector<float> scopeBuf = std::vector<float> (8192), fresh = std::vector<float> (kPoints), shown = std::vector<float> (kPoints, -120.0f),
                       held = std::vector<float> (kPoints, -120.0f);
    float inPk = 0.0f, inHold = 0.0f; double inHoldAt = 0.0;
};

// Export a preset pack: tick presets, name the pack, then choose where to save the .ocpack
class PackExportDialog : public juce::Component
{
public:
    explicit PackExportDialog (const juce::String& currentPreset);
    void paint (juce::Graphics&) override;
    void resized() override;
    std::function<void (juce::Array<juce::File>, juce::String name, juce::String author, juce::String notes)> onExport;
    std::function<void()> onCancel;
    int numTicked() const;
private:
    juce::Array<juce::File> files;
    juce::OwnedArray<juce::ToggleButton> ticks;
    juce::Component list;
    juce::Viewport view;
    juce::TextEditor name, author, notes;
    juce::Label nameL, authorL, notesL, info;
    juce::TextButton allBtn { "All" }, noneBtn { "None" }, exportBtn { "Export..." }, cancelBtn { "Cancel" };
};

// Foot controller (v2.10): draw your MIDI foot controller (switches and expression pedals), give each one a job and
// learn it by pressing it; how Program Change messages are used (preset order, your own list, snapshots); MIDI clock
class MidiLayoutView : public juce::Component, private juce::Timer
{
public:
    explicit MidiLayoutView (OmniChainProcessor& p);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;
    void visibilityChanged() override { if (isVisible()) { refresh(); startTimerHz (15); } else stopTimer(); }
    std::function<void()> onClose;
    void refresh();
    void assign (int control, const juce::String& target);   // control: switches first, then pedals
    juce::Rectangle<int> controlBounds (int control) const { return isPositiveAndBelow (control, (int) controlR.size()) ? controlR[(size_t) control] : juce::Rectangle<int>(); }
private:
    void timerCallback() override;
    void showSwitchMenu (int control);
    void rebuildPcRows();
    int numControls() const;
    juce::String targetOf (int control) const;
    OmniChainProcessor& proc;
    juce::TextButton closeBtn { "Close" }, addPc { "Add" };
    juce::ToggleButton clockBtn { "Follow MIDI clock" };
    juce::ComboBox switches, pedals, pcMode;
    juce::Label switchesL, pedalsL, pcModeL, lastL;
    juce::Rectangle<int> header, boardR, pcR;
    std::vector<juce::Rectangle<int>> controlR;
    struct PcRow : juce::Component { juce::ComboBox bank, pc, preset; juce::TextButton remove { "x" }; int key = 0; };
    juce::OwnedArray<PcRow> pcRows;
    juce::Component pcList;
    juce::Viewport pcView;
    juce::String shownSig;
};

// A button that reports press and release (for momentary actions like the delay's Twist)
class HoldButton : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;
    std::function<void (bool)> onHold;
    void buttonStateChanged() override { const bool d = isDown(); if (d != held) { held = d; if (onHold) onHold (d); } }
private:
    bool held = false;
};

// Tap tempo, hold-to-Twist and a time read-out for a Delay slot
class DelayBar : public juce::Component, private juce::Timer
{
public:
    DelayBar (OmniChainProcessor& p, int slotIndex);
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
private:
    void timerCallback() override;
    OmniChainProcessor& proc;
    const int slot;
    RCButton tapBtn { "Tap" };
    RightClickable<HoldButton> twistBtn { "Twist" };
    juce::Label readout;                 // click to type a time, a division or a tempo
    juce::String shownText;
    float shownTw = -1.0f, flash = 0.0f;
};

class SlotCard : public juce::Component, public juce::DragAndDropTarget, public juce::FileDragAndDropTarget
{
public:
    SlotCard (OmniChainProcessor&, OmniChainPanel&, int index);
    ~SlotCard() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void refresh();           // called from the editor timer

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override { dragOver = true; repaint(); }
    void itemDragExit (const SourceDetails&) override { dragOver = false; repaint(); }
    void itemDropped (const SourceDetails&) override;
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }
    void filesDropped (const juce::StringArray& files, int, int) override;
    void openFileChooser (bool second = false);
    void openImportChooser();
    void importFiles (const juce::Array<juce::File>& files);
    void importInbox();
    void pickFromTone3000();
    juce::String t3kStatus;   // shown in place of the file name while a TONE3000 download runs
    void installLibraryFrom (const juce::File& src);
    void pickLibrary();
    juce::File libraryZip;
    void showLoadMenu();
    void addLibraryFolder (juce::PopupMenu&, const juce::File& dir, bool nam, const juce::File& current);
    juce::Array<juce::File> libraryFiles, slotPatchFiles;
    void saveSlotPatch();

private:
    void rebuildForType (int type);
    void updateValueLabels();
    void updateMixLabel();
    void showMenu();
    juce::Rectangle<int> headerArea() const { return getLocalBounds().removeFromTop (34); }

    OmniChainProcessor& proc;
    OmniChainPanel& editor;
    const int index;
    int shownType = -1;
    float meter = 0;
    bool dragOver = false;
    juce::Colour accent;

    juce::ComboBox typeBox;
    RCButton power { "" };
    juce::TextButton left { "<" }, right { ">" };
    ocui::Knob knobs[oc::kParamsPerSlot];
    juce::Slider mix, level;
    juce::Label mixLabel, levelLabel, blurb, fileLabel;
    std::unique_ptr<juce::Component> looperPanel, matchPanel, micPanel, delayBar;
    juce::TextButton loadBtn { "Load" }, filePrev { "<" }, fileNext { ">" };
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String shownFileText;
    int shownInbox = -1;
    int shownLane = -2;     // -1 main chain, 0 path A, 1 path B
    bool shownKd = false;   // kill dry, as last shown on the Mix label
    int shownTail = -1;     // bypass tails mode, as last shown

    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;
    std::unique_ptr<SA> knobAtt[oc::kParamsPerSlot], mixAtt, levelAtt;
    std::unique_ptr<BA> powerAtt;
};

// Preset browser: search, automatic tags, favourites and your own presets, with each preset's effect chain
class PresetBrowser : public juce::Component, private juce::ListBoxModel
{
public:
    PresetBrowser (OmniChainProcessor& p);
    void refresh();                                       // re-read presets and favourites
    void paint (juce::Graphics&) override;
    void resized() override;
    std::function<void()> onClose;
    struct Entry { juce::String name, chain; juce::StringArray tags; int factoryIndex = -1; juce::File file; };
    static juce::StringArray tagsFor (const juce::String& name, const juce::Array<int>& types, const juce::StringArray& files, float ampGain);
private:
    int getNumRows() override { return shown.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void applyFilter();
    void load (int row);
    OmniChainProcessor& proc;
    juce::Array<Entry> all, shown;
    juce::StringArray favourites;
    juce::String activeTag { "All" };
    juce::TextEditor search;
    juce::OwnedArray<juce::TextButton> tagButtons;
    juce::TextButton closeBtn { "Done" };
    juce::ListBox list { "presets", this };
};

// Signal routing: one serial chain, or a parallel section with paths A and B (opened from the Route button)
class RoutingPanel : public juce::Component
{
public:
    explicit RoutingPanel (OmniChainProcessor& p);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void load();
    void store();
    OmniChainProcessor& proc;
    OmniChainProcessor::Routing r;
    juce::TextButton serialBtn { "One chain" }, parallelBtn { "Parallel A / B" };
    juce::ComboBox splitBox, mergeBox, splitByBox;
    juce::Label splitLbl, mergeLbl, aLbl, bLbl, byLbl;
    juce::Slider xoverSl;
    float lastXover = 200.0f;
    juce::TextButton laneBtn[oc::kNumSlots];
    juce::Slider levelA, levelB, panA, panB;
    juce::Rectangle<int> diagram;
};

// Eight bars to draw a step sequence (drag across them)
class StepEditor : public juce::Component
{
public:
    float values[8] = {};
    int playing = -1;
    std::function<void()> onChange;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent& e) override { set (e); }
    void mouseDrag (const juce::MouseEvent& e) override { set (e); }
    void mouseUp (const juce::MouseEvent&) override { if (onChange) onChange(); }
private:
    void set (const juce::MouseEvent& e);
};

// Four modulators, each moving up to two knobs (opened from the Modulation button)
class ModPanel : public juce::Component, private juce::Timer
{
public:
    explicit ModPanel (OmniChainProcessor& p);
    ~ModPanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override { if (onTouched) onTouched(); }
    std::function<void()> onTouched;
private:
    struct Col
    {
        juce::ComboBox source, shape, sync;
        juce::Slider rate, attack, release, sens, depth[2];
        juce::Label rateLbl, attackLbl, releaseLbl, sensLbl, depthLbl[2];
        juce::TextButton target[2];
        StepEditor steps;
        juce::Rectangle<int> area, meter;
    };
    void timerCallback() override;
    void load (int i);
    void store (int i);
    void pickTarget (int i, int t);
    OmniChainProcessor& proc;
    juce::OwnedArray<Col> cols;
    float shown[4] = {};
};

// Stage mode: big tiles for effects on/off, snapshots and presets (click, touch or footswitch)
class LiveView : public juce::Component, private juce::Timer
{
public:
    explicit LiveView (OmniChainProcessor& p);
    ~LiveView() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;
    void visibilityChanged() override { if (isVisible()) { bindKnobs(); startTimerHz (15); } else stopTimer(); }
    std::function<void()> onClose, onPresetChanged;

    // Each slot tile has two knobs. What they control is chosen per effect type (right-click a knob) and kept for
    // every preset: 0-7 = the effect's own knobs, 8 = the slot's Mix, 9 = its Level.
    static constexpr int kTileKnobs = 2, kCodeMix = 8, kCodeLevel = 9;
    static int knobChoice (int type, int which);
    static void setKnobChoice (int type, int which, int code);   // code -1 = back to the default
    ocui::Knob& tileKnob (int slot, int which) { return knobs[slot][which]; }   // for tests
private:
    void timerCallback() override;
    void bindKnobs();
    void showKnobMenu (int slot, int which);
    OmniChainProcessor& proc;
    juce::Rectangle<int> slotTiles[oc::kNumSlots], snapTiles[8], prevR, nextR, nameR, closeR;
    ocui::Knob knobs[oc::kNumSlots][kTileKnobs];
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att[oc::kNumSlots][kTileKnobs];
    int boundType[oc::kNumSlots], boundCode[oc::kNumSlots][kTileKnobs];
};

// Big tuner readout shown over the chain while the tuner is on (standalone app)
class TunerOverlay : public juce::Component, private juce::Timer
{
public:
    explicit TunerOverlay (OmniChainProcessor& p);
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override { proc.tunerOn = false; }
    void visibilityChanged() override { if (isVisible()) startTimerHz (20); else stopTimer(); }
private:
    void timerCallback() override;
    OmniChainProcessor& proc;
    oc::YinTuner yin;
    std::vector<float> scratch = std::vector<float> (4096, 0.0f);
    oc::TunerReading shown; float needle = 0.0f; int holdFrames = 0;
};

// Stage view (v2.10): the whole window for playing live. Huge preset and snapshot names readable from a few metres,
// big preset arrows, snapshot and effect tiles, the tempo with Tap, and the tuner in the app. Esc leaves it.
class StageView : public juce::Component, private juce::Timer
{
public:
    explicit StageView (OmniChainProcessor& p);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void visibilityChanged() override { if (isVisible()) { startTimerHz (20); grabKeyboardFocus(); } else stopTimer(); }
    std::function<void()> onClose, onPresetChanged;
private:
    void timerCallback() override;
    OmniChainProcessor& proc;
    juce::Rectangle<int> exitR, prevR, nextR, nameR, snapNameR, snapTiles[8], slotTiles[oc::kNumSlots], tempoR, tapR, tunerR, tunerBtnR;
    oc::YinTuner yin;
    std::vector<float> scratch = std::vector<float> (4096, 0.0f);
    oc::TunerReading tuned; float needle = 0.0f; int holdFrames = 0;
    juce::String shownSig;
};

// Toolbar shown only in the standalone app: audio settings, input mute, tempo, metronome, tuner, recorder
class StandaloneBar : public juce::Component, private juce::Timer
{
public:
    explicit StandaloneBar (OmniChainProcessor& p);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void timerCallback() override;
    void tap();
    OmniChainProcessor& proc;
    juce::TextButton audioBtn { "Audio settings" }, inputBtn { "Input" }, inModeBtn { "Mono 1" }, folderBtn { "Recordings" }, midiBtn { "MIDI" };
    RCButton tapBtn { "Tap" }, metroBtn { "Metronome" }, tunerBtn { "Tuner" }, recBtn { "Record" };
    juce::Slider bpm, metroVol;
    juce::Label recTime;
    juce::Array<double> taps;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String note; double noteUntil = 0; int shownRender = 0;
    AudioWatchdog watchdog; juce::String watchedDevice;
    void watchAudio();
    void showRecordingsMenu();
    void pickDI (bool render);
public:
    std::function<void()> onOpenMidiLayout;
};

// Everything you see, laid out at a fixed design size; OmniChainEditor scales it to any window size.
class OmniChainPanel : public juce::Component, public juce::DragAndDropContainer, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit OmniChainPanel (OmniChainProcessor&);
    ~OmniChainPanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void rebuildPresetMenu();
    void stepPreset (int delta);
    void savePreset (bool askNewName = false);
    void doSave (const juce::String& name);
    void showMoreMenu();
    void importPreset (const juce::File& f);
    void importPack (const juce::File& f);
    void showPackExport();
    bool isUserPreset() const { return proc.userPresetFile (proc.currentPresetName).existsAsFile(); }
public:
    std::function<void (float)> onScaleChosen;
    std::function<void (int, int)> onShapeChosen;
    std::function<void()> onThemeChanged;
    std::function<void()> onLanguageChanged;          // the editor rebuilds the panel in the new language
    int getNewDownloadCount() const { return newDownloads.size(); }
    const juce::Array<juce::File>& getNewDownloads() const { return newDownloads; }
    void rescanDownloads() { newDownloads = OmniChainProcessor::findNewDownloads(); }
    void showScale (float s);
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int, int) override;
    void mouseUp (const juce::MouseEvent& e) override;
private:

    OmniChainProcessor& proc;
    juce::SharedResourcePointer<ocui::SharedLookAndFeel> lnfHolder;
    ocui::LookAndFeel& lnf = *lnfHolder;
    std::unique_ptr<SlotCard> cards[oc::kNumSlots];
    juce::ComboBox presetBox;
    RCButton prevBtn { "<" }, nextBtn { ">" };
    juce::TextButton saveBtn { "Save" }, loadBtn { "More" };
    juce::TextButton undoBtn { "Undo" }, redoBtn { "Redo" }, aBtn { "A" }, bBtn { "B" }, abCopyBtn { "Copy" }, browseBtn { "Browse" }, routeBtn { "Route" };
    juce::TextButton modBtn { "Modulation" }, liveBtn { "Live view" };
    juce::Component::SafePointer<juce::CallOutBox> modBox, routeBox;
    int historyTicks = 0;
    juce::OwnedArray<RCButton> snapBtns;
    juce::Label snapLbl;
    void showSnapshotMenu (int i);
    void refreshHeaderButtons();
    bool userTouched = false;
    void mouseDown (const juce::MouseEvent&) override { userTouched = true; }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override { userTouched = true; }
    bool keyPressed (const juce::KeyPress& k) override;
    juce::Label learnBanner, inputBanner;
    juce::ComboBox sizeBox;
    ocui::Knob inKnob, mixKnob, outKnob;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> inAtt, mixAtt, outAtt;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Array<juce::File> userPresets;
    float inLvl = 0, outLvl = 0;
    juce::String shownPreset;
    juce::Array<juce::File> newDownloads;  // captures / IRs waiting in the Downloads folder
    int scanTicks = 0;
    juce::TooltipWindow tooltips { this, 700 };
    std::unique_ptr<StandaloneBar> standaloneBar;
    TunerOverlay tunerOverlay { proc };
    PresetBrowser browser { proc };
    LiveView live { proc };
    LooperView looper { proc };
    juce::TextButton looperBtn { "Looper" };
    PracticeView practice { proc };
    MeterView meters { proc };
    StageView stage { proc };
    MidiLayoutView midiLayout { proc };
    juce::TextButton stageBtn { "Stage" };
    juce::TextButton metersBtn { "Meters" };
    juce::TextButton practiceBtn { "Practice" };
public:
    void showLooper (int slot);            // -1 = the first Looper in the chain (or offer to add one)
    LooperView& getLooperView() { return looper; }
    PracticeView& getPracticeView() { return practice; }
    MeterView& getMeterView() { return meters; }
    StageView& getStageView() { return stage; }
    MidiLayoutView& getMidiLayoutView() { return midiLayout; }
    void showMidiLayout (bool show) { midiLayout.setVisible (show); if (show) midiLayout.toFront (true); }
    void showStage (bool show) { stage.setVisible (show); if (show) stage.toFront (true); }
    void showMeters (bool show) { meters.setVisible (show); if (show) meters.toFront (true); }
    void showPractice (bool show);
private:

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OmniChainPanel)
};

// The plugin window: holds the panel and scales it (drag the corner, or pick a size in the header)
class OmniChainEditor : public juce::AudioProcessorEditor
{
public:
    explicit OmniChainEditor (OmniChainProcessor&);
    void paint (juce::Graphics& g) override { g.fillAll (ocui::bg0); }
    void resized() override;
private:
    OmniChainProcessor& proc;
    std::unique_ptr<OmniChainPanel> panel;
    void buildPanel();
    int baseW = 1220, baseH = 790;
    bool ready = false;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OmniChainEditor)
};

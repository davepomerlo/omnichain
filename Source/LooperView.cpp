// OmniChain - the full Looper view: four tracks with waveforms, transport buttons and every looper setting
#include "PluginEditor.h"

using namespace juce;
using namespace oc::loop;
using oc_i18n::tr;

namespace
{
struct SettingDef { const char* label; int opt; std::initializer_list<const char*> items; const char* tip; int where; };   // where: 0 everywhere, 1 plugin only, 2 app only
const SettingDef kSettings[] = {
    { "Tracks 2-4", OptSync, { "Follow track 1", "Own length" },
      "Follow track 1: the other tracks start on the first loop's downbeat and are whole multiples of its length, so everything stays in time", 0 },
    { "Quantize", OptQuant, { "Off", "Beat", "Bar", "Loop" },
      "Record, play and stop on the next beat, bar, or the first loop's downbeat. A press up to 0.12 s late still counts as on time.", 0 },
    { "After recording", OptAfterRec, { "Play", "Overdub", "Play, next track" },
      "What closing a loop does: play it, go straight into overdub, or play it and select the next track (one-pedal looping)", 0 },
    { "Overdub mode", OptDubMode, { "Add on top", "Replace" },
      "Add on top layers your playing over the loop. Replace punches in: the old take is muted and replaced while you overdub.", 0 },
    { "Start mode", OptStartMode, { "Instant", "Fade in", "Tape start" }, "How a track starts playing", 0 },
    { "Stop mode", OptStopMode, { "Instant", "Fade out", "Tape stop", "End of loop" }, "How a track stops: at once, fading, slowing down like tape, or when it reaches its end", 0 },
    { "Speed changes", OptGlide, { "Instant", "Tape glide" }, "Tape glide: speed and reverse changes swoop like a tape machine", 0 },
    { "Play tracks", OptPlayMode, { "Together", "One at a time" }, "One at a time: starting a track stops the others, for verse / chorus parts", 0 },
    { "DAW transport", OptTransport, { "Ignore", "Follow" },
      "Follow: loops stop and start with your DAW, and loops recorded on the beat grid stay locked to its bars", 1 },
    { "App tempo", OptTempo, { "Don't change", "From first loop" },
      "From first loop: the first loop you record sets the app's tempo, so the metronome, delays and quantize follow it", 2 },
};
const char* const kMainText[6] = { "Record", "Start now", "Close loop", "Overdub", "Stop dub", "Play" };
const char* const kStateText[6] = { "No loop", "Waiting", "Recording", "Playing", "Overdubbing", "Stopped" };

Colour stateColour (int st)
{
    return st == Recording ? Colour (0xffff5a5a) : st == Overdubbing ? Colour (0xffffa94d) : st == Playing ? Colour (0xff4fd1a0)
         : st == Armed ? Colour (0xffd9534f) : st == Stopped ? Colour (0xff6c7a99) : ocui::textDim;
}

String timeText (float secs)
{
    const int t10 = roundToInt (secs * 10.0f);
    return String (t10 / 600) + ":" + String ((t10 / 10) % 60).paddedLeft ('0', 2) + "." + String (t10 % 10);
}
}

LooperView::LooperView (OmniChainProcessor& p) : proc (p)
{
    for (int t = 0; t < kTracks; ++t)
    {
        auto& l = lanes[t];
        const String n = String (t + 1);
        auto act = [this, n] (const char* a) { return [this, a, n] { proc.looperAction (slot, String (a) + "." + n); }; };
        l.main.onClick = act ("main"); l.play.onClick = act ("play"); l.undo.onClick = act ("undo"); l.redo.onClick = act ("redo");
        l.clear.onClick = act ("clear"); l.x2.onClick = act ("x2"); l.half.onClick = act ("half");
        l.reverse.onClick = act ("reverse"); l.oneShot.onClick = act ("oneshot"); l.mute.onClick = act ("mute");
        l.save.onClick = [this, t] { saveTrack (t); };
        l.load.onClick = [this, t] { loadTrack (t); };
        for (auto* b : { &l.main, &l.play, &l.undo, &l.redo, &l.clear, &l.x2, &l.half, &l.reverse, &l.oneShot, &l.mute, &l.save, &l.load })
            addAndMakeVisible (*b);
        for (auto* b : { &l.undo, &l.redo, &l.clear, &l.x2, &l.half, &l.reverse, &l.oneShot, &l.mute, &l.save, &l.load })
            b->getProperties().set ("small", true);
        l.main.setTooltip ("Record, close the loop, overdub (right-click: MIDI learn)");
        l.undo.setTooltip ("Undo the newest overdub layer (as many times as you like)");
        l.redo.setTooltip ("Bring back the layer you undid");
        l.x2.setTooltip ("Double the loop's length (it repeats once), to play longer phrases over it");
        l.half.setTooltip ("Keep only the first half of the loop");
        l.reverse.setTooltip ("Play this track backwards");
        l.oneShot.setTooltip ("Play once, then stop (for intros, hits and endings)");
        l.mute.setTooltip ("Silence this track; it keeps running in time");
        l.save.setTooltip ("Save this track as a WAV file");
        l.load.setTooltip ("Load an audio file into this track (or drop one on it)");
        l.speed.addItemList ({ "1/4x", "1/2x", "1x", "2x" }, 1);
        l.speed.setTooltip ("Speed: half speed is an octave down, double an octave up (with the Speed knob on top)");
        l.speed.onChange = [this, t] { proc.setLoopOpt (slot, trackOpt (t, TSpeed), (float) (lanes[t].speed.getSelectedId() - 3)); };
        addAndMakeVisible (l.speed);
        l.level.setRange (-30.0, 6.0, 0.1); l.level.setDoubleClickReturnValue (true, 0.0); l.level.setTextValueSuffix (" dB");
        l.pan.setRange (-1.0, 1.0, 0.01);   l.pan.setDoubleClickReturnValue (true, 0.0);
        for (auto* s : { &l.level, &l.pan })
        {
            s->setSliderStyle (Slider::LinearHorizontal);
            s->setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
            s->setPopupDisplayEnabled (true, false, nullptr);
            addAndMakeVisible (*s);
        }
        l.level.setTooltip ("Track level");
        l.pan.setTooltip ("Track pan");
        l.level.onValueChange = [this, t] { proc.setLoopOpt (slot, trackOpt (t, TLevel), (float) lanes[t].level.getValue()); repaint (lanes[t].info); };
        l.pan.onValueChange   = [this, t] { proc.setLoopOpt (slot, trackOpt (t, TPan), (float) lanes[t].pan.getValue()); };
    }
    playAll.onClick  = [this] { proc.looperAction (slot, "playall"); };
    stopAll.onClick  = [this] { proc.looperAction (slot, "stopall"); };
    clearAll.onClick = [this] { proc.looperAction (slot, "clearall"); };
    nextBtn.onClick  = [this] { proc.looperAction (slot, "next"); };
    saveAll.onClick  = [this]
    {
        const int n = proc.exportAllLoops (slot, OmniChainProcessor::getLoopsFolder());
        if (n == 0) { message.setText (tr ("Nothing to save yet"), dontSendNotification); return; }
    };
    folderBtn.onClick = [] { auto d = OmniChainProcessor::getLoopsFolder(); d.createDirectory(); d.startAsProcess(); };
    closeBtn.onClick = [this] { if (onClose) onClose(); };
    addBtn.onClick = [this]
    {
        // a new Looper goes after the last effect in the chain (loopers usually sit at the end)
        int last = -1, target = -1;
        for (int s = 0; s < oc::kNumSlots; ++s) if (proc.getSlotType (s) != oc::FxNone) last = s;
        for (int s = last + 1; s < oc::kNumSlots && target < 0; ++s) if (proc.getSlotType (s) == oc::FxNone) target = s;
        for (int s = 0; s < oc::kNumSlots && target < 0; ++s) if (proc.getSlotType (s) == oc::FxNone) target = s;
        if (target < 0) { message.setText (tr ("All eight slots are in use: change one to Looper"), dontSendNotification); return; }
        proc.setSlotType (target, oc::FxLooper, true);
        proc.engine.service();
        showFor (target);
    };
    for (auto* b : { &playAll, &stopAll, &clearAll, &nextBtn }) { b->getProperties().set ("small", true); addAndMakeVisible (*b); }
    for (auto* b : { &saveAll, &folderBtn, &closeBtn }) { b->getProperties().set ("small", true); addAndMakeVisible (*b); }
    addChildComponent (addBtn);
    playAll.setTooltip ("Play every track that has a loop");
    stopAll.setTooltip ("Stop every track");
    clearAll.setTooltip ("Erase every track");
    nextBtn.setTooltip ("Select the next track (the slot's buttons and the footswitch act on the selected one)");
    saveAll.setTooltip ("Save every track as a WAV file in the Loops folder");

    for (const auto& d : kSettings)
    {
        auto* s = settings.add (new Setting());
        s->opt = d.opt;
        s->label.setText (d.label, dontSendNotification);
        s->label.setFont (Font (11.0f, Font::bold));
        s->label.setColour (Label::textColourId, ocui::textDim);
        s->label.setInterceptsMouseClicks (false, false);
        int id = 1;
        for (auto* it : d.items) s->box.addItem (it, id++);
        s->box.setTooltip (d.tip);
        const int opt = d.opt;
        s->box.onChange = [this, s, opt] { proc.setLoopOpt (slot, opt, (float) (s->box.getSelectedId() - 1)); };
        const bool show = d.where == 0 || (d.where == 1 && ! proc.isStandalone()) || (d.where == 2 && proc.isStandalone());
        addChildComponent (s->label); addChildComponent (s->box);
        s->label.setVisible (show); s->box.setVisible (show);
    }
    fade.setRange (0.1, 10.0, 0.05);
    fade.setSkewFactorFromMidPoint (1.5);
    fade.setTextValueSuffix (" s");
    fade.setSliderStyle (Slider::LinearHorizontal);
    fade.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
    fade.setPopupDisplayEnabled (true, false, nullptr);
    fade.setDoubleClickReturnValue (true, 2.0);
    fade.setTooltip ("How long fades and tape starts / stops take");
    fade.onValueChange = [this] { proc.setLoopOpt (slot, OptFadeSec, (float) fade.getValue()); fadeLabel.setText (tr ("Fade time") + " " + String (fade.getValue(), 1) + " s", dontSendNotification); };
    fadeLabel.setFont (Font (11.0f, Font::bold));
    fadeLabel.setColour (Label::textColourId, ocui::textDim);
    addAndMakeVisible (fade); addAndMakeVisible (fadeLabel);
    for (auto* l : { &message, &hint })
    {
        l->setFont (Font (12.0f));
        l->setColour (Label::textColourId, ocui::textDim);
        l->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (*l);
    }
    message.setJustificationType (Justification::centredRight);
    message.setColour (Label::textColourId, Colour (0xff4fd1a0));
    hint.setText (proc.usesMidi() ? "Right-click a button to give it a MIDI footswitch. Level, Keep, Speed and Length are knobs on the slot."
                                  : "Level, Keep (overdub feedback), Speed and Length are knobs on the slot; your DAW can automate them.",
                  dontSendNotification);
    shownMsg = proc.loopMessageSerial;
}

LooperView::~LooperView() = default;

bool LooperView::valid() const { return isPositiveAndBelow (slot, oc::kNumSlots) && proc.getSlotType (slot) == oc::FxLooper; }

void LooperView::showFor (int s)
{
    slot = s;
    if (valid())
    {
        const String sl = "s" + String (slot + 1) + ".loop.";
        for (int t = 0; t < kTracks; ++t)
        {
            auto& l = lanes[t];
            const String n = "." + String (t + 1);
            enableMidiLearn (proc, l.main.onRightClick, sl + "main" + n);
            enableMidiLearn (proc, l.play.onRightClick, sl + "play" + n);
            enableMidiLearn (proc, l.undo.onRightClick, sl + "undo" + n);
            enableMidiLearn (proc, l.redo.onRightClick, sl + "redo" + n);
            enableMidiLearn (proc, l.clear.onRightClick, sl + "clear" + n);
            enableMidiLearn (proc, l.x2.onRightClick, sl + "x2" + n);
            enableMidiLearn (proc, l.half.onRightClick, sl + "half" + n);
            enableMidiLearn (proc, l.reverse.onRightClick, sl + "reverse" + n);
            enableMidiLearn (proc, l.oneShot.onRightClick, sl + "oneshot" + n);
            enableMidiLearn (proc, l.mute.onRightClick, sl + "mute" + n);
        }
        enableMidiLearn (proc, playAll.onRightClick, sl + "playall");
        enableMidiLearn (proc, stopAll.onRightClick, sl + "stopall");
        enableMidiLearn (proc, clearAll.onRightClick, sl + "clearall");
        enableMidiLearn (proc, nextBtn.onRightClick, sl + "next");
    }
    refreshSettings();
    resized();
    repaint();
}

void LooperView::refreshSettings()
{
    const bool ok = valid();
    for (auto* s : settings) s->box.setSelectedId (1 + roundToInt (proc.getLoopOpt (slot, s->opt)), dontSendNotification);
    const float f = proc.getLoopOpt (slot, OptFadeSec);
    fade.setValue (f > 0.0f ? f : 2.0, dontSendNotification);
    fadeLabel.setText (tr ("Fade time") + " " + String (fade.getValue(), 1) + " s", dontSendNotification);
    for (int t = 0; t < kTracks; ++t)
    {
        auto& l = lanes[t];
        l.speed.setSelectedId (3 + roundToInt (proc.getLoopOpt (slot, trackOpt (t, TSpeed))), dontSendNotification);
        l.level.setValue (proc.getLoopOpt (slot, trackOpt (t, TLevel)), dontSendNotification);
        l.pan.setValue (proc.getLoopOpt (slot, trackOpt (t, TPan)), dontSendNotification);
    }
    for (int i = 0; i < getNumChildComponents(); ++i)
    {
        auto* c = getChildComponent (i);
        if (c == &addBtn) c->setVisible (! ok);
        else if (c == &closeBtn || c == &message || c == &hint) c->setVisible (true);
        else
        {
            bool settingHidden = false;
            for (int k = 0; k < settings.size(); ++k)
                if (c == &settings[k]->box || c == &settings[k]->label)
                {
                    const int w = (int) kSettings[k].where;
                    settingHidden = (w == 1 && proc.isStandalone()) || (w == 2 && ! proc.isStandalone());
                }
            c->setVisible (ok && ! settingHidden);
        }
    }
}

int LooperView::laneAt (int y) const
{
    for (int t = 0; t < kTracks; ++t) if (lanes[t].area.getY() <= y && y < lanes[t].area.getBottom()) return t;
    return -1;
}

void LooperView::resized()
{
    auto r = getLocalBounds().reduced (14, 8);
    header = r.removeFromTop (34);
    {
        auto h = header;
        closeBtn.setBounds (h.removeFromRight (70).reduced (0, 4)); h.removeFromRight (14);
        folderBtn.setBounds (h.removeFromRight (96).reduced (0, 4)); h.removeFromRight (6);
        saveAll.setBounds (h.removeFromRight (76).reduced (0, 4)); h.removeFromRight (14);
        clearAll.setBounds (h.removeFromRight (76).reduced (0, 4)); h.removeFromRight (6);
        stopAll.setBounds (h.removeFromRight (76).reduced (0, 4)); h.removeFromRight (6);
        playAll.setBounds (h.removeFromRight (76).reduced (0, 4)); h.removeFromRight (6);
        nextBtn.setBounds (h.removeFromRight (86).reduced (0, 4)); h.removeFromRight (14);
        memR = h.removeFromRight (190).reduced (0, 9);
    }
    r.removeFromTop (6);
    auto foot = r.removeFromBottom (22);
    message.setBounds (foot.removeFromRight (foot.getWidth() / 2));
    hint.setBounds (foot);
    addBtn.setBounds (getLocalBounds().withSizeKeepingCentre (220, 40).translated (0, 30));

    // settings: two rows
    auto sa = r.removeFromTop (96);
    const int perRow = 6;
    int i = 0;
    for (auto* s : settings)
    {
        const int k = settings.indexOf (s);
        const int w = (int) kSettings[k].where;
        if ((w == 1 && proc.isStandalone()) || (w == 2 && ! proc.isStandalone())) continue;
        const int row = i / perRow, col = i % perRow;
        const int cw = sa.getWidth() / perRow;
        Rectangle<int> cell (sa.getX() + col * cw, sa.getY() + row * 48, cw - 10, 46);
        s->label.setBounds (cell.removeFromTop (16));
        s->box.setBounds (cell.removeFromTop (26));
        ++i;
    }
    {
        const int row = i / perRow, col = i % perRow;
        const int cw = sa.getWidth() / perRow;
        Rectangle<int> cell (sa.getX() + col * cw, sa.getY() + row * 48, cw - 10, 46);
        fadeLabel.setBounds (cell.removeFromTop (16));
        fade.setBounds (cell.removeFromTop (26));
    }
    r.removeFromTop (8);

    const int lh = r.getHeight() / kTracks;
    for (int t = 0; t < kTracks; ++t)
    {
        auto& l = lanes[t];
        l.area = Rectangle<int> (r.getX(), r.getY() + t * lh, r.getWidth(), lh - 8);
        auto a = l.area.reduced (10, 8);
        l.info = a.removeFromLeft (150);
        auto ctl = a.removeFromRight (560);
        a.removeFromRight (10); a.removeFromLeft (4);
        l.wave = a;
        const int bh = jmin (30, (ctl.getHeight() - 6) / 2);
        auto row1 = ctl.removeFromTop (bh); ctl.removeFromTop (jmax (2, ctl.getHeight() - bh));
        auto row2 = ctl.removeFromTop (bh);
        l.main.setBounds (row1.removeFromLeft (110)); row1.removeFromLeft (6);
        l.play.setBounds (row1.removeFromLeft (70)); row1.removeFromLeft (10);
        const int sw = (row1.getWidth() - 4 * 5) / 5;
        for (auto* b : { &l.undo, &l.redo, &l.clear, &l.x2, &l.half }) { b->setBounds (row1.removeFromLeft (sw)); row1.removeFromLeft (5); }
        l.reverse.setBounds (row2.removeFromLeft (62)); row2.removeFromLeft (5);
        l.speed.setBounds (row2.removeFromLeft (68)); row2.removeFromLeft (5);
        l.oneShot.setBounds (row2.removeFromLeft (56)); row2.removeFromLeft (5);
        l.mute.setBounds (row2.removeFromLeft (52)); row2.removeFromLeft (10);
        l.load.setBounds (row2.removeFromRight (50)); row2.removeFromRight (5);
        l.save.setBounds (row2.removeFromRight (50)); row2.removeFromRight (10);
        l.pan.setBounds (row2.removeFromRight (70)); row2.removeFromRight (6);
        l.level.setBounds (row2);
    }
}

void LooperView::paint (Graphics& g)
{
    g.fillAll (ocui::bg0);
    g.setColour (ocui::text);
    g.setFont (Font (22.0f, Font::bold));
    auto h = header;
    g.drawText (tr ("Looper"), h.removeFromLeft (110), Justification::centredLeft);
    g.setColour (ocui::textDim);
    g.setFont (Font (13.0f, Font::bold));
    if (! valid())
    {
        g.drawText (tr ("There's no Looper in the chain yet."), getLocalBounds().withSizeKeepingCentre (500, 30).translated (0, -20), Justification::centred);
        return;
    }
    g.drawText (oc_i18n::trf ("Slot %1", { String (slot + 1) }), h.removeFromLeft (80), Justification::centredLeft);
    // memory
    {
        const float used = st[StMemUsed], total = st[StMemSeconds];
        auto m = memR.toFloat();
        g.setColour (ocui::track); g.fillRoundedRectangle (m.withTrimmedTop (14), 3.0f);
        g.setColour (st[StMemFull] > 0.5f ? Colour (0xffff5a5a) : Colour (0xff6c7a99));
        g.fillRoundedRectangle (m.withTrimmedTop (14).withWidth (jmax (2.0f, m.getWidth() * jlimit (0.0f, 1.0f, used))), 3.0f);
        g.setColour (st[StMemFull] > 0.5f ? Colour (0xffff5a5a) : ocui::textDim);
        g.setFont (Font (11.0f, Font::bold));
        const String txt = st[StMemFull] > 0.5f ? tr ("Memory full: oldest undo steps were dropped")
                                                : oc_i18n::trf ("Memory: %1 of %2 left", { timeText (total * (1.0f - used)), timeText (total) });
        g.drawFittedText (txt, m.withHeight (13).toNearestInt(), Justification::centredLeft, 1, 0.7f);
    }
    const int sel = (int) st[StSelected], master = (int) st[StMaster];
    for (int t = 0; t < kTracks; ++t)
    {
        const auto& l = lanes[t];
        const float* s = st + trackStatus (t, 0);
        const int state = (int) s[TsState], pend = (int) s[TsPending], flags = (int) s[TsFlags];
        const Colour sc = stateColour (state);
        auto area = l.area.toFloat();
        g.setColour (t == sel ? ocui::cardHi : ocui::card);
        g.fillRoundedRectangle (area, 10.0f);
        if (t == sel) { g.setColour (sc.withAlpha (0.8f)); g.drawRoundedRectangle (area.reduced (1.0f), 10.0f, 2.0f); }
        if (t == dropLane) { g.setColour (Colour (0xff4fd1a0)); g.drawRoundedRectangle (area.reduced (1.0f), 10.0f, 3.0f); }
        // info
        auto inf = l.info;
        g.setColour (ocui::text);
        g.setFont (Font (17.0f, Font::bold));
        g.drawText (oc_i18n::trf ("Track %1", { String (t + 1) }) + (t == master ? "  *" : ""), inf.removeFromTop (22), Justification::centredLeft);
        g.setColour (sc);
        g.setFont (Font (13.0f, Font::bold));
        String stTxt = tr (kStateText[jlimit (0, 5, state)]);
        if (flags & FlagStopping) stTxt = tr ("Stopping");
        if (flags & FlagBusy) stTxt = tr ("Working...");
        if (flags & FlagReplace) stTxt = tr ("Replacing");
        g.drawText (stTxt, inf.removeFromTop (18), Justification::centredLeft);
        g.setColour (ocui::textDim);
        g.setFont (Font (12.0f));
        if (s[TsLen] > 0.0f)
        {
            String ln = timeText (s[TsLen]);
            if (s[TsBeats] > 0.0f)
            {
                const float bars = s[TsBeats] / jmax (1.0f, st[StBeatsPerBar]);
                ln << "  " << (std::abs (bars - std::round (bars)) < 0.01f ? oc_i18n::trf ("%1 bars", { String (roundToInt (bars)) }) : oc_i18n::trf ("%1 beats", { String (roundToInt (s[TsBeats])) }));
            }
            g.drawText (ln, inf.removeFromTop (16), Justification::centredLeft);
        }
        if (s[TsUndo] > 0.0f || s[TsRedo] > 0.0f)
            g.drawText (s[TsRedo] > 0.0f ? oc_i18n::trf ("Overdubs: %1 (redo: %2)", { String ((int) s[TsUndo]), String ((int) s[TsRedo]) })
                                         : oc_i18n::trf ("Overdubs: %1", { String ((int) s[TsUndo]) }), inf.removeFromTop (16), Justification::centredLeft);
        // labels over the track's level and pan
        g.setColour (ocui::textDim);
        g.setFont (Font (10.5f, Font::bold));
        g.drawText (tr ("LEVEL") + " " + String (l.level.getValue(), 1) + " dB", l.level.getBounds().translated (0, -15).withHeight (14), Justification::centredLeft);
        g.drawText (tr ("PAN"), l.pan.getBounds().translated (0, -15).withHeight (14), Justification::centredLeft);
        String tags;
        if (flags & FlagSynced) tags << tr ("follows track 1") << "  ";
        if (flags & FlagLocked) tags << tr ("locked to the bars");
        if (tags.isNotEmpty()) g.drawText (tags.trim(), inf.removeFromTop (16), Justification::centredLeft);
        // waveform
        auto w = l.wave.toFloat();
        g.setColour (ocui::bg0.withAlpha (0.7f));
        g.fillRoundedRectangle (w, 6.0f);
        if (s[TsLen] > 0.0f)
        {
            const float* bins = st + StBins + t * kBins;
            const float bw = w.getWidth() / kBins, mid = w.getCentreY();
            const bool muted = proc.getLoopOpt (slot, trackOpt (t, TMute)) > 0.5f;
            g.setColour ((state == Stopped || muted ? ocui::textDim : sc).withAlpha (0.75f));
            for (int b = 0; b < kBins; ++b)
            {
                const float a = jlimit (0.02f, 1.0f, std::sqrt (bins[b]) * 1.1f) * (w.getHeight() * 0.45f);
                g.fillRect (w.getX() + b * bw + 0.5f, mid - a, jmax (1.0f, bw - 1.0f), 2.0f * a);
            }
            if (state == Playing || state == Overdubbing)
            {
                const float x = w.getX() + w.getWidth() * jlimit (0.0f, 1.0f, s[TsPos]);
                g.setColour (ocui::text); g.fillRect (x - 1.0f, w.getY() + 2.0f, 2.0f, w.getHeight() - 4.0f);
            }
            if (muted) { g.setColour (ocui::text); g.setFont (Font (12.0f, Font::bold)); g.drawText (tr ("Muted"), w.reduced (8, 4), Justification::topRight); }
        }
        if (state == Recording)
        {
            const float x = w.getX() + w.getWidth() * jlimit (0.0f, 1.0f, s[TsPos]);
            g.setColour (sc.withAlpha (0.25f)); g.fillRoundedRectangle (w.withRight (jmax (w.getX() + 6.0f, x)), 6.0f);
        }
        String over;
        if (pend != PendNone)
        {
            const String secs = String (s[TsWait], 1) + " s";
            over = pend == PendRec ? oc_i18n::trf ("Recording starts in %1", { secs }) : pend == PendClose ? oc_i18n::trf ("Loop closes in %1", { secs })
                 : pend == PendPlay ? oc_i18n::trf ("Starts in %1", { secs }) : pend == PendStop ? oc_i18n::trf ("Stops in %1", { secs }) : String();
        }
        else if (state == Empty) over = tr ("Empty: press Record, or drop an audio file here");
        else if (state == Armed) over = tr ("Waiting for your first note...");
        if (over.isNotEmpty())
        {
            g.setColour (ocui::text.withAlpha (0.85f)); g.setFont (Font (14.0f, Font::bold));
            g.drawText (over, w.reduced (10, 4), Justification::centred);
        }
    }
}

void LooperView::mouseUp (const MouseEvent& e)
{
    if (! valid()) return;
    for (int t = 0; t < kTracks; ++t)
        if (lanes[t].wave.contains (e.getPosition()) || lanes[t].info.contains (e.getPosition())) { proc.looperAction (slot, "select." + String (t + 1)); return; }
}

void LooperView::timerCallback()
{
    if (! valid())
    {
        if (addBtn.isVisible() == false) refreshSettings();
        return;
    }
    if (! lanes[0].main.isVisible()) refreshSettings();
    for (int k = 0; k < kNumStatus; ++k) st[k] = proc.engine.getSlotStatusX (slot, k);
    for (int t = 0; t < kTracks; ++t)
    {
        auto& l = lanes[t];
        const float* s = st + trackStatus (t, 0);
        const int state = (int) s[TsState], pend = (int) s[TsPending];
        String m = kMainText[jlimit (0, 5, state)];
        if (state == Armed && pend == PendRec) m = "Cancel";
        if (l.main.getButtonText() != m) l.main.setButtonText (m);
        l.main.setColour (TextButton::buttonColourId, state == Recording ? Colour (0xffb3262e) : (state == Overdubbing ? Colour (0xffb36b1e) : (state == Armed ? Colour (0xff7a2a2a) : ocui::knobBody)));
        const String pl = (state == Playing || state == Overdubbing) ? "Stop" : "Play";
        if (l.play.getButtonText() != pl) l.play.setButtonText (pl);
        const bool has = s[TsLen] > 0.0f && state != Recording;
        l.play.setEnabled (state >= Recording);
        l.undo.setEnabled (s[TsUndo] > 0.0f || state == Overdubbing);
        l.redo.setEnabled (s[TsRedo] > 0.0f);
        l.clear.setEnabled (state != Empty);
        l.x2.setEnabled (has); l.half.setEnabled (has); l.save.setEnabled (has);
        auto lit = [] (Button& b, bool on, Colour c) { b.setColour (TextButton::buttonColourId, on ? c : ocui::knobBody); };
        lit (l.reverse, proc.getLoopOpt (slot, trackOpt (t, TReverse)) > 0.5f, Colour (0xff6a4fd1));
        lit (l.oneShot, proc.getLoopOpt (slot, trackOpt (t, TOneShot)) > 0.5f, Colour (0xff4f8fd1));
        lit (l.mute, proc.getLoopOpt (slot, trackOpt (t, TMute)) > 0.5f, Colour (0xffb3262e));
        const int sp = 3 + roundToInt (proc.getLoopOpt (slot, trackOpt (t, TSpeed)));
        if (l.speed.getSelectedId() != sp) l.speed.setSelectedId (sp, dontSendNotification);
    }
    if (proc.loopMessageSerial != shownMsg) { shownMsg = proc.loopMessageSerial; message.setText (proc.loopMessage, dontSendNotification); }
    repaint();
}

void LooperView::saveTrack (int t)
{
    if (! valid()) return;
    auto dir = OmniChainProcessor::getLoopsFolder();
    dir.createDirectory();
    chooser = std::make_unique<FileChooser> (tr ("Save the loop as a WAV file"),
                                             dir.getChildFile ("Loop " + Time::getCurrentTime().formatted ("%Y-%m-%d %H%M") + " track " + String (t + 1) + ".wav"), "*.wav");
    Component::SafePointer<LooperView> safe (this);
    chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting,
                          [safe, t] (const FileChooser& fc)
    {
        if (safe == nullptr || fc.getResult() == File()) return;
        if (! safe->proc.exportLoopTrack (safe->slot, t, fc.getResult().withFileExtension ("wav")))
            safe->message.setText (tr ("Nothing to save yet"), dontSendNotification);
    });
}

void LooperView::loadTrack (int t)
{
    if (! valid()) return;
    chooser = std::make_unique<FileChooser> (tr ("Load an audio file into the track"), OmniChainProcessor::getLoopsFolder(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    Component::SafePointer<LooperView> safe (this);
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [safe, t] (const FileChooser& fc)
    {
        if (safe == nullptr || ! fc.getResult().existsAsFile()) return;
        String err;
        if (! safe->proc.importLoopTrack (safe->slot, t, fc.getResult(), err)) safe->message.setText (tr (err), dontSendNotification);
    });
}

bool LooperView::isInterestedInFileDrag (const StringArray& files)
{
    if (! valid() || files.size() != 1) return false;
    return File (files[0]).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3");
}

void LooperView::filesDropped (const StringArray& files, int, int y)
{
    const int t = laneAt (y);
    dropLane = -1;
    repaint();
    if (t < 0 || files.isEmpty()) return;
    String err;
    if (! proc.importLoopTrack (slot, t, File (files[0]), err)) message.setText (tr (err), dontSendNotification);
}

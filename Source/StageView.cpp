// OmniChain - Stage view: the whole window for playing live
#include "PluginEditor.h"

using namespace juce;
using oc_i18n::tr;

namespace
{
const Colour kGood (0xff4fd1a0), kOff (0xffffc94d), kSnapOn (0xff3d6bd6);
}

StageView::StageView (OmniChainProcessor& p) : proc (p)
{
    setWantsKeyboardFocus (true);
}

void StageView::resized()
{
    auto r = getLocalBounds().reduced (24, 16);
    auto top = r.removeFromTop (44);
    exitR = top.removeFromLeft (190);
    tunerBtnR = proc.isStandalone() ? top.removeFromRight (150) : Rectangle<int>();
    if (proc.isStandalone()) top.removeFromRight (12);
    tapR = top.removeFromRight (110);
    top.removeFromRight (12);
    tempoR = top.removeFromRight (220);
    r.removeFromTop (10);
    auto slots = r.removeFromBottom (74);
    r.removeFromBottom (14);
    auto snaps = r.removeFromBottom (110);
    r.removeFromBottom (14);
    const int sw = (snaps.getWidth() - 7 * 10) / 8;
    for (int i = 0; i < 8; ++i) snapTiles[i] = Rectangle<int> (snaps.getX() + i * (sw + 10), snaps.getY(), sw, snaps.getHeight());
    const int lw = (slots.getWidth() - 7 * 10) / oc::kNumSlots;
    for (int s = 0; s < oc::kNumSlots; ++s) slotTiles[s] = Rectangle<int> (slots.getX() + s * (lw + 10), slots.getY(), lw, slots.getHeight());
    prevR = r.removeFromLeft (130);
    nextR = r.removeFromRight (130);
    r.reduce (20, 0);
    tunerR = proc.isStandalone() ? r.removeFromBottom (130) : Rectangle<int>();
    nameR = r.removeFromTop (r.getHeight() * 3 / 5);
    snapNameR = r;
}

void StageView::timerCallback()
{
    if (proc.isStandalone() && proc.tunerOn.load())
    {
        const double rate = proc.getSampleRate();
        scratch.resize ((size_t) oc::YinTuner::samplesNeeded (rate));
        proc.copyTunerInput (scratch.data(), (int) scratch.size());
        const auto t = yin.detect (scratch.data(), (int) scratch.size(), rate);
        if (t.hz > 0.0f && t.clarity > 0.6f) { tuned = t; holdFrames = 12; }
        else if (holdFrames > 0) --holdFrames;
        else tuned = {};
        needle += ((tuned.hz > 0 ? tuned.cents : 0.0f) - needle) * 0.45f;
        repaint();
        return;
    }
    // repaint only when something shown changed
    String sig; sig << proc.currentPresetName << proc.activeSnap << (int) (proc.currentBpm.load() * 10.0f) << (int) proc.tunerOn.load();
    for (int s = 0; s < oc::kNumSlots; ++s) sig << proc.getSlotType (s) << (proc.param (s, "byp")->getValue() < 0.5f ? 'a' : 'b');
    if (sig != shownSig) { shownSig = sig; repaint(); }
}

void StageView::paint (Graphics& g)
{
    g.fillAll (ocui::bg0);
    auto tile = [&] (Rectangle<int> r, bool on, Colour onCol)
    {
        g.setColour (on ? onCol : ocui::card); g.fillRoundedRectangle (r.toFloat(), 10.0f);
        g.setColour (on ? onCol.brighter (0.3f) : ocui::track); g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 10.0f, 1.5f);
    };
    // top bar
    tile (exitR, false, {});
    g.setColour (ocui::text); g.setFont (Font (16.0f, Font::bold));
    g.drawText (tr ("Exit stage view"), exitR, Justification::centred);
    g.setFont (Font (30.0f, Font::bold));
    const float bpm = proc.currentBpm.load();
    g.drawText (String (bpm, 1) + " BPM", tempoR, Justification::centredRight);
    tile (tapR, false, {});
    g.setFont (Font (18.0f, Font::bold)); g.setColour (ocui::text);
    g.drawText (tr ("Tap"), tapR, Justification::centred);
    if (! tunerBtnR.isEmpty())
    {
        tile (tunerBtnR, proc.tunerOn.load(), Colour (0xff35518a));
        g.setColour (ocui::text); g.drawText (tr ("Tuner"), tunerBtnR, Justification::centred);
    }
    // preset arrows
    for (auto [r, txt] : { std::pair<Rectangle<int>, const char*> { prevR, "<" }, { nextR, ">" } })
    {
        tile (r.reduced (0, 30), false, {});
        g.setColour (ocui::text); g.setFont (Font (90.0f, Font::bold));
        g.drawText (txt, r, Justification::centred);
    }
    // preset and snapshot names, as big as they fit
    g.setColour (ocui::text);
    g.setFont (Font (jmin (150.0f, nameR.getHeight() * 0.6f), Font::bold));
    g.drawFittedText (proc.currentPresetName, nameR, Justification::centredBottom, 2, 0.35f);
    g.setColour (kGood);
    g.setFont (Font (jmin (80.0f, snapNameR.getHeight() * 0.55f), Font::bold));
    {
        const auto nm = proc.getSnapshotName (proc.activeSnap);
        g.drawFittedText (nm == String (proc.activeSnap + 1) ? oc_i18n::trf ("Snapshot %1", { nm }) : nm, snapNameR.withTrimmedTop (6), Justification::centredTop, 1, 0.4f);
    }
    // tuner (app): note and cents, in place of nothing when off
    if (! tunerR.isEmpty() && proc.tunerOn.load())
    {
        g.setColour (ocui::bg0.withAlpha (0.92f)); g.fillRect (nameR.getUnion (snapNameR).getUnion (tunerR));
        const bool has = tuned.hz > 0.0f, inTune = has && std::abs (tuned.cents) < 3.0f;
        auto area = nameR.getUnion (snapNameR);
        g.setColour (has ? (inTune ? kGood : ocui::text) : ocui::textDim);
        g.setFont (Font (jmin (220.0f, area.getHeight() * 0.8f), Font::bold));
        g.drawText (has ? String (oc::YinTuner::noteName (tuned.midi)) : String ("--"), area, Justification::centred);
        auto sc = tunerR.reduced (tunerR.getWidth() / 8, 30).toFloat();
        g.setColour (ocui::track); g.fillRoundedRectangle (sc.withSizeKeepingCentre (sc.getWidth(), 8.0f), 4.0f);
        g.setColour (kGood); g.fillRect (sc.getCentreX() - 2.0f, sc.getY(), 4.0f, sc.getHeight());
        if (has)
        {
            const float x = sc.getX() + sc.getWidth() * (jlimit (-50.0f, 50.0f, needle) + 50.0f) / 100.0f;
            g.setColour (inTune ? kGood : kOff); g.fillRoundedRectangle (x - 7.0f, sc.getY() - 6.0f, 14.0f, sc.getHeight() + 12.0f, 6.0f);
        }
    }
    // snapshots
    for (int i = 0; i < 8; ++i)
    {
        const bool on = proc.activeSnap == i, used = proc.snapshotUsed (i);
        tile (snapTiles[i], on, kSnapOn);
        g.setColour (on ? Colours::white : (used ? ocui::text : ocui::textDim));
        g.setFont (Font (34.0f, Font::bold));
        auto t = snapTiles[i].reduced (8, 6);
        g.drawText (String (i + 1), proc.getSnapshotName (i) != String (i + 1) ? t.removeFromTop (40) : t, Justification::centred);
        g.setFont (Font (16.0f, Font::bold));
        if (proc.getSnapshotName (i) != String (i + 1)) g.drawFittedText (proc.getSnapshotName (i), t, Justification::centred, 2, 0.6f);
    }
    // effects: tap to switch on / off
    for (int s = 0; s < oc::kNumSlots; ++s)
    {
        const int type = proc.getSlotType (s);
        const bool empty = type == oc::FxNone, on = ! empty && proc.param (s, "byp")->getValue() < 0.5f;
        tile (slotTiles[s], on, Colour (0xff1f7a5a));
        g.setColour (empty ? ocui::textDim.withAlpha (0.5f) : (on ? Colours::white : ocui::textDim));
        g.setFont (Font (17.0f, Font::bold));
        g.drawFittedText (empty ? String ("-") : String (oc::getInfo ((oc::EffectType) type).shortName), slotTiles[s].reduced (8, 4), Justification::centred, 2, 0.6f);
    }
}

void StageView::mouseDown (const MouseEvent& e)
{
    const auto pt = e.getPosition();
    if (exitR.contains (pt)) { if (onClose) onClose(); return; }
    if (prevR.contains (pt) || nextR.contains (pt))
    {
        proc.stepPreset (prevR.contains (pt) ? -1 : 1);
        if (onPresetChanged) onPresetChanged();
        repaint(); return;
    }
    if (tapR.contains (pt)) { proc.tapTempo (Time::getMillisecondCounterHiRes()); repaint(); return; }
    if (tunerBtnR.contains (pt)) { proc.tunerOn = ! proc.tunerOn.load(); repaint(); return; }
    for (int i = 0; i < 8; ++i)
        if (snapTiles[i].contains (pt)) { proc.historyTick (true); proc.selectSnapshot (i); repaint(); return; }
    for (int s = 0; s < oc::kNumSlots; ++s)
        if (slotTiles[s].contains (pt) && proc.getSlotType (s) != oc::FxNone)
        {
            auto* b = proc.param (s, "byp");
            b->beginChangeGesture(); b->setValueNotifyingHost (b->getValue() < 0.5f ? 1.0f : 0.0f); b->endChangeGesture();
            proc.historyTick (true);
            repaint(); return;
        }
}

bool StageView::keyPressed (const KeyPress& k)
{
    if (k == KeyPress::escapeKey) { if (onClose) onClose(); return true; }
    if (k == KeyPress::leftKey || k == KeyPress::rightKey) { proc.stepPreset (k == KeyPress::leftKey ? -1 : 1); if (onPresetChanged) onPresetChanged(); repaint(); return true; }
    const auto c = k.getTextCharacter();
    if (c >= '1' && c <= '8') { proc.selectSnapshot (c - '1'); repaint(); return true; }
    return false;
}

// OmniChain - foot controller layout: what each switch and pedal does, learnt by pressing it; program changes; clock
#include "PluginEditor.h"

using namespace juce;
using oc_i18n::tr;
using oc_i18n::trf;

namespace
{
const int kSwitchCounts[] = { 2, 3, 4, 5, 6, 8, 10, 12 };
const Colour kAccent (0xff7c9cff), kGreen (0xff4fd1a0), kAmber (0xffffc94d);
}

MidiLayoutView::MidiLayoutView (OmniChainProcessor& p) : proc (p)
{
    for (auto* b : { (Component*) &closeBtn, (Component*) &addPc, (Component*) &clockBtn, (Component*) &switches, (Component*) &pedals, (Component*) &pcMode,
                     (Component*) &switchesL, (Component*) &pedalsL, (Component*) &pcModeL, (Component*) &lastL })
        addAndMakeVisible (*b);
    closeBtn.onClick = [this] { proc.midiMap.learnTarget.clear(); if (onClose) onClose(); };
    for (int n : kSwitchCounts) switches.addItem (String (n), n);
    for (int n = 0; n <= 2; ++n) pedals.addItem (String (n), n + 1);
    pcMode.addItem (tr ("Pick presets in list order"), 1);
    pcMode.addItem (tr ("Pick presets from my list"), 2);
    pcMode.addItem (tr ("Pick snapshots 1-8"), 3);
    pcMode.addItem (tr ("Ignore"), 4);
    switchesL.setText (tr ("Switches"), dontSendNotification);
    pedalsL.setText (tr ("Expression pedals"), dontSendNotification);
    pcModeL.setText (tr ("Program Change"), dontSendNotification);
    for (auto* l : { &switchesL, &pedalsL, &pcModeL, &lastL }) { l->setColour (Label::textColourId, ocui::textDim); l->setFont (Font (13.0f, Font::bold)); }
    lastL.setJustificationType (Justification::centredRight);
    switches.onChange = [this] { proc.midiMap.layoutSwitches = switches.getSelectedId(); proc.saveMidiMap(); resized(); repaint(); };
    pedals.onChange = [this] { proc.midiMap.layoutPedals = pedals.getSelectedId() - 1; proc.saveMidiMap(); resized(); repaint(); };
    pcMode.onChange = [this]
    {
        auto& m = proc.midiMap;
        const int id = pcMode.getSelectedId();
        m.programChangeSelectsPresets = id != 4;
        if (id != 4) m.pcMode = id - 1;
        proc.saveMidiMap();
        resized(); repaint();
    };
    pcMode.setTooltip ("What a Program Change from your controller does when it isn't mapped to something else. Bank Select (CC 0) picks banks of 128.");
    clockBtn.setTooltip ("Follow the tempo of MIDI clock from a drum machine, a sequencer or your controller; Start goes back to beat 1");
    clockBtn.setColour (ToggleButton::textColourId, ocui::text);
    clockBtn.onClick = [this] { proc.midiMap.followClock = clockBtn.getToggleState(); proc.saveMidiMap(); };
    addPc.setTooltip ("Add a program change for a preset");
    addPc.onClick = [this]
    {
        auto& m = proc.midiMap;
        int k = 0; while (m.pcList.count (k) > 0 && k < 16383) ++k;
        m.pcList[k] = proc.currentPresetName;
        proc.saveMidiMap();
        rebuildPcRows();
    };
    pcView.setViewedComponent (&pcList, false);
    pcView.setScrollBarsShown (true, false);
    addAndMakeVisible (pcView);
}

int MidiLayoutView::numControls() const { return proc.midiMap.layoutSwitches + proc.midiMap.layoutPedals; }

String MidiLayoutView::targetOf (int c) const
{
    const auto& t = proc.midiMap.layoutTargets;
    return isPositiveAndBelow (c, t.size()) ? t[c] : String();
}

void MidiLayoutView::assign (int c, const String& target)
{
    auto& t = proc.midiMap.layoutTargets;
    while (t.size() <= c) t.add ({});
    t.set (c, target);
    proc.saveMidiMap();
    if (target.isNotEmpty()) proc.startMidiLearn (target);
    repaint();
}

void MidiLayoutView::refresh()
{
    const auto& m = proc.midiMap;
    switches.setSelectedId (m.layoutSwitches, dontSendNotification);
    if (switches.getSelectedId() == 0) switches.setText (String (m.layoutSwitches), dontSendNotification);
    pedals.setSelectedId (m.layoutPedals + 1, dontSendNotification);
    pcMode.setSelectedId (m.programChangeSelectsPresets ? m.pcMode + 1 : 4, dontSendNotification);
    clockBtn.setToggleState (m.followClock, dontSendNotification);
    rebuildPcRows();
    resized();
    repaint();
}

void MidiLayoutView::rebuildPcRows()
{
    pcRows.clear();
    StringArray names;
    for (const auto& f : getFactoryPresets()) names.add (f.name);
    auto user = OmniChainProcessor::getUserPresetFolder().findChildFiles (File::findFiles, false, "*.ocpreset");
    user.sort();
    for (auto& f : user) names.add (f.getFileNameWithoutExtension());
    for (auto& [key, name] : proc.midiMap.pcList)
    {
        auto* r = pcRows.add (new PcRow());
        r->key = key;
        for (int b = 0; b < 128; ++b) r->bank.addItem (trf ("Bank %1", { String (b) }), b + 1);
        for (int p = 0; p < 128; ++p) r->pc.addItem ("PC " + String (p + 1), p + 1);
        r->preset.addItemList (names, 1);
        r->bank.setSelectedId (key / 128 + 1, dontSendNotification);
        r->pc.setSelectedId (key % 128 + 1, dontSendNotification);
        r->preset.setText (name, dontSendNotification);
        for (auto* c : { (Component*) &r->bank, (Component*) &r->pc, (Component*) &r->preset, (Component*) &r->remove }) r->addAndMakeVisible (*c);
        auto changed = [this, r]
        {
            auto& m = proc.midiMap;
            const int nk = (r->bank.getSelectedId() - 1) * 128 + (r->pc.getSelectedId() - 1);
            const String nm = r->preset.getText();
            m.pcList.erase (r->key);
            m.pcList[jlimit (0, 16383, nk)] = nm;
            r->key = nk;
            proc.saveMidiMap();
        };
        r->bank.onChange = changed; r->pc.onChange = changed; r->preset.onChange = changed;
        const int key2 = key;
        r->remove.onClick = [this, key2] { proc.midiMap.pcList.erase (key2); proc.saveMidiMap(); MessageManager::callAsync ([sp = SafePointer<MidiLayoutView> (this)] { if (sp != nullptr) sp->rebuildPcRows(); }); };
        pcList.addAndMakeVisible (r);
    }
    resized();
}

void MidiLayoutView::resized()
{
    auto r = getLocalBounds().reduced (14, 8);
    header = r.removeFromTop (34);
    {
        auto h = header;
        closeBtn.setBounds (h.removeFromRight (70).reduced (0, 4));
        h.removeFromRight (14);
        lastL.setBounds (h.removeFromRight (360));
    }
    r.removeFromTop (8);
    auto row = r.removeFromTop (30);
    switchesL.setBounds (row.removeFromLeft (70)); switches.setBounds (row.removeFromLeft (70).reduced (0, 2)); row.removeFromLeft (20);
    pedalsL.setBounds (row.removeFromLeft (124)); pedals.setBounds (row.removeFromLeft (60).reduced (0, 2)); row.removeFromLeft (20);
    pcModeL.setBounds (row.removeFromLeft (110)); pcMode.setBounds (row.removeFromLeft (230).reduced (0, 2)); row.removeFromLeft (20);
    clockBtn.setBounds (row.removeFromLeft (200));
    r.removeFromTop (10);
    const bool list = proc.midiMap.programChangeSelectsPresets && proc.midiMap.pcMode == MidiMap::PcMyList;
    pcR = list ? r.removeFromRight (420) : Rectangle<int>();
    if (list) r.removeFromRight (12);
    boardR = r;
    pcView.setVisible (list); addPc.setVisible (list);
    if (list)
    {
        auto p = pcR.reduced (12, 10);
        auto top = p.removeFromTop (26);
        addPc.setBounds (top.removeFromRight (60));
        p.removeFromTop (6);
        pcView.setBounds (p);
        pcList.setSize (p.getWidth() - 12, jmax (p.getHeight(), pcRows.size() * 32));
        for (int i = 0; i < pcRows.size(); ++i)
        {
            auto* pr = pcRows[i];
            pr->setBounds (0, i * 32, pcList.getWidth(), 28);
            auto b = pr->getLocalBounds();
            pr->remove.setBounds (b.removeFromRight (28)); b.removeFromRight (4);
            pr->bank.setBounds (b.removeFromLeft (90)); b.removeFromLeft (4);
            pr->pc.setBounds (b.removeFromLeft (80)); b.removeFromLeft (4);
            pr->preset.setBounds (b);
        }
    }
    // the board: switches in one row (two rows above 6), pedals on the right
    controlR.clear();
    const int ns = proc.midiMap.layoutSwitches, np = proc.midiMap.layoutPedals;
    auto b = boardR.reduced (24, 40);
    b = b.withSizeKeepingCentre (b.getWidth(), jmin (b.getHeight(), (ns > 6 ? 2 : 1) * 160 + 60));
    auto pedalArea = np > 0 ? b.removeFromRight (np * 120) : Rectangle<int>();
    if (np > 0) b.removeFromRight (20);
    const int rows = ns > 6 ? 2 : 1, perRow = (ns + rows - 1) / rows;
    const int cw = b.getWidth() / jmax (1, perRow), ch = b.getHeight() / rows;
    for (int i = 0; i < ns; ++i)
    {
        const int rr = rows == 2 ? (i < perRow ? 1 : 0) : 0;      // like a real board: first switches on the bottom row
        const int cc = rows == 2 && i >= perRow ? i - perRow : i;
        controlR.push_back (Rectangle<int> (b.getX() + cc * cw, b.getY() + rr * ch, cw, ch).reduced (8));
    }
    for (int i = 0; i < np; ++i) controlR.push_back (Rectangle<int> (pedalArea.getX() + i * 120, pedalArea.getY(), 110, pedalArea.getHeight()).reduced (4, 10));
}

void MidiLayoutView::timerCallback()
{
    const auto& m = proc.midiMap;
    String sig; sig << m.lastReceived << m.learnTarget << (Time::getMillisecondCounterHiRes() - m.lastHitMs < 400.0 ? m.lastHitTarget : String()) << m.bindings.size();
    if (sig != shownSig)
    {
        shownSig = sig;
        lastL.setText (trf ("Last MIDI: %1", { m.lastReceived.isEmpty() ? tr ("nothing yet") : m.lastReceived }), dontSendNotification);
        repaint();
    }
}

void MidiLayoutView::paint (Graphics& g)
{
    g.fillAll (ocui::bg0);
    g.setColour (ocui::text); g.setFont (Font (22.0f, Font::bold));
    g.drawText (tr ("Foot controller"), header, Justification::centredLeft);
    g.setColour (ocui::card); g.fillRoundedRectangle (boardR.toFloat(), 10.0f);
    g.setColour (ocui::textDim); g.setFont (Font (13.0f));
    g.drawText (tr ("Click a switch or pedal, pick what it does, then press it on your controller."), boardR.reduced (16, 10).removeFromTop (20), Justification::centredLeft);
    if (! pcR.isEmpty())
    {
        g.setColour (ocui::card); g.fillRoundedRectangle (pcR.toFloat(), 10.0f);
        g.setColour (ocui::textDim); g.setFont (Font (14.0f, Font::bold));
        g.drawText (tr ("My program change list"), pcR.reduced (12, 10).removeFromTop (26), Justification::centredLeft);
    }
    const auto& m = proc.midiMap;
    const bool hitRecent = Time::getMillisecondCounterHiRes() - m.lastHitMs < 400.0;
    for (int c = 0; c < (int) controlR.size(); ++c)
    {
        const auto r = controlR[(size_t) c];
        const bool pedal = c >= m.layoutSwitches;
        const String t = targetOf (c);
        const int bi = t.isEmpty() ? -1 : m.indexForTarget (t);
        const bool learning = t.isNotEmpty() && m.learnTarget == t, hit = hitRecent && t.isNotEmpty() && m.lastHitTarget == t;
        // the switch / pedal
        Rectangle<float> body;
        if (pedal)
        {
            body = r.toFloat().withTrimmedBottom (56.0f);
            g.setColour (hit ? kGreen.withAlpha (0.5f) : ocui::knobBody); g.fillRoundedRectangle (body, 10.0f);
            g.setColour (ocui::track);
            for (float y = body.getY() + 14; y < body.getBottom() - 10; y += 9) g.drawHorizontalLine ((int) y, body.getX() + 14, body.getRight() - 14);
        }
        else
        {
            const float d = jmin ((float) r.getWidth() * 0.55f, (float) r.getHeight() - 70.0f, 84.0f);
            body = Rectangle<float> (d, d).withCentre ({ (float) r.getCentreX(), (float) r.getY() + d * 0.5f + 8.0f });
            g.setColour (ocui::track); g.fillEllipse (body.expanded (6.0f));
            g.setColour (hit ? kGreen : ocui::knobBody.brighter (0.15f)); g.fillEllipse (body);
            g.setColour (ocui::bg0.withAlpha (0.5f)); g.drawEllipse (body.reduced (8.0f), 2.0f);
        }
        if (learning) { g.setColour (kAmber); g.drawRoundedRectangle (r.toFloat().reduced (1.0f), 8.0f, 2.0f); }
        auto label = Rectangle<int> (r.getX(), (int) body.getBottom() + 8, r.getWidth(), r.getBottom() - (int) body.getBottom() - 8);
        g.setColour (t.isEmpty() ? ocui::textDim : ocui::text); g.setFont (Font (13.0f, Font::bold));
        g.drawFittedText (t.isEmpty() ? (pedal ? trf ("Pedal %1", { String (c - m.layoutSwitches + 1) }) : trf ("Switch %1", { String (c + 1) }))
                                      : tr (proc.describeMidiTarget (t)),
                          label.removeFromTop (34), Justification::centredTop, 2, 0.7f);
        g.setFont (Font (12.0f));
        g.setColour (learning ? kAmber : (bi >= 0 ? kAccent : ocui::textDim));
        g.drawFittedText (learning ? tr ("Press it now...") : bi >= 0 ? MidiMap::describeSource (m.bindings.getReference (bi)) : (t.isEmpty() ? tr ("Click to set") : tr ("Not learnt yet")),
                          label, Justification::centredTop, 1, 0.7f);
    }
}

void MidiLayoutView::mouseUp (const MouseEvent& e)
{
    for (int c = 0; c < (int) controlR.size(); ++c)
        if (controlR[(size_t) c].contains (e.getPosition())) { showSwitchMenu (c); return; }
}

void MidiLayoutView::showSwitchMenu (int c)
{
    const bool pedal = c >= proc.midiMap.layoutSwitches;
    auto targets = std::make_shared<StringArray>();
    PopupMenu m;
    auto add = [&] (PopupMenu& menu, const String& target, const String& text) { targets->add (target); menu.addItem (targets->size(), text, true, targetOf (c) == target); };
    if (pedal)
    {
        add (m, "g.in", tr ("Input level")); add (m, "g.out", tr ("Output level")); add (m, "g.mix", tr ("Global mix"));
        for (int s = 0; s < oc::kNumSlots; ++s)
        {
            const int type = proc.getSlotType (s);
            if (type == oc::FxNone) continue;
            const auto& info = oc::getInfo (type);
            PopupMenu sub;
            for (int k = 0; k < oc::kParamsPerSlot; ++k) if (info.params[k].name != nullptr) add (sub, "s" + String (s + 1) + ".p" + String (k + 1), info.params[k].name);
            add (sub, "s" + String (s + 1) + ".mix", "Mix");
            m.addSubMenu (trf ("Slot %1", { String (s + 1) }) + ": " + info.name, sub);
        }
    }
    else
    {
        PopupMenu pr, sn, fx, app;
        add (pr, "preset.next", tr ("Next preset")); add (pr, "preset.prev", tr ("Previous preset"));
        m.addSubMenu (tr ("Presets"), pr);
        add (sn, "snapshot.next", tr ("Next snapshot")); add (sn, "snapshot.prev", tr ("Previous snapshot"));
        for (int i = 0; i < 8; ++i) add (sn, "snapshot." + String (i + 1), trf ("Snapshot %1", { String (i + 1) }));
        m.addSubMenu (tr ("Snapshots"), sn);
        for (int s = 0; s < oc::kNumSlots; ++s)
        {
            const int type = proc.getSlotType (s);
            if (type == oc::FxNone) continue;
            const String sl = "s" + String (s + 1);
            const String name = trf ("Slot %1", { String (s + 1) }) + ": " + oc::getInfo (type).name;
            if (type == oc::FxDelay || type == oc::FxLooper || type == oc::FxToneMatch)
            {
                PopupMenu sub;
                add (sub, sl + ".byp", tr ("On / off"));
                if (type == oc::FxDelay) { add (sub, sl + ".tap", tr ("Tap tempo")); add (sub, sl + ".twist", tr ("Twist (hold)")); }
                if (type == oc::FxLooper)
                    for (auto a : { "main", "play", "stop", "undo", "redo", "clear", "next", "prev", "x2", "half", "reverse", "playall", "stopall" })
                        add (sub, sl + ".loop." + a, tr (OmniChainProcessor::describeLooperAction (a)));
                if (type == oc::FxToneMatch) add (sub, sl + ".match.learn", tr ("Learn my tone / finish"));
                fx.addSubMenu (name, sub);
            }
            else add (fx, sl + ".byp", name + "  " + tr ("on / off"));
        }
        m.addSubMenu (tr ("Effects"), fx);
        add (app, "tempo.tap", tr ("Tap tempo"));
        if (proc.isStandalone())
        {
            add (app, "tuner", tr ("Tuner on / off")); add (app, "metronome", tr ("Metronome on / off")); add (app, "record", tr ("Record / stop recording"));
            add (app, "drums", tr ("Drums on / off")); add (app, "backing", tr ("Backing track play / pause"));
        }
        m.addSubMenu (tr ("Tempo and app"), app);
    }
    m.addSeparator();
    const String cur = targetOf (c);
    m.addItem (9001, tr ("Learn it again"), cur.isNotEmpty());
    m.addItem (9002, tr ("Clear"), cur.isNotEmpty());
    SafePointer<MidiLayoutView> safe (this);
    m.showMenuAsync (PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (controlR[(size_t) c])), [safe, c, targets, cur] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r == 9001) { safe->proc.startMidiLearn (cur); safe->repaint(); return; }
        if (r == 9002) { safe->proc.forgetMidi (cur); safe->assign (c, {}); return; }
        if (isPositiveAndBelow (r - 1, targets->size())) safe->assign (c, (*targets)[r - 1]);
    });
}

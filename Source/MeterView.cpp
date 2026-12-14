// OmniChain - Meters view: spectrum analyser, loudness against a target, input level guide, CPU per slot
#include "PluginEditor.h"

using namespace juce;
using oc_i18n::tr;
using oc_i18n::trf;

namespace
{
constexpr float kLo = 20.0f, kHi = 20000.0f, kTop = 0.0f, kBottom = -96.0f;
const Colour kBlue (0xff7c9cff), kGreen (0xff4fd1a0), kAmber (0xffffc94d), kRed (0xffff5a5a);
struct Target { float lufs; const char* name; };
const Target kTargets[] = { { -14.0f, "-14 LUFS: Spotify, YouTube, Tidal" }, { -16.0f, "-16 LUFS: Apple Music, podcasts" },
                            { -23.0f, "-23 LUFS: broadcast (EBU R128)" }, { -9.0f, "-9 LUFS: loud master" } };
String lu (float v) { return v <= -99.0f ? String ("--") : String (v, 1); }
}

MeterView::MeterView (OmniChainProcessor& p) : proc (p)
{
    for (auto* b : { &closeBtn, &resetBtn, &clipReset, &holdBtn }) addAndMakeVisible (*b);
    for (auto* b : { &resetBtn, &clipReset, &holdBtn }) b->getProperties().set ("small", true);
    closeBtn.onClick = [this] { if (onClose) onClose(); };
    resetBtn.setTooltip ("Start a new integrated loudness measurement (play the whole song after this)");
    resetBtn.onClick = [this] { proc.resetLoudness(); };
    clipReset.onClick = [this] { proc.engine.resetInputClips(); repaint(); };
    holdBtn.setClickingTogglesState (true);
    holdBtn.setToggleState (true, dontSendNotification);
    holdBtn.setColour (TextButton::buttonOnColourId, Colour (0xff35518a));
    holdBtn.setTooltip ("Keep a line at the highest level each frequency has reached");
    holdBtn.onClick = [this] { std::fill (held.begin(), held.end(), -120.0f); };
    int id = 1;
    for (const auto& t : kTargets) target.addItem (t.name, id++);
    const int saved = OmniChainProcessor::getGlobalSetting ("lufsTarget").getIntValue();
    target.setSelectedItemIndex (jlimit (0, (int) std::size (kTargets) - 1, saved), dontSendNotification);
    target.onChange = [this] { OmniChainProcessor::setGlobalSetting ("lufsTarget", String (target.getSelectedItemIndex())); repaint(); };
    target.setTooltip ("The loudness your music should end up at, where it will be played");
    addAndMakeVisible (target);
}

void MeterView::visibilityChanged()
{
    if (! isVisible()) { stopTimer(); return; }
    proc.engine.takeMeterInPeak();                 // start from now, not from whatever came in while closed
    inPk = inHold = 0.0f;
    std::fill (held.begin(), held.end(), -120.0f);
    startTimerHz (30);
}

void MeterView::resized()
{
    auto r = getLocalBounds().reduced (14, 8);
    header = r.removeFromTop (34);
    {
        auto h = header;
        closeBtn.setBounds (h.removeFromRight (70).reduced (0, 4));
    }
    r.removeFromTop (8);
    auto bottom = r.removeFromBottom (230);
    r.removeFromBottom (12);
    loudR = r.removeFromRight (380);
    r.removeFromRight (12);
    specR = r;
    holdBtn.setBounds (specR.getRight() - 96, specR.getY() + 8, 84, 22);
    {
        auto l = loudR.reduced (14, 10);
        auto top = l.removeFromTop (24);
        resetBtn.setBounds (top.removeFromRight (70).reduced (0, 1));
        auto t = l.removeFromBottom (30);
        target.setBounds (t.withTrimmedLeft (64).reduced (0, 3));
    }
    inR = bottom.removeFromLeft (bottom.getWidth() / 2 - 6);
    bottom.removeFromLeft (12);
    cpuR = bottom;
    clipReset.setBounds (inR.getRight() - 104, inR.getY() + 9, 92, 22);
}

void MeterView::timerCallback()
{
    const int n = (int) scopeBuf.size();
    proc.copyScope (scopeBuf.data(), n);
    oc::meter::spectrum (scopeBuf.data(), n, proc.getSampleRate() > 0 ? proc.getSampleRate() : 48000.0, kLo, kHi, fresh.data(), kPoints);
    const bool hold = holdBtn.getToggleState();
    for (int i = 0; i < kPoints; ++i)
    {
        // falls about 30 dB a second; a slight +3 dB/octave tilt so a full mix reads flat-ish (as on most analysers)
        const float f = kLo * std::pow (kHi / kLo, (i + 0.5f) / kPoints);
        const float v = fresh[(size_t) i] + 3.0f * std::log2 (f / 1000.0f);
        shown[(size_t) i] = jmax (v, shown[(size_t) i] - 1.0f);
        held[(size_t) i] = hold ? jmax (held[(size_t) i], shown[(size_t) i]) : -120.0f;
    }
    const float pk = proc.engine.takeMeterInPeak();
    inPk = jmax (pk, inPk * 0.85f);
    const double now = Time::getMillisecondCounterHiRes();
    if (pk >= inHold || now - inHoldAt > 2000.0) { inHold = pk; inHoldAt = now; }
    repaint();
}

void MeterView::paint (Graphics& g)
{
    g.fillAll (ocui::bg0);
    g.setColour (ocui::text);
    g.setFont (Font (22.0f, Font::bold));
    g.drawText (tr ("Meters"), header, Justification::centredLeft);
    for (auto box : { specR, loudR, inR, cpuR }) { g.setColour (ocui::card); g.fillRoundedRectangle (box.toFloat(), 8.0f); }

    // ---- spectrum
    {
        auto a = specR.reduced (44, 34).withTrimmedTop (4).withTrimmedRight (-30).toFloat();
        g.setColour (ocui::textDim); g.setFont (Font (14.0f, Font::bold));
        g.drawText (tr ("Spectrum (output)"), specR.reduced (14, 8).removeFromTop (22), Justification::centredLeft);
        auto xOf = [&] (float f) { return a.getX() + a.getWidth() * std::log (f / kLo) / std::log (kHi / kLo); };
        auto yOf = [&] (float db) { return a.getY() + a.getHeight() * (kTop - jlimit (kBottom, kTop, db)) / (kTop - kBottom); };
        g.setFont (Font (11.0f));
        for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
        {
            const float x = xOf (f);
            g.setColour (ocui::textDim.withAlpha (0.15f)); g.drawVerticalLine ((int) x, a.getY(), a.getBottom());
            g.setColour (ocui::textDim);
            g.drawText (f >= 1000.0f ? String ((int) (f / 1000)) + "k" : String ((int) f), (int) x - 20, (int) a.getBottom() + 4, 40, 14, Justification::centred);
        }
        for (float db = 0.0f; db >= kBottom; db -= 12.0f)
        {
            const float y = yOf (db);
            g.setColour (ocui::textDim.withAlpha (0.15f)); g.drawHorizontalLine ((int) y, a.getX(), a.getRight());
            g.setColour (ocui::textDim);
            g.drawText (String ((int) db), (int) a.getX() - 40, (int) y - 7, 34, 14, Justification::centredRight);
        }
        Path fill, line, peak;
        for (int i = 0; i < kPoints; ++i)
        {
            const float x = a.getX() + a.getWidth() * (i + 0.5f) / kPoints, y = yOf (shown[(size_t) i]);
            if (i == 0) { fill.startNewSubPath (x, a.getBottom()); line.startNewSubPath (x, y); peak.startNewSubPath (x, yOf (held[(size_t) i])); }
            fill.lineTo (x, y);
            if (i > 0) { line.lineTo (x, y); peak.lineTo (x, yOf (held[(size_t) i])); }
        }
        fill.lineTo (a.getRight(), a.getBottom()); fill.closeSubPath();
        g.saveState();
        g.reduceClipRegion (a.toNearestInt());
        g.setGradientFill (ColourGradient (kBlue.withAlpha (0.45f), 0, a.getY(), kBlue.withAlpha (0.05f), 0, a.getBottom(), false));
        g.fillPath (fill);
        g.setColour (kBlue); g.strokePath (line, PathStrokeType (1.5f));
        if (holdBtn.getToggleState()) { g.setColour (kAmber.withAlpha (0.7f)); g.strokePath (peak, PathStrokeType (1.0f)); }
        g.restoreState();
    }

    // ---- loudness
    {
        auto l = loudR.reduced (14, 10);
        g.setColour (ocui::textDim); g.setFont (Font (14.0f, Font::bold));
        g.drawText (tr ("Loudness (output)"), l.removeFromTop (24), Justification::centredLeft);
        const float s = proc.lufsS.load(), m = proc.lufsM.load(), in = proc.lufsI.load(), tp = proc.truePeak.load(), mx = proc.lufsMax.load();
        const float tgt = kTargets[jlimit (0, (int) std::size (kTargets) - 1, target.getSelectedItemIndex())].lufs;
        l.removeFromTop (6);
        auto big = l.removeFromTop (92);
        auto bigL = big.removeFromLeft (big.getWidth() / 2), bigR = big;
        auto bigNum = [&] (Rectangle<int> r, const String& label, float v, bool main)
        {
            g.setColour (ocui::textDim); g.setFont (Font (12.0f, Font::bold));
            g.drawText (label, r.removeFromTop (18), Justification::centredLeft);
            g.setColour (main ? ocui::text : ocui::text.withAlpha (0.85f)); g.setFont (Font (main ? 44.0f : 36.0f, Font::bold));
            g.drawText (lu (v), r.removeFromTop (50), Justification::centredLeft);
            g.setColour (ocui::textDim); g.setFont (Font (12.0f));
            g.drawText ("LUFS", r, Justification::topLeft);
        };
        bigNum (bigL, tr ("Integrated"), in, true);
        bigNum (bigR, tr ("Short-term (3 s)"), s, false);
        auto row = [&] (const String& label, const String& value, Colour c)
        {
            auto r = l.removeFromTop (24);
            g.setColour (ocui::textDim); g.setFont (Font (13.0f, Font::bold));
            g.drawText (label, r.removeFromLeft (190), Justification::centredLeft);
            g.setColour (c); g.setFont (Font (15.0f, Font::bold));
            g.drawText (value, r, Justification::centredLeft);
        };
        l.removeFromTop (8);
        row (tr ("Momentary (0.4 s)"), lu (m) + " LUFS", ocui::text);
        row (tr ("Loudest moment"), lu (mx) + " LUFS", ocui::text);
        row (tr ("True peak (highest)"), lu (tp) + " dBTP", tp > -1.0f ? kRed : ocui::text);
        l.removeFromTop (8);
        // against the target
        {
            auto r = l.removeFromTop (44);
            String txt; Colour c = ocui::textDim;
            if (in <= -99.0f) txt = tr ("Play the whole song to measure its loudness.");
            else
            {
                const float d = in - tgt;
                if (std::abs (d) < 1.0f) { txt = tr ("On target."); c = kGreen; }
                else if (d > 0) { txt = trf ("%1 LU louder than the target: streaming services will turn it down.", { String (d, 1) }); c = kAmber; }
                else { txt = trf ("%1 LU quieter than the target.", { String (-d, 1) }); c = kAmber; }
                if (tp > -1.0f) { txt << "  " << tr ("Peaks above -1 dBTP may distort after encoding."); c = kRed; }
            }
            g.setColour (c); g.setFont (Font (13.0f));
            g.drawFittedText (txt, r, Justification::topLeft, 3);
        }
        g.setColour (ocui::textDim); g.setFont (Font (13.0f, Font::bold));
        g.drawText (tr ("Target"), loudR.reduced (14, 10).removeFromBottom (30).removeFromLeft (60), Justification::centredLeft);
    }

    // ---- input level guide
    {
        auto r = inR.reduced (14, 10);
        g.setColour (ocui::textDim); g.setFont (Font (14.0f, Font::bold));
        g.drawText (tr ("Input level (into the chain)"), r.removeFromTop (24), Justification::centredLeft);
        r.removeFromTop (14);
        auto bar = r.removeFromTop (26).toFloat();
        auto xOf = [&] (float db) { return bar.getX() + bar.getWidth() * (jlimit (-60.0f, 0.0f, db) + 60.0f) / 60.0f; };
        g.setColour (ocui::track); g.fillRoundedRectangle (bar, 4.0f);
        // the zones: too low, good, hot
        g.setColour (kGreen.withAlpha (0.16f)); g.fillRect (Rectangle<float>::leftTopRightBottom (xOf (-24.0f), bar.getY(), xOf (-3.0f), bar.getBottom()));
        g.setColour (kAmber.withAlpha (0.16f)); g.fillRect (Rectangle<float>::leftTopRightBottom (xOf (-3.0f), bar.getY(), xOf (0.0f), bar.getBottom()));
        const float db = Decibels::gainToDecibels (inPk, -100.0f), hdb = Decibels::gainToDecibels (inHold, -100.0f);
        const Colour lc = db > -0.5f ? kRed : db > -3.0f ? kAmber : db > -24.0f ? kGreen : kBlue;
        g.setColour (lc); g.fillRoundedRectangle (bar.withRight (xOf (db)).reduced (0, 6), 3.0f);
        if (hdb > -60.0f) { g.setColour (ocui::text); g.fillRect (xOf (hdb) - 1.0f, bar.getY() + 2, 2.0f, bar.getHeight() - 4); }
        g.setFont (Font (11.0f)); g.setColour (ocui::textDim);
        for (float d : { -60.0f, -48.0f, -36.0f, -24.0f, -12.0f, -6.0f, -3.0f, 0.0f })
            g.drawText (String ((int) d), (int) xOf (d) - 15, (int) bar.getBottom() + 3, 30, 14, Justification::centred);
        r.removeFromTop (22);
        g.setFont (Font (15.0f, Font::bold)); g.setColour (ocui::text);
        g.drawText (trf ("Peak %1 dBFS", { hdb <= -99.0f ? String ("--") : String (hdb, 1) }), r.removeFromTop (24), Justification::centredLeft);
        const int clips = proc.engine.getInputClips();
        String adv; Colour c = ocui::textDim;
        if (clips > 0) { adv = trf ("Clipping (%1 times): turn your interface's gain down until this stays at 0.", { String (clips) }); c = kRed; }
        else if (hdb < -60.0f) adv = tr ("No signal. Turn Input on in the app and check your interface's gain and cable.");
        else if (hdb < -24.0f) { adv = tr ("Low: turn your interface's gain up. Aim for peaks between -12 and -6 dBFS when you play hard."); c = kAmber; }
        else if (hdb > -3.0f) { adv = tr ("Hot: close to clipping. Turn your interface's gain down a little."); c = kAmber; }
        else { adv = tr ("Good level. Amps and NAM captures respond most like the real thing with peaks around -12 to -6 dBFS."); c = kGreen; }
        g.setColour (c); g.setFont (Font (13.0f));
        g.drawFittedText (adv, r.removeFromTop (56), Justification::topLeft, 3);
        g.setColour (ocui::textDim); g.setFont (Font (12.0f));
        g.drawFittedText (tr ("Measured after the Input knob, so it shows what the first effect gets."), r, Justification::topLeft, 2);
    }

    // ---- CPU per slot
    {
        auto r = cpuR.reduced (14, 10);
        const float total = proc.getCpuLoad();
        g.setColour (ocui::textDim); g.setFont (Font (14.0f, Font::bold));
        auto h = r.removeFromTop (24);
        g.drawText (tr ("CPU per slot"), h, Justification::centredLeft);
        g.drawText (trf ("OmniChain total: %1", { String (total * 100.0f, 1) + " %" }), h, Justification::centredRight);
        r.removeFromTop (6);
        const int rowH = r.getHeight() / oc::kNumSlots;
        float maxLoad = 0.0f;
        for (int s = 0; s < oc::kNumSlots; ++s) maxLoad = jmax (maxLoad, proc.engine.getSlotCpu (s));
        const float scale = jmax (0.05f, maxLoad * 1.25f);
        for (int s = 0; s < oc::kNumSlots; ++s)
        {
            auto row = r.removeFromTop (rowH);
            const int type = proc.getSlotType (s);
            const float v = proc.engine.getSlotCpu (s);
            g.setColour (ocui::textDim); g.setFont (Font (12.0f, Font::bold));
            g.drawText (String (s + 1) + "  " + (type == oc::FxNone ? String ("-") : String (oc::getInfo ((oc::EffectType) type).name)),
                        row.removeFromLeft (170), Justification::centredLeft);
            g.drawText (type == oc::FxNone ? String() : String (v * 100.0f, 2) + " %", row.removeFromRight (70), Justification::centredRight);
            auto b = row.reduced (6, jmax (2, rowH / 2 - 5)).toFloat();
            g.setColour (ocui::track); g.fillRoundedRectangle (b, 3.0f);
            g.setColour (v > 0.2f ? kRed : v > 0.08f ? kAmber : kBlue);
            g.fillRoundedRectangle (b.withWidth (jmax (v > 0 ? 2.0f : 0.0f, b.getWidth() * jmin (1.0f, v / scale))), 3.0f);
        }
    }
}

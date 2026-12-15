// OmniChain - Practice view (app): drum machine and a backing-track player with slow-down, key change and A-B loop
#include "PluginEditor.h"

using namespace juce;
using oc_i18n::tr;

namespace
{
String clock (double secs)
{
    const int t10 = roundToInt (jmax (0.0, secs) * 10.0);
    return String (t10 / 600) + ":" + String ((t10 / 10) % 60).paddedLeft ('0', 2) + "." + String (t10 % 10);
}
const Colour kBlue (0xff7c9cff), kLoop (0xff4fd1a0);
}

PracticeView::PracticeView (OmniChainProcessor& p) : proc (p)
{
    enableMidiLearn (proc, drumsBtn.onRightClick, "drums");
    enableMidiLearn (proc, playBtn.onRightClick, "backing");
    for (auto* b : { (TextButton*) &drumsBtn, (TextButton*) &playBtn, &fillsBtn, &loopBtn })
    {
        b->setClickingTogglesState (true);
        b->setColour (TextButton::buttonOnColourId, Colour (0xff35518a));
    }
    for (auto* b : { (Button*) &drumsBtn, (Button*) &playBtn, (Button*) &fillsBtn, (Button*) &openBtn, (Button*) &startBtn, (Button*) &setA,
                     (Button*) &setB, (Button*) &loopBtn, (Button*) &clearAB, (Button*) &closeBtn })
        addAndMakeVisible (*b);
    for (auto* b : { &startBtn, &setA, &setB, &loopBtn, &clearAB, &fillsBtn }) b->getProperties().set ("small", true);

    drumsBtn.setTooltip ("Drums on / off. They follow the app's tempo and start on the next bar. Right-click to assign a MIDI footswitch.");
    drumsBtn.onClick = [this] { proc.drumsOn = drumsBtn.getToggleState(); };
    fillsBtn.setTooltip ("A drum fill at the end of every 4th bar");
    fillsBtn.onClick = [this] { proc.drumFills = fillsBtn.getToggleState(); };
    style.addItemList (OmniChainProcessor::drumStyleNames(), 1);
    style.onChange = [this] { proc.drumStyle = jmax (0, style.getSelectedItemIndex()); };
    style.setTooltip ("Drum style");
    addAndMakeVisible (style);
    timeSig.addItemList (OmniChainProcessor::timeSigNames(), 1);
    timeSig.onChange = [this] { proc.setTimeSig (timeSig.getSelectedItemIndex()); };
    timeSig.setTooltip ("Time signature: the drums, the metronome and the looper's bars follow it");
    addAndMakeVisible (timeSig);

    auto setup = [this] (Slider& s, Label& l, const char* name, double lo, double hi, double step, const char* tip)
    {
        s.setSliderStyle (Slider::LinearHorizontal);
        s.setTextBoxStyle (Slider::TextBoxRight, false, 70, 20);
        s.setRange (lo, hi, step);
        s.setColour (Slider::trackColourId, kBlue);
        s.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
        s.setTooltip (tip);
        l.setText (tr (name), dontSendNotification);
        l.setColour (Label::textColourId, ocui::textDim);
        l.setFont (Font (13.0f, Font::bold));
        addAndMakeVisible (s); addAndMakeVisible (l);
    };
    setup (tempo, tempoL, "Tempo", 30.0, 300.0, 0.5, "The app's tempo: drums, metronome, synced delays and the looper all follow it");
    tempo.setTextValueSuffix (" BPM");
    tempo.setDoubleClickReturnValue (true, 120.0);
    tempo.onValueChange = [this] { proc.hostlessBpm = (float) tempo.getValue(); };
    setup (drumVol, drumVolL, "Volume", 0.0, 1.0, 0.01, "Drum volume");
    drumVol.textFromValueFunction = [] (double v) { return String (roundToInt (v * 100)) + " %"; };
    drumVol.onValueChange = [this] { proc.drumVol = (float) drumVol.getValue(); };
    setup (speed, speedL, "Speed", 50.0, 150.0, 1.0, "Play the song slower or faster without changing its key");
    speed.setTextValueSuffix (" %");
    speed.setDoubleClickReturnValue (true, 100.0);
    speed.onValueChange = [this] { proc.backingSpeed = (float) (speed.getValue() / 100.0); };
    setup (semis, semisL, "Key", -12.0, 12.0, 1.0, "Change the song's key in semitones without changing its speed (e.g. -1 for a band tuned down a half step)");
    semis.textFromValueFunction = [] (double v) { const int k = roundToInt (v); return (k > 0 ? "+" : "") + String (k) + " st"; };
    semis.setDoubleClickReturnValue (true, 0.0);
    semis.onValueChange = [this] { proc.backingSemis = (float) semis.getValue(); };
    setup (songVol, songVolL, "Volume", 0.0, 1.0, 0.01, "Song volume");
    songVol.textFromValueFunction = [] (double v) { return String (roundToInt (v * 100)) + " %"; };
    songVol.onValueChange = [this] { proc.backingVol = (float) songVol.getValue(); };
    for (auto* sl : { &tempo, &drumVol, &speed, &semis, &songVol }) sl->updateText();

    openBtn.setTooltip ("Open a song to play along with (WAV, AIFF, FLAC, Ogg or MP3). You can also drop a file here.");
    openBtn.onClick = [this] { chooseSong(); };
    playBtn.setTooltip ("Play / pause the song. Right-click to assign a MIDI footswitch.");
    playBtn.onClick = [this] { if (proc.hasBacking()) proc.backingPlaying = playBtn.getToggleState(); else { playBtn.setToggleState (false, dontSendNotification); chooseSong(); } };
    startBtn.onClick = [this] { proc.seekBacking (proc.backingLoop && proc.backingB.load() > proc.backingA.load() ? proc.backingA.load() : 0.0); };
    startBtn.setTooltip ("Back to the start (or to A while looping)");
    setA.setTooltip ("Loop start: where the song is now");
    setB.setTooltip ("Loop end: where the song is now. Or drag across the waveform to mark a section.");
    setA.onClick = [this] { proc.backingA = proc.getBackingSeconds(); if (proc.backingB.load() <= proc.backingA.load()) proc.backingB = 0.0; repaint(); };
    setB.onClick = [this] { const double t = proc.getBackingSeconds(); if (t > proc.backingA.load() + 0.1) { proc.backingB = t; proc.backingLoop = true; } refresh(); };
    loopBtn.setTooltip ("Repeat the A-B section (the whole song if none is marked)");
    loopBtn.onClick = [this] { proc.backingLoop = loopBtn.getToggleState(); repaint(); };
    clearAB.onClick = [this] { proc.backingA = 0.0; proc.backingB = 0.0; repaint(); };
    closeBtn.onClick = [this] { if (onClose) onClose(); };
    message.setColour (Label::textColourId, ocui::textDim);
    message.setJustificationType (Justification::centredRight);
    addAndMakeVisible (message);
}

void PracticeView::refresh()
{
    drumsBtn.setToggleState (proc.drumsOn.load(), dontSendNotification);
    fillsBtn.setToggleState (proc.drumFills.load(), dontSendNotification);
    style.setSelectedItemIndex (proc.drumStyle.load(), dontSendNotification);
    timeSig.setSelectedItemIndex (proc.timeSigIndex(), dontSendNotification);
    if (! tempo.isMouseButtonDown()) tempo.setValue (proc.hostlessBpm.load(), dontSendNotification);
    drumVol.setValue (proc.drumVol.load(), dontSendNotification);
    speed.setValue (roundToInt (proc.backingSpeed.load() * 100.0f), dontSendNotification);
    semis.setValue (proc.backingSemis.load(), dontSendNotification);
    songVol.setValue (proc.backingVol.load(), dontSendNotification);
    playBtn.setToggleState (proc.backingPlaying.load(), dontSendNotification);
    playBtn.setButtonText (tr (proc.backingPlaying.load() ? "Pause" : "Play"));
    loopBtn.setToggleState (proc.backingLoop.load(), dontSendNotification);
    const bool has = proc.hasBacking();
    for (auto* b : { (Component*) &startBtn, (Component*) &setA, (Component*) &setB, (Component*) &loopBtn, (Component*) &clearAB }) b->setEnabled (has);
    repaint();
}

void PracticeView::timerCallback()
{
    if (proc.drumsOn.load() != drumsBtn.getToggleState() || proc.backingPlaying.load() != playBtn.getToggleState()
        || proc.backingLoop.load() != loopBtn.getToggleState()
        || (! tempo.isMouseButtonDown() && std::abs (tempo.getValue() - proc.hostlessBpm.load()) > 0.25))
        refresh();
    const double t = proc.getBackingSeconds();
    if (std::abs (t - shownPos) > 0.02) { shownPos = t; repaint (waveR.getUnion (infoR)); }
}

bool PracticeView::openSong (const File& f)
{
    String err;
    if (! proc.loadBacking (f, err)) { message.setText (tr (err), dontSendNotification); return false; }
    message.setText ({}, dontSendNotification);
    refresh();
    return true;
}

void PracticeView::chooseSong()
{
    chooser = std::make_unique<FileChooser> (tr ("Open a song to play along with"),
                                             proc.backingFile.existsAsFile() ? proc.backingFile.getParentDirectory() : File::getSpecialLocation (File::userMusicDirectory),
                                             "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    Component::SafePointer<PracticeView> safe (this);
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [safe] (const FileChooser& fc)
    {
        if (safe != nullptr && fc.getResult().existsAsFile()) safe->openSong (fc.getResult());
    });
}

bool PracticeView::isInterestedInFileDrag (const StringArray& files)
{
    return files.size() == 1 && File (files[0]).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3");
}

void PracticeView::filesDropped (const StringArray& files, int, int)
{
    if (isInterestedInFileDrag (files)) openSong (File (files[0]));
}

double PracticeView::timeAt (int x) const
{
    return jlimit (0.0, proc.getBackingLength(), (x - waveR.getX()) / (double) jmax (1, waveR.getWidth()) * proc.getBackingLength());
}

int PracticeView::xAt (double s) const
{
    const double len = proc.getBackingLength();
    return waveR.getX() + (len > 0 ? roundToInt (s / len * waveR.getWidth()) : 0);
}

void PracticeView::mouseDown (const MouseEvent& e)
{
    dragged = false;
    dragFrom = proc.hasBacking() && waveR.contains (e.getPosition()) ? timeAt (e.x) : -1.0;
}

void PracticeView::mouseDrag (const MouseEvent& e)
{
    if (dragFrom < 0.0 || e.getDistanceFromDragStart() < 5) return;
    dragged = true;
    const double t = timeAt (e.x);
    proc.backingA = jmin (dragFrom, t); proc.backingB = jmax (dragFrom, t);
    proc.backingLoop = true;
    repaint();
}

void PracticeView::mouseUp (const MouseEvent& e)
{
    if (dragFrom < 0.0) return;
    if (dragged) { if (proc.backingB.load() - proc.backingA.load() < 0.1) proc.backingB = 0.0; else proc.seekBacking (proc.backingA.load()); }
    else proc.seekBacking (timeAt (e.x));
    dragFrom = -1.0;
    refresh();
}

void PracticeView::resized()
{
    auto r = getLocalBounds().reduced (14, 8);
    header = r.removeFromTop (34);
    {
        auto h = header;
        closeBtn.setBounds (h.removeFromRight (70).reduced (0, 4));
        h.removeFromRight (14);
        message.setBounds (h.removeFromRight (420));
    }
    r.removeFromTop (8);
    drumsR = r.removeFromTop (84);
    {
        auto d = drumsR.reduced (14, 10);
        d.removeFromTop (24);
        auto row = d.removeFromTop (34);
        drumsBtn.setBounds (row.removeFromLeft (110)); row.removeFromLeft (10);
        style.setBounds (row.removeFromLeft (150).reduced (0, 3)); row.removeFromLeft (8);
        timeSig.setBounds (row.removeFromLeft (78).reduced (0, 3)); row.removeFromLeft (8);
        fillsBtn.setBounds (row.removeFromLeft (64).reduced (0, 4)); row.removeFromLeft (20);
        tempoL.setBounds (row.removeFromLeft (60)); tempo.setBounds (row.removeFromLeft (250)); row.removeFromLeft (20);
        drumVolL.setBounds (row.removeFromLeft (64)); drumVol.setBounds (row.removeFromLeft (240));
    }
    r.removeFromTop (12);
    songR = r;
    {
        auto s = songR.reduced (14, 10);
        s.removeFromTop (24);
        auto row = s.removeFromTop (34);
        openBtn.setBounds (row.removeFromLeft (120)); row.removeFromLeft (10);
        playBtn.setBounds (row.removeFromLeft (90)); row.removeFromLeft (10);
        startBtn.setBounds (row.removeFromLeft (76).reduced (0, 4)); row.removeFromLeft (24);
        setA.setBounds (row.removeFromLeft (64).reduced (0, 4)); row.removeFromLeft (6);
        setB.setBounds (row.removeFromLeft (64).reduced (0, 4)); row.removeFromLeft (6);
        loopBtn.setBounds (row.removeFromLeft (84).reduced (0, 4)); row.removeFromLeft (6);
        clearAB.setBounds (row.removeFromLeft (84).reduced (0, 4));
        s.removeFromTop (10);
        auto sliders = s.removeFromBottom (30);
        const int w = sliders.getWidth() / 3;
        auto place = [&] (Label& l, Slider& sl) { auto c = sliders.removeFromLeft (w); l.setBounds (c.removeFromLeft (64)); sl.setBounds (c.withTrimmedRight (24)); };
        place (speedL, speed); place (semisL, semis); place (songVolL, songVol);
        s.removeFromBottom (10);
        infoR = s.removeFromBottom (20);
        waveR = s;
    }
}

void PracticeView::paint (Graphics& g)
{
    g.fillAll (ocui::bg0);
    g.setColour (ocui::text);
    g.setFont (Font (22.0f, Font::bold));
    g.drawText (tr ("Practice"), header, Justification::centredLeft);
    for (auto box : { drumsR, songR })
    {
        g.setColour (ocui::card); g.fillRoundedRectangle (box.toFloat(), 8.0f);
    }
    g.setColour (ocui::textDim);
    g.setFont (Font (14.0f, Font::bold));
    g.drawText (tr ("Drum machine"), drumsR.reduced (14, 8).removeFromTop (22), Justification::centredLeft);
    {
        auto t = songR.reduced (14, 8).removeFromTop (22);
        const String title = proc.hasBacking() ? proc.backingFile.getFileNameWithoutExtension() : tr ("Backing track");
        g.drawText (title, t, Justification::centredLeft);
    }
    g.setColour (ocui::bg1); g.fillRoundedRectangle (waveR.toFloat(), 6.0f);
    if (! proc.hasBacking())
    {
        g.setColour (ocui::textDim);
        g.setFont (Font (14.0f));
        g.drawFittedText (tr ("Open a song or drop it here. Slow it down to learn a part, change its key, and loop the hard bit (drag across the waveform)."),
                          waveR.reduced (40, 10), Justification::centred, 3);
        return;
    }
    const double len = proc.getBackingLength();
    const double a = proc.backingA.load(), b = proc.backingB.load();
    const bool ab = b > a;
    if (ab)
    {
        g.setColour (kLoop.withAlpha (proc.backingLoop.load() ? 0.18f : 0.07f));
        g.fillRect (Rectangle<int>::leftTopRightBottom (xAt (a), waveR.getY(), xAt (b), waveR.getBottom()));
    }
    const auto& pk = proc.backingPeaks;
    const float mid = (float) waveR.getCentreY(), half = waveR.getHeight() * 0.46f;
    const double pos = proc.getBackingSeconds();
    if (! pk.empty())
        for (int x = 0; x < waveR.getWidth(); ++x)
        {
            const size_t i0 = (size_t) ((double) x / waveR.getWidth() * pk.size()), i1 = jmax (i0 + 1, (size_t) ((double) (x + 1) / waveR.getWidth() * pk.size()));
            float m = 0.0f;
            for (size_t i = i0; i < jmin (i1, pk.size()); ++i) m = jmax (m, pk[i]);
            const double t = (x + 0.5) / waveR.getWidth() * len;
            g.setColour (t <= pos ? kBlue : kBlue.withAlpha (0.45f));
            const float hgt = jmax (1.0f, jmin (1.0f, m) * half);
            g.fillRect ((float) (waveR.getX() + x), mid - hgt, 1.0f, 2.0f * hgt);
        }
    g.setFont (Font (12.0f, Font::bold));
    if (ab || a > 0.0)
    {
        g.setColour (kLoop);
        g.fillRect (xAt (a), waveR.getY(), 2, waveR.getHeight());
        g.drawText ("A", xAt (a) + 4, waveR.getY() + 2, 20, 14, Justification::centredLeft);
        if (ab) { g.fillRect (xAt (b) - 2, waveR.getY(), 2, waveR.getHeight()); g.drawText ("B", xAt (b) - 22, waveR.getY() + 2, 18, 14, Justification::centredRight); }
    }
    g.setColour (Colours::white);
    g.fillRect (xAt (pos) - 1, waveR.getY(), 2, waveR.getHeight());
    g.setColour (ocui::textDim);
    auto info = infoR;
    g.drawText (clock (pos) + " / " + clock (len), info.removeFromLeft (200), Justification::centredLeft);
    if (ab) g.drawText (oc_i18n::trf ("Loop %1 - %2", { clock (a), clock (b) }), info.removeFromLeft (260), Justification::centredLeft);
    g.drawText (tr ("Click: jump there   Drag: mark a loop"), info, Justification::centredRight);
}

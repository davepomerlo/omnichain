#pragma once
#include <JuceHeader.h>

// Standalone app: notices when the audio device has stopped asking for sound. The interface's driver then often keeps
// repeating its last buffer, which is heard as loud static that nothing in OmniChain can stop, with the IN and OUT
// meters empty. AudioWatchdog only decides (called from a UI timer, no JUCE audio classes); restartAudio() acts.
struct AudioWatchdog
{
    enum class Action { none, restart, stuckInside, gaveUp, recovered };
    static constexpr double kStallMs = 1200.0, kUiGapMs = 700.0, kHealthyMs = 60000.0;
    static constexpr int kMaxRestarts = 3;

    // started / finished: the processor's block counters. watch: a device is chosen and nothing (a dialog) is busy with it
    Action tick (double now, juce::uint32 started, juce::uint32 finished, bool watch)
    {
        const bool uiWasBusy = now - lastTick > kUiGapMs;      // the UI itself was held up: start timing afresh
        lastTick = now;
        if (finished != lastFinished)
        {
            const bool wasDown = down;
            lastFinished = finished; lastAlive = now; seen = true; down = false; nextWait = kStallMs;
            if (wasDown) { aliveSince = now; return Action::recovered; }
            if (restarts > 0 && now - aliveSince > kHealthyMs) restarts = 0;
            return Action::none;
        }
        if (! watch || ! seen || uiWasBusy) { lastAlive = now; return Action::none; }
        if (ended || now - lastAlive < nextWait) return Action::none;
        stalledMs = now - lastAlive;
        down = true;
        // the audio thread went into our code and never came out: closing the device would hang the window as well
        if (started != finished) { ended = true; return Action::stuckInside; }
        if (restarts >= kMaxRestarts) { ended = true; return Action::gaveUp; }
        ++restarts;
        lastAlive = now;
        nextWait = kStallMs * (1 << restarts);                 // give a slow driver longer each time
        return Action::restart;
    }
    // the user chose a device or changed its settings
    void rearm() { ended = false; restarts = 0; nextWait = kStallMs; seen = false; down = false; }

    bool isDown() const { return down; }                       // stopped, and not running again yet

    double stalledMs = 0.0;
    int restarts = 0;

private:
    double lastTick = 0.0, lastAlive = 0.0, aliveSince = 0.0, nextWait = kStallMs;
    juce::uint32 lastFinished = 0;
    bool seen = false, down = false, ended = false;
};

namespace oc_audio
{
// Closes the device (which silences a driver that repeats its last buffer) and opens it again with the same settings
bool restartAudio (juce::AudioDeviceManager&);
juce::String describeDevice (juce::AudioDeviceManager&);
juce::File logFile();
void log (const juce::String& line);
}

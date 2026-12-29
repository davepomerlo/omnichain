#include "AudioWatchdog.h"

using namespace juce;

namespace oc_audio
{
bool restartAudio (AudioDeviceManager& dm)
{
    dm.closeAudioDevice();
    dm.restartLastAudioDevice();
    auto* dev = dm.getCurrentAudioDevice();
    return dev != nullptr && dev->isOpen();
}

String describeDevice (AudioDeviceManager& dm)
{
    auto* dev = dm.getCurrentAudioDevice();
    if (dev == nullptr) return "no device";
    return dev->getTypeName() + " | " + dev->getName()
         + " | " + String (dev->getCurrentSampleRate(), 0) + " Hz, " + String (dev->getCurrentBufferSizeSamples()) + " samples"
         + " | inputs " + dev->getActiveInputChannels().toString (2) + ", outputs " + dev->getActiveOutputChannels().toString (2)
         + " | open " + String ((int) dev->isOpen()) + ", playing " + String ((int) dev->isPlaying())
         + ", dropouts " + String (dev->getXRunCount());
}

File logFile()
{
    return File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("OmniChain").getChildFile ("audio-log.txt");
}

void log (const String& line)
{
    const auto f = logFile();
    if (f.getParentDirectory().createDirectory().failed()) return;
    if (f.getSize() > 256 * 1024) f.moveFileTo (f.getSiblingFile ("audio-log-old.txt"));
    f.appendText (Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M:%S  ") + line + "\n");
}
}

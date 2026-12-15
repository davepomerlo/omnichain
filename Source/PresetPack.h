// Preset packs (v2.10): several presets and the IRs they use in one .ocpack file, to share or back up.
// NAM captures are never put in a pack, only linked by file name: captures from TONE3000 (and most others) may not be
// passed on, and on import OmniChain finds them by name in your NAM folders. IRs that came from TONE3000 are linked
// the same way. Factory-library files stay library paths.
#pragma once
#include <JuceHeader.h>
#include <functional>

namespace oc_pack
{
struct Info { juce::String name, author, notes; };

struct ExportResult
{
    bool ok = false;
    juce::String error;
    int presets = 0, irsIncluded = 0;
    juce::StringArray linkedByName;            // NAM captures (and TONE3000 IRs) the presets use, not included
};
ExportResult exportPack (const juce::Array<juce::File>& presets, const Info& info, const juce::File& dest);

struct ImportResult
{
    bool ok = false;
    juce::String error;
    Info info;
    juce::StringArray installed;               // preset names as installed
    int irsInstalled = 0;
    juce::StringArray found, missing;          // linked files found on this computer / not found
};
// findByName(fileName, isNam): a file of that name on this computer, or {}
ImportResult importPack (const juce::File& pack, const juce::File& presetFolder, const juce::File& irFolder,
                         const juce::File& namFolder, std::function<juce::File (const juce::String&, bool)> findByName);

bool isTone3000File (const juce::File& f);    // downloaded by the TONE3000 picker or the Downloads inbox
} // namespace oc_pack

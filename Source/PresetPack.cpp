#include "PresetPack.h"
#include "PluginProcessor.h"

using namespace juce;

namespace oc_pack
{
namespace
{
constexpr int kFormat = 1;
constexpr int64 kMaxIr = 64 * 1024 * 1024, kMaxPreset = 4 * 1024 * 1024, kMaxTotal = 512 * 1024 * 1024;

bool isResourceKey (const Identifier& k)
{
    const auto s = k.toString();
    return s.startsWith ("res") && s.length() <= 5 && CharacterFunctions::isDigit (s[3]);
}

String safeName (const String& s) { return File::createLegalFileName (s.fromLastOccurrenceOf ("/", false, false).fromLastOccurrenceOf ("\\", false, false)).trim(); }
}

bool isTone3000File (const File& f)
{
    for (auto d = f.getParentDirectory(); d.getFullPathName().length() > 3; d = d.getParentDirectory())
    {
        if (d.getFileName().equalsIgnoreCase ("TONE3000")) return true;
        if (d.getChildFile ("About this tone.txt").existsAsFile()) return true;
        if (d.getParentDirectory() == d) break;
    }
    return false;
}

ExportResult exportPack (const Array<File>& presets, const Info& info, const File& dest)
{
    ExportResult res;
    ZipFile::Builder zip;
    std::map<String, String> irEntry;          // full path -> entry name
    StringArray usedEntries;
    auto meta = std::make_unique<XmlElement> ("OmniChainPack");
    meta->setAttribute ("format", kFormat);
    meta->setAttribute ("name", info.name);
    meta->setAttribute ("author", info.author);
    meta->setAttribute ("notes", info.notes);
    meta->setAttribute ("createdWith", "OmniChain");
    StringArray presetEntries;
    for (const auto& pf : presets)
    {
        auto xml = XmlDocument::parse (pf);
        if (xml == nullptr) continue;
        auto tree = ValueTree::fromXml (*xml);
        if (! tree.isValid()) continue;
        for (int i = 0; i < tree.getNumProperties(); ++i)
        {
            const auto key = tree.getPropertyName (i);
            if (! isResourceKey (key)) continue;
            const String stored = tree.getProperty (key).toString();
            if (stored.isEmpty() || stored.startsWith ("OmniChain Library/")) continue;
            const File f = OmniChainProcessor::savedPathToFile (stored);
            const bool nam = f.hasFileExtension ("nam");
            if (nam || isTone3000File (f) || ! f.existsAsFile() || f.getSize() > kMaxIr)
            {
                // linked by name only: never redistributed
                tree.setProperty (key, String (nam ? "name:nam/" : "name:ir/") + f.getFileName(), nullptr);
                res.linkedByName.addIfNotAlreadyThere (f.getFileName());
                continue;
            }
            auto it = irEntry.find (f.getFullPathName());
            if (it == irEntry.end())
            {
                String entry = "IRs/" + safeName (f.getFileName());
                for (int n = 2; usedEntries.contains (entry, true); ++n) entry = "IRs/" + f.getFileNameWithoutExtension() + " " + String (n) + f.getFileExtension();
                usedEntries.add (entry);
                zip.addFile (f, 9, entry);
                it = irEntry.emplace (f.getFullPathName(), entry).first;
                ++res.irsIncluded;
            }
            tree.setProperty (key, "pack:" + it->second, nullptr);
        }
        String entry = "Presets/" + safeName (pf.getFileName());
        for (int n = 2; presetEntries.contains (entry, true); ++n) entry = "Presets/" + pf.getFileNameWithoutExtension() + " " + String (n) + ".ocpreset";
        presetEntries.add (entry);
        if (auto out = tree.createXml())
        {
            auto* mo = new MemoryOutputStream();
            out->writeTo (*mo);
            zip.addEntry (new MemoryInputStream (mo->getMemoryBlock(), true), 9, entry, Time::getCurrentTime());
            delete mo;
            ++res.presets;
        }
    }
    if (res.presets == 0) { res.error = "No presets to put in the pack."; return res; }
    for (auto& l : res.linkedByName) meta->createNewChildElement ("Linked")->setAttribute ("file", l);
    {
        MemoryOutputStream mo; meta->writeTo (mo);
        zip.addEntry (new MemoryInputStream (mo.getMemoryBlock(), true), 9, "pack.xml", Time::getCurrentTime());
    }
    TemporaryFile tmp (dest);
    {
        FileOutputStream os (tmp.getFile());
        if (! os.openedOk() || ! zip.writeToStream (os, nullptr)) { res.error = "Can't write the pack file."; return res; }
    }
    if (! tmp.overwriteTargetFileWithTemporary()) { res.error = "Can't write the pack file."; return res; }
    res.ok = true;
    return res;
}

ImportResult importPack (const File& pack, const File& presetFolder, const File& irFolder, const File& namFolder,
                         std::function<File (const String&, bool)> findByName)
{
    ImportResult res;
    ZipFile zip (pack);
    const auto* metaEntry = zip.getEntry ("pack.xml");
    if (metaEntry == nullptr || metaEntry->uncompressedSize > kMaxPreset) { res.error = "This isn't an OmniChain preset pack."; return res; }
    std::unique_ptr<XmlElement> meta;
    {
        std::unique_ptr<InputStream> in (zip.createStreamForEntry (*metaEntry));
        if (in != nullptr) meta = parseXML (in->readEntireStreamAsString());
    }
    if (meta == nullptr || ! meta->hasTagName ("OmniChainPack")) { res.error = "This isn't an OmniChain preset pack."; return res; }
    if (meta->getIntAttribute ("format") > kFormat) { res.error = "This pack needs a newer OmniChain."; return res; }
    res.info = { meta->getStringAttribute ("name").substring (0, 100), meta->getStringAttribute ("author").substring (0, 100), meta->getStringAttribute ("notes").substring (0, 2000) };
    String packName = safeName (res.info.name);
    if (packName.isEmpty()) packName = pack.getFileNameWithoutExtension();

    // IRs first, into "OmniChain IRs/Packs/<pack>"
    int64 total = 0;
    std::map<String, File> installedIr;
    const File irDir = irFolder.getChildFile ("Packs").getChildFile (packName);
    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto* e = zip.getEntry (i);
        if (e == nullptr || ! e->filename.startsWith ("IRs/")) continue;
        const String name = safeName (e->filename.substring (4));
        if (name.isEmpty() || ! File (name).hasFileExtension ("wav;aif;aiff;flac") || e->uncompressedSize > kMaxIr) continue;
        if ((total += e->uncompressedSize) > kMaxTotal) break;
        irDir.createDirectory();
        const File dst = irDir.getChildFile (name);
        std::unique_ptr<InputStream> in (zip.createStreamForEntry (*e));
        if (in == nullptr) continue;
        dst.deleteFile();
        FileOutputStream os (dst);
        if (! os.openedOk()) continue;
        os.writeFromInputStream (*in, kMaxIr);
        os.flush();
        installedIr[e->filename] = dst;
        ++res.irsInstalled;
    }
    // presets, with their files pointed at this computer
    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto* e = zip.getEntry (i);
        if (e == nullptr || ! e->filename.startsWith ("Presets/") || ! e->filename.endsWithIgnoreCase (".ocpreset") || e->uncompressedSize > kMaxPreset) continue;
        std::unique_ptr<InputStream> in (zip.createStreamForEntry (*e));
        if (in == nullptr) continue;
        auto xml = parseXML (in->readEntireStreamAsString());
        if (xml == nullptr) continue;
        auto tree = ValueTree::fromXml (*xml);
        if (! tree.isValid()) continue;
        for (int k = 0; k < tree.getNumProperties(); ++k)
        {
            const auto key = tree.getPropertyName (k);
            if (! isResourceKey (key)) continue;
            const String v = tree.getProperty (key).toString();
            if (v.startsWith ("pack:"))
            {
                auto it = installedIr.find (v.substring (5));
                tree.setProperty (key, it != installedIr.end() ? it->second.getFullPathName() : String(), nullptr);
            }
            else if (v.startsWith ("name:"))
            {
                const bool nam = v.startsWith ("name:nam/");
                const String file = safeName (v.fromFirstOccurrenceOf ("/", false, false));
                const File f = findByName ? findByName (file, nam) : File();
                if (f.existsAsFile()) { tree.setProperty (key, f.getFullPathName(), nullptr); res.found.addIfNotAlreadyThere (file); }
                else
                {
                    // where it would be: drop the file there later and the preset finds it
                    tree.setProperty (key, (nam ? namFolder : irFolder).getChildFile (file).getFullPathName(), nullptr);
                    res.missing.addIfNotAlreadyThere (file);
                }
            }
            else if (! v.startsWith ("OmniChain Library/")) tree.setProperty (key, String(), nullptr);   // absolute paths from someone else's computer
        }
        tree.setProperty ("pack", res.info.name, nullptr);
        String name = safeName (e->filename.substring (8)).upToLastOccurrenceOf (".", false, false);
        if (name.isEmpty()) continue;
        File dst = presetFolder.getChildFile (name + ".ocpreset");
        if (dst.existsAsFile()) dst = presetFolder.getChildFile (name + " (" + packName + ").ocpreset");
        if (dst.existsAsFile()) dst = dst.getNonexistentSibling (false);
        tree.setProperty ("presetName", dst.getFileNameWithoutExtension(), nullptr);
        presetFolder.createDirectory();
        if (auto out = tree.createXml(); out != nullptr && out->writeTo (dst)) res.installed.add (dst.getFileNameWithoutExtension());
    }
    if (res.installed.isEmpty()) { res.error = "The pack has no presets in it."; return res; }
    res.ok = true;
    return res;
}
} // namespace oc_pack

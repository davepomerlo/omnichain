// OmniChain - preset pack export dialog, and importing a pack from the window
#include "PluginEditor.h"
#include "PresetPack.h"

using namespace juce;
using oc_i18n::tr;
using oc_i18n::trf;

PackExportDialog::PackExportDialog (const String& currentPreset)
{
    files = OmniChainProcessor::getUserPresetFolder().findChildFiles (File::findFiles, false, "*.ocpreset");
    files.sort();
    for (auto& f : files)
    {
        auto* t = ticks.add (new ToggleButton (f.getFileNameWithoutExtension()));
        t->setToggleState (f.getFileNameWithoutExtension() == currentPreset, dontSendNotification);
        t->setColour (ToggleButton::textColourId, ocui::text);
        t->onClick = [this] { repaint(); };
        list.addAndMakeVisible (t);
    }
    view.setViewedComponent (&list, false);
    view.setScrollBarsShown (true, false);
    addAndMakeVisible (view);
    for (auto* l : { &nameL, &authorL, &notesL, &info }) { l->setColour (Label::textColourId, ocui::textDim); addAndMakeVisible (*l); }
    nameL.setText (tr ("Pack name"), dontSendNotification);
    authorL.setText (tr ("Your name (optional)"), dontSendNotification);
    notesL.setText (tr ("Notes (optional)"), dontSendNotification);
    info.setText (tr ("IRs go in the pack. NAM captures are only linked by file name, so whoever installs it needs the same captures (OmniChain finds them in their folders). IRs from TONE3000 are linked the same way."),
                  dontSendNotification);
    info.setFont (Font (12.0f));
    info.setJustificationType (Justification::topLeft);
    name.setText (currentPreset == "Custom" ? String ("My presets") : currentPreset);
    notes.setMultiLine (true);
    for (auto* e : { &name, &author, &notes }) addAndMakeVisible (*e);
    for (auto* b : { &allBtn, &noneBtn, &exportBtn, &cancelBtn }) addAndMakeVisible (*b);
    allBtn.onClick = [this] { for (auto* t : ticks) t->setToggleState (true, dontSendNotification); repaint(); };
    noneBtn.onClick = [this] { for (auto* t : ticks) t->setToggleState (false, dontSendNotification); repaint(); };
    cancelBtn.onClick = [this] { if (onCancel) onCancel(); };
    exportBtn.onClick = [this]
    {
        Array<File> chosen;
        for (int i = 0; i < ticks.size(); ++i) if (ticks[i]->getToggleState()) chosen.add (files[i]);
        if (chosen.isEmpty() || onExport == nullptr) return;
        onExport (chosen, name.getText().trim().isEmpty() ? String ("My presets") : name.getText().trim(), author.getText().trim(), notes.getText().trim());
    };
    setSize (620, 520);
}

int PackExportDialog::numTicked() const { int n = 0; for (auto* t : ticks) n += t->getToggleState() ? 1 : 0; return n; }

void PackExportDialog::resized()
{
    auto r = getLocalBounds().reduced (16);
    auto left = r.removeFromLeft (280);
    r.removeFromLeft (16);
    auto lb = left.removeFromBottom (28);
    allBtn.setBounds (lb.removeFromLeft (70)); lb.removeFromLeft (6); noneBtn.setBounds (lb.removeFromLeft (70));
    left.removeFromTop (24);
    left.removeFromBottom (8);
    view.setBounds (left);
    list.setSize (left.getWidth() - 12, jmax (left.getHeight(), ticks.size() * 26));
    for (int i = 0; i < ticks.size(); ++i) ticks[i]->setBounds (4, i * 26, list.getWidth() - 8, 24);
    auto b = r.removeFromBottom (30);
    exportBtn.setBounds (b.removeFromRight (110)); b.removeFromRight (8); cancelBtn.setBounds (b.removeFromRight (90));
    r.removeFromBottom (10);
    nameL.setBounds (r.removeFromTop (22)); name.setBounds (r.removeFromTop (28)); r.removeFromTop (8);
    authorL.setBounds (r.removeFromTop (22)); author.setBounds (r.removeFromTop (28)); r.removeFromTop (8);
    notesL.setBounds (r.removeFromTop (22)); notes.setBounds (r.removeFromTop (90)); r.removeFromTop (8);
    info.setBounds (r);
}

void PackExportDialog::paint (Graphics& g)
{
    g.fillAll (ocui::bg1);
    g.setColour (ocui::textDim); g.setFont (Font (13.0f, Font::bold));
    g.drawText (files.isEmpty() ? tr ("Save some presets first: packs are made from your own presets.")
                                : trf ("Presets in the pack: %1", { String (numTicked()) }),
                16, 12, 400, 20, Justification::centredLeft);
}

// ------------------------------------------------------------------ panel side
void OmniChainPanel::showPackExport()
{
    auto dlg = std::make_unique<PackExportDialog> (proc.currentPresetName);
    auto* d = dlg.get();
    DialogWindow::LaunchOptions o;
    o.dialogTitle = tr ("Export a preset pack");
    o.dialogBackgroundColour = ocui::bg1;
    o.content.setOwned (dlg.release());
    o.componentToCentreAround = this;
    o.useNativeTitleBar = true;
    o.resizable = false;
    auto* win = o.launchAsync();
    SafePointer<OmniChainPanel> safe (this);
    Component::SafePointer<DialogWindow> sw (win);
    d->onCancel = [sw] { if (sw != nullptr) sw->exitModalState (0); };
    d->onExport = [safe, sw] (Array<File> chosen, String name, String author, String notes)
    {
        if (sw != nullptr) sw->exitModalState (1);
        if (safe == nullptr) return;
        safe->chooser = std::make_unique<FileChooser> (tr ("Save the preset pack"),
                                                       File::getSpecialLocation (File::userDesktopDirectory).getChildFile (File::createLegalFileName (name) + ".ocpack"), "*.ocpack");
        safe->chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting,
                                    [safe, chosen, name, author, notes] (const FileChooser& fc)
        {
            if (safe == nullptr || fc.getResult() == File()) return;
            const auto r = oc_pack::exportPack (chosen, { name, author, notes }, fc.getResult().withFileExtension ("ocpack"));
            String msg = r.ok ? trf ("%1 presets and %2 IRs saved in the pack.", { String (r.presets), String (r.irsIncluded) }) : tr (r.error);
            if (r.ok && ! r.linkedByName.isEmpty())
                msg << "\n\n" << tr ("Linked by name, not included:") << "\n" << r.linkedByName.joinIntoString ("\n");
            AlertWindow::showMessageBoxAsync (r.ok ? MessageBoxIconType::InfoIcon : MessageBoxIconType::WarningIcon, tr ("Export a preset pack"), msg, {}, safe.getComponent());
        });
    };
}

void OmniChainPanel::importPack (const File& f)
{
    const auto r = oc_pack::importPack (f, OmniChainProcessor::getUserPresetFolder(), OmniChainProcessor::getContentFolder (false),
                                        OmniChainProcessor::getContentFolder (true),
                                        [] (const String& n, bool nam) { return OmniChainProcessor::findResourceByName (n, nam); });
    String msg;
    if (! r.ok) msg = tr (r.error);
    else
    {
        msg = trf ("Installed %1 presets and %2 IRs from \"%3\".", { String (r.installed.size()), String (r.irsInstalled), r.info.name });
        if (r.info.author.isNotEmpty()) msg << "\n" << trf ("By %1", { r.info.author });
        if (r.info.notes.isNotEmpty()) msg << "\n\n" << r.info.notes;
        if (! r.missing.isEmpty())
            msg << "\n\n" << tr ("These files aren't on this computer yet. Put them in Documents/OmniChain NAM Models (or OmniChain IRs) and the presets will find them:")
                << "\n" << r.missing.joinIntoString ("\n");
        rebuildPresetMenu();
        if (! r.installed.isEmpty()) proc.loadPresetFile (OmniChainProcessor::getUserPresetFolder().getChildFile (r.installed[0] + ".ocpreset"));
    }
    AlertWindow::showMessageBoxAsync (r.ok ? MessageBoxIconType::InfoIcon : MessageBoxIconType::WarningIcon, tr ("Import a preset pack"), msg, {}, this);
}

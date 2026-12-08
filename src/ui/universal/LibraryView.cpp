#include "ui/universal/LibraryView.h"

#include "engine/AppPaths.h"
#include "engine/Show.h"
#include "ui/ShowPanel.h"
#include "ui/universal/Groups.h"

namespace livedaw::ui::universal
{

namespace
{
    constexpr int kRow = 44;

    const char* extensionOf (LibraryView::Filter f)
    {
        switch (f)
        {
            case LibraryView::Filter::Scenes:   return Show::sceneFileExtension;
            case LibraryView::Filter::Snippets: return Show::snippetFileExtension;
            case LibraryView::Filter::Channel:  return Show::channelPresetExtension;
            case LibraryView::Filter::Fx:       return Show::fxPresetExtension;
            case LibraryView::Filter::Other:    return "*.snap;*.show;*.wav;*.wave;*.flac;*.aif;*.aiff;*.aifc;*.mp3";
            case LibraryView::Filter::All:      break;
        }
        return nullptr;
    }

    bool isWingFile (const juce::File& f) { return f.hasFileExtension ("snap;show"); }
} // namespace

/** The files, drawn; a tap selects one. */
class LibraryView::List final : public juce::Component
{
public:
    explicit List (LibraryView& o) : owner (o) {}

    void paint (juce::Graphics& g) override
    {
        const auto& t = owner.theme;
        if (owner.files.empty())
        {
            g.setColour (t.textDim);
            g.setFont (type::font (type::kLabel));
            const auto text = owner.getFolder() == juce::File()
                                  ? juce::String (owner.place == Place::Usb ? "Choose the USB folder (FOLDER)" : "Save the show first: its folder is where it is saved")
                              : owner.place == Place::Library
                                  ? juce::String ("No files here yet: SAVE SCENE, and the STRIP page's and FX RACK's SAVE PRESET, put them in the Library folder")
                                  : juce::String ("No scene, snippet or preset files in this folder");
            g.drawFittedText (text, getLocalBounds().reduced (8), juce::Justification::centredTop, 2, 0.8f);
            return;
        }
        for (int i = 0; i < (int) owner.files.size(); ++i)
        {
            const auto& e = owner.files[(size_t) i];
            const auto r = juce::Rectangle<int> (0, i * (kRow + sizes::kGapSmall), getWidth(), kRow).toFloat();
            const bool sel = i == owner.selected;
            g.setColour (sel ? t.lifted (t.raised, 0.1f) : t.raised);
            g.fillRoundedRectangle (r, sizes::kRadius);
            g.setColour (sel ? t.accent : t.outline);
            g.drawRoundedRectangle (r.reduced (0.5f), sizes::kRadius, sel ? 2.0f : 1.0f);
            auto inner = r.reduced (12.0f, 0.0f);
            g.setColour (t.textDim);
            g.setFont (type::font (type::kCaption, true));
            auto kind = inner.removeFromLeft (130.0f);
            g.drawText (e.kind, kind, juce::Justification::centredLeft);
            const auto detail = e.detail + "   " + e.file.getLastModificationTime().formatted ("%d %b %Y %H:%M");
            const float detailW = juce::jmin (inner.getWidth() * 0.45f, juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), detail) + 8.0f);
            g.drawText (detail, inner.removeFromRight (detailW), juce::Justification::centredRight);
            g.setColour (t.text);
            g.setFont (type::font (type::kLabel, true));
            g.drawFittedText (e.file.getFileNameWithoutExtension(), inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! e.mouseWasDraggedSinceMouseDown())
            owner.select (e.y / (kRow + sizes::kGapSmall));
    }

private:
    LibraryView& owner;
};

LibraryView::LibraryView (UiContext& c, const Theme& t)
    : allKey ("ALL", t.accent, t), scenesKey ("SCENES", t.accent, t), snippetsKey ("SNIPPETS", t.accent, t), channelKey ("CHANNEL", t.accent, t),
      fxKey ("FX", t.accent, t), otherKey ("OTHER", t.accent, t), loadKey ("LOAD", t.accent, t), addKey ("ADD TO SHOW", t.accent, t), renameKey ("RENAME", t.accent, t),
      deleteKey ("DELETE", t.mute, t), saveSceneKey ("SAVE SCENE", t.accent, t), placeKey ("LIBRARY", t.accent, t), slotChoice (t), ctx (c), theme (t),
      list (std::make_unique<List> (*this))
{
    // FOLDER: the Library folder, USB or the show's folder.
    placeKey.menu = true;
    placeKey.setTooltip ("Where the files are: the Library folder, the USB folder or the open show's folder");
    placeKey.onClick = [this] { showPlaceMenu(); };
    addAndMakeVisible (placeKey);
    const std::pair<ToggleKey*, Filter> filters[] = { { &allKey, Filter::All },
                                                      { &scenesKey, Filter::Scenes },
                                                      { &snippetsKey, Filter::Snippets },
                                                      { &channelKey, Filter::Channel },
                                                      { &fxKey, Filter::Fx },
                                                      { &otherKey, Filter::Other } };
    for (auto [key, f] : filters)
    {
        key->isOn = [this, f = f] { return filter == f; };
        key->onClick = [this, f = f] { setFilter (f); };
        addAndMakeVisible (*key);
    }
    loadKey.onClick = [this] { said (load()); };
    addKey.onClick = [this] { said (addToShow()); };
    saveSceneKey.onClick = [this] { said (saveScene()); };
    renameKey.onClick = [this]
    {
        const auto file = getFile (selected);
        if (file == juce::File())
            return said ("Select a file");
        juce::Component::SafePointer<LibraryView> safe (this);
        askForText (*this, "RENAME", "New name:", file.getFileNameWithoutExtension(), [safe] (const juce::String& name)
        {
            if (safe != nullptr)
                safe->said (safe->rename (name));
        });
    };
    deleteKey.onClick = [this]
    {
        const auto file = getFile (selected);
        if (file == juce::File())
            return said ("Select a file");
        juce::Component::SafePointer<LibraryView> safe (this);
        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withTitle ("DELETE")
                                          .withMessage ("Move " + file.getFileName() + " to the bin?")
                                          .withButton ("OK")
                                          .withButton ("CANCEL")
                                          .withAssociatedComponent (this),
                                      [safe] (int result)
                                      {
                                          if (safe != nullptr && result == 1)
                                              safe->said (safe->remove());
                                      });
    };
    for (auto* k : { &loadKey, &addKey, &renameKey, &deleteKey, &saveSceneKey })
        addAndMakeVisible (*k);

    // The FX slot an FX preset loads into.
    slotChoice.caption = "FX SLOT";
    slotChoice.items = [this]
    {
        juce::StringArray items;
        for (int s = 0; s < ctx.engine.getFx().getNumSlots(); ++s)
            items.add ("FX " + juce::String (s + 1));
        return items;
    };
    slotChoice.current = [this] { return fxSlot; };
    slotChoice.choose = [this] (int i) { fxSlot = i; };
    addAndMakeVisible (slotChoice);

    viewport.setViewedComponent (list.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollOnDragMode (juce::Viewport::ScrollOnDragMode::nonHover);
    addAndMakeVisible (viewport);
    refresh();
}

LibraryView::~LibraryView()
{
    stopTimer();
}

juce::String LibraryView::placeName (Place p)
{
    switch (p)
    {
        case Place::Usb:        return "USB";
        case Place::ShowFolder: return "SHOW'S FOLDER";
        case Place::Library:    break;
    }
    return "LIBRARY";
}

juce::File LibraryView::getFolder() const
{
    switch (place)
    {
        case Place::Usb:
        {
            const juce::File usb (ctx.settings.getValue (kUsbFolderSetting));
            return usb.isDirectory() ? usb : juce::File();
        }
        case Place::ShowFolder:
        {
            const auto show = ctx.getShowFile ? ctx.getShowFile() : juce::File();
            return show.existsAsFile() ? show.getParentDirectory() : juce::File();
        }
        case Place::Library: break;
    }
    return ShowPanel::libraryFolder();
}

void LibraryView::setPlace (Place p)
{
    if (p == Place::Usb && ! juce::File (ctx.settings.getValue (kUsbFolderSetting)).isDirectory())
    {
        chooseUsbFolder();
        return;
    }
    place = p;
    placeKey.setButtonText (placeName (p));
    selected = -1;
    shown = {};
    refresh();
    repaint();
}

void LibraryView::setUsbFolder (const juce::File& folder)
{
    if (! folder.isDirectory())
        return;
    ctx.settings.setValue (kUsbFolderSetting, folder.getFullPathName());
    setPlace (Place::Usb);
}

void LibraryView::chooseUsbFolder()
{
    if (paths::externalActionsBlocked().load())
        return;
    chooser = std::make_unique<juce::FileChooser> ("Choose the USB folder", juce::File (ctx.settings.getValue (kUsbFolderSetting)));
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe = juce::Component::SafePointer<LibraryView> (this)] (const juce::FileChooser& fc)
                          {
                              if (safe != nullptr)
                                  safe->setUsbFolder (fc.getResult());
                          });
}

void LibraryView::showPlaceMenu()
{
    const juce::File usb (ctx.settings.getValue (kUsbFolderSetting));
    const auto showFile = ctx.getShowFile ? ctx.getShowFile() : juce::File();
    juce::PopupMenu menu;
    menu.setLookAndFeel (&lookAndFeelFor (theme));
    menu.addItem (1, "Library folder", true, place == Place::Library);
    menu.addItem (2, usb.isDirectory() ? "USB: " + usb.getFileName() : juce::String ("USB (choose its folder)"), true, place == Place::Usb);
    if (usb.isDirectory())
        menu.addItem (3, "Choose another USB folder...");
    menu.addItem (4, showFile.existsAsFile() ? "The show's folder: " + showFile.getParentDirectory().getFileName() : juce::String ("The show's folder (save the show first)"),
                  showFile.existsAsFile(), place == Place::ShowFolder);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&placeKey).withStandardItemHeight (sizes::kTouch).withMinimumWidth (240),
                        [safe = juce::Component::SafePointer<LibraryView> (this)] (int item)
                        {
                            if (safe == nullptr)
                                return;
                            if (item == 1)
                                safe->setPlace (Place::Library);
                            else if (item == 2)
                                safe->setPlace (Place::Usb);
                            else if (item == 3)
                                safe->chooseUsbFolder();
                            else if (item == 4)
                                safe->setPlace (Place::ShowFolder);
                        });
}

void LibraryView::visibilityChanged()
{
    if (isVisible())
    {
        refresh();
        startTimer (2000);
    }
    else
        stopTimer();
}

void LibraryView::setFilter (Filter f)
{
    filter = f;
    const auto keep = getFile (selected);
    refresh();
    selectFile (keep);
    for (auto* k : { &allKey, &scenesKey, &snippetsKey, &channelKey, &fxKey, &otherKey })
        k->refresh();
}

void LibraryView::refresh()
{
    slotChoice.refresh();
    const auto keep = getFile (selected);
    std::vector<Entry> found;
    const auto folder = getFolder();
    for (const auto f : { Filter::Scenes, Filter::Snippets, Filter::Channel, Filter::Fx, Filter::Other })
    {
        if ((filter != Filter::All && filter != f) || folder == juce::File())
            continue;
        const juce::String pattern (f == Filter::Other ? juce::String (extensionOf (f)) : juce::String ("*") + extensionOf (f));
        for (const auto& file : folder.findChildFiles (juce::File::findFiles, false, pattern))
        {
            Entry e { file, {}, {} };
            if (f == Filter::Other)
            {
                e.kind = file.hasFileExtension ("snap") ? "WING SNAPSHOT" : file.hasFileExtension ("show") ? "WING SHOW" : "CLIP";
                e.detail = juce::File::descriptionOfSizeInBytes (file.getSize()).toUpperCase();
            }
            else if (f == Filter::Scenes || f == Filter::Snippets)
            {
                const auto info = Show::readLibraryFile (file);
                e.kind = f == Filter::Scenes ? "SCENE" : "SNIPPET";
                e.detail = f == Filter::Scenes ? juce::String (info.count) + (info.count == 1 ? " SNIPPET" : " SNIPPETS")
                                               : juce::String (info.count) + (info.count == 1 ? " PARAMETER" : " PARAMETERS");
            }
            else
            {
                const auto info = Show::readPreset (file);
                e.kind = f == Filter::Channel ? "CHANNEL PRESET" : "FX PRESET";
                e.detail = info.detail.toUpperCase();
            }
            found.push_back (std::move (e));
        }
    }
    std::sort (found.begin(), found.end(), [] (const Entry& a, const Entry& b)
    {
        return a.file.getFileName().compareNatural (b.file.getFileName()) < 0;
    });
    // Repaint only when what is listed changed.
    juce::String now;
    for (const auto& e : found)
        now << e.file.getFullPathName() << e.detail << e.file.getLastModificationTime().toMilliseconds() << "\n";
    files = std::move (found);
    if (now != shown)
    {
        shown = now;
        selected = -1;
        selectFile (keep);
        resized();
        list->repaint();
    }
}

juce::File LibraryView::getFile (int index) const
{
    return juce::isPositiveAndBelow (index, (int) files.size()) ? files[(size_t) index].file : juce::File();
}

void LibraryView::select (int index)
{
    selected = juce::isPositiveAndBelow (index, (int) files.size()) ? index : -1;
    list->repaint();
}

void LibraryView::selectFile (const juce::File& file)
{
    int index = -1;
    for (int i = 0; i < (int) files.size(); ++i)
        if (files[(size_t) i].file == file)
            index = i;
    select (index);
}

void LibraryView::said (const juce::String& what)
{
    status = what;
    if (what.isNotEmpty())
        ctx.log.info ("Library: " + what);
    repaint (statusArea);
}

juce::String LibraryView::load()
{
    const auto file = getFile (selected);
    if (file == juce::File())
        return "Select a file";
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == Show::sceneFileExtension || ext == Show::snippetFileExtension)
    {
        juce::String error;
        const auto r = ctx.show.applyLibraryFile (file, error);
        if (error.isNotEmpty())
            return error;
        logRecall (ctx, file.getFileNameWithoutExtension(), r);
        return "Loaded " + file.getFileNameWithoutExtension() + (r.warnings.isEmpty() ? juce::String() : " (" + r.warnings.joinIntoString ("; ") + ")");
    }
    if (ext == Show::channelPresetExtension)
    {
        auto* strip = ctx.getSelectedStrip ? ctx.getSelectedStrip() : nullptr;
        if (strip == nullptr)
            return "Select the strip to load it onto";
        const auto r = ctx.show.loadChannelPreset (state::StripRef::of (*strip), file);
        return r.wasOk() ? "Loaded " + file.getFileNameWithoutExtension() + " onto " + strip->getLabel() : r.getErrorMessage();
    }
    if (ext == Show::fxPresetExtension)
    {
        const auto r = ctx.show.loadFxPreset (fxSlot, file);
        return r.wasOk() ? "Loaded " + file.getFileNameWithoutExtension() + " into FX " + juce::String (fxSlot + 1) : r.getErrorMessage();
    }
    if (isWingFile (file))
    {
        // As the WING surface's LIBRARY imports them: a snapshot onto the console, a show's snapshots as scenes.
        juce::String report;
        const bool show = file.hasFileExtension ("show");
        const auto r = show ? ctx.engine.getWing().importShow (ctx.show, file, report) : ctx.engine.getWing().importSnapshot (file, report);
        juce::StringArray lines;
        lines.addLines (report);
        lines.removeEmptyStrings();
        for (int i = 1; i < lines.size(); ++i)
            ctx.log.warning (file.getFileName() + ": " + lines[i].trim());
        if (ctx.structureChanged)
            ctx.structureChanged();
        if (r.failed())
            return file.getFileName() + ": " + (lines.isEmpty() ? r.getErrorMessage() : lines.joinIntoString ("; "));
        return (show ? "Imported the scenes of " : "Loaded ") + file.getFileNameWithoutExtension() + (lines.isEmpty() ? juce::String() : " (" + lines[0].trim() + ")");
    }
    if (Show::canAddToShow (file))
        return "A clip plays from the show: ADD TO SHOW makes it a scene";
    return "Sidecar can't load " + file.getFileName();
}

juce::String LibraryView::addToShow()
{
    const auto file = getFile (selected);
    if (file == juce::File())
        return "Select a file";
    if (isWingFile (file))
        return "LOAD brings a WING file in: a snapshot onto the console, a show's snapshots as scenes";
    auto* strip = ctx.getSelectedStrip ? ctx.getSelectedStrip() : nullptr;
    const bool channel = file.getFileExtension().toLowerCase() == Show::channelPresetExtension;
    if (channel && strip == nullptr)
        return "Select the strip the preset's scene loads onto";
    juce::String error;
    const int index = ctx.show.addItem (file, -1, fxSlot, strip != nullptr ? state::StripRef::of (*strip) : state::StripRef {}, error);
    if (index < 0)
        return error.isNotEmpty() ? error : "Couldn't add " + file.getFileName();
    return "Added " + file.getFileNameWithoutExtension() + " as scene " + juce::String (index + 1);
}

juce::String LibraryView::rename (const juce::String& newName)
{
    const auto file = getFile (selected);
    const auto legal = juce::File::createLegalFileName (newName.trim());
    if (file == juce::File() || legal.isEmpty())
        return "Select a file and give it a name";
    const auto to = file.getSiblingFile (legal + file.getFileExtension());
    if (to == file)
        return {};
    if (to.exists())
        return to.getFileName() + " is there already";
    if (! file.moveFileTo (to))
        return "Couldn't rename " + file.getFileName();
    refresh();
    selectFile (to);
    return "Renamed to " + to.getFileNameWithoutExtension();
}

juce::String LibraryView::remove()
{
    const auto file = getFile (selected);
    if (file == juce::File())
        return "Select a file";
    if (! file.moveToTrash() && ! file.deleteFile())
        return "Couldn't delete " + file.getFileName();
    refresh();
    return "Deleted " + file.getFileNameWithoutExtension();
}

juce::String LibraryView::saveScene()
{
    auto& show = ctx.show;
    const int current = show.getCurrentSceneIndex();
    const auto scene = current >= 0 ? show.getScene (current) : std::nullopt;
    if (! scene.has_value())
        return "Recall a scene first: SAVE SCENE writes the current one";
    const auto folder = getFolder();
    if (folder == juce::File())
        return place == Place::Usb ? "Choose the USB folder first" : "Save the show first";
    folder.createDirectory();
    const auto name = juce::File::createLegalFileName (scene->name.isNotEmpty() ? scene->name : "Scene " + juce::String (current + 1));
    const auto file = folder.getNonexistentChildFile (name, Show::sceneFileExtension, false);
    const auto r = show.exportScene (current, file);
    if (! r.wasOk())
        return r.getErrorMessage();
    refresh();
    selectFile (file);
    return "Saved scene " + juce::String (current + 1) + " as " + file.getFileNameWithoutExtension();
}

void LibraryView::paint (juce::Graphics& g)
{
    // The folder, its start dropped while it doesn't fit (its end says the most).
    g.setColour (theme.textDim);
    const auto font = type::font (type::kCaption, true);
    g.setFont (font);
    const auto sep = juce::File::getSeparatorString();
    const auto ellipsis = juce::String::fromUTF8 ("\xe2\x80\xa6");
    auto parts = juce::StringArray::fromTokens (getFolder().getFullPathName(), sep, {});
    auto path = parts.joinIntoString (sep);
    while (parts.size() > 1 && juce::GlyphArrangement::getStringWidth (font, path) > (float) folderArea.getWidth())
    {
        parts.remove (0);
        path = ellipsis + sep + parts.joinIntoString (sep);
    }
    g.drawText (path, folderArea, juce::Justification::centredRight);
    if (status.isNotEmpty())
    {
        g.setColour (theme.text);
        g.setFont (type::font (type::kLabel));
        g.drawFittedText (status, statusArea, juce::Justification::centredLeft, 1, 0.8f);
    }
}

void LibraryView::resized()
{
    auto area = getLocalBounds().reduced (sizes::kGap, sizes::kGapSmall);
    // The filters, the folder at their right.
    auto top = area.removeFromTop (sizes::kTouch);
    const int fw = juce::jmin (130, (top.getWidth() - 7 * sizes::kGapSmall - sizes::kGap) / 8);
    for (auto* k : { &allKey, &scenesKey, &snippetsKey, &channelKey, &fxKey, &otherKey })
    {
        k->setBounds (top.removeFromLeft (fw));
        top.removeFromLeft (sizes::kGapSmall);
    }
    top.removeFromLeft (sizes::kGap);
    placeKey.setBounds (top.removeFromLeft (juce::jmin (top.getWidth(), 180)));
    folderArea = top.withTrimmedLeft (sizes::kGap);
    area.removeFromTop (sizes::kGapSmall);
    // The keys for the file selected, the FX slot at their right.
    auto keys = area.removeFromTop (sizes::kTouch);
    const int kw = juce::jmin (150, (keys.getWidth() - 5 * sizes::kGapSmall) / 6);
    for (auto* k : { &loadKey, &addKey, &renameKey, &deleteKey, &saveSceneKey })
    {
        k->setBounds (keys.removeFromLeft (kw));
        keys.removeFromLeft (sizes::kGapSmall);
    }
    slotChoice.setBounds (keys.removeFromLeft (juce::jmin (keys.getWidth(), 200)));
    statusArea = area.removeFromTop (26);
    area.removeFromTop (sizes::kGapSmall);
    viewport.setBounds (area);
    list->setSize (viewport.getWidth() - viewport.getScrollBarThickness(),
                   juce::jmax (kRow * 2, (int) files.size() * (kRow + sizes::kGapSmall)));
}

} // namespace livedaw::ui::universal

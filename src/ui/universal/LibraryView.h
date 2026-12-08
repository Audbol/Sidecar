#pragma once

#include "ui/UiContext.h"
#include "ui/universal/ValueControls.h"
#include "ui/universal/Widgets.h"

#include <memory>

namespace livedaw::ui::universal
{

/** The LIBRARY view: the files in the Library folder (the WING surface's
    LIBRARY keeps them there too), as a list a filter narrows (ALL, SCENES,
    SNIPPETS, CHANNEL, FX), and keys for the one selected: LOAD puts a scene or
    snippet file onto the console, a channel preset onto the selected strip, an
    FX preset into the FX SLOT chosen; ADD TO SHOW makes it a scene of the show
    (a scene file is imported, the others become item scenes); RENAME; DELETE
    (to the bin, asking first). SAVE SCENE writes the show's current scene, with
    its snippets, as a scene file. What a key did shows under them. */
class LibraryView final : public juce::Component, private juce::Timer
{
public:
    LibraryView (UiContext&, const Theme&);
    ~LibraryView() override;

    enum class Filter
    {
        All,
        Scenes,
        Snippets,
        Channel,
        Fx,
        /** WING snapshots and shows (LOAD imports them) and audio clips (ADD TO SHOW). */
        Other
    };
    void setFilter (Filter);
    Filter getFilter() const noexcept { return filter; }

    /** Where the files are: the Library folder, the USB folder (the one the WING surface's LIBRARY USB
        uses, chosen once), or the folder of the show that is open. The FOLDER key's list. */
    enum class Place
    {
        Library,
        Usb,
        ShowFolder
    };
    /** USB without a folder chosen asks for one first (no dialog in a test run). */
    void setPlace (Place);
    Place getPlace() const noexcept { return place; }
    /** The folder listed (none: USB not chosen yet, or no show saved). */
    juce::File getFolder() const;
    /** USB's folder (kept in the app settings, shared with the WING surface's LIBRARY). */
    void setUsbFolder (const juce::File&);
    static constexpr const char* kUsbFolderSetting = "library.usbFolder";

    /** Reads the folder again (the timer does this every 2 s while shown). */
    void refresh();
    int getNumFiles() const noexcept { return (int) files.size(); }
    juce::File getFile (int index) const;
    int getSelected() const noexcept { return selected; }
    void select (int index);
    void selectFile (const juce::File&);

    // What the keys do (DELETE asks first; this doesn't). Each returns what it did.
    juce::String load();
    juce::String addToShow();
    juce::String rename (const juce::String& newName);
    juce::String remove();
    juce::String saveScene();
    juce::String getStatus() const { return status; }

    /** The FX slot an FX preset loads into (0-based). */
    int fxSlot = 0;

    ToggleKey allKey, scenesKey, snippetsKey, channelKey, fxKey, otherKey, placeKey;
    ToggleKey loadKey, addKey, renameKey, deleteKey, saveSceneKey;
    ChoiceBar slotChoice;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    class List;
    struct Entry
    {
        juce::File file;
        juce::String kind, detail;
    };
    void timerCallback() override { refresh(); }
    void said (const juce::String&);
    void showPlaceMenu();
    void chooseUsbFolder();
    static juce::String placeName (Place);

    UiContext& ctx;
    const Theme& theme;
    Filter filter = Filter::All;
    Place place = Place::Library;
    std::unique_ptr<juce::FileChooser> chooser;
    std::vector<Entry> files;
    int selected = -1;
    juce::String status, shown;
    juce::Rectangle<int> statusArea, folderArea;
    std::unique_ptr<List> list;
    juce::Viewport viewport;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LibraryView)
};

} // namespace livedaw::ui::universal

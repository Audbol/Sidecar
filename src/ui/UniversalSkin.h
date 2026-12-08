#pragma once

#include "ui/Skin.h"
#include "ui/UiContext.h"
#include "ui/universal/ControlsView.h"
#include "ui/universal/FxRackView.h"
#include "ui/universal/Inspector.h"
#include "ui/universal/LibraryView.h"
#include "ui/universal/MixerView.h"
#include "ui/universal/MonitorView.h"
#include "ui/universal/RecorderView.h"
#include "ui/universal/RoutingView.h"
#include "ui/universal/ScenesView.h"
#include "ui/universal/ScreenTheme.h"
#include "ui/universal/SetupView.h"

#include <array>
#include <optional>

namespace livedaw::ui
{

/** The Universal Mixer's interface (docs/UNIVERSAL_MIXER.md, Phase 2), a
    preview while it is being built: a top bar (the console it runs, DSP load
    and the time, the show and its SHOW menu: NEW, OPEN, SAVE, SAVE AS; the way
    back to the console's surface; MENU: the theme, dark or light, the views,
    the show's and the scenes' commands that a narrow window has no key for,
    JUMP) and a row of the view keys (MIXER, ROUTING, FX
    RACK, MONITORING, SCENES, LIBRARY, RECORDER, CONTROLS, SETUP) with what a show
    needs at any moment beside them (the current scene with PREV and GO NEXT, CLR
    SOLO, DIM, TALK A and B), over the view shown, with the inspector of the
    selected strip beside it (src/ui/universal).

    The keyboard (skinKeyPressed): Ctrl+J opens the MIXER view's JUMP list from
    any view; in the MIXER view / opens it too, Page Up / Page Down step
    through the banks, Home / End go to the first and last, Left / Right
    select the strip before or after the selected one.

    Section windows (issue #25): every view but the MIXER, and the inspector,
    can be put in a window of its own, to place on another screen (a view
    key's right-click or long press, MENU > Windows, Shift+F2 to F9). Its key
    then brings that window forward; closing the window puts the view back.
    Where each window is, and that it is open, are app settings: the windows
    come back with the skin (after a theme change, a swap of interface, a
    restart). */
class UniversalSkin final : public Skin, private juce::Timer
{
public:
    explicit UniversalSkin (UiContext&);
    ~UniversalSkin() override;

    /** The header: two rows (title, connection and views; the strips' controls or the show's details,
        with what a show needs), the second one can be put away. */
    int headerHeight() const noexcept { return universal::sizes::kTopBar + (row2Shown ? universal::sizes::kFilterBar : 0); }
    bool isSecondRowShown() const noexcept { return row2Shown; }
    void setSecondRowShown (bool);
    /** The way back: the key's text, the console it names, and what it does (a surface now; a real
        console that the Universal Mixer controls later). */
    void setBackTarget (const juce::String& keyText, const juce::String& consoleName, std::function<void()> go);
    universal::ToggleKey& getBackKey() noexcept { return wingKey; }
    universal::ToggleKey& getConnectKey() noexcept { return connectKey; }
    /** The console shown in the header's connection place: LOCAL, or a real console's name, CONNECTED or OFFLINE. */
    struct Connection
    {
        juce::String console;
        bool remote = false, connected = false;
        /** Its status word (OFFLINE, CONNECTING, CONNECTED, LOST). */
        juce::String status;
    };
    void setConnection (const Connection&);

    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshAll() override;
    void selectionChanged() override;

    enum class View
    {
        Mixer,
        Routing,
        Fx,
        Monitoring,
        Scenes,
        Library,
        Recorder,
        Setup,
        Controls
    };
    void showView (View);
    View getView() const noexcept { return view; }

    /** The parts that can have a window of their own: every view but the MIXER, and the inspector. */
    enum class Section
    {
        Routing,
        Fx,
        Monitoring,
        Scenes,
        Library,
        Recorder,
        Controls,
        Setup,
        Inspector
    };
    static constexpr int kNumSections = (int) Section::Inspector + 1;
    /** The section a view is (none for the MIXER). */
    static std::optional<Section> sectionOf (View) noexcept;
    static juce::String sectionTitle (Section);
    bool isDetached (Section s) const noexcept { return sectionWindows[(size_t) s] != nullptr; }
    /** Puts the section in a window of its own (on another screen, the first time, if there is
        one; else where it was last), or back into this one. */
    void setDetached (Section, bool detached);
    /** Its window while it has one. */
    juce::DocumentWindow* getSectionWindow (Section s) const noexcept;

    universal::MixerView& getMixer() noexcept { return mixer; }
    universal::RoutingView& getRouting() noexcept { return routingView; }
    universal::FxRackView& getFxRack() noexcept { return fxRack; }
    universal::MonitorView& getMonitoring() noexcept { return monitoring; }
    universal::ScenesView& getScenes() noexcept { return scenes; }
    universal::LibraryView& getLibrary() noexcept { return library; }
    universal::RecorderView& getRecorder() noexcept { return recorder; }
    universal::SetupView& getSetup() noexcept { return setup; }
    universal::ControlsView& getControls() noexcept { return controls; }
    void sendsOnFaderChanged() override { mixer.sendsOnFaderChanged(); }
    void customControlsChanged() override { controls.refresh(); }
    void showChanged() override
    {
        scenes.refresh();
        repaint(); // the show's name
    }
    universal::Inspector& getInspector() noexcept { return inspector; }
    bool isInspectorOpen() const noexcept { return inspectorOpen; }
    /** The selected strip shows in one place: the MIXER's CHANNEL panel while it is on (and the view
        tall enough for it), else the inspector. The inspector still opens when asked for a block
        (a card's EDIT, a strip's overview), and its own window always shows the strip. */
    bool isChannelPanelHome() const;
    /** The show's name in the top bar (its file's, or UNTITLED SHOW). */
    juce::String getShowTitle() const;
    /** The SHOW menu's items, as its key offers them: 1 NEW, 2 OPEN, 3 SAVE, 4 SAVE AS. */
    void runShowCommand (int item);
    universal::ToggleKey& getShowKey() noexcept { return showKey; }
    /** Where the WING pop-ups for anything here open (over all of it, in this theme). */
    juce::Component& getPopupLayer() noexcept { return popupLayer; }

    /** The theme its views are drawn in (the app setting's when it was made). */
    const universal::Theme& getTheme() const noexcept { return theme; }
    /** Keeps the theme in the app settings and has the window make the skin again in it
        (a view takes its theme when it is made). */
    void setLightTheme (bool light);
    /** Keeps `look` in the app settings and, if it is another one, has the window make the skin again. */
    void setLook (universal::Theme::Look look);
    /** MENU's items. 1-4 are the SHOW menu's. MENU holds what has no key, and an action whose key
        isn't on screen now (a narrow window, the second row put away, another view): each in one
        place at a time. The views are the tabs, or VIEW when the window is too narrow for them. */
    enum MenuItem
    {
        kMenuTheme = 10, // + the look (Theme::Look): 10 to 15
        kMenuThemeDark = 10,  // Flagship Black
        kMenuThemeLight = 11, // Brushed Silver
        kMenuConsoleTheme = 100, // + the console's look (0 to 9)
        kMenuView = 20, // + the view (View)
        kMenuPreviousScene = 40,
        kMenuNextScene = 41,
        kMenuClearSolo = 42,
        kMenuDim = 43,
        kMenuJump = 50,
        kMenuUndo = 51,
        kMenuRedo = 52,
        kMenuShortcuts = 53,
        kMenuStripWidth = 54, // + 0 narrow, 1 normal, 2 wide
        kMenuResetStrips = 57,
        kMenuHeader = 58,
        kMenuLock = 59,
        kMenuWindow = 70, // + the section (Section): 70 to 78
        kMenuDockAll = 80
    };
    juce::PopupMenu buildMenu();
    void runMenuCommand (int item);
    universal::ToggleKey& getMenuKey() noexcept { return menuKey; }
    /** The views in one key (named after the one shown), in place of the tabs in a narrow window. */
    universal::ToggleKey& getViewKey() noexcept { return viewKey; }
    bool areViewTabsFolded() const noexcept { return viewKey.isVisible(); }
    /** The lines between the second row's groups (x; empty when the row is put away). */
    std::vector<int> getRowDividers() const;
    bool skinKeyPressed (const juce::KeyPress&) override;
    /** The mix's undo and redo. */
    universal::MixerHistory& getHistory() noexcept { return history; }
    void showShortcuts();

    /** The console lock (MENU > Lock the console, Ctrl+L): the controls here and in the section windows
        can't be touched (the meters and the time still show through), the keyboard does nothing, and the
        console, its remotes and the show carry on. UNLOCK, held for two seconds, unlocks. */
    void setLocked (bool);
    bool isLocked() const noexcept { return locked; }
    /** The lock's UNLOCK, as holding it does (the tests). */
    void unlockNow() { setLocked (false); }

    /** What a show needs at any moment, beside the view keys. */
    universal::ToggleKey prevSceneKey, nextSceneKey, clearSoloKey, dimKey, talkAKey, talkBKey;
    /** The current scene as shown beside the keys ("3  Song 1"; empty: none). */
    juce::String getSceneReadout() const;

private:
    class LockOverlay;
    class SectionWindow;
    bool locked = false;
    std::unique_ptr<LockOverlay> lockOverlay;
    juce::Component& sectionComponent (Section) noexcept;
    /** The settings key holding a section's window (its place and size; absent: not open). */
    static juce::String sectionSetting (Section);
    /** A view key's right-click or long press: its window. */
    void showSectionMenu (Section, juce::Component& target);
    juce::uint32 sectionMenuAt = 0; // when the window menu opened: the key's click that follows is the menu's
    void timerCallback() override;
    juce::String shownScene, shownStatus;
    juce::Rectangle<int> sceneArea, statusArea;
    bool talkHeld[2] { false, false };
    UiContext& ctx;
    const universal::Theme& theme;
    universal::ToggleKey wingKey, showKey, menuKey, connectKey, viewKey;
    void showViewMenu();
    /** True if `key` is shown on this window now (it and every parent up to the skin visible). */
    bool keyOnScreen (const juce::Component& key) const;
    std::vector<int> sceneDividers; // the second row's lines right of the strips' keys
    RemoteSession::State shownRemote = RemoteSession::State::Offline;
    void layoutSecondRow();
    juce::String backName;
    Connection connection;
    bool row2Shown = true;
    juce::Rectangle<int> titleArea, infoArea, mixerKeysArea;
    // Before the keys, so they outlive them: the keys' right-click and long press (section windows).
    std::vector<std::unique_ptr<juce::MouseListener>> keyGestures;
    std::vector<std::unique_ptr<universal::ToggleKey>> viewKeys;
    universal::MixerView mixer;
    universal::RoutingView routingView;
    universal::FxRackView fxRack;
    universal::MonitorView monitoring;
    universal::ScenesView scenes;
    universal::LibraryView library;
    universal::RecorderView recorder;
    universal::SetupView setup;
    universal::ControlsView controls;
    View view = View::Mixer;
    universal::Inspector inspector;
    universal::OutputBridge bridge;
    universal::MixerHistory history;
    bool inspectorOpen = false;
    bool inspectorDismissed = false; // its CLOSE: shut until the next selection
    bool homeWasPanel = false;       // isChannelPanelHome() when last laid out
    /** Opens or closes the inspector after where the selected strip shows (isChannelPanelHome). */
    void applyStripHome();
    /** The strips' scroll to go back to once the skin has its size (-1: none). */
    int restoreScrollX = -1;
    juce::String summary, summaryShort;
    /** The WING pop-ups for anything here, in this theme (ScreenTheme.h). */
    universal::PopupLayer popupLayer { theme };
    // Last, so they go before the views they hold.
    std::array<std::unique_ptr<SectionWindow>, kNumSections> sectionWindows;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UniversalSkin)
};

} // namespace livedaw::ui

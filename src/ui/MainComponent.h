#pragma once

#include "daw/Session.h"
#include "engine/MidiRemote.h"
#include "engine/Updater.h"
#include "ui/LookAndFeel.h"
#include "ui/MeterBank.h"
#include "ui/PluginPictures.h"
#include "ui/Skin.h"
#include "ui/SurfaceParts.h"
#include "ui/UiContext.h"

#include <juce_audio_utils/juce_audio_utils.h>

namespace livedaw::ui
{

class DawEditor;
class PluginChainWindow;
class PluginOverviewWindow;
class WebMirror;

/** The window: the shell around one of the interfaces (skins) over the
    console: the WING surface (WingSurface, the default) or the Universal Mixer
    (UniversalSkin, a preview while Phase 2 of docs/UNIVERSAL_MIXER.md is under
    way), switched live (SETUP > GENERAL > INTERFACE). The shell owns what both
    share: the engine, the show and its files, the selection, the solo system,
    the plugin windows, the recorder and the multitrack editor (which can take
    the whole window: Ctrl+E, EDIT on the recorder screen, the surface's DAW
    key), the MIDI and web remotes, full screen (F11) and the start-up notice. */
class MainComponent final : public juce::Component
{
public:
    MainComponent (juce::AudioDeviceManager&, MixerEngine&, PluginHost&, Show&, EventLog&, juce::PropertiesFile&);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void focusGained (FocusChangeType) override;

    /** What the window has at `p` (here) while the skin's top bar is the title bar
        (windowchrome): the skin's answer, or the client area where something over
        the skin (a pop-up, the editor) takes the click. Called by the main window. */
    juce::Component::WindowControlKind windowControlAt (juce::Point<float> p) const;

    /** File the show was last opened from / saved to. */
    juce::File getShowFile() const { return showFile; }
    void setShowFile (const juce::File& f) { showFile = f; updateTitle(); }

    /** Reloads `file` (used by safe-mode recovery). */
    juce::Result reloadShow (const juce::File& file, bool loadPlugins);

    /** The start-up notice (about the project and how it differs from a
        WING), unless it was turned off for this version. */
    /** The start-up notice (unless turned off for this version), then the offer of a
        newer release an earlier check found (ui/UpdateFlow.h); `then` runs once both are
        answered, or straight away if neither is shown. */
    void showStartupNotice (std::function<void()> then = {});

    /** The start-up check for a newer release, if it is due (engine/Updater.h): in the
        background; what it finds is offered at the next start. */
    void checkForUpdatesIfDue();

    /** The window Sidecar opens with (ui/MixerChooser.h). `canContinue`: the
        autosave restored a console. `beforeFresh` runs before a chosen mixer
        replaces the console; `done` when the window has closed. */
    void showMixerChooser (bool canContinue, std::function<void()> beforeFresh, std::function<void()> done);

    /** A fresh console of `kind`: the console and scenes cleared, its surface shown. A plug-in host has
        `hostChannels` channels (16, 32 or 64). */
    void startFresh (InterfaceKind kind, int hostChannels = 16);
    /** The plug-in host's size: a list of 16, 32 and 64 channels, then `then` gets the one chosen. */
    void choosePluginHostSize (std::function<void (int)> then);

    /** Where `kind`'s setup is kept while Sidecar runs another console (issue #25). */
    static juce::File keptConsoleFile (InterfaceKind kind);
    /** The console the engine is now (the Universal Mixer's for its own profile). */
    InterfaceKind runningConsole() const;
    /** Keeps the running console's setup, for when it's picked again. */
    void keepConsole();
    /** Keeps the running console and brings back `kind`'s kept setup, its surface shown. */
    void pickUpConsole (InterfaceKind kind, bool save);
    /** The recorder's session (the soak test records through it, as the recorder screen does). */
    daw::Session& getRecordingSession() noexcept { return *recording; }
    /** What the pages and the plug-in menus act through (the soak test loads plug-ins with it). */
    UiContext& getUiContext() noexcept { return ctx; }

    /** Full screen (F11): the window covers the screen without its title bar
        (kiosk mode). Works together with the screen-only mode (F10). */
    void setFullScreen (bool);
    bool isFullScreen() const noexcept { return fullScreen; }
    /** The window's state from before full screen (what to save and restore). */
    juce::String getWindowStateBeforeFullScreen() const { return windowStateBeforeFullScreen; }

private:
    /** The window less the skin's top bar while that is the title bar (windowchrome): where the editor and the mixer chooser go. */
    juce::Rectangle<int> underTitleBar() const;
    class SoloWatcher;

    /** setInterface skips offering a kept console (A FRESH one was chosen). */
    bool makingFreshConsole = false;
    /** keepConsole does nothing (nothing is running that should be kept). */
    bool consoleKeptAlready = false;

    void selectStrip (Strip*);
    Strip* getSelectedStrip() const;
    void refreshAll();
    /** Shows the console model (ctx.consoleModel; saved in the app settings with
        `save`): the layers, the WING remote's identity, the surface. */
    void applyConsoleModel (ConsoleModel model, bool save);
    /** Shows `kind`'s skin (saved in the app settings with `save`). The WING
        surface on a console that isn't a WING offers to make it a WING first. */
    void setInterface (InterfaceKind kind, bool save);
    /** The console is a WING as far as the WING surface goes: the WING's aux,
        mains, matrices, DCAs and mute groups (channels, buses and FX slots grow). */
    bool isWingConsole() const;

    void showPluginScanner();
    /** The plugin overview (a window of its own): opens it, or brings it to the front. */
    void showPluginOverview();
    /** CAPTURE ALL (ctx.capturePluginPictures): the next slot of captureQueue. */
    void captureNextPluginPicture();
    /** Forgets the pictures of plugins no longer in an FX slot. */
    void prunePluginPictures();
    void openPluginEditor (int slot);
    void closePluginWindowsFor (juce::AudioProcessor*);
    void closeAllPluginWindows();

    /** Remote control of a real X32 (CONNECT / DISCONNECT keys of the Universal Mixer and the X32 surface).
        The address is asked for and remembered; the local show is saved to a recovery file first and
        brought back by endRemote; this computer's audio is off meanwhile and local scene recall refused. */
    void connectRemote();
    void startRemote (const juce::String& ip);
    void endRemote (bool announce);
    bool isRemoteActive() const { return engine.getRemoteSession().isActive(); }
    /** True (after a warning) when a console-wide change is asked for while a console is controlled. */
    bool refuseWhileRemote (const juce::String& title);
    juce::File remoteRestoreFile, remoteRestoreShowFile;

    void newShow();
    void openShow();
    void openShowFile (const juce::File&);
    /** The WING's LIBRARY: CREATE, OPEN (the scenes only) and CLOSE, the console left as it is. */
    void createShow (const juce::File&);
    void openShowScenes (const juce::File&);
    void closeShow();
    void saveShowTo (juce::File);
    void saveShow (bool saveAs);
    void updateTitle();

    /** The multitrack editor in place of the console view, or back. */
    void showEditor (bool);
    /** Reopens the last recording project (offering its autosave). */
    void openLastProject();
    /** Runs the console's remote protocols (its profile's): makes its MIDI protocol
        if it changed, and restarts the WING remote's servers if their set did. */
    void syncRemotes();

    MixerEngine& engine;
    Show& show;
    EventLog& log;
    juce::PropertiesFile& settings;
    MeterBank meterBank;
    UiContext ctx;
    /** Before the skins, whose SETUP pages listen to it (ctx.updater). */
    std::unique_ptr<updates::Updater> updater;
    std::unique_ptr<daw::Session> recording;
    std::unique_ptr<cc::Assignments> customControlAssignments;
    std::unique_ptr<MidiProtocol> midi; // the console's MIDI protocol (the WING's: MIDI and DAW remote control)
    std::unique_ptr<WebMirror> webMirror;   // the web remote (screen mirror)
    std::unique_ptr<DawEditor> editor;
    bool editorShown = false;
    bool fullScreen = false;
    juce::String windowStateBeforeFullScreen;
    juce::uint32 lastFullScreenSwitch = 0;

    ConsoleLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltips { this };

    state::StripRef selected;
    bool hasSelection = false;

    /** The interface over the console (WingSurface or UniversalSkin). */
    std::unique_ptr<Skin> skin;
    /** The engine's structure version when the surface was last bound to its strips. A show
        load, import or clear resyncs the strips before it tells of the change, and a surface
        still bound to strips that are gone would draw them: it hears of it once bound again. */
    int skinStructureVersion = -1;
    bool skinRebindPending = false;
    /** A tablet: the surface one part at a time, and the bar that picks it (over the skin). */
    SurfaceParts surfaceParts;
    /** The window Sidecar opens with, over everything while it is open. */
    std::unique_ptr<juce::Component> mixerChooserWindow;
    std::unique_ptr<SoloWatcher> soloWatcher;

    juce::OwnedArray<PluginChainWindow> pluginWindows;
    std::unique_ptr<juce::DocumentWindow> scannerWindow;
    std::unique_ptr<PluginOverviewWindow> pluginOverview;
    PluginPictures pluginPictures; // the plugins' editor pictures (the overview shows them)
    /** CAPTURE ALL: the slots still to picture, and how many there were. */
    std::vector<int> captureQueue;
    int captureTotal = 0;
    static constexpr int kCaptureWaitMs = 1200;
    std::function<void (int, int)> captureProgress;
    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::File showFile;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace livedaw::ui

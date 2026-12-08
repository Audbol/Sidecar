#pragma once

#include "engine/ConsoleModel.h"
#include "engine/EventLog.h"
#include "engine/MixerEngine.h"
#include "engine/PluginHost.h"
#include "engine/Show.h"
#include "ui/Icons.h"
#include "ui/MeterBank.h"
#include "ui/RoutingGroups.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>

namespace livedaw::daw
{
class Session;
}

namespace livedaw
{
class MidiRemote;
class MidiProtocol;
}

namespace livedaw::updates
{
class Updater;
}

namespace livedaw::ui
{

/** Plug-ins (VST3, AU, LV2), the PLUGIN HOST and the plug-in sandbox. None on Android, whose
    build hosts no plug-ins: there the app doesn't offer them (a show from a computer keeps its
    plug-in slots, shown empty). */
#if JUCE_ANDROID
inline constexpr bool kHasPlugins = false;
#else
inline constexpr bool kHasPlugins = true;
#endif

struct KnobBinding;
class WebMirror;
class PluginPictures;

namespace cc
{
    class Assignments;
}

/** The main display's screens: the seven keys left of the WING's display, then
    the VIEW screens the fader sections' VIEW keys open (manual 5.7-5.11). */
enum class Screen
{
    Home,
    Effects,
    Meters,
    Routing,
    Setup,
    Library,
    Utility,
    Overview,
    Faders,
    Sends,
    Config,
    MuteGroups,
    Recorder,    // the WING-LIVE style recorder (the status bar's LIVE card icon)
    UsbRecorder  // the USB recorder / player (the status bar's USB icon, monitoring VIEW held)
};

/** The window's interfaces over the console (docs/UNIVERSAL_MIXER.md, Phase 2):
    the WING surface (the default) and the Universal Mixer (a preview while Phase 2
    is under way). An app setting (SETUP > GENERAL > INTERFACE). */
enum class InterfaceKind
{
    Wing,
    Universal,
    /** The X32 surface (an X32 console's skin). */
    X32,
    /** The ProMix 01 surface (a ProMix 01 console's skin). */
    ProMix,
    /** The 02R surface (an 02R console's skin). */
    Yamaha02R,
    /** The SQ-5 surface (an Allen & Heath SQ-5 console's skin). */
    Sq5,
    /** The 01V surface (a Yamaha 01V console's skin). */
    Yamaha01V,
    /** An Allen & Heath dLive console: its own surface (a C1500's layout). */
    DLive,
    /** A Yamaha DM2000 console: its own surface. */
    Dm2000,
    /** A Midas PRO2 console: its own surface. */
    Pro2,
    /** A XENYX Q1202USB: its own surface. */
    Xenyx1202,
    /** The plug-in host: the Universal Mixer shows it until it has a surface of its own. */
    PluginHost
};

/** The HOME screen's tabs for the selected strip: the overview group
    (OVERVIEW, ICON/COLOR, NAME, TAGS) and the processing blocks. */
enum class HomeTab
{
    Home,
    Icon,
    Tags,
    Input,
    Filter,
    Gate,
    Eq,
    Dynamics,
    PreInsert,
    PostInsert,
    Main,
    Sends,
    Name,
    /** Sidecar's own: the strip's whole chain, with the blocks and taps the
        Universal Mixer added (the console's screens don't show those). */
    Chain
};

/** What the views share: the engine, the show, app-level actions, the
    selected strip and the Sends-on-Fader state. Message thread only. */
struct UiContext
{
    UiContext (MixerEngine& e, PluginHost& h, Show& s, EventLog& l, juce::AudioDeviceManager& dm, juce::PropertiesFile& p, MeterBank& m)
        : engine (e), host (h), show (s), log (l), deviceManager (dm), settings (p), meters (m)
    {
    }

    MixerEngine& engine;
    PluginHost& host;
    Show& show;
    EventLog& log;
    juce::AudioDeviceManager& deviceManager;
    juce::PropertiesFile& settings;
    MeterBank& meters;
    /** The updater (engine/Updater.h; the window owns it): SETUP > SIDECAR > UPDATES and the
        Universal Mixer's PREFERENCES. Null where there is none (the tests). */
    updates::Updater* updater = nullptr;

    // Selection (one SELECT at a time). The strip may disappear: resolve every time.
    std::function<void (Strip*)> selectStrip;
    std::function<Strip*()> getSelectedStrip;

    // Remote control of a real console (the X32's; engine/RemoteSession.h): the session's state, and the
    // actions of the CONNECT and DISCONNECT keys (the first asks for the address and what happens to the
    // local show). Set by the main component.
    std::function<RemoteSession::Info()> remoteInfo;
    std::function<void()> remoteConnect, remoteDisconnect;

    // Navigation
    std::function<void (Screen)> showScreen;
    std::function<void (HomeTab)> showHomeTab;

    // FX slots / plugins
    std::function<void (int slot)> openPluginEditor;
    /** Opens FX slot `slot` on the EFFECTS screen's device editor. */
    std::function<void (int slot)> editFx;
    /** ROUTING > OUTPUTS on FX slot `slot`'s FX SEND (the outboard insert's SEND). */
    std::function<void (int slot)> showFxSendOutputs;
    /** ROUTING's CHANNELS (0), SOURCES (1) or OUTPUTS (2) tab (a GLOBAL PAGE key). */
    std::function<void (int tab)> showRoutingTab;
    std::function<void (juce::AudioProcessor*)> pluginRemoved;
    /** Opens the PLUGIN HOST rack of plug-in block `uid` of a strip as a panel over the Universal Mixer (set by the
        Universal Mixer's view; empty while none is shown). */
    std::function<void (Strip&, int uid)> openHostRack;
    std::function<void()> showPluginScanner;
    /** The plugin overview window (every FX slot's plugins, PluginOverviewWindow): opens it, or brings it to the front. */
    std::function<void()> showPluginOverview;
    /** The plugins' editor pictures (the overview shows them; the plugin windows take them). */
    PluginPictures* pluginPictures = nullptr;
    /** CAPTURE ALL: opens each FX slot's plugin window in turn long enough to picture its
        plugins, closing the ones it opened; `progress` (done, total) after each, done == total at the end. */
    std::function<void (std::function<void (int done, int total)> progress)> capturePluginPictures;

    // Structure and fader banks: call after changes so the surface rebuilds.
    std::function<void()> structureChanged;
    std::function<void()> layersChanged;

    // Show files
    std::function<void()> newShow, openShow;
    std::function<void (bool saveAs)> saveShow;
    /** The open show's file (none until it's saved or opened). */
    std::function<juce::File()> getShowFile;
    /** The LIBRARY's file list: open a show file, save the show as a file. */
    std::function<void (const juce::File&)> openShowFile, saveShowTo;
    /** The WING's LIBRARY (issue #31), where a show is a list of scenes, not a console state:
        CREATE a show file with no scenes, OPEN a show file's scenes, CLOSE the show. Each
        leaves the console as it is. */
    std::function<void (const juce::File&)> createShow, openShowScenes;
    std::function<void()> closeShow;
    /** A show file was renamed in the LIBRARY (the open show follows it). */
    std::function<void (const juce::File& from, const juce::File& to)> showFileRenamed;

    /** Sends on Fader (SOF FLIP): with a bus selected the input faders show their
        sends to it; with an input selected the bus faders show its sends. */
    bool sendsOnFader = false;
    std::function<void()> sofChanged;
    /** ALTERNATIVE SOF MODE: the strip whose SELECT was held stays the SOF
        strip whatever is selected afterwards (nullopt: the selected strip). */
    std::optional<state::StripRef> sofDestination;

    /** The screen the main display shows (the VIEW keys light while theirs is up). */
    std::function<Screen()> getScreen;
    /** The fader section whose VIEW key opened the current VIEW screen
        (OVERVIEW / CONFIG show that section). */
    LayerSet::Section viewSection = LayerSet::Left;
    /** Brings `fader` onto a section: selects the layer key holding it and
        scrolls it into view. */
    std::function<void (LayerSet::Section, const state::FaderRef&)> revealFader;

    // Shortcuts (manual chapter 10)
    /** Saves the main display as a PNG in Documents/Sidecar/screens (on the
        console: hold CLR SOLO, press UTILITY). */
    std::function<void()> takeScreenshot;
    /** Surface lock (manual chapter 10: hold HOME, with any other keys beside
        the display as the password; `held` is their SurfaceLock::code): locks,
        or unlocks with the same keys. Locked, the surface and the touchscreen
        ignore input; only the keys beside the display stay live. */
    std::function<void (const juce::String& held)> holdHomeLock;
    std::function<bool()> isSurfaceLocked;

    // Multitrack recording: the session the recorder screen, the editor and
    // the surface's MULTI TRANSP keys share (owned by the main component).
    daw::Session* recording = nullptr;
    /** Shows the multitrack editor in place of the console (false: back). */
    std::function<void (bool)> showEditor;
    std::function<bool()> isEditorShown;
    /** Only the main display (its screen keys, screen, knobs and right-hand
        column), as large as the window allows (F10, the maximize key under the
        display's right column); false: the whole surface again. */
    std::function<void (bool)> setScreenMaximized;
    std::function<bool()> isScreenMaximized;

    // Set by the SETUP page while it exists.
    /** Opens SETUP on a tab (0 GENERAL, 1 AUDIO, 2 SURFACE, 3 REMOTE, 4 DAW,
        5 SIDECAR; setupLogTab: SIDECAR's LOG, setupUpdatesTab: its UPDATES): the status
        bar's chips tile opens AUDIO. */
    std::function<void (int tab)> showSetupTab;
    /** showSetupTab's numbers for SIDECAR's LOG and UPDATES (past the tabs: 0 GENERAL ... 5 SIDECAR). */
    static constexpr int setupLogTab = 6, setupUpdatesTab = 7;
    /** Opens CUSTOM CONTROLS (CC EDIT) on SETUP, at a layer when >= 0 (SETUP
        pressed twice, the CC section's VIEW key). */
    std::function<void (int layer)> showCustomControls;
    /** Opens the MONITORS screen on SETUP (its MONITORS key, the monitoring VIEW key). */
    std::function<void()> showMonitors;
    /** A custom control's OVERVIEW PAGE: the OVERVIEW screen of area `area`
        (the WING's L, C, R, CMPCT, RCK, EXT, VRT) on bank `bank` (0-based:
        the section's layer keys 0-6, its fixed banks from 8). Set by the
        main component. */
    std::function<void (int area, int bank)> showOverviewPage;

    /** The WING COMPACT's DCA assignment (WING manual 4.2 p. 16: a DCA key
        pressed, the main fader section's SELECT held, then the channels'
        SELECT keys): the DCA (0-15) the SELECT keys assign to while the main
        SELECT is held, else -1. Set by the COMPACT's key section. */
    int compactDcaAssign = -1;

    /** The CC section's cursor keys and wheel with USE CRSR/WHEEL on: the main
        display moves its focus frame (dx, dy) or turns the focused control.
        Set by the main display (the focus model). */
    std::function<void (int dx, int dy)> moveScreenFocus;
    std::function<void (int steps)> turnScreenFocus;

    /** TOUCH FADER SELECT: an on-screen fader that was touched becomes the
        target of the knob right of the display (set by the main display). */
    std::function<void (const KnobBinding&, juce::Component* target)> setFineTarget;

    /** The custom control assignments of the show (owned by the main component). */
    cc::Assignments* customControls = nullptr;
    /** After the assignments or the custom control layer changed: the CC section redraws. */
    std::function<void()> customControlsChanged;

    /** MIDI remote control and DAW remote control (owned by the main component;
        SETUP > REMOTE and DAW, the surface's DAW key). */
    MidiRemote* midi = nullptr;
    /** The console's MIDI protocol whatever the console (the X32's: its
        display's SETUP > remote), or nullptr. Owned by the main component. */
    MidiProtocol* consoleMidi = nullptr;

    /** The web remote's screen mirror and its server (owned by the main
        component; SETUP > REMOTE). */
    WebMirror* web = nullptr;

    /** The console model the surface shows (SETUP > GENERAL > CONSOLE; set by
        the main component from the app settings). */
    ConsoleModel consoleModel = ConsoleModel::Full;
    /** Switches the model: saves it and lays the surface out again. */
    std::function<void (ConsoleModel)> setConsoleModel;

    /** The interface the window shows (the main component sets it from the app settings). */
    InterfaceKind interfaceKind = InterfaceKind::Wing;
    /** Where you were on the Universal Mixer (its view, the MIXER filter and scroll), kept while a
        console's surface is shown, so the swap back returns to it; and when the skin is made again
        in another theme. */
    struct UniversalMemory
    {
        int view = 0, filter = -1, scrollX = 0;
        /** The MIXER's user layer (empty: none), and each view's page (its Page or Filter; 0: the first). */
        juce::String layer;
        int routingPage = 0, scenesPage = 0, libraryFilter = 0, recorderPage = 0, setupPage = 0, inspectorPage = 0;
        bool controlsEditor = false;
    } universalMemory;
    /** Switches the interface: saves it and replaces the window's skin (the WING
        surface on a console that isn't a WING asks first). */
    std::function<void (InterfaceKind)> setInterface;
};

/** SETUP settings that the status bar, the surface and the pages share. */
namespace uiprefs
{
    constexpr const char* clock24 = "ui.clock24";       // bool, default true (SETUP > GENERAL > TIME)
    constexpr const char* dateFormat = "ui.dateFormat"; // "YYYY-MM-DD" (default) or "DD-MM-YYYY" (DATE)
    /** SETUP > GENERAL > FX SLOTS: the FX slots in use (16, the WING's, to kMaxFx). A show
        that uses more brings them along (for that run). */
    constexpr const char* fxSlots = "setup.fxSlots";

    inline bool use24h (juce::PropertiesFile& s) { return s.getBoolValue (clock24, true); }
    inline bool dayFirst (juce::PropertiesFile& s) { return s.getValue (dateFormat, "YYYY-MM-DD") == "DD-MM-YYYY"; }

    /** "16:51:19", or "4:51:19 PM" in 12-hour mode. */
    inline juce::String formatTime (juce::PropertiesFile& s, juce::Time t)
    {
        if (use24h (s))
            return t.formatted ("%H:%M:%S");
        const int h = t.getHours() % 12;
        return juce::String (h == 0 ? 12 : h) + t.formatted (":%M:%S ") + (t.getHours() < 12 ? "AM" : "PM");
    }

    inline juce::String formatDate (juce::PropertiesFile& s, juce::Time t) { return t.formatted (dayFirst (s) ? "%d-%m-%Y" : "%Y-%m-%d"); }

    // The window (MainComponent).
    constexpr const char* screenMaximized = "ui.screenMaximized";   // bool: only the main display (F10)
    constexpr const char* surfaceParts = "ui.surfaceParts";         // bool: one part of the surface at a time (default on a tablet)
    constexpr const char* dliveSurface = "ui.dliveSurface";         // "c3500" (default) or "c1500": which surface a dLive shows
    constexpr const char* interfaceKind = "ui.interface";           // "wing" (default) or "universal": the window's skin
    constexpr const char* universalChannel = "ui.universalChannel"; // bool, default true: the MIXER view shows the selected strip's panel
    constexpr const char* universalHeader = "ui.universalHeader";   // bool, default true: the Universal Mixer's header shows its second row
    constexpr const char* universalKnobs = "ui.universalKnobs";     // bool, default false: with the faders shown, as knobs (FADERS key)
    constexpr const char* universalFaders = "ui.universalFaders";   // bool, default true: the Universal MIXER view shows its faders
    constexpr const char* fullScreen = "ui.fullScreen";             // bool: the window covers the screen (F11)
    constexpr const char* noticeDismissed = "ui.noticeDismissedFor"; // the app version the start-up notice was turned off for

    // SOLO SYSTEM (SETUP > AUDIO). EXCLUSIVE SOLO and SELECT FOLLOWS SOLO
    // start on, as on a factory-initialized WING.
    constexpr const char* exclusiveSolo = "ui.soloExclusive";
    constexpr const char* soloFollowsSelect = "ui.soloFollowsSelect";
    constexpr const char* selectFollowsSolo = "ui.selectFollowsSolo";
    constexpr const char* sofActivatesSolo = "ui.sofActivatesSolo";
    // SEND PAGE ACTIVATES SOLO (/$ctl/cfg/sfdr2solo): VIEW > SENDS solos its destination. Kept
    // under the key it had while the row was inert.
    constexpr const char* sendPageActivatesSolo = "setup.inert.sendPageActivatesSolo";
    constexpr bool exclusiveSoloDefault = true;
    constexpr bool selectFollowsSoloDefault = true;
    /** The default of a SOLO SYSTEM option. */
    inline bool soloOptionDefault (const char* key) { return juce::String (key) == exclusiveSolo || juce::String (key) == selectFollowsSolo; }

    // METERING (SETUP > SURFACE): the L/R meter beside the display.
    constexpr const char* mainMeter = "ui.mainMeter";       // mainmeter (MeterBank.h): 0 the speakers, 1-4 MAIN n (default MAIN 1), 5-12 MTX, 13 the phones, 14 SEL CH
    constexpr int mainMeterDefault = 1;
    constexpr const char* mainMeterTap = "ui.mainMeterTap"; // 0 AUTO (default), 1 PRE, 2 POST
    constexpr int mainMeterTapDefault = 0;

    // GENERAL (SETUP > GENERAL).
    constexpr const char* alwaysShowScene = "ui.alwaysShowScene";    // the status bar's title tile shows the active scene
    constexpr const char* meterPageWhenLocked = "ui.meterPageWhenLocked"; // SHOW METER PAGE WHEN LOCKED (default off)
    /** The surface lock string while locked (SurfaceLock::code; WING
        `/$ctl/$stat/cnslock`), empty while unlocked. Cleared at startup. */
    constexpr const char* surfaceLock = "ui.surfaceLock";
    constexpr const char* useCursorWheel = "ui.useCursorWheel";      // the CC section's arrows and wheel edit the screen
    constexpr const char* touchFaderSelect = "ui.touchFaderSelect";  // a touched on-screen fader goes on the knob right of the display

    // SURFACE (SETUP > SURFACE).
    constexpr const char* sofButton = "ui.sofButton";                // SOF FLIP LED: 0 AUTO, 1 ON, 2 FLASH
    constexpr const char* showSofFrame = "ui.showSofFrame";          // a frame and SOF badge on the title tile during SOF
    constexpr const char* sourceOnScribble = "ui.sourceOnScribble";  // default on: the source tag ("IN5") on the scribble strips; off "MONO" / "ST"
    constexpr const char* faderValueOnScribble = "ui.faderValueOnScribble";  // default off: a moved fader's level replaces the icon for 1.5 s
    constexpr const char* screenFollowsStrip = "ui.screenFollowsChStrip";
    constexpr const char* stripTouchSelect = "ui.chStripTouchSelect";
    constexpr const char* faderSpeed = "ui.faderSpeed";              // 0 SLOW, 1 MED (default), 2 FAST
    constexpr const char* fullFaderPaging = "ui.fullFaderPaging";
    constexpr const char* alternativeSof = "ui.alternativeSof";
    constexpr const char* rightSectionSof = "ui.rightSectionSof";    // on: ALL; off (default, L/C): the left and center sections only
    constexpr bool rightSectionSofDefault = false;
    constexpr const char* userLayerLink[2] = { "ui.userLayerLinkLC", "ui.userLayerLinkCR" };
    // bool: SELECT on a DCA strip spills it (SETUP > SURFACE: the WING's DCA SPILL, the COMPACT's
    // DCA SPILL ON SELECT; /$ctl/cfg/dcaspill, off at first).
    constexpr const char* dcaSpill = "ui.dcaSpill";
    constexpr const char* autoSelect[3] = { "ui.autoSelectL", "ui.autoSelectC", "ui.autoSelectR" };
    // The WING COMPACT's CH AUTOSELECT (/$ctl/cfg/autosel_CMPCT, "Compact Layer"): its one fader section.
    constexpr const char* autoSelectCompact = "ui.autoSelectCompact";
    // The WING RACK's CH AUTOSELECT (/$ctl/cfg/autosel_RCK, "Rack Layer"; WING Remote Protocols): turning
    // one of its four encoders selects its channel.
    constexpr const char* autoSelectRack = "ui.autoSelectRack";
    // The WING COMPACT's fader 13 (/$ctl/cfg/mfdr): "OFF", "MAIN.1" (default) .. "MAIN.4",
    // "MTX.1" .., "DCA.1" .., "CH.1" .., "AUX.1" .., "BUS.1" ...
    constexpr const char* compactMainFader = "ui.compactMainFader";
    // The WING COMPACT's 16 keys (/$ctl/cfg/cscmode): "BUS" (default), "DCA", "MAIN" or "USER".
    constexpr const char* compactKeyMode = "ui.compactKeyMode";
    // SETUP > SURFACE on a COMPACT (WING manual 5.5): KEEP MAIN FADER (/$ctl/cfg/mfdrkeep, the
    // 16 keys leave fader 13 alone); BUS / MAIN / MATRIX SPILL (busspill, mainspill, mtxspill:
    // on, a key's press spills its bus, main or matrix and a hold turns on Sends on Fader; off
    // the other way round; factory off, off, on); USE DCA BUTTONS 1-16 AS CC (dcacc). The COMPACT
    // has one DCA spill setting (a WING COMPACT's owner), DCA SPILL ON SELECT: dcaSpill above, the
    // full-size console's DCA SPILL. A DCA key always spills its DCA and puts it on fader 13.
    // Settings saved before keep their "ui.compactDcaSelectSpill" (Sidecar's own DCA SELECT
    // SPILL row, now gone): on, it turns DCA SPILL ON SELECT on (CompactSection).
    constexpr const char* compactBusSpill = "ui.compactBusSpill";
    constexpr bool compactBusSpillDefault = false;
    constexpr const char* legacyCompactDcaSelectSpill = "ui.compactDcaSelectSpill";
    constexpr const char* compactKeepMainFader = "ui.compactKeepMainFader";
    constexpr const char* compactMainSpill = "ui.compactMainSpill";
    constexpr bool compactMainSpillDefault = false;
    constexpr const char* compactMatrixSpill = "ui.compactMatrixSpill";
    constexpr bool compactMatrixSpillDefault = true;
    constexpr const char* compactDcaCustom = "ui.compactDcaCustom";
    constexpr const char* f1f3AsCustom = "ui.f1f3AsCustomControls";
    // SETUP > GENERAL > TAP TEMPO FLASH: 0 OFF, 1 8X, 2 ON (default). Kept under the key it had
    // while the row was inert (the WING remote's /$ctl/$globals/tapflash uses it).
    constexpr const char* tapTempoFlash = "setup.inert.tapTempoFlash";

    // PLUGINS (SETUP > PLUGINS).
    constexpr const char* latencyCompensation = "engine.latencyCompensation"; // bool, default true: plugin delay compensation
    constexpr const char* gainBypass = "engine.gainBypass"; // bool, default false: the sources' GAIN counts as 0 dB (#28)

    /** How long the faders take to travel to a new position (FADER SPEED). */
    inline int faderGlideMs (juce::PropertiesFile& s)
    {
        const int v = s.getIntValue (faderSpeed, 1);
        return v == 0 ? 400 : v == 2 ? 80 : 200;
    }

    /** A LIGHTS tile of SETUP > GENERAL as a brightness factor: 1 at the
        tile's default, dimmer below it and up to about 1.3 above. */
    inline float brightness (juce::PropertiesFile& s, const char* id, int defaultPercent)
    {
        auto level = [] (int percent) { return 0.25f + 0.75f * (float) juce::jlimit (0, 100, percent) / 100.0f; };
        return level (s.getIntValue (juce::String ("setup.brightness.") + id, defaultPercent)) / level (defaultPercent);
    }
} // namespace uiprefs

/** SPILL: ends `spill` where it shows, else puts it on the section a spill
    from `origin` goes to (the center for the right section, else the left;
    no origin: the left), and refreshes the fader sections. */
void toggleSpill (UiContext&, std::optional<LayerSet::Section> origin, const LayerSet::Spill&);
/** As toggleSpill, on section `target` (a FADER SPILL key's AREA). */
void toggleSpillAt (UiContext&, LayerSet::Section target, const LayerSet::Spill&);
/** Whether a section spills `spill`. */
bool isSpilling (UiContext&, const LayerSet::Spill&);

/** Calls ctx.layersChanged asynchronously: safe to use from a callback of a
    component that the rebuild will delete. */
inline void notifyLayersChangedAsync (UiContext& ctx)
{
    juce::MessageManager::callAsync ([&ctx] { if (ctx.layersChanged) ctx.layersChanged(); });
}

/** Logs the outcome of a scene/snippet recall. */
void logRecall (UiContext&, const juce::String& what, const state::ApplyResult&);

/** The FX slot menu: load / replace / remove / bypass / open editor. */
void showFxSlotMenu (UiContext&, int slot, juce::Component* target);

/** Loads `desc` into an FX slot (closing any editor of the plugin it replaces). */
bool loadPluginIntoFx (UiContext&, int slot, const juce::PluginDescription& desc);

/** Removes the plugin in an FX slot (closing its editor first). */
void clearFx (UiContext&, int slot);

/** Adds `desc` at the end of an FX slot's plugin chain (or loads it into an
    empty slot). False if it couldn't be created or the chain is full. */
bool addPluginToChain (UiContext&, int slot, const juce::PluginDescription& desc);
/** Removes plugin `index` of a slot's chain (closing its editor first); the last one empties the slot. */
void removePluginFromChain (UiContext&, int slot, int index);
/** The scanned effect plugins by manufacturer; `chosen` gets the one picked. */
juce::PopupMenu pluginTypesMenu (UiContext&, std::function<void (const juce::PluginDescription&)> chosen);

/** Default click on a slot: open the editor if loaded, otherwise show the menu. */
void clickFxSlot (UiContext&, int slot, juce::Component* target);

/** The FX TYPE list of a slot over `over` (default: `target`'s parent): NONE
    and EXTERNAL (a plugin), then the devices on the tabs FX1-8 (premium,
    slots 1-8 only), STD and CH. `chosen` runs after a device was selected. */
void showFxDeviceMenu (UiContext&, int slot, juce::Component* target, std::function<void()> chosen = {}, juce::Component* over = nullptr);

/** SELECT FX PROCESSOR over `over`: the 16 slots of the rack, who uses each
    and its device; `chosen` gets the slot touched, or -1 for NONE. */
void showFxProcessorWindow (UiContext&, juce::Component& over, int current, std::function<void (int slot)> chosen);

/** "CH 3 Kick" */
juce::String describeStrip (const Strip&);

/** The strip's name, or its label ("CH 3") when it has a default name. */
juce::String stripName (const Strip&);

/** A channel input index as the console names its port (the WING's here): "VRG 3" and "IF 3" for
    the computer's devices (VIRGIL, INTERFACE), "LCL 3" for LOCAL IN (the remote's AES50 A), "B 1" / "C 1" for
    AES50 B / C (inputs 49-96, 97-144), "IN 145" past them; "PLAY 5" for a
    multitrack playback channel, "PLAYER 1" for the USB player, "OSC 1" for an
    oscillator. pad = 2: "LCL 03". */
inline juce::String inputPortName (int input, int pad = 0)
{
    if (const int ch = UsbRecorder::playerChannelOf (input); ch >= 0)
        return UsbRecorder::playerSourceName (ch);
    if (const int n = MixerEngine::oscChannelOf (input); n >= 0)
        return MixerEngine::oscSourceName (n);
    if (const int ch = Recorder::playbackChannelOf (input); ch >= 0)
        return Recorder::playbackSourceName (ch);
    // The USER SIGNAL group and the strips' signals (manual 2.6): "USR 3", "BUS 12L", "MTX 2R".
    if (const int n = MixerEngine::usrChannelOf (input); n >= 0)
        return "USR " + juce::String (n + 1).paddedLeft ('0', pad);
    // A send effect's return (an X32's FX 1-4): "FX 1L".
    if (input >= ld::kFxReturnSourceBase && input < ld::kFxReturnSourceBase + 2 * ld::kNumSendFx)
        return "FX " + juce::String ((input - ld::kFxReturnSourceBase) / 2 + 1) + ((input - ld::kFxReturnSourceBase) % 2 == 0 ? "L" : "R");
    if (MixerEngine::isStripSource (input))
    {
        int n = input - ld::kStripSourceBase;
        const char* prefix = "BUS ";
        if (n >= ld::kExtraBusSourcesAt)
            n += 2 * kWingBuses - ld::kExtraBusSourcesAt; // buses 17 on
        else if (n >= 2 * kWingBuses)
        {
            n -= 2 * kWingBuses;
            prefix = n >= 2 * kWingMains ? "MTX " : "MAIN ";
            if (n >= 2 * kWingMains)
                n -= 2 * kWingMains;
        }
        return prefix + juce::String (n / 2 + 1) + (n % 2 == 0 ? "L" : "R");
    }
    // A port of the console's: its group (the WING's LOCAL IN, AES50 B and C by 48,
    // VIRGIL and INTERFACE; an X32's local, AES50 A and B, card (the computer's
    // interface) and aux in).
    routing::Group group = routing::Group::LocalIn;
    if (int n = 0; routing::hardwareGroupOf (input, false, group, n))
        return juce::String (routing::info (group).prefix) + " " + juce::String (n + 1).paddedLeft ('0', pad);
    // The computer's audio devices where no group of the console's holds them: "VRG 3", "IF 3".
    if (MixerEngine::isVirgilPort (input))
        return juce::String (routing::info (routing::Group::Virgil).prefix) + " " + juce::String (input - ld::kVirgilSourceBase + 1).paddedLeft ('0', pad);
    if (MixerEngine::isInterfacePort (input))
        return juce::String (routing::info (routing::Group::Interface).prefix) + " " + juce::String (input - ld::kInterfaceSourceBase + 1).paddedLeft ('0', pad);
    return "IN " + juce::String (input + 1).paddedLeft ('0', pad);
}

/** "LCL 3", "B 1", "PLAY 5" or "NONE" for a channel input index, as the
    WING names its ports (stereo: "LCL 3/4"; inputPortName). */
inline juce::String inputSourceText (int left, int right, bool stereo)
{
    if (left < 0)
        return "NONE";
    const auto l = inputPortName (left);
    if (! stereo)
        return l;
    // A bus, main or matrix's L and R: "BUS 12".
    if (MixerEngine::isStripSource (left) && (left - ld::kStripSourceBase) % 2 == 0 && (right < 0 || right == left + 1))
        return l.dropLastCharacters (1);
    return l + "/" + inputPortName (right >= 0 ? right : left + 1).fromLastOccurrenceOf (" ", false, false);
}

/** False for an input or aux channel with neither a MAIN nor an ALT source:
    the WING then switches its colour LED off ("Channel color LED switched off
    when no source is selected", firmware 1.10) and the screens draw its
    colour at half brightness. Buses, mains, matrices (and DCAs) always have
    one. */
inline bool stripHasSource (const Strip& s)
{
    return s.isOutput() || s.getInputLeft() >= 0 || s.getAltInputLeft() >= 0;
}

/** The strip's colour as colour bars, tiles and name strips draw it. */
inline juce::Colour stripDisplayColour (const Strip& s)
{
    return stripHasSource (s) ? s.getColour() : s.getColour().withMultipliedBrightness (0.5f);
}

/** The glyph of a source without a WING icon: a sine for an oscillator, a
    waveform for a playback channel, else the XLR connector. */
inline Icon sourceIcon (int port)
{
    if (MixerEngine::isOscSource (port))
        return Icon::Sine;
    if (Recorder::isPlaybackSource (port) || UsbRecorder::isPlayerSource (port))
        return Icon::Waveform;
    return Icon::Xlr;
}

/** Draws the strip's icon: its WING icon (Strip::getIcon) when set, else its kind's. */
void drawStripIcon (juce::Graphics&, const Strip&, juce::Rectangle<float> area, juce::Colour);

/** The icon of a kind of strip (XLR for channels, jack for aux, ...). */
inline Icon stripIcon (StripKind k)
{
    switch (k)
    {
        case StripKind::Channel: return Icon::Xlr;
        case StripKind::Aux:     return Icon::Jack;
        case StripKind::Bus:     return Icon::Bus;
        case StripKind::Main:    return Icon::Speakers;
        case StripKind::Matrix:  return Icon::Matrix;
    }
    return Icon::Xlr;
}

} // namespace livedaw::ui

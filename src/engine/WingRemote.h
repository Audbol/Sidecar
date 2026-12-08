#pragma once

#include "engine/ConsoleModel.h"
#include "livedaw_engine.h"

#include <juce_data_structures/juce_data_structures.h>

#include <functional>
#include <vector>

namespace livedaw
{

class MixerEngine;
class Show;
class Strip;

namespace daw
{
class Session;
}

namespace state
{
struct ApplyResult;
}

/** The WING remote: Sidecar answers the Behringer WING's network protocols
    (discovery on UDP 2222, OSC on UDP 2223, the native protocol on TCP 2222
    with meters over UDP) so WING remote clients can control the console, and
    reads and writes WING snapshot files. The protocols run on background
    threads in the Rust engine (livedaw-wing); this class is message thread only.

    Owned by MixerEngine, which destroys it (stopping the servers) first. */
class WingRemote final : private juce::Timer
{
public:
    explicit WingRemote (MixerEngine&);
    ~WingRemote() override;

    /** The REMOTE settings (SETUP > REMOTE), kept in the app settings. */
    struct Settings
    {
        bool enabled = false;
        juce::String name { "SIDECAR" };
        int discoveryPort = 2222, oscPort = 2223, nativePort = 2222;
        bool discovery = true, osc = true, native = true;
        /** MIDI over TCP: the SQ's MIDI setup (SqMidi::setupKey) and a dLive's
            base MIDI channel 1-12. Read from the app settings, not stored by save(). */
        juce::String sqMidiSetup;
        int dliveMidiChannel = 1;

        /** The console name is SETUP > GENERAL's CONSOLE NAME (network). */
        static constexpr const char* nameKey = "setup.consoleName";
        static Settings load (juce::PropertiesFile&);
        void save (juce::PropertiesFile&) const;
        bool operator== (const Settings&) const;
        bool operator!= (const Settings& o) const { return ! operator== (o); }
    };

    /** Starts, restarts or stops the servers to match `settings`. Returns the
        servers that could not start (the others run). */
    juce::StringArray apply (const Settings& settings);
    /** The servers run the console's network protocols only (its profile's,
        MixerEngine::getRemotes): restarts them if that set changed since apply(). */
    void refreshProtocols();
    void stop();
    bool isRunning() const;
    /** The X32's OSC server (livedaw-x32): run with the others while the console
        is an X32 (its profile names that protocol), on UDP 10023. */
    bool isX32Running() const;
    static constexpr int x32Port = 10023;
    /** Remote control of a real X32 (the engine must be the X32 profile's): reads the console into the
        engine first and sends nothing until then. State 0 offline, 1 connecting, 2 connected, 3 lost. */
    bool connectX32Remote (const juce::String& ip);
    void disconnectX32Remote();
    int getX32RemoteState() const;
    struct X32RemoteInfo
    {
        juce::String name, model, firmware, error;
        int readDone = 0, readTotal = 0;
        juce::int64 sent = 0, received = 0;
    };
    X32RemoteInfo getX32RemoteInfo() const;
    /** Allen & Heath MIDI over TCP (livedaw-ahmidi): with the others while the
        console is a dLive (TCP 51325 and the Surface's 51328) or an SQ-5 (51325). */
    bool isAhMidiRunning() const;
    int getAhMidiClients() const;
    static constexpr int ahMixRackPort = 51325, ahSurfacePort = 51328;
    /** Runs the scene recalls MIDI over TCP clients asked for and tells them of
        recalls on the console (the timer does this; tests call it). */
    void pumpAhMidi();

    /** X32 scene files (`.scn`, Phase 4 step 7): the console as one (empty if it
        isn't an X32), and the console set from one's text. */
    juce::String writeX32Scene (const juce::String& name, const juce::String& note) const;
    struct X32SceneRead
    {
        bool ok = false; // false: the console isn't an X32
        int applied = 0, skipped = 0;
        juce::String name, note;
    };
    X32SceneRead readX32Scene (const juce::String& text);
    /** X32 channel presets (`.chn`): the strip at an X32 address ("/ch/01",
        "/bus/16", "/main/st"...) as one (empty if the console isn't an X32 or
        that isn't a strip), and that strip set from one's text (its source stays;
        `note` stays empty). */
    juce::String writeX32Channel (const juce::String& strip, const juce::String& name) const;
    X32SceneRead readX32Channel (const juce::String& strip, const juce::String& text);
    /** X32 library presets: an effect preset (`.efx`) from the slot at "/fx/1"-"/fx/8", a
        routing preset (`.rou`) from the routing (empty if the console isn't an X32 or the
        address isn't a slot), and each read back (`note` stays empty; `ok` is false for
        the same reasons). */
    enum class X32Library
    {
        Effect = 1,
        Routing = 2
    };
    juce::String writeX32Library (X32Library kind, const juce::String& slot, const juce::String& name) const;
    X32SceneRead readX32Library (X32Library kind, const juce::String& slot, const juce::String& text);
    /** INIT: that strip back to an X32's factory values (its source stays); false if
        the console isn't an X32 or that isn't a strip. */
    bool initX32Channel (const juce::String& strip);
    /** OSC over MIDI SysEx (Phase 4 step 6b): runs a command's text (the
        SysEx framing stripped) on the console as an X32. Returns the answer
        to a query (an address alone), else empty; `set` gets how many values
        were set, -1 for an unknown address or a console that isn't an X32. */
    juce::String runX32Text (const juce::String& text, int& set);
    /** Linked X32 pairs kept alike after the panel changed one side (called on
        the X32 surface's timer). */
    void followX32Links() { ld::ld_x32_follow_links (x32); }
    /** Renames the console at once (discovery and connected clients). */
    void setName (const juce::String&);
    /** The model the console reports (discovery, /? and /$syscfg/$cnsmdl), as
        the WING does: "ngc-full" for the full-size console, "wing-compact" for
        the COMPACT, "wing-rack" for the RACK (WING Remote Protocols, $cnsmdl),
        so WING Edit and Mixing Station show the right one. At once, and across
        restarts. */
    void setConsoleModel (ConsoleModel);
    /** The full-size console is the black WING (SURFACE FINISH BLACK): it
        reports "wing-bk" (discovery, /?, $cnsmdl, $cnscfg, exported
        snapshots) instead of "ngc-full" / "wing-fullsize". The COMPACT stays
        "wing-compact" and the RACK "wing-rack". At once, and across restarts. */
    void setBlackFinish (bool black);

    struct Client
    {
        bool native = false; // else OSC
        juce::String address;
        bool subscribed = false; // native: meters; OSC: holds the event subscription
        int seconds = 0;
    };

    struct Status
    {
        bool running = false;
        int discoveryPort = -1, oscPort = -1, nativePort = -1; // -1: not listening
        juce::StringArray errors;
        std::vector<Client> clients;
        juce::int64 oscMessages = 0, nativeBytes = 0;
    };

    Status getStatus() const;

    /** Applies a WING snapshot (.snap) to the console. `report` gets the summary
        and what was not applied (or why the file could not be read). */
    juce::Result importSnapshot (const juce::File&, juce::String& report);
    /** Writes the console as a WING snapshot (.snap). Experimental. */
    juce::Result exportSnapshot (const juce::File&);
    /** Adds the snapshot scenes of a WING .show file to `show`. */
    juce::Result importShow (Show&, const juce::File&, juce::String& report);

    /** Scene control for clients (/$ctl/lib): publishes `show`'s scenes and runs
        the recalls clients ask for (GO, GO NEXT / PREV, GO TAG), reporting each
        to `onRecalled`. Also the show's GLOBAL safes (/$ctl/safes/dca, mute, fx)
        and the USB recorder's file actions (/rec, /play: REC, NEW FILE,
        PLAYFILE, REC PATH and format), which need the message thread. nullptr
        detaches (detach before the show goes away). */
    void attachShow (Show*, std::function<void (const juce::String& what, const state::ApplyResult&)> onRecalled = {});

    /** Runs what clients asked of the show and the USB recorder, and publishes
        their state (the timer does this while the servers run; tests call it). */
    void pump();

    /** What a client changed on the surface (`onSurfaceChanged`'s flags). */
    enum SurfaceChange
    {
        surfaceLayers = 1,  // the show's fader layers (selection, spill, user layers, edited keys)
        surfaceControls = 2 // the show's custom control assignments
    };

    /** Surface control for clients (/$ctl/layer, /$ctl/user): with a show
        attached, the layer and custom control changes clients make are
        applied to it and its layers and custom controls are published (with
        the upper custom control layer `ccBank` returns), 10 times a second.
        `onSurfaceChanged` gets the SurfaceChange flags of what a client
        changed and the custom control layer it chose (-1 none). */
    void setSurfaceCallbacks (std::function<int()> ccBank, std::function<void (int changes, int bank)> onSurfaceChanged);
    /** Runs the surface exchange now (the timer does it with a show attached). */
    void syncSurface();

    /** The console's selection and its MIDI keys' and knobs' values for
        clients, 10 times a second as on a WING: `selected` is the selected
        strip (/$ctl/$stat/selidx; nullptr none), `onSelect` selects the strip
        a client chose there, and `midiValues` fills the values of the 16 x 128
        CCs and of the 16 x 128 notes (127 on, 0 off) that the MIDI keys' and
        knobs' VALUE (/$ctl/user/.../val) shows; `setMidiValue` takes a value a
        client set there (a CC or note number on channel 1-16, 0-127), so those
        values follow it (issue #30). Empty functions detach. */
    void setConsoleCallbacks (std::function<Strip*()> selected, std::function<void (Strip&)> onSelect,
                              std::function<void (juce::uint8* cc, juce::uint8* notes)> midiValues,
                              std::function<void (bool isNote, int channel, int number, int value)> setMidiValue = {});
    /** Runs the selection and MIDI value exchange now (the timer does it). */
    void pumpConsole();

    /** The app settings that are WING parameters (SETUP's surface, metering,
        solo, MIDI and DAW options: /$ctl/cfg, /$ctl/$globals, /$ctl/midi,
        /$ctl/daw, /cfg/mtr): clients read them from `settings` and their
        changes are stored there, 10 times a second with a show attached;
        `onChanged` then gets the keys that changed. nullptr detaches. */
    void setHostSettings (juce::PropertiesFile* settings, std::function<void (const juce::StringArray& keys)> onChanged = {});
    /** Runs the settings exchange now (the timer does it). */
    void pumpHostSettings();
    /** INITIALIZE CONSOLE: the attached settings that are WING parameters back
        to their factory values (the keys are removed, so the app's defaults
        apply), except the MIDI REMOTE CONTROL and DAW connection settings
        (midi.*, daw.*). Returns the keys removed. */
    juce::StringArray resetHostSettings();

    /** The multitrack recorder (Sidecar's WING-LIVE card): clients see it as the
        card's SD 1 (/cards/wlive/1: the transport, the position, the sessions,
        newest first, and the open session's markers) and drive it, 10 times a
        second with a show attached. nullptr detaches. */
    void setRecording (daw::Session*);

    /** How much of the WING parameter tree maps onto Sidecar. */
    static juce::String coverageReport();

    ld::LdWing* getHandle() const noexcept { return handle; }

private:
    void timerCallback() override;
    void publishLibrary();
    void pumpSafes();
    void pumpUsb();
    void pumpRecorder();
    /** The recordings folder's sessions (and the open one), their dates and the disk. */
    void scanSessions();

    MixerEngine& engine;
    ld::LdWing* handle;
    ld::LdX32* x32;
    ld::LdAhMidi* ahMidi;
    juce::String x32Name;
    static constexpr juce::uint32 x32OscBit = 8; // RemotesC::network
    static constexpr juce::uint32 ahMidiBit = 16; // RemotesC::network
    int ahMidiProfile = -1; // the console the MIDI over TCP server started for
    int ahLastScene = -2;   // the current scene as last seen (-2 not yet)
    juce::StringArray applyWing (const Settings&);
    bool applyX32 (const Settings&);
    bool applyAhMidi (const Settings&);
    Settings running;
    juce::uint32 runningProtocols = 0; // the profile's set the servers started with
    Show* libraryShow = nullptr;
    std::function<void (const juce::String&, const state::ApplyResult&)> onRecalled;
    std::function<int()> surfaceBank;
    std::function<void (int, int)> onSurfaceChanged;
    juce::PropertiesFile* hostSettings = nullptr;
    juce::StringArray hostSettingKeys;
    std::function<void (const juce::StringArray&)> onHostSettingsChanged;
    std::function<Strip*()> selectedStrip;
    std::function<void (Strip&)> onSelect;
    std::function<void (juce::uint8*, juce::uint8*)> midiValues;
    std::function<void (bool, int, int, int)> setMidiValue;
    daw::Session* recording = nullptr;
    std::vector<juce::File> sessionFiles; // newest first, as the recorder screen lists them
    juce::StringArray sessionDates;
    juce::uint32 sessionsScanned = 0;     // when (0: not yet)
    double recordMsLeft = 0.0;
    int diskGb = 0;

    JUCE_DECLARE_NON_COPYABLE (WingRemote)
};

} // namespace livedaw

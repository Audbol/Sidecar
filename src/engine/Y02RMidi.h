#pragma once

#include "engine/MidiProtocol.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_data_structures/juce_data_structures.h>

#include <array>
#include <deque>
#include <functional>

namespace livedaw
{

class Yamaha02R;

/** The Yamaha 02R's MIDI protocol (MidiProtocol::Yamaha02R; Phase 6 step 5):
    the console's only remote, on one port (its MIDI IN and OUT). What its
    messages mean is livedaw-02r's (the MixerEngine's Yamaha02R):

    - SysEx parameter changes (type 0, Sidecar's addresses), recall and store
      (type 24: scenes and the libraries), key remote (25), fader and encoder
      remote (26); parameter requests.
    - Control changes through its CC assign table (the 02R preset map).
    - Program changes recall scenes through its table (1-96 the scenes, 97
      scene 0); a scene recalled on the console sends its program change.
    - Yamaha bulk dumps and requests (scenes, the tables, the setup, the
      library programs; their bytes Sidecar's layout).

    MIDI SETUP (the channel; program change RX, TX, OMNI, ECHO; parameter
    change RX, TX; control change RX) is kept in the app settings
    (`y02rmidi.setup`), the devices in `y02rmidi.input` / `.output`. Console
    changes go out as parameter changes, received values don't echo, nothing
    is sent at start. Message thread only. */
class Y02RMidi final : public MidiProtocol,
                       private juce::Timer
{
public:
    /** `useDevices` false: no MIDI devices are opened (tests read onSend). */
    Y02RMidi (MixerEngine&, Show&, bool useDevices = true);
    ~Y02RMidi() override;

    int getId() const noexcept override { return MidiProtocol::Yamaha02R; }
    int getNumPorts() const noexcept override { return 1; }
    juce::String getPortName (int) const override { return "MIDI"; }
    MidiPorts::Status getPortStatus (int port) const override { return ports.getStatus (port); }

    void loadSettings (juce::PropertiesFile&) override;
    void handleMessage (int port, const juce::MidiMessage&) override;
    void sendFeedback() override;
    void resendAll() override;

    /** MIDI SETUP as a line of numbers (the settings' `y02rmidi.setup`). */
    juce::String getSetupText() const;
    void setSetupText (const juce::String&);

    /** Every outgoing message (tests, monitors). */
    std::function<void (const juce::MidiMessage&)> onSend;

    /** The 02R's scene memories on the show (V2 MAN pp.128-134): memory `m`
        (1-96) is the show's scene `m - 1`. One cleared stays a skipped scene
        without a title (the show's last ones dropped), and is empty, as is one
        past the show's end. */
    static bool isEmptyScene (const Show&, int memory);
    /** STORE into memory `m`, titled `title` (empty: its own, or "SCENE nn"
        for one empty); the memories before it the show lacks added empty.
        What it held goes to the scene UNDO, U (Yamaha02R::undoScene). */
    static void storeScene (Show&, livedaw::Yamaha02R&, int memory, const juce::String& title);
    /** CLEAR memory `m` (V2 MAN p.132), what it held to U; false if it was empty. */
    static bool clearScene (Show&, livedaw::Yamaha02R&, int memory);
    /** Memory Protect (SCENE 1/5, V2 MAN p.134): the app settings' `prefsKey`
        bit `memoryProtectBit` (the surface's y02r::Pref). On, a scene's bulk dump
        or store over MIDI is ignored, as STORE is refused. */
    static constexpr const char* prefsKey = "y02r.prefs";
    static constexpr int memoryProtectBit = 8;
    /** Fader Start (a preference, V2 MAN p.163): MIC 9, 11, 13, 15 and LINE
        17/18-23/24 raised from -oo send note on 37-44 (velocity 127) on the
        MIDI channel, back to -oo the same note at velocity 0. */
    static constexpr int faderStartBit = 9;
    /** Version 2's other preferences: the bits of `prefs2Key` (the surface's
        y02r::Pref from AutoAutomix on). Insert Tx Bulk Wait (V2 MAN p.199):
        bulk dumps go out one a tick (50 ms) apart. */
    static constexpr const char* prefs2Key = "y02r.prefs2";
    static constexpr int txBulkWaitBit = 3;
    /** Transmit Key Remote (V2 MAN p.199): the panel's faders and encoders go out as
        fader remote messages. */
    static constexpr int txKeyRemoteBit = 2;
    /** Compact Automix Bulk and Compact Scene Bulk (V2 MAN p.202): the automix
        memories dump as 'a', the scenes as 'm'. */
    static constexpr int compactAutomixBit = 12;
    static constexpr int compactSceneBit = 13;
    /** Tx and Rx 02R Link Message (V2 MAN pp.202, 270): scenes and AUTOMIX's
        memories and transport between linked consoles. */
    static constexpr int txLinkBit = 17;
    static constexpr int rxLinkBit = 18;

    static constexpr const char* inputKey = "y02rmidi.input";
    static constexpr const char* outputKey = "y02rmidi.output";
    /** PROGRAM CHANGE ASSIGN's table (the console's `getPcText`). */
    static constexpr const char* ccKey = "y02rmidi.cc"; // CONTROL CHANGE ASSIGN's table
    static constexpr const char* pcKey = "y02rmidi.pc";
    static constexpr const char* setupKey = "y02rmidi.setup";

private:
    void timerCallback() override { sendFeedback(); }
    /** Sends what livedaw-02r queued, and does what it asks (scenes). */
    void flush();

    /** A preference bit on (the settings loadSettings was given); `pref2` of `prefs2Key`. */
    bool pref (int bit) const;
    bool pref2 (int bit) const;
    /** The preferences livedaw-02r's MIDI follows, passed to it. */
    void passPrefs();
    /** Bulk dumps held back by Insert Tx Bulk Wait, sent one a tick. */
    std::deque<juce::MidiMessage> held;
    bool memoryProtected() const { return pref (memoryProtectBit); }
    /** Fader Start's faders: up (1), at -oo (0), not yet seen (-1). */
    std::array<int, 8> faderUp { -1, -1, -1, -1, -1, -1, -1, -1 };
    void send (const juce::MidiMessage&);

    Show& show;
    livedaw::Yamaha02R& console;
    juce::PropertiesFile* settings = nullptr;
    int lastScene = -1; // the current scene as last seen (a change goes out)
    MidiPorts ports;

    JUCE_DECLARE_NON_COPYABLE (Y02RMidi)
};

} // namespace livedaw

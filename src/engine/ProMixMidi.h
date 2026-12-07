#pragma once

#include "engine/MidiProtocol.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_data_structures/juce_data_structures.h>

#include <deque>
#include <functional>

namespace livedaw
{

class ProMix;

/** The Yamaha ProMix 01's MIDI protocol (MidiProtocol::ProMix01; Phase 5
    step 5): the console's only remote, on one port (its MIDI IN and OUT).
    What its messages mean is livedaw-promix's (the MixerEngine's ProMix):

    - Control changes carry its 531 parameters on 16 banks of 96, in Channel
      mode (a bank per MIDI channel from the Tx / Rx channel) or Register mode
      (NRPN LSB, CC 98, names the bank); the effects' parameters in 14 bits.
    - Program changes recall scenes through its table (1-50 the scenes, 128
      scene 00); a scene recalled on the console sends its program change.
    - Yamaha bulk dumps and requests (the Edit Buffer, the scene memories 1-50
      as the show's scenes, read and written without a recall, the tables, the
      setup, the user programs; their bytes Sidecar's layout), Key Remote.

    MIDI SETUP (Tx / Rx channels, TX, RX, OMNI, ECHO per kind, the mode) is
    kept in the app settings (`promixmidi.setup`), the tables in `.pc` / `.cc`,
    the rest of the Setup Memory (MEMORY CONTROL CHANGE OUT's choices, LOCAL's
    fader levels) in `.panel`, the Backup Memory in `.backup`, the user
    programs in `promix.library`, saved
    again whenever MIDI changes them (a dump, a RESET); the
    devices in `promixmidi.input` / `.output`. Bulk blocks (dumps and requests)
    go out INTERVAL TIME apart (p.85). Console changes go out (feedback),
    received values don't echo, nothing is sent at start. Message thread only. */
class ProMixMidi final : public MidiProtocol,
                         private juce::Timer
{
public:
    /** `useDevices` false: no MIDI devices are opened (tests read onSend). */
    ProMixMidi (MixerEngine&, Show&, bool useDevices = true);
    ~ProMixMidi() override;

    int getId() const noexcept override { return MidiProtocol::ProMix01; }
    int getNumPorts() const noexcept override { return 1; }
    juce::String getPortName (int) const override { return "MIDI"; }
    MidiPorts::Status getPortStatus (int port) const override { return ports.getStatus (port); }

    void loadSettings (juce::PropertiesFile&) override;
    void handleMessage (int port, const juce::MidiMessage&) override;
    void sendFeedback() override;
    void resendAll() override;

    /** MIDI SETUP as a line of numbers (the settings' `promixmidi.setup`). */
    juce::String getSetupText() const;
    void setSetupText (const juce::String&);

    /** Every outgoing message (tests, monitors). */
    std::function<void (const juce::MidiMessage&)> onSend;

    /** BULK DUMP/REQUEST in progress (p.85): the blocks still waiting for
        INTERVAL TIME, the name of the one last sent ("SCENE 05", "SETUP
        MEMORY"), and cancelling the rest (a cursor key, another function). */
    int getBulkPending() const noexcept { return (int) paced.size(); }
    juce::String getBulkSending() const { return bulkSending; }
    void cancelBulk();
    /** A bulk block's name, as the BULK page shows it while it goes out. */
    static juce::String blockName (const juce::MidiMessage&);

    static constexpr const char* inputKey = "promixmidi.input";
    static constexpr const char* outputKey = "promixmidi.output";
    /** PROGRAM CHANGE ASSIGN's table (the console's `getPcText`). */
    static constexpr const char* ccKey = "promixmidi.cc"; // CONTROL CHANGE ASSIGN's table
    static constexpr const char* pcKey = "promixmidi.pc";
    static constexpr const char* setupKey = "promixmidi.setup";
    /** The rest of the Setup Memory (ProMix::getPanelText). */
    static constexpr const char* panelKey = "promixmidi.panel";
    /** The user programs (ProMix::getLibraryText; the surface's STORE keeps them there too). */
    static constexpr const char* libraryKey = "promix.library";
    /** The Backup Memory (ProMix::getBackupText), and MEMORY PROTECT ("lo hi", as
        earlier versions kept it alone: read when there's no backup yet, written too). */
    static constexpr const char* backupKey = "promixmidi.backup";
    static constexpr const char* protectKey = "promix.memoryProtect";
    /** Loads what the app settings keep of the console's MIDI into it, and saves it. */
    static void loadMemory (ProMix&, juce::PropertiesFile&);
    static void saveMemory (const ProMix&, juce::PropertiesFile&);
    /** Saves the Backup Memory alone (the panel changed it). */
    static void saveBackup (const ProMix&, juce::PropertiesFile&);

private:
    void timerCallback() override { sendFeedback(); }
    /** Sends what livedaw-promix queued, and does what it asks (scenes). */
    void flush();
    void send (const juce::MidiMessage&);
    void sendPaced();

    Show& show;
    ProMix& promix;
    int lastScene = -1; // the current scene as last seen (a change goes out)
    MidiPorts ports;
    juce::PropertiesFile* settings = nullptr;
    uint64_t savedMemory = 0;
    /** Bulk blocks waiting for INTERVAL TIME, and when the next may go. */
    std::deque<juce::MidiMessage> paced;
    double nextBulkTime = 0.0;
    juce::String bulkSending;

    JUCE_DECLARE_NON_COPYABLE (ProMixMidi)
};

} // namespace livedaw

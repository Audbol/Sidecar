#pragma once

#include "engine/MidiProtocol.h"
#include "livedaw_engine.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_data_structures/juce_data_structures.h>

#include <deque>
#include <functional>
#include <vector>

namespace livedaw
{

/** The Yamaha DM2000's MIDI protocol (MidiProtocol::Dm2000), on one port: what its
    messages mean is livedaw-dm2000's, from Yamaha's V2 MIDI specification. Parameter
    changes and requests, the control change tables, program changes to scenes, Key
    Remote, remote meter data and MMC. Console changes go out when MIDI SETUP's Tx is
    on (Yamaha's initial setup has it off), received values don't echo, nothing is
    sent at start.

    MIDI SETUP (`dm2000midi.setup`: the Rx and Tx channels 1-16, then Tx of the six
    kinds (program change, control change, parameter change, bulk, MTC, others) as
    0 / 1, then Rx, OMNI and ECHO the same, NRPN and FADER LOW) and the program change table
    (`dm2000midi.pc`) are kept in the app settings, the devices in
    `dm2000midi.input` / `.output`; what MIDI changes of them is kept there too.

    Bulk dumps (p.220): the scenes 1-99 and the edit buffer (the show's scenes and the
    console, as Sidecar's scene files), the current Automix, the setup and the program
    change table, in Sidecar's own layout inside Yamaha's frame (Yamaha doesn't publish
    what a dump holds), so they come back into Sidecar. Message thread only. */
class Dm2000Midi final : public MidiProtocol,
                         private juce::Timer
{
public:
    /** `useDevices` false: no MIDI devices are opened (tests read onSend). */
    Dm2000Midi (MixerEngine&, Show&, bool useDevices = true);
    ~Dm2000Midi() override;

    int getId() const noexcept override { return MidiProtocol::Dm2000; }
    int getNumPorts() const noexcept override { return 1; }
    juce::String getPortName (int) const override { return "MIDI"; }
    MidiPorts::Status getPortStatus (int port) const override { return ports.getStatus (port); }

    void loadSettings (juce::PropertiesFile&) override;
    void handleMessage (int port, const juce::MidiMessage&) override;
    void sendFeedback() override;
    void resendAll() override;

    /** MIDI SETUP as a line of numbers, and the program change table. */
    juce::String getSetupText() const;
    void setSetupText (const juce::String&);
    juce::String getPcText() const;
    void setPcText (const juce::String&);
    /** Yamaha's initial setup and table, as those texts (what an empty setting means). */
    static juce::String initialSetupText();
    static juce::String initialPcText();
    /** An MMC command goes out (01 STOP, 02 PLAY, 04 FAST FORWARD, 05 REWIND, 06 RECORD STROBE). */
    void mmc (int command);

    /** The BULK page's categories (p.220): ALL (every scene, the current Automix, the setup and
        the program change table), SCENE MEM, AUTOMIX (the current one), SETUP MEM, PGM TABLE. */
    enum BulkCategory { BulkAll, BulkScenes, BulkAutomix, BulkSetup, BulkPgmTable, kBulkCategories };
    /** The scenes' numbers: 1-99, these two for all of them and the edit buffer. */
    static constexpr int bulkAllScenes = 0, bulkEditBuffer = 256;
    /** TRANSMIT on the Tx channel: how many dumps went out; -1 while MIDI SETUP's Tx of bulk is off. */
    int transmitBulk (int category, int number);
    /** REQUEST: asks the other device for them, on the Tx channel. */
    void requestBulk (int category, int number);
    /** INTERVAL: milliseconds between the bulk packets going out (0-300, Sidecar's range), kept in
        the settings (`dm2000midi.bulkInterval`). */
    int getBulkInterval() const noexcept { return bulkInterval; }
    void setBulkInterval (int ms);
    /** What the last bulk dump in or out did, for the page. */
    juce::String getBulkStatus() const { return bulkStatus; }

    /** Every outgoing message (tests, monitors). */
    std::function<void (const juce::MidiMessage&)> onSend;
    /** MTC (quarter and full frames) and MIDI Clock (clock, start, continue, stop, song position)
        coming in: the Automix's timecode (p.201). */
    std::function<void (const juce::MidiMessage&)> onTimecode;


    static constexpr const char* inputKey = "dm2000midi.input";
    static constexpr const char* outputKey = "dm2000midi.output";
    static constexpr const char* setupKey = "dm2000midi.setup";
    static constexpr const char* pcKey = "dm2000midi.pc";
    static constexpr const char* intervalKey = "dm2000midi.bulkInterval";

private:
    void timerCallback() override { sendFeedback(); }
    void flush();
    void send (const juce::MidiMessage&);
    void sendPaced();
    /** Scene `number` (1-99) or the edit buffer as Sidecar's scene file; empty if there's none. */
    std::vector<uint8_t> sceneBytes (int number);
    void takeScene (int number, const std::vector<uint8_t>&);

    Show& show;
    ld::LdDm2000* handle = nullptr;
    MidiPorts ports;
    int lastScene = -1; // the current scene as last seen (a change goes out)
    juce::PropertiesFile* settings = nullptr;
    uint64_t savedMemory = 0;
    std::deque<juce::MidiMessage> paced;
    double nextBulkTime = 0.0;
    int bulkInterval = 0;
    juce::String bulkStatus;

    JUCE_DECLARE_NON_COPYABLE (Dm2000Midi)
};

} // namespace livedaw

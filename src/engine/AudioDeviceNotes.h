#pragma once

#include <juce_core/juce_core.h>

namespace livedaw
{

/** An audio device that rides out one of its parts dropping out (Virgil's service, the second
    device of "Virgil + another device"): that part's channels go silent, the mixer keeps
    running, and the device picks the part up again when it's back. It says so here, not
    through audioDeviceError(), which makes Sidecar close and reopen the whole device (the
    watchdog in Main.cpp). The watchdog logs the note when it changes; the UTILITY page
    shows it. */
class AudioDeviceNotes
{
public:
    virtual ~AudioDeviceNotes() = default;

    /** What is missing right now (empty: nothing). Any thread. */
    virtual juce::String getDropoutNote() const = 0;

    /** How a part that comes across a bridge runs: its extra latency and clock (empty: none).
        Message thread. */
    virtual juce::String getBridgeNote() const { return {}; }

    /** Looks at the parts and picks up a lost one again. The device does this itself twice a
        second; tests call it directly. Message thread. */
    virtual void checkParts() {}

    /** How many of the device's channels, from the first, are Virgil's: Sidecar's VIRGIL
        routing group; the rest are the INTERFACE group (a device without this interface
        is all INTERFACE). */
    virtual int getVirgilChannels (bool inputs) const { juce::ignoreUnused (inputs); return 0; }
};

} // namespace livedaw

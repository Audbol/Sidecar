#pragma once

#include "engine/AudioDeviceNotes.h"

#include <juce_audio_devices/juce_audio_devices.h>

namespace livedaw
{

/** Virgil's network soundcard as an audio device type of Sidecar's own: "Virgil".

    Virgil's service keeps the network side (its clock, and the audio to and from the
    network) in shared memory. This device is one of its clients, as Virgil's own ASIO,
    Core Audio and ALSA drivers are (third_party/virgil), so no ASIO driver sits in
    between. Its thread calls the audio callback on the block boundaries of Virgil's media
    clock: Sidecar runs in step with the network, with no resampling and no drift. Inputs
    are the frames that arrived Virgil's receive latency ago; outputs reach Virgil one
    block plus its transmit lead ahead (as through Virgil's ASIO driver). The channel names
    are the ones the network gives them.

    Built where Sidecar has Virgil's client library (LIVEDAW_VIRGIL: Windows, macOS and
    Linux). It lists a device only while Virgil's service runs; getProblem() says why not
    (in Virgil's words). If the service stops while the device plays, the inputs go silent
    and the callback carries on on the last clock; when the service comes back with the same
    rate and channels, the device picks it up again by itself. It says so through
    AudioDeviceNotes, not as an error, so Sidecar doesn't close it meanwhile. If the service
    comes back with another rate or channels, that is an error: Sidecar opens it again. */
class VirgilAudioIODeviceType final : public juce::AudioIODeviceType
{
public:
    static constexpr const char* kTypeName = "Virgil";

    /** shmName: Virgil's shared memory; empty for the service's own (tests pass their own). */
    explicit VirgilAudioIODeviceType (juce::String shmName = {});

    void scanForDevices() override;
    juce::StringArray getDeviceNames (bool wantInputNames = false) const override;
    int getDefaultDeviceIndex (bool forInput) const override;
    int getIndexOfDevice (juce::AudioIODevice* device, bool asInput) const override;
    bool hasSeparateInputsAndOutputs() const override { return false; }
    juce::AudioIODevice* createDevice (const juce::String& outputDeviceName, const juce::String& inputDeviceName) override;

    /** Why there's no device after scanForDevices() (empty when there is one). */
    juce::String getProblem() const { return problem; }

    /** Whether this build has Virgil's client library. */
    static bool isAvailable() noexcept;

private:
    juce::String shmName, deviceName, problem;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VirgilAudioIODeviceType)
};

} // namespace livedaw

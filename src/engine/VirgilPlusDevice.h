#pragma once

#include "engine/VirgilAudioDevice.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <functional>
#include <memory>
#include <vector>

namespace livedaw
{

/** "Virgil + another device": Virgil's network soundcard and a second audio device (an ASIO
    interface, say) as one device, so both play in Sidecar at once. A program can load only
    one ASIO driver, and Sidecar's own Virgil device type needs none, so the second device can
    be an ASIO one.

    Virgil leads: the mixer runs on its network clock, as with the Virgil device type alone,
    and Virgil's channels keep their own latency. The second device keeps its own clock. Its
    inputs and outputs come across through Virgil's adaptive bridge (third_party/virgil,
    resampler.h), set up as Virgil's own ASIO host sets it up: a FIFO and a resampler whose
    ratio follows the drift between the two clocks, and the ratio between their rates when
    they differ. That costs the second device's channels a few milliseconds each way (about
    two of its blocks, one of Virgil's and 2 ms); getBridgeNote() says how much.

    Dropouts: if the second device stops (unplugged, its driver resets or fails), its channels
    go silent and the mixer carries on with Virgil's; the device picks it up again when it's
    back (a driver that restarts itself with another block size, or opening it again, backing
    off up to 10 s between tries). If Virgil's service stops, Virgil's channels go silent and
    the second device carries on. Both say so through AudioDeviceNotes, not as errors.

    The channels: Virgil's first, then the second device's. It lists one entry for each device
    of the platform's own types (ASIO, Windows Audio, Core Audio, ALSA, JACK), named
    "<device> (<type>)", while Virgil's service runs, leaving out Virgil's own drivers (pairing
    Virgil with itself would loop it). Only where Sidecar is built with Virgil (LIVEDAW_VIRGIL). */
class VirgilPlusAudioIODeviceType final : public juce::AudioIODeviceType
{
public:
    static constexpr const char* kTypeName = "Virgil + another device";
    using MakeTypes = std::function<void (juce::OwnedArray<juce::AudioIODeviceType>&)>;

    /** shmName: Virgil's shared memory (empty: the service's own). makeTypes: the types the
        second device can come from (empty: the platform's own; tests give their own). */
    explicit VirgilPlusAudioIODeviceType (juce::String shmName = {}, MakeTypes makeTypes = {});
    ~VirgilPlusAudioIODeviceType() override;

    void scanForDevices() override;
    juce::StringArray getDeviceNames (bool wantInputNames = false) const override;
    int getDefaultDeviceIndex (bool forInput) const override;
    int getIndexOfDevice (juce::AudioIODevice* device, bool asInput) const override;
    bool hasSeparateInputsAndOutputs() const override { return false; }
    juce::AudioIODevice* createDevice (const juce::String& outputDeviceName, const juce::String& inputDeviceName) override;

    /** Why there's no device after scanForDevices() (empty when there is one). */
    juce::String getProblem() const { return problem; }

private:
    struct Entry
    {
        juce::String name;
        int type = -1;
        juce::String output, input;
    };

    /** A new second device for an entry, after its type looked again (it was unplugged, say). */
    std::unique_ptr<juce::AudioIODevice> remakeSecond (const juce::String& entryName);

    std::unique_ptr<VirgilAudioIODeviceType> virgil;
    MakeTypes makeTypes;
    juce::OwnedArray<juce::AudioIODeviceType> others; // made at the first scan that finds Virgil
    bool made = false;
    std::vector<Entry> entries;
    int defaultEntry = -1;
    juce::String problem;

    JUCE_DECLARE_WEAK_REFERENCEABLE (VirgilPlusAudioIODeviceType)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VirgilPlusAudioIODeviceType)
};

} // namespace livedaw

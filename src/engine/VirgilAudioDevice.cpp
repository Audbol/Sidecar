#include "engine/VirgilAudioDevice.h"

#if LIVEDAW_VIRGIL
 JUCE_BEGIN_IGNORE_WARNINGS_MSVC (4324) // Virgil's header pads its atomics to cache lines on purpose
 #include "virgil/client.h"
 #include "virgil/platform.h"
 JUCE_END_IGNORE_WARNINGS_MSVC

 #include <atomic>
 #include <cstring>
 #include <tuple>
 #include <utility>
 #include <vector>
#endif

namespace livedaw
{
#if LIVEDAW_VIRGIL
namespace
{
constexpr int64_t kSecondNs = 1000000000LL;

juce::String deviceNameOf (const virgil::Client& client)
{
    const auto* h = client.header();
    const auto name = juce::String::fromUTF8 (h->device_name, (int) strnlen (h->device_name, sizeof (h->device_name))).trim();
    return name.isNotEmpty() ? name : juce::String (VirgilAudioIODeviceType::kTypeName);
}

/** The device: a thread that calls the callback on Virgil's media-clock block boundaries. */
class VirgilAudioIODevice final : public juce::AudioIODevice,
                                  public AudioDeviceNotes,
                                  private juce::Thread
{
public:
    VirgilAudioIODevice (const juce::String& name, juce::String shm)
        : juce::AudioIODevice (name, VirgilAudioIODeviceType::kTypeName),
          juce::Thread ("Sidecar Virgil audio"),
          shmName (std::move (shm))
    {
        // The setup page asks for channels and rates before opening.
        virgil::Client probe;
        if (probe.open (shmName.toStdString()))
            describe (probe);
        else
            lastError = juce::String::fromUTF8 (probe.open_error().c_str());
    }

    ~VirgilAudioIODevice() override { close(); }

    juce::StringArray getOutputChannelNames() override { return outNames; }
    juce::StringArray getInputChannelNames() override { return inNames; }
    juce::Array<double> getAvailableSampleRates() override { return { rate > 0 ? (double) rate : 48000.0 }; }

    juce::Array<int> getAvailableBufferSizes() override
    {
        juce::Array<int> sizes;
        for (const int s : { 16, 32, 48, 64, 96, 128, 192, 256, 384, 512, 1024, 2048 })
            if (ringFrames == 0 || (uint32_t) s < ringFrames / 4)
                sizes.add (s);
        return sizes;
    }

    int getDefaultBufferSize() override { return 128; }

    juce::String open (const juce::BigInteger& inputChannels, const juce::BigInteger& outputChannels, double, int newBufferSize) override
    {
        close();
        if (! client.open (shmName.toStdString()))
            return lastError = juce::String::fromUTF8 (client.open_error().c_str());
        describe (client);

        const auto clip = [] (juce::BigInteger channels, int count)
        {
            channels.setRange (count, juce::jmax (0, channels.getHighestBit() + 1 - count), false);
            return channels;
        };
        activeInputs = clip (inputChannels, (int) client.rx_channels());
        activeOutputs = clip (outputChannels, (int) client.tx_channels());
        const auto sizes = getAvailableBufferSizes();
        if (sizes.isEmpty())
        {
            client.close();
            return lastError = "Virgil's soundcard has too short a ring for any block size";
        }
        bufferSize = newBufferSize > 0 ? juce::jlimit (sizes.getFirst(), sizes.getLast(), newBufferSize) : getDefaultBufferSize();

        if (! activeOutputs.isZero() && ! client.acquire_tx_slot ("Sidecar"))
        {
            client.close();
            return lastError = "Virgil has no free playback slot: close another program that plays to it";
        }
        lastError.clear();
        layoutChanged = false;
        opened = true;
        return {};
    }

    void close() override
    {
        stop();
        client.close(); // gives the playback slot back
        opened = false;
    }

    bool isOpen() override { return opened; }

    void start (juce::AudioIODeviceCallback* newCallback) override
    {
        if (! opened || newCallback == nullptr)
            return;
        stop();
        newCallback->audioDeviceAboutToStart (this);
        {
            const juce::ScopedLock sl (callbackLock);
            callback = newCallback;
        }
        client.set_tx_active (true);
        startThread (juce::Thread::Priority::highest); // run() asks for the OS's real-time class itself
    }

    void stop() override
    {
        juce::AudioIODeviceCallback* previous = nullptr;
        {
            const juce::ScopedLock sl (callbackLock); // waits for a callback in progress
            previous = std::exchange (callback, nullptr);
        }
        stopThread (4000);
        serviceDown = false;
        if (client.is_open())
            client.set_tx_active (false);
        if (previous != nullptr)
            previous->audioDeviceStopped();
    }

    // All of its channels are Virgil's.
    int getVirgilChannels (bool inputs) const override { return (int) (inputs ? rxChannels : txChannels); }

    juce::String getDropoutNote() const override
    {
        return serviceDown.load() ? juce::String ("Virgil's service stopped: its channels are silent until it's back") : juce::String();
    }

    bool isPlaying() override
    {
        const juce::ScopedLock sl (callbackLock);
        return callback != nullptr && isThreadRunning();
    }

    juce::String getLastError() override { return lastError; }
    int getCurrentBufferSizeSamples() override { return bufferSize; }
    double getCurrentSampleRate() override { return rate > 0 ? (double) rate : 48000.0; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { return activeOutputs; }
    juce::BigInteger getActiveInputChannels() const override { return activeInputs; }
    // Virgil's side only, as its ASIO driver reports it: the network's own latency comes on top.
    int getOutputLatencyInSamples() override { return bufferSize + (int) txLead; }
    int getInputLatencyInSamples() override { return bufferSize + (int) rxLatency; }
    int getXRunCount() const noexcept override { return xruns.load(); }

private:
    void describe (const virgil::Client& c)
    {
        rate = c.sample_rate();
        ringFrames = c.ring_frames();
        rxLatency = c.rx_latency_frames();
        txLead = c.tx_lead_frames();
        rxChannels = c.rx_channels();
        txChannels = c.tx_channels();
        inNames.clear();
        outNames.clear();
        for (uint32_t i = 0; i < rxChannels; ++i)
        {
            const auto n = juce::String::fromUTF8 (c.channel_name (false, i).c_str());
            inNames.add (n.isNotEmpty() ? n : "In " + juce::String (i + 1));
        }
        for (uint32_t i = 0; i < txChannels; ++i)
        {
            const auto n = juce::String::fromUTF8 (c.channel_name (true, i).c_str());
            outNames.add (n.isNotEmpty() ? n : "Out " + juce::String (i + 1));
        }
    }

    void report (const juce::String& message)
    {
        const juce::ScopedLock sl (callbackLock);
        if (callback != nullptr)
            callback->audioDeviceError (message);
    }

    /** Virgil's service went away: find it again (the same rate and channels), or say why not. */
    bool reconnect (bool hadSlot)
    {
        // Everything this thread worked out from the layout: any of it changed (a new latency
        // setting, say) and the device is opened again rather than reading at the old places.
        const auto before = std::make_tuple (rate, rxChannels, txChannels, ringFrames, rxLatency, txLead);
        if (! client.open (shmName.toStdString()) || ! client.heartbeat_fresh (2 * kSecondNs))
        {
            client.close();
            return false;
        }
        if (std::make_tuple (client.sample_rate(), client.rx_channels(), client.tx_channels(), client.ring_frames(),
                             client.rx_latency_frames(), client.tx_lead_frames())
            != before)
        {
            client.close();
            layoutChanged = true;
            // An error on purpose: Sidecar closes the device and opens it again, with the new layout.
            report ("Virgil's soundcard came back with other settings (rate, channels or latency): opening it again");
            return false;
        }
        if (hadSlot && client.acquire_tx_slot ("Sidecar"))
            client.set_tx_active (true);
        return true;
    }

    void run() override
    {
        const uint32_t B = (uint32_t) bufferSize;
        virgil::set_realtime_priority (0, (int64_t) B * kSecondNs / juce::jmax (1u, rate));
        const bool hadSlot = client.has_tx_slot();

        std::vector<int> inMap, outMap; // the active channels, in order
        for (int i = 0; i <= activeInputs.getHighestBit(); ++i)
            if (activeInputs[i])
                inMap.push_back (i);
        for (int i = 0; i <= activeOutputs.getHighestBit(); ++i)
            if (activeOutputs[i])
                outMap.push_back (i);
        const int numIns = (int) inMap.size(), numOuts = (int) outMap.size();
        juce::AudioBuffer<float> ins (juce::jmax (1, numIns), (int) B);
        juce::AudioBuffer<float> outs (juce::jmax (1, numOuts), (int) B);

        uint64_t hostTimeNs = 0;
        juce::AudioIODeviceCallbackContext context;
        context.hostTimeNs = &hostTimeNs;

        // How far the next block may sit from "now" before starting again from the clock: a
        // couple of blocks ahead, a quarter of the ring behind. Never sleep long on one anchor.
        const uint64_t maxAhead = 2 * (uint64_t) B + rate / 20;
        const uint64_t maxBehind = ringFrames / 4;
        const int64_t maxSleepNs = 20000000;

        virgil::Client::AnchorCache cache;
        virgil::ClockAnchor anchor;
        bool haveAnchor = false, aligned = false, down = false;
        uint64_t steps = 0, t = 0;
        int64_t nextTry = 0;

        while (! threadShouldExit())
        {
            const int64_t nowNs = virgil::mono_ns();
            const bool live = client.is_open() && client.heartbeat_fresh (2 * kSecondNs);
            if (live)
                down = serviceDown = false;
            else
            {
                if (! down)
                {
                    // A note, not an error: an error makes Sidecar close the device, and the
                    // mixer would stop with it until the service is back.
                    down = serviceDown = true;
                    ++xruns;
                }
                if (! layoutChanged && nowNs >= nextTry)
                {
                    nextTry = nowNs + kSecondNs;
                    if (reconnect (hadSlot))
                    {
                        down = serviceDown = false;
                        aligned = false; // a new timeline
                        cache = {};
                        continue;
                    }
                }
            }

            if (client.is_open())
            {
                const uint64_t currentSteps = client.clock_steps();
                virgil::ClockAnchor a;
                if (client.anchor (&a, currentSteps, &cache))
                {
                    anchor = a;
                    haveAnchor = true;
                    if (currentSteps != steps)
                    {
                        steps = currentSteps;
                        aligned = false; // the clock stepped: positions from before mean nothing
                    }
                }
                else if (! haveAnchor)
                {
                    virgil::sleep_until_ns (nowNs + 1000000); // the service is mid-update
                    continue;
                }
            }
            if (! haveAnchor)
            {
                virgil::sleep_until_ns (nowNs + 10000000);
                continue;
            }

            const double nowFrame = anchor.frame_at (nowNs);
            if (! aligned || (double) t > nowFrame + (double) maxAhead)
            {
                t = ((uint64_t) nowFrame / B + 1) * B;
                aligned = true;
            }
            else if ((double) t + (double) maxBehind < nowFrame)
            {
                // Stalled so long that the rings no longer hold those frames: skip to the next boundary.
                t = ((uint64_t) nowFrame / B + 1) * B;
                ++xruns;
            }
            const int64_t deadline = anchor.host_ns_at ((double) t);
            if (deadline - nowNs > maxSleepNs)
            {
                virgil::sleep_until_ns (nowNs + maxSleepNs);
                continue;
            }
            virgil::sleep_until_ns (deadline, 50000);
            if (threadShouldExit())
                break;

            // Inputs: the block that ended Virgil's receive latency ago.
            const bool reading = live && client.is_open();
            const uint64_t inStart = t - B - rxLatency;
            if (! reading)
                ins.clear();
            else
                // Frame by frame: the ring is interleaved, so each frame is read in one pass
                // (a channel at a time touched a new cache line per sample).
            {
                auto* const* dst = ins.getArrayOfWritePointers();
                for (uint32_t f = 0; f < B; ++f)
                {
                    const float* frame = client.rx_frame (inStart + f);
                    for (int i = 0; i < numIns; ++i)
                        dst[i][f] = frame[inMap[(size_t) i]];
                }
            }

            hostTimeNs = (uint64_t) deadline;
            {
                const juce::ScopedLock sl (callbackLock);
                if (callback != nullptr)
                {
                    outs.clear();
                    callback->audioDeviceIOCallbackWithContext (ins.getArrayOfReadPointers(), numIns, outs.getArrayOfWritePointers(),
                                                                numOuts, (int) B, context);
                }
            }

            // Outputs: one block plus Virgil's transmit lead ahead. Frames Virgil has already
            // taken (this thread came back very late) are dropped, not left to play a ring later.
            if (live && client.has_tx_slot())
            {
                const uint64_t outStart = t + B + txLead;
                const uint64_t horizon = client.tx_horizon();
                if (outStart < horizon)
                    client.note_late (std::min<uint64_t> (B, horizon - outStart));
                for (uint32_t f = 0; f < B; ++f)
                {
                    if (outStart + f < horizon)
                        continue;
                    float* dst = client.tx_frame (outStart + f);
                    std::memset (dst, 0, sizeof (float) * txChannels);
                    for (int o = 0; o < numOuts; ++o)
                        dst[outMap[(size_t) o]] = outs.getSample (o, (int) f);
                }
                client.note_written (outStart + B);
                client.touch();
            }
            t += B;
        }
    }

    const juce::String shmName;
    virgil::Client client; // the thread's while it runs; the message thread's otherwise
    juce::CriticalSection callbackLock;
    juce::AudioIODeviceCallback* callback = nullptr;
    juce::StringArray inNames, outNames;
    juce::BigInteger activeInputs, activeOutputs;
    juce::String lastError;
    uint32_t rate = 0, ringFrames = 0, rxLatency = 0, txLead = 0, rxChannels = 0, txChannels = 0;
    int bufferSize = 128;
    bool opened = false, layoutChanged = false;
    std::atomic<int> xruns { 0 };
    std::atomic<bool> serviceDown { false }; // the thread's; read anywhere
};
} // namespace

VirgilAudioIODeviceType::VirgilAudioIODeviceType (juce::String shm) : juce::AudioIODeviceType (kTypeName), shmName (std::move (shm)) {}

bool VirgilAudioIODeviceType::isAvailable() noexcept { return true; }

void VirgilAudioIODeviceType::scanForDevices()
{
    virgil::Client client;
    if (client.open (shmName.toStdString()))
    {
        deviceName = deviceNameOf (client);
        problem.clear();
    }
    else
    {
        deviceName.clear();
        problem = juce::String::fromUTF8 (client.open_error().c_str());
    }
}

juce::AudioIODevice* VirgilAudioIODeviceType::createDevice (const juce::String& outputDeviceName, const juce::String& inputDeviceName)
{
    const auto name = outputDeviceName.isNotEmpty() ? outputDeviceName : inputDeviceName;
    if (deviceName.isEmpty() || (name.isNotEmpty() && name != deviceName))
        return nullptr;
    return new VirgilAudioIODevice (deviceName, shmName);
}
#else
VirgilAudioIODeviceType::VirgilAudioIODeviceType (juce::String shm) : juce::AudioIODeviceType (kTypeName), shmName (std::move (shm)) {}

bool VirgilAudioIODeviceType::isAvailable() noexcept { return false; }

void VirgilAudioIODeviceType::scanForDevices() { problem = "this build of Sidecar has no Virgil"; }

juce::AudioIODevice* VirgilAudioIODeviceType::createDevice (const juce::String&, const juce::String&) { return nullptr; }
#endif

juce::StringArray VirgilAudioIODeviceType::getDeviceNames (bool) const
{
    return deviceName.isNotEmpty() ? juce::StringArray (deviceName) : juce::StringArray();
}

int VirgilAudioIODeviceType::getDefaultDeviceIndex (bool) const
{
    return deviceName.isNotEmpty() ? 0 : -1;
}

int VirgilAudioIODeviceType::getIndexOfDevice (juce::AudioIODevice* device, bool) const
{
    return device != nullptr && deviceName.isNotEmpty() && device->getName() == deviceName ? 0 : -1;
}

} // namespace livedaw

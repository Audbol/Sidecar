#include "engine/AudioDeviceNotes.h"
#include "engine/VirgilAudioDevice.h"
#include "engine/VirgilPlusDevice.h"
#include "Sanitized.h"

#include <juce_audio_devices/juce_audio_devices.h>

#if LIVEDAW_VIRGIL
 JUCE_BEGIN_IGNORE_WARNINGS_MSVC (4324) // Virgil's header pads its atomics to cache lines on purpose
 #include "virgil/platform.h"
 #include "virgil/shm.h"
 #include "virgil/shm_layout.h"
 JUCE_END_IGNORE_WARNINGS_MSVC

 #include <array>
 #include <atomic>
 #include <cmath>
 #include <cstring>
 #include <thread>

namespace
{
/** A stand-in for Virgil's service: its shared memory with a layout, a media clock running
    at the nominal rate on this computer's clock, and a tick that keeps the heartbeat and the
    playback horizon going. Received audio is a ramp: frame f carries (f mod 256) / 256 on the
    first channel, so a reader can tell whether it took every frame in order. */
class FakeVirgil
{
public:
    static constexpr uint32_t kRate = 48000, kRx = 4, kTx = 4, kRing = 8192, kPeriod = 48, kRxLatency = 192, kTxLead = 96;

    explicit FakeVirgil (std::string baseName) : name (std::move (baseName)) {}
    ~FakeVirgil() { pause(); }

    bool create()
    {
        if (! shm.create (virgil::shm_generation_name (name, 0), virgil::shm_total_bytes (kRing, kTx, kRx)))
            return false;
        h = static_cast<virgil::ShmHeader*> (shm.data());
        h->magic = virgil::kShmMagic;
        h->version = virgil::kShmVersion;
        h->total_bytes = virgil::shm_total_bytes (kRing, kTx, kRx);
        h->sample_rate = kRate;
        h->tx_channels = kTx;
        h->rx_channels = kRx;
        h->ring_frames = kRing;
        h->period_frames = kPeriod;
        h->rx_latency_frames = kRxLatency;
        h->tx_lead_frames = kTxLead;
        std::memcpy (h->device_name, "Virgil-test", sizeof ("Virgil-test"));
        std::memcpy (h->rx_names[0], "Stage left", sizeof ("Stage left"));
        h->names_seq.store (1);
        virgil::publish_anchor (h, virgil::ClockAnchor { virgil::mono_ns(), 1000000, kRate * 1e-9 });
        float* rx = virgil::rx_ring (h);
        for (uint32_t f = 0; f < kRing; ++f)
            rx[(size_t) f * kRx] = (float) (f % 256) / 256.0f;
        h->state.store (virgil::kStateFreeRun);
        resume();
        return true;
    }

    /** The service stops ticking (as if it stopped), or ticks again. */
    void pause()
    {
        running = false;
        if (ticker.joinable())
            ticker.join();
    }

    void resume()
    {
        pause();
        running = true;
        ticker = std::thread ([this] {
            // Virgil's service ticks on a real-time thread (on macOS a 1 ms sleep can last many).
            virgil::set_realtime_priority (0, 1000000);
            while (running)
            {
                virgil::ClockAnchor a;
                if (virgil::read_anchor (h, &a))
                    h->now_frames.store ((uint64_t) a.frame_at (virgil::mono_ns()));
                h->heartbeat_ns.store (virgil::mono_ns());
                std::this_thread::sleep_for (std::chrono::milliseconds (1));
            }
        });
    }

    virgil::ShmHeader* header() const { return h; }

private:
    std::string name;
    virgil::SharedMemory shm;
    virgil::ShmHeader* h = nullptr;
    std::atomic<bool> running { false };
    std::thread ticker;
};

/** Counts blocks, checks that the input ramp runs on without a frame missing or repeated,
    and plays a fixed value on each output. */
struct Recorder final : juce::AudioIODeviceCallback
{
    std::atomic<int> blocks { 0 }, seams { 0 }, joined { 0 }, brokenInside { 0 }, soundingBlocks { 0 }, errors { 0 };
    float last = -1.0f;

    static bool follows (float a, float b) { return juce::roundToInt (b * 256.0f) == (juce::roundToInt (a * 256.0f) + 1) % 256; }

    void audioDeviceIOCallbackWithContext (const float* const* ins, int numIns, float* const* outs, int numOuts, int n,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        if (numIns > 0)
        {
            bool sounding = false;
            for (int f = 0; f < n; ++f)
            {
                sounding = sounding || ins[0][f] != 0.0f;
                if (f > 0 && ! follows (ins[0][f - 1], ins[0][f]))
                    ++brokenInside;
            }
            if (sounding)
            {
                if (last >= 0.0f)
                {
                    ++seams;
                    if (follows (last, ins[0][0]))
                        ++joined;
                }
                last = ins[0][n - 1];
                ++soundingBlocks;
            }
            else
                last = -1.0f;
        }
        for (int c = 0; c < numOuts; ++c)
            juce::FloatVectorOperations::fill (outs[c], c == 0 ? 0.25f : -0.5f, n);
        ++blocks;
    }

    void audioDeviceAboutToStart (juce::AudioIODevice*) override {}
    void audioDeviceStopped() override {}
    void audioDeviceError (const juce::String&) override { ++errors; }
};

std::string testShmName (const char* what)
{
   #if JUCE_WINDOWS
    return "Local\\SidecarVirgilTest-" + std::string (what) + "-" + std::to_string (virgil::process_id());
   #else
    return "/sc-virgil-" + std::string (what) + "-" + std::to_string (virgil::process_id()); // macOS allows 31 characters
   #endif
}

juce::String dropoutNote (juce::AudioIODevice& d)
{
    auto* notes = dynamic_cast<livedaw::AudioDeviceNotes*> (&d);
    return notes != nullptr ? notes->getDropoutNote() : juce::String ("(no notes)");
}

/** Waits `ms`, doing what the pair's own timer does in Sidecar every 500 ms (the tests have no
    message loop): look at the parts. */
void watch (juce::AudioIODevice& d, int ms)
{
    auto* notes = dynamic_cast<livedaw::AudioDeviceNotes*> (&d);
    for (int t = 0; t < ms; t += 100)
    {
        juce::Thread::sleep (100);
        if (notes != nullptr)
            notes->checkParts();
    }
}

/** A second interface with a clock of its own. */
struct FakeSpec
{
    juce::String name { "Fake 2x2" };
    int ins = 2, outs = 2, block = 256;
    double rate = 44100.0, ppm = 150.0;
};

class FakeInterface;

/** What the stand-ins share with the test: switches, and what each output got last. */
struct FakeWorld
{
    std::atomic<bool> quiet { false };     // the driver stops calling back
    std::atomic<bool> unplugged { false }; // opening fails
    std::atomic<int> made { 0 };
    std::atomic<FakeInterface*> latest { nullptr };
    std::array<std::atomic<float>, 80> lastOut {};
};

/** Its inputs are steady values (inputValue()); with more than 64 inputs, inputs 63 and 64
    (either side of the bridge's groups of 64) carry the same ramp instead. */
class FakeInterface final : public juce::AudioIODevice, private juce::Thread
{
public:
    FakeInterface (const FakeSpec& s, FakeWorld& w)
        : juce::AudioIODevice (s.name, "Fake interface"), juce::Thread ("Fake interface"), spec (s), world (w), block (s.block)
    {
        ++world.made;
        world.latest = this;
    }

    ~FakeInterface() override
    {
        close();
        auto* me = this;
        world.latest.compare_exchange_strong (me, nullptr);
    }

    static float inputValue (int c) { return c == 0 ? 0.5f : c == 1 ? -0.25f : (float) (c + 1) / 128.0f; }

    static juce::StringArray names (const char* prefix, int count)
    {
        juce::StringArray n;
        for (int c = 0; c < count; ++c)
            n.add (juce::String (prefix) + (count <= 26 ? juce::String::charToString ((juce::juce_wchar) ('A' + c)) : juce::String (c + 1)));
        return n;
    }

    juce::StringArray getOutputChannelNames() override { return names ("Out ", spec.outs); }
    juce::StringArray getInputChannelNames() override { return names ("In ", spec.ins); }
    juce::Array<double> getAvailableSampleRates() override { return { spec.rate }; }
    juce::Array<int> getAvailableBufferSizes() override { return { spec.block }; }
    int getDefaultBufferSize() override { return spec.block; }

    juce::String open (const juce::BigInteger& ins, const juce::BigInteger& outs, double, int) override
    {
        if (world.unplugged)
            return "not connected";
        activeIns = ins.getBitRange (0, spec.ins);
        activeOuts = outs.getBitRange (0, spec.outs);
        opened = true;
        return {};
    }

    void close() override
    {
        stop();
        opened = false;
    }

    bool isOpen() override { return opened; }

    void start (juce::AudioIODeviceCallback* c) override
    {
        if (! opened || c == nullptr)
            return;
        stop();
        c->audioDeviceAboutToStart (this);
        callback = c;
        startThread (juce::Thread::Priority::highest);
    }

    void stop() override
    {
        stopThread (2000);
        if (auto* c = std::exchange (callback, nullptr))
            c->audioDeviceStopped();
    }

    /** As JUCE's ASIO device does when the driver's panel changes the block size: stops, then
        starts again with the same callback. */
    void restartWithBlock (int newBlock)
    {
        auto* c = callback;
        stopThread (2000);
        if (c != nullptr)
            c->audioDeviceStopped();
        block = newBlock;
        if (c != nullptr)
        {
            c->audioDeviceAboutToStart (this);
            startThread (juce::Thread::Priority::highest);
        }
    }

    bool isPlaying() override { return isThreadRunning(); }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return block; }
    double getCurrentSampleRate() override { return spec.rate; }
    int getCurrentBitDepth() override { return 24; }
    juce::BigInteger getActiveOutputChannels() const override { return activeOuts; }
    juce::BigInteger getActiveInputChannels() const override { return activeIns; }
    int getOutputLatencyInSamples() override { return block; }
    int getInputLatencyInSamples() override { return block; }
    int getXRunCount() const noexcept override { return -1; } // as many drivers: can't tell

private:
    void run() override
    {
        const int numIns = activeIns.countNumberOfSetBits(), numOuts = activeOuts.countNumberOfSetBits(), n = block;
        juce::AudioBuffer<float> ins (juce::jmax (1, numIns), n), outs (juce::jmax (1, numOuts), n);
        for (int c = 0; c < numIns; ++c)
            juce::FloatVectorOperations::fill (ins.getWritePointer (c), inputValue (c), n);
        const bool ramp = numIns > 64;
        const double blockNs = n / (spec.rate * (1.0 + spec.ppm * 1e-6)) * 1e9;
        // A real interface calls back on a real-time thread: without one, macOS (GitHub's
        // VMs above all) wakes this loop late and the bridges run dry.
        virgil::set_realtime_priority (0, (int64_t) blockNs);
        const int64_t origin = virgil::mono_ns();
        juce::AudioIODeviceCallbackContext context;
        uint64_t frame = 0;
        for (int64_t k = 1; ! threadShouldExit(); ++k)
        {
            virgil::sleep_until_ns (origin + (int64_t) (blockNs * (double) k));
            if (world.quiet)
                continue;
            if (ramp)
                for (int f = 0; f < n; ++f)
                {
                    const auto v = (float) ((frame + (uint64_t) f) % 64) / 64.0f;
                    ins.setSample (63, f, v);
                    ins.setSample (64, f, v);
                }
            frame += (uint64_t) n;
            callback->audioDeviceIOCallbackWithContext (ins.getArrayOfReadPointers(), numIns, outs.getArrayOfWritePointers(), numOuts,
                                                        n, context);
            for (int c = 0; c < numOuts && c < (int) world.lastOut.size(); ++c)
                world.lastOut[(size_t) c] = outs.getSample (c, n - 1);
        }
    }

    const FakeSpec spec;
    FakeWorld& world;
    juce::AudioIODeviceCallback* callback = nullptr;
    juce::BigInteger activeIns, activeOuts;
    int block;
    bool opened = false;
};

/** A type with one stand-in interface, and other names it lists (Virgil's own drivers, say). */
struct FakeInterfaceType final : juce::AudioIODeviceType
{
    FakeInterfaceType (FakeSpec s, FakeWorld& w, juce::StringArray more = {})
        : juce::AudioIODeviceType ("Fake interface"), spec (std::move (s)), world (w), others (std::move (more))
    {
    }
    void scanForDevices() override {}
    juce::StringArray getDeviceNames (bool) const override
    {
        juce::StringArray names (others);
        names.add (spec.name);
        return names;
    }
    int getDefaultDeviceIndex (bool) const override { return 0; }
    int getIndexOfDevice (juce::AudioIODevice* d, bool) const override { return d != nullptr ? getDeviceNames (false).indexOf (d->getName()) : -1; }
    bool hasSeparateInputsAndOutputs() const override { return false; }
    juce::AudioIODevice* createDevice (const juce::String& out, const juce::String& in) override
    {
        return (out.isNotEmpty() ? out : in) == spec.name ? new FakeInterface (spec, world) : nullptr;
    }
    const FakeSpec spec;
    FakeWorld& world;
    const juce::StringArray others;
};

/** The mixer's side of the pair: what each input brings last, fixed values to the second
    device's outputs (outValue()), and whether inputs 63 and 64 of the second device (either
    side of the groups of 64) match frame for frame. */
struct PairRecorder final : juce::AudioIODeviceCallback
{
    static constexpr int kSecond = (int) FakeVirgil::kRx; // the second device's first channel

    static float outValue (int k) { return k == 0 ? 0.25f : k == 1 ? -0.5f : (float) (k + 1) / 256.0f; }

    std::atomic<int> blocks { 0 }, compared { 0 }, mismatched { 0 };
    std::array<std::atomic<float>, 80> lastIn {};

    void audioDeviceIOCallbackWithContext (const float* const* ins, int numIns, float* const* outs, int numOuts, int n,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        for (int c = 0; c < numIns && c < (int) lastIn.size(); ++c)
            lastIn[(size_t) c] = ins[c][n - 1];
        if (numIns > kSecond + 64)
        {
            int bad = 0;
            for (int f = 0; f < n; ++f)
                bad += std::abs (ins[kSecond + 63][f] - ins[kSecond + 64][f]) > 1.0e-4f ? 1 : 0;
            compared += n;
            mismatched += bad;
        }
        for (int c = 0; c < numOuts; ++c)
            juce::FloatVectorOperations::fill (outs[c], c >= kSecond ? outValue (c - kSecond) : 0.0f, n);
        ++blocks;
    }
    void audioDeviceAboutToStart (juce::AudioIODevice*) override {}
    void audioDeviceStopped() override {}
};
} // namespace
#endif

/** Sidecar's own Virgil device type (src/engine/VirgilAudioDevice.cpp), against a stand-in
    for Virgil's service: it finds it, runs on its clock, reads every frame in order and
    writes where Virgil takes playback from, and rides out the service stopping. Then "Virgil
    + another device" (src/engine/VirgilPlusDevice.cpp) with stand-in interfaces: both sets of
    channels across two clocks and rates, the interface stopping, unplugged and back, its
    driver restarting with another block size, more than 64 channels. */
class VirgilDeviceTests final : public juce::UnitTest
{
public:
    VirgilDeviceTests() : juce::UnitTest ("Virgil device", "LiveDAW") {}

    void runTest() override
    {
        using livedaw::VirgilAudioIODeviceType;
       #if ! LIVEDAW_VIRGIL
        beginTest ("Built without Virgil: no devices");
        VirgilAudioIODeviceType none;
        none.scanForDevices();
        expect (none.getDeviceNames().isEmpty() && none.getProblem().isNotEmpty());
       #else
        beginTest ("No service running: no device, and Virgil's reason");
        {
            VirgilAudioIODeviceType type (testShmName ("none"));
            type.scanForDevices();
            expect (type.getDeviceNames().isEmpty());
            expect (type.getProblem().contains ("Virgil"), type.getProblem());
        }

        FakeVirgil service (testShmName ("run"));
        expect (service.create(), "the stand-in couldn't create its shared memory");
        VirgilAudioIODeviceType type (testShmName ("run"));
        type.scanForDevices();
        expectEquals (type.getDeviceNames().joinIntoString (","), juce::String ("Virgil-test"));
        std::unique_ptr<juce::AudioIODevice> device (type.createDevice ("Virgil-test", "Virgil-test"));
        expect (device != nullptr);
        if (device == nullptr)
            return;

        beginTest ("Channels, names, rate and latency come from Virgil");
        expectEquals (device->getInputChannelNames().size(), (int) FakeVirgil::kRx);
        expectEquals (device->getOutputChannelNames().size(), (int) FakeVirgil::kTx);
        expectEquals (device->getInputChannelNames()[0], juce::String ("Stage left"));
        expectEquals (device->getInputChannelNames()[1], juce::String ("In 2"));
        expect (device->getAvailableSampleRates() == juce::Array<double> { 48000.0 });
        juce::BigInteger two;
        two.setRange (0, 2, true);
        expectEquals (device->open (two, two, 48000.0, 64), juce::String());
        expectEquals (device->getCurrentBufferSizeSamples(), 64);
        expectEquals (device->getInputLatencyInSamples(), 64 + (int) FakeVirgil::kRxLatency);
        expectEquals (device->getOutputLatencyInSamples(), 64 + (int) FakeVirgil::kTxLead);
        auto& slot = service.header()->clients[0];
        expectEquals (juce::String (slot.name), juce::String ("Sidecar"));

        beginTest ("Runs on Virgil's clock: every input frame in order, outputs where Virgil takes them");
        Recorder recorder;
        const double startedMs = juce::Time::getMillisecondCounterHiRes();
        device->start (&recorder);
        juce::Thread::sleep (400);
        const int blocks = recorder.blocks.load();
        // 64-frame blocks at 48 kHz: 0.75 a millisecond, 300 in 400 ms. Against the time that
        // passed, not the 400 asked for: a busy machine's sleep lasts longer (GitHub's macOS VMs
        // by a quarter), and it may lose a few blocks.
        const double elapsedMs = juce::Time::getMillisecondCounterHiRes() - startedMs;
        const double expected = elapsedMs * 48.0 / 64.0;
        expect (blocks > expected * 0.5 && blocks < expected * 1.1,
                "blocks: " + juce::String (blocks) + " in " + juce::String (elapsedMs, 1) + " ms");
        expectEquals (recorder.brokenInside.load(), 0);
        expect (recorder.joined.load() >= recorder.seams.load() * 9 / 10,
                juce::String (recorder.joined.load()) + " of " + juce::String (recorder.seams.load()) + " blocks follow on");
        const uint64_t written = slot.written_until.load();
        expect (slot.active.load() == 1 && written > 0);
        const float* tx = virgil::tx_ring (service.header(), 0) + (size_t) ((written - 1) & (FakeVirgil::kRing - 1)) * FakeVirgil::kTx;
        expect (tx[0] == 0.25f && tx[1] == -0.5f && tx[2] == 0.0f && tx[3] == 0.0f);
        expectEquals (dropoutNote (*device), juce::String());

        beginTest ("The service stops: silent inputs, the callback carries on and says so (not as an error); it comes back: sound again");
        service.pause();
        juce::Thread::sleep (2600);
        expect (dropoutNote (*device).contains ("Virgil's service"), dropoutNote (*device));
        expectEquals (recorder.errors.load(), 0); // an error would make Sidecar close the device
        const int soundingBefore = recorder.soundingBlocks.load(), blocksBefore = recorder.blocks.load();
        juce::Thread::sleep (300);
        expect (recorder.blocks.load() > blocksBefore + 100);
        expectEquals (recorder.soundingBlocks.load(), soundingBefore);
        service.resume();
        juce::Thread::sleep (1600);
        expect (recorder.soundingBlocks.load() > soundingBefore + 100, "no sound after the service came back");
        expectEquals (juce::String (slot.name), juce::String ("Sidecar"));
        expectEquals (dropoutNote (*device), juce::String());

        device->stop();
        device->close();
        expect (slot.pid.load() == 0, "the playback slot wasn't given back");
        device.reset();

        FakeWorld world;
        livedaw::VirgilPlusAudioIODeviceType pairType (testShmName ("run"), [&world] (juce::OwnedArray<juce::AudioIODeviceType>& types)
                                                       { types.add (new FakeInterfaceType ({}, world, { "Virgil", "Virgil-test" })); });

        beginTest ("Virgil + another device: lists the second devices, but not Virgil's own drivers");
        pairType.scanForDevices();
        expectEquals (pairType.getDeviceNames().joinIntoString (","), juce::String ("Fake 2x2 (Fake interface)"));
        expectEquals (pairType.getDefaultDeviceIndex (false), 0);

        beginTest ("Virgil + another device: both sets of channels, the second one bridged across its own clock and rate");
        std::unique_ptr<juce::AudioIODevice> pair (pairType.createDevice ("Fake 2x2 (Fake interface)", {}));
        expect (pair != nullptr);
        if (pair == nullptr)
            return;
        expectEquals (pair->getInputChannelNames().joinIntoString (","), juce::String ("Stage left,In 2,In 3,In 4,In A,In B"));
        expectEquals (pair->getOutputChannelNames().size(), 6);
        juce::BigInteger six;
        six.setRange (0, 6, true);
        expectEquals (pair->open (six, six, 48000.0, 64), juce::String());
        expectEquals (pair->getCurrentSampleRate(), 48000.0);
        expect (pair->getActiveInputChannels() == six && pair->getActiveOutputChannels() == six);

        PairRecorder mixer;
        const auto secondIn = [&mixer] (int k) { return mixer.lastIn[(size_t) (PairRecorder::kSecond + k)].load(); };
        pair->start (&mixer);
        watch (*pair, 1500);
        expect (mixer.blocks.load() > 600, "blocks: " + juce::String (mixer.blocks.load()));
        expectWithinAbsoluteError (secondIn (0), 0.5f, 0.01f);
        expectWithinAbsoluteError (secondIn (1), -0.25f, 0.01f);
        expectWithinAbsoluteError (world.lastOut[0].load(), 0.25f, 0.01f);
        expectWithinAbsoluteError (world.lastOut[1].load(), -0.5f, 0.01f);
        expectEquals (pair->getXRunCount(), 0); // the interface's -1 ("can't tell") doesn't count
        expectEquals (dropoutNote (*pair), juce::String());
        const auto bridgeNote = dynamic_cast<livedaw::AudioDeviceNotes&> (*pair).getBridgeNote();
        expect (bridgeNote.startsWith ("Fake 2x2: inputs +") && bridgeNote.contains ("ppm") && bridgeNote.contains ("44.1 kHz"), bridgeNote);

        beginTest ("The second device stops calling back: Virgil's side carries on, the device says so, and takes it back");
        world.quiet = true;
        watch (*pair, 1800);
        expect (dropoutNote (*pair).contains ("Fake 2x2 stopped"), dropoutNote (*pair));
        const int blocksWhileQuiet = mixer.blocks.load();
        watch (*pair, 300);
        expect (mixer.blocks.load() > blocksWhileQuiet + 100, "the mixer stopped with the second device");
        expectWithinAbsoluteError (secondIn (0), 0.0f, 0.0001f);
        world.quiet = false;
        watch (*pair, 1500);
        expectEquals (dropoutNote (*pair), juce::String());
        expectWithinAbsoluteError (secondIn (0), 0.5f, 0.01f);
        expectWithinAbsoluteError (world.lastOut[0].load(), 0.25f, 0.01f);

        beginTest ("Unplugged while playing, and back: opened again, a new device if need be");
        const int madeBefore = world.made.load();
        world.unplugged = true;
        world.quiet = true;
        watch (*pair, 2800); // a second to notice, a second's grace, then the first try fails
        expect (dropoutNote (*pair).contains ("not connected"), dropoutNote (*pair));
        expect (world.made.load() > madeBefore, "no new device was made for it");
        world.quiet = false;
        world.unplugged = false;
        watch (*pair, 3000); // the next try comes 2 s after the first
        expectEquals (dropoutNote (*pair), juce::String());
        watch (*pair, 1000);
        expectWithinAbsoluteError (secondIn (0), 0.5f, 0.01f);
        expectWithinAbsoluteError (world.lastOut[1].load(), -0.5f, 0.01f);

        beginTest ("The second device's driver restarts itself with another block size: the bridges follow");
        auto* fake = world.latest.load();
        expect (fake != nullptr);
        if (fake != nullptr)
            fake->restartWithBlock (512);
        world.lastOut[0] = 0.0f;
        watch (*pair, 1500);
        expectEquals (dropoutNote (*pair), juce::String());
        expectWithinAbsoluteError (secondIn (1), -0.25f, 0.01f);
        expectWithinAbsoluteError (world.lastOut[0].load(), 0.25f, 0.01f);

        pair->stop();
        pair->close();
        expect (slot.pid.load() == 0, "the pair didn't give Virgil's playback slot back");
        pair.reset();

        beginTest ("The second device can't open: an error that names it, and Virgil's playback slot given back");
        world.unplugged = true;
        pair.reset (pairType.createDevice ("Fake 2x2 (Fake interface)", {}));
        expect (pair != nullptr);
        if (pair != nullptr)
        {
            const auto error = pair->open (six, six, 48000.0, 64);
            expect (error.contains ("Fake 2x2") && error.contains ("not connected"), error);
            expect (slot.pid.load() == 0, "a failed open kept Virgil's playback slot");
            pair.reset();
        }
        world.unplugged = false;

        beginTest ("A second device of 70 channels at Virgil's rate: all of them come across, the groups of 64 in step");
        {
            FakeWorld bigWorld;
            FakeSpec big;
            big.name = "Fake 70";
            big.ins = big.outs = 70;
            big.rate = 48000.0;
            big.ppm = -100.0;
            livedaw::VirgilPlusAudioIODeviceType bigType (testShmName ("run"), [&] (juce::OwnedArray<juce::AudioIODeviceType>& types)
                                                          { types.add (new FakeInterfaceType (big, bigWorld)); });
            bigType.scanForDevices();
            std::unique_ptr<juce::AudioIODevice> bigPair (bigType.createDevice ("Fake 70 (Fake interface)", {}));
            expect (bigPair != nullptr);
            if (bigPair == nullptr)
                return;
            juce::BigInteger all;
            all.setRange (0, (int) FakeVirgil::kRx + 70, true);
            expectEquals (bigPair->open (all, all, 48000.0, 128), juce::String());
            expectEquals (bigPair->getActiveInputChannels().countNumberOfSetBits(), (int) FakeVirgil::kRx + 70);
            PairRecorder bigMixer;
            bigPair->start (&bigMixer);
            watch (*bigPair, 1500);
            // A sanitizer build is too slow to keep 70 channels' bridges fed all the time: it
            // waits (up to 10 s) for a moment when the second group's outputs carry their values
            // and enough frames have been compared (the bridges may link late).
            const auto outputsCarried = [&]
            {
                return std::abs (bigWorld.lastOut[69].load() - PairRecorder::outValue (69)) < 0.01f
                    && std::abs (bigWorld.lastOut[64].load() - PairRecorder::outValue (64)) < 0.01f
                    && bigMixer.compared.load() > 10000;
            };
            for (int t = 0; LIVEDAW_TESTS_SANITIZED && t < 100 && ! outputsCarried(); ++t)
                watch (*bigPair, 100);
            expectWithinAbsoluteError (bigMixer.lastIn[(size_t) PairRecorder::kSecond].load(), 0.5f, 0.01f);
            expectWithinAbsoluteError (bigMixer.lastIn[(size_t) PairRecorder::kSecond + 69].load(), FakeInterface::inputValue (69), 0.01f);
            expectWithinAbsoluteError (bigWorld.lastOut[69].load(), PairRecorder::outValue (69), 0.01f);
            expectWithinAbsoluteError (bigWorld.lastOut[64].load(), PairRecorder::outValue (64), 0.01f);
            expect (bigMixer.compared.load() > 10000, "compared: " + juce::String (bigMixer.compared.load()));
            expectEquals (bigMixer.mismatched.load(), 0, "frames where the groups of 64 are out of step");
           #if ! LIVEDAW_TESTS_SANITIZED // a sanitizer build is too slow to keep 70 channels' bridges fed
            expectEquals (bigPair->getXRunCount(), 0, "xruns");
           #endif
            bigPair->stop();
            bigPair->close();
        }
       #endif
    }
};

static VirgilDeviceTests virgilDeviceTests;

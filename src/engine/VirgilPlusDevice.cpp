#include "engine/VirgilPlusDevice.h"
#include "engine/RealtimeThread.h"

#if LIVEDAW_VIRGIL
 JUCE_BEGIN_IGNORE_WARNINGS_MSVC (4324) // Virgil's bridge pads its counters to cache lines on purpose
 #include "virgil/platform.h"
 #include "virgil/resampler.h"
 JUCE_END_IGNORE_WARNINGS_MSVC

 #include <atomic>
 #include <cmath>
 #include <utility>
#endif

namespace livedaw
{
#if LIVEDAW_VIRGIL
namespace
{
constexpr int kChunk = 2048;   // the most frames one push or pull carries (Virgil's blocks are at most this)
constexpr int kGroup = 64;     // the most channels one bridge carries (Virgil's resampler's limit)
constexpr int64_t kSecondNs = 1000000000LL;

void platformTypes (juce::OwnedArray<juce::AudioIODeviceType>& types)
{
    const auto add = [&types] (juce::AudioIODeviceType* t)
    {
        if (t != nullptr)
            types.add (t);
    };
   #if JUCE_WINDOWS
    add (juce::AudioIODeviceType::createAudioIODeviceType_ASIO());
    add (juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (juce::WASAPIDeviceMode::shared));
    add (juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (juce::WASAPIDeviceMode::exclusive));
   #elif JUCE_MAC
    add (juce::AudioIODeviceType::createAudioIODeviceType_CoreAudio());
   #elif JUCE_LINUX
    add (juce::AudioIODeviceType::createAudioIODeviceType_ALSA());
    add (juce::AudioIODeviceType::createAudioIODeviceType_JACK());
   #endif
}

/** Virgil's own drivers: its ASIO driver ("Virgil"), its Core Audio device (named as Virgil's
    soundcard, or "Virgil Virtual Soundcard") and its ALSA device ("Virgil Virtual Soundcard
    (Dante)"). As the second device they would loop Virgil into itself. */
bool isVirgilsOwn (const juce::String& name, const juce::String& virgilName)
{
    return name.startsWithIgnoreCase ("Virgil") || (virgilName.isNotEmpty() && name.equalsIgnoreCase (virgilName));
}

/** One direction across the two clocks. Virgil's bridge carries up to 64 channels, so more go
    in groups of 64, a bridge each. The groups get the same pushes and pulls at the same times,
    so their controllers make the same choices; with more than one group, a short lock keeps
    one side from slipping a push in between the other side's groups, so the groups can't start
    a block apart. Producer and consumer have a scratch buffer each. */
class Crossing
{
public:
    bool init (int numChannels, double inRate, double outRate, const virgil::BridgeConfig& base)
    {
        channels = juce::jmax (0, numChannels);
        for (int first = 0; first < channels; first += kGroup)
        {
            auto config = base;
            config.channels = (unsigned) juce::jmin (kGroup, channels - first);
            config.in_rate = inRate;
            config.out_rate = outRate;
            auto bridge = std::make_unique<virgil::AdaptiveBridge>();
            if (! bridge->init (config))
                return false;
            bridges.push_back (std::move (bridge));
        }
        const auto frames = (size_t) kChunk * (size_t) juce::jlimit (1, kGroup, channels);
        pushScratch.assign (frames, 0.0f);
        pullScratch.assign (frames, 0.0f);
        return true;
    }

    int getChannels() const noexcept { return channels; }

    /** Planar channels from frame `offset` (frames <= kChunk) into the bridges. The producer. */
    void push (const float* const* in, int offset, int frames, int64_t endNs)
    {
        const GroupLock lock (*this);
        for (size_t g = 0; g < bridges.size(); ++g)
        {
            const int first = (int) g * kGroup, width = (int) bridges[g]->config().channels;
            float* d = pushScratch.data();
            for (int f = 0; f < frames; ++f)
                for (int c = 0; c < width; ++c)
                    *d++ = in[first + c][offset + f];
            bridges[g]->push (pushScratch.data(), (size_t) frames, endNs);
        }
    }

    /** Out of the bridges into planar channels from frame `offset` (frames <= kChunk). The consumer. */
    void pull (float* const* out, int offset, int frames, int64_t nowNs)
    {
        const GroupLock lock (*this);
        for (size_t g = 0; g < bridges.size(); ++g)
        {
            const int first = (int) g * kGroup, width = (int) bridges[g]->config().channels;
            bridges[g]->pull (pullScratch.data(), (size_t) frames, nowNs);
            const float* s = pullScratch.data();
            for (int f = 0; f < frames; ++f)
                for (int c = 0; c < width; ++c)
                    out[first + c][offset + f] = *s++;
        }
    }

    uint64_t problems() const
    {
        uint64_t n = 0;
        for (const auto& b : bridges)
            n += b->underruns() + b->overflows();
        return n;
    }

    bool isRunning() const { return ! bridges.empty() && bridges.front()->state() == virgil::AdaptiveBridge::kRunning; }
    double levelMs() const { return bridges.empty() ? 0.0 : bridges.front()->level_ms(); }
    double adjustPpm() const { return bridges.empty() ? 0.0 : bridges.front()->adjust_ppm(); }

private:
    struct GroupLock
    {
        explicit GroupLock (Crossing& c) : lock (c.bridges.size() > 1 ? &c.groupLock : nullptr)
        {
            if (lock != nullptr)
                lock->enter();
        }
        ~GroupLock()
        {
            if (lock != nullptr)
                lock->exit();
        }
        juce::SpinLock* lock;
    };

    std::vector<std::unique_ptr<virgil::AdaptiveBridge>> bridges;
    std::vector<float> pushScratch, pullScratch;
    juce::SpinLock groupLock;
    int channels = 0;
};

/** The bridges for one run of the second device: made again whenever it (re)starts. */
struct Link
{
    Crossing in, out;  // second device -> mixer, mixer -> second device
    double rate = 0.0; // the second device's
    int block = 0;
    int64_t liveNs = 0; // a block from the second device this recently: it is taking audio

    uint64_t problems() const { return in.problems() + out.problems(); }
};

/** The pair: Virgil's device leads, the second device comes across the bridges. */
class VirgilPlusDevice final : public juce::AudioIODevice,
                               public AudioDeviceNotes,
                               private juce::Timer
{
public:
    using Remake = std::function<std::unique_ptr<juce::AudioIODevice>()>;

    VirgilPlusDevice (const juce::String& name, std::unique_ptr<juce::AudioIODevice> leaderDevice,
                      std::unique_ptr<juce::AudioIODevice> secondDevice, Remake remakeSecond)
        : juce::AudioIODevice (name, VirgilPlusAudioIODeviceType::kTypeName),
          leader (std::move (leaderDevice)),
          second (std::move (secondDevice)),
          secondName (second->getName()),
          remake (std::move (remakeSecond))
    {
    }

    ~VirgilPlusDevice() override { close(); }

    juce::StringArray getOutputChannelNames() override
    {
        auto names = leader->getOutputChannelNames();
        names.addArray (opened || second == nullptr ? secondOutNames : second->getOutputChannelNames());
        return names;
    }

    juce::StringArray getInputChannelNames() override
    {
        auto names = leader->getInputChannelNames();
        names.addArray (opened || second == nullptr ? secondInNames : second->getInputChannelNames());
        return names;
    }

    juce::Array<double> getAvailableSampleRates() override { return leader->getAvailableSampleRates(); }
    juce::Array<int> getAvailableBufferSizes() override { return leader->getAvailableBufferSizes(); }
    int getDefaultBufferSize() override { return leader->getDefaultBufferSize(); }

    juce::String open (const juce::BigInteger& inputChannels, const juce::BigInteger& outputChannels, double sampleRate, int bufferSize) override
    {
        close();
        // The second device went while running and couldn't be made again then: try now.
        if (second == nullptr && remake != nullptr)
            second = remake();
        if (second == nullptr)
            return lastError = secondName + ": not found";
        leaderIns = leader->getInputChannelNames().size();
        leaderOuts = leader->getOutputChannelNames().size();
        secondInNames = second->getInputChannelNames();
        secondOutNames = second->getOutputChannelNames();
        if (auto e = leader->open (inputChannels.getBitRange (0, leaderIns), outputChannels.getBitRange (0, leaderOuts), sampleRate, bufferSize);
            e.isNotEmpty())
            return lastError = e;
        rate = leader->getCurrentSampleRate();
        block = leader->getCurrentBufferSizeSamples();

        wantIns = inputChannels.getBitRange (leaderIns, secondInNames.size());
        wantOuts = outputChannels.getBitRange (leaderOuts, secondOutNames.size());
        usesSecond = ! wantIns.isZero() || ! wantOuts.isZero();
        numSecondIns = numSecondOuts = 0;
        if (usesSecond)
        {
            // Virgil's rate where the second device has it (the bridge then only follows the
            // drift), else the nearest it has. Virgil's block where it has it, else the next
            // larger, else its largest: the bridge keeps about two of its blocks.
            const auto rates = second->getAvailableSampleRates();
            askedRate = 0.0;
            for (const auto r : rates)
                if (askedRate == 0.0 || std::abs (r - rate) < std::abs (askedRate - rate))
                    askedRate = r;
            if (askedRate == 0.0)
                askedRate = rate;
            const auto sizes = second->getAvailableBufferSizes();
            askedBlock = 0;
            for (const int s : sizes)
                if (s >= block && (askedBlock == 0 || s < askedBlock))
                    askedBlock = s;
            if (askedBlock == 0)
                for (const int s : sizes)
                    askedBlock = juce::jmax (askedBlock, s);
            if (askedBlock == 0)
                askedBlock = second->getDefaultBufferSize();

            if (auto e = second->open (wantIns, wantOuts, askedRate, askedBlock); e.isNotEmpty())
            {
                second->close();
                leader->close();
                return lastError = secondName + ": " + e;
            }
            numSecondIns = second->getActiveInputChannels().countNumberOfSetBits();
            numSecondOuts = second->getActiveOutputChannels().countNumberOfSetBits();
        }

        // The leader thread's view of the second device's channels.
        secondInsHere.setSize (juce::jmax (1, numSecondIns), block);
        secondOutsHere.setSize (juce::jmax (1, numSecondOuts), block);
        const int numLeaderIns = leader->getActiveInputChannels().countNumberOfSetBits();
        const int numLeaderOuts = leader->getActiveOutputChannels().countNumberOfSetBits();
        allIns.assign ((size_t) (numLeaderIns + numSecondIns), nullptr);
        allOuts.assign ((size_t) (numLeaderOuts + numSecondOuts), nullptr);

        activeIns = leader->getActiveInputChannels();
        activeOuts = leader->getActiveOutputChannels();
        if (usesSecond)
        {
            auto ins = second->getActiveInputChannels(), outs = second->getActiveOutputChannels();
            ins.shiftBits (leaderIns, 0);
            outs.shiftBits (leaderOuts, 0);
            activeIns |= ins;
            activeOuts |= outs;
        }
        lastError.clear();
        opened = true;
        return {};
    }

    void close() override
    {
        stop();
        if (second != nullptr)
            second->close();
        leader->close();
        install (nullptr);
        opened = false;
    }

    bool isOpen() override { return opened; }

    void start (juce::AudioIODeviceCallback* callback) override
    {
        if (! opened || callback == nullptr)
            return;
        stop();
        callback->audioDeviceAboutToStart (this);
        engine = callback;
        if (usesSecond)
        {
            secondDown = false;
            attempts = 0;
            everRan = false;
            setReason ({});
            startedWatching();
            secondRaised = false;
            if (second != nullptr)
                second->start (&secondSide); // its audioDeviceAboutToStart makes the bridges
            else
                everRan = true; // it went while running and isn't back: keep trying to make it again
            startTimer (500);
        }
        leader->start (&leaderSide);
    }

    void stop() override
    {
        stopTimer();
        leader->stop();
        if (second != nullptr)
            second->stop();
        secondDown = false;
        if (auto* previous = engine.exchange (nullptr))
            previous->audioDeviceStopped();
    }

    bool isPlaying() override { return engine.load() != nullptr && leader->isPlaying(); }
    juce::String getLastError() override { return lastError; }
    int getCurrentBufferSizeSamples() override { return leader->getCurrentBufferSizeSamples(); }
    double getCurrentSampleRate() override { return leader->getCurrentSampleRate(); }
    int getCurrentBitDepth() override { return leader->getCurrentBitDepth(); }
    juce::BigInteger getActiveOutputChannels() const override { return activeOuts; }
    juce::BigInteger getActiveInputChannels() const override { return activeIns; }
    // Virgil's channels': the second device's come a few milliseconds later (getBridgeNote()).
    int getOutputLatencyInSamples() override { return leader->getOutputLatencyInSamples(); }
    int getInputLatencyInSamples() override { return leader->getInputLatencyInSamples(); }

    // The second device's driver settings (an ASIO panel); a change restarts it, and the bridges follow.
    bool hasControlPanel() const override { return second != nullptr && second->hasControlPanel(); }
    bool showControlPanel() override { return second != nullptr && second->showControlPanel(); }

    // Message thread (the bridges are swapped there).
    int getXRunCount() const noexcept override
    {
        const uint64_t bridged = retired.load() + (link != nullptr ? link->problems() : 0);
        // A driver that can't count says -1.
        return juce::jmax (0, leader->getXRunCount()) + (second != nullptr ? juce::jmax (0, second->getXRunCount()) : 0) + (int) bridged;
    }

    // Virgil's come first; the second device's are the INTERFACE group.
    int getVirgilChannels (bool inputs) const override { return inputs ? leaderIns : leaderOuts; }

    juce::String getDropoutNote() const override
    {
        juce::StringArray notes;
        if (auto* n = dynamic_cast<const AudioDeviceNotes*> (leader.get()))
            notes.add (n->getDropoutNote());
        if (secondDown.load())
        {
            const juce::ScopedLock sl (reasonLock);
            notes.add (secondName + " stopped" + (reason.isNotEmpty() ? " (" + reason + ")" : juce::String())
                       + ": its channels are silent until it's back");
        }
        notes.removeEmptyStrings();
        return notes.joinIntoString ("; ");
    }

    juce::String getBridgeNote() const override
    {
        if (secondDown.load())
            return {};
        if (link == nullptr) // running without bridges: why (secondStarting), if it is
        {
            const juce::ScopedLock sl (reasonLock);
            return reason.isNotEmpty() ? secondName + ": " + reason : juce::String();
        }
        const auto& l = *link;
        const auto& lead = l.in.getChannels() > 0 ? l.in : l.out;
        if (! lead.isRunning())
            return secondName + ": starting";
        juce::StringArray parts;
        if (l.in.getChannels() > 0)
            parts.add ("inputs +" + juce::String (l.in.levelMs(), 1) + " ms");
        if (l.out.getChannels() > 0)
            parts.add ("outputs +" + juce::String (l.out.levelMs(), 1) + " ms");
        const int ppm = juce::roundToInt (lead.adjustPpm());
        parts.add ("clock " + juce::String (ppm >= 0 ? "+" : "") + juce::String (ppm) + " ppm");
        if (std::abs (l.rate - rate) > 0.5)
            parts.add (juce::String (l.rate / 1000.0, 1) + " kHz");
        return secondName + ": " + parts.joinIntoString (", ");
    }

    /** The second device stopped calling back for a second: say so, give a driver that resets
        itself a second more, then open it again, backing off 2, 4, 8, 10 s. One that never
        sent a block since it was opened gets 6 s, and is then left open and silent: closing a
        driver like that can hang (as Sidecar's watchdog does it, issue #29). */
    void checkParts() override
    {
        if (! usesSecond || engine.load() == nullptr)
            return;
        const int64_t now = virgil::mono_ns();
        const auto blocks = secondBlocks.load();
        if (blocks != seenBlocks)
        {
            seenBlocks = blocks;
            quietSinceNs = 0;
            everRan = true;
            if (secondDown.exchange (false))
            {
                attempts = 0;
                setReason ({});
            }
            return;
        }
        // Since start(), not since a reopen: a reopen that opens but stays silent (a driver
        // without its hardware) must not end the retries.
        if (quietSinceNs == 0)
            quietSinceNs = now;
        if (now - quietSinceNs < (everRan ? 1 : 6) * kSecondNs)
            return;
        if (! everRan)
        {
            secondDown = true;
            setReason ("it opened but sends no audio; choose another device or driver");
            return;
        }
        if (! secondDown.exchange (true))
        {
            nextTryNs = now + kSecondNs;
            return;
        }
        if (now < nextTryNs)
            return;
        ++attempts;
        nextTryNs = now + juce::jmin (10, 1 << juce::jmin (attempts, 4)) * kSecondNs;
        reopenSecond();
    }

private:
    void timerCallback() override { checkParts(); }

    void setReason (const juce::String& why)
    {
        const juce::ScopedLock sl (reasonLock);
        reason = why;
    }

    /** Opens the second device again, or a new one for it if that fails (it was unplugged). */
    void reopenSecond()
    {
        juce::String error = "not found";
        if (second != nullptr)
        {
            second->stop();
            second->close();
            error = second->open (wantIns, wantOuts, askedRate, askedBlock);
        }
        if (error.isNotEmpty() && remake != nullptr)
        {
            // The old device goes first: a driver (ASIO's) is loaded once per program, and
            // making a device loads it, so the old one must have let go of it.
            second.reset();
            second = remake();
            error = second != nullptr ? second->open (wantIns, wantOuts, askedRate, askedBlock) : juce::String ("not found");
        }
        if (error.isNotEmpty())
        {
            if (second != nullptr)
                second->close();
            setReason (error);
            return;
        }
        startedWatching();
        secondRaised = false; // a new thread, perhaps
        second->start (&secondSide);
    }

    /** The second device (re)starts: its first block is still to come. */
    void startedWatching()
    {
        seenBlocks = secondBlocks.load();
        quietSinceNs = virgil::mono_ns();
    }

    /** The second device (re)starts: its driver isn't calling back now. New bridges for its
        rate and block, set up as Virgil's own ASIO host sets them up
        (tools/control_win/desktop_audio.cpp in Virgil): one of Virgil's blocks, two of the
        device's and 2 ms of scheduling. Message thread. */
    void secondStarting (juce::AudioIODevice& d)
    {
        const double secondRate = d.getCurrentSampleRate();
        const int secondBlock = d.getCurrentBufferSizeSamples();
        auto fresh = std::make_unique<Link>();
        fresh->rate = secondRate;
        fresh->block = secondBlock;
        bool ok = secondRate > 0.0 && secondBlock > 0 && rate > 0.0;
        if (ok)
        {
            const double period = secondBlock / secondRate, leaderPeriod = block / rate;
            virgil::BridgeConfig inConfig;
            inConfig.target_s = juce::jmax (0.006, leaderPeriod + 2.0 * period + 0.002);
            inConfig.slack_s = juce::jmax (0.030, inConfig.target_s);
            inConfig.max_extrapolate_s = juce::jmax (0.030, 2.0 * period);
            inConfig.max_pull = (size_t) kChunk;
            // The mixer's outputs go in after it has run, up to one of Virgil's blocks after the
            // time they're stamped with (Virgil's own engine only mixes): one block more.
            auto outConfig = inConfig;
            outConfig.target_s += leaderPeriod;
            outConfig.slack_s = juce::jmax (0.030, outConfig.target_s);
            fresh->liveNs = juce::jmax ((int64_t) 100000000, (int64_t) (4.0 * period * 1e9));
            const int ins = juce::jmin (numSecondIns, d.getActiveInputChannels().countNumberOfSetBits());
            const int outs = juce::jmin (numSecondOuts, d.getActiveOutputChannels().countNumberOfSetBits());
            ok = fresh->in.init (ins, secondRate, rate, inConfig) && fresh->out.init (outs, rate, secondRate, outConfig);
        }
        if (! ok) // it calls back, so no dropout shows: say why its channels are silent
            setReason ("its rate (" + juce::String (juce::roundToInt (secondRate)) + " Hz) can't be bridged to Virgil's ("
                       + juce::String (juce::roundToInt (rate)) + " Hz); its channels are silent");
        install (ok ? std::move (fresh) : nullptr);
    }

    /** Swaps the bridges; each audio thread gets at most one block without them. Message thread. */
    void install (std::unique_ptr<Link> fresh)
    {
        std::unique_ptr<Link> old;
        {
            const juce::SpinLock::ScopedLockType a (leaderUse), b (secondUse);
            old = std::exchange (link, std::move (fresh));
        }
        if (old != nullptr)
            retired += old->problems();
    }

    /** Virgil's thread: the second device's inputs from the bridge, the mixer, its outputs into the other bridge. */
    void leaderBlock (const float* const* ins, int numIns, float* const* outs, int numOuts, int n,
                      const juce::AudioIODeviceCallbackContext& context)
    {
        // The block is due at a time on Virgil's media clock: that, not when this thread woke
        // up, times the bridges (as in Virgil's own engine).
        const int64_t now = context.hostTimeNs != nullptr ? (int64_t) *context.hostTimeNs : virgil::mono_ns();
        n = juce::jmin (n, secondInsHere.getNumSamples());
        secondInsHere.clear();
        secondOutsHere.clear();

        const juce::SpinLock::ScopedTryLockType use (leaderUse);
        Link* l = use.isLocked() ? link.get() : nullptr;
        if (l != nullptr)
            l->in.pull (secondInsHere.getArrayOfWritePointers(), 0, n, now);

        size_t i = 0;
        for (int c = 0; c < numIns && i < allIns.size(); ++c)
            allIns[i++] = ins[c];
        for (int c = 0; c < numSecondIns && i < allIns.size(); ++c)
            allIns[i++] = secondInsHere.getReadPointer (c);
        size_t o = 0;
        for (int c = 0; c < numOuts && o < allOuts.size(); ++c)
            allOuts[o++] = outs[c];
        for (int c = 0; c < numSecondOuts && o < allOuts.size(); ++c)
            allOuts[o++] = secondOutsHere.getWritePointer (c);

        if (auto* e = engine.load())
            e->audioDeviceIOCallbackWithContext (allIns.data(), (int) i, allOuts.data(), (int) o, n, context);
        else
            for (int c = 0; c < numOuts; ++c)
                juce::FloatVectorOperations::clear (outs[c], n);

        // Only while the second device takes them: a bridge nobody drains just overflows.
        if (l != nullptr && now - lastSecondNs.load() < l->liveNs)
            l->out.push (secondOutsHere.getArrayOfReadPointers(), 0, n, now);
    }

    /** The second device's thread: its inputs into one bridge, its outputs from the other. */
    void secondBlock (const float* const* ins, int numIns, float* const* outs, int numOuts, int n)
    {
        const int64_t now = virgil::mono_ns();
        lastSecondNs.store (now);
        secondBlocks.fetch_add (1);
       #if JUCE_LINUX || JUCE_BSD
        // JUCE's ALSA thread runs at normal priority; the engine raises only Virgil's (the
        // thread that calls it). Once per start.
        if (! secondRaised.exchange (true, std::memory_order_relaxed))
            raiseAudioThread();
       #endif

        const juce::SpinLock::ScopedTryLockType use (secondUse);
        Link* l = use.isLocked() ? link.get() : nullptr;
        const bool takeIns = l != nullptr && l->in.getChannels() > 0 && numIns >= l->in.getChannels();
        const bool giveOuts = l != nullptr && l->out.getChannels() > 0 && numOuts >= l->out.getChannels();
        for (int done = 0; done < n && (takeIns || giveOuts); done += kChunk)
        {
            const int part = juce::jmin (kChunk, n - done);
            if (takeIns)
                l->in.push (ins, done, part, now - (int64_t) ((double) (n - done - part) * 1e9 / l->rate));
            if (giveOuts)
                l->out.pull (outs, done, part, now);
        }
        // Outputs the bridge doesn't fill (no bridge yet, or more than it carries): silence.
        for (int c = giveOuts ? l->out.getChannels() : 0; c < numOuts; ++c)
            juce::FloatVectorOperations::clear (outs[c], n);
    }

    struct LeaderSide final : juce::AudioIODeviceCallback
    {
        explicit LeaderSide (VirgilPlusDevice& d) : owner (d) {}
        void audioDeviceIOCallbackWithContext (const float* const* ins, int numIns, float* const* outs, int numOuts, int n,
                                               const juce::AudioIODeviceCallbackContext& context) override
        {
            owner.leaderBlock (ins, numIns, outs, numOuts, n, context);
        }
        void audioDeviceAboutToStart (juce::AudioIODevice*) override {}
        void audioDeviceStopped() override {}
        // Only what the Virgil device can't ride out itself (its layout changed): Sidecar opens the pair again.
        void audioDeviceError (const juce::String& message) override
        {
            if (auto* e = owner.engine.load())
                e->audioDeviceError (message);
        }
        VirgilPlusDevice& owner;
    };

    struct SecondSide final : juce::AudioIODeviceCallback
    {
        explicit SecondSide (VirgilPlusDevice& d) : owner (d) {}
        void audioDeviceIOCallbackWithContext (const float* const* ins, int numIns, float* const* outs, int numOuts, int n,
                                               const juce::AudioIODeviceCallbackContext&) override
        {
            owner.secondBlock (ins, numIns, outs, numOuts, n);
        }
        // Also when its driver restarts by itself (an ASIO reset: another block size, say).
        void audioDeviceAboutToStart (juce::AudioIODevice* d) override
        {
            if (d != nullptr)
                owner.secondStarting (*d);
        }
        void audioDeviceStopped() override {}
        // Not passed on: that would make Sidecar close Virgil too. If the device stops, checkParts() sees it.
        void audioDeviceError (const juce::String& message) override { owner.setReason (message); }
        VirgilPlusDevice& owner;
    };

    std::unique_ptr<juce::AudioIODevice> leader, second;
    const juce::String secondName;
    const Remake remake;
    LeaderSide leaderSide { *this };
    SecondSide secondSide { *this };
    std::atomic<juce::AudioIODeviceCallback*> engine { nullptr };

    // The bridges: swapped on the message thread holding both locks; each audio thread
    // try-locks its own, so the two never wait on each other.
    std::unique_ptr<Link> link;
    juce::SpinLock leaderUse, secondUse;
    std::atomic<uint64_t> retired { 0 }; // the problems of bridges swapped out

    juce::AudioBuffer<float> secondInsHere, secondOutsHere; // the leader thread's
    std::vector<const float*> allIns;
    std::vector<float*> allOuts;
    juce::BigInteger activeIns, activeOuts, wantIns, wantOuts;
    juce::StringArray secondInNames, secondOutNames;
    juce::String lastError;
    double rate = 0.0, askedRate = 0.0;
    int block = 0, askedBlock = 0, numSecondIns = 0, numSecondOuts = 0, leaderIns = 0, leaderOuts = 0;
    bool opened = false, usesSecond = false;

    // Watching the second device: its thread stamps, checkParts() (message thread) looks.
    std::atomic<int64_t> lastSecondNs { 0 };
    std::atomic<uint64_t> secondBlocks { 0 };
    std::atomic<bool> secondRaised { false }; // the second device's thread made realtime (Linux)
    std::atomic<bool> secondDown { false };
    uint64_t seenBlocks = 0;
    bool everRan = false; // the second device has called back since start()
    int64_t quietSinceNs = 0, nextTryNs = 0;
    int attempts = 0;
    juce::CriticalSection reasonLock;
    juce::String reason; // the second device's last error
};
} // namespace

VirgilPlusAudioIODeviceType::VirgilPlusAudioIODeviceType (juce::String shmName, MakeTypes make)
    : juce::AudioIODeviceType (kTypeName),
      virgil (std::make_unique<VirgilAudioIODeviceType> (std::move (shmName))),
      makeTypes (make ? std::move (make) : MakeTypes (platformTypes))
{
}

void VirgilPlusAudioIODeviceType::scanForDevices()
{
    entries.clear();
    virgil->scanForDevices();
    const auto virgilNames = virgil->getDeviceNames();
    if (virgilNames.isEmpty())
    {
        problem = virgil->getProblem();
        return;
    }
    problem.clear();
    if (! made)
    {
        made = true; // only with Virgil running: no second scan of the platform's devices otherwise
        makeTypes (others);
    }
    defaultEntry = -1;
    for (int t = 0; t < others.size(); ++t)
    {
        auto* type = others[t];
        type->scanForDevices();
        const auto outs = type->getDeviceNames (false), ins = type->getDeviceNames (true);
        const auto typeDefault = outs[type->getDefaultDeviceIndex (false)];
        juce::StringArray names (outs);
        names.addArray (ins);
        names.removeDuplicates (false);
        for (const auto& n : names)
            if (! isVirgilsOwn (n, virgilNames[0]))
            {
                // The default: the first type's own default device (ASIO's first driver, the system's output).
                if (defaultEntry < 0 && n == typeDefault)
                    defaultEntry = (int) entries.size();
                entries.push_back ({ n + " (" + type->getTypeName() + ")", t, outs.contains (n) ? n : juce::String(),
                                     ins.contains (n) ? n : juce::String() });
            }
    }
}

juce::AudioIODevice* VirgilPlusAudioIODeviceType::createDevice (const juce::String& outputDeviceName, const juce::String& inputDeviceName)
{
    const auto name = outputDeviceName.isNotEmpty() ? outputDeviceName : inputDeviceName;
    for (const auto& e : entries)
        if (e.name == name)
        {
            std::unique_ptr<juce::AudioIODevice> leader (virgil->createDevice ({}, {}));
            std::unique_ptr<juce::AudioIODevice> second (others[e.type]->createDevice (e.output, e.input));
            if (leader == nullptr || second == nullptr)
                return nullptr;
            const juce::WeakReference<VirgilPlusAudioIODeviceType> self (this);
            return new VirgilPlusDevice (e.name, std::move (leader), std::move (second),
                                         [self, entry = e.name]() -> std::unique_ptr<juce::AudioIODevice>
                                         {
                                             if (auto* type = self.get())
                                                 return type->remakeSecond (entry);
                                             return {};
                                         });
        }
    return nullptr;
}

std::unique_ptr<juce::AudioIODevice> VirgilPlusAudioIODeviceType::remakeSecond (const juce::String& entryName)
{
    for (const auto& e : entries)
        if (e.name == entryName)
        {
            auto* type = others[e.type];
            type->scanForDevices();
            const bool there = (e.output.isEmpty() || type->getDeviceNames (false).contains (e.output))
                               && (e.input.isEmpty() || type->getDeviceNames (true).contains (e.input));
            return there ? std::unique_ptr<juce::AudioIODevice> (type->createDevice (e.output, e.input)) : nullptr;
        }
    return nullptr;
}
#else
VirgilPlusAudioIODeviceType::VirgilPlusAudioIODeviceType (juce::String, MakeTypes make)
    : juce::AudioIODeviceType (kTypeName), makeTypes (std::move (make))
{
}

void VirgilPlusAudioIODeviceType::scanForDevices() { problem = "this build of Sidecar has no Virgil"; }

juce::AudioIODevice* VirgilPlusAudioIODeviceType::createDevice (const juce::String&, const juce::String&) { return nullptr; }

std::unique_ptr<juce::AudioIODevice> VirgilPlusAudioIODeviceType::remakeSecond (const juce::String&) { return nullptr; }
#endif

VirgilPlusAudioIODeviceType::~VirgilPlusAudioIODeviceType() = default;

juce::StringArray VirgilPlusAudioIODeviceType::getDeviceNames (bool) const
{
    juce::StringArray names;
    for (const auto& e : entries)
        names.add (e.name);
    return names;
}

int VirgilPlusAudioIODeviceType::getDefaultDeviceIndex (bool) const
{
    return entries.empty() ? -1 : juce::jmax (0, defaultEntry);
}

int VirgilPlusAudioIODeviceType::getIndexOfDevice (juce::AudioIODevice* device, bool) const
{
    if (device != nullptr)
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].name == device->getName())
                return (int) i;
    return -1;
}

} // namespace livedaw

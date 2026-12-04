#pragma once

// The soak test's audio side (SidecarMonkey --soak, tests/MonkeySoak.h): the signals it plays
// into the engine's inputs, and what it measures on the outputs and of the engine's block times.
// Everything here that the audio thread runs is lock-free and allocates nothing.

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace livedaw::soak
{

class Signals
{
public:
    static constexpr int kInputs = 64, kOutputs = 64, kMaxBlock = 4096;
    // The first outputs are measured per reference tone too (a Goertzel filter each): the level
    // each input reaches each of them by, so one channel's path is checked on its own.
    static constexpr int kToneOutputs = 8;
    static constexpr int kLoadBins = 200;       // 2.5 % of the block's time each, up to 500 %
    // +80 dBFS on an output: feedback or a filter blowing up (a mix of 64 boosted inputs stays
    // well under it; growth that doesn't stop passes it within seconds).
    static constexpr float kRunaway = 10000.0f;

    /** What the soak can do to every input at once for a moment. */
    enum Event : int
    {
        none = 0,
        clip,     // a full-scale square wave (a hot input clipping), 30 ms
        dc,       // a DC offset of 0.25 added, 2 s
        denormal, // values below the smallest normal float, 3 s (slow on processors without flush-to-zero)
        silence,  // nothing, 8 s (gates close, compressors and reverb tails release towards zero)
        numEvents
    };

    static const char* eventName (int e) noexcept
    {
        switch (e)
        {
            case clip:     return "clipped input";
            case dc:       return "DC offset";
            case denormal: return "denormal input";
            case silence:  return "silence";
            default:       return "none";
        }
    }

    Signals()
    {
        for (int i = 0; i < kInputs; ++i)
        {
            pointers[(size_t) i] = buffers[(size_t) i].data();
            rng[(size_t) i] = 0x9E3779B9u * (uint32_t) (i + 1);
        }
    }

    /** The device's sample rate (before it starts). */
    void prepare (double rate) noexcept
    {
        sampleRate = rate > 0.0 ? rate : 48000.0;
        for (int i = 0; i < kInputs; ++i)
            coeff[(size_t) i] = 2.0 * std::cos (juce::MathConstants<double>::twoPi * referenceHz (i) / sampleRate);
    }

    /** The reference tone of input `i` (the reference check): one whole number of hertz per
        input, none shared, so over a second's measurement each falls on a bin of its own. */
    static double referenceHz (int i) noexcept { return 100.0 + 37.0 * i; }

    /** A reference measurement: each output's RMS, and the amplitude of each input's tone on
        each of the first kToneOutputs outputs. */
    struct Measurement
    {
        std::array<double, kOutputs> rms {};
        std::array<std::array<double, kInputs>, kToneOutputs> tone {};
    };

    //==============================================================================
    // Audio thread.

    /** The inputs for a block of `n` samples (n <= kMaxBlock). */
    const float* const* fill (int n) noexcept
    {
        if (current == none)
            if (const int e = event.load (std::memory_order_acquire); e != none)
            {
                current = e;
                eventLeft = (juce::int64) (eventSeconds (e) * sampleRate);
            }

        const bool ref = reference.load (std::memory_order_relaxed);
        const int quieter = quieterInput.load (std::memory_order_relaxed);
        for (int i = 0; i < kInputs; ++i)
        {
            float* d = buffers[(size_t) i].data();
            if (ref)
                // -30 dBFS (-36 for the self-test's): 40 or more tones summed on a main stay well
                // under full scale, so nothing clips and puts distortion on another tone's bin.
                tone (i, d, n, referenceHz (i), refPhase[(size_t) i], i == quieter ? 0.01585f : 0.03162f);
            else
                play (i, d, n);
        }
        if (current != none)
            applyEvent (n);
        clock += n;
        return pointers.data();
    }

    /** What came out of the engine: peaks, runaway levels and, when asked, each output's RMS. */
    void analyse (const float* const* out, int numOut, int n) noexcept
    {
        const int m = juce::jmin (numOut, kOutputs);
        int step = measureState.load (std::memory_order_acquire);
        if (step == 1)
        {
            sums.fill (0.0);
            for (auto& o : g1)
                o.fill (0.0);
            for (auto& o : g2)
                o.fill (0.0);
            measured = 0;
            measureState.store (step = 2, std::memory_order_relaxed);
        }
        // Measuring: exactly measureTarget samples (whole cycles of every reference tone).
        const int take = step == 2 ? (int) juce::jmin<juce::int64> (n, measureTarget - measured) : 0;
        float peak = 0.0f;
        for (int c = 0; c < m; ++c)
            if (const float* x = out[c]; x != nullptr)
            {
                for (int s = 0; s < n; ++s)
                    peak = juce::jmax (peak, std::abs (x[s]));
                if (take <= 0)
                    continue;
                double sum = 0.0;
                for (int s = 0; s < take; ++s)
                    sum += (double) x[s] * x[s];
                sums[(size_t) c] += sum;
                if (c < kToneOutputs)
                    for (int i = 0; i < kInputs; ++i)
                    {
                        double s1 = g1[(size_t) c][(size_t) i], s2 = g2[(size_t) c][(size_t) i];
                        const double k = coeff[(size_t) i];
                        for (int s = 0; s < take; ++s)
                        {
                            const double s0 = x[s] + k * s1 - s2;
                            s2 = s1;
                            s1 = s0;
                        }
                        g1[(size_t) c][(size_t) i] = s1;
                        g2[(size_t) c][(size_t) i] = s2;
                    }
            }
        storeMax (intervalPeak, peak);
        if (peak > kRunaway)
        {
            runawayBlocks.fetch_add (1, std::memory_order_relaxed);
            storeMax (runawayPeak, peak);
        }
        if (take > 0 && (measured += take) >= measureTarget)
        {
            const double count = (double) juce::jmax<juce::int64> (1, measured);
            for (int c = 0; c < kOutputs; ++c)
                result.rms[(size_t) c] = std::sqrt (sums[(size_t) c] / count);
            for (int c = 0; c < kToneOutputs; ++c)
                for (int i = 0; i < kInputs; ++i)
                {
                    const double s1 = g1[(size_t) c][(size_t) i], s2 = g2[(size_t) c][(size_t) i];
                    result.tone[(size_t) c][(size_t) i] = 2.0 / count * std::sqrt (juce::jmax (0.0, s1 * s1 + s2 * s2 - coeff[(size_t) i] * s1 * s2));
                }
            measureState.store (3, std::memory_order_release);
        }
    }

    /** A block's processing time as a share of its length (1 = all of it). */
    void noteLoad (double load) noexcept
    {
        bins[(size_t) juce::jlimit (0, kLoadBins - 1, (int) (load * 40.0))].fetch_add (1, std::memory_order_relaxed);
        storeMax (intervalMaxLoad, (float) load);
    }

    //==============================================================================
    // Message thread.

    std::atomic<bool> reference { false }; // every input plays its reference tone
    std::atomic<int> quieterInput { -1 };  // the self-test (--soak-selftest): this input's reference tone 6 dB down

    /** Starts an event on every input; false while one is still running. */
    bool startEvent (Event e) noexcept
    {
        int expected = none;
        return event.compare_exchange_strong (expected, (int) e);
    }
    bool isEventRunning() const noexcept { return event.load() != none; }

    /** Asks for each output's RMS over the next `samples`; false while a measurement runs. */
    bool requestMeasurement (int samples) noexcept
    {
        if (measureState.load (std::memory_order_acquire) != 0)
            return false;
        measureTarget = samples;
        measureState.store (1, std::memory_order_release);
        return true;
    }
    /** The measurement, once it's done. */
    bool takeMeasurement (Measurement& out) noexcept
    {
        if (measureState.load (std::memory_order_acquire) != 3)
            return false;
        out = result;
        measureState.store (0, std::memory_order_release);
        return true;
    }
    void cancelMeasurement() noexcept { measureState.store (0); }

    struct Load
    {
        double p50 = 0.0, p99 = 0.0, max = 0.0;
        juce::int64 blocks = 0;
    };
    /** The block times since the last call. */
    Load takeLoad() noexcept
    {
        std::array<juce::uint32, kLoadBins> counts {};
        Load l;
        for (int b = 0; b < kLoadBins; ++b)
            l.blocks += counts[(size_t) b] = bins[(size_t) b].exchange (0, std::memory_order_relaxed);
        auto percentile = [&] (double q)
        {
            juce::int64 sum = 0;
            for (int b = 0; b < kLoadBins; ++b)
                if ((sum += counts[(size_t) b]) >= (juce::int64) std::ceil (q * (double) l.blocks))
                    return (b + 1) / 40.0;
            return kLoadBins / 40.0;
        };
        if (l.blocks > 0)
        {
            l.p50 = percentile (0.5);
            l.p99 = percentile (0.99);
        }
        l.max = intervalMaxLoad.exchange (0.0f);
        return l;
    }

    /** The loudest output sample since the last call. */
    float takePeak() noexcept { return intervalPeak.exchange (0.0f); }
    juce::int64 getRunawayBlocks() const noexcept { return runawayBlocks.load(); }
    float takeRunawayPeak() noexcept { return runawayPeak.exchange (0.0f); }

private:
    static double eventSeconds (int e) noexcept
    {
        switch (e)
        {
            case clip:     return 0.03;
            case dc:       return 2.0;
            case denormal: return 3.0;
            case silence:  return 8.0;
            default:       return 0.0;
        }
    }

    static void storeMax (std::atomic<float>& m, float v) noexcept
    {
        for (auto old = m.load (std::memory_order_relaxed); v > old && ! m.compare_exchange_weak (old, v, std::memory_order_relaxed);)
        {
        }
    }

    float noise (int i) noexcept
    {
        auto& x = rng[(size_t) i];
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        return (float) ((double) x / 2147483648.0 - 1.0);
    }

    void tone (int i, float* d, int n, double hz, double& ph, float amp) noexcept
    {
        juce::ignoreUnused (i);
        const double inc = juce::MathConstants<double>::twoPi * hz / sampleRate;
        for (int s = 0; s < n; ++s)
        {
            d[s] = amp * (float) std::sin (ph);
            if ((ph += inc) > juce::MathConstants<double>::twoPi)
                ph -= juce::MathConstants<double>::twoPi;
        }
    }

    /** A show: each input plays one kind of source (its number mod 8). */
    void play (int i, float* d, int n) noexcept
    {
        const double hz = 80.0 + 53.0 * i;
        auto& ph = phase[(size_t) i];
        auto& st = state[(size_t) i];
        const juce::int64 offset = (juce::int64) (0.11 * sampleRate * (i / 8)); // inputs of a kind out of step
        switch (i % 8)
        {
            case 0: // a steady tone, -18 dBFS
                tone (i, d, n, hz, ph, 0.126f);
                break;

            case 1: // pink noise, about -24 dBFS (Kellet's economy filter)
                for (int s = 0; s < n; ++s)
                {
                    const float w = noise (i);
                    st[0] = 0.99765f * st[0] + w * 0.0990460f;
                    st[1] = 0.96300f * st[1] + w * 0.2965164f;
                    st[2] = 0.57000f * st[2] + w * 1.0526913f;
                    d[s] = 0.05f * (st[0] + st[1] + st[2] + w * 0.1848f);
                }
                break;

            case 2: // a kick drum, 120 BPM, peaks near -6 dBFS
            {
                const auto beat = (juce::int64) (0.5 * sampleRate);
                for (int s = 0; s < n; ++s)
                {
                    const double local = (double) ((clock + s + offset) % beat) / sampleRate;
                    const double f = 45.0 + 75.0 * std::exp (-local / 0.03);
                    if ((ph += juce::MathConstants<double>::twoPi * f / sampleRate) > juce::MathConstants<double>::twoPi)
                        ph -= juce::MathConstants<double>::twoPi;
                    d[s] = 0.5f * (float) (std::exp (-local / 0.12) * std::sin (ph));
                }
                break;
            }

            case 3: // a voice: syllables of filtered noise, phrases of 2.5 s and pauses of 1.5 s
                for (int s = 0; s < n; ++s)
                {
                    const double t = (double) (clock + s + offset) / sampleRate;
                    const bool talking = std::fmod (t, 4.0) < 2.5;
                    st[1] += ((talking ? 1.0f : 0.0f) - st[1]) * 0.002f; // the phrase, ~10 ms slews
                    const float syllable = (float) juce::jmax (0.0, std::sin (juce::MathConstants<double>::twoPi * 4.0 * t));
                    st[0] += (noise (i) - st[0]) * 0.15f;
                    d[s] = 0.9f * st[0] * syllable * st[1];
                }
                break;

            case 4: // a bright sawtooth, -20 dBFS
                for (int s = 0; s < n; ++s)
                {
                    d[s] = 0.1f * (float) (2.0 * ph - 1.0);
                    if ((ph += 0.5 * hz / sampleRate) >= 1.0)
                        ph -= 1.0;
                }
                break;

            case 5: // mostly nothing: a 200 ms burst every 4 s
            {
                const auto every = (juce::int64) (4.0 * sampleRate), burst = (juce::int64) (0.2 * sampleRate);
                for (int s = 0; s < n; ++s)
                    d[s] = (clock + s + offset) % every < burst ? 0.25f * noise (i) : 0.0f;
                break;
            }

            case 6: // noise at -70 dBFS (around a gate's threshold)
                for (int s = 0; s < n; ++s)
                    d[s] = 0.0003f * noise (i);
                break;

            default: // a tone swelling and fading every 3.3 s
                for (int s = 0; s < n; ++s)
                {
                    const double t = (double) (clock + s + offset) / sampleRate;
                    d[s] = 0.16f * (float) ((0.5 + 0.5 * std::sin (juce::MathConstants<double>::twoPi * 0.3 * t)) * std::sin (ph));
                    if ((ph += juce::MathConstants<double>::twoPi * hz / sampleRate) > juce::MathConstants<double>::twoPi)
                        ph -= juce::MathConstants<double>::twoPi;
                }
                break;
        }
    }

    void applyEvent (int n) noexcept
    {
        const auto period = (juce::int64) juce::jmax (2.0, sampleRate / 100.0); // the clip's 100 Hz square
        for (int i = 0; i < kInputs; ++i)
        {
            float* d = buffers[(size_t) i].data();
            for (int s = 0; s < n; ++s)
                switch (current)
                {
                    case clip:     d[s] = (clock + s) % period < period / 2 ? 1.0f : -1.0f; break;
                    case dc:       d[s] += 0.25f; break;
                    case denormal: d[s] = (s & 1) != 0 ? 1.0e-40f : -1.0e-40f; break;
                    default:       d[s] = 0.0f; break;
                }
        }
        if ((eventLeft -= n) <= 0)
        {
            current = none;
            event.store (none, std::memory_order_release);
        }
    }

    double sampleRate = 48000.0;
    juce::int64 clock = 0;
    std::array<std::array<float, kMaxBlock>, kInputs> buffers {};
    std::array<const float*, kInputs> pointers {};
    std::array<double, kInputs> phase {}, refPhase {};
    std::array<std::array<float, 3>, kInputs> state {};
    std::array<uint32_t, kInputs> rng {};

    std::atomic<int> event { none };
    int current = none;
    juce::int64 eventLeft = 0;

    // 0 idle, 1 asked for, 2 measuring, 3 done (rms holds the result).
    std::atomic<int> measureState { 0 };
    int measureTarget = 0;
    juce::int64 measured = 0;
    std::array<double, kOutputs> sums {};
    std::array<double, kInputs> coeff {};
    std::array<std::array<double, kInputs>, kToneOutputs> g1 {}, g2 {};
    Measurement result;

    std::array<std::atomic<juce::uint32>, kLoadBins> bins {};
    std::atomic<float> intervalMaxLoad { 0.0f }, intervalPeak { 0.0f }, runawayPeak { 0.0f };
    std::atomic<juce::int64> runawayBlocks { 0 };
};

} // namespace livedaw::soak

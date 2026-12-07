#pragma once

// The soak test, SidecarMonkey --soak: Sidecar running a show for hours, with the checks a
// short monkey run can't make. Included by MonkeyMain.cpp after ActionLog (actionLog),
// CheckedCallback and Monkey, which it uses: the monkey keeps its watch for crashes, dropouts,
// late callbacks, device xruns, engine faults, non-finite output and message-thread stalls
// (idle, or clicking now and then with --soak-ui), and this adds:
//
// - a show on the 64 inputs (soak::Signals: tones, pink noise, a kick, a voice that pauses,
//   bursts, a sawtooth, noise at a gate's threshold) and now and then a clipped input, a DC
//   offset, denormal input or a long silence;
// - an engineer: fader, pan and send rides, mutes, solos, EQ, dynamics, gate and filter
//   changes, model changes, renames, scene recalls (some fading), scene stores, show saves;
// - the reference check: every --reference-minutes the reference show is loaded and every
//   input plays a reference tone; each output's level must match the baseline measured at the
//   start (state left behind, drift, a path gone or a new one is a mismatch);
// - outputs: all silent for 30 s, or above +80 dBFS (feedback, a filter blowing up);
// - the process: memory, handles, GDI and USER objects, threads and CPU every --sample-seconds
//   (soak.csv), and at the end a steady growth (a leak) or block times creeping up (a slowdown).
//
// The report (soak-report.txt in the home folder, and the log) lists every fault found.

#include "SoakSignals.h"
#include "daw/Project.h"
#include "daw/Session.h"
#include "engine/DirectOut.h"
#include "engine/FxSlots.h"
#include "engine/Models.h"
#include "sandbox/TestPlugins.h"
#include "ui/MixerChooser.h"
#include "ui/UiContext.h"

#include <numeric>
#if JUCE_WINDOWS
 #include <psapi.h>
 #include <tlhelp32.h>
#elif JUCE_MAC
 #include <libproc.h>
 #include <mach/mach.h>
 #include <sys/resource.h>
 #include <unistd.h>
#else
 #include <sys/resource.h>
#endif

namespace soaktest
{
struct ProcessStats
{
    double privateMb = -1.0, workingSetMb = -1.0, cpuSeconds = 0.0;
    int handles = -1, gdi = -1, user = -1, threads = -1;
};

/** What the process holds now (-1 where the platform doesn't say). */
inline ProcessStats readProcessStats()
{
    ProcessStats s;
   #if JUCE_WINDOWS
    const auto self = GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS_EX pmc {};
    pmc.cb = sizeof (pmc);
    if (K32GetProcessMemoryInfo (self, reinterpret_cast<PROCESS_MEMORY_COUNTERS*> (&pmc), sizeof (pmc)))
    {
        s.privateMb = (double) pmc.PrivateUsage / 1048576.0;
        s.workingSetMb = (double) pmc.WorkingSetSize / 1048576.0;
    }
    DWORD handles = 0;
    if (GetProcessHandleCount (self, &handles))
        s.handles = (int) handles;
    s.gdi = (int) GetGuiResources (self, GR_GDIOBJECTS);
    s.user = (int) GetGuiResources (self, GR_USEROBJECTS);
    if (const auto snap = CreateToolhelp32Snapshot (TH32CS_SNAPTHREAD, 0); snap != INVALID_HANDLE_VALUE)
    {
        THREADENTRY32 entry {};
        entry.dwSize = sizeof (entry);
        int n = 0;
        for (BOOL more = Thread32First (snap, &entry); more; more = Thread32Next (snap, &entry))
            if (entry.th32OwnerProcessID == GetCurrentProcessId())
                ++n;
        CloseHandle (snap);
        s.threads = n;
    }
    FILETIME created {}, exited {}, kernel {}, user {};
    if (GetProcessTimes (self, &created, &exited, &kernel, &user))
    {
        auto seconds = [] (const FILETIME& f) { return (double) (((juce::uint64) f.dwHighDateTime << 32) | f.dwLowDateTime) * 1.0e-7; };
        s.cpuSeconds = seconds (kernel) + seconds (user);
    }
   #else
    rusage ru {};
    if (getrusage (RUSAGE_SELF, &ru) == 0)
        s.cpuSeconds = (double) ru.ru_utime.tv_sec + (double) ru.ru_utime.tv_usec * 1.0e-6 + (double) ru.ru_stime.tv_sec
                       + (double) ru.ru_stime.tv_usec * 1.0e-6;
    #if JUCE_MAC
    task_vm_info_data_t vm {};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info (mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t> (&vm), &count) == KERN_SUCCESS)
    {
        s.privateMb = (double) vm.phys_footprint / 1048576.0;
        s.workingSetMb = (double) vm.resident_size / 1048576.0;
    }
    thread_act_array_t list = nullptr;
    mach_msg_type_number_t numThreads = 0;
    if (task_threads (mach_task_self(), &list, &numThreads) == KERN_SUCCESS)
    {
        s.threads = (int) numThreads;
        for (mach_msg_type_number_t i = 0; i < numThreads; ++i)
            mach_port_deallocate (mach_task_self(), list[i]);
        vm_deallocate (mach_task_self(), (vm_address_t) list, numThreads * sizeof (thread_act_t));
    }
    if (const int bytes = proc_pidinfo (getpid(), PROC_PIDLISTFDS, 0, nullptr, 0); bytes > 0)
        s.handles = bytes / (int) PROC_PIDLISTFD_SIZE;
    #else
    juce::StringArray lines;
    lines.addLines (juce::File ("/proc/self/status").loadFileAsString());
    for (auto& line : lines)
    {
        const auto value = line.fromFirstOccurrenceOf (":", false, false).trim().getDoubleValue();
        if (line.startsWith ("RssAnon:"))
            s.privateMb = value / 1024.0;
        else if (line.startsWith ("VmRSS:"))
            s.workingSetMb = value / 1024.0;
        else if (line.startsWith ("Threads:"))
            s.threads = (int) value;
    }
    s.handles = juce::File ("/proc/self/fd").getNumberOfChildFiles (juce::File::findFilesAndDirectories);
    #endif
   #endif
    return s;
}

inline double toDb (double rms) { return 20.0 * std::log10 (juce::jmax (1.0e-12, rms)); }

/** A number with `decimals` places (0: a whole number; juce::String's 0 means "as many as it takes"). */
inline juce::String fmt (double v, int decimals) { return decimals > 0 ? juce::String (v, decimals) : juce::String (juce::roundToInt (v)); }
} // namespace soaktest

//==============================================================================
class Soak final : private juce::Timer
{
public:
    struct Options
    {
        double referenceMinutes = 20.0;
        int sampleSeconds = 30;
        bool uiActions = false; // the monkey clicks too: a reference mismatch is then only reported
        double pace = 1.0;      // scene recalls and stores, show saves and input events this many times as often (a quick try)
        bool selfTest = false;  // after the baseline, input 6's reference tone plays 6 dB down: every check must find it
        bool boards = true;     // switches to another console now and then (and back for each reference check)
        bool recording = true;  // records every channel now and then, and checks the takes
        bool playback = true;   // plays a recording back now and then, through virtual soundcheck
        bool effects = true;    // changes FX slots (effects and the test plug-in) and inserts
        bool routing = true;    // patches inputs and outputs
        /** Changes the audio device's buffer size and sample rate (empty: no device changes);
            returns an error, or nothing. The run's own are deviceRate and deviceBuffer. */
        std::function<juce::String (double sampleRate, int bufferSize)> changeDevice;
        double deviceRate = 48000.0;
        int deviceBuffer = 128;
        /** Reopens the audio device with its first `virgil` channels Virgil's (the VIRGIL group,
            the rest INTERFACE): Virgil alone, "Virgil + another device", or (0) an interface.
            Returns an error, or nothing. Empty: the device stays an interface. */
        std::function<juce::String (int virgil)> changeDeviceShape;
    };

    Soak (MixerEngine& e, Show& s, ui::MainComponent& m, CheckedCallback& cb, livedaw::soak::Signals& sig, const juce::File& homeFolder,
          juce::int64 seed, double plannedSecondsToRun, Options o)
        : engine (e), show (s), main (m), callback (cb), signals (sig), home (homeFolder), rng (seed ^ 0x50a4), plannedSeconds (plannedSecondsToRun),
          options (o)
    {
        refFile = home.getChildFile ("soak-reference.lshow");
        saveFile = home.getChildFile ("soak-autosave.lshow");
        const auto csvFile = home.getChildFile ("soak.csv");
        csvFile.deleteFile();
        csv = std::make_unique<juce::FileOutputStream> (csvFile);
        writeCsv ("minutes,private_mb,working_set_mb,handles,gdi,user,threads,cpu_percent,load_p50_percent,load_p99_percent,load_max_percent,"
                  "blocks,dropouts,late_callbacks,device_xruns,engine_faults,adjustments,reference_checks,reference_mismatches,faults");
        startMs = lastTick = now();
        lastCpu = soaktest::readProcessStats().cpuSeconds;
        lastCpuAt = startMs;
        nextSampleAt = startMs + 5000.0;
        nextProgressAt = startMs + 3600.0 * 1000.0;
       #if JUCE_WINDOWS
        // A night's run: the PC doesn't sleep, and the display stays on. A server left idle with
        // its display off held three runs' message threads for 17 minutes (the audio carried on).
        SetThreadExecutionState (ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
       #endif
        startTimer (20);
    }

    ~Soak() override
    {
        stopTimer();
       #if JUCE_WINDOWS
        SetThreadExecutionState (ES_CONTINUOUS);
       #endif
    }

    /** Ends the run: the trends, then the report (also written to soak-report.txt). */
    juce::String finish (const juce::String& monkeySummary)
    {
        stopTimer();
        phase = Phase::done;
        signals.reference = false;
        if (recState != Rec::idle)
            finishRecording (now());
        if (switchWindowUntil > 0.0)
            everySecond (switchWindowUntil);
        sample (now());
        const auto trends = analyseTrends();
        const auto report = buildReport (monkeySummary, trends);
        home.getChildFile ("soak-report.txt").replaceWithText (report);
        actionLog.write ("SOAK REPORT:\n" + report);
        return report;
    }

    bool failed() const { return ! faults.isEmpty(); }

    /** Dropouts a console switch caused: like a show load, a switch rebuilds the console and
        may drop out (the report counts them on their own line; they don't fail the run). */
    juce::int64 switchDropouts() const { return dropoutsWhileSwitching; }

private:
    enum class Phase
    {
        start,
        reloaded,  // the reference show loaded: settling before the measurement
        measuring,
        running,
        done
    };

    struct Pick
    {
        livedaw::StripKind kind = livedaw::StripKind::Channel;
        int index = -1;
        livedaw::Strip* strip = nullptr;
    };

    struct Ride
    {
        enum What { fader, pan, send } what = fader;
        livedaw::StripKind kind;
        int index = 0, slot = -1;
        float from = 0.0f, to = 0.0f;
        double start = 0.0, length = 1.0;
    };

    struct Restore
    {
        enum What { unmute, unsolo } what = unmute;
        livedaw::StripKind kind;
        int index = 0;
        double at = 0.0;
    };

    struct Sample
    {
        double hours = 0.0;
        soaktest::ProcessStats process;
        double cpuPercent = 0.0;
        livedaw::soak::Signals::Load load;
    };

    /** A resource's course after the warm-up, judged by its low points (see lowPoints). */
    struct Trend
    {
        bool valid = false;
        double first = 0.0, last = 0.0, highest = 0.0; // the first and last low points, the highest sample
        double perHour = 0.0, latePerHour = 0.0;       // the low points' slope: all of them, the second half's
    };

    struct Point
    {
        double hours = 0.0, value = 0.0;
    };

    using Measurement = livedaw::soak::Signals::Measurement;
    static constexpr int kOutputs = livedaw::soak::Signals::kOutputs;
    static constexpr int kLevels = kOutputs + livedaw::soak::Signals::kToneOutputs * livedaw::soak::Signals::kInputs;
    static constexpr int kScenes = 8;
    static constexpr livedaw::StripKind kKinds[] = { livedaw::StripKind::Channel, livedaw::StripKind::Aux, livedaw::StripKind::Bus,
                                                     livedaw::StripKind::Main, livedaw::StripKind::Matrix };

    static double now() { return juce::Time::getMillisecondCounterHiRes(); }
    double hours (double t) const { return (t - startMs) / 3600000.0; }

    //==============================================================================
    void timerCallback() override
    {
        const double t = now();
        const double dt = juce::jlimit (0.0, 1.0, (t - lastTick) / 1000.0);
        lastTick = t;
        switch (phase)
        {
            case Phase::start:     setUp(); return;
            case Phase::reloaded:  if (t >= phaseUntil) measure(); break;
            case Phase::measuring: collect (t); break;
            case Phase::running:   operate (t, dt); break;
            case Phase::done:      return;
        }
        if (t >= nextSecondAt)
            everySecond (t);
        if (t >= nextSampleAt)
            sample (t);
        if (t >= nextProgressAt)
            progress (t);
    }

    void setUp()
    {
        startBoard = soakBoard = main.runningConsole();
        boardsVisited.insert (ui::mixerChooser::label (startBoard));
        actionLog.write ("SOAK: " + juce::String (plannedSeconds / 3600.0, 2) + " h on " + juce::String (engine.getChannels().size())
                         + " channels; a reference mix, then the reference show");
        setReferenceMix();
        if (const auto r = show.saveToFile (refFile); r.failed())
        {
            fault ("SETUP", "the reference show could not be saved: " + r.getErrorMessage());
            noReference = true;
            createScenes();
            startRunning (now());
            return;
        }
        beginReference (true);
    }

    /** Every strip up and unmuted, the channels spread across the pan and sent to a bus. */
    void setReferenceMix()
    {
        const int numBuses = (int) engine.getBuses().size();
        int n = 0;
        for (auto kind : kKinds)
            for (auto& sp : engine.getStrips (kind))
            {
                auto& p = sp->params;
                const bool input = sp->isInput();
                p.faderDb.store (input ? -10.0f : 0.0f);
                p.mute.store (false);
                p.solo.store (false);
                p.pan.store (input ? (float) ((n % 9) - 4) * 25.0f : 0.0f);
                if (input && numBuses > 0)
                    if (auto* send = ld::ld_strip_send (sp->getHandle(), n % numBuses))
                    {
                        send->enabled.store (true);
                        send->mode.store (1); // POST
                        send->levelDb.store (-10.0f);
                    }
                if (kind != livedaw::StripKind::Main && kind != livedaw::StripKind::Matrix)
                    if (auto* toMain = ld::ld_strip_main_send (sp->getHandle(), 0))
                    {
                        toMain->on.store (true);
                        toMain->levelDb.store (0.0f);
                    }
                ++n;
            }
    }

    //==============================================================================
    // The reference check.

    void beginReference (bool forBaseline)
    {
        referenceIsBaseline = forBaseline;
        measureStep = 0;
        rides.clear();
        restores.clear();
        signals.reference = true;
        overrunsBefore = callback.overruns.load();
        actionLog.write (forBaseline ? juce::String ("SOAK: loading the reference show for the baseline")
                                  : "SOAK: reference check " + juce::String (referenceChecks + 1) + ": loading the reference show");
        const double t0 = now();
        const auto r = main.reloadShow (refFile, true);
        const double took = now() - t0;
        loadMsMin = juce::jmin (loadMsMin, took);
        loadMsMax = juce::jmax (loadMsMax, took);
        if (r.failed())
            fault ("REFERENCE", "the reference show didn't load: " + r.getErrorMessage());
        phase = Phase::reloaded;
        phaseUntil = now() + 4000.0; // dynamics and filters settle
    }

    void measure()
    {
        if (signals.requestMeasurement (juce::roundToInt (callback.sampleRate.load()))) // one second
        {
            phase = Phase::measuring;
            measureDeadline = now() + 10000.0;
        }
    }

    void collect (double t)
    {
        Measurement m;
        if (! signals.takeMeasurement (m))
        {
            if (t > measureDeadline)
            {
                signals.cancelMeasurement();
                fault ("REFERENCE", "no measurement in 10 s (has the audio stopped?)");
                endReference (t);
            }
            return;
        }
        if (referenceIsBaseline)
        {
            if (measureStep++ == 0)
            {
                firstBaseline = m; // a second measurement shows how much the outputs move by themselves
                measure();
                return;
            }
            setBaseline (m);
        }
        else
            compare (m);
        endReference (t);
    }

    /** The levels a reference check compares: each output's, then each input's tone on each of
        the first outputs (a path), in dBFS. */
    static std::vector<double> levelsOf (const Measurement& m)
    {
        std::vector<double> v;
        v.reserve ((size_t) kLevels);
        for (auto rms : m.rms)
            v.push_back (soaktest::toDb (rms));
        for (auto& output : m.tone)
            for (auto amplitude : output)
                v.push_back (soaktest::toDb (amplitude / std::sqrt (2.0))); // as the RMS of that tone alone
        return v;
    }

    static juce::String levelName (int k)
    {
        if (k < kOutputs)
            return "output " + juce::String (k + 1);
        k -= kOutputs;
        return "input " + juce::String (k % livedaw::soak::Signals::kInputs + 1) + " to output " + juce::String (k / livedaw::soak::Signals::kInputs + 1);
    }

    void setBaseline (const Measurement& second)
    {
        const auto a = levelsOf (firstBaseline), b = levelsOf (second);
        // A path is compared when it's within 20 dB of the output's strongest: a channel's own
        // path, not the far side of a hard pan or what's left of another tone there.
        std::array<double, livedaw::soak::Signals::kToneOutputs> strongest;
        strongest.fill (-200.0);
        for (int k = kOutputs; k < kLevels; ++k)
        {
            auto& s = strongest[(size_t) ((k - kOutputs) / livedaw::soak::Signals::kInputs)];
            s = juce::jmax (s, juce::jmin (a[(size_t) k], b[(size_t) k]));
        }
        juce::StringArray outputs;
        double widest = 0.0;
        int paths = 0;
        for (int k = 0; k < kLevels; ++k)
        {
            const double floor = k < kOutputs ? -80.0 : juce::jmax (-80.0, strongest[(size_t) ((k - kOutputs) / livedaw::soak::Signals::kInputs)] - 20.0);
            baseline[(size_t) k] = 0.5 * (a[(size_t) k] + b[(size_t) k]);
            active[(size_t) k] = a[(size_t) k] > floor && b[(size_t) k] > floor;
            silent[(size_t) k] = a[(size_t) k] < -100.0 && b[(size_t) k] < -100.0;
            tolerance[(size_t) k] = juce::jmax (0.5, 3.0 * std::abs (a[(size_t) k] - b[(size_t) k]) + 0.25);
            if (! active[(size_t) k])
                continue;
            widest = juce::jmax (widest, tolerance[(size_t) k]);
            if (k >= kOutputs)
                ++paths;
            else if (outputs.size() < 8)
                outputs.add (juce::String (k + 1) + " at " + juce::String (baseline[(size_t) k], 1));
        }
        const int count = (int) std::count (active.begin(), active.begin() + kOutputs, true);
        if (count == 0)
        {
            noReference = true;
            actionLog.write ("SOAK: baseline: no output carries the reference tones, so the reference and silence checks are off");
            return;
        }
        actionLog.write ("SOAK: baseline: " + juce::String (count) + " output(s) carry the reference tones (" + outputs.joinIntoString (", ")
                         + (count > outputs.size() ? ", ..." : "") + " dBFS), " + juce::String (paths)
                         + " input-to-output paths can be told apart; a check allows up to " + juce::String (widest, 2) + " dB");
        if (options.selfTest)
        {
            signals.quieterInput = 5;
            actionLog.write ("SOAK: self-test: input 6's reference tone is 6 dB down from now on, so every reference check should find it");
        }
    }

    void compare (const Measurement& measurement)
    {
        ++referenceChecks;
        const auto m = levelsOf (measurement);
        juce::StringArray bad;
        double worst = 0.0;
        int worstLevel = 0;
        for (int k = 0; k < kLevels; ++k)
        {
            const double level = m[(size_t) k];
            if (active[(size_t) k])
            {
                const double was = baseline[(size_t) k], diff = std::abs (level - was);
                if (diff > worst)
                {
                    worst = diff;
                    worstLevel = k;
                }
                if (diff > tolerance[(size_t) k])
                    bad.add (levelName (k) + " " + juce::String (was, 1) + " -> " + juce::String (level, 1) + " dBFS");
            }
            else if (silent[(size_t) k] && level > -70.0)
                bad.add (levelName (k) + " silent -> " + juce::String (level, 1) + " dBFS");
        }
        worstReferenceDiff = juce::jmax (worstReferenceDiff, worst);
        if (bad.isEmpty())
        {
            actionLog.write ("SOAK: reference check " + juce::String (referenceChecks) + " matched (largest difference " + juce::String (worst, 2)
                             + " dB, " + levelName (worstLevel) + ")");
            return;
        }
        ++referenceMismatches;
        if (bad.size() > 6)
        {
            const int more = bad.size() - 6;
            bad.removeRange (6, more);
            bad.add ("and " + juce::String (more) + " more");
        }
        const auto what = "check " + juce::String (referenceChecks) + ": " + bad.joinIntoString (", ");
        if (options.uiActions)
            actionLog.write ("SOAK: reference " + what + " (the monkey clicks too: for information)");
        else
            fault ("REFERENCE MISMATCH", what);
    }

    void endReference (double t)
    {
        signals.reference = false;
        dropoutsWhileLoading += callback.overruns.load() - overrunsBefore;
        createScenes();
        startRunning (t);
    }

    /** Scenes of random mixes (every other one fading), stored anew after each reference load. */
    void createScenes()
    {
        sceneIndices.clear();
        for (int i = 0; i < kScenes; ++i)
        {
            randomiseAll();
            keepMainsUp();
            const int index = show.addScene ("SOAK " + juce::String (i + 1));
            if (index < 0)
                continue;
            if (i % 2 == 1)
                show.setSceneFadeSeconds (index, 0.5 + 3.5 * rng.nextDouble());
            sceneIndices.push_back (index);
            count ("new scene");
        }
    }

    /** `ms`, sooner by the --soak-pace. */
    double paced (double ms) const { return ms / juce::jmax (1.0, options.pace); }

    void startRunning (double t)
    {
        phase = Phase::running;
        nextReferenceAt = t + options.referenceMinutes * 60000.0;
        if (nextRecallAt <= 0.0)
        {
            nextRecallAt = t + paced (30000.0);
            nextStoreAt = t + paced (300000.0);
            nextSaveAt = t + paced (600000.0);
            nextEventAt = t + paced (240000.0);
            nextRecordAt = t + paced (120000.0);
            nextSwitchAt = t + paced (420000.0);
            nextDeviceAt = t + paced (900000.0);
        }
    }

    //==============================================================================
    // The engineer.

    void operate (double t, double dt)
    {
        advanceRides (t);
        for (auto it = restores.begin(); it != restores.end();)
        {
            if (t < it->at)
            {
                ++it;
                continue;
            }
            if (auto* s = lookup (it->kind, it->index))
                (it->what == Restore::unmute ? s->params.mute : s->params.solo).store (false);
            it = restores.erase (it);
        }

        // How often a second, on average.
        static const std::pair<const char*, double> acts[] = {
            { "fader ride", 1.5 },    { "pan move", 0.25 },      { "send ride", 0.5 },        { "send on/off", 0.05 },
            { "mute", 0.3 },          { "solo", 0.03 },          { "EQ change", 0.8 },        { "EQ on/off", 0.05 },
            { "EQ model", 0.01 },     { "dynamics change", 0.4 }, { "dynamics on/off", 0.05 }, { "dynamics model", 0.01 },
            { "gate change", 0.3 },   { "gate on/off", 0.04 },   { "gate model", 0.008 },     { "filter change", 0.1 },
            { "rename", 0.02 },       { "main ride", 0.02 },     { "main mute", 0.004 },
            { "FX change", options.effects ? 0.01 : 0.0 },      { "insert change", options.effects ? 0.02 : 0.0 },
            { "input patch", options.routing ? 0.01 : 0.0 },    { "output patch", options.routing ? 0.01 : 0.0 },
        };
        for (int i = 0; i < (int) std::size (acts); ++i)
            if (rng.nextDouble() < acts[i].second * dt)
                act (i, acts[i].first);

        if (t >= nextRecallAt)
        {
            nextRecallAt = t + paced (30000.0 + 60000.0 * rng.nextDouble());
            recallScene();
        }
        if (t >= nextStoreAt)
        {
            nextStoreAt = t + paced (300000.0 + 300000.0 * rng.nextDouble());
            storeScene();
        }
        if (t >= nextSaveAt)
        {
            nextSaveAt = t + paced (600000.0);
            saveShow();
        }
        if (t >= nextEventAt)
        {
            nextEventAt = t + paced (360000.0 + 540000.0 * rng.nextDouble());
            inputEvent (t);
        }

        // A recording runs to its end before the console changes or the reference show loads.
        if (recState != Rec::idle)
        {
            recordStep (t);
            return;
        }
        if (options.recording && t >= nextRecordAt)
        {
            nextRecordAt = t + paced (600000.0 + 600000.0 * rng.nextDouble());
            startRecording (t);
            return;
        }
        if (options.boards && t >= nextSwitchAt)
        {
            nextSwitchAt = t + paced (480000.0 + 600000.0 * rng.nextDouble());
            switchBoard (t, otherBoard(), false);
            return;
        }
        if (options.changeDevice != nullptr && t >= nextDeviceAt)
        {
            nextDeviceAt = t + paced (1800000.0 + 1800000.0 * rng.nextDouble());
            changeDevice (t, false);
            return;
        }
        if (! noReference && t >= nextReferenceAt)
        {
            // The baseline was measured at the run's own rate and buffer size: back to them first.
            if (deviceRate != options.deviceRate || deviceBuffer != options.deviceBuffer)
            {
                changeDevice (t, true);
                nextReferenceAt = t + 5000.0;
                return;
            }
            // The reference show is the first console's: back to it first.
            if (main.runningConsole() == startBoard || switchBoard (t, startBoard, true))
                beginReference (false);
            else
                nextReferenceAt = t + options.referenceMinutes * 60000.0;
        }
    }

    //==============================================================================
    // Switching consoles: the INTERFACE choice, as an engineer makes it (a console picked up
    // where it was left, or a fresh one the first time). The console's channels, buses and
    // surface change under a show that keeps playing.

    static constexpr ui::InterfaceKind kBoards[] = { ui::InterfaceKind::Wing,      ui::InterfaceKind::Universal, ui::InterfaceKind::X32,
                                                     ui::InterfaceKind::ProMix,    ui::InterfaceKind::Yamaha02R, ui::InterfaceKind::Sq5,
                                                     ui::InterfaceKind::Yamaha01V, ui::InterfaceKind::DLive,     ui::InterfaceKind::Dm2000,
                                                     ui::InterfaceKind::Pro2,      ui::InterfaceKind::Xenyx1202 };

    /** The dropouts of a console switch or a device change: those until 3 s after it (counted
        on their own, as a show load's are). */
    void openSettleWindow (double t)
    {
        if (switchWindowUntil <= 0.0)
            overrunsBeforeSwitch = callback.overruns.load();
        switchWindowUntil = t + 3000.0;
    }

    //==============================================================================
    // The audio device's buffer size and sample rate, as on SETUP's audio page. Never shorter
    // blocks than the run's own (the same load or less), so dropouts still count.

    void changeDevice (double t, bool back)
    {
        double rate = options.deviceRate;
        int buffer = options.deviceBuffer;
        if (! back)
        {
            static constexpr double rates[] = { 44100.0, 48000.0, 88200.0, 96000.0 };
            if (rng.nextInt (10) >= 6)
                rate = rates[rng.nextInt ((int) std::size (rates))];
            int least = 16;
            while (least < options.deviceBuffer * rate / options.deviceRate - 0.5)
                least *= 2;
            buffer = juce::jmin (2048, least << rng.nextInt (4));
            if (rate == deviceRate && buffer == deviceBuffer)
                buffer = buffer < 2048 ? buffer * 2 : least;
        }
        rides.clear();
        openSettleWindow (t);
        const double t0 = now();
        const auto error = options.changeDevice (rate, buffer);
        const double took = now() - t0;
        deviceMsMax = juce::jmax (deviceMsMax, took);
        if (error.isNotEmpty())
            fault ("DEVICE", juce::String (buffer) + " samples at " + juce::String (rate, 0) + " Hz: " + error);
        deviceRate = rate;
        deviceBuffer = buffer;
        ++deviceChanges;
        deviceSettings.insert (juce::String (buffer) + " @ " + juce::String (rate / 1000.0, 1) + " kHz");
        count ("device change");
        actionLog.write ("SOAK: audio device " + juce::String (back ? "back to " : "now ") + juce::String (buffer) + " samples at "
                         + juce::String (rate, 0) + " Hz (" + soaktest::fmt (took, 0) + " ms)");
        quietUntil = t + 10000.0;
    }

    ui::InterfaceKind otherBoard()
    {
        const auto running = main.runningConsole();
        for (;;)
            if (const auto kind = kBoards[(size_t) rng.nextInt ((int) std::size (kBoards))]; kind != running)
                return kind;
    }

    /** Switches to `to`. Unless the reference show is about to load, the new console gets the
        reference mix (every strip up) and scenes of its own. */
    bool switchBoard (double t, ui::InterfaceKind to, bool forReference)
    {
        const auto from = main.runningConsole();
        if (from == to)
            return true;
        rides.clear();
        restores.clear();
        openSettleWindow (t);
        const double t0 = now();
        if (ui::MainComponent::keptConsoleFile (to).existsAsFile())
            main.pickUpConsole (to, false);
        else
            main.startFresh (to);
        const double took = now() - t0;
        switchMsMax = juce::jmax (switchMsMax, took);
        soakBoard = main.runningConsole();
        if (soakBoard != to)
        {
            fault ("BOARD SWITCH", "could not switch from " + ui::mixerChooser::label (from) + " to " + ui::mixerChooser::label (to));
            return false;
        }
        ++boardSwitches;
        boardsVisited.insert (ui::mixerChooser::label (to));
        count ("board switch");
        actionLog.write ("SOAK: switched from " + ui::mixerChooser::label (from) + " to " + ui::mixerChooser::label (to) + " in "
                         + soaktest::fmt (took, 0) + " ms (" + juce::String (engine.getChannels().size()) + " channels)");
        quietUntil = t + 10000.0;
        if (! forReference)
        {
            setReferenceMix();
            show.clearScenes ("SOAK");
            createScenes();
        }
        return true;
    }

    //==============================================================================
    // Recording: RECORD ALL CHANNELS into a new project, 20 to 60 s, in a different format
    // each time. Each take must be there, readable, as long as the recording and not silent;
    // the project folder is deleted once checked (64 channels of 32-bit float: 12 MB a second).
    // Every third recording is instead on the recorder's own tracks, 4 to 64 of them made as
    // ADD TRACK makes them (each records the computer's input of its number), with the audio
    // device in turn Virgil alone, "Virgil + another device" and an interface: a track's input
    // the device hasn't got, or one that records the wrong input or nothing, is a fault. (Each
    // new track took INTERFACE n, which Virgil alone hasn't got: nothing could be recorded.)

    static AudioFileFormat recordFormat (int n)
    {
        switch (n % 4)
        {
            case 0:  return AudioFileFormat::wav (32);
            case 1:  return AudioFileFormat::wav (24);
            case 2:  return AudioFileFormat::flac (24);
            default: return AudioFileFormat::aiff (24);
        }
    }

    std::vector<daw::Session::ChannelInfo> channelInfos() const
    {
        std::vector<daw::Session::ChannelInfo> channels;
        for (auto& s : engine.getChannels())
        {
            daw::Session::ChannelInfo ch;
            ch.number = s->getNumber();
            ch.colour = s->getColourIndex();
            ch.stereo = s->params.stereo.load();
            ch.inputPort = s->getInputLeft();
            if (ch.inputPort >= 0 && ! engine.canRecordInput (ch.inputPort, ch.stereo))
                ch.inputPort = -1; // its pre-fader signal, as RECORD ALL CHANNELS does
            channels.push_back (ch);
        }
        return channels;
    }

    static juce::String shapeName (int virgil)
    {
        return virgil <= 0 ? juce::String ("an interface")
             : virgil >= livedaw::soak::Signals::kInputs ? juce::String ("Virgil alone")
                                                         : "Virgil + another device (" + juce::String (virgil) + " + "
                                                               + juce::String (livedaw::soak::Signals::kInputs - virgil) + ")";
    }

    /** Reopens the audio device with its first `virgil` channels Virgil's. False after a fault. */
    bool setDeviceShape (double t, int virgil)
    {
        if (options.changeDeviceShape == nullptr || virgil == deviceVirgil)
            return true;
        rides.clear();
        openSettleWindow (t);
        const double t0 = now();
        const auto error = options.changeDeviceShape (virgil);
        const double took = now() - t0;
        deviceMsMax = juce::jmax (deviceMsMax, took);
        if (error.isNotEmpty())
        {
            fault ("DEVICE", shapeName (virgil) + ": " + error);
            return false;
        }
        deviceVirgil = virgil;
        ++deviceChanges;
        deviceSettings.insert (shapeName (virgil));
        count ("device change");
        actionLog.write ("SOAK: audio device now " + shapeName (virgil) + " (" + soaktest::fmt (took, 0) + " ms)");
        quietUntil = t + 10000.0;
        return true;
    }

    void startRecording (double t)
    {
        auto& session = main.getRecordingSession();
        session.newProject();
        ownTracks = recordings % 3 == 1;
        if (ownTracks)
        {
            static constexpr int shapes[] = { livedaw::soak::Signals::kInputs, livedaw::soak::Signals::kInputs / 2, 0 };
            const int virgil = shapes[ownTrackRecordings % (int) std::size (shapes)];
            if (! setDeviceShape (t, virgil))
                return;
            // On Virgil + another device, more tracks than Virgil has: the last are the other device's.
            const int least = virgil > 0 && virgil < livedaw::soak::Signals::kInputs ? virgil + 1 : 4;
            const int n = least + rng.nextInt (Recorder::kMaxRecordTracks - least + 1);
            for (int i = 0; i < n; ++i)
                session.addNewTrack();
            session.armAll (true);
        }
        else
        {
            const auto channels = channelInfos();
            if (channels.empty())
                return;
            session.setupRecordAllChannels (channels);
        }
        recFormat = recordFormat (recordings);
        session.setRecordFormat (recFormat);
        recorderDropoutsBefore = session.getRecorder().getDropouts();
        if (const auto r = session.record(); r.failed())
        {
            fault ("RECORDING", "it could not start (" + recFormat.shortName() + (ownTracks ? ", the recorder's own tracks on " + shapeName (deviceVirgil) : juce::String())
                                    + "): " + r.getErrorMessage());
            ++recordings; // the next one is another kind
            finishRecording (t);
            return;
        }
        ++recordings;
        if (ownTracks)
            ++ownTrackRecordings;
        recState = Rec::rolling;
        recArmed = juce::jmin (session.getNumArmed(), Recorder::kMaxRecordTracks);
        recordUntil = t + 1000.0 * (20.0 + 40.0 * rng.nextDouble());
        recCheckDeadline = 0.0;
        count (ownTracks ? "recording, the recorder's own tracks" : "recording");
        actionLog.write ("SOAK: recording " + juce::String (recArmed) + (ownTracks ? " of the recorder's own tracks on " + shapeName (deviceVirgil) : juce::String (" tracks"))
                         + " as " + recFormat.shortName() + " on the " + ui::mixerChooser::label (main.runningConsole()));
    }

    void recordStep (double t)
    {
        auto& session = main.getRecordingSession();
        if (recState == Rec::rolling)
        {
            if (! session.isRecording())
            {
                fault ("RECORDING", "it stopped by itself after " + soaktest::fmt ((double) session.getRecorder().getRecordedLength()
                                                                                       / juce::jmax (1.0, session.getRecorder().getSampleRate()), 1) + " s");
                finishRecording (t);
                return;
            }
            if (t < recordUntil)
                return;
            recSeconds = (double) session.getRecordedLength() / juce::jmax (1.0, session.getRecorder().getSampleRate());
            session.stop();
            recState = Rec::finishing;
            recCheckDeadline = t + 15000.0; // the disk thread finishes the files, the session files the takes
            return;
        }
        if (recState == Rec::playing)
        {
            playStep (t);
            return;
        }
        // The takes arrive as clips on the armed tracks.
        if (countTakes() < recArmed && t < recCheckDeadline)
            return;
        if (checkRecording() && options.playback && ! ownTracks && rng.nextInt (10) < 6)
            startPlayback (t);
        else
            finishRecording (t);
    }

    //==============================================================================
    // Playback: VIRTUAL SOUNDCHECK as the recorder page's key does it (each channel's ALT input
    // its track's playback channel, INPUT SELECT GLOBAL, ALT), in PLAY, LOOP or A->B.

    void startPlayback (double t)
    {
        auto& session = main.getRecordingSession();
        const auto routes = session.virtualSoundcheckRoutes (channelInfos());
        if (routes.empty())
        {
            fault ("PLAYBACK", "virtual soundcheck finds no track for any channel after a recording of " + juce::String (recArmed) + " tracks");
            finishRecording (t);
            return;
        }
        soundcheck.clear();
        for (auto& r : routes)
            for (auto& s : engine.getChannels())
                if (s->getNumber() == r.channelNumber)
                {
                    soundcheck.push_back ({ r.channelNumber, s->isSrcAuto(), s->isAltSelected(), s->getAltInputLeft(), s->getAltInputRight() });
                    s->setAltInput (Recorder::playbackSource (r.playChannel), r.stereo ? Recorder::playbackSource (r.playChannel + 1) : -1);
                    s->setSrcAuto (true);
                    s->setAltSelected (true);
                }

        const double rate = juce::jmax (1.0, session.getRecorder().getSampleRate());
        const auto length = (juce::int64) (recSeconds * rate);
        const int r = rng.nextInt (10);
        playMode = r < 5 || recSeconds < 12.0 ? PlayMode::Play : r < 8 ? PlayMode::Loop : PlayMode::AToB;
        loopA = loopB = 0;
        if (playMode != PlayMode::Play)
        {
            loopA = (juce::int64) ((double) length * 0.3 * rng.nextDouble());
            loopB = juce::jmin (length - (juce::int64) rate, loopA + (juce::int64) (rate * (3.0 + 5.0 * rng.nextDouble())));
            session.getProject().setLoop (loopA, loopB);
        }
        session.setPlayMode (playMode);
        session.locate (playMode == PlayMode::Loop ? loopA : 0);
        recorderDropoutsBefore = session.getRecorder().getDropouts();
        session.play();
        // PLAY stops before the takes end; A->B stops at B by itself.
        const double seconds = playMode == PlayMode::Play     ? juce::jmin (recSeconds - 3.0, 15.0 + 25.0 * rng.nextDouble())
                             : playMode == PlayMode::Loop     ? 15.0 + 15.0 * rng.nextDouble()
                                                               : (double) (loopB - loopA) / rate;
        playStarted = t;
        unheardSince = mutedOutputsSince = 0.0;
        soundcheckFaulted = false;
        playUntil = t + 1000.0 * seconds;
        nextLocateAt = playMode == PlayMode::Play && seconds > 12.0 ? t + 1000.0 * (4.0 + (seconds - 10.0) * rng.nextDouble()) : 0.0;
        lastPosition = -1;
        recState = Rec::playing;
        ++playbacks;
        count ("playback");
        actionLog.write ("SOAK: virtual soundcheck on " + juce::String ((int) soundcheck.size()) + " channels, playing "
                         + juce::String (playMode == PlayMode::Play ? "PLAY" : playMode == PlayMode::Loop ? "LOOP" : "A->B") + " for "
                         + soaktest::fmt (seconds, 1) + " s");
    }

    /** Twice a second while playing: the position moves on (inside the loop in LOOP); A->B stops at B. */
    void playStep (double t)
    {
        if (t < lastPlayCheck + 500.0)
            return;
        lastPlayCheck = t;
        auto& session = main.getRecordingSession();
        const double rate = juce::jmax (1.0, session.getRecorder().getSampleRate());
        const auto pos = session.getPosition();
        const bool stopped = session.getState() == Recorder::State::Stopped;
        checkSoundcheckHeard (t, stopped);
        const double secs = (t - playStarted) / 1000.0;
        juce::String problem;
        if (playMode == PlayMode::AToB)
        {
            if (stopped && t < playUntil - 1000.0)
                problem = "A->B stopped after " + soaktest::fmt (secs, 1) + " s, " + soaktest::fmt ((double) (pos - loopA) / rate, 1) + " s past A (B is "
                          + soaktest::fmt ((double) (loopB - loopA) / rate, 1) + " s)";
            else if (! stopped && t > playUntil + 3000.0)
                problem = "A->B still plays " + soaktest::fmt ((t - playUntil) / 1000.0, 1) + " s after it should have stopped at B";
            else if (! stopped)
                return;
        }
        else
        {
            if (stopped)
                problem = juce::String (playMode == PlayMode::Loop ? "LOOP" : "PLAY") + " stopped by itself after " + soaktest::fmt (secs, 1) + " s";
            else if (playMode == PlayMode::Loop && secs > 1.0 && (pos < loopA || pos > loopB + (juce::int64) rate))
                problem = "LOOP left its range: at " + soaktest::fmt ((double) pos / rate, 1) + " s, the loop " + soaktest::fmt ((double) loopA / rate, 1)
                          + " to " + soaktest::fmt ((double) loopB / rate, 1) + " s";
            else if (playMode == PlayMode::Play && lastPosition >= 0 && session.getState() == Recorder::State::Playing && pos <= lastPosition)
                problem = "PLAY stands still at " + soaktest::fmt ((double) pos / rate, 1) + " s";
            lastPosition = session.getState() == Recorder::State::Playing ? pos : -1;
            if (problem.isEmpty() && nextLocateAt > 0.0 && t >= nextLocateAt)
            {
                nextLocateAt = 0.0;
                const auto to = (juce::int64) (rate * (recSeconds - 3.0 - (playUntil - t) / 1000.0) * rng.nextDouble());
                session.locate (to);
                lastPosition = -1;
                actionLog.write ("SOAK: locate to " + soaktest::fmt ((double) to / rate, 1) + " s");
            }
            if (problem.isEmpty() && t < playUntil)
                return;
        }
        const int dropouts = session.getRecorder().getDropouts() - recorderDropoutsBefore;
        if (dropouts > 0)
            problem += juce::String (problem.isEmpty() ? "" : "; ") + juce::String (dropouts) + " disk buffer dropout(s) while playing";
        if (problem.isNotEmpty())
            fault ("PLAYBACK", problem);
        playedSeconds += secs;
        finishRecording (t);
    }

    /** While virtual soundcheck plays: the channels must hear their takes (their input meters),
        and the outputs carry them. 10 s of neither is a fault, once a playback: longer than the
        soak's own input silence (8 s), which the takes may have recorded. */
    void checkSoundcheckHeard (double t, bool stopped)
    {
        if (stopped || t < playStarted + 1500.0)
        {
            unheardSince = mutedOutputsSince = 0.0;
            return;
        }
        const auto& meters = main.getUiContext().meters;
        int hearing = 0;
        const Strip* first = nullptr;
        for (auto& c : soundcheck)
            for (auto& s : engine.getChannels())
                if (s->getNumber() == c.number)
                {
                    first = first != nullptr ? first : s.get();
                    if (meters.get (s.get(), MeterPoint::Input, 0) > 1.0e-4f) // -80 dBFS
                        ++hearing;
                }
        auto state = [&]
        {
            if (first == nullptr)
                return juce::String ("no channel");
            return "CH " + juce::String (first->getNumber()) + ": " + (first->isAltSelected() ? "ALT" : "MAIN") + (first->isSrcAuto() ? " (GLOBAL)" : "")
                   + ", ALT input " + juce::String (first->getAltInputLeft()) + ", MAIN input " + juce::String (first->getInputLeft()) + ", the recorder at "
                   + soaktest::fmt ((double) main.getRecordingSession().getPosition() / juce::jmax (1.0, main.getRecordingSession().getRecorder().getSampleRate()), 1)
                   + " s";
        };
        unheardSince = hearing > 0 ? 0.0 : unheardSince > 0.0 ? unheardSince : t;
        mutedOutputsSince = hearing == 0 || lastOutputPeak >= 1.0e-5f ? 0.0 : mutedOutputsSince > 0.0 ? mutedOutputsSince : t;
        if (soundcheckFaulted)
            return;
        if (unheardSince > 0.0 && t - unheardSince >= 10000.0)
        {
            soundcheckFaulted = true;
            fault ("PLAYBACK", "virtual soundcheck: none of the " + juce::String ((int) soundcheck.size()) + " channels hears its take for 10 s (" + state() + ")");
        }
        else if (mutedOutputsSince > 0.0 && t - mutedOutputsSince >= 10000.0)
        {
            soundcheckFaulted = true;
            fault ("PLAYBACK", "virtual soundcheck: " + juce::String (hearing) + " of " + juce::String ((int) soundcheck.size())
                                   + " channels hear their takes, but every output is silent for 10 s (" + state() + ")");
        }
    }

    /** Each channel back to its MAIN input, GLOBAL or INDIVIDUAL and its ALT input as before. */
    void endSoundcheck()
    {
        for (auto& c : soundcheck)
            for (auto& s : engine.getChannels())
                if (s->getNumber() == c.number)
                {
                    s->setAltInput (c.altLeft, c.altRight);
                    s->setSrcAuto (c.srcAuto);
                    s->setAltSelected (c.altSelected);
                }
        soundcheck.clear();
    }

    int countTakes()
    {
        auto& project = main.getRecordingSession().getProject();
        int n = 0;
        for (auto& track : project.getTracks())
            if (track.arm && ! project.getClips (track.id).empty())
                ++n;
        return n;
    }

    bool checkRecording()
    {
        auto& session = main.getRecordingSession();
        auto& project = session.getProject();
        const double rate = juce::jmax (1.0, session.getRecorder().getSampleRate());
        juce::StringArray problems;
        int takes = 0, quietTakes = 0, armed = -1;
        juce::StringArray silent;
        juce::int64 bytes = 0;
        for (auto& track : project.getTracks())
        {
            if (! track.arm)
                continue;
            ++armed;
            const auto clips = project.getClips (track.id);
            if (clips.empty())
                continue;
            ++takes;
            const auto file = project.resolve (clips.back().file);
            bytes += file.getSize();
            std::unique_ptr<juce::AudioFormatReader> reader (session.getFormats().createReaderFor (file));
            if (reader == nullptr)
            {
                problems.add (file.getFileName() + " can't be read");
                continue;
            }
            const double seconds = (double) reader->lengthInSamples / rate;
            if (std::abs (seconds - recSeconds) > 0.5)
                problems.add (file.getFileName() + " is " + soaktest::fmt (seconds, 1) + " s long, the recording " + soaktest::fmt (recSeconds, 1) + " s");
            // The first few: every input carries a signal. On the recorder's own tracks also the
            // last few (the second device's, on Virgil + another device), and each must.
            if (ownTracks ? armed < 4 || armed >= recArmed - 4 : takes <= 8)
            {
                juce::Range<float> levels[2];
                reader->readMaxLevels (0, reader->lengthInSamples, levels, (int) juce::jmin (2u, reader->numChannels));
                if (juce::jmax (std::abs (levels[0].getStart()), std::abs (levels[0].getEnd())) < 1.0e-5f)
                {
                    ++quietTakes;
                    silent.add ("track " + juce::String (armed + 1) + " (" + daw::describeSource (track.source) + ")");
                }
            }
        }
        if (takes < recArmed)
            problems.insert (0, juce::String (recArmed - takes) + " of " + juce::String (recArmed) + " takes missing");
        if (ownTracks && quietTakes > 0)
            problems.add ("silent on " + shapeName (deviceVirgil) + ": " + silent.joinIntoString (", "));
        else if (! ownTracks && quietTakes > 4)
            problems.add (juce::String (quietTakes) + " of the first 8 takes silent");
        const int dropouts = session.getRecorder().getDropouts() - recorderDropoutsBefore;
        if (dropouts > 0)
            problems.add (juce::String (dropouts) + " disk buffer dropout(s)");
        recordedSeconds += recSeconds;
        recordedBytes += bytes;
        if (! problems.isEmpty())
        {
            fault ("RECORDING", recFormat.shortName() + ", " + juce::String (recArmed) + (ownTracks ? " of the recorder's own tracks" : " tracks") + ": "
                                    + problems.joinIntoString ("; "));
            return false;
        }
        actionLog.write ("SOAK: recorded " + juce::String (takes) + " takes of " + soaktest::fmt (recSeconds, 1) + " s as " + recFormat.shortName()
                         + " (" + soaktest::fmt ((double) bytes / 1048576.0, 0) + " MB): all there and readable");
        return true;
    }

    void finishRecording (double t)
    {
        auto& session = main.getRecordingSession();
        if (session.getState() != Recorder::State::Stopped)
            session.stop();
        endSoundcheck();
        if (session.getPlayMode() != PlayMode::Play)
            session.setPlayMode (PlayMode::Play);
        const auto folder = session.getProject().getFolder();
        session.newProject();
        if (folder.isDirectory())
            folder.deleteRecursively();
        recState = Rec::idle;
        setDeviceShape (t, 0); // the run's own device again
        // A reference check that came due meanwhile waits a little longer.
        nextReferenceAt = juce::jmax (nextReferenceAt, t + 1000.0);
    }

    void act (int which, const char* name)
    {
        bool done = false;
        switch (which)
        {
            case 0:  done = rideFader (false); break;
            case 1:  done = ridePan(); break;
            case 2:  done = rideSend(); break;
            case 3:  done = toggleSend(); break;
            case 4:  done = toggleMute (false); break;
            case 5:  done = solo(); break;
            case 6:  done = changeBlock (1, 0); break;
            case 7:  done = changeBlock (1, 1); break;
            case 8:  done = changeBlock (1, 2); break;
            case 9:  done = changeBlock (2, 0); break;
            case 10: done = changeBlock (2, 1); break;
            case 11: done = changeBlock (2, 2); break;
            case 12: done = changeBlock (0, 0); break;
            case 13: done = changeBlock (0, 1); break;
            case 14: done = changeBlock (0, 2); break;
            case 15: done = changeFilter(); break;
            case 16: done = rename(); break;
            case 17: done = rideFader (true); break;
            case 18: done = toggleMute (true); break;
            case 19: done = changeFx(); break;
            case 20: done = changeInsert(); break;
            case 21: done = patchInput(); break;
            case 22: done = patchOutput(); break;
            default: break;
        }
        if (done)
            count (name);
    }

    //==============================================================================
    // Effects, plug-ins and routing, as the FX rack, the insert tabs and the routing pages do.

    /** An FX slot gets one of the console's effects (one of slots 1-8 a premium one now and
        then), Sidecar's test plug-in or nothing. */
    bool changeFx()
    {
        auto& fx = engine.getFx();
        const int slots = fx.getNumSlots();
        if (slots <= 0)
            return false;
        const int slot = rng.nextInt (slots);
        auto& ctx = main.getUiContext();
        const int r = rng.nextInt (100);
        if (r < 20)
        {
            const auto desc = sandbox::TestPluginFormat::describe (sandbox::TestPluginFormat::Kind::gain);
            if (! ui::loadPluginIntoFx (ctx, slot, desc))
            {
                fault ("PLUG-IN", "the test plug-in could not be loaded into FX " + juce::String (slot + 1));
                return false;
            }
            actionLog.write ("SOAK: FX " + juce::String (slot + 1) + ": the test plug-in");
            return true;
        }
        ui::clearFx (ctx, slot);
        if (r < 30)
        {
            fx.setModel (slot, ld::kFxNone);
            actionLog.write ("SOAK: FX " + juce::String (slot + 1) + ": none");
            return true;
        }
        // The models the FX rack offers: the console's own, then the other consoles'.
        const auto& models = livedaw::models::offered (livedaw::models::Fx);
        for (int tries = 0; tries < 20 && ! models.empty(); ++tries)
        {
            const auto& m = models[(size_t) rng.nextInt ((int) models.size())];
            if (m.index > ld::kFxExt && FxSlots::isAllowed (m.index, slot) && fx.setModel (slot, m.index))
            {
                actionLog.write ("SOAK: FX " + juce::String (slot + 1) + ": " + m.name);
                return true;
            }
        }
        return false;
    }

    /** A channel's pre (or post) insert on or off, on an FX slot or none. */
    bool changeInsert()
    {
        auto p = pick (true);
        const int slots = engine.getFx().getNumSlots();
        if (p.strip == nullptr || slots <= 0)
            return false;
        const bool post = p.kind == livedaw::StripKind::Channel && rng.nextBool();
        auto& ins = post ? p.strip->params.postInsert() : p.strip->params.preInsert();
        ins.fx.store (rng.nextInt (8) == 0 ? -1 : rng.nextInt (slots));
        ins.on.store (rng.nextInt (3) != 0);
        return true;
    }

    /** A channel takes another input port: a stereo one the pair from there, or now and then a
        right input of its own. */
    bool patchInput()
    {
        auto p = pick (true);
        if (p.strip == nullptr)
            return false;
        constexpr int ports = livedaw::soak::Signals::kInputs;
        p.strip->params.inputLeft.store (rng.nextInt (ports - 1));
        p.strip->params.inputRight.store (rng.nextInt (4) == 0 ? rng.nextInt (ports) : -1); // -1: the left one + 1
        return true;
    }

    /** An output (past the first two) gets a channel's direct out, pre or post fader, or nothing. */
    bool patchOutput()
    {
        const int port = 2 + rng.nextInt (livedaw::soak::Signals::kOutputs - 2);
        const auto& channels = engine.getChannels();
        if (channels.empty())
            return false;
        if (rng.nextInt (5) == 0)
        {
            engine.clearOutput (port);
            return true;
        }
        DirectOut d;
        d.kind = livedaw::StripKind::Channel;
        d.number = 1 + rng.nextInt ((int) channels.size());
        d.side = rng.nextInt (2);
        d.post = rng.nextBool();
        return engine.routeOutputSource (port, d.code());
    }

    livedaw::Strip* lookup (livedaw::StripKind kind, int index) const
    {
        const auto& list = engine.getStrips (kind);
        return juce::isPositiveAndBelow (index, (int) list.size()) ? list[(size_t) index].get() : nullptr;
    }

    Pick pick (bool inputsOnly)
    {
        const int r = rng.nextInt (100);
        auto kind = livedaw::StripKind::Channel;
        if (inputsOnly)
            kind = r < 85 ? livedaw::StripKind::Channel : livedaw::StripKind::Aux;
        else if (r >= 65)
            kind = r < 72 ? livedaw::StripKind::Aux : r < 90 ? livedaw::StripKind::Bus : livedaw::StripKind::Matrix;
        if (engine.getStrips (kind).empty())
            kind = livedaw::StripKind::Channel;
        return pickOf (kind);
    }

    Pick pickOf (livedaw::StripKind kind)
    {
        const auto& list = engine.getStrips (kind);
        if (list.empty())
            return {};
        const int index = rng.nextInt ((int) list.size());
        return { kind, index, list[(size_t) index].get() };
    }

    void addRide (const Pick& p, Ride::What what, int slot, float from, float to)
    {
        if (rides.size() >= 24)
            return;
        Ride r;
        r.what = what;
        r.kind = p.kind;
        r.index = p.index;
        r.slot = slot;
        r.from = from;
        r.to = to;
        r.start = now();
        r.length = 300.0 + 2700.0 * rng.nextDouble(); // a hand on a fader: 0.3 to 3 s
        rides.push_back (r);
    }

    void advanceRides (double t)
    {
        for (auto it = rides.begin(); it != rides.end();)
        {
            auto* s = lookup (it->kind, it->index);
            const double x = juce::jlimit (0.0, 1.0, (t - it->start) / it->length);
            if (s != nullptr)
            {
                const float v = it->from + (it->to - it->from) * (float) (x * x * (3.0 - 2.0 * x));
                switch (it->what)
                {
                    case Ride::fader: s->params.faderDb.store (v); break;
                    case Ride::pan:   s->params.pan.store (v); break;
                    case Ride::send:
                        if (auto* send = ld::ld_strip_find_send (s->getHandle(), it->slot))
                            send->levelDb.store (v);
                        break;
                }
            }
            it = s == nullptr || x >= 1.0 ? rides.erase (it) : std::next (it);
        }
    }

    bool rideFader (bool mains)
    {
        const auto p = mains ? pickOf (livedaw::StripKind::Main) : pick (false);
        if (p.strip == nullptr)
            return false;
        const float to = mains ? (float) (-10.0 + 15.0 * rng.nextDouble())
                               : rng.nextInt (10) == 0 ? -90.0f : (float) (-35.0 + 40.0 * rng.nextDouble());
        addRide (p, Ride::fader, -1, p.strip->params.faderDb.load(), to);
        return true;
    }

    bool ridePan()
    {
        const auto p = pick (false);
        if (p.strip == nullptr)
            return false;
        addRide (p, Ride::pan, -1, p.strip->params.pan.load(), (float) (rng.nextInt (201) - 100));
        return true;
    }

    int randomBusSlot()
    {
        const int numBuses = (int) engine.getBuses().size();
        return numBuses > 0 ? rng.nextInt (numBuses) : -1;
    }

    bool rideSend()
    {
        const auto p = pick (true);
        const int slot = randomBusSlot();
        if (p.strip == nullptr || slot < 0)
            return false;
        auto* send = ld::ld_strip_send (p.strip->getHandle(), slot);
        if (send == nullptr)
            return false;
        addRide (p, Ride::send, slot, send->levelDb.load(), rng.nextInt (10) == 0 ? -90.0f : (float) (-40.0 + 40.0 * rng.nextDouble()));
        return true;
    }

    bool toggleSend()
    {
        const auto p = pick (true);
        const int slot = randomBusSlot();
        if (p.strip == nullptr || slot < 0)
            return false;
        auto* send = ld::ld_strip_send (p.strip->getHandle(), slot);
        if (send == nullptr)
            return false;
        send->enabled.store (! send->enabled.load());
        return true;
    }

    bool toggleMute (bool mains)
    {
        const auto p = mains ? pickOf (livedaw::StripKind::Main) : pick (false);
        if (p.strip == nullptr)
            return false;
        const bool on = mains || ! p.strip->params.mute.load();
        p.strip->params.mute.store (on);
        // Mostly back on a while later; a main always, soon.
        if (on && (mains || rng.nextInt (10) < 7))
            restores.push_back ({ Restore::unmute, p.kind, p.index, now() + (mains ? 500.0 + 2500.0 * rng.nextDouble() : 1000.0 + 19000.0 * rng.nextDouble()) });
        return true;
    }

    bool solo()
    {
        const auto p = pick (false);
        if (p.strip == nullptr)
            return false;
        p.strip->params.solo.store (true);
        restores.push_back ({ Restore::unsolo, p.kind, p.index, now() + 2000.0 + 8000.0 * rng.nextDouble() });
        return true;
    }

    /** A random value of a random parameter of the block's model (as a knob turned anywhere). */
    void setRandomValue (livedaw::models::Table table, int model, std::atomic<float>* values, int maxValues)
    {
        const auto& m = livedaw::models::model (table, model);
        const int np = juce::jmin ((int) m.params.size(), maxValues);
        if (np <= 0)
            return;
        const int i = rng.nextInt (np);
        values[i].store (m.params[(size_t) i].fromNormalised (rng.nextFloat()));
    }

    /** `block`: 0 the gate, 1 the EQ, 2 the dynamics; `how`: 0 a value, 1 on/off, 2 the model. */
    bool changeBlock (int block, int how)
    {
        const auto p = pick (false);
        if (p.strip == nullptr)
            return false;
        auto& sp = p.strip->params;
        if (block == 1)
        {
            if (sp.eq_ == nullptr)
                return false;
            auto& eq = *sp.eq_;
            const auto table = (livedaw::models::Table) p.strip->getEqTable();
            if (how == 1)
                eq.on.store (! eq.on.load());
            else if (how == 2)
            {
                const auto& list = livedaw::models::offered (table);
                if (list.empty())
                    return false;
                p.strip->setModel (livedaw::ModelBlock::Eq, list[(size_t) rng.nextInt ((int) list.size())].index);
            }
            else
                setRandomValue (table, eq.model.load(), eq.values, (int) std::size (eq.values));
            return true;
        }
        auto* dyn = block == 0 ? sp.gate_ : sp.dynamics_;
        if (dyn == nullptr)
            return false;
        if (how == 1)
            dyn->on.store (! dyn->on.load());
        else if (how == 2)
        {
            // A model of the kind the slot holds (a gate's for the gate).
            const auto category = livedaw::models::model (livedaw::models::Dynamics, dyn->model.load()).category;
            std::vector<int> same;
            for (auto& m : livedaw::models::offered (livedaw::models::Dynamics))
                if (m.category == category)
                    same.push_back (m.index);
            if (same.empty())
                return false;
            p.strip->setModel (block == 0 ? livedaw::ModelBlock::Gate : livedaw::ModelBlock::Dynamics, same[(size_t) rng.nextInt ((int) same.size())]);
        }
        else
            setRandomValue (livedaw::models::Dynamics, dyn->model.load(), dyn->values, (int) std::size (dyn->values));
        return true;
    }

    bool changeFilter()
    {
        const auto p = pick (false);
        if (p.strip == nullptr || p.strip->params.filter_ == nullptr)
            return false;
        auto& f = *p.strip->params.filter_;
        switch (rng.nextInt (4))
        {
            case 0:  f.lowCut.store (! f.lowCut.load()); break;
            case 1:  f.lowCutFreq.store ((float) (20.0 * std::pow (20.0, rng.nextDouble()))); break;   // 20 to 400 Hz
            case 2:  f.highCut.store (! f.highCut.load()); break;
            default: f.highCutFreq.store ((float) (2000.0 * std::pow (10.0, rng.nextDouble()))); break; // 2 to 20 kHz
        }
        return true;
    }

    bool rename()
    {
        const auto p = pick (false);
        if (p.strip == nullptr)
            return false;
        p.strip->setName ("SOAK " + juce::String (rng.nextInt (1000)));
        return true;
    }

    /** Sets every strip at random (a scene of its own). */
    void randomiseAll()
    {
        for (auto kind : kKinds)
            for (auto& sp : engine.getStrips (kind))
            {
                auto& p = sp->params;
                const bool isMain = kind == livedaw::StripKind::Main;
                p.faderDb.store (isMain ? (float) (-6.0 + 6.0 * rng.nextDouble()) : (float) (-30.0 + 30.0 * rng.nextDouble()));
                p.mute.store (! isMain && rng.nextInt (8) == 0);
                p.pan.store ((float) (rng.nextInt (201) - 100));
                if (p.eq_ != nullptr)
                {
                    p.eq_->on.store (rng.nextBool());
                    for (int k = 0; k < 3; ++k)
                        setRandomValue ((livedaw::models::Table) sp->getEqTable(), p.eq_->model.load(), p.eq_->values, (int) std::size (p.eq_->values));
                }
                for (auto* dyn : { p.gate_, p.dynamics_ })
                    if (dyn != nullptr)
                    {
                        dyn->on.store (rng.nextInt (dyn == p.gate_ ? 4 : 3) == 0);
                        for (int k = 0; k < 2; ++k)
                            setRandomValue (livedaw::models::Dynamics, dyn->model.load(), dyn->values, (int) std::size (dyn->values));
                    }
                if (p.filter_ != nullptr)
                    p.filter_->lowCut.store (rng.nextBool());
                if (sp->isInput())
                    if (const int slot = randomBusSlot(); slot >= 0)
                        if (auto* send = ld::ld_strip_send (sp->getHandle(), slot))
                        {
                            send->enabled.store (true);
                            send->levelDb.store ((float) (-30.0 + 30.0 * rng.nextDouble()));
                        }
            }
    }

    /** Before a scene is stored: the mains on, so no scene silences the show. */
    void keepMainsUp()
    {
        for (auto& sp : engine.getMains())
        {
            sp->params.mute.store (false);
            sp->params.faderDb.store (juce::jmax (-10.0f, sp->params.faderDb.load()));
        }
    }

    void recallScene()
    {
        if (sceneIndices.empty())
            return;
        const int index = sceneIndices[(size_t) rng.nextInt ((int) sceneIndices.size())];
        if (index >= show.getNumScenes())
            return;
        actionLog.write ("SOAK: recall scene " + juce::String (index + 1));
        show.recallScene (index);
        count ("scene recall");
    }

    void storeScene()
    {
        if (sceneIndices.empty())
            return;
        const int index = sceneIndices[(size_t) rng.nextInt ((int) sceneIndices.size())];
        if (index >= show.getNumScenes())
            return;
        keepMainsUp();
        actionLog.write ("SOAK: store scene " + juce::String (index + 1));
        show.storeScene (index);
        count ("scene store");
    }

    void saveShow()
    {
        actionLog.write ("SOAK: save the show");
        const double t0 = now();
        const auto r = show.saveToFile (saveFile);
        const double took = now() - t0;
        saveMsMax = juce::jmax (saveMsMax, took);
        ++saves;
        count ("show save");
        if (r.failed())
            fault ("SHOW SAVE", r.getErrorMessage());
        else if (saveFile.getSize() <= 0)
            fault ("SHOW SAVE", "the saved show is empty");
    }

    void inputEvent (double t)
    {
        const auto e = (livedaw::soak::Signals::Event) (1 + rng.nextInt (livedaw::soak::Signals::numEvents - 1));
        if (! signals.startEvent (e))
            return;
        actionLog.write (juce::String ("SOAK: input event: ") + livedaw::soak::Signals::eventName (e));
        count (juce::String ("input event: ") + livedaw::soak::Signals::eventName (e));
        if (e == livedaw::soak::Signals::silence || e == livedaw::soak::Signals::denormal)
            quietUntil = t + 15000.0; // the outputs may go quiet
    }

    //==============================================================================
    // Watching.

    void everySecond (double t)
    {
        nextSecondAt = t + 1000.0;
        // The monkey can change the console too (MAKE IT A WING, the console chooser). A fresh
        // console has its strips down: it gets the soak's mix and scenes, as one the soak picks.
        if (phase == Phase::running && main.runningConsole() != soakBoard)
        {
            const auto from = std::exchange (soakBoard, main.runningConsole());
            rides.clear();
            restores.clear();
            boardsVisited.insert (ui::mixerChooser::label (soakBoard));
            count ("board switch by the monkey");
            actionLog.write ("SOAK: the monkey changed the console from " + ui::mixerChooser::label (from) + " to " + ui::mixerChooser::label (soakBoard)
                             + ": the reference mix and scenes");
            setReferenceMix();
            show.clearScenes ("SOAK");
            createScenes();
            quietUntil = t + 10000.0;
        }
        if (switchWindowUntil > 0.0 && t >= switchWindowUntil)
        {
            switchWindowUntil = 0.0;
            dropoutsWhileSwitching += callback.overruns.load() - overrunsBeforeSwitch;
        }
        const float peak = signals.takePeak();
        lastOutputPeak = peak;
        // On Virgil alone the console's patches to INTERFACE carry nothing: the outputs may be quiet.
        if (! noReference && phase == Phase::running && t > quietUntil && deviceVirgil == 0)
        {
            if (peak < 1.0e-5f) // -100 dBFS
            {
                if (++silentSeconds == 30)
                    fault ("SILENT OUTPUT", "every output silent for 30 s (during: " + actionLog.last() + ")");
            }
            else
                silentSeconds = 0;
        }
        else
            silentSeconds = 0;

        if (const auto n = signals.getRunawayBlocks(); n > lastRunaway)
        {
            const float runawayPeak = signals.takeRunawayPeak();
            if (t - lastRunawayReport > 60000.0)
            {
                lastRunawayReport = t;
                fault ("RUNAWAY OUTPUT", juce::String (n - lastRunaway) + " block(s) above +80 dBFS (peak " + juce::String (soaktest::toDb (runawayPeak), 1)
                                            + " dBFS) during: " + actionLog.last());
            }
            lastRunaway = n;
        }
    }

    void sample (double t)
    {
        nextSampleAt = t + options.sampleSeconds * 1000.0;
        Sample s;
        s.hours = hours (t);
        s.process = soaktest::readProcessStats();
        s.cpuPercent = 100.0 * (s.process.cpuSeconds - lastCpu) / juce::jmax (0.001, (t - lastCpuAt) / 1000.0) / juce::jmax (1, juce::SystemStats::getNumCpus());
        lastCpu = s.process.cpuSeconds;
        lastCpuAt = t;
        s.load = signals.takeLoad();
        maxLoad = juce::jmax (maxLoad, s.load.max);
        samples.push_back (s);

        juce::String row;
        row << juce::String (s.hours * 60.0, 1) << "," << juce::String (s.process.privateMb, 1) << "," << juce::String (s.process.workingSetMb, 1) << ","
            << s.process.handles << "," << s.process.gdi << "," << s.process.user << "," << s.process.threads << "," << juce::String (s.cpuPercent, 1) << ","
            << juce::String (100.0 * s.load.p50, 1) << "," << juce::String (100.0 * s.load.p99, 1) << "," << juce::String (100.0 * s.load.max, 1) << ","
            << callback.blocks.load() << "," << callback.overruns.load() << "," << callback.lateCallbacks.load() << "," << deviceXruns() << ","
            << callback.engine.getEngineFaults() << "," << totalActions << "," << referenceChecks << "," << referenceMismatches << "," << faults.size();
        writeCsv (row);
    }

    void progress (double t)
    {
        nextProgressAt = t + 3600.0 * 1000.0;
        if (samples.empty())
            return;
        const auto& first = samples.front().process;
        const auto& last = samples.back().process;
        actionLog.write ("PROGRESS: " + juce::String (hours (t), 1) + " h of " + juce::String (plannedSeconds / 3600.0, 1) + " h; "
                         + juce::String (totalActions) + " adjustments; dropouts " + juce::String (callback.overruns.load()) + "; reference checks "
                         + juce::String (referenceChecks) + " (" + juce::String (referenceMismatches) + " mismatched); faults " + juce::String (faults.size())
                         + "; private memory " + soaktest::fmt (first.privateMb, 0) + " -> " + soaktest::fmt (last.privateMb, 0) + " MB, handles "
                         + juce::String (first.handles) + " -> " + juce::String (last.handles) + ", GDI " + juce::String (first.gdi) + " -> "
                         + juce::String (last.gdi) + ", threads " + juce::String (first.threads) + " -> " + juce::String (last.threads));
    }

    int deviceXruns() const
    {
        auto* d = callback.device.load();
        return d != nullptr ? d->getXRunCount() : 0;
    }

    //==============================================================================
    // The end.

    double warmUpHours() const
    {
        // The first 10 minutes (caches, pools and the UI's first pages fill), or a tenth of a short run.
        return juce::jmin (10.0 / 60.0, 0.1 * (samples.empty() ? 0.0 : samples.back().hours));
    }

    /** The lowest value in each stretch of the run after the warm-up (a twelfth of it, 5 to 30
        minutes). Memory that is taken and given back (a show being saved, the screens' caches)
        swings by a few hundred MB, and a line through every sample can tilt with wherever the run
        happens to end; a leak lifts the low points too. */
    template <typename Get>
    std::vector<Point> lowPoints (Get get, double& highest) const
    {
        const double from = warmUpHours();
        const double span = samples.empty() ? 0.0 : samples.back().hours - from;
        const double stretch = juce::jlimit (5.0 / 60.0, 0.5, span / 12.0);
        std::vector<Point> lows;
        highest = 0.0;
        for (auto& s : samples)
        {
            const double y = get (s);
            if (s.hours < from || y < 0.0)
                continue;
            highest = juce::jmax (highest, y);
            const auto i = (size_t) ((s.hours - from) / stretch);
            if (i >= lows.size())
                lows.resize (i + 1, { 0.0, -1.0 });
            if (lows[i].value < 0.0 || y < lows[i].value)
                lows[i] = { from + ((double) i + 0.5) * stretch, y };
        }
        // A stretch with no samples (the message thread was held up) has no low point.
        lows.erase (std::remove_if (lows.begin(), lows.end(), [] (const Point& p) { return p.value < 0.0; }), lows.end());
        return lows;
    }

    static double slope (const Point* begin, const Point* end)
    {
        double n = 0.0, sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
        for (auto* p = begin; p != end; ++p)
        {
            n += 1.0;
            sx += p->hours;
            sy += p->value;
            sxx += p->hours * p->hours;
            sxy += p->hours * p->value;
        }
        const double d = n * sxx - sx * sx;
        return n >= 3.0 && d > 0.0 ? (n * sxy - sx * sy) / d : 0.0;
    }

    template <typename Get>
    Trend fit (Get get) const
    {
        Trend tr;
        const auto lows = lowPoints (get, tr.highest);
        if (lows.size() < 6)
            return tr;
        tr.first = lows.front().value;
        tr.last = lows.back().value;
        const auto* all = lows.data();
        tr.perHour = slope (all, all + lows.size());
        tr.latePerHour = slope (all + lows.size() / 2, all + lows.size());
        tr.valid = true;
        return tr;
    }

    juce::StringArray analyseTrends()
    {
        juce::StringArray lines;
        const double span = samples.empty() ? 0.0 : samples.back().hours - warmUpHours();
        if (span < 0.5)
        {
            lines.add ("Resources: the run was too short to judge growth (it takes 40 minutes or more).");
            return lines;
        }

        // A leak: the low points climb over the run, by more than a little, and are still climbing
        // in its second half (a step up early on, a pool filling or a thread starting, levels off).
        auto check = [&] (const char* what, const char* unit, Trend tr, double perHourLimit, double growthLimit, int decimals)
        {
            if (! tr.valid)
                return;
            auto rate = [&] (double v) { return (v >= 0.0 ? "+" : "") + soaktest::fmt (v, decimals > 0 ? decimals : 1); };
            const auto text = juce::String (what) + " " + soaktest::fmt (tr.first, decimals) + " -> " + soaktest::fmt (tr.last, decimals) + unit + " ("
                              + rate (tr.perHour) + unit + " an hour, " + rate (tr.latePerHour) + " in the second half; highest "
                              + soaktest::fmt (tr.highest, decimals) + unit + ")";
            lines.add ("  " + text);
            if (tr.perHour > perHourLimit && tr.last - tr.first > growthLimit && tr.latePerHour > 0.5 * perHourLimit)
                fault ("GROWTH", text + ": a leak?");
        };
        lines.add ("Resources after the warm-up (the low points, first -> last, and their trend):");
        check ("private memory", " MB", fit ([] (const Sample& s) { return s.process.privateMb; }), 5.0, 20.0, 1);
        check ("handles", "", fit ([] (const Sample& s) { return (double) s.process.handles; }), 20.0, 50.0, 0);
        check ("GDI objects", "", fit ([] (const Sample& s) { return (double) s.process.gdi; }), 10.0, 30.0, 0);
        check ("USER objects", "", fit ([] (const Sample& s) { return (double) s.process.user; }), 10.0, 30.0, 0);
        check ("threads", "", fit ([] (const Sample& s) { return (double) s.process.threads; }), 1.0, 3.0, 0);

        // Block times: the 99th percentile in the first third of the run against the last third.
        std::vector<double> p99;
        for (auto& s : samples)
            if (s.hours >= warmUpHours() && s.load.blocks > 0)
                p99.push_back (s.load.p99);
        if (p99.size() >= 9)
        {
            const size_t third = p99.size() / 3;
            auto mean = [] (auto from, auto to) { return std::accumulate (from, to, 0.0) / (double) std::distance (from, to); };
            const double early = mean (p99.begin(), p99.begin() + (long) third), late = mean (p99.end() - (long) third, p99.end());
            const auto text = "the slowest 1 % of blocks took " + soaktest::fmt (100.0 * early, 0) + " % of their time early on and "
                              + soaktest::fmt (100.0 * late, 0) + " % at the end (the slowest block: " + soaktest::fmt (100.0 * maxLoad, 0) + " %)";
            lines.add ("Block times: " + text);
            if (late > 1.5 * early && late - early > 0.10)
                fault ("SLOWDOWN", text);
        }
        return lines;
    }

    juce::String buildReport (const juce::String& monkeySummary, const juce::StringArray& trends) const
    {
        juce::StringArray r;
        const double ran = samples.empty() ? 0.0 : samples.back().hours;
        r.add ("SIDECAR SOAK TEST");
        r.add ("Ran " + juce::String (ran, 2) + " h of " + juce::String (plannedSeconds / 3600.0, 2) + " h on " + juce::String (engine.getChannels().size())
               + " channels, " + juce::String (callback.bufferSize.load()) + " samples at " + juce::String (juce::roundToInt (callback.sampleRate.load())) + " Hz");
        r.add ("");
        r.add ("Audio and the app (the monkey's watch): " + monkeySummary);
        r.add ("  of the dropouts, " + juce::String (dropoutsWhileLoading) + " came while the reference show loaded (a show load isn't a scene recall: it may drop out)"
               + (boardSwitches + deviceChanges > 0 ? " and " + juce::String (dropoutsWhileSwitching) + " in the 3 s after a console switch or device change (these don't fail the run)" : juce::String()));
        r.add ("");
        juce::StringArray kinds;
        for (auto& [name, n] : actions)
            kinds.add (name + " " + juce::String (n));
        r.add ("The engineer: " + juce::String (totalActions) + " adjustments (" + kinds.joinIntoString (", ") + ")");
        r.add ((saves > 0 ? juce::String (saves) + " show save(s), the longest " + soaktest::fmt (saveMsMax, 0) + " ms" : juce::String ("No show saves"))
               + (loadMsMax > 0.0 ? "; reference show loads took " + soaktest::fmt (loadMsMin, 0) + " to " + soaktest::fmt (loadMsMax, 0) + " ms" : juce::String()));
        if (options.boards)
        {
            juce::StringArray names;
            for (auto& n : boardsVisited)
                names.add (n);
            r.add ("Console switches: " + juce::String (boardSwitches) + ", the longest " + soaktest::fmt (switchMsMax, 0) + " ms; consoles run: "
                   + names.joinIntoString (", "));
        }
        if (options.recording)
            r.add ("Recordings: " + juce::String (recordings) + ", " + juce::String (ownTrackRecordings) + " of them on the recorder's own tracks ("
                   + soaktest::fmt (recordedSeconds / 60.0, 1) + " minutes, "
                   + soaktest::fmt ((double) recordedBytes / 1073741824.0, 1) + " GB written, then deleted)");
        if (options.recording && options.playback)
            r.add ("Playbacks (virtual soundcheck): " + juce::String (playbacks) + " (" + soaktest::fmt (playedSeconds / 60.0, 1) + " minutes)");
        if (options.changeDevice != nullptr)
        {
            juce::StringArray used;
            for (auto& s : deviceSettings)
                used.add (s);
            r.add ("Device changes: " + juce::String (deviceChanges) + ", the longest " + soaktest::fmt (deviceMsMax, 0) + " ms; buffers, rates and devices: "
                   + (used.isEmpty() ? juce::String ("none") : used.joinIntoString (", ")));
        }
        if (noReference)
            r.add ("Reference checks: off (no output carried the reference tones, or the reference show couldn't be saved)");
        else
            r.add ("Reference checks: " + juce::String (referenceChecks - referenceMismatches) + " of " + juce::String (referenceChecks)
                   + " matched the baseline (largest difference " + juce::String (worstReferenceDiff, 2) + " dB)");
        r.addArray (trends);
        r.add ("");
        if (faults.isEmpty())
            r.add ("FAULTS: none found by the soak checks");
        else
        {
            r.add ("FAULTS (" + juce::String (faults.size()) + "):");
            for (auto& f : faults)
                r.add ("  " + f);
        }
        r.add ("");
        r.add ("Files: monkey.log (every event, with what was happening), soak.csv (resources every " + juce::String (options.sampleSeconds) + " s)");
        return r.joinIntoString ("\n");
    }

    //==============================================================================
    void fault (const juce::String& kind, const juce::String& what)
    {
        const auto line = juce::Time::getCurrentTime().formatted ("%H:%M:%S ") + kind + ": " + what;
        faults.add (line);
        actionLog.write ("SOAK FAULT: " + kind + ": " + what);
    }

    void count (const juce::String& name)
    {
        ++actions[name];
        ++totalActions;
    }

    void writeCsv (const juce::String& line)
    {
        if (csv != nullptr)
        {
            csv->writeText (line + "\n", false, false, nullptr);
            csv->flush();
        }
    }

    MixerEngine& engine;
    Show& show;
    ui::MainComponent& main;
    CheckedCallback& callback;
    livedaw::soak::Signals& signals;
    juce::File home, refFile, saveFile;
    juce::Random rng;
    const double plannedSeconds;
    const Options options;
    std::unique_ptr<juce::FileOutputStream> csv;

    Phase phase = Phase::start;
    double startMs = 0.0, lastTick = 0.0, phaseUntil = 0.0, measureDeadline = 0.0;
    double nextReferenceAt = 0.0, nextRecallAt = 0.0, nextStoreAt = 0.0, nextSaveAt = 0.0, nextEventAt = 0.0;
    double nextSecondAt = 0.0, nextSampleAt = 0.0, nextProgressAt = 0.0, quietUntil = 0.0;

    bool referenceIsBaseline = false, noReference = false;
    int measureStep = 0, referenceChecks = 0, referenceMismatches = 0;
    double worstReferenceDiff = 0.0, loadMsMin = 1.0e10, loadMsMax = 0.0, saveMsMax = 0.0;
    juce::int64 overrunsBefore = 0, dropoutsWhileLoading = 0;

    // Console switches.
    ui::InterfaceKind startBoard = ui::InterfaceKind::Wing;
    ui::InterfaceKind soakBoard = ui::InterfaceKind::Wing; // the console the soak last set up (another running: the monkey changed it)
    std::set<juce::String> boardsVisited;
    double nextSwitchAt = 0.0, switchWindowUntil = 0.0, switchMsMax = 0.0;
    juce::int64 overrunsBeforeSwitch = 0, dropoutsWhileSwitching = 0;
    int boardSwitches = 0;

    // Recordings.
    enum class Rec
    {
        idle,
        rolling,
        finishing, // stopped: waiting for the takes
        playing    // playing them back (virtual soundcheck)
    };
    Rec recState = Rec::idle;

    // Playback.
    using PlayMode = daw::Session::PlayMode;
    struct SoundcheckChannel
    {
        int number = 0;
        bool srcAuto = false, altSelected = false;
        int altLeft = -1, altRight = -1;
    };
    std::vector<SoundcheckChannel> soundcheck;
    PlayMode playMode = PlayMode::Play;
    juce::int64 loopA = 0, loopB = 0, lastPosition = -1;
    double unheardSince = 0.0, mutedOutputsSince = 0.0; // virtual soundcheck: since when no channel hears its take / every output is silent
    bool soundcheckFaulted = false;
    float lastOutputPeak = 1.0f; // the outputs' peak over the last second
    double playStarted = 0.0, playUntil = 0.0, nextLocateAt = 0.0, lastPlayCheck = 0.0, playedSeconds = 0.0;
    int playbacks = 0;

    // Device changes.
    double nextDeviceAt = 0.0, deviceRate = options.deviceRate, deviceMsMax = 0.0;
    int deviceBuffer = options.deviceBuffer, deviceChanges = 0;
    std::set<juce::String> deviceSettings;
    AudioFileFormat recFormat = AudioFileFormat::wav (32);
    double nextRecordAt = 0.0, recordUntil = 0.0, recCheckDeadline = 0.0, recSeconds = 0.0, recordedSeconds = 0.0;
    int recordings = 0, recArmed = 0, recorderDropoutsBefore = 0;
    bool ownTracks = false;           // this recording is on the recorder's own tracks (ADD TRACK's)
    int ownTrackRecordings = 0;       // recordings on them so far (each on the next device shape)
    int deviceVirgil = 0;             // the audio device's Virgil channels now (0: an interface, the run's own)
    juce::int64 recordedBytes = 0;
    Measurement firstBaseline;
    std::array<double, kLevels> baseline {}, tolerance {};
    std::array<bool, kLevels> active {}, silent {};
    int saves = 0;

    std::vector<Ride> rides;
    std::vector<Restore> restores;
    std::vector<int> sceneIndices;
    std::map<juce::String, juce::int64> actions;
    juce::int64 totalActions = 0;

    int silentSeconds = 0;
    juce::int64 lastRunaway = 0;
    double lastRunawayReport = -1.0e12;

    std::vector<Sample> samples;
    double lastCpu = 0.0, lastCpuAt = 0.0, maxLoad = 0.0;
    juce::StringArray faults;
};

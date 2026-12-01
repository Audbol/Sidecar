#pragma once

// Sidecar's own USB audio driver (docs/ANDROID-USB-AUDIO.md), step 2: playback. Streams what a
// render function gives to an interface's playback endpoint through isochronous transfers on
// Linux's usbfs. Two things come back to refill the queue, whichever is first: a thread of its
// own, and on Android, when asked, a low-latency audio stream's callback (playing silence on the
// device's own output), which Android may run at real-time priority. The file descriptor stays the caller's: it
// must stay open until stop(). Elsewhere than on Linux and Android, start() says "not on this
// system".

#include "engine/usbaudio/UsbStream.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace livedaw::usbaudio
{
class UsbPlayer
{
public:
    /** Called on the player's thread with each transfer's frames, zeroed: fill them in. */
    using Render = std::function<void (float* interleaved, int frames, int channels)>;

    struct Status
    {
        bool running = false;
        std::string error;            // why it stopped, if it did by itself
        int interfaceNumber = -1, alt = 0, channels = 0, subslotBytes = 0, bitResolution = 0;
        uint32_t rate = 0;
        SyncType sync = SyncType::none;
        bool explicitFeedback = false;
        double feedback = 0.0;        // frames a packet the interface asks for, once it has
        double queuedMs = 0.0;        // queued on the bus ahead of what's playing
        uint64_t packets = 0, frames = 0;
        uint64_t errors = 0;          // transfers or packets the bus reported a problem with
        uint64_t gaps = 0;            // times every transfer had finished before anything came back to refill them: a click
        double longestDryMs = 0.0;    // the longest no transfer came back, after the first second (a click past the queue)
        double seconds = 0.0, measuredRate = 0.0;

        // The player's own thread
        bool prioritySet = false;
        int nice = 0;                 // its priority on Linux's scale (-20 runs first)
        uint64_t byThread = 0;        // transfers it refilled
        double threadLongestMs = 0.0; // its longest wait between two looks at the queue, after the first second
        double threadReadyMs = -1.0;  // of that wait, how long it was ready to run but had no CPU (-1: Linux didn't say)
        int threadCpu = -1;           // the CPU it came back on then

        // Android's audio callback
        bool callbackTried = false, callbackRunning = false;
        std::string callbackProblem;  // why it didn't start, or stopped
        int callbackAskedDevice = -1, callbackDevice = 0; // the output asked for (0: Android's choice) and the one it got
        bool callbackLowLatency = false;                   // whether Android gave it its low-latency path
        int callbackFrames = 0, callbackRate = 0;   // frames a call (the stream's burst), at the stream's rate
        int callbackPolicy = -1, callbackPriority = 0; // how Linux runs its thread (1: first in, first out, real time)
        uint64_t callbackCalls = 0, byCallback = 0;
        double callbackLongestMs = 0.0; // its longest time between two calls, after the first second
    };

    UsbPlayer();
    ~UsbPlayer();

    /** Chooses the playback setting for the rate (chooseStream), takes its streaming interface
        (and for class 2 the control interface) from the system's own driver, sets the rate and
        starts streaming with about queueMs queued on the bus (transfers of about 2 ms). False
        with error set when any of that fails. callbackDevice 0 or more also refills from an
        audio callback on Android, on that output (0: Android's choice); -1: the thread alone. */
    bool start (int fileDescriptor, const AudioFunction& function, uint32_t rate, Speed speed, int queueMs, Render render,
                std::string& error, int callbackDevice = -1);
    /** Stops, sets the interface idle and offers it back to the system's own driver. */
    void stop();
    bool running() const noexcept;
    Status status() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace livedaw::usbaudio

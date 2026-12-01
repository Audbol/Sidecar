#include "engine/usbaudio/UsbPlayer.h"

#include "engine/usbaudio/UsbFs.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <initializer_list>
#include <mutex>
#include <thread>
#include <vector>

#if defined(__linux__)
 #include <cerrno>
 #include <cstdio>
 #include <cstring>
 #include <fcntl.h>
 #include <linux/usbdevice_fs.h>
 #include <poll.h>
 #include <sched.h>
 #include <sys/ioctl.h>
 #include <sys/resource.h>
 #include <sys/syscall.h>
 #include <unistd.h>
#endif
#if defined(__ANDROID__)
 #include <aaudio/AAudio.h>
#endif

namespace livedaw::usbaudio
{
namespace
{
using Clock = std::chrono::steady_clock;

#if defined(__linux__)
double msBetween (Clock::time_point from, Clock::time_point to) noexcept
{
    return std::chrono::duration<double, std::milli> (to - from).count();
}

constexpr const char* kUnplugged = "the interface was unplugged";

/** About 2 ms of packets a transfer: 2 at full speed, 16 at high speed. */
int packetsPerTransfer (int pps) noexcept { return std::max (1, pps / 500); }

uint32_t le32 (const uint8_t* d) noexcept
{
    return (uint32_t) d[0] | ((uint32_t) d[1] << 8) | ((uint32_t) d[2] << 16) | ((uint32_t) d[3] << 24);
}

/** Class 1: SET_CUR on the endpoint when it has the control (otherwise it follows the stream).
    Class 2: SET_CUR on the clock sources the terminal can run on, then asks them back. */
bool setRate (const UsbFs& usb, const AudioFunction& f, const StreamChoice& c, std::string& error)
{
    const uint32_t rate = c.rate;
    uint8_t d[4] = { (uint8_t) rate, (uint8_t) (rate >> 8), (uint8_t) (rate >> 16), (uint8_t) (rate >> 24) };
    if (f.version == ClassVersion::uac1)
    {
        if (! c.alt.rateControl)
            return true;
        if (usb.control (0x22, 0x01, 0x0100, c.alt.data->address, d, 3, 1000, error) < 0)
        {
            error = "setting the rate: " + error;
            return false;
        }
        return true;
    }

    const auto sources = f.sourcesBehind (f.clockFor (c.alt.terminalLink));
    bool runs = sources.empty(); // no clock described: nothing to set
    std::string heard;
    for (const int id : sources)
    {
        const auto* clock = f.clock (id);
        if (clock == nullptr)
            continue;
        const auto index = (uint16_t) ((id << 8) | (f.controlInterface & 0xff));
        std::string e;
        if (clock->rateWritable())
            usb.control (0x21, 0x01, 0x0100, index, d, 4, 1000, e);
        uint8_t cur[4] {};
        if (! clock->rateReadable())
            runs = true; // can't tell
        else if (usb.control (0xA1, 0x01, 0x0100, index, cur, 4, 1000, e) == 4)
        {
            if (le32 (cur) == rate)
                runs = true;
            else if (heard.empty())
                heard = "the interface's clock " + std::to_string (id) + " runs at " + std::to_string (le32 (cur)) + " Hz, not "
                      + std::to_string (rate);
        }
    }
    if (! runs)
        error = heard.empty() ? "the interface's clock didn't take the rate" : heard;
    return runs;
}

struct Transfer
{
    std::vector<uint64_t> memory; // the URB with its packet descriptors after it
    std::vector<uint8_t> buffer;
    bool isFeedback = false, inFlight = false;
    int frames = 0;

    Transfer (int packets, size_t bufferBytes, bool fb)
        : memory ((sizeof (usbdevfs_urb) + (size_t) packets * sizeof (usbdevfs_iso_packet_desc) + 7) / 8, 0),
          buffer (bufferBytes, 0), isFeedback (fb)
    {
    }
    usbdevfs_urb* urb() noexcept { return reinterpret_cast<usbdevfs_urb*> (memory.data()); }
};

/** How long the calling thread has been ready to run but had no CPU (ms, Linux's scheduler
    statistics, from its schedstat file kept open); -1 when Linux doesn't keep them. */
double readyWaitingMs (int schedstat) noexcept
{
    if (schedstat < 0)
        return -1.0;
    char text[96];
    const auto n = ::pread (schedstat, text, sizeof (text) - 1, 0);
    if (n <= 0)
        return -1.0;
    text[n] = 0;
    unsigned long long running = 0, waiting = 0;
    return std::sscanf (text, "%llu %llu", &running, &waiting) == 2 ? (double) waiting / 1.0e6 : -1.0;
}
#endif
} // namespace

struct UsbPlayer::Impl
{
    mutable std::mutex lock;
    Status setup; // what was chosen, and why it stopped (under lock)
    std::atomic<bool> stopping { false }, live { false }, prioritySet { false };
    std::atomic<uint64_t> packets { 0 }, frames { 0 }, errors { 0 }, gaps { 0 }, byThread { 0 }, byCallback { 0 }, callbackCalls { 0 };
    std::atomic<double> secondsRun { 0.0 }, measuredRate { 0.0 }, feedback { 0.0 }, longestDry { 0.0 };
    std::atomic<double> threadLongest { 0.0 }, threadReady { -1.0 }, callbackLongest { 0.0 };
    std::atomic<int> nice { 0 }, threadCpu { -1 }, callbackPolicy { -1 }, callbackPriority { 0 }, callbackError { 0 };
    std::atomic<bool> callbackRunning { false };
    std::thread thread;

    // The thread's, set before it starts.
    int fd = -1;
    StreamChoice choice;
    Speed speed = Speed::unknown;
    int pps = 0;
    int transfers = 6;
    int controlClaimed = -1;
    int callbackDevice = -1; // -1: no audio callback
    Render render;

    void fail (const std::string& e)
    {
        const std::lock_guard<std::mutex> g (lock);
        if (setup.error.empty())
            setup.error = e;
    }

    void run();

#if defined(__linux__)
    // The queue, refilled by the thread and by the audio callback, one at a time (busy).
    std::atomic<bool> busy { false }, collecting { false }, ok { true }, unplugged { false };
    std::vector<Transfer> queue;
    std::vector<Transfer*> collected;
    std::vector<float> scratch;
    std::vector<int> packetFrames;
    PacketClock clock;
    int dataInFlight = 0, busPerPacket = 1;
    uint64_t framesDone = 0, framesAtFirst = 0;
    bool first = true;
    Clock::time_point firstTime, lastBack;

    bool submit (Transfer& t);
    void failed (const char* what);
    void collect (bool byTheCallback);
#endif

#if defined(__ANDROID__)
    AAudioStream* audio = nullptr;
    Clock::time_point callbackFirst, callbackLast; // the callback's own

    std::string startCallback(); // empty when it runs, else why not
    void stopCallback();
    void onCallback();
    static aaudio_data_callback_result_t audioData (AAudioStream* stream, void* user, void* data, int32_t frameCount);
    static void audioError (AAudioStream*, void* user, aaudio_result_t error);
#endif
};

UsbPlayer::UsbPlayer() : impl (std::make_unique<Impl>()) {}
UsbPlayer::~UsbPlayer() { stop(); }

bool UsbPlayer::running() const noexcept { return impl->live.load(); }

UsbPlayer::Status UsbPlayer::status() const
{
    const auto& m = *impl;
    Status s;
    {
        const std::lock_guard<std::mutex> g (m.lock);
        s = m.setup;
    }
    s.running = m.live.load();
    s.packets = m.packets.load();
    s.frames = m.frames.load();
    s.errors = m.errors.load();
    s.gaps = m.gaps.load();
    s.seconds = m.secondsRun.load();
    s.longestDryMs = m.longestDry.load();
    s.measuredRate = m.measuredRate.load();
    s.feedback = m.feedback.load();
    s.prioritySet = m.prioritySet.load();
    s.nice = m.nice.load();
    s.byThread = m.byThread.load();
    s.threadLongestMs = m.threadLongest.load();
    s.threadReadyMs = m.threadReady.load();
    s.threadCpu = m.threadCpu.load();
    s.callbackRunning = m.callbackRunning.load();
    s.callbackPolicy = m.callbackPolicy.load();
    s.callbackPriority = m.callbackPriority.load();
    s.callbackCalls = m.callbackCalls.load();
    s.byCallback = m.byCallback.load();
    s.callbackLongestMs = m.callbackLongest.load();
#if defined(__ANDROID__)
    if (const auto e = m.callbackError.load(); e != 0 && s.callbackProblem.empty())
        s.callbackProblem = std::string ("stopped: ") + AAudio_convertResultToText (e);
#endif
    return s;
}

void UsbPlayer::stop()
{
    impl->stopping = true;
    if (impl->thread.joinable())
        impl->thread.join();
    impl->stopping = false;
}

#if defined(__linux__)
bool UsbPlayer::start (int fd, const AudioFunction& f, uint32_t rate, Speed speed, int queueMs, Render render, std::string& error,
                       int callbackDevice)
{
    stop();
    auto& m = *impl;
    const auto choice = chooseStream (f, false, rate, speed);
    if (! choice.valid())
    {
        error = "no playback setting runs at " + std::to_string (rate) + " Hz";
        return false;
    }
    const auto& a = choice.alt;
    const int pps = a.data->packetsPerSecond (speed);
    if (pps <= 0)
    {
        error = "the connection's speed isn't known";
        return false;
    }

    const UsbFs usb (fd);
    int controlClaimed = -1;
    if (f.version == ClassVersion::uac2 && f.controlInterface >= 0)
    {
        if (! usb.claim (f.controlInterface, true, error))
            return false;
        controlClaimed = f.controlInterface;
    }
    if (! usb.claim (choice.interfaceNumber, true, error))
    {
        if (controlClaimed >= 0)
            usb.release (controlClaimed, true);
        return false;
    }
    if (! usb.setAlt (choice.interfaceNumber, a.alt, error) || ! setRate (usb, f, choice, error))
    {
        std::string ignored;
        usb.setAlt (choice.interfaceNumber, 0, ignored);
        usb.release (choice.interfaceNumber, true);
        if (controlClaimed >= 0)
            usb.release (controlClaimed, true);
        return false;
    }

    m.fd = fd;
    m.choice = choice;
    m.speed = speed;
    m.pps = pps;
    m.transfers = std::clamp ((int) std::lround (queueMs * pps / 1000.0 / packetsPerTransfer (pps)), 2, 64);
    m.controlClaimed = controlClaimed;
    m.callbackDevice = callbackDevice;
    m.render = std::move (render);
    for (auto* counter : { &m.packets, &m.frames, &m.errors, &m.gaps, &m.byThread, &m.byCallback, &m.callbackCalls })
        counter->store (0);
    for (auto* value : { &m.secondsRun, &m.measuredRate, &m.feedback, &m.longestDry, &m.threadLongest, &m.callbackLongest })
        value->store (0.0);
    m.threadReady = -1.0;
    m.threadCpu = -1;
    m.callbackPolicy = -1;
    m.callbackPriority = 0;
    m.callbackError = 0;
    m.callbackRunning = false;
    {
        const std::lock_guard<std::mutex> g (m.lock);
        m.setup = Status {};
        m.setup.interfaceNumber = choice.interfaceNumber;
        m.setup.alt = a.alt;
        m.setup.channels = a.channels;
        m.setup.subslotBytes = a.subslotBytes;
        m.setup.bitResolution = a.bitResolution;
        m.setup.rate = rate;
        m.setup.sync = a.data->sync();
        m.setup.explicitFeedback = a.feedback.has_value();
        m.setup.queuedMs = m.transfers * packetsPerTransfer (pps) * 1000.0 / pps;
    }
    m.live = true;
    m.thread = std::thread ([&m] { m.run(); });
    return true;
}

bool UsbPlayer::Impl::submit (Transfer& t)
{
    const auto& a = choice.alt;
    const auto& ep = *a.data;
    const int frameBytes = a.channels * a.subslotBytes;
    auto* u = t.urb();
    std::memset (u, 0, sizeof (usbdevfs_urb));
    auto* desc = u->iso_frame_desc;
    u->type = USBDEVFS_URB_TYPE_ISO;
    u->flags = USBDEVFS_URB_ISO_ASAP;
    u->usercontext = &t;
    u->buffer = t.buffer.data();
    if (t.isFeedback)
    {
        u->endpoint = a.feedback->address;
        u->number_of_packets = 1;
        u->buffer_length = (int) t.buffer.size();
        desc[0] = { (unsigned int) t.buffer.size(), 0, 0 };
    }
    else
    {
        int total = 0;
        for (auto& n : packetFrames)
            total += (n = clock.next());
        scratch.assign ((size_t) (total * a.channels), 0.0f);
        if (render != nullptr && total > 0)
            render (scratch.data(), total, a.channels);
        toUsbPcm (scratch.data(), scratch.size(), a.subslotBytes, a.bitResolution, t.buffer.data());
        u->endpoint = ep.address;
        u->number_of_packets = (int) packetFrames.size();
        u->buffer_length = total * frameBytes;
        for (size_t p = 0; p < packetFrames.size(); ++p)
            desc[p] = { (unsigned int) (packetFrames[p] * frameBytes), 0, 0 };
        t.frames = total;
    }
    if (::ioctl (fd, USBDEVFS_SUBMITURB, u) < 0)
        return false;
    t.inFlight = true;
    return true;
}

void UsbPlayer::Impl::failed (const char* what)
{
    const bool gone = errno == ENODEV;
    if (gone)
        unplugged = true;
    fail (gone ? std::string (kUnplugged) : std::string (what) + ": " + std::strerror (errno));
    ok = false;
}

/** Takes back every finished transfer before refilling any of them: if every one had finished,
    the bus ran out of packets before anything came back (a click). Whoever comes second while
    the other is at it leaves it to them. */
void UsbPlayer::Impl::collect (bool byTheCallback)
{
    if (busy.exchange (true, std::memory_order_acquire))
        return;
    collected.clear();
    const int dataBefore = dataInFlight;
    uint64_t data = 0;
    for (;;)
    {
        usbdevfs_urb* done = nullptr;
        if (::ioctl (fd, USBDEVFS_REAPURBNDELAY, &done) < 0)
        {
            if (errno != EAGAIN)
                failed ("collecting a transfer");
            break;
        }
        auto& t = *static_cast<Transfer*> (done->usercontext);
        t.inFlight = false;
        collected.push_back (&t);
        const auto* desc = done->iso_frame_desc;

        if (t.isFeedback)
        {
            if (done->status == 0 && desc[0].status == 0 && desc[0].actual_length >= 3)
                if (const double v = decodeFeedback (t.buffer.data(), desc[0].actual_length, clock.nominal(), busPerPacket); v > 0.0)
                {
                    clock.setFeedback (v);
                    feedback = v;
                }
            continue;
        }
        --dataInFlight;
        ++data;
        packets += (uint64_t) done->number_of_packets;
        if (done->status != 0)
            ++errors;
        for (int i = 0; i < done->number_of_packets; ++i)
            if (desc[i].status != 0)
                ++errors;
        framesDone += (uint64_t) t.frames;
        frames = framesDone;
    }

    if (data > 0)
    {
        const auto now = Clock::now();
        if (first)
        {
            first = false;
            firstTime = now;
            framesAtFirst = framesDone;
        }
        else
        {
            const double secs = msBetween (firstTime, now) / 1000.0;
            secondsRun = secs;
            if (secs > 0.5)
                measuredRate = (double) (framesDone - framesAtFirst) / secs;
            if (secs > 1.0)
                longestDry = std::max (longestDry.load(), msBetween (lastBack, now));
        }
        lastBack = now;
        (byTheCallback ? byCallback : byThread) += data;
    }
    if (dataBefore > 0 && dataInFlight == 0)
        ++gaps;

    for (auto* t : collected)
    {
        if (! ok || stopping)
            break;
        if (! submit (*t))
        {
            failed ("sending a transfer");
            break;
        }
        if (! t->isFeedback)
            ++dataInFlight;
    }
    busy.store (false, std::memory_order_release);
}

void UsbPlayer::Impl::run()
{
    // As high as Android lets an app's thread go (-19 is what its audio threads get).
    const auto tid = (id_t) ::syscall (SYS_gettid);
    for (const int n : { -19, -16, -10, -4 })
        if (::setpriority (PRIO_PROCESS, tid, n) == 0)
        {
            nice = n;
            prioritySet = true;
            break;
        }
    const int schedstat = ::open ("/proc/thread-self/schedstat", O_RDONLY | O_CLOEXEC);

    const auto& a = choice.alt;
    const auto& ep = *a.data;
    const int frameBytes = a.channels * a.subslotBytes;
    const int packetBytes = ep.maxPacketBytes * ep.transactionsPerInterval;
    const int perTransfer = packetsPerTransfer (pps);
    busPerPacket = std::max (1, (speed >= Speed::high ? 8000 : 1000) / pps);
    clock = PacketClock (choice.rate, pps, packetBytes / frameBytes);

    queue.clear();
    queue.reserve ((size_t) transfers + 2); // no moving: the kernel hands back their addresses
    for (int i = 0; i < transfers; ++i)
        queue.emplace_back (perTransfer, (size_t) (perTransfer * packetBytes), false);
    if (a.feedback.has_value())
        for (int i = 0; i < 2; ++i)
            queue.emplace_back (1, (size_t) (a.feedback->maxPacketBytes > 0 ? a.feedback->maxPacketBytes : 4), true);
    collected.clear();
    collected.reserve (queue.size());
    packetFrames.assign ((size_t) perTransfer, 0);
    dataInFlight = 0;
    framesDone = framesAtFirst = 0;
    first = true;
    ok = true;
    unplugged = false;

    for (auto& t : queue)
    {
        if (! submit (t))
        {
            failed ("starting the stream");
            break;
        }
        if (! t.isFeedback)
            ++dataInFlight;
    }

#if defined(__ANDROID__)
    if (ok && callbackDevice >= 0)
    {
        const auto why = startCallback();
        const std::lock_guard<std::mutex> g (lock);
        setup.callbackTried = true;
        setup.callbackProblem = why;
    }
#endif
    collecting = true;

    const auto started = Clock::now();
    auto lastLook = started;
    double readyBefore = readyWaitingMs (schedstat);
    uint64_t packetsBefore = 0;
    int quiet = 0;
    while (ok && ! stopping)
    {
        pollfd p { fd, (short) (POLLOUT | POLLWRNORM), 0 };
        const int r = ::poll (&p, 1, 100);
        if (r < 0)
        {
            if (errno != EINTR)
                failed ("waiting for the interface");
            continue;
        }
        if ((p.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0)
        {
            unplugged = true;
            fail (kUnplugged);
            break;
        }
        if (r == 0)
        {
            // The audio callback may have taken them all: only a second with no packets at all is wrong.
            if (packets.load() != packetsBefore)
                quiet = 0;
            else if (++quiet >= 10)
            {
                fail ("nothing came back from the interface for a second");
                break;
            }
            packetsBefore = packets.load();
            continue;
        }
        quiet = 0;
        packetsBefore = packets.load();

        const auto now = Clock::now();
        const double ready = readyWaitingMs (schedstat);
        if (msBetween (started, now) > 1000.0)
            if (const double wait = msBetween (lastLook, now); wait > threadLongest.load())
            {
                threadLongest = wait;
                threadReady = ready >= 0.0 && readyBefore >= 0.0 ? ready - readyBefore : -1.0;
                threadCpu = ::sched_getcpu();
            }
        lastLook = now;
        readyBefore = ready;

        const bool wasBusy = busy.load();
        collect (false);
        if (wasBusy)
            ::sched_yield(); // the callback is at it
    }
    collecting = false;

#if defined(__ANDROID__)
    stopCallback();
#endif
    while (busy.exchange (true, std::memory_order_acquire))
        std::this_thread::yield();

    // Take back what's still queued before the memory goes.
    for (auto& t : queue)
        if (t.inFlight)
            ::ioctl (fd, USBDEVFS_DISCARDURB, t.urb());
    const auto deadline = Clock::now() + std::chrono::seconds (2);
    const auto anyInFlight = [&] { return std::any_of (queue.begin(), queue.end(), [] (const Transfer& t) { return t.inFlight; }); };
    while (anyInFlight() && Clock::now() < deadline)
    {
        usbdevfs_urb* done = nullptr;
        if (::ioctl (fd, USBDEVFS_REAPURBNDELAY, &done) == 0)
        {
            static_cast<Transfer*> (done->usercontext)->inFlight = false;
            continue;
        }
        if (errno != EAGAIN)
            break;
        pollfd p { fd, (short) (POLLOUT | POLLWRNORM), 0 };
        ::poll (&p, 1, 50);
    }
    if (anyInFlight())
        new std::vector<Transfer> (std::move (queue)); // never handed back: kept, so a later reap can't write to freed memory
    queue = {};
    busy.store (false, std::memory_order_release);

    if (! unplugged)
    {
        const UsbFs usb (fd);
        std::string ignored;
        usb.setAlt (choice.interfaceNumber, 0, ignored);
        usb.release (choice.interfaceNumber, true);
        if (controlClaimed >= 0)
            usb.release (controlClaimed, true);
    }
    if (schedstat >= 0)
        ::close (schedstat);
    live = false;
}
#else
bool UsbPlayer::start (int, const AudioFunction&, uint32_t, Speed, int, Render, std::string& error, int)
{
    error = "not on this system";
    return false;
}

void UsbPlayer::Impl::run() {}
#endif

#if defined(__ANDROID__)
/** A low-latency output stream on the device's own output, playing silence: Android runs its
    callback at real-time priority, which an app can't give a thread of its own. Each call
    collects and refills the USB queue too. */
std::string UsbPlayer::Impl::startCallback()
{
    AAudioStreamBuilder* builder = nullptr;
    if (const auto r = AAudio_createStreamBuilder (&builder); r != AAUDIO_OK)
        return std::string ("Android's audio: ") + AAudio_convertResultToText (r);
    AAudioStreamBuilder_setDirection (builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setPerformanceMode (builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode (builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setFormat (builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setChannelCount (builder, 2);
    if (callbackDevice > 0)
        AAudioStreamBuilder_setDeviceId (builder, callbackDevice);
    AAudioStreamBuilder_setDataCallback (builder, audioData, this);
    AAudioStreamBuilder_setErrorCallback (builder, audioError, this);
    const auto opened = AAudioStreamBuilder_openStream (builder, &audio);
    AAudioStreamBuilder_delete (builder);
    if (opened != AAUDIO_OK)
    {
        audio = nullptr;
        return std::string ("Android's audio: ") + AAudio_convertResultToText (opened);
    }
    {
        const std::lock_guard<std::mutex> g (lock);
        setup.callbackFrames = AAudioStream_getFramesPerBurst (audio);
        setup.callbackRate = AAudioStream_getSampleRate (audio);
        setup.callbackAskedDevice = callbackDevice;
        setup.callbackDevice = AAudioStream_getDeviceId (audio);
        setup.callbackLowLatency = AAudioStream_getPerformanceMode (audio) == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY;
    }
    if (const auto r = AAudioStream_requestStart (audio); r != AAUDIO_OK)
    {
        AAudioStream_close (audio);
        audio = nullptr;
        return std::string ("Android's audio: ") + AAudio_convertResultToText (r);
    }
    callbackRunning = true;
    return {};
}

void UsbPlayer::Impl::stopCallback()
{
    if (audio == nullptr)
        return;
    AAudioStream_requestStop (audio);
    aaudio_stream_state_t state = AAUDIO_STREAM_STATE_UNKNOWN;
    AAudioStream_waitForStateChange (audio, AAUDIO_STREAM_STATE_STOPPING, &state, 500 * 1000 * 1000LL);
    AAudioStream_close (audio); // no call comes after this
    audio = nullptr;
    callbackRunning = false;
}

void UsbPlayer::Impl::onCallback()
{
    const auto now = Clock::now();
    if (++callbackCalls == 1)
    {
        callbackFirst = now;
        callbackPolicy = ::sched_getscheduler (0) & 0xff; // without "reset on fork"
        sched_param p {};
        if (::sched_getparam (0, &p) == 0)
            callbackPriority = p.sched_priority;
    }
    else if (msBetween (callbackFirst, now) > 1000.0)
        callbackLongest = std::max (callbackLongest.load(), msBetween (callbackLast, now));
    callbackLast = now;
    if (collecting && ok && ! stopping)
        collect (true);
}

aaudio_data_callback_result_t UsbPlayer::Impl::audioData (AAudioStream* stream, void* user, void* data, int32_t frameCount)
{
    std::memset (data, 0, (size_t) frameCount * (size_t) AAudioStream_getChannelCount (stream) * sizeof (float));
    static_cast<Impl*> (user)->onCallback();
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void UsbPlayer::Impl::audioError (AAudioStream*, void* user, aaudio_result_t error)
{
    auto& m = *static_cast<Impl*> (user);
    m.callbackError = (int) error;
    m.callbackRunning = false;
}
#endif
} // namespace livedaw::usbaudio

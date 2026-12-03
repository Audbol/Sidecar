#include "ui/AudioDeviceChooser.h"

#include "engine/usbaudio/UsbAndroid.h"
#include "engine/usbaudio/UsbDescriptors.h"
#include "engine/usbaudio/UsbFs.h"
#include "engine/usbaudio/UsbPlayer.h"
#include "engine/usbaudio/UsbStream.h"

#include <cmath>
#include <map>

namespace livedaw::ui
{
namespace
{
namespace usb = livedaw::usbaudio;

class UsbReport final : public juce::Component, private juce::Timer
{
public:
    explicit UsbReport (std::function<void()> onBack) : back (std::move (onBack))
    {
        text.setMultiLine (true, true);
        text.setReadOnly (true);
        text.setScrollbarsShown (true);
        text.setCaretVisible (false);
        text.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
        addAndMakeVisible (text);
        toneLine.setJustificationType (juce::Justification::topLeft);
        toneLine.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
        addAndMakeVisible (toneLine);
        for (auto* key : { &backKey, &clocksKey, &toneKey, &queueKey, &wakeKey, &copyKey })
            addAndMakeVisible (*key);
        backKey.onClick = [this] { if (back) back(); };
        clocksKey.onClick = [this] { readClocks(); };
        toneKey.onClick = [this] { toggleTone(); };
        queueKey.onClick = [this] {
            queueMs = queueMs >= 48 ? 6 : queueMs * 2;
            queueKey.setButtonText ("QUEUE " + juce::String (queueMs) + " MS");
            if (player.running())
            {
                toggleTone(); // stops
                toggleTone(); // starts again with the new queue
            }
        };
        wakeKey.onClick = [this] {
            audioWake = ! audioWake;
            wakeKey.setButtonText (audioWake ? "WAKE + AUDIO" : "WAKE THREAD");
            if (player.running())
            {
                toggleTone();
                toggleTone();
            }
        };
        copyKey.onClick = [this] { juce::SystemClipboard::copyTextToClipboard (text.getText() + "\n" + toneLine.getText()); };
    }

    ~UsbReport() override { closeAll(); }

    void resized() override
    {
        auto area = getLocalBounds();
        auto keys = area.removeFromBottom (32);
        area.removeFromBottom (6);
        toneLine.setBounds (area.removeFromBottom (88));
        area.removeFromBottom (6);
        text.setBounds (area);
        // The keys share the width there is (up to 160 px each), so none falls off a narrow page.
        const std::initializer_list<juce::TextButton*> all { &backKey, &clocksKey, &toneKey, &queueKey, &wakeKey, &copyKey };
        const int gap = 8, count = (int) all.size();
        const int width = juce::jmin (160, (keys.getWidth() - gap * (count - 1)) / count);
        for (auto* key : all)
        {
            key->setBounds (keys.removeFromLeft (width));
            keys.removeFromLeft (gap);
        }
    }

    void visibilityChanged() override
    {
        if (isVisible())
        {
            refresh();
            startTimer (500);
        }
        else
        {
            stopTimer();
            closeAll();
        }
    }

private:
    struct Device
    {
        usb::androidusb::DeviceEntry entry;
        bool asked = false;
        int fd = -1;
        std::vector<uint8_t> raw;
        usb::DeviceDescription description;
        usb::Speed speed = usb::Speed::unknown;
        std::vector<usb::ClockReading> clocks;
        std::string clockError;
    };

    void timerCallback() override
    {
        // A page change hides the chooser, not this report (JUCE tells only the component
        // hidden): no polling, permission requests or tone on another page.
        if (! isShowing())
        {
            stopTimer();
            closeAll();
            return;
        }
        refresh();
    }

    /** Step 2 of the driver: a 1 kHz tone at -20 dB through the first interface that has a
        playback setting Sidecar can use, at 48 kHz where it runs. */
    void toggleTone()
    {
        if (player.running())
        {
            player.stop();
            playerDevice.clear();
            showTone();
            return;
        }
        toneError.clear();
        const int callbackDevice = audioWake ? usb::androidusb::builtInSpeaker() : -1;
        for (auto& [name, d] : devices)
        {
            if (d.fd < 0 || d.description.configurations.empty())
                continue;
            for (const auto& f : d.description.configurations.front().functions)
            {
                const auto rate = usb::chooseRate (f, false, 48000, d.speed);
                if (rate == 0)
                    continue;
                const double step = juce::MathConstants<double>::twoPi * 1000.0 / rate;
                auto tone = [phase = 0.0, step] (float* out, int frames, int channels) mutable {
                    for (int i = 0; i < frames; ++i)
                    {
                        const auto v = (float) (0.1 * std::sin (phase));
                        phase += step;
                        if (phase >= juce::MathConstants<double>::twoPi)
                            phase -= juce::MathConstants<double>::twoPi;
                        for (int c = 0; c < channels; ++c)
                            *out++ = v;
                    }
                };
                std::string error;
                if (player.start (d.fd, f, rate, d.speed, queueMs, std::move (tone), error, callbackDevice))
                {
                    playerDevice = name;
                    showTone();
                    return;
                }
                toneError = error;
            }
        }
        if (toneError.empty())
            toneError = "no interface with a playback setting Sidecar can use";
        showTone();
    }

    void showTone()
    {
        const auto s = player.status();
        toneKey.setButtonText (s.running ? "STOP TONE" : "TEST TONE");
        clocksKey.setEnabled (! s.running);
        juce::String line;
        if (s.running || s.packets > 0 || ! s.error.empty())
        {
            const auto secs = (int) s.seconds;
            line << (s.running ? "TEST TONE" : "TEST TONE stopped") << ": 1 kHz at -20 dB on interface " << s.interfaceNumber
                 << " alt " << s.alt << ", " << s.channels << " ch, " << s.bitResolution << " bit, " << (int) s.rate << " Hz, "
                 << usb::toString (s.sync) << (s.explicitFeedback ? " with feedback" : "") << "\n"
                 << secs / 60 << ":" << juce::String (secs % 60).paddedLeft ('0', 2) << ", " << (juce::int64) s.packets
                 << " packets, measured " << juce::String (s.measuredRate, 1) << " Hz";
            if (s.measuredRate > 0.0 && s.rate > 0)
                line << " (" << juce::roundToInt ((s.measuredRate / s.rate - 1.0) * 1.0e6) << " ppm)";
            if (s.feedback > 0.0)
                line << ", feedback " << juce::String (s.feedback, 4) << " frames a packet";
            line << ", " << (juce::int64) s.errors << " errors, " << (juce::int64) s.gaps << " gaps, "
                 << juce::String (s.queuedMs, 0) << " ms queued, longest with nothing back " << juce::String (s.longestDryMs, 1)
                 << " ms";

            // Who refilled the queue, and how late each came back.
            const auto all = (double) juce::jmax ((juce::uint64) 1, (juce::uint64) (s.byThread + s.byCallback));
            const auto share = [all] (uint64_t n) { return juce::String (juce::roundToInt (100.0 * (double) n / all)) + "%"; };
            line << "\nThread: " << (s.prioritySet ? "nice " + juce::String (s.nice) : juce::String ("normal priority"))
                 << ", refilled " << share (s.byThread) << ", longest wait " << juce::String (s.threadLongestMs, 1) << " ms";
            if (s.threadReadyMs >= 0.0)
                line << " (" << juce::String (s.threadReadyMs, 1) << " ms of it ready but with no CPU, on CPU " << s.threadCpu << ")";
            line << "\nAudio callback: ";
            if (! s.callbackTried)
                line << "off (WAKE + AUDIO turns it on)";
            else if (s.callbackCalls == 0 && ! s.callbackProblem.empty())
                line << "couldn't start: " << juce::String::fromUTF8 (s.callbackProblem.c_str());
            else
            {
                const juce::String policy = s.callbackPolicy == 1   ? "real time (FIFO " + juce::String (s.callbackPriority) + ")"
                                            : s.callbackPolicy == 2 ? "real time (RR " + juce::String (s.callbackPriority) + ")"
                                            : s.callbackPolicy == 0 ? juce::String ("normal priority, not real time")
                                            : s.callbackPolicy < 0  ? juce::String ("not called yet")
                                                                    : "Linux policy " + juce::String (s.callbackPolicy);
                line << policy << ", " << (s.callbackLowLatency ? "low latency" : "not low latency") << ", output "
                     << s.callbackDevice << " (asked for "
                     << (s.callbackAskedDevice > 0 ? juce::String (s.callbackAskedDevice) + ", the speaker" : juce::String ("any"))
                     << "), " << s.callbackFrames << " frames at " << s.callbackRate << " Hz a call, refilled "
                     << share (s.byCallback) << ", longest wait " << juce::String (s.callbackLongestMs, 1) << " ms";
                if (! s.callbackProblem.empty())
                    line << ", " << juce::String::fromUTF8 (s.callbackProblem.c_str());
            }
            if (! s.error.empty())
                line << "\nStopped: " << juce::String::fromUTF8 (s.error.c_str());
        }
        else if (! toneError.empty())
            line << "TEST TONE couldn't start: " << juce::String::fromUTF8 (toneError.c_str());
        toneLine.setText (line, juce::dontSendNotification);
    }

    void refresh()
    {
        std::map<std::string, Device> found;
        for (const auto& entry : usb::androidusb::listDevices())
        {
            auto known = devices.find (entry.name);
            Device d = known != devices.end() ? std::move (known->second) : Device {};
            d.entry = entry;
            if (! entry.permitted && ! d.asked)
            {
                usb::androidusb::requestPermission (entry.name);
                d.asked = true;
            }
            if (entry.permitted && d.fd < 0)
            {
                d.fd = usb::androidusb::open (entry.name);
                if (d.fd >= 0)
                {
                    d.raw = usb::androidusb::rawDescriptors (entry.name);
                    d.description = usb::parseDescriptors (d.raw.data(), d.raw.size());
                    d.speed = usb::UsbFs (d.fd).speed();
                }
            }
            found[entry.name] = std::move (d);
        }
        for (const auto& [name, d] : devices)
            if (found.find (name) == found.end() && d.fd >= 0)
            {
                if (name == playerDevice)
                {
                    player.stop();
                    playerDevice.clear();
                }
                usb::androidusb::close (name); // unplugged
            }
        devices = std::move (found);
        if (! playerDevice.empty() && ! player.running())
            player.stop(); // it stopped by itself: what it said stays in its status
        show();
        showTone();
    }

    void readClocks()
    {
        if (player.running())
            return;
        for (auto& [name, d] : devices)
        {
            if (d.fd < 0 || d.description.configurations.empty())
                continue;
            d.clocks.clear();
            d.clockError.clear();
            for (const auto& f : d.description.configurations.front().functions)
            {
                std::string error;
                const auto readings = usb::readClocks (usb::UsbFs (d.fd), f, error);
                d.clocks.insert (d.clocks.end(), readings.begin(), readings.end());
                if (! error.empty())
                    d.clockError = error;
            }
        }
        show();
    }

    void closeAll()
    {
        player.stop();
        playerDevice.clear();
        for (const auto& [name, d] : devices)
            if (d.fd >= 0)
                usb::androidusb::close (name);
        devices.clear();
    }

    void show()
    {
        std::string s = "Sidecar's own USB audio driver is being built. For now it describes the USB audio interfaces "
                        "it finds.\nREAD CLOCKS asks class 2 interfaces for their sample rates. Android lets go of the "
                        "interface for that: its own audio uses it again once it's unplugged and plugged back in.\n"
                        "TEST TONE plays a 1 kHz tone at -20 dB through the first interface's playback, past Android's "
                        "audio: turn the volume down first. The lines above the keys count its packets, errors and "
                        "gaps (a gap is a click); Android's own audio loses the interface while it plays. QUEUE sets how "
                        "much is queued ahead (6 to 48 ms): more rides out a late thread, at the cost of latency. WAKE + AUDIO "
                        "also plays silence through the tablet's speaker while the tone plays: Android may run that "
                        "stream's callback at real-time priority, and it refills the USB queue too.\n"
                        "COPY puts this report on the clipboard, to send with an issue.\n\n";
        if (! usb::androidusb::available())
            s += "This build has no USB side (UsbAudio.java is missing from the app).\n";
        else if (devices.empty())
            s += "No USB audio interface found.\n";
        for (const auto& [name, d] : devices)
        {
            const auto who = (d.entry.maker + " " + d.entry.product).find_first_not_of (' ') == std::string::npos
                                 ? name
                                 : name + " (" + d.entry.maker + " " + d.entry.product + ")";
            if (! d.entry.permitted)
                s += who + ": waiting for Android's permission.\n\n";
            else if (d.fd < 0)
                s += who + ": couldn't be opened.\n\n";
            else
            {
                s += usb::describe (d.description, d.speed, d.entry.maker, d.entry.product, d.clocks, d.raw.data(), d.raw.size());
                if (! d.clockError.empty())
                    s += "Reading the clocks: " + d.clockError + "\n";
                s += "\n";
            }
        }
        const auto shown = juce::String::fromUTF8 (s.data(), (int) s.size());
        if (shown != text.getText())
            text.setText (shown, false);
    }

    std::function<void()> back;
    juce::TextEditor text;
    juce::TextButton backKey { "BACK" }, clocksKey { "READ CLOCKS" }, toneKey { "TEST TONE" }, queueKey { "QUEUE 12 MS" },
        wakeKey { "WAKE THREAD" }, copyKey { "COPY" };
    bool audioWake = false; // WAKE + AUDIO: an audio callback on the speaker refills the queue too
    int queueMs = 12; // on the bus ahead of what's playing: QUEUE tries 6, 12, 24 and 48 ms
    juce::Label toneLine;
    std::map<std::string, Device> devices;
    usb::UsbPlayer player; // stopped (closeAll) before the devices' descriptors close
    std::string playerDevice, toneError;
};
} // namespace

std::unique_ptr<juce::Component> makeUsbReport (std::function<void()> onBack)
{
    return std::make_unique<UsbReport> (std::move (onBack));
}

AudioDeviceChooser::AudioDeviceChooser (juce::AudioDeviceManager& deviceManager)
    : selector (deviceManager, 0, 256, 0, 256, false, false, false, false)
{
    view.setViewedComponent (&selector, false);
    view.setScrollBarsShown (true, false);
    addAndMakeVisible (view);
   #if JUCE_ANDROID
    usbKey = std::make_unique<juce::TextButton> ("USB INTERFACES");
    usbKey->onClick = [this] { showUsb (true); };
    addAndMakeVisible (*usbKey);
    usbReport = makeUsbReport ([this] { showUsb (false); });
    addChildComponent (*usbReport);
   #endif
}

AudioDeviceChooser::~AudioDeviceChooser() = default;

void AudioDeviceChooser::resized()
{
    // On Android the key gets a row above the selector: the selector takes the height of what it
    // shows, which can run past the bottom of the page.
    auto area = getLocalBounds();
    if (usbKey != nullptr)
    {
        auto row = area.removeFromTop (40);
        usbKey->setBounds (row.removeFromRight (juce::jmin (220, proportionOfWidth (0.6f))).reduced (0, 4).translated (-proportionOfWidth (0.05f), 0));
    }
    // The selector takes the view's width and sets its own height; the view scrolls the rest.
    view.setBounds (area);
    selector.setSize (juce::jmax (100, area.getWidth() - view.getScrollBarThickness()), juce::jmax (1, selector.getHeight()));
    if (usbReport != nullptr)
        usbReport->setBounds (getLocalBounds());
}

void AudioDeviceChooser::showUsb (bool shown)
{
    view.setVisible (! shown);
    if (usbKey != nullptr)
        usbKey->setVisible (! shown);
    if (usbReport != nullptr)
        usbReport->setVisible (shown);
}
} // namespace livedaw::ui

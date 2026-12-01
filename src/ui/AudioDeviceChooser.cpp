#include "ui/AudioDeviceChooser.h"

#include "engine/usbaudio/UsbAndroid.h"
#include "engine/usbaudio/UsbDescriptors.h"
#include "engine/usbaudio/UsbFs.h"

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
        for (auto* key : { &backKey, &clocksKey, &copyKey })
            addAndMakeVisible (*key);
        backKey.onClick = [this] { if (back) back(); };
        clocksKey.onClick = [this] { readClocks(); };
        copyKey.onClick = [this] { juce::SystemClipboard::copyTextToClipboard (text.getText()); };
    }

    ~UsbReport() override { closeAll(); }

    void resized() override
    {
        auto area = getLocalBounds();
        auto keys = area.removeFromBottom (32);
        area.removeFromBottom (8);
        text.setBounds (area);
        for (auto* key : { &backKey, &clocksKey, &copyKey })
        {
            key->setBounds (keys.removeFromLeft (160));
            keys.removeFromLeft (8);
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

    void timerCallback() override { refresh(); }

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
                usb::androidusb::close (name); // unplugged
        devices = std::move (found);
        show();
    }

    void readClocks()
    {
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
    juce::TextButton backKey { "BACK" }, clocksKey { "READ CLOCKS" }, copyKey { "COPY" };
    std::map<std::string, Device> devices;
};
} // namespace

std::unique_ptr<juce::Component> makeUsbReport (std::function<void()> onBack)
{
    return std::make_unique<UsbReport> (std::move (onBack));
}

AudioDeviceChooser::AudioDeviceChooser (juce::AudioDeviceManager& deviceManager)
    : selector (deviceManager, 0, 256, 0, 256, false, false, false, false)
{
    addAndMakeVisible (selector);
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
    selector.setBounds (area);
    if (usbReport != nullptr)
        usbReport->setBounds (getLocalBounds());
}

void AudioDeviceChooser::showUsb (bool shown)
{
    selector.setVisible (! shown);
    if (usbKey != nullptr)
        usbKey->setVisible (! shown);
    if (usbReport != nullptr)
        usbReport->setVisible (shown);
}
} // namespace livedaw::ui

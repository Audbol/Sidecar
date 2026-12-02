#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include <functional>
#include <memory>

namespace livedaw::ui
{
/** Every console's audio device chooser: JUCE's selector, which sizes its own height to what it
    shows, in a view that scrolls when that is more than the page has room for (the channel
    lists, the rates and block sizes below them). On Android also USB INTERFACES, the report
    of Sidecar's own USB audio driver (docs/ANDROID-USB-AUDIO.md), above the selector. */
class AudioDeviceChooser final : public juce::Component
{
public:
    explicit AudioDeviceChooser (juce::AudioDeviceManager& deviceManager);
    ~AudioDeviceChooser() override;

    void resized() override;

private:
    void showUsb (bool shown);

    juce::AudioDeviceSelectorComponent selector;
    juce::Viewport view;
    std::unique_ptr<juce::TextButton> usbKey;
    std::unique_ptr<juce::Component> usbReport;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioDeviceChooser)
};

/** The USB report itself: the interfaces found, Android's permission asked for each, and what
    their descriptors say. Everywhere but Android it finds none. */
std::unique_ptr<juce::Component> makeUsbReport (std::function<void()> onBack);
} // namespace livedaw::ui

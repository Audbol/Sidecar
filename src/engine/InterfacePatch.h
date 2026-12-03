#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace livedaw
{

/** Sidecar's INTERFACE PATCH from before the computer's audio devices had routing groups
    of their own (VIRGIL, INTERFACE): which interface input fed each of the console's input
    ports (LOCAL IN, AES50 B and C: 3 x 48) and which console output port each interface
    output played, kept in the settings per device. Nothing plays through it any more: it
    is read so that shows and scenes from then move their patches to INTERFACE through it
    (toLegacyTables, MixerEngine::setLegacyCabling). */
class InterfacePatch
{
public:
    static constexpr int kPorts = 144;       // the console's ports each way (3 groups of 48)
    static constexpr int kMaxChannels = 256; // the interface's channels each way

    InterfacePatch() { reset(); }

    /** The interface input feeding console input port `port`, or -1 (none: silence). */
    int inputFor (int port) const noexcept
    {
        return juce::isPositiveAndBelow (port, kPorts) ? inputOf[(size_t) port].load (std::memory_order_relaxed) : -1;
    }
    /** Patches interface input `input` (-1: none) to console input port `port`. */
    void setInputFor (int port, int input) noexcept;

    /** The console output port interface output `output` plays, or -1 (none: silence). */
    int outputSource (int output) const noexcept
    {
        return juce::isPositiveAndBelow (output, kMaxChannels) ? outputOf[(size_t) output].load (std::memory_order_relaxed) : -1;
    }
    /** Makes interface output `output` play console output port `port` (-1: none). */
    void setOutputSource (int output, int port) noexcept;

    /** The console input ports interface input `input` feeds, in order. */
    std::vector<int> portsFedBy (int input) const;

    /** Straight through (the default): the callback skips the patch altogether. */
    bool isStraight() const noexcept { return straight.load (std::memory_order_relaxed); }
    void reset() noexcept;

    /** The patch as the engine's legacy cabling: empty tables when straight; else, for each
        console port (ld::kNumHwSources), the interface input on it and the interface output
        that played it (-1 none: the ports past its 144 had none then). */
    void toLegacyTables (std::vector<int32_t>& inputs, std::vector<int32_t>& outputs) const;
    /** Where the settings keep a device's patch. */
    static juce::String settingsKey (const juce::String& deviceType, const juce::String& deviceName)
    {
        return "interfacePatch." + juce::File::createLegalFileName (deviceType + "." + deviceName);
    }
    /** toLegacyTables of the patch the settings keep for a device (straight when none). */
    static void legacyTablesFor (const juce::PropertySet& settings, const juce::String& deviceType, const juce::String& deviceName,
                                 std::vector<int32_t>& inputs, std::vector<int32_t>& outputs);

    /** Saved in the settings (nothing when straight). */
    std::unique_ptr<juce::XmlElement> toXml() const;
    /** Loads `xml` (an <InterfacePatch>), straight without one. */
    void fromXml (const juce::XmlElement* xml);

private:
    void updateStraight() noexcept;

    std::array<std::atomic<int>, kPorts> inputOf;
    std::array<std::atomic<int>, kMaxChannels> outputOf;
    std::atomic<bool> straight { true };
};

} // namespace livedaw

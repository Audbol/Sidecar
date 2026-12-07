#pragma once

#include "ui/AnalogSurface.h"

#include <array>
#include <memory>
#include <vector>

namespace livedaw::ui
{

/** The Q1202USB's panel: the owner's console photographed straight on, drawn from its shapes and
    colours (no maker's name, artwork or logo). Its processing is `livedaw_dsp::xenyx1202`; its routing is the profile's.
    Sidecar's own additions are the console tape under each channel and the scenes bar over the
    panel; neither is on the mixer. */
namespace xy
{
    /** The panel's look: charcoal, grey plastic knobs with coloured caps and white pointers. */
    const hw::Look& look();

    /** The panel's controls are the analog mixers' shared ones. */
    using Control = analog::Control;
    using Knob = analog::Knob;
    using Key = analog::Key;
    using Fader = analog::Fader;
    using Hotspot = analog::Hotspot;
} // namespace xy

class Xenyx1202Surface final : public AnalogSurface
{
public:
    explicit Xenyx1202Surface (UiContext&);
    ~Xenyx1202Surface() override;

    static constexpr int kDesignWidth = 1920, kDesignHeight = 1080;
    /** The panel's own space (a render's pixels); the bar over it is `kBarHeight`, in this component's pixels. */
    static constexpr int kPanelWidth = 1380, kPanelHeight = 1410;
    static constexpr int kChannels = 8;

    /** The panel's drawing. The controls are found by component ID: "CH1 GAIN", "CH3 FX", "CH5 LEVEL", "MAIN FADER", "USB TO MAIN"... */
    void paintPanel (juce::Graphics&) override;
    /** The LEDs and the meter, as `repaintLive` last read them. */
    void paintPanelLive (juce::Graphics&) override;
    juce::int64 panelArtKey() const override;

    /** The jacks that patch the mixer to the interface, by component ID (each a hotspot on the panel that
        a click opens a menu of the interface's ports on): the outputs "MAIN OUT L JACK", "MAIN OUT R JACK",
        "FX SEND JACK", "CTRL ROOM L JACK", "CTRL ROOM R JACK", "PHONES JACK" (a stereo jack: two ports),
        "2-TRACK OUT L JACK", "2-TRACK OUT R JACK"; the inputs "CH5 LINE L JACK", "CH5 LINE R JACK" ...
        "CH8 LINE R JACK" (5/6 to 11/12), "2-TRACK IN L JACK", "2-TRACK IN R JACK". */
    static juce::StringArray jackIds();
    /** The interface port a jack is plugged into (an output port, or an input as channels take it; the
        first of a 2-TRACK OUT's, the left of PHONES'), -1 for none. */
    int jackPort (const juce::String& id) const;
    /** Plugs jack `id` into port `port` (-1 pulls it out). An output takes the port from whatever fed it;
        2-TRACK OUT adds a port to the ones it is on (it and the USB send are wired in parallel: the
        recording send), or takes it off one; a stereo input's R jack pulled makes the channel mono from L
        (as the guide says, a channel with only its L jack used is mono). */
    void plugJack (const juce::String& id, int port);
    /** USB/2-TR TO MAIN MIX is down, and so the recording send (2-TRACK OUT, USB) is muted (the guide). */
    bool isRecordMuted() const;

    /** The Q1202USB's own port numbers (`livedaw_engine::ports::xenyx1202_ports`). */
    static constexpr int kMainOut = 0, kFxOut = 2, kCtrlOut = 3, kTwoTrOut = 5, kUsbOut = 7, kPhonesOut = 9;

private:
    /** What the LEDs show: each channel's CLIP and COMP, PHANTOM, and how many of each meter's steps are lit. */
    struct Lamps
    {
        std::array<bool, 4> clip {}, comp {};
        bool phantom = false;
        std::array<int, 2> lit {};
    };

    const hw::Look& panelLook() const override;
    void bindControls() override;
    AnalogRoutingSpec routingSpec() override;
    void repaintLive() override;
    Lamps readLamps() const;
    void build();
    void ensureRouting();
    /** Older consoles: MAIN OUT, CTRL ROOM and FX SEND as copies in the output patch become the strips'
        and the monitor path's own outputs; USB/2-TR TO PHONES as the monitor's source becomes DIRECT IN. */
    void upgradeRouting();
    /** The recording send's copies muted or not, as USB/2-TR TO MAIN MIX says. */
    void syncRecordMute();
    /** FX TO CTRL RM takes the 2-track away from PHONES / CTRL ROOM too: DIRECT IN's level follows it. */
    void applyMonitorKeys();
    /** The atomic a jack patches (a strip's or a monitor path's output, a strip's input); nullptr for a copy. */
    std::atomic<int32_t>* jackAtomic (const juce::String& id) const;
    /** A 2-TRACK OUT jack's side (0, 1), -1 for another jack. */
    static int recordSide (const juce::String& id) noexcept;
    /** The recording send's signal on side `side` (MAIN MIX L or R), muted or not. */
    static int recordSource (int side, bool muted) noexcept;
    void showJackMenu (const juce::String& id);
    bool isInputJack (const juce::String& id) const noexcept;
    /** Where a channel sits on the panel: its row, and whether it is the right-hand one of a stereo pair. */
    static int rowOf (int channel) noexcept;
    static bool rightOf (int channel) noexcept;

    std::array<xy::Hotspot, 4> micJacks, lineJacks;
    /** Every jack of `jackIds`, in its order. */
    std::vector<std::unique_ptr<xy::Hotspot>> patchJacks;
    bool phantom = false;
    /** USB/2-TR TO MAIN MIX as syncRecordMute last applied it (a scene may change it under the surface). */
    bool recordMuteShown = false;
    Lamps shown;
};

} // namespace livedaw::ui

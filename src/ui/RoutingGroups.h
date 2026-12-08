#pragma once

#include "engine/MixerEngine.h"
#include "engine/Recorder.h"
#include "engine/UsbRecorder.h"

#include <juce_graphics/juce_graphics.h>

#include <vector>

namespace livedaw::ui::routing
{

/** The port groups as ROUTING's group menus list them: the console's profile's
    (ld_profile_port_groups, Phase 3 step 7), by their place in its list; the
    menus' arrangement is the WING's. The WING's (firmware 3.1), the only ones
    so far, where Sidecar's own ports stand in for the hardware it doesn't have:

    - LOCAL IN / LOCAL OUT: the audio interface's inputs and outputs 1-48
      (LCL 1 ...), 24 input and 8 output tiles like the console, more when
      the interface has more. Tiles past the interface's channels read n/a
      but can still be patched (for a bigger interface).
    - AES50 B / C: interface ports 49-96 and 97-144, numbered as the WING
      remote protocol numbers them (B 1 = port 49). AES50 A is the remote's
      name for ports 1-48, which LOCAL IN already shows, so it reads n/a.
    - OSCILLATOR: OSC 1 / 2. WLIVE PLAY: the multitrack recorder's 64
      playback channels (PLAY 1 ...). USB PLAYER: the USB deck's 4 channels.
    - BUS, MAIN and MATRIX: the strips' signals (BUS 1L, BUS 1R ...), as a
      channel's source (manual 2.6; a block late) and on outputs.
    - USER SIGNAL: USR 1-24, the user signals (copies of a strip), and USR
      25-56, the user patches (copies of an external source); manual 2.6.
    - Outputs: RECORDER taps any signal for the USB recorder. Any source
      group feeds outputs as on the console (manual 5.4 OUTPUTS), with
      MONITOR's PHONES and SPEAKERS.

    The other groups (AUX IN, AES/EBU, ST CONNECT, USB AUDIO, DANTE, ...) can
    be selected and show their tiles n/a, as the console shows a missing card.

    Sidecar's own, set apart at the top of the menus: the computer's audio
    devices, VIRGIL (Virgil's network soundcard) and INTERFACE (any other audio
    device), as many tiles as the device has channels. On a console that has
    them (the WING, the Universal) the console's own ports (LOCAL IN, AES50...)
    carry nothing from the computer and show n/a. */
enum class Group
{
    LocalIn,
    AuxIn,
    AesIn,
    Oscillator,
    Aes50A,
    Aes50B,
    Aes50C,
    StConnect,
    UsbAudio,
    WlivePlay,
    Dante,
    UsbPlayer,
    Bus,
    Main,
    Matrix,
    UserSignal,
    Monitor,
    FxSend,
    LocalOut,
    AuxOut,
    AesOut,
    WliveRec,
    Recorder,
    ChDirect, // OUTPUTS source groups (Sidecar's own): channels and aux, buses PRE / POST FADER (DirectOut)
    BusDirect,
    Virgil, // the computer's audio devices (Sidecar's own; ld::kVirgilSourceBase, ld::kInterfaceSourceBase)
    Interface
};

/** Sidecar's groups of the computer's audio devices. */
constexpr bool isDeviceGroup (Group g) noexcept { return g == Group::Virgil || g == Group::Interface; }

/** The console's profile whose port groups the routing pages show (the WING's
    until the app says otherwise; MainComponent follows the console's). Message
    thread only. */
inline ld::ProfileId& shownProfile() noexcept
{
    static ld::ProfileId profile = ld::kProfileWing;
    return profile;
}

/** The profile's port groups, in its list's order (a Group is a place in it). */
inline const std::vector<ld::PortGroupC>& portGroups()
{
    static ld::ProfileId loaded = (ld::ProfileId) -1;
    static std::vector<ld::PortGroupC> groups;
    if (loaded != shownProfile())
    {
        loaded = shownProfile();
        groups.assign ((size_t) juce::jmax (0, ld::ld_profile_port_groups (loaded, nullptr, 0)), {});
        ld::ld_profile_port_groups (loaded, groups.data(), (int32_t) groups.size());
    }
    return groups;
}

/** Shows `profile`'s port groups (the console's: ld_engine_profile). */
inline void setProfile (ld::ProfileId profile) noexcept { shownProfile() = profile; }

/** Group `g` of the profile (none: no ports, no tiles). */
inline const ld::PortGroupC& portGroup (Group g)
{
    static const ld::PortGroupC none { {}, {}, 0, 0, -1, 0, 0 };
    const auto& groups = portGroups();
    return (size_t) g < groups.size() ? groups[(size_t) g] : none;
}

/** A group's menu name, the prefix of its tile labels ("LCL 3") and its number of
    tiles (the profile's: valid until the profile shown changes). */
struct GroupInfo
{
    const char* name;
    const char* prefix;
    int size;
};

inline GroupInfo info (Group g)
{
    const auto& p = portGroup (g);
    return { p.name, p.prefix, p.size };
}

/** Interface ports per group (LOCAL, AES50 B, AES50 C). */
constexpr int kBlock = 48;
/** Output index of the RECORDER group's first port: it taps a signal for the
    USB recorder (UsbRecorder::Tap) instead of patching it. */
constexpr int kRecorderPortBase = 0x20000;
constexpr bool isRecorderPort (int port) noexcept { return port >= kRecorderPortBase && port < kRecorderPortBase + UsbRecorder::kNumChannels; }

/** The tiles group `g` shows: its size, in rows of 8 up to its most when the
    interface has more ports (`numHardware`: the WING's LOCAL IN 24 and LOCAL OUT
    8 like the console, up to 48). */
inline int tileCount (Group g, int numHardware)
{
    const auto& p = portGroup (g);
    if (p.maxSize > p.size)
        return juce::jlimit (p.size, p.maxSize, (numHardware + 7) / 8 * 8);
    return p.size;
}

/** The ports behind a group that tileCount grows with: a device group's channels; the
    device's channels for a console's own groups only where they carry them (a console
    without the devices' groups); none otherwise (the console's own sizes). */
inline int hardwareCount (Group g, const MixerEngine& engine, bool outputs)
{
    if (isDeviceGroup (g))
        return engine.getDeviceGroupSize (g == Group::Virgil, ! outputs);
    if (! engine.consolePortsCarryDevice())
        return 0;
    return (outputs ? engine.getHardwareOutputNames() : engine.getHardwareInputNames()).size();
}

/** The tiles group `g` shows on this engine (tileCount with hardwareCount). */
inline int tileCountOn (Group g, const MixerEngine& engine, bool outputs)
{
    return tileCount (g, hardwareCount (g, engine, outputs));
}

/** The source (a strip's input index) of tile `index` of an input group, or
    -1 when Sidecar has no such source (an n/a tile that can't be patched):
    the group's range of the engine's numbering (a bus, main or matrix signal
    2k = strip k+1 L, 2k+1 = R; buses by slot). */
inline int sourceAt (Group g, int index)
{
    const auto& p = portGroup (g);
    return p.input != 0 && p.first >= 0 && index >= 0 && index < p.maxSize ? p.first + index : -1;
}

/** A strip signal's strip (kind and 0-based number, a bus by its slot) and side; false for other inputs. */
inline bool stripOfSource (int source, StripKind& kind, int& number, int& side)
{
    if (! MixerEngine::isStripSource (source))
        return false;
    int n = source - ld::kStripSourceBase;
    kind = StripKind::Bus;
    if (n >= ld::kExtraBusSourcesAt)
        n += 2 * kWingBuses - ld::kExtraBusSourcesAt; // buses 17 on
    else if (n >= 2 * kWingBuses)
    {
        n -= 2 * kWingBuses;
        kind = StripKind::Main;
        if (n >= 2 * kWingMains)
        {
            n -= 2 * kWingMains;
            kind = StripKind::Matrix;
        }
    }
    number = n / 2;
    side = n % 2;
    return true;
}

/** The output port of tile `index` of an output group, or -1 (n/a). */
inline int outputAt (Group g, int index)
{
    if (index < 0)
        return -1;
    if (g == Group::Recorder) // a tap for the USB recorder, not a port
        return index < UsbRecorder::kNumChannels ? kRecorderPortBase + index : -1;
    const auto& p = portGroup (g);
    return p.output != 0 && p.first >= 0 && index < p.maxSize ? p.first + index : -1;
}

/** The profile's group of interface ports (an engine index below the
    internal sources, or a computer's device channel: the WING's VIRGIL and
    INTERFACE, an X32's CARD) that holds `index`, as an input or an output;
    false if none does. */
inline bool hardwareGroupOf (int index, bool output, Group& group, int& number)
{
    const auto& groups = portGroups();
    for (size_t i = 0; i < groups.size(); ++i)
    {
        const auto& p = groups[i];
        if ((output ? p.output : p.input) == 0 || p.first < 0 || (p.first >= 0x10000 && ! MixerEngine::isDevicePort (p.first)))
            continue;
        if (index >= p.first && index < p.first + juce::jmax (p.size, p.maxSize))
        {
            group = (Group) i;
            number = index - p.first;
            return true;
        }
    }
    return false;
}

/** The input group a source belongs to. */
inline Group groupOfSource (int source)
{
    StripKind kind = StripKind::Bus;
    int n = 0, side = 0;
    if (stripOfSource (source, kind, n, side))
        return kind == StripKind::Bus ? Group::Bus : kind == StripKind::Main ? Group::Main : Group::Matrix;
    if (MixerEngine::isUsrSource (source))
        return Group::UserSignal;
    if (MixerEngine::isOscSource (source))
        return Group::Oscillator;
    if (Recorder::isPlaybackSource (source))
        return Group::WlivePlay;
    if (UsbRecorder::isPlayerSource (source))
        return Group::UsbPlayer;
    Group g = Group::LocalIn;
    int number = 0;
    if (hardwareGroupOf (source, false, g, number))
        return g;
    // A device channel no group of the console's holds.
    if (MixerEngine::isVirgilPort (source))
        return Group::Virgil;
    if (MixerEngine::isInterfacePort (source))
        return Group::Interface;
    return source < kBlock ? Group::LocalIn : source < 2 * kBlock ? Group::Aes50B : Group::Aes50C;
}

/** The number of a source within its group (0-based). */
inline int numberInGroup (int source)
{
    StripKind kind = StripKind::Bus;
    int number = 0, side = 0;
    if (stripOfSource (source, kind, number, side))
        return 2 * number + side;
    if (const int n = MixerEngine::usrChannelOf (source); n >= 0)
        return n;
    if (const int n = MixerEngine::oscChannelOf (source); n >= 0)
        return n;
    if (const int n = Recorder::playbackChannelOf (source); n >= 0)
        return n;
    if (const int n = UsbRecorder::playerChannelOf (source); n >= 0)
        return n;
    Group g = Group::LocalIn;
    if (int n = 0; hardwareGroupOf (source, false, g, n))
        return n;
    if (MixerEngine::isVirgilPort (source))
        return source - ld::kVirgilSourceBase;
    if (MixerEngine::isInterfacePort (source))
        return source - ld::kInterfaceSourceBase;
    return source % kBlock;
}

/** A source as its tile labels it: "LCL 3", "B 1", "OSC 1", "PLAY 5", "PLAYER 2",
    "USR 3", a strip's signal "BUS 12L", "MTX 2R" (empty for none). */
inline juce::String sourceLabel (int source)
{
    if (source < 0)
        return {};
    StripKind kind = StripKind::Bus;
    int number = 0, side = 0;
    if (stripOfSource (source, kind, number, side))
        return juce::String (info (groupOfSource (source)).prefix) + " " + juce::String (number + 1) + (side == 0 ? "L" : "R");
    return juce::String (info (groupOfSource (source)).prefix) + " " + juce::String (numberInGroup (source) + 1);
}

/** A stereo pair as a channel tile labels it: "LCL 1/2", "PLAY 3/4"; a strip's L and R "BUS 12". */
inline juce::String pairLabel (int left, int right)
{
    StripKind kind = StripKind::Bus;
    int number = 0, side = 0;
    if (stripOfSource (left, kind, number, side) && side == 0 && right == left + 1)
        return juce::String (info (groupOfSource (left)).prefix) + " " + juce::String (number + 1);
    return sourceLabel (left) + "/" + juce::String (numberInGroup (right) + 1);
}

/** What ROUTING > CHANNELS prints under a patched channel's icon: the port's
    label ("LCL 3"), or the pair's ("PLAY 1/2") for a stereo channel; never the
    source's name, which only its colour strip shows (manual Fig. 30, [3.1]). */
inline juce::String channelTileLabel (int left, int right, bool stereo)
{
    return stereo ? pairLabel (left, right >= 0 ? right : left + 1) : sourceLabel (left);
}

/** An output port as its tile numbers it (1-based within its group). */
inline int outputNumber (int port)
{
    if (isRecorderPort (port))
        return port - kRecorderPortBase + 1;
    Group g = Group::LocalOut;
    if (int n = 0; hardwareGroupOf (port, true, g, n))
        return n + 1;
    if (MixerEngine::isVirgilPort (port))
        return port - ld::kVirgilSourceBase + 1;
    if (MixerEngine::isInterfacePort (port))
        return port - ld::kInterfaceSourceBase + 1;
    return port % kBlock + 1;
}

/** The output group a port belongs to. */
inline Group groupOfOutput (int port)
{
    if (isRecorderPort (port))
        return Group::Recorder;
    Group g = Group::LocalOut;
    if (int n = 0; hardwareGroupOf (port, true, g, n))
        return g;
    if (MixerEngine::isVirgilPort (port))
        return Group::Virgil;
    if (MixerEngine::isInterfacePort (port))
        return Group::Interface;
    return port < kBlock ? Group::LocalOut : port < 2 * kBlock ? Group::Aes50B : Group::Aes50C;
}

/** ROUTING's lock (CHANNELS and OUTPUTS: the patch can't be changed while
    locked). As on the console it starts locked, the closed lock lit red, on
    a fresh console and again after INITIALIZE CONSOLE (the engine's
    initialize version). It is the page's own state, not part of a show. */
class PatchLock
{
public:
    explicit PatchLock (const MixerEngine& e) noexcept : engine (e), seenInitialize (e.getInitializeVersion()) {}

    bool isLocked() const noexcept { return locked; }
    /** The lock keys. True if the lock changed. */
    bool set (bool shouldLock) noexcept
    {
        const bool changed = locked != shouldLock;
        locked = shouldLock;
        return changed;
    }
    /** Locks again when the console has been initialized since the last
        call. True if the lock changed. */
    bool update() noexcept
    {
        if (engine.getInitializeVersion() == seenInitialize)
            return false;
        seenInitialize = engine.getInitializeVersion();
        return set (true);
    }

private:
    const MixerEngine& engine;
    int seenInitialize;
    bool locked = true;
};

/** The keys that change the patch (NONE, and on CHANNELS the source's M / ST /
    M/S) show only while ROUTING is unlocked, as on the console: locked, the
    default, hides them. */
inline bool showsPatchKeys (const PatchLock& lock) noexcept { return ! lock.isLocked(); }

/** A group menu: rows of four tiles (-1 a gap), the fourth column set apart,
    and the rows that get extra space above them. */
struct Menu
{
    std::vector<std::vector<int>> rows;
    std::vector<int> spacedRows;
};

/** The SOURCE GROUP menu: CHANNELS (`forChannels`, which also lists BUS, MAIN
    and MATRIX) or SOURCES; with `monitor` (OUTPUTS) MONITOR, FX SEND and the
    direct outs (CH DIRECT, BUS DIRECT: PRE or POST FADER) follow.
    The WING COMPACT and RACK (`compact`) have no local aux inputs: no AUX IN. */
inline Menu sourceMenu (bool forChannels, bool monitor = false, bool compact = false)
{
    auto id = [] (Group g) { return (int) g; };
    Menu m;
    // The computer's audio devices first, set apart (Sidecar's own), then the console's.
    m.rows = { { id (Group::Virgil), id (Group::Interface), -1, -1 },
               { id (Group::LocalIn), compact ? -1 : id (Group::AuxIn), id (Group::AesIn), id (Group::Oscillator) },
               { id (Group::Aes50A), id (Group::Aes50B), id (Group::Aes50C), id (Group::StConnect) },
               { id (Group::UsbAudio), id (Group::WlivePlay), id (Group::Dante), id (Group::UsbPlayer) } };
    if (forChannels)
        m.rows.push_back ({ id (Group::Bus), id (Group::Main), id (Group::Matrix), id (Group::UserSignal) });
    else
        m.rows.push_back ({ -1, -1, -1, id (Group::UserSignal) });
    m.spacedRows = { 1, 4 };
    if (monitor)
        m.rows.push_back ({ id (Group::Monitor), id (Group::FxSend), id (Group::ChDirect), id (Group::BusDirect) });
    return m;
}

// ROUTING's tiles, for the other screens that pick sources (MUTE GROUPS >
// SOURCE). Defined in RoutingPage.cpp.

/** A group's icon as the group menus and selectors draw it (line art). */
void drawGroupIcon (juce::Graphics&, Group, juce::Rectangle<float>, juce::Colour);

/** A group menu's tile: the group's icon over its name on a grey tile in a
    black frame, the frame gold when `selected`. */
void paintGroupTile (juce::Graphics&, juce::Rectangle<int>, Group, bool selected, bool pressed = false);

/** Tile `index` of input group `group` as ROUTING > CHANNELS draws it [WING
    80 x 68]: the source's colour strip and name, its icon, the 48 and M chips
    beside a mini meter (`peak`, linear) and its label ("LCL 3"); n/a for a
    port Sidecar or the interface doesn't have. `numbered` (ROUTING >
    SOURCES): the number and the gain instead of the label. */
void paintSourceTile (juce::Graphics&, juce::Rectangle<int>, MixerEngine&, Group, int index, float peak, bool marked, bool numbered = false);

/** The OUTPUT GROUP menu (the WING COMPACT's and RACK's without AUX OUT: they have no local aux outputs). */
inline Menu outputMenu (bool compact = false)
{
    auto id = [] (Group g) { return (int) g; };
    // The computer's audio devices first, set apart (Sidecar's own), then the console's.
    return { { { id (Group::Virgil), id (Group::Interface), -1, -1 },
               { id (Group::LocalOut), compact ? -1 : id (Group::AuxOut), id (Group::AesOut), -1 },
               { id (Group::Aes50A), id (Group::Aes50B), id (Group::Aes50C), id (Group::StConnect) },
               { id (Group::UsbAudio), id (Group::WliveRec), id (Group::Dante), id (Group::Recorder) } },
             { 1 } };
}

} // namespace livedaw::ui::routing

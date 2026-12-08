// C++ view of the Sidecar Rust engine (crate livedaw-ffi).
//
// The structs below mirror the #[repr(C)] blocks in livedaw-engine/src/params.rs
// and sends.rs field for field. The Rust side owns the memory; C++ reads and
// writes the atomics directly. std::atomic<float/bool/int> are lock-free and have
// the same size and bit layout as Rust's AtomicU32 (f32 bits) / AtomicBool /
// AtomicI32. ld::verifyLayout() compares both sides at startup.
//
// The layout follows the Behringer WING: every strip has an INPUT block, a
// FILTER, a GATE slot and a DYNAMICS slot (each holding any of the 32 dynamics
// models), an EQ (one of the EQ models), PRE and POST inserts (FX slots),
// sends to buses, the 4 mains and the 8 matrices, DCA and mute group masks.
// Model parameters are stored by index in the model's table; ld_model_* below
// describes the tables (names, ranges, units, choices) for the UI. A strip's
// chain can also hold extra blocks and user taps (ABI 28, ld_strip_chain).
//
// If you change a struct here, change it in Rust too (and bump LD_ABI_VERSION).

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace ld
{

static_assert (sizeof (std::atomic<float>) == 4 && std::atomic<float>::is_always_lock_free);
static_assert (sizeof (std::atomic<bool>) == 1 && std::atomic<bool>::is_always_lock_free);
static_assert (sizeof (std::atomic<int32_t>) == 4 && std::atomic<int32_t>::is_always_lock_free);

constexpr int kAbiVersion = 60;
/** ABI 59: a monitor SOURCE that plays hardware input `port` and `port + 1` as they come in (a
    DM2000's 2TR inputs on its CONTROL ROOM keys): kMonitorPortSourceBase + port
    (Rust: livedaw_engine::params::PORT_SOURCE_BASE). */
constexpr int32_t kMonitorPortSourceBase = 0x20000;
/** ABI 23: ld_fx_readouts gives the slot levels (in L, in R, out L, out R) then the device's readouts. */
constexpr int kFxLevels = 4;
constexpr int kFxReadouts = 48;
constexpr int kMaxBuses = 16384;
/** The WING's 4 mains, 8 matrices and 8 aux (its surface and screens). ABI 26: a
    console has any number of mains and matrices, up to kMaxMains / kMaxMatrices
    (ld_engine_counts). */
constexpr int kWingMains = 4;
constexpr int kWingMatrices = 8;
constexpr int kWingAux = 8;
constexpr int kMaxMains = 256;
constexpr int kMaxMatrices = 256;
/** ABI 25: DCAs and mute groups the engine holds; how many the console uses is
    set at run time (ld_engine_counts, ld_engine_set_num_dcas, ld_engine_set_num_mute_groups). */
constexpr int kGroupWords = 4;
constexpr int kMaxGroups = kGroupWords * 64;
constexpr int kMaxDcas = kMaxGroups;
constexpr int kMaxMuteGroups = kMaxGroups;
/** The WING's 16 DCAs and 8 mute groups (its surface, screens and remote). */
constexpr int kWingDcas = 16;
constexpr int kWingMuteGroups = 8;
/** FX slots the engine holds; ld_engine_num_fx of them are in use (the WING's 16 by default). */
constexpr int kMaxFx = 64;
/** The WING's FX slots: the default number in use and the ones the WING remote sees. */
constexpr int kWingFx = 16;
/** A dLive's RackUltra (UFX) engines: FX slots kUfxFirst .. kUfxFirst + kNumUfx - 1 (FX 17-24),
    each with a channel strip of kUfxStripParams values (model table kUfxStripTable, its one
    model; ld_ufx_strip_*) and kUfxStripMeters gain-reduction meters (pre, post dynamics). */
constexpr int kNumUfx = 8;
constexpr int kUfxFirst = 16;
constexpr int kUfxStripParams = 49;
constexpr int kUfxStripMeters = 2;
constexpr int kUfxStripTable = 5;
/** A dLive's Dyn8 engines. They are not FX slots (kMaxFx stays 64): an insert names Dyn8 n
    (from 0) as fx = kDyn8FxBase + n, and the ld_fx_* calls that read a slot take that number
    too; their settings are an FxParams each outside EngineControls (ld_fx_params). */
constexpr int kNumDyn8 = 64;
constexpr int kDyn8FxBase = kMaxFx;
constexpr int kWingChannels = 40;
constexpr int kWingBuses = 16;
constexpr int kMaxDynParams = 20;
constexpr int kMaxEqParams = 64; // ABI 56: was 32 (the dLive's NEQ-12 uses 51)
constexpr int kMaxToolParams = 2;
constexpr int kMaxFxParams = 64;
/** The WING colour (1..18) of a new channel, source and DCA: Dark Blue. */
constexpr int kDefaultColour = 1;
/** FX slot models (indices into model table 4): an empty slot, and EXT (a
    plugin, or with SOURCE OUTBOARD the console's outboard insert). */
constexpr int kFxNone = 0;
constexpr int kFxExt = 1;
/** The EXT device's parameters (FxParams::values): the WING's /fx/N/EXT parameters, then SOURCE. */
namespace ext
{
    constexpr int kGroup = 0;   // RETURN group: OFF, LCL, AUX, A, B, C, SC, USB, CRD, MOD, PLAY, AES
    constexpr int kInput = 1;   // RETURN's first input, 1-64
    constexpr int kMode = 2;    // FX MODE: MONO, STEREO, MID/SIDE
    constexpr int kLatency = 3; // LATENCY, samples (beyond one block and the interface's latency)
    constexpr int kTrim = 4;    // TRIM, dB (the send level)
    constexpr int kSource = 5;  // SOURCE: 0 PLUGIN, 1 OUTBOARD
} // namespace ext
/** The recorder's mono playback channels: input index kPlaybackSourceBase + n
    (in inputLeft/Right, altInputLeft/Right, record ports) is playback channel n. */
constexpr int kNumPlaybackChannels = 64;
constexpr int32_t kPlaybackSourceBase = 0x10000;
constexpr int kMaxRecordTracks = 64;
/** The USB recorder / player: USB PLAYER n is input kUsbPlayerSourceBase + n
    (n < kUsbChannels); the RECORDER output group has kUsbChannels ports. */
constexpr int kUsbChannels = 4;
constexpr int32_t kUsbPlayerSourceBase = 0x20000;
/** The oscillators (the OSC source group): OSC n is input kOscSourceBase + n
    (n < kNumOscillators); ld_engine_oscillators holds their settings. */
constexpr int kNumOscillators = 2;
constexpr int32_t kOscSourceBase = 0x30000;
/** ABI 19, the strip sources (manual 2.6): a bus, main or matrix as a
    channel's source, input kStripSourceBase + n: the WING's $BUS (n 0-31, a
    bus slot * 2 + side), $MAIN (32-39) and $MTX (40-55) signals
    (ld_strip_source_input). A channel hears them one block late. ABI 55:
    buses 17-64 (n from kExtraBusSourcesAt: a dLive's mixes). */
constexpr int32_t kStripSourceBase = 0x40000;
constexpr int kExtraBusSourcesAt = 2 * (kWingBuses + kWingMains + kWingMatrices);
constexpr int kMaxSourceBuses = 64;
constexpr int kNumStripSources = kExtraBusSourcesAt + 2 * (kMaxSourceBuses - kWingBuses);
/** ABI 19, the USER SIGNAL group (USR): USR n is input kUsrSourceBase + n - 1;
    USR 1-24 user signals (ld_engine_user_signals), USR 25-56 user patches
    (ld_engine_user_patches). */
constexpr int32_t kUsrSourceBase = 0x50000;
constexpr int kNumUserSignals = 24;
constexpr int kNumUserPatches = 32;
constexpr int kNumUsrSources = kNumUserSignals + kNumUserPatches;
/** The FX returns (Phase 4 step 9c, an X32's FX 1-4 on its FX return
    channels): FX slot n's stereo output as a send effect is input
    kFxReturnSourceBase + 2n (L) and + 2n + 1 (R), n < kNumSendFx.
    24 since a dLive's RackUltra engines (FX 17-24) have returns too; it was 16. */
constexpr int32_t kFxReturnSourceBase = 0x60000;
constexpr int kNumSendFx = 24;
/** ABI 60, the computer's audio devices, apart from every console's ports: VIRGIL n
    (Virgil's network soundcard) is source and output port kVirgilSourceBase + n - 1,
    INTERFACE n (any other audio device, or the second of "Virgil + another device")
    kInterfaceSourceBase + n - 1. A console whose routing offers them (the WING's
    profile, the Universal) has nothing on its own ports. */
constexpr int32_t kDeviceSourceBase = 0x70000;
constexpr int kNumVirgilPorts = 512, kNumInterfacePorts = 256, kNumDevicePorts = kNumVirgilPorts + kNumInterfacePorts;
constexpr int32_t kVirgilSourceBase = kDeviceSourceBase;
constexpr int32_t kInterfaceSourceBase = kDeviceSourceBase + kNumVirgilPorts;
/** DYNAMICS KEY SOURCE of aux, buses, mains and matrices (DynSlotParams::scSource):
    kKeyStripBase * kind (StripKindId) + index; they take one of kNumOutputKeyTaps taps. */
constexpr int32_t kKeyStripBase = 0x10000;
constexpr int kNumOutputKeyTaps = 6;
/** RECORDER tap codes (ld_usb_rec_tap): -1 off, 0.. an input index (a source),
    kUsbTapStripBase + kind * 0x100000 + (number - 1) * 2 + channel a strip. */
constexpr int32_t kUsbTapStripBase = 0x01000000;
/** Direct outs (ROUTING > OUTPUTS CH / BUS DIRECT, RECORDER ports): kDirectSourceBase +
    ((kind * 0x10000 + number - 1) * 2 + side) * 2 + (POST FADER ? 1 : 0), for input channels, aux
    and buses (Rust: routing::DirectSource). As an output's source or a RECORDER tap. */
constexpr int32_t kDirectSourceBase = 0x03000000;
/** ABI 59: direct outs at one of the strip's tap points (0-15; a DM2000's PRE EQ ones take tap 2):
    kDirectSourceBase + kDirectTapOffset + ((kind * 0x10000 + number - 1) * 2 + side) * 16 + tap
    (Rust: routing::DirectTap). The engine plans the tap while an output or RECORDER port has it. */
constexpr int32_t kDirectTapOffset = 0x00800000;
constexpr int kSamplesPerPeak = 256;
/** The longest plugin delay compensation (samples); paths needing more stay late by the rest. */
constexpr int kMaxPdc = 8192;
/** TAP EQ bands (low shelf, peak, high shelf). */
constexpr int kTapEqBands = 3;
/** RTA bands: one per semitone, E0 (20.6 Hz) .. D#10 (19.9 kHz), see ld_rta_band_hz. */
constexpr int kRtaBands = 120;
/** ld_wing_sync_surface flags: a client changed the show's layers / custom controls. */
constexpr uint32_t kWingSurfaceLayers = 1;
constexpr uint32_t kWingSurfaceControls = 2;
/** ABI 28, a strip's chain: up to kMaxExtraBlocks extra blocks, and user taps with
    the ids kFirstUserTap .. kFirstUserTap + kMaxUserTaps - 1 (the WING's taps are 0-9). */
constexpr int kMaxExtraBlocks = 32;
/** The plugin bridge's slot number of a plugin block (and FxSlots'): kPluginBlockSlotBase + its host id. */
constexpr int kPluginBlockSlotBase = 1 << 20;
constexpr int kFirstUserTap = 16;
constexpr int kMaxUserTaps = 32;

/** ABI 28: what a step of a strip's chain runs (ChainStepC::kind): a node of the
    strip's template, or an extra block. */
enum StepKind : int32_t
{
    kStepInput = 0,
    kStepDelay = 1,
    kStepFilter = 2,
    kStepGate = 3,
    kStepEq = 4,
    kStepDynamics = 5,
    kStepPreInsert = 6,  // INS 1
    kStepPostInsert = 7, // INS 2
    kStepSlot = 8,       // a process order slot that runs no block
    kStepPfl = 9,
    kStepFader = 10,
    kStepPost = 11,
    kStepTapShaper = 12, // TAP EQ and TAP WIDTH
    kStepTap = 13,       // a tap point (arg: its id)
    kStepRta = 14,       // an RTA point (arg: its index)
    kStepBlock = 15,     // an extra block (arg: its kind, uid: its id)
    kStepAttenuator = 16 // ABI 57: an attenuator after the gate (a DM2000's)
};

/** ABI 28: the kinds of extra block (ld_engine_insert_block, BlockC::kind). */
enum ChainBlockKind : int32_t
{
    kBlockFilter = 0,   // FilterParams
    kBlockEq = 1,       // EqBlockParams (a new one is off)
    kBlockDynamics = 2, // DynSlotParams (a new one is off: COMP)
    kBlockInsert = 3,   // InsertParams
    kBlockDelay = 4,    // DelayBlockParams
    kBlockPlugin = 5    // a hosted plugin: params point at its std::atomic<bool> "on" (else opaque: ld_plugin_block_*)
};

/// ABI 30: the console a configuration emulates (ld_engine_profile).
enum ProfileId : int32_t
{
    kProfileUniversal = 0, // no console's limits: the Universal Mixer's own
    kProfileWing = 1,
    kProfileX32 = 2,
    kProfileProMix01 = 3, // ABI 43, Phase 5
    kProfileYamaha02R = 4, // ABI 45, Phase 6: its processing, effects and MIDI follow
    kProfileSq5 = 5, // ABI 53: the Allen & Heath SQ-5; its effects, MIDI and surface follow
    kProfileYamaha01V = 6, // ABI 54: the original 01V; its surface and MIDI follow
    kProfileDLive = 7, // ABI 55: the Allen & Heath dLive (its FoH template); its effects, MIDI and surface follow
    kProfileDm2000 = 8, // ABI 57: the Yamaha DM2000 (Version 2); its surface and MIDI follow
    kProfileMidasPro2 = 9, // the Midas PRO2: its processing and profile; its surface follows
    kProfileXenyx1202 = 10, // the XENYX Q1202USB: its blocks, routing and surface
    kProfilePluginHost = 11 // the plug-in host: input, plug-in chain, output; 16, 32 or 64 channels
};

enum StripKindId : int32_t
{
    kChannel = 0,
    kAux = 1,
    kBus = 2,
    kMain = 3,
    kMatrix = 4
};

/// Fader reference kinds beyond the strip kinds (0..4): DCAs, FX parameters,
/// MIDI CCs and blank layer slots.
constexpr int32_t kFaderDca = 5;
constexpr int32_t kFaderFxParam = 6;
constexpr int32_t kFaderMidiCc = 7;
constexpr int32_t kFaderEmpty = 8; // a blank layer slot (ABI 14)
constexpr int32_t kFaderSelSend = 9; // the selected channel's send to toKind / toId (ABI 20)
constexpr int32_t kFaderBusCustom = 1; // FaderRefC.flags: a send fader with its destination's customization (ABI 20)

/// Tap points (index into list 1). WING names: INPUT, FILTER, TAP 3-5, PRE FDR,
/// POST FDR, POST PROC. Only input channels choose theirs; aux, buses, mains and
/// matrices always tap at kTapPfl (after INS 1, pre-fader).
enum TapPoint : int32_t
{
    kTapIn = 0,
    kTapFilter = 1,
    kTapPfl = 5,
    kTapAfl = 6,
    kTapPost = 7
};

/// MAIN LINK (EngineControls::mainLink, list 12): Main 1's fader also moves Mains 2..N.
enum MainLinkMode : int32_t
{
    kMainLinkOff = 0,
    kMainLink2 = 1,   // 1>2
    kMainLink2_3 = 2, // 1>2-3
    kMainLink2_4 = 3  // 1>2-4
};

/** ABI 25: a set of groups (DCAs or mute groups), 0-based: bit n of word w is
    group 64w + n. livedaw_engine::GroupSet. */
struct GroupBits
{
    uint64_t words[kGroupWords] {};

    /** Groups 0..63 from a mask (bit n = group n). */
    static constexpr GroupBits mask (uint64_t low) noexcept { GroupBits b; b.words[0] = low; return b; }
    /** Groups 0..n-1. */
    static constexpr GroupBits first (int n) noexcept
    {
        GroupBits b;
        for (int w = 0; w < kGroupWords; ++w)
        {
            const int bits = n - w * 64;
            b.words[w] = bits >= 64 ? ~uint64_t (0) : bits <= 0 ? 0 : (uint64_t (1) << bits) - 1;
        }
        return b;
    }
    static constexpr GroupBits all() noexcept { return first (kMaxGroups); }
    static constexpr GroupBits single (int i) noexcept { GroupBits b; b.set (i, true); return b; }

    constexpr bool contains (int i) const noexcept { return i >= 0 && i < kMaxGroups && ((words[i / 64] >> (i % 64)) & 1u) != 0; }
    constexpr void set (int i, bool on) noexcept
    {
        if (i < 0 || i >= kMaxGroups)
            return;
        const uint64_t bit = uint64_t (1) << (i % 64);
        words[i / 64] = on ? (words[i / 64] | bit) : (words[i / 64] & ~bit);
    }
    constexpr bool any() const noexcept { return (words[0] | words[1] | words[2] | words[3]) != 0; }
    /** Groups 0..63 as a mask (the WING's groups fit). */
    constexpr uint64_t low() const noexcept { return words[0]; }
    int count() const noexcept
    {
        int n = 0;
        for (auto w : words)
            for (; w != 0; w &= w - 1)
                ++n;
        return n;
    }

    constexpr GroupBits operator& (const GroupBits& o) const noexcept { GroupBits b; for (int w = 0; w < kGroupWords; ++w) b.words[w] = words[w] & o.words[w]; return b; }
    constexpr GroupBits operator| (const GroupBits& o) const noexcept { GroupBits b; for (int w = 0; w < kGroupWords; ++w) b.words[w] = words[w] | o.words[w]; return b; }
    constexpr GroupBits operator~() const noexcept { GroupBits b; for (int w = 0; w < kGroupWords; ++w) b.words[w] = ~words[w]; return b; }
    constexpr GroupBits& operator&= (const GroupBits& o) noexcept { return *this = *this & o; }
    constexpr GroupBits& operator|= (const GroupBits& o) noexcept { return *this = *this | o; }
    constexpr bool operator== (const GroupBits& o) const noexcept
    {
        for (int w = 0; w < kGroupWords; ++w)
            if (words[w] != o.words[w])
                return false;
        return true;
    }
    constexpr bool operator!= (const GroupBits& o) const noexcept { return ! (*this == o); }
};

/** ABI 25: a GroupBits shared with the audio thread (livedaw_engine::AtomicGroupSet). */
struct GroupMask
{
    std::atomic<uint64_t> words[kGroupWords];

    GroupBits load() const noexcept
    {
        GroupBits b;
        for (int w = 0; w < kGroupWords; ++w)
            b.words[w] = words[w].load (std::memory_order_relaxed);
        return b;
    }
    void store (const GroupBits& b) noexcept
    {
        for (int w = 0; w < kGroupWords; ++w)
            words[w].store (b.words[w], std::memory_order_relaxed);
    }
    bool contains (int i) const noexcept
    {
        return i >= 0 && i < kMaxGroups && ((words[i / 64].load (std::memory_order_relaxed) >> (i % 64)) & 1u) != 0;
    }
    /** Adds or removes one group (atomically for that group). */
    void set (int i, bool on) noexcept
    {
        if (i < 0 || i >= kMaxGroups)
            return;
        const uint64_t bit = uint64_t (1) << (i % 64);
        if (on)
            words[i / 64].fetch_or (bit, std::memory_order_relaxed);
        else
            words[i / 64].fetch_and (~bit, std::memory_order_relaxed);
    }
    void toggle (int i) noexcept { set (i, ! contains (i)); }
    bool any() const noexcept { return load().any(); }
    void clear() noexcept { store ({}); }
};

static_assert (sizeof (std::atomic<uint64_t>) == 8 && std::atomic<uint64_t>::is_always_lock_free);

struct InputParams
{
    std::atomic<float> trimDb, balanceDb;
    std::atomic<bool> invert, delayOn, bypass; // bypass: the plug-in host's whole channel
    std::atomic<int32_t> delayMode; // list 5: M, FT, MS, SMP
    std::atomic<float> delay;
    // ABI 59: the delay's MIX (-100 .. 100 %, 100 the delayed signal alone) and FB.GAIN
    // (-99 .. 99 %, 0 none): a DM2000 Input Channel's (V2 Owner's Manual p.142).
    std::atomic<float> delayMix, delayFb;
};

/** ABI 56: a mix's Ext In and Mix Source (ld_strip_mix_input). extSource: an input
    number, -1 none. mixSource: 0 Post Preamp, 1 Post Insert A, 2 Post PEQ, 3 Post Delay. */
struct MixInputParams
{
    std::atomic<int32_t> extSource;
    std::atomic<float> extTrimDb;
    std::atomic<bool> extInvert;
    std::atomic<int32_t> mixSource;
};

/** A strip's dLive settings (ld_strip_dlive; ignored on other consoles).
    stereoImage: 0 L/R, 1 R/L, 2 L-Pol/R, 3 R-Pol/L, 4 Mono, 5 L/L, 6 R/R, 7 M/S.
    imageWidth: 0-100 %. followMainPan, followInvert: stereo mixes, through
    ld_engine_set_follow_main_pan. divergence: 0 (C alone) to 100 (LR alone) %.
    panMode, surroundRear, lfeDb, nonLfeDb: a channel in 5.1 (panMode 0 LR, 1 LCR, 2 LCR+;
    surroundRear 0 front to 100 rear %). directDb: the Direct Out's level. abcdOn, abcdActive:
    through ld_engine_abcd_enable and _select; abcdLeft/Right: the patches of A to D, -1 none.
    groupSource: Group to Group, 0 Post Comp, 1 Post Delay. */
struct DLiveStripParams
{
    std::atomic<int32_t> stereoImage;
    std::atomic<float> imageWidth;
    std::atomic<bool> followMainPan, followInvert;
    std::atomic<float> divergence;
    std::atomic<int32_t> panMode;
    std::atomic<float> surroundRear, lfeDb, nonLfeDb, directDb;
    std::atomic<bool> abcdOn;
    std::atomic<int32_t> abcdActive;
    std::atomic<int32_t> abcdLeft[4], abcdRight[4];
    std::atomic<int32_t> groupSource;
};

/** A strip's PRO2 settings (ld_strip_pro2; ignored on other consoles). mixMode: an aux send's,
    0 mix, 1 group, 2 mix minus (through ld_engine_pro2_set_mix_mode). linked: an aux send or
    matrix paired with its neighbour, odd with even, set on both (ld_engine_pro2_set_linked).
    sis, sisImage: an input channel's SIS and its image, 0 stereo to 100 LCR %. directMode: the
    direct output's tap-off point, 0 post fade and mute, 1 pre mute pre processing, 2 pre mute
    post processing; directDb (-oo to +10), directMute. mcaDb: a mix's MCA levels, one per VCA.
    safes: the channel safes but AUTO (that is recallSafe), kPro2Safe* bits: what a scene recall
    leaves as it is; not part of a scene, saved with the show. flags: the input switches,
    kPro2Flag* bits: the 30 Hz filter (input channels and aux returns), the input zone (aux
    returns, matrices' and masters' direct inputs: set, the System Input Zone). */
struct Pro2StripParams
{
    std::atomic<int32_t> mixMode;
    std::atomic<bool> linked, sis, directMute;
    std::atomic<uint8_t> flags;
    std::atomic<int32_t> directMode;
    std::atomic<float> directDb, sisImage;
    std::atomic<float> mcaDb[8];
    std::atomic<int32_t> safes;
    std::atomic<int32_t> directSolo; // input channels: kPro2DirectSolo* bits (ld_engine_pro2_press_direct_solo)
};
static_assert (sizeof (Pro2StripParams) == 60 && offsetof (Pro2StripParams, flags) == 7 && offsetof (Pro2StripParams, directMode) == 8 && offsetof (Pro2StripParams, safes) == 52
               && offsetof (Pro2StripParams, directSolo) == 56);
constexpr int32_t kPro2DirectSoloOn = 1, kPro2DirectSoloB = 2;
constexpr int32_t kPro2SafeEq = 1, kPro2SafeDyn = 2, kPro2SafeMic = 4, kPro2SafeMute = 8, kPro2SafeFader = 16;
constexpr uint8_t kPro2FlagHp30 = 1, kPro2FlagInputZone = 2;
/** A PRO2's monitors, solo system, headphones and signal generator (ld_engine_pro2_monitor;
    livedaw_engine::pro2::Pro2MonitorParams). Index 0 is monitor and solo bus A, the engine's first
    monitor path (monitorLevelDb, monitorDimDb, monitorOutput*, monitorPeak and MonitorControls::paths[0]
    for its delay), 1 is B, the second (phones, paths[1]). A strip's B switch is StripParams::monitorBus 1.
    source: kPro2Source* bits (ST, MONO and EXT one at a time: ld_engine_pro2_press_source); output:
    kPro2Output* bits; solo: kPro2Solo* bits (in normal mode B follows A's); soloMode: kPro2Solo{Normal,
    Broadcast}. pflDb, aflDb, talkbackDb, phonesDb, genLevelDb: off (-144) to +10 dB, genLevelDb over
    0 dBu (-21 dBFS). Ports and patches -1: none. phonesPeak: a meter. Not part of a scene; show files
    keep it but sip and the OSC bits. */
struct Pro2MonitorParams
{
    std::atomic<int32_t> source[2], output[2], solo[2];
    std::atomic<int32_t> soloMode;
    std::atomic<float> pflDb, aflDb, talkbackDb, phonesDb;
    std::atomic<int32_t> phonesOut[2], talkOut;
    std::atomic<int32_t> talkbackIn, extIn[2], pflIn, aflIn[2];
    std::atomic<int32_t> generator;
    std::atomic<float> genFreqHz, genLevelDb;
    std::atomic<float> phonesPeak[2];
    std::atomic<bool> sip;
};
static_assert (sizeof (Pro2MonitorParams) == 104 && offsetof (Pro2MonitorParams, soloMode) == 24 && offsetof (Pro2MonitorParams, phonesOut) == 44
               && offsetof (Pro2MonitorParams, generator) == 80 && offsetof (Pro2MonitorParams, sip) == 100);
constexpr int32_t kPro2SourceSt = 1, kPro2SourceMono = 2, kPro2SourceExt = 4, kPro2SourceTalk = 8;
constexpr int32_t kPro2OutputMon = 1, kPro2OutputPhs = 2, kPro2OutputLft = 4, kPro2OutputRgt = 8, kPro2OutputDim = 16, kPro2OutputMuteL = 32,
                  kPro2OutputMuteR = 64;
constexpr int32_t kPro2SoloPfl = 1, kPro2SoloAdd = 2, kPro2SoloNormal = 0, kPro2SoloBroadcast = 1;
constexpr int32_t kPro2Gen1k = 1, kPro2GenPink = 2, kPro2GenOscInt = 4, kPro2GenOscExt = 8;
/** The talk osc/routing group switches (ld_engine_pro2_talk_group). */
constexpr int32_t kPro2TalkAll = 0, kPro2TalkInp = 1, kPro2TalkAux = 2, kPro2TalkMtx = 3;
/** A PRO2's scope sections (livedaw_session::pro2_scope::part): the safes' five, then Routing, Busses and All. */
constexpr int32_t kPro2PartEq = 1, kPro2PartDyn = 2, kPro2PartMic = 4, kPro2PartMute = 8, kPro2PartFader = 16, kPro2PartRouting = 32,
                  kPro2PartBusses = 64, kPro2PartAll = 128;
/** The Store Scene window's options (livedaw_session::pro2_scenes::store). */
constexpr int32_t kPro2StoreInsertBefore = 0, kPro2StoreToEmpty = 1, kPro2StoreToNext = 2, kPro2StoreOverwrite = 3;
/** A PRO2's copy and paste areas (livedaw_session::pro2_copy::area). */
constexpr int32_t kPro2AreaConfig = 1, kPro2AreaComp = 2, kPro2AreaGate = 4, kPro2AreaEq = 8, kPro2AreaSends = 16, kPro2AreaMaster = 32,
                  kPro2AreaAll = 63;
/** A PRO2's events (livedaw_session::pro2_events): kinds, when an outgoing one goes, what one does,
    an incoming MIDI message's type and what a crossfade takes. */
constexpr int32_t kPro2EventMidi = 0, kPro2EventGpio = 1, kPro2EventInternal = 2, kPro2EventXfade = 3;
constexpr int32_t kPro2WhenEntry = 0, kPro2WhenExit = 1, kPro2WhenRecall = 2, kPro2WhenEntryRecall = 3, kPro2WhenEntryExit = 4,
                  kPro2WhenEntryExitRecall = 5;
constexpr int32_t kPro2DoMidiTx = 0, kPro2DoGpioTx = 1, kPro2DoLast = 2, kPro2DoNext = 3, kPro2DoNow = 4, kPro2DoJump = 5, kPro2DoNotes = 6,
                  kPro2DoXfade = 7;
constexpr int32_t kPro2MsgNoteOff = 0, kPro2MsgNoteOn = 1, kPro2MsgAftertouch = 2, kPro2MsgPressure = 3, kPro2MsgControl = 4,
                  kPro2MsgProgram = 5, kPro2MsgPitch = 6;
constexpr int32_t kPro2XfadeFader = 0, kPro2XfadeMute = 1, kPro2XfadePan = 2;
/** An event's MIDI message: io (IO box 1-18; 0 any, coming in), channel (1-16; 0 any, coming in), msg
    kPro2Msg*, its data bytes and, coming in, whether each must match. */
struct LdPro2Midi
{
    int32_t io, channel, msg, data1, data2, enable1, enable2;
};
static_assert (sizeof (LdPro2Midi) == 28);
/** An event's settings but its name and notes (ld_show_pro2_event): disabled (missed out in a
    rehearsal), incoming, when (kPro2When*, outgoing), offsetMs, action (kPro2Do*), the incoming
    trigger, the outgoing midi, gpio (IO box 1-18, closure 1-8, high), jump (scene number in
    hundredths), and a crossfade's group, parameter (kPro2Xfade*), fade down and up ms and their
    % of travel and % of time (50 / 50: one rate). */
struct LdPro2Event
{
    int32_t disabled, incoming, when, offsetMs, action;
    LdPro2Midi trigger, midi;
    int32_t gpioIo, gpioClosure, gpioHigh, jump;
    int32_t xfGroup, xfParam, xfDownMs, xfUpMs, xfDownTravel, xfDownTime, xfUpTravel, xfUpTime;
};
static_assert (sizeof (LdPro2Event) == 124 && offsetof (LdPro2Event, trigger) == 20 && offsetof (LdPro2Event, gpioIo) == 76);
/** The crossfade under way the Automation screen's graph shows: elapsed 0-1, % of travel and of time as
    fractions, its time and whether it is a fade up. */
struct LdPro2Progress
{
    float elapsed, travel, time, ms;
    int32_t up;
};
static_assert (sizeof (LdPro2Progress) == 20);
/** The Show Editor's sections (ld_show_pro2_editor_paste). Config: an input's trim, phase, delay,
    processing order, direct output and 30 Hz filter, an output's bus trim, delay and direct input. Fader:
    the name and colour, mute, ST and MON, SIS, pan and level. Recall Scope: the Recall Scope screen's
    selection into the scene's own. Routing: the INS switches and the input sources (main and ALT); an
    effects unit's input patch. */
constexpr int32_t kPro2EditConfig = 1, kPro2EditDyn = 2, kPro2EditGate = 4, kPro2EditEq = 8, kPro2EditAuxSends = 16,
                  kPro2EditMtxSends = 32, kPro2EditFader = 64, kPro2EditRecallScope = 128, kPro2EditRouting = 256,
                  kPro2EditAll = 511;
/** A Show Editor source: kind 0 a strip, 1 an output's GEQ, 2 an effects unit, 3 a VCA; strip for 0 and
    1 (stripKind, stripId), index (0-based) for 2 and 3. */
struct LdPro2Source
{
    int32_t kind;
    int32_t stripKind, stripId; // a StripRefC
    int32_t index;
};
static_assert (sizeof (LdPro2Source) == 16);
/** A PRO2 user library (presets): ld_pro2_library_*. Its presets' kinds: a channel's detail areas (kPro2Area*),
    an output's GEQ, an effects unit, a scope screen's selection. */
struct LdPro2Library;
constexpr int32_t kPro2PresetChannel = 0, kPro2PresetGeq = 1, kPro2PresetEffect = 2, kPro2PresetScope = 3;

/** ABI 56: a dLive channel's Automatic Mic Mixer (ld_strip_amm). The settings are ignored on
    any other strip. gainDb and open are read-back, written by the audio thread each block. */
struct AmmStripParams
{
    std::atomic<int32_t> amm;   // the AMM it's in, from 0; -1 none. Past ld_engine_amm's count: none
    std::atomic<bool> on;       // off: out of its AMM, passes at 0 dB and doesn't count
    std::atomic<bool> chair;    // NOM: the AMM's Chair. Just set it: the engine clears the AMM's others
    std::atomic<bool> solo;     // NOM: opens this mic, others down. Exclusive per AMM, as chair
    std::atomic<float> priorityDb; // D-Classic: -15 .. +15 dB
    std::atomic<float> gainDb;  // read-back: the AMM's gain now, dB (0 outside an AMM; for meters)
    std::atomic<bool> open;     // read-back, NOM: the mic is open (false in D-Classic)
};

/** ABI 56: a dLive's Automatic Mic Mixers, console-wide (ld_engine_amm). Up to 64 members in one
    AMM, 32 each in two, 16 each in four: those past that stay out, in channel order. Values out
    of range are clamped where they're used. */
struct AmmParams
{
    std::atomic<int32_t> mode;  // 0 NOM, 1 D-Classic (for every AMM)
    std::atomic<int32_t> count; // 1, 2 or 4 AMMs
    std::atomic<float> offAttenDb;       // -90 .. -10 dB: closed mics
    std::atomic<float> onHoldS;          // 1 .. 5 s (not for the Chair)
    std::atomic<float> nomAttenDb;       // 3 .. 6 dB per doubling of the open mics
    std::atomic<float> chairSensitivity; // 1 .. 10
    std::atomic<float> chairDuckDb;      // -40 .. -3 dB: the others, while the Chair is open
    std::atomic<float> keyHpfHz;         // 20 .. 2000 Hz: the side chain, both modes
    std::atomic<float> keyLpfHz;         // 1000 .. 20000 Hz
    std::atomic<bool> bestMic[4];        // each AMM's Best Mic On (NOM)
    std::atomic<bool> solo[4];           // each AMM's Solo: on while one of its channels is soloed; clear it to release that channel
};

struct FilterParams
{
    std::atomic<bool> lowCut, highCut, tool;
    std::atomic<float> lowCutFreq;
    std::atomic<int32_t> lowCutSlope; // list 8
    std::atomic<float> highCutFreq;
    std::atomic<int32_t> highCutSlope; // list 9
    std::atomic<int32_t> toolModel;    // table 3
    std::atomic<float> toolParams[kMaxToolParams];
};

struct DynSlotParams
{
    std::atomic<bool> on;
    std::atomic<int32_t> model; // table 0 (use ld_strip_set_model to change it)
    std::atomic<float> values[kMaxDynParams];
    std::atomic<float> mix, gain;
    std::atomic<int32_t> scFilter; // list 2
    std::atomic<float> scFreq, scQ;
    // scSource: -1 = self, else a channel index (input channels' list), or
    // kKeyStripBase * kind + index for an aux, bus, main or matrix (the list
    // of aux, buses, mains and matrices). scTap: list 1 from a channel, else
    // BUS, DYN, PFL, AFL, EQ, INS2 (kNumOutputKeyTaps).
    std::atomic<int32_t> scSource, scTap;
    std::atomic<int32_t> xoKind; // list 3
    std::atomic<float> xoFreq, xoQ, xoDepth;
    const void* modelTable_[2]; // ABI 36: the engine's (its console's models); not read here
};

struct EqBlockParams
{
    std::atomic<bool> on;
    std::atomic<int32_t> model; // table 1 (channels, aux) or 2 (buses, mains, matrices)
    std::atomic<float> mix;
    std::atomic<float> values[kMaxEqParams];
    const void* modelTable_[2]; // ABI 36: the engine's (its console's models); not read here
};

struct InsertParams
{
    std::atomic<bool> on;
    std::atomic<int32_t> fx;   // FX slot, -1 = none
    std::atomic<int32_t> mode; // post insert: list 6 (FX, AUTO_X, AUTO_Y)
    std::atomic<float> weight; // automix weight, dB
};

/** A strip's send to a main (ABI 26: ld_strip_main_send, by the main's index). */
struct MainSendParams
{
    std::atomic<bool> on, pre; // pre: from the tap point (the strip's mute still cuts it)
    std::atomic<float> levelDb;
    std::atomic<int32_t> tap; // ABI 27: a user tap of the source (16..47) to take, -1 = none
    float lastGain_[2]; // owned by the audio thread: do not touch
};

struct MatrixSendParams
{
    std::atomic<bool> on, pre;
    std::atomic<bool> ignoreMute; // IGNORE CHANNEL MUTE (input/aux channels, pre/TAP mode only)
    std::atomic<bool> panLink;    // PAN LINK (input/aux channels): the pan follows the channel's
    std::atomic<bool> panReversed; // with panLink: mirrored (LINK REVERSED)
    std::atomic<float> levelDb, pan;
    std::atomic<int32_t> tap; // ABI 27: a user tap of the source (16..47) to take, -1 = none
    float lastGain_[2]; // owned by the audio thread: do not touch
};

/** ABI 28: a delay block's settings (Rust: blocks::DelayParams), as the strip's own delay. */
struct DelayBlockParams
{
    std::atomic<bool> on;
    std::atomic<int32_t> mode; // list 5: M, FT, MS, SMP
    std::atomic<float> delay;  // in `mode` units
};

/** ABI 28: what an extra block measures (written by the audio thread). */
struct BlockMeters
{
    std::atomic<float> reductionDb; // dynamics: gain reduction in the latest block, dB
    std::atomic<bool> active;       // dynamics: working (the DYN LED)
    std::atomic<float> outPeak;     // output peak since the last read (linear): exchange it with 0
};

/** ABI 28: a step of a strip's chain (ld_strip_chain). */
struct ChainStepC
{
    int32_t kind; // StepKind; for a process order slot, the block it runs now
    int32_t arg;  // a tap's id, an RTA point, an extra block's ChainBlockKind; else -1
    int32_t uid;  // an extra block's id (unique on the strip); else -1
    int32_t slot; // the process order slot (0-3, input channels) the step is; else -1
};

/** ABI 28: an extra block of a strip's chain (ld_strip_block). Its pointers stay
    valid until the block is removed and ld_engine_collect has run. */
struct BlockC
{
    int32_t uid;
    int32_t kind; // ChainBlockKind
    void* params; // by kind: FilterParams, EqBlockParams, DynSlotParams, InsertParams, DelayBlockParams
    BlockMeters* meters;
};

/// TAP EQ (WING /ch/n/peq): band 0 low shelf, 1 peak, 2 high shelf.
struct TapEqBand
{
    std::atomic<float> gainDb; // -15..15
    std::atomic<float> freq;   // 20..20000 Hz
    std::atomic<float> q;      // 0.44..10
};

struct TapEqParams
{
    std::atomic<bool> on;
    TapEqBand bands[kTapEqBands];
};

struct StripParams
{
    InputParams input;
    // ABI 32: the strip's own blocks are chain blocks (Phase 3 step 5), owned by
    // the engine; reached through filter(), gate(), eq(), dynamics(), preInsert()
    // and postInsert(). Aux channels have no post insert (INS 2).
    FilterParams* filter_;
    DynSlotParams* gate_;
    EqBlockParams* eq_;
    DynSlotParams* dynamics_;
    InsertParams *preInsert_, *postInsert_;
    const void* ownBlocks_[6]; // the engine's: what the pointers point into

    FilterParams& filter() { return *filter_; }
    const FilterParams& filter() const { return *filter_; }
    DynSlotParams& gate() { return *gate_; }
    const DynSlotParams& gate() const { return *gate_; }
    EqBlockParams& eq() { return *eq_; }
    const EqBlockParams& eq() const { return *eq_; }
    DynSlotParams& dynamics() { return *dynamics_; }
    const DynSlotParams& dynamics() const { return *dynamics_; }
    InsertParams& preInsert() { return *preInsert_; }
    const InsertParams& preInsert() const { return *preInsert_; }
    InsertParams& postInsert() { return *postInsert_; }
    const InsertParams& postInsert() const { return *postInsert_; }

    std::atomic<int32_t> processOrder; // list 0 (input channels only)
    std::atomic<int32_t> tap;          // list 1 (input channels only)

    std::atomic<float> faderDb;
    std::atomic<float> pan;   // -100..100
    std::atomic<float> width; // -150..150 %
    std::atomic<bool> mute, solo, soloSafe;
    std::atomic<int32_t> monitorBus; // list 7

    std::atomic<bool> stereo, mono;
    std::atomic<int32_t> inputLeft, inputRight;
    std::atomic<int32_t> outputLeft, outputRight;

    GroupMask dcaMask, muteGroupMask; // ABI 25: the DCAs and mute groups the strip is a member of

    // Matrices: DIRECT IN (manual 6.4). ABI 19: directSource is a
    // MatrixDirectInput (before, an input channel), no PRE.
    std::atomic<bool> directOn, directInvert;
    std::atomic<int32_t> directSource;
    std::atomic<float> directLevelDb;

    std::atomic<int32_t> colour; // WING colour 1..18 (ld_colour_rgb)
    std::atomic<int32_t> icon;
    std::atomic<bool> led;
    std::atomic<bool> recallSafe;

    // ALT input (WING INPUT SELECT; input and aux channels): used instead of
    // inputLeft/Right while ALT is selected (-1 = none; right used when stereo).
    std::atomic<int32_t> altInputLeft, altInputRight;
    std::atomic<bool> altSelected; // the strip's MAIN / ALT switch (/ch/n/in/set/altsrc)
    // ABI 22: INPUT SELECT GLOBAL, in GLOBAL INPUT SELECT ENABLE (/ch/n/in/set/srcauto):
    // the global MAIN / ALT switch (ld_engine_set_global_alt) and AUTO INPUT SELECT switch it.
    std::atomic<bool> srcAuto;

    // ABI 7, input channels: the signal TAP-mode sends take.
    std::atomic<float> tapWidth; // TAP WIDTH, -150..150 % (stereo channels)
    TapEqParams tapEq;           // TAP EQ

    // ABI 12, input and aux channels: LINK CUSTOMIZATION TO SOURCE (show the
    // source's name, colour and icon instead of the strip's own).
    std::atomic<bool> custLink;
    std::atomic<bool> msSide; // ABI 50: MS decoding's S channel (an 02R pair): its right side reversed
};

struct StripMeters
{
    std::atomic<float> inputPeak[2];
    std::atomic<float> outputPeak[2];
    std::atomic<float> gateReductionDb, dynReductionDb;
    std::atomic<bool> gateActive, dynActive;
    std::atomic<int32_t> currentWidth;
    std::atomic<int32_t> dspFaults;
    std::atomic<float> automixDb;
    std::atomic<float> trimPeak[2]; // after trim/balance/polarity ("post TRIM")
    std::atomic<float> pflPeak[2];  // pre-fader, at the PFL point (METERS screen)
    // ABI 9: the GATE / DYNAMICS slot's detector level in the latest block, dB on
    // its static curve's input scale (the transfer graph's dot; -120 when off),
    // and the slots' output peaks (max since the last read, linear).
    std::atomic<float> gateKeyDb, dynKeyDb;
    std::atomic<float> gateOutPeak, dynOutPeak;
};

struct SendParams
{
    std::atomic<bool> enabled, panLink;
    std::atomic<bool> ignoreMute;  // IGNORE CHANNEL MUTE (input/aux channels, PRE/TAP mode only)
    std::atomic<bool> panReversed; // with panLink: LINK REVERSED (mirrored channel pan)
    std::atomic<int32_t> mode; // list 4: PRE (TAP), POST, GRP (GROUP: no send level)
    std::atomic<float> levelDb, pan;
    std::atomic<int32_t> tap; // ABI 27: a user tap of the source (16..47) to take, -1 = none
    float lastGain_[2]; // owned by the audio thread: do not touch
};

struct DcaParams
{
    std::atomic<float> faderDb;
    std::atomic<bool> mute, solo;
    std::atomic<bool> led; // scribble strip light
    std::atomic<int32_t> colour;
    std::atomic<int32_t> icon; // WING icon number (0 none)
    std::atomic<int32_t> mon;  // ABI 13, SOLO BUS (/dca/n/mon): 0 A (phones), 1 B (speakers), 2 A+B
};

struct FxParams
{
    std::atomic<bool> bypass;
    std::atomic<float> mix;
    /** Index into the FX table (kFxNone, kFxExt or a built-in device). */
    std::atomic<int32_t> model;
    std::atomic<float> values[kMaxFxParams];
    /** ABI 21: the hardware outputs fed by the slot's FX SEND (WING FX SEND 2n-1 / 2n; -1 none). */
    std::atomic<int32_t> sendLeft, sendRight;
    /** ABI 41: a send effect's sources (an X32's FX 1-4 SOURCE: strip signals,
        kStripSourceBase + n; -1 = an insert), returned on kFxReturnSourceBase. */
    std::atomic<int32_t> sourceLeft, sourceRight;
};

// ---- console level (ABI 7) ---------------------------------------------------

/** SOLO MODE (EngineControls::soloMode). */
enum SoloMode : int32_t
{
    kSoloLive = 0,   // each strip's SOLO BUS (monitorBus) chooses the path
    kSoloStudio = 1, // solos go to the selected path (EngineControls::soloBus)
    kSoloSip = 2     // as STUDIO, and inputs neither soloed nor solo safe are muted
};

/** A strip's MUTE as the surface shows it (ld_strip_mute_state). */
enum MuteState : int32_t
{
    kMuteOff = 0,
    kMuteOn = 1,         // its own MUTE
    kMuteGroup = 2,      // muted by a mute group, a DCA mute or SIP (the key flashes)
    kMuteOverridden = 3  // such a mute, unmuted by MUTEGROUP/SIP OVERRIDE
};

/** Talk key SWITCH MODE (TalkPathParams::mode). */
enum TalkMode : int32_t
{
    kTalkAuto = 0, // held = push, a short press latches
    kTalkPush = 1,
    kTalkLatch = 2
};

/** HOME > TAGS talk tags (ld_strip_talk_tags bits). */
enum TalkTag : uint32_t
{
    kTalkSolo = 1u << 0,
    kTalkOn = 1u << 1,
    kTalkASolo = 1u << 2,
    kTalkAOn = 1u << 3,
    kTalkBSolo = 1u << 4,
    kTalkBOn = 1u << 5
};

/** Source pairing (SourceParams::mode). */
enum SourceMode : int32_t
{
    kSourceMono = 0,
    kSourceStereo = 1,
    kSourceMidSide = 2
};

/** Sources: a console's hardware ports 0..kNumHwSources-1, the playback channels,
    the USB PLAYER, the oscillators, the USR group (ABI 19), then the computer's
    devices (ABI 60: VIRGIL, INTERFACE). */
constexpr int kNumHwSources = 576;
constexpr int kNumSources = kNumHwSources + kNumPlaybackChannels + kUsbChannels + kNumOscillators + kNumUsrSources + kNumDevicePorts;
/** ABI 60: hardware slots, a console's ports then the devices' (VIRGIL, INTERFACE):
    the output patch (ld_engine_output_patch) and the output safes are indexed by slot. */
constexpr int kNumHwSlots = kNumHwSources + kNumDevicePorts;
constexpr int kNumPatchOutputs = kNumHwSlots;
/** The slot of a source or output port (a console's port, or a device channel), -1 for none. */
constexpr int hwSlotOf (int32_t port) noexcept
{
    return port >= kDeviceSourceBase && port < kDeviceSourceBase + kNumDevicePorts ? kNumHwSources + (port - kDeviceSourceBase)
           : port >= 0 && port < kNumHwSources                                     ? port
                                                                                   : -1;
}

/** ABI 19: a matrix's DIRECT IN (StripParams::directSource, /mtx/n/dir/in). */
enum MatrixDirectInput : int32_t
{
    kDirectOff = 0,
    kDirectAes = 1,      // the AES/EBU input: not on Sidecar (silent)
    kDirectPhones = 2,   // MON.PH
    kDirectSpeakers = 3, // MON.SPK
    kDirectSoloBus = 4,  // MON.BUS
    kNumMatrixDirectInputs = 5
};

/** ABI 19, a user signal (USR 1-24; ld_engine_user_signals): a mono copy of a
    strip. group: 0 OFF, 1 CH, 2 AUX, 3 BUS, 4 MAIN, 5 MTX; number 1-based (a
    bus by its number); side 0 L+R, 1 L, 2 R; post: POST (else PRE, the tap point). */
struct UserSignalParams
{
    std::atomic<int32_t> group, number, side;
    std::atomic<bool> post;
};

/** ABI 19, a user patch (USR 25-56; ld_engine_user_patches): the external
    source it copies (a port, playback channel or USB PLAYER input), -1 OFF. */
struct UserPatchParams
{
    std::atomic<int32_t> source;
};
/** OscParams::mode. */
enum OscMode : int32_t
{
    kOscSine = 0,
    kOscPink = 1,
    kOscWhite = 2,
    kOscBandPass = 3 // the console oscillator's alone (an SQ's): white noise, a third of an octave around the frequency
};
/** Monitor SOURCE choices: MAIN.1-4, MTX.1-8, BUS.1-16, AUX.1-8. */
constexpr int kNumMonitorSources = kWingMains + kWingMatrices + kWingBuses + kWingAux;
/** TalkParams::assignKind without a talkback channel. */
constexpr int32_t kTalkOff = -1;

/** One talk path (TALK A or TALK B). */
struct TalkPathParams
{
    std::atomic<bool> on;         // the key is on (the host applies AUTO / PUSH / LATCH)
    std::atomic<bool> individual; // USE SEND LEVELS: the talkback channel's send levels
    std::atomic<int32_t> mode;    // TalkMode
    std::atomic<float> monDimDb, busDimDb; // AUTO DIM (attenuations, dB)
    GroupMask buses, matrices, mains; // ABI 51: TALK TO BUS / MATRIX / MAIN (group n = bus slot n; the first 256)
};

/** Talkback: the talkback channel (kTalkOff, or kChannel / kAux and its 0-based
    number: CH40 = (kChannel, 39), AUX8 = (kAux, 7)), TALK LEVEL and the paths. */
struct TalkParams
{
    std::atomic<int32_t> assignKind, assignIndex;
    std::atomic<float> levelDb;
    TalkPathParams paths[2];
};

/** Talkback's own high-pass filter, 24 dB/octave (ld_engine_talk_filter): off by default,
    kTalkHpfMinHz to kTalkHpfMaxHz. */
struct TalkFilter
{
    std::atomic<bool> on;
    std::atomic<float> freqHz;
};
static_assert (sizeof (TalkFilter) == 8, "TalkFilter: a bool, padding and a float, as in Rust");
constexpr float kTalkHpfMinHz = 20.0f, kTalkHpfMaxHz = 2000.0f;
/** The hardware outputs ld_engine_set_output_inverted can turn over (console_io's POLARITY_PORTS). */
constexpr int kPolarityPorts = 256;

/** A monitor path's SOURCE (0..kNumMonitorSources-1), SRC LEVEL, SRC MIX
    (the source's level while a solo reaches the path; -144 = off) and PFL DIM. */
struct MonitorSourceParams
{
    std::atomic<int32_t> source;
    std::atomic<float> sourceLevelDb, sourceMixDb, pflDimDb;
};

/** The PHONES monitor path. The SPEAKERS path is monitorLevelDb, monitorDimDb,
    monitorOutputLeft/Right, monitorPeak plus EngineControls::speakers. */
struct MonitorPathParams
{
    MonitorSourceParams source;
    std::atomic<float> levelDb, dimDb;
    std::atomic<int32_t> outputLeft, outputRight;
    std::atomic<float> peak[2];
};

/** A source (ROUTING > SOURCES): gain, mute, polarity, +48 V (stored only),
    pairing with its neighbour (a pair shares the first source's settings),
    colour and icon, and its peak since the last read. ld_engine_sources. */
struct SourceParams
{
    std::atomic<float> gainDb;
    std::atomic<bool> mute, invert, phantom;
    std::atomic<int32_t> mode; // SourceMode
    std::atomic<int32_t> colour, icon;
    std::atomic<float> peak;
    GroupMask muteGroups; // ABI 8, SOURCES > TAGS: the mute groups that mute the source (ABI 25: a group set)
};

/** An oscillator (the OSC source group; ld_engine_oscillators): MODE (OscMode),
    LEVEL in dBFS (-40 .. -6: a sine's peak; the noises have its RMS) and FREQ in
    Hz (20 .. 20000). On / off is its source's mute; a STEREO / MID-SIDE OSC 1 / 2
    pair runs on OSC 1's settings. */
struct OscParams
{
    std::atomic<int32_t> mode;
    std::atomic<float> levelDb, freqHz;
};

// ---- monitor path processing, SOURCE SOLO (ABI 8; livedaw-engine monitor.rs) ----

/** Monitor EQ bands: L (low shelf), 1-6 (PEQ), H (high shelf). */
constexpr int kMonitorEqBands = 8;
/** DIRECT IN choices: CH.1-40, AUX.1-8, BUS.1-16, MAIN.1-4, MTX.1-8 (-1 = OFF). */
constexpr int kNumDirectSources = kWingChannels + kWingAux + kWingBuses + kWingMains + kWingMatrices;

/** One monitor EQ band (the shelves have no Q). */
struct MonitorEqBand
{
    std::atomic<float> gainDb; // -15..15
    std::atomic<float> freq;   // L 20..2000, 1-6 20..20000, H 200..20000 Hz
    std::atomic<float> q;      // 0.44..10
};

/** A monitor path's processing (MONITORS > PHONES / SPEAKERS SETTINGS, the
    MONITORS EQ and LEVEL): solo bus + SOURCE + DIRECT IN -> EQ -> PAN / WIDTH
    -> INVERT -> DELAY -> level, DIM, MUTE, MONO / SWAP -> LIMITER. */
struct MonitorDspParams
{
    std::atomic<int32_t> directSource; // DIRECT IN (0..kNumDirectSources-1, -1 = OFF), ld_monitor_direct_name
    std::atomic<float> directLevelDb;  // its level
    std::atomic<float> bandSoloDb;     // BAND SOLO boost of an EQ band LISTEN on this path, 0..24 (default 0)
    std::atomic<bool> eqOn, invert, delayOn;
    MonitorEqBand eq[kMonitorEqBands];
    std::atomic<float> pan;         // -100..100
    std::atomic<float> width;       // -150..150 %
    std::atomic<float> delayM;      // DIST 0.1..100 m (ld_monitor_delay_ms)
    std::atomic<float> limiterDb;   // LIMITER threshold -40..0 dB
    std::atomic<float> limiterGrDb; // meter: largest gain reduction since the last read (exchange with 0)
};

/** SOURCE SOLO (MonitorControls::sourceSolo): the channel hosting a soloed source. */
enum SourceSoloHost : int32_t
{
    kSourceSoloOff = 0,
    kSourceSoloCh39 = 1,
    kSourceSoloAux7 = 2
};

/** EngineControls::monitor: both paths' processing and SOURCE SOLO. */
struct MonitorControls
{
    MonitorDspParams paths[2];             // 0 = SPEAKERS, 1 = PHONES
    std::atomic<int32_t> sourceSolo;       // SourceSoloHost (SETUP > AUDIO)
    std::atomic<bool> sourceSoloOn;        // SRC SOLO on ROUTING > SOURCES (not saved)
    std::atomic<int32_t> sourceSoloPort;   // the soloed source's input port
};

struct EngineControls
{
    std::atomic<bool> soloAfl; // CHANNEL SOLO (input and aux channels): AFL
    std::atomic<bool> anySoloActive;
    std::atomic<bool> outputProtection;
    std::atomic<float> monitorLevelDb;
    std::atomic<int32_t> monitorOutputLeft, monitorOutputRight;
    std::atomic<float> outputCeilingDb;
    std::atomic<int32_t> outputClipEvents;
    std::atomic<float> monitorPeak[2];
    std::atomic<float> dspLoad;
    std::atomic<int32_t> engineFaults;
    GroupMask muteGroups; // ABI 25: the engaged mute groups
    DcaParams dcas[kMaxDcas]; // ABI 25: the console uses the first ld_engine_counts().dcas
    FxParams fx[kMaxFx];

    std::atomic<bool> busSoloAfl, mainSoloAfl, matrixSoloAfl; // BUS / MAIN / MATRIX SOLO: AFL (default)
    std::atomic<bool> monitorDim, monitorMute, monitorMono, monitorSwap;
    std::atomic<bool> dcaMuteGroups;   // DCA MUTEGROUPS (default on)
    std::atomic<bool> startupMainMute; // STARTUP MAIN MUTE (ld_engine_apply_startup_main_mute)
    std::atomic<bool> automixEnable[2]; // X ENABLE, Y ENABLE
    std::atomic<float> monitorDimDb;    // DIM amount (attenuation in dB, default 20)
    std::atomic<int32_t> mainLink;      // MainLinkMode
    // INPUT SELECT. GLOBAL INPUT SELECT OVERRIDE (/io/autoaltovr): a GLOBAL
    // strip's own MAIN / ALT switch still works. globalAlt: the global MAIN /
    // ALT switch (/io/altsw); set it with ld_engine_set_global_alt.
    std::atomic<bool> inputSelectOverride;
    std::atomic<bool> globalAlt;

    // ABI 7: console level
    std::atomic<int32_t> soloMode; // SoloMode
    /** The solo bus / selected monitoring path, as list 7 (0 = A PHONES,
        1 = B SPEAKERS, 2 = A+B): STUDIO and SIP solo there; DIM, MUTE, MONO,
        SWAP and the talk MON DIM act on it. */
    std::atomic<int32_t> soloBus;
    std::atomic<bool> soloBusOverride; // LIVE: soloBus overrides the strips until no solo is left
    std::atomic<bool> muteOverride;    // MUTEGROUP/SIP OVERRIDE
    std::atomic<bool> sipActive;       // status: SIP is muting (the SIP badge)
    TalkParams talk;
    MonitorSourceParams speakers; // the SPEAKERS path's SOURCE etc.
    MonitorPathParams phones;     // the PHONES path

    // ABI 8: monitor path processing and SOURCE SOLO
    MonitorControls monitor;
};

/// Where the RTA shows (AnalysisControls::view): its tap and settings follow.
enum RtaView : int32_t
{
    kRtaViewHome = 0,  // HOME > OVERVIEW: RTA SETTINGS (source IN | EQ | POST)
    kRtaViewEq = 1,    // EQ screen: EQ/RTA SETTINGS (source PRE | POST the EQ)
    kRtaViewFilter = 2, // FILTER SETUP: source PRE | POST the filter (filterTap), the EQ view's settings
    kRtaViewMonitor = 3 // MONITORS EQ: a monitor path (kAnalyseMonitor), PRE | POST its EQ, the EQ view's settings
};

/// AnalysisControls::stripKind for the RTA of a monitor path: stripId is the
/// path (0 SPEAKERS, 1 PHONES, as MonitorControls::paths).
constexpr int32_t kAnalyseMonitor = -2;

/// LISTEN (AnalysisControls::listenMode): replaces the solo bus, one strip at a time.
enum ListenMode : int32_t
{
    kListenOff = 0,
    kListenBand = 1,    // BAND SOLO / LISTEN: the selected WING EQ band (listenBand)
    kListenGateKey = 2, // KEY SOLO of the GATE slot (after the key filter)
    kListenDynKey = 3,  // KEY SOLO of the DYNAMICS slot
    kListenXover = 4    // XOVER SOLO: the DYNAMICS slot's crossover band
};

/// RTA SETTINGS of one view (the WING's cfg/rta nodes).
struct RtaViewSettings
{
    std::atomic<int32_t> display;  // SIZE/MODE. HOME: OFF, 1/3, FULL. EQ: OFF, 1/4, 1/3, 1/2, OVL/3, OVL
    std::atomic<int32_t> colour;   // COLOR: RD25, RD50, RD75, AM25, AM50, AM75, BL25, BL50, BL75
    std::atomic<int32_t> tap;      // RTA SOURCE. HOME: IN, EQ, POST. EQ: PRE, POST
    std::atomic<int32_t> range;    // RTA RANGE: 30 dB, 60 dB
    std::atomic<int32_t> decay;    // RTA DECAY: SLOW, MED, FAST
    std::atomic<int32_t> detector; // RTA DETECTOR: PEAK, RMS, AVG
    std::atomic<bool> autogain;    // RTA AUTOGAIN (applied by the UI)
    std::atomic<float> gainDb;     // FIXED GAIN, -5..50 dB
};

/// RTA, LR vector scope and LISTEN (ld_engine_analysis). Strips are named by
/// kind and id (Strip::getId()); -1 = none.
struct AnalysisControls
{
    std::atomic<int32_t> stripKind, stripId; // the analysed (selected) strip
    std::atomic<bool> rtaOn;                 // an RTA is shown (ld_rta_read starts the analysis thread)
    std::atomic<bool> rtaFreeze;             // FREEZE
    std::atomic<bool> scopeOn;               // the LR VECTOR SCOPE is shown (ld_scope_read)
    std::atomic<int32_t> view;               // RtaView
    std::atomic<int32_t> listenMode;         // ListenMode
    std::atomic<int32_t> listenKind, listenId;
    std::atomic<int32_t> listenBand;         // index into the WING EQ's bands (l, 1..n, h)
    std::atomic<float> bandSoloTrimDb;       // unused since ABI 8: MonitorDspParams::bandSoloDb per path
    RtaViewSettings home, eq;
    std::atomic<int32_t> filterTap;          // FILTER SETUP's RTA SOURCE: PRE, POST
};

struct LayoutInfo
{
    int32_t abiVersion, stripParams, input, filter, dynSlot, eqBlock, insert, mainSend, matrixSend, meters, send, dca,
        fx, controls, offFilter, offGate, offEq, offDynamics, offPostInsert, offFader, offStereo, offMainSendLevel, offMatrixSendPan,
        offDcaMask, offDirectLevel, offColour, offRecallSafe, offDynValues, offDynXoDepth, offEqValues, offSendPan,
        offMetersAutomix, offControlsDcas, offControlsFx, offFxValues, offSendMode, offMatrixSendLevel,
        offMetersTrimPeak, offMetersPflPeak, offControlsBusSoloAfl, offControlsAutomixEnable, offControlsDimDb,
        offControlsMainLink,
        // ABI 6
        offAltInputLeft, offAltSelected, offControlsInputSelectOverride, offControlsGlobalAlt, recClip,
        recPlaybackTrack, recRecordTrack, recTake,
        // ABI 7
        offTapWidth, offTapEq, tapEq, analysis, offAnalysisEq, offAnalysisFilterTap,
        talk, talkPath, monitorSource, monitorPath, source, offControlsSoloMode, offControlsTalk, offControlsSpeakers,
        offControlsPhones, offTalkPaths, offMonitorPathPeak, offSourcePeak,
        // ABI 8 (monitors)
        monitorDsp, monitorControls, offControlsMonitor, offMonitorDspEq, offMonitorDspPan, offMonitorControlsSourceSolo,
        offSourceMuteGroups,
        // ABI 11 (matrix send PAN LINK, DCA icon and light)
        offMatrixSendPanReversed, offDcaIcon,
        // ABI 12 (LINK CUSTOMIZATION TO SOURCE)
        offCustLink,
        // ABI 13 (DCA SOLO BUS)
        offDcaMon,
        // ABI 16 (the console model)
        consoleModelInfo,
        // ABI 19 (routing: matrix DIRECT IN, USR sources)
        offDirectSource, userSignal, offUserSignalPost, userPatch,
        // ABI 20 (FaderRefC.flags, kFaderSelSend)
        faderRef,
        // ABI 21 (FX SEND outputs)
        offFxSendLeft,
        // ABI 22 (GLOBAL INPUT SELECT ENABLE)
        offSrcAuto,
        // ABI 25 (group sets, the console's counts)
        groupSet, offMuteGroupMask, scope, offScopeFx, counts,
        // ABI 28 (a strip's chain)
        chainStep, block, offBlockMeters, blockMeters, offBlockMetersOutPeak, delayBlock, amm, ammStrip;
};

/** ABI 25: how many of each kind a console has (ld_engine_counts, ld_engine_configure). */
struct CountsC
{
    int32_t channels, aux, buses, mains, matrices, dcas, muteGroups, fx;
};

/** ABI 31: a fader law (ld_engine_fader_law): where a level sits on a fader's travel,
    as straight segments between (position, dB) breakpoints, rising. Below the first
    point is silence; a stepped fader (steps > 0) lands on its steps. */
constexpr int kMaxFaderLawPoints = 8;
struct FaderLawC
{
    int32_t numPoints, steps;
    float position[kMaxFaderLawPoints];
    float db[kMaxFaderLawPoints];
};
static_assert (sizeof (FaderLawC) == 72);

/** ABI 35: a profile's slot range (ld_profile_slot_ranges): strips of `kind`
    (StripKindId) from slot `first` (0-based) for `count` run their own chain and go by
    `label` (NUL-terminated), numbered from 1 again: the X32's FX returns, aux 9-16. */
struct SlotRangeC
{
    int32_t kind, first, count;
    char label[8];
};
static_assert (sizeof (SlotRangeC) == 20);

/** ABI 33: the remote protocols a console speaks (ld_engine_remotes): its MIDI
    protocol (-1 none, 0 the WING's, 1 the X32's, 2 the ProMix 01's, 3 the 02R's, 4 the SQ's, 5 the 01V's, 6 the DM2000's: MidiProtocol::Id) and its network protocols, a set
    of bits (1 WING discovery, 2 WING OSC, 4 WING native: the WING remote's servers; 8 X32 OSC; 16 Allen & Heath MIDI over TCP). */
struct RemotesC
{
    int32_t midi;
    uint32_t network;
};
static_assert (sizeof (RemotesC) == 8);

/** ABI 31: a port group (ld_engine_port_groups): a console's sources (input), output
    ports (output) or both as its routing pages group them, a range of the engine's
    numbering: port n is source and output port first + n (n < maxSize; the console has `size`; the
    local ports grow with the interface). first = -1: the engine has no such ports
    (n/a tiles, or the app's own groups). Names are NUL-terminated. */
struct PortGroupC
{
    char name[24];
    char prefix[8];
    int32_t input, output, first, size, maxSize;
};
static_assert (sizeof (PortGroupC) == 52);

/** A console model's surface and local I/O (ld_console_model_info). Models:
    0 the full-size WING, 1 the WING COMPACT, 2 the WING RACK. */
struct ConsoleModelInfo
{
    int32_t faders;       // motor faders (the COMPACT's fader 13 included)
    int32_t layerKeys;    // layer keys of the (left) fader section
    int32_t localPreamps; // local MIDAS PRO preamps
    int32_t localOutputs;
    int32_t auxInputs, auxOutputs;
    int32_t gpios;
};

struct ParamInfo
{
    int32_t kind; // 0 linear, 1 log, 2 choice, 3 values, 4 toggle, 5 integer
    float min, max;
    int32_t steps;
    float defaultValue;
    int32_t numChoices;
};

/// Processes numChannels (1 or 2) channels in place; return 0 on success.
using InsertProcessFn = int32_t (*) (void* ctx, float* const* channels, int32_t numChannels, int32_t numSamples);
/// Called on the message thread once the engine can no longer call process.
using InsertReleaseFn = void (*) (void* ctx);

struct InsertCallbacks
{
    InsertProcessFn process;
    InsertReleaseFn release;
    void* ctx;
};

struct Engine;    // opaque
struct Strip;     // opaque
struct LdString;  // opaque owned UTF-8 string: ld_string_data/len, free with ld_string_free
struct LdSink;    // opaque string the host appends to (ld_sink_append) from callbacks
struct Show;      // opaque
struct LayerSet;  // opaque
struct LayerList; // opaque
struct LdAudioWriter; // opaque: an audio file being written (ld_afw_*)
struct LdAudioReader; // opaque: an audio file being read (ld_afr_*)

/** Audio file formats (recorders, export): FileFormat codes. */
enum AudioFileFormat : int32_t
{
    kFormatWav = 0,
    kFormatFlac = 1,
    kFormatAiff = 2,
    kFormatMp3 = 3
};
struct LdWing;    // opaque WING remote (servers + snapshot files), see ld_wing_*
struct LdX32;     // ABI 38: opaque X32 OSC server, see ld_x32_*
struct LdProMix;  // ABI 44: opaque ProMix 01 state and MIDI, see ld_promix_*
struct LdY02R;    // ABI 46: opaque 02R state, libraries and MIDI, see ld_y02r_*
struct LdY01V;    // opaque 01V MIDI, see ld_y01v_*
struct LdWeb;     // opaque web remote (HTTP + WebSocket screen mirror), see ld_web_*
struct LdPro2Clip; // opaque: what a PRO2's copy took, see ld_pro2_copy

/** An input event from a browser (ld_web_take_input). */
struct LdWebInput
{
    int32_t kind;   // 0 move, 1 down, 2 up, 3 leave, 4 wheel, 5 key down, 6 key up
    float x, y;     // fractions of the screen (0..1)
    float dx, dy;   // wheel deltas (JUCE units)
    int32_t buttons; // held after the event: 1 left, 2 right, 4 middle
    int32_t key;    // a character, or a negative special key (WebRemote::Key)
    uint32_t mods;  // 1 shift, 2 ctrl, 4 alt, 8 meta
    uint32_t client;
    bool local;     // ABI 58: the browser runs on this computer (its pointer is ours)
};

struct StripRefC
{
    int32_t kind, id;
};

/// A fader on the surface: kind 0..4 = a strip, or with toKind 2..4 the send
/// level from it to bus / main / matrix `toId`; kFaderDca = DCA (id 0..15);
/// kFaderFxParam = FX slot `id`'s parameter `toId`; kFaderMidiCc = CC `toId`
/// (0-127) on MIDI channel `id` (0-15); kFaderEmpty = a blank slot of a
/// layer (ABI 14); kFaderSelSend = the selected channel's send to `toKind` /
/// `toId` (ABI 20). toKind is -1 when unused. `flags` kFaderBusCustom: a send
/// fader shows its destination's name, colour and icon (ABI 20).
struct FaderRefC
{
    int32_t kind, id;
    int32_t toKind = -1, toId = 0;
    int32_t flags = 0;
};

/// A spill: kind 0 = DCA `index`, 1 = the sources sending to bus slot `index`,
/// 2 = FX slot `index`'s parameters, 3 = automix group `index` (0 X, 1 Y),
/// 4 = the sends of `strip`, 5 = the strips feeding main `index` (ABI 17),
/// 6 = the strips sending to matrix `index` (ABI 22).
struct SpillC
{
    int32_t kind, index;
    StripRefC strip;
};

/// A LIBRARY preset file's header: kind 0 = not a preset, 1 = FX, 2 = channel;
/// `name` and `detail` (the FX device or the strip kind) are the caller's to free.
struct PresetInfoC
{
    int32_t kind;
    uint32_t scope;
    int32_t stripKind;
    LdString* name;
    LdString* detail;
};

/// A LIBRARY scene / snippet file's header: kind 0 = not one, 1 = scene (.lsnap),
/// 2 = snippet (.lsnip); count = a scene's snippets or a snippet's parameters;
/// `name` is the caller's to free.
struct LibraryInfoC
{
    int32_t kind, count;
    LdString* name;
};

struct ApplyResultC
{
    int32_t stripsApplied, stripsSkippedSafe, stripsMissing;
    LdString* warnings; // '\n'-separated, or null; caller frees
};

/// A recall scope: strip sections, strips (allStrips: every strip), DCAs, mute
/// groups and FX slots (bit n = item n+1) and the console-wide settings. Going
/// in, `strips` points at `numStrips` refs; coming out it is null and the
/// strips go to a separate buffer.
struct ScopeC
{
    uint32_t sections;
    GroupBits dcas, muteGroups; // ABI 25: group sets
    uint64_t fx;
    bool console, allStrips;
    const StripRefC* strips;
    int32_t numStrips;
};

/// A cue of a cue list (ld_cue_list_cues): `scene` -1 is a spacer.
struct CueC
{
    int32_t scene;
    bool indent;
    int32_t number;   // 0: none
    int32_t recallId; // the Surface's recall ID, 0-1999; -1: none
};

/** Writes the <PLUGIN> description XML and base64 state of FX slot `slot`; false if empty. */
using CaptureFxFn = bool (*) (void* ctx, int32_t slot, LdSink* description, LdSink* state);
/** mode 0 = restore state into the plugin already loaded, 1 = create the plugin.
    Returns 0 ok, 1 different plugin loaded (mode 0), 2 failed (message in `error`). */
using RestoreFxFn = int32_t (*) (void* ctx, int32_t slot, int32_t mode, const char* description, size_t descriptionLen,
                                 const char* state, size_t stateLen, LdSink* error);
/** Empties FX slot `slot` (show load). */
using ClearFxFn = void (*) (void* ctx, int32_t slot);
/** A scene recall is about to run (and, with 0, is done): the seconds its plug-ins take to glide to the scene's values. */
using BeginRecallFn = void (*) (void* ctx, double glideSeconds);

struct PluginBridge
{
    void* ctx;
    CaptureFxFn capture;
    RestoreFxFn restore;
    ClearFxFn clear;
    BeginRecallFn beginRecall;
};

// Recorder (ld_rec_*)

/** A clip of the playlist: file frame fileOffset plays at timeline `start`. */
struct RecClipC
{
    const char* path;
    size_t pathLen;
    int64_t fileOffset, start, length, fadeIn, fadeOut;
    float gain;
    int32_t fadeInShape, fadeOutShape; // 0 Linear, 1 EqualPower, 2 SCurve
};

/** A playback track; its clips are clips[firstClip .. firstClip + numClips). */
struct RecPlaybackTrackC
{
    int32_t channel, numChannels;
    float gain;
    bool mute;
    int32_t firstClip, numClips;
};

struct RecRecordTrackC
{
    int32_t track;
    int32_t sourceKind; // 0 hardware input (port), 1 strip pre-fader, 2 strip post-fader
    int32_t port;
    int32_t stripKind, stripNumber; // as shown: CH 3 = (kChannel, 3), BUS 12 = (kBus, 12)
    int32_t numChannels;
    const char* path;
    size_t pathLen;
};

/** A finished take; free `path` with ld_string_free. */
struct RecTakeC
{
    int32_t track, numChannels;
    int64_t start, length;
    LdString* path;
};

extern "C"
{
    void ld_layout_info (LayoutInfo* out);

    Engine* ld_engine_create (int32_t numWorkers);
    void ld_engine_destroy (Engine*);
    int32_t ld_engine_num_workers (const Engine*);
    void ld_engine_run_worker (const Engine*, int32_t index);
    void ld_engine_shutdown_workers (const Engine*);

    void ld_engine_prepare (const Engine*, double sampleRate, int32_t blockSize,
                            const int32_t* inMap, int32_t numHwInputs, const int32_t* outMap, int32_t numHwOutputs);
    /** ABI 60: as ld_engine_prepare for a device whose first virgilIns inputs and
        virgilOuts outputs are Virgil's (VIRGIL n), the rest the interface's
        (INTERFACE n); a console with those groups has nothing on its own ports. */
    void ld_engine_prepare_devices (const Engine*, double sampleRate, int32_t blockSize,
                                    const int32_t* inMap, int32_t numHwInputs, const int32_t* outMap, int32_t numHwOutputs,
                                    int32_t virgilIns, int32_t virgilOuts);
    /** ABI 60: how the audio interface fed a console's own ports before the devices
        had groups (the INTERFACE PATCH of a show being loaded): inputs[port] the
        interface input on that input port, outputs[port] the interface output that
        played that output port (-1 none). Null / 0: straight through. Old shows and
        scenes move their patches to INTERFACE through it. */
    void ld_engine_set_legacy_cabling (const Engine*, const int32_t* inputs, int32_t numInputs, const int32_t* outputs,
                                       int32_t numOutputs);
    /** ABI 60: whether the console's own ports carry the device's channels (its profile
        has no VIRGIL and INTERFACE groups). */
    bool ld_engine_console_ports_carry_device (const Engine*);
    void ld_engine_set_device_running (const Engine*, bool running);
    void ld_engine_process (const Engine*, const float* const* ins, int32_t numIns,
                            float* const* outs, int32_t numOuts, int32_t numSamples);
    double ld_engine_sample_rate (const Engine*);
    int32_t ld_engine_block_size (const Engine*);
    EngineControls* ld_engine_controls (const Engine*);
    /** Once at start-up: STARTUP MAIN MUTE mutes every main if the preference is on. */
    bool ld_engine_apply_startup_main_mute (const Engine*);

    void ld_engine_collect (const Engine*);
    void ld_engine_collect_all_now (const Engine*);
    int32_t ld_engine_pending_garbage (const Engine*);

    // Structure (message thread)
    int32_t ld_engine_num_strips (const Engine*, int32_t kind);
    Strip* ld_engine_strip_at (const Engine*, int32_t kind, int32_t index);
    Strip* ld_engine_add_channel (const Engine*, int32_t requestedId);
    void ld_engine_set_num_channels (const Engine*, int32_t count);
    /** ABI 25: what the console has now (strips by kind; DCAs, mute groups and FX slots in use). */
    void ld_engine_counts (const Engine*, CountsC* out);
    /** The counts the console was configured with (the WING's by default). */
    void ld_engine_configured_counts (const Engine*, CountsC* out);
    /** Makes the engine a fresh console of `counts` (null: the WING): a WING if they are
        the WING's, else the Universal. */
    void ld_engine_configure (const Engine*, const CountsC* counts);
    /** ABI 30: the console emulated (ProfileId). It is the Universal once the counts leave
        the profile's (ld_engine_set_num_strips) or a show of another console is loaded. */
    int32_t ld_engine_profile (const Engine*);
    /** ABI 35: makes the engine a fresh console of `profile` (ProfileId; an unknown one:
        the WING) with that console's counts. */
    void ld_engine_configure_profile (const Engine*, int32_t profile);
    /** Makes the engine a fresh plug-in host (kProfilePluginHost) of `channels` channels: 16, 32 or 64
        (any other: 16). */
    void ld_engine_configure_plugin_host (const Engine*, int32_t channels);
    /** Gives a plug-in host `channels` channels (16, 32 or 64) without a reset: the channels that remain keep their
        racks and settings, new ones come on the factory settings. False: not a plug-in host, or not those sizes. */
    bool ld_engine_resize_plugin_host (const Engine*, int32_t channels);
    /** ABI 37: the model calls (ld_model_*) describe `profile`'s models (ProfileId; the
        console the app shows; an unknown one: the WING's). */
    void ld_models_show_profile (int32_t profile);
    /** ABI 31: the console's fader law (its profile's; the WING's for the Universal). */
    void ld_engine_fader_law (const Engine*, FaderLawC* out);
    /** ABI 45: the fader law of a strip of `kind` (StripKindId): the 02R's STEREO
        has its own (0 to -120 dB); else ld_engine_fader_law's. */
    void ld_engine_fader_law_of (const Engine*, int32_t kind, FaderLawC* out);
    /** ABI 31: the console's port groups (its profile's), in its menus' order: writes up
        to `max` to `out` (may be null) and returns how many there are. */
    int32_t ld_engine_port_groups (const Engine*, PortGroupC* out, int32_t max);
    /** ABI 34: a profile's port groups (ProfileId; an unknown one: the WING's), as
        ld_engine_port_groups writes them, without an engine. */
    int32_t ld_profile_port_groups (int32_t profile, PortGroupC* out, int32_t max);
    /** ABI 34: a profile's colours (ProfileId; an unknown one: the WING's): how many,
        colour `index` (1-based) as 0xRRGGBB (grey for one it hasn't) and its name
        (free with ld_string_free), and the index at place `position` of its colour
        picker (0 outside it). */
    int32_t ld_profile_colour_count (int32_t profile);
    uint32_t ld_profile_colour_rgb (int32_t profile, int32_t index);
    LdString* ld_profile_colour_name (int32_t profile, int32_t index);
    int32_t ld_profile_colour_at_grid (int32_t profile, int32_t position);
    /** ABI 34: what a profile calls a strip of `kind` (StripKindId), before its number
        ("CH" for "CH 1"). Free with ld_string_free. */
    LdString* ld_profile_strip_label (int32_t profile, int32_t kind);
    /** ABI 35: a profile's slot ranges: writes up to `max` to `out` (may be null) and
        returns how many there are. */
    int32_t ld_profile_slot_ranges (int32_t profile, SlotRangeC* out, int32_t max);
    /** ABI 33: the console's remote protocols (its profile's): the app runs these only. */
    void ld_engine_remotes (const Engine*, RemotesC* out);
    /** ABI 28: makes the engine a fresh console of the structure of `counts` (null: the
        WING's) without its channels or FX slot count, as a show load does before it adds
        the channels; writes the counts configured (within what the engine holds) to `out`
        (may be null). */
    void ld_engine_set_config (const Engine*, const CountsC* counts, CountsC* out);
    /** ABI 29: the number of aux channels, buses, mains or matrices (`kind`, StripKindId),
        changed without a reset: new strips at the end; strips removed from the end, but
        never a bus, main or matrix something feeds (nor those before it). Returns the
        number set (kChannel: the channels, unchanged: ld_engine_set_num_channels). */
    int32_t ld_engine_set_num_strips (const Engine*, int32_t kind, int32_t count);
    /** Sets the DCAs in use (up to kMaxDcas, never below a DCA with a member); returns the number set. */
    int32_t ld_engine_set_num_dcas (const Engine*, int32_t count);
    /** Sets the mute groups in use (up to kMaxMuteGroups, never below one engaged or with a member). */
    int32_t ld_engine_set_num_mute_groups (const Engine*, int32_t count);
    /** The FX slots in use (kWingFx to kMaxFx). */
    int32_t ld_engine_num_fx (const Engine*);
    /** Sets the FX slots in use (clamped to kWingFx..kMaxFx and never below a slot
        in use, ld_engine_fx_in_use); returns the number set. */
    int32_t ld_engine_set_num_fx (const Engine*, int32_t count);
    /** The console's own state text (a surface's groups and pairs: it goes with shows and scenes). */
    LdString* ld_engine_console_text (const Engine*);
    uint64_t ld_engine_console_version (const Engine*);
    uint64_t ld_engine_set_console_text (const Engine*, const char* utf8, size_t len);
    /** The console's own data a show keeps and its scenes don't (a dLive's SigGen and talkback
        settings): saved with the show, cleared by a reset, never recalled by a scene. */
    LdString* ld_engine_console_data (const Engine*);
    uint64_t ld_engine_console_data_version (const Engine*);
    uint64_t ld_engine_set_console_data (const Engine*, const char* utf8, size_t len);
    /** The FX slot holds something (any model but NONE) or a strip's insert is assigned to it. */
    bool ld_engine_fx_in_use (const Engine*, int32_t slot);
    /** Adds a bus beyond the console's 16 (null if no slot is free). */
    Strip* ld_engine_add_bus (const Engine*, int32_t requestedSlot);
    Strip* ld_engine_bus_in_slot (const Engine*, int32_t slot);
    /** Removes a channel or an added bus (the console's 16 buses stay). */
    bool ld_engine_remove_strip (const Engine*, const Strip*);
    void ld_engine_reset (const Engine*);
    int32_t ld_engine_total_dsp_faults (const Engine*);
    int32_t ld_engine_num_faulted_fx (const Engine*);
    /** group: 0 = DCA, 1 = mute group. */
    LdString* ld_engine_group_name (const Engine*, int32_t group, int32_t index);
    void ld_engine_set_group_name (const Engine*, int32_t group, int32_t index, const char* utf8, size_t len);

    // FX slots (message thread)
    void ld_fx_set (const Engine*, int32_t slot, const InsertCallbacks* callbacks);
    /** As ld_fx_set with a processor holding the same plugins (a chain rearranged): a faulted slot stays faulted. */
    void ld_fx_replace (const Engine*, int32_t slot, const InsertCallbacks* callbacks);
    void* ld_fx_ctx (const Engine*, int32_t slot);

    // Plug-in blocks (kBlockPlugin): a block of a strip's chain hosting a plugin through the same
    // InsertCallbacks as an FX slot. A block is named by its host id (ld_plugin_block_pid), also the
    // number the show's plugin bridge calls it by (kPluginBlockSlotBase + pid).
    uint32_t ld_plugin_block_pid (const Strip*, int32_t uid);
    /** Installs the processor (nullptr clears); keepFault as ld_fx_replace. False (release already called) if the block is gone. */
    bool ld_plugin_block_set (const Engine*, uint32_t pid, const InsertCallbacks* callbacks, bool keepFault);
    void* ld_plugin_block_ctx (const Engine*, uint32_t pid);
    /** what: 0 = loaded, 1 = faulted, 2 = bypassed, 3 = reported latency (samples), 4 = latency it adds now. -1: gone. */
    int32_t ld_plugin_block_state (const Engine*, uint32_t pid, int32_t what);
    /** Keys the plugin's side chain from input channel `channel` (0-based; negative: none), before that channel's
        chain or (post) after it; the processor is then called with 3 channels, the third the key (mono, read only).
        False if refused: a gone block, an unknown channel, or the block's own channel after its chain. */
    bool ld_plugin_block_set_key (const Engine*, uint32_t pid, int32_t channel, bool post);
    /** The block's key channel (-1 none; -2 the block is gone); `post` (may be null) gets whether it is taken after the chain. */
    int32_t ld_plugin_block_key (const Engine*, uint32_t pid, bool* post);
    void ld_plugin_block_set_bypass (const Engine*, uint32_t pid, bool bypass);
    void ld_plugin_block_clear_fault (const Engine*, uint32_t pid);
    /** The host ids of the plugin blocks holding a plugin (up to max into out); returns how many there are. */
    int32_t ld_plugin_block_list (const Engine*, uint32_t* out, int32_t max);
    /** Any thread: only an atomic store. */
    void ld_plugin_block_set_latency (uint32_t pid, int32_t samples);
    /** The saved <PLUGIN> description of a plugin that could not be loaded (empty if none). */
    LdString* ld_plugin_block_missing (const Engine*, uint32_t pid);
    /** what: 0 = a plugin is loaded, 1 = faulted (auto-bypassed), 2 = double-assigned,
        3 = a built-in device is running, 4 = an outboard insert (EXT, SOURCE OUTBOARD,
        no plugin), 5 = an outboard insert with a RETURN. */
    bool ld_fx_state (const Engine*, int32_t slot, int32_t what);
    /** Selects a slot's device (FX table index), creating it now; `defaults` resets its
        settings. False if not allowed there (premium devices need slots 1-8). */
    bool ld_fx_set_model (const Engine*, int32_t slot, int32_t model, bool defaults);
    /** Gain reduction of a slot's device in dB (<= 0). */
    float ld_fx_meter (const Engine*, int32_t slot);
    /** Live gain of a dynamic band of a slot's device (TRIPLE DEQ bands 0-2),
        dB, signed (cut < 0, boost > 0); 0 for other devices. */
    float ld_fx_band_gain (const Engine*, int32_t slot, int32_t band);
    /** Any thread (ABI 23): the slot's live meters for its device's screen into `out`
        (up to `n`; returns how many): kFxLevels levels (input L, input R, output L,
        output R: what its device or plugin gets and gives back before FX MIX, or the
        outboard insert's FX SEND after TRIM and its RETURN; linear peaks falling at
        60 dB/s), then kFxReadouts device readouts (FxAlgo::readouts, laid out per
        device: gain reductions in dB, band levels, a scope...; 0 = idle). */
    int32_t ld_fx_readouts (const Engine*, int32_t slot, float* out, int32_t n);
    void ld_fx_clear_flags (const Engine*, int32_t slot);
    float ld_fx_load (const Engine*, int32_t slot);
    int32_t ld_fx_num_users (const Engine*, int32_t slot);

    // A dLive's RackUltra strips and Dyn8 engines; every FX engine's key source, the
    // Global Key and MIDI notes. `slot` is an FX slot or kDyn8FxBase + a Dyn8 engine:
    // ld_fx_meter, ld_fx_band_gain, ld_fx_readouts, ld_fx_state, ld_fx_clear_flags,
    // ld_fx_load, ld_fx_num_users and ld_fx_latency take a Dyn8's number too
    // (ld_fx_set_model, ld_fx_set and ld_fx_replace don't: its model is fixed).
    /** The settings of FX slot `slot` (EngineControls::fx[slot]) or of Dyn8 engine
        slot - kDyn8FxBase (values in Dyn8's parameter order); null for neither. */
    const FxParams* ld_fx_params (const Engine*, int32_t slot);
    /** The console has RackUltra and Dyn8 engines (a dLive). */
    bool ld_engine_has_ufx (const Engine*);
    /** Message thread: the Dyn8 engines some insert names, a bit each (engine 1 = bit 0). */
    uint64_t ld_dyn8_in_use (const Engine*);
    /** An engine's external key (Dyn8's External key, the Dual AutoKey Harmoniser's side
        chain, a RackUltra strip's EXTERNAL): its source as DynSlotParams::scSource holds one
        (an input channel's index, or kKeyStripBase * kind + index; -1 = none) and its tap as
        DynSlotParams::scTap. Set, it is heard after the next ld_engine_collect. */
    int32_t ld_fx_key_source (const Engine*, int32_t slot);
    int32_t ld_fx_key_tap (const Engine*, int32_t slot);
    bool ld_fx_set_key (const Engine*, int32_t slot, int32_t source, int32_t tap);
    /** FX slot `slot` runs its device in a RackUltra strip (a dLive's FX 17-24). */
    bool ld_ufx_is_strip (const Engine*, int32_t slot);
    /** The strip's kUfxStripParams values, in model table kUfxStripTable's parameter order
        (null without a strip): bind them as a device's values. */
    const std::atomic<float>* ld_ufx_strip_values (const Engine*, int32_t slot);
    bool ld_ufx_strip_set_value (const Engine*, int32_t slot, int32_t param, float value);
    void ld_ufx_strip_reset (const Engine*, int32_t slot);
    /** Gain reduction in dB (<= 0): which 0 = the pre dynamics, 1 = the post dynamics.
        (The strip's input and output levels are the slot's, ld_fx_readouts.) */
    float ld_ufx_strip_meter (const Engine*, int32_t slot, int32_t which);
    /** The first value of a section of the strip: 0 pre PEQ (In, then the 4-band PEQ's 14),
        1 pre dynamics (9), 2 post dynamics (9), 3 post PEQ (15), 4 Width (1); -1 otherwise. */
    int32_t ld_ufx_strip_section (int32_t section);
    /** The console-wide Global Key: what 0 = key (0 C .. 11 B), 1 = scale (0 Major, 1 Minor,
        2 Chromatic). Saved in shows and recalled with the FX. */
    int32_t ld_engine_global_key (const Engine*, int32_t what);
    void ld_engine_set_global_key (const Engine*, int32_t key, int32_t scale);
    /** Any thread, lock-free: a MIDI note for the FX devices that follow notes (the MIDI
        Harmoniser, the Vocal Tuner's note snap); velocity 0 = note off. */
    void ld_fx_midi_note (const Engine*, int32_t note, int32_t velocity);

    // Plugin delay compensation (ABI 10): every bus, main and matrix reads its
    // sources delayed so that paths through plugins of different latencies
    // arrive together (capped at kMaxPdc samples).
    /** Any thread: the latency (samples) slot `slot`'s plugin reports; reset by ld_fx_set. */
    void ld_fx_set_latency (const Engine*, int32_t slot, int32_t samples);
    /** The slot's latency: its plugin's, its outboard insert's round trip plus LATENCY, or
        (ABI 23) its built-in device's (the PRECISION LIMITER's look-ahead). */
    int32_t ld_fx_latency (const Engine*, int32_t slot);
    /** Any thread (ABI 21): the interface's reported input + output latency in samples
        (an outboard insert's round trip is one block plus this). */
    void ld_engine_set_io_latency (const Engine*, int32_t samples);
    /** Recall safes (ABI 21, GLOBAL SAFE): kind 0 = a source (its table index), 1 = a
        hardware output port; index -1 asks whether any of the kind is safe. */
    bool ld_engine_io_safe (const Engine*, int32_t kind, int32_t index);
    void ld_engine_set_io_safe (const Engine*, int32_t kind, int32_t index, bool safe);
    /** DELAY COMPENSATION on / off (default on). */
    void ld_engine_set_pdc (const Engine*, bool on);
    bool ld_engine_pdc (const Engine*);
    // GAIN BYPASS: every source's GAIN counts as 0 dB (TRIM, mute and polarity still apply).
    void ld_engine_set_gain_bypass (const Engine*, bool on);
    bool ld_engine_gain_bypass (const Engine*);
    /** Message thread: works out the plan now (ld_engine_collect also does). */
    void ld_engine_update_pdc (const Engine*);
    /** The longest path latency (samples) the plan aligns to. */
    int32_t ld_engine_pdc_total (const Engine*);
    /** A path needs more than kMaxPdc samples of compensation. */
    bool ld_engine_pdc_limited (const Engine*);
    /** The plugin latency of a strip's output (its inserts plus what its sources were aligned to). */
    int32_t ld_strip_latency (const Strip*);

    // Strips
    int32_t ld_strip_kind (const Strip*);
    int32_t ld_strip_id (const Strip*);
    StripParams* ld_strip_params (const Strip*);
    StripMeters* ld_strip_meters (const Strip*);
    /** Live gain of band 0-1 of the GATE (gate) or DYNAMICS slot's dynamic EQ
        (DEQ, DEQ2), dB, signed (cut < 0, boost > 0); 0 for other models. */
    float ld_strip_dyn_band_gain (const Strip*, bool gate, int32_t band);
    int32_t ld_strip_num_channels (const Strip*);
    bool ld_strip_is_idle (const Strip*);
    SendParams* ld_strip_send (const Strip*, int32_t slot);
    SendParams* ld_strip_find_send (const Strip*, int32_t slot);
    /** ABI 26: the strip's send to main / matrix `index` (created if needed; null past 256). */
    MainSendParams* ld_strip_main_send (const Strip*, int32_t index);
    MatrixSendParams* ld_strip_matrix_send (const Strip*, int32_t index);
    LdString* ld_strip_name (const Strip*);
    void ld_strip_set_name (const Strip*, const char* utf8, size_t len);
    /** HOME > TAGS: the strip's free tags, comma-separated. */
    LdString* ld_strip_tags (const Strip*);
    void ld_strip_set_tags (const Strip*, const char* utf8, size_t len);
    /** block: 0 = gate slot, 1 = EQ, 2 = dynamics slot, 3 = filter tool. Loads the model's defaults.
        ABI 56: a dynamics model the slot may not hold (ld_dyn_model_allowed) changes nothing. */
    void ld_strip_set_model (const Strip*, int32_t block, int32_t model);
    /** Response in dB of the EQ (block 1), FILTER (block 3), TAP EQ (block 4), the GATE key filter (5),
        the DYNAMICS key filter (6) or the DYNAMICS crossover (7) at `count` frequencies. */
    void ld_strip_response (const Strip*, int32_t block, const double* freqs, double* outDb, int32_t count, double sampleRate);

    // ABI 28: a strip's chain (message thread); `at` is a step index in processing order.
    /** The steps: the first `max` into `out` (may be null); returns how many there are. */
    int32_t ld_strip_chain (const Strip*, ChainStepC* out, int32_t max);
    /** Extra block `uid` into `out`; false if there's none. */
    bool ld_strip_block (const Strip*, int32_t uid, BlockC* out);
    /** ABI 56: a dLive input channel's preamp block: its id for ld_strip_block (a dynamics block:
        BlockC::params is its DynSlotParams, on the block's own key; table 0 models); -1 on any
        other strip or console. */
    int32_t ld_strip_preamp_block (const Strip*);
    /** Selects a model for block `uid` and loads its defaults: an EQ block's (table 1, or 2
        on a bus, main or matrix), a dynamics block's (table 0), a filter block's tool (table 3).
        ABI 56: false too for a dynamics model the block may not hold (ld_dyn_model_allowed). */
    bool ld_strip_set_block_model (const Strip*, int32_t uid, int32_t model);
    /** Response in dB of block `uid` at `count` frequencies: an EQ or filter block's curve
        (part 0), a dynamics block's key filter (0) or crossover (1). False if it has none. */
    bool ld_strip_block_response (const Strip*, int32_t uid, int32_t part, const double* freqs, double* outDb, int32_t count,
                                  double sampleRate);
    /** Adds a block of `kind` (ChainBlockKind) at step `at` (< 0 or past the end: last);
        returns its id, or -1 (an unknown kind, or the strip has kMaxExtraBlocks). */
    int32_t ld_engine_insert_block (const Engine*, const Strip*, int32_t kind, int32_t at);
    /** Moves block `uid` to step `at` of the chain without it (it keeps its settings and state). */
    bool ld_engine_move_block (const Engine*, const Strip*, int32_t uid, int32_t at);
    bool ld_engine_remove_block (const Engine*, const Strip*, int32_t uid);
    /** SAFE (the plug-in host's scenes): a scene recall leaves block `uid` as it is, present and in its place. */
    bool ld_strip_block_safe (const Strip*, int32_t uid);
    void ld_strip_set_block_safe (const Strip*, int32_t uid, bool safe);
    /** A plug-in block marked as a PLUGIN HOST rack (the Universal Mixer's device); saved with the show. */
    bool ld_strip_block_host_rack (const Strip*, int32_t uid);
    void ld_strip_set_block_host_rack (const Strip*, int32_t uid, bool rack);
    /** Back to the strip's template: no extra blocks, no user taps. */
    void ld_engine_clear_chain (const Engine*, const Strip*);
    /** Places a user tap at step `at` (< 0 or past the end: last); returns its id, or -1 when all are placed. */
    int32_t ld_engine_insert_tap (const Engine*, const Strip*, int32_t at);
    /** Moves user tap `id` to step `at` of the chain without it. */
    bool ld_engine_move_tap (const Engine*, const Strip*, int32_t id, int32_t at);
    /** Takes user tap `id` out of the chain (sends taking it go silent). */
    bool ld_engine_remove_tap (const Engine*, const Strip*, int32_t id);

    // Model tables: 0 = dynamics models, 1 = channel EQ models, 2 = bus EQ models, 3 = filter tools,
    // 4 = FX devices, 5 (kUfxStripTable) = a RackUltra engine's channel strip (one model).
    int32_t ld_model_count (int32_t table);
    /** what: 0 = token ("COMP"), 1 = display name. */
    LdString* ld_model_text (int32_t table, int32_t model, int32_t what);
    /** 0 gate, 1 compressor, 2 special, 3 EQ, 4 filter. */
    int32_t ld_model_category (int32_t table, int32_t model);
    /** Whether the shown console lets FX device `model` run in FX slot `slot` (0-based). */
    bool ld_model_fx_allowed (int32_t model, int32_t slot);
    int32_t ld_model_find (int32_t table, const char* utf8, size_t len);
    /** The console a model comes from, by its token ("X32", "PROMIX 01", "dLive"...); empty for the WING's. Free with ld_string_free. */
    LdString* ld_model_console (const char* utf8, size_t len);
    /** A real console is under remote control: the strips and FX slots refuse other consoles' models while it is. */
    void ld_models_hold_remote (bool held);
    /** ABI 56: may dynamics model `model` (table 0 of the shown console) be offered for `slot`?
        slot: 0 = gate slot, 1 = dynamics slot or an extra dynamics block, 2 = the preamp block
        (ld_strip_preamp_block). On a dLive the preamp models go in that block alone and it holds
        nothing else; on any other console (the Universal first) every model goes anywhere. */
    bool ld_dyn_model_allowed (int32_t model, int32_t slot);
    int32_t ld_model_num_params (int32_t table, int32_t model);
    bool ld_model_param_info (int32_t table, int32_t model, int32_t param, ParamInfo* out);
    /** what: 0 = id ("thr"), 1 = label ("THR"), 2 = unit ("dB"). */
    LdString* ld_model_param_text (int32_t table, int32_t model, int32_t param, int32_t what);
    LdString* ld_model_param_choice (int32_t table, int32_t model, int32_t param, int32_t index);
    LdString* ld_model_param_display (int32_t table, int32_t model, int32_t param, float value);
    float ld_model_param_to_normalised (int32_t table, int32_t model, int32_t param, float value);
    float ld_model_param_from_normalised (int32_t table, int32_t model, int32_t param, float position);
    /** Static curve of a dynamics model of the shown console's table (its transfer graph): the
        output level for each input level in `inDb` (dB; peak or RMS as the model detects). False
        for models without one. */
    bool ld_dyn_static_curve (int32_t model, const float* values, int32_t numValues, const float* inDb, float* outDb, int32_t count);
    /** Frequency response (dB at `freqs`) of a model as set, for its front panel's graph: the
        EQ models (tables 1, 2) and the FX devices that have one (EQ devices and the channel
        strips' EQ sections, the graphic EQs, the speaker manager). False for the others. */
    bool ld_model_response (int32_t table, int32_t model, const float* values, int32_t numValues, const float* freqs, float* outDb,
                            int32_t count);

    // Analysis: RTA, LR vector scope, LISTEN
    AnalysisControls* ld_engine_analysis (const Engine*);
    int32_t ld_rta_num_bands();
    /** Centre frequency of an RTA band (a piano key), 0 if out of range. */
    float ld_rta_band_hz (int32_t band);
    /** Message thread: the RTA bands (dB) and peak holds (either may be null); returns the bands
        written. Starts the analysis thread while rtaOn. `frame` (may be null) moves on new bands. */
    int32_t ld_rta_read (const Engine*, float* levels, float* peaks, int32_t count, uint32_t* frame);
    /** Stereo RTA (an SQ's Stereo view): left and right analysed apart, ld_rta_read giving the
        left and ld_rta_read_right the right. Off (the default): one RTA of their sum. */
    void ld_rta_set_stereo (const Engine*, bool stereo);
    int32_t ld_rta_read_right (const Engine*, float* levels, float* peaks, int32_t count, uint32_t* frame);
    /** The newest L/R pairs of the LR vector scope (interleaved); returns how many. */
    int32_t ld_scope_read (const Engine*, float* lr, int32_t maxPairs);
    /** Scope pairs per second. */
    float ld_scope_rate (const Engine*);

    // Lists: 0 process orders, 1 tap points, 2 sidechain filters, 3 crossover types, 4 send modes,
    // 5 delay units, 6 post insert modes, 7 monitor buses, 8 low-cut slopes, 9 high-cut slopes,
    // 10 aux dynamics models, 11 colours, 12 MAIN LINK modes.
    int32_t ld_list_count (int32_t list);
    LdString* ld_list_item (int32_t list, int32_t index);
    uint32_t ld_colour_rgb (int32_t index);
    /** ICON/COLOR's grid: the colour index at place 0..17 (row by row, three to a row). */
    int32_t ld_colour_at_grid (int32_t position);

    // Strings
    const char* ld_string_data (const LdString*);
    size_t ld_string_len (const LdString*);
    void ld_string_free (LdString*);
    void ld_sink_append (LdSink*, const char* utf8, size_t len);

    // Shows (message thread)
    Show* ld_show_create (const PluginBridge*);
    void ld_show_destroy (Show*);
    LdString* ld_show_name (Show*);
    void ld_show_set_name (Show*, const char* utf8, size_t len);
    int32_t ld_show_num_scenes (Show*);
    int32_t ld_show_current_scene (Show*);
    int32_t ld_show_add_scene (Show*, const Engine*, const char* name, size_t len, int32_t index);
    void ld_show_store_scene (Show*, const Engine*, int32_t index);
    void ld_show_remove_scene (Show*, int32_t index);
    void ld_show_move_scene (Show*, int32_t from, int32_t to);
    /** which: 0 = scene `index`, 1 = next (GO NEXT), 2 = previous (GO PREV), 3 = the first scene
        tagged `index` (#1..#128). Skipped scenes are passed over; a linked scene also recalls the
        one below it. */
    void ld_show_recall_scene (Show*, const Engine*, int32_t which, int32_t index, ApplyResultC* out);
    /** The first non-skipped scene tagged `tag`, or -1. */
    int32_t ld_show_find_scene_by_tag (Show*, int32_t tag);
    /** SEND MIDI of the scenes the last ld_show_recall_scene recalled, one per line (empty if
        none); taking it clears it. */
    LdString* ld_show_take_midi (Show*);

    bool ld_scene_exists (Show*, int32_t scene);
    LdString* ld_scene_name (Show*, int32_t scene);
    LdString* ld_scene_notes (Show*, int32_t scene);
    uint32_t ld_scene_scope (Show*, int32_t scene);
    double ld_scene_fade_seconds (Show*, int32_t scene);
    int32_t ld_scene_num_snippets (Show*, int32_t scene);
    void ld_scene_set_name (Show*, int32_t scene, const char* utf8, size_t len);
    void ld_scene_set_notes (Show*, int32_t scene, const char* utf8, size_t len);
    void ld_scene_set_scope (Show*, int32_t scene, uint32_t scope);
    void ld_scene_set_fade_seconds (Show*, int32_t scene, double seconds);
    /** GLIDE (the plug-in host): plug-ins reach the scene's parameter values over the fade time (else they snap). */
    bool ld_scene_glide (Show*, int32_t scene);
    void ld_scene_set_glide (Show*, int32_t scene, bool glide);
    /** EDIT TAG #1..#128 (0 = none; out-of-range values clear it), SKIP, LINK (to the scene below). */
    int32_t ld_scene_tag (Show*, int32_t scene);
    bool ld_scene_skip (Show*, int32_t scene);
    bool ld_scene_link (Show*, int32_t scene);
    void ld_scene_set_tag (Show*, int32_t scene, int32_t tag);
    void ld_scene_set_skip (Show*, int32_t scene, bool skip);
    void ld_scene_set_link (Show*, int32_t scene, bool link);
    /** SEND MIDI: the MIDI data (EDIT MIDI TEXT STRING) the scene sends when recalled. */
    LdString* ld_scene_midi (Show*, int32_t scene);
    void ld_scene_set_midi (Show*, int32_t scene, const char* utf8, size_t len);
    /** What the console's surface keeps in the scene of its own (an SQ's SoftKeys, Strip Assign,
        Footswitches, Ganging and USB patch): the application's text, saved with the scene. */
    LdString* ld_scene_surface (Show*, int32_t scene);
    void ld_scene_set_surface (Show*, int32_t scene, const char* utf8, size_t len);
    /** EMBEDDED RECALL (a dLive's): the scene's other scenes and their delays in ms (up to `capacity`
        of each); returns how many it has. Setting holds delays to four minutes and drops the scene itself. */
    int32_t ld_scene_embedded (Show*, int32_t scene, int32_t* scenes, uint32_t* delaysMs, int32_t capacity);
    void ld_scene_set_embedded (Show*, int32_t scene, const int32_t* scenes, const uint32_t* delaysMs, int32_t n);
    /** The embedded recalls of the scenes the last ld_show_recall_scene recalled (taking clears them). */
    int32_t ld_show_take_embedded (Show*, int32_t* scenes, uint32_t* delaysMs, int32_t capacity);
    /** Scene Import: the scene names of a show file, one per line (false: `names` holds the error). */
    bool ld_show_file_scene_names (const char* path, size_t pathLen, LdString** names);
    /** Scene Import: scenes `which` of a show file inserted at `index` (appended when out of range), the
        console left as it is. The first one's index, or -1 with `message`. */
    int32_t ld_show_import_show_scenes (Show*, const Engine*, const char* path, size_t pathLen, const int32_t* which, int32_t n,
                                        int32_t index, LdString** message);

    int32_t ld_show_add_snippet (Show*, const Engine*, int32_t scene, const char* name, size_t len,
                                 uint32_t sections, const StripRefC* strips, int32_t numStrips);
    void ld_show_store_snippet (Show*, const Engine*, int32_t scene, int32_t snippet);
    void ld_show_remove_snippet (Show*, int32_t scene, int32_t snippet);
    void ld_show_recall_snippet (Show*, const Engine*, int32_t scene, int32_t snippet, ApplyResultC* out);
    bool ld_snippet_exists (Show*, int32_t scene, int32_t snippet);
    LdString* ld_snippet_name (Show*, int32_t scene, int32_t snippet);
    uint32_t ld_snippet_sections (Show*, int32_t scene, int32_t snippet);
    bool ld_snippet_fire_with_scene (Show*, int32_t scene, int32_t snippet);
    int32_t ld_snippet_strips (Show*, int32_t scene, int32_t snippet, StripRefC* out, int32_t capacity);
    void ld_snippet_set_name (Show*, int32_t scene, int32_t snippet, const char* utf8, size_t len);
    void ld_snippet_set_sections (Show*, int32_t scene, int32_t snippet, uint32_t sections);
    void ld_snippet_set_fire_with_scene (Show*, int32_t scene, int32_t snippet, bool fire);
    void ld_snippet_set_strips (Show*, int32_t scene, int32_t snippet, const StripRefC* strips, int32_t n);

    // Scopes, GLOBAL safes, PARTIAL LOAD / UPDATE, RESTORE, snippet REC
    /** A scene's recall scope; returns the strip count (strips copied up to `capacity`). */
    int32_t ld_scene_get_scope (Show*, int32_t scene, ScopeC* out, StripRefC* strips, int32_t capacity);
    void ld_scene_set_recall_scope (Show*, int32_t scene, const ScopeC*);
    /** PARTIAL UPDATE: stores only `scope` into the scene. */
    void ld_show_store_scene_partial (Show*, const Engine*, int32_t index, const ScopeC* scope);
    /** PARTIAL LOAD (`scope`; ignoreSafes = NO GLOB) or RESTORE (scope null: all of it, safes included). */
    void ld_show_recall_scene_with (Show*, const Engine*, int32_t index, const ScopeC* scope, bool ignoreSafes, ApplyResultC* out);
    /** RECALL UNDO: back to the console as it was before the last scene recall; pressed again, it redoes it. */
    void ld_show_undo_recall (Show*, const Engine*, ApplyResultC* out);
    bool ld_show_can_undo_recall (Show*, const Engine*);
    /** The step back for a recall done outside the show's scenes (the 01V's scene 00): call just before it. */
    void ld_show_mark_recall_undo (Show*, const Engine*);
    int32_t ld_show_partial_scope (Show*, ScopeC* out, StripRefC* strips, int32_t capacity);
    /** GLOBAL safes beyond strips (no strips; the strips' own recall safe stays on them). */
    void ld_show_global_safe (Show*, ScopeC* out);
    void ld_show_set_global_safe (Show*, const ScopeC*);
    int32_t ld_snippet_get_scope (Show*, int32_t scene, int32_t snippet, ScopeC* out, StripRefC* strips, int32_t capacity);
    int32_t ld_snippet_parameter_count (Show*, int32_t scene, int32_t snippet);
    int32_t ld_show_add_snippet_scoped (Show*, const Engine*, int32_t scene, const char* name, size_t len, const ScopeC* scope);
    /** ADD ITEMS (add) or REMOVE ITEMS; no strips = every strip of the snippet. */
    void ld_show_snippet_items (Show*, const Engine*, int32_t scene, int32_t snippet, bool add, const ScopeC* items);
    /** PARTIAL LOAD of a snippet (limit null: all of it). */
    void ld_show_recall_snippet_with (Show*, const Engine*, int32_t scene, int32_t snippet, const ScopeC* limit, ApplyResultC* out);
    /** op: 0 REC, 1 STOP (returns the changed parameters), 2 CLEAR, 3 count, 4 recording?, 5 recorded and not saved? */
    int32_t ld_show_snippet_rec (Show*, const Engine*, int32_t op);
    /** SAVE after STOP: a snippet of the recorded parameters within `focus` (null: all); -1 if none. */
    int32_t ld_show_add_recorded_snippet (Show*, const Engine*, int32_t scene, const char* name, size_t len, const ScopeC* focus);
    /** Update's Auto Tracking (a dLive's, Firmware Reference Guide 7.4). op: 0 start, 1 cancel, 2 tracking?,
        3 the values changed since it started. */
    int32_t ld_show_update_tracking (Show*, const Engine*, int32_t op);
    /** Update's Apply into `scenes` (`n`): `scope` the Manual scope, null for Auto Tracking (which ends);
        `relative` moves levels by as much as they moved. How many scenes took it, or -1 with nothing to
        compare with (Manual-Relative before any recall, Auto Tracking not on). */
    int32_t ld_show_update_scenes (Show*, const Engine*, const int32_t* scenes, int32_t n, const ScopeC* scope, bool relative);
    /** Cue lists (a dLive's Cue List Editor, 7.5). A cue's scene -1 is a spacer; number 0 and recallId -1: none. */
    int32_t ld_show_num_cue_lists (Show*);
    LdString* ld_cue_list_name (Show*, int32_t list);
    /** The list's cues into `cues` (up to `capacity`); returns how many it has. */
    int32_t ld_cue_list_cues (Show*, int32_t list, CueC* cues, int32_t capacity);
    /** Sets list `list` (out of range: a new one); cues of scenes the show lacks drop out. Its index, or -1. */
    int32_t ld_show_set_cue_list (Show*, int32_t list, const char* name, size_t nameLen, const CueC* cues, int32_t n);
    void ld_show_remove_cue_list (Show*, int32_t list);
    /** An SQ's Scene Manager mode (Cue List: true), saved with the show; Bus Config for its filters. */
    bool ld_show_sq_cue_mode (Show*);
    void ld_show_sq_set_cue_mode (Show*, bool on);
    void ld_show_sq_set_groups (Show*, int32_t groups);
    /** An SQ's recall filter of type `kind` (sq filter types): scene `scene`'s Recall Filter, the Global Filter for -1. */
    uint32_t ld_show_sq_filter (Show*, int32_t scene, int32_t kind);
    void ld_show_sq_set_filter (Show*, int32_t scene, int32_t kind, uint32_t mask);
    /** False: blocking that item changes nothing here (drawn dim). */
    bool ld_sq_filter_item_modelled (int32_t kind, uint32_t item);
    /** The SQ's Cue List (the show's first list; numbers in hundredths): Add after cue `after` (-1: first); its index or -1. */
    int32_t ld_show_sq_cue_add (Show*, int32_t after, int32_t scene);
    /** The number Add would give after cue `after`; -1: none fits. */
    int32_t ld_show_sq_cue_number_after (Show*, int32_t after);
    /** Renumber cues `first`..`last` from `start` by `increment`; `apply` false: only whether it can. */
    bool ld_show_sq_cue_renumber (Show*, int32_t first, int32_t last, int32_t start, int32_t increment, bool apply);

    // LIBRARY presets: FX (.lfx) and channel (.lchn) files
    bool ld_preset_info (const char* path, size_t len, PresetInfoC* out);
    bool ld_show_save_fx_preset (Show*, const Engine*, int32_t slot, const char* path, size_t len, const char* name, size_t nameLen,
                                 LdString** message);
    /** Warnings (a plugin that isn't loaded there, a premium device in 9-16) in `message`. */
    bool ld_show_load_fx_preset (Show*, const Engine*, int32_t slot, const char* path, size_t len, LdString** message);
    bool ld_show_save_channel_preset (Show*, const Engine*, StripRefC strip, uint32_t scope, const char* path, size_t len,
                                      const char* name, size_t nameLen, LdString** message);
    /** useScope false: the preset's own scope. */
    bool ld_show_load_channel_preset (Show*, const Engine*, StripRefC strip, const char* path, size_t len, bool useScope,
                                      uint32_t scope, LdString** message);
    /** UPDATE SCOPE of a channel preset file. */
    bool ld_preset_set_scope (const char* path, size_t len, uint32_t scope);

    // LIBRARY scene (.lsnap) and snippet (.lsnip) files
    bool ld_library_info (const char* path, size_t len, LibraryInfoC* out);
    /** Scene `scene` with its snippets (snippet < 0), or one of its snippets, to `path`. */
    bool ld_show_export_library (Show*, int32_t scene, int32_t snippet, const char* path, size_t len, LdString** message);
    /** A scene file inserted at scene `index` (-1: appended), or a snippet file added to scene `index`;
        the new index, or -1 with `message`. */
    int32_t ld_show_import_library (Show*, const char* path, size_t len, int32_t index, LdString** message);

    // Show items (ABI 18): files added to a show as scenes (manual 5.6 p. 52)
    /** 0 = a console snapshot, 1 = a snippet, 2 = a clip, 3 = an FX preset, 4 = a channel preset; -1 = no such scene. */
    int32_t ld_scene_item_kind (Show*, int32_t scene);
    /** what 0: the file name it was added as; 1: where it loads (the clip's path, "FX 3", "ch:4"). */
    LdString* ld_scene_item_text (Show*, int32_t scene, int32_t what);
    /** ADD ITEM TO SHOW: a scene, snippet, clip, FX preset (into `fxSlot`) or channel preset (onto
        `strip`) file as a scene at `index` (-1: appended); its index, or -1 with `message`. */
    int32_t ld_show_add_item (Show*, const char* path, size_t len, int32_t index, int32_t fxSlot, StripRefC strip, LdString** message);
    /** SAVE + ADD on SNIP: a snippet scene at `index` (recorded: the recorded parameters within `scope`,
        null = all; else what `scope` covers). -1 if there is nothing to save. */
    int32_t ld_show_add_snippet_scene (Show*, const Engine*, const char* name, size_t len, const ScopeC* scope, bool recorded, int32_t index);
    /** The clips of the clip scenes the last recall recalled, one path per line; taking them clears them. */
    LdString* ld_show_take_clips (Show*);
    /** STARTUP: a scene or snippet file loaded onto the console without joining the show. */
    bool ld_show_apply_library (Show*, const Engine*, const char* path, size_t len, ApplyResultC* out, LdString** message);

    /** The WING's LIBRARY (issue #31): snaps are files on INT or USB, saved, updated and loaded
        without a show, and a show's scenes can be links to them. False with *message on failure. */
    /** SAVE / SAVE +SCOPE at INT or USB: the console as a scene file (scope null: a scene's default). */
    bool ld_show_save_scene_file (Show*, const Engine*, const char* path, size_t pathLen, const char* name, size_t nameLen,
                                  const ScopeC* scope, LdString** message);
    /** UPDATE (partial null) or PARTIAL UPDATE of a scene file; scenes linked to it follow. */
    bool ld_show_update_scene_file (Show*, const Engine*, const char* path, size_t pathLen, const ScopeC* partial, LdString** message);
    /** A scene file's recall scope; returns the number of strips (0 with allStrips). */
    int32_t ld_scene_file_get_scope (const char* path, size_t pathLen, ScopeC* out, StripRefC* strips, int32_t capacity);
    /** EDIT SCOPE of a scene file; scenes linked to it follow. */
    bool ld_show_set_scene_file_scope (Show*, const char* path, size_t pathLen, const ScopeC* scope, LdString** message);
    /** LOAD (partial null, restore false), PARTIAL LOAD (ignoreSafes: NO GLOB) or RESTORE of a scene file. */
    bool ld_show_recall_scene_file (Show*, const Engine*, const char* path, size_t pathLen, const ScopeC* partial, bool ignoreSafes,
                                    bool restore, ApplyResultC* out, LdString** message);
    /** SAVE on SNIP at INT or USB: the snippet (the recording within scope with `recorded`, else what
        scope covers) as a snippet file. 1 saved, 0 nothing to save, -1 failed (with *message). */
    int32_t ld_show_save_snippet_file (Show*, const Engine*, const char* path, size_t pathLen, const char* name, size_t nameLen,
                                       const ScopeC* scope, bool recorded, LdString** message);
    /** The scene file a scene links to (empty: none). */
    LdString* ld_scene_file (Show*, int32_t index);
    /** Links a scene to a scene file (empty: no link) and writes the scene there. */
    bool ld_show_link_scene_file (Show*, int32_t index, const char* path, size_t pathLen, LdString** message);
    /** CREATE / CLOSE: no scenes, named `name`; the console stays as it is. */
    void ld_show_clear_scenes (Show*, const Engine*, const char* name, size_t nameLen);
    /** OPEN: the name and scenes of a show file; the console stays and nothing is recalled. */
    bool ld_show_load_scenes (Show*, const Engine*, const char* path, size_t pathLen, LdString** message);
    /** COPY FROM: `sections` of the console in the show file at `path` copied into this one; `kinds`
        bit i the i-th of channels, aux, buses, mains, matrices (bit 8: KEEP THEIRS, another console's
        EQ, gate and dynamics models kept rather than fitted to this console's own; bits 16-31: the channel here
        the first copied channel goes onto, 0 the same number); channels first..last when first > 0.
        Sets the step back for UNDO. The strips copied, with `message` the other console's name and
        a line per thing left out; -1 with `message` the error (nothing changed). */
    int32_t ld_show_copy_from (Show*, const Engine*, const char* path, size_t pathLen, uint32_t sections, uint32_t kinds,
                               int32_t first, int32_t last, LdString** message);

    bool ld_show_is_fading (Show*);
    void ld_show_cancel_fade (Show*, const Engine*);
    bool ld_show_tick (Show*, const Engine*);

    LdString* ld_show_to_xml (Show*, const Engine*);
    /** False if nothing was loaded (error in *message); true may still set *message (warnings). */
    /** ABI 56: a dLive's Mixer Config (eight numbers: ld_engine_dlive_layout): its mixes laid out anew
        and reset, the rest kept. False, with `message`, if nothing changed. */
    bool ld_show_apply_dlive_layout (Show*, const Engine*, const int32_t* layout, uint64_t stereoInputs, LdString** message);
    /** ld_show_apply_dlive_layout with the stereo PAFL busses and the Main mode (0 None, 1 LR, 2 LR+Msum,
        3 LR+M, 4 LCR, 5 LCR+, 6 5.1). */
    bool ld_show_apply_dlive_structure (Show*, const Engine*, const int32_t* layout, uint64_t stereoInputs, int32_t pafl, int32_t mainMode, LdString** message);
    bool ld_engine_dlive_structure (const Engine*, int32_t* pafl, int32_t* mainMode);
    /** Mixes Remaining for a Mixer Config (negative: too many; INT32_MIN: out of range). */
    int32_t ld_dlive_busses_remaining (const int32_t* layout, int32_t pafl, int32_t mainMode);
    /** ABI 56: a dLive's IP Stereo Config (bit n: inputs 2n+1 and 2n+2 are one stereo channel). */
    uint64_t ld_engine_dlive_stereo_inputs (const Engine*);
    /** ABI 56: a dLive's Mixer Config: Groups, stereo Groups, Aux, stereo Aux, FX sends, stereo FX
        sends, Matrices, stereo Matrices. False: not a dLive. */
    bool ld_engine_dlive_layout (const Engine*, int32_t* out);
    /** ABI 56: the slot ranges of the console the engine is (a dLive's follow its Mixer Config). */
    int32_t ld_engine_slot_ranges (const Engine*, SlotRangeC* out, int32_t max);
    bool ld_show_load_xml (Show*, const Engine*, const char* utf8, size_t len, bool loadPlugins, LdString** message);
    bool ld_show_save_file (Show*, const Engine*, const char* path, size_t len, LdString** error);
    bool ld_show_load_file (Show*, const Engine*, const char* path, size_t len, bool loadPlugins, LdString** message);
    void ld_show_clear (Show*, const Engine*, int32_t numChannels);
    /** The CUSTOM CONTROLS assignments as a <CustomControls> element, and back. */
    LdString* ld_show_custom_controls (Show*);
    bool ld_show_set_custom_controls (Show*, const char* utf8, size_t len);
    /** The PLUGIN HOST's MIDI mappings as a <PluginHostControl> element (empty: none), and back (empty text clears). */
    LdString* ld_show_host_control (Show*);
    bool ld_show_set_host_control (Show*, const char* utf8, size_t len);

    // Layers (message thread). Sections: 0 = left (12 faders), 1 = center (8), 2 = right (4).
    LayerSet* ld_show_layers (Show*);
    LayerSet* ld_layers_create();
    void ld_layers_destroy (LayerSet*);
    /** 0 = Auto (fit the window). */
    int32_t ld_layers_width (LayerSet*, int32_t section);
    void ld_layers_set_width (LayerSet*, int32_t section, int32_t width);
    void ld_layers_set_fitted_width (LayerSet*, int32_t section, int32_t width);
    int32_t ld_layers_effective_width (LayerSet*, int32_t section);
    /** The console model the surface shows (0 full size, 1 COMPACT: the left section is the
        COMPACT's 12 faders with its nine layer keys; 2 RACK: the left section is its
        four-channel section with its five layers). Kept by resets and show loads. */
    void ld_layers_set_model (LayerSet*, int32_t model);
    int32_t ld_layers_model (LayerSet*);
    /** A console model's surface and I/O (unknown models: the full-size console's). */
    void ld_console_model_info (int32_t model, ConsoleModelInfo* out);
    LdString* ld_layers_selected (LayerSet*, int32_t section);
    void ld_layers_set_selected (LayerSet*, int32_t section, const char* utf8, size_t len);
    int32_t ld_layers_offset (LayerSet*, int32_t section);
    void ld_layers_set_offset (LayerSet*, int32_t section, int32_t offset);
    /** The section a spill from `origin` goes to (origin -1: none). */
    int32_t ld_layers_spill_target (int32_t origin);
    void ld_layers_start_spill (LayerSet*, int32_t section, SpillC spill);
    bool ld_layers_end_spill (LayerSet*, int32_t section);
    bool ld_layers_spill (LayerSet*, int32_t section, SpillC* out);
    LdString* ld_layers_find_default_containing (LayerSet*, const Engine*, int32_t section, FaderRefC ref);
    /** which: 0 default, 1 default + user, 2 user only, 3 the layer `id` (or the section's first). */
    LayerList* ld_layers_list (LayerSet*, const Engine*, int32_t section, int32_t which, const char* id, size_t idLen);
    void ld_layer_list_free (LayerList*);
    int32_t ld_layer_list_len (const LayerList*);
    LdString* ld_layer_list_id (const LayerList*, int32_t i);
    LdString* ld_layer_list_name (const LayerList*, int32_t i);
    bool ld_layer_list_is_user (const LayerList*, int32_t i);
    int32_t ld_layer_list_faders (const LayerList*, int32_t i, FaderRefC* out, int32_t capacity);
    LdString* ld_layers_add_user (LayerSet*, const char* name, size_t len, const FaderRefC* faders, int32_t n);
    void ld_layers_remove_user (LayerSet*, const char* id, size_t len);
    void ld_layers_rename_user (LayerSet*, const char* id, size_t len, const char* name, size_t nameLen);
    void ld_layers_move_user (LayerSet*, const char* id, size_t len, int32_t delta);
    uint32_t ld_layer_list_colour (const LayerList*, int32_t i);
    void ld_layers_set_user_colour (LayerSet*, const char* id, size_t len, uint32_t colour);
    LdString* ld_layer_list_bank (const LayerList*, int32_t i);
    void ld_layers_set_user_bank (LayerSet*, const char* id, size_t len, const char* bank, size_t bankLen);
    LdString* ld_layers_export_user (LayerSet*);
    int32_t ld_layers_import_user (LayerSet*, const char* text, size_t len);
    /** Another copy when the layer already holds `ref`; false when it is full. */
    bool ld_layers_add_to_user (LayerSet*, const char* id, size_t len, FaderRefC ref);
    /** Blanks slot `index` if it holds `ref` (-1: the first slot holding it); other copies stay (ABI 15). */
    void ld_layers_remove_from_user (LayerSet*, const char* id, size_t len, FaderRefC ref, int32_t index);
    /** Inserts `n` faders (blanks too) before slot `index`, moving the rest right;
        false (nothing changed) when a filled slot would go past ld_layers_max_slots(). */
    bool ld_layers_insert_user_slots (LayerSet*, const char* id, size_t len, int32_t index, const FaderRefC* faders, int32_t n);
    int32_t ld_layers_max_slots();
    void ld_layers_move_within_user (LayerSet*, const char* id, size_t len, int32_t index, int32_t delta);
    void ld_layers_set_user_faders (LayerSet*, const char* id, size_t len, const FaderRefC* faders, int32_t n);
    void ld_layers_set_user_slot (LayerSet*, const char* id, size_t len, int32_t index, FaderRefC ref);
    void ld_layers_clear_user_slot (LayerSet*, const char* id, size_t len, int32_t index);
    void ld_layers_swap_user_slots (LayerSet*, const char* id, size_t len, int32_t a, int32_t b);
    void ld_layers_set_override (LayerSet*, int32_t section, const char* id, size_t len, const FaderRefC* faders, int32_t n);
    void ld_layers_clear_override (LayerSet*, int32_t section, const char* id, size_t len);
    bool ld_layers_has_override (LayerSet*, int32_t section, const char* id, size_t len);
    LdString* ld_layers_to_xml (LayerSet*);
    bool ld_layers_from_xml (LayerSet*, const char* utf8, size_t len);
    void ld_layers_reset (LayerSet*);

    // Recorder (message thread; the audio side runs in ld_engine_process)
    /** 0 Stopped, 1 Starting, 2 Playing, 3 Recording (commands not yet taken by the
        audio thread already show: play reads Starting at once). */
    int32_t ld_rec_state (const Engine*);
    int64_t ld_rec_position (const Engine*);
    void ld_rec_play (const Engine*);
    void ld_rec_stop (const Engine*);
    void ld_rec_locate (const Engine*, int64_t position);
    void ld_rec_set_loop (const Engine*, int64_t start, int64_t end, bool enabled);
    /** MODE (ABI 18): 0 = PLAY, 1 = A->B (playback stops at `end`), 2 = LOOP. */
    void ld_rec_set_range (const Engine*, int64_t start, int64_t end, int32_t mode);
    /** Writes the loop range (pointers may be null); returns whether it is enabled. */
    bool ld_rec_loop (const Engine*, int64_t* start, int64_t* end);
    /** Copies the playlist (the arrays may be freed afterwards). */
    void ld_rec_set_playlist (const Engine*, const RecPlaybackTrackC* tracks, int32_t numTracks,
                              const RecClipC* clips, int32_t numClips);
    /** The format of the next recordings (AudioFileFormat; bits 16, 24 or 32 = float for
        WAV / AIFF; kbps for MP3). Take files should carry the format's extension. */
    void ld_rec_set_record_format (const Engine*, int32_t format, int32_t bits, int32_t kbps);
    void ld_rec_record_format (const Engine*, int32_t* format, int32_t* bits, int32_t* kbps);
    /** Creates the files and starts recording; false sets *error (may be null; free it). */
    bool ld_rec_record (const Engine*, const RecRecordTrackC* tracks, int32_t numTracks, LdString** error);
    /** The next finalized take; false if none. */
    bool ld_rec_pop_take (const Engine*, RecTakeC* out);
    /** Linear peak of a recording track's channel since the last call. */
    float ld_rec_record_level (const Engine*, int32_t track, int32_t channel);
    /** minMax holds maxPeaks * 2 * ld_rec_record_track_channels() floats. */
    int32_t ld_rec_recording_peaks (const Engine*, int32_t track, int64_t firstPeak, int32_t maxPeaks, float* minMax);
    int32_t ld_rec_record_track_channels (const Engine*, int32_t track);
    int64_t ld_rec_recorded_length (const Engine*);
    int32_t ld_rec_dropouts (const Engine*);
    float ld_rec_disk_load (const Engine*);
    /** Waits until the disk threads caught up (offline use, faster than real time). */
    bool ld_rec_wait_for_disk (const Engine*, int32_t timeoutMs);

    // ---- USB recorder / player (ld_usb_*): message thread; the audio side runs in
    // ld_engine_process. Scalars and strings only (no shared layout).
    /** REC: records to `path` (created now; channels 2 or 4, bits 16 or 24, format an
        AudioFileFormat, kbps the MP3 bit rate) or resumes a paused recording; false sets
        *error (may be null; free it). */
    bool ld_usb_rec_start (const Engine*, const char* path, size_t len, int32_t channels, int32_t bits, int32_t format,
                           int32_t kbps, LdString** error);
    void ld_usb_rec_pause (const Engine*);
    void ld_usb_rec_stop (const Engine*);
    /** NEW FILE: the recording continues in `path` from the next sample. */
    bool ld_usb_rec_new_file (const Engine*, const char* path, size_t len, LdString** error);
    /** 0 STOP, 1 REC, 2 PAUSE, 3 ERROR (commands not yet taken already show). */
    int32_t ld_usb_rec_state (const Engine*);
    /** Frames in the current file / since REC. */
    int64_t ld_usb_rec_time (const Engine*);
    int64_t ld_usb_rec_total (const Engine*);
    LdString* ld_usb_rec_file (const Engine*);
    /** Linear peak of RECORDER port `port` since the last call (also while not recording). */
    float ld_usb_rec_level (const Engine*, int32_t port);
    /** What RECORDER port 0-3 records (kUsbTapStripBase codes). */
    int32_t ld_usb_rec_tap (const Engine*, int32_t port);
    void ld_usb_set_rec_tap (const Engine*, int32_t port, int32_t code);
    /** RECORDER port 0-3's input trim in dB (-60..+24, 0 none), before its meter and the file. */
    float ld_usb_rec_trim (const Engine*, int32_t port);
    void ld_usb_set_rec_trim (const Engine*, int32_t port, float db);
    void ld_usb_play (const Engine*);
    void ld_usb_pause (const Engine*);
    void ld_usb_stop (const Engine*);
    /** Cues (play false) or plays queue entry `entry` (0: the first) from frame `pos`. */
    void ld_usb_load (const Engine*, uint64_t entry, int64_t pos, bool play);
    void ld_usb_seek (const Engine*, int64_t pos);
    /** The > and < keys (false: nothing to go to). */
    bool ld_usb_next (const Engine*);
    bool ld_usb_prev (const Engine*);
    /** 0 STOP, 1 PLAY, 2 PAUSE, 3 ERROR. */
    int32_t ld_usb_play_state (const Engine*);
    uint64_t ld_usb_play_entry (const Engine*);
    /** Position and length in frames of the engine's rate. */
    int64_t ld_usb_play_position (const Engine*);
    int64_t ld_usb_play_length (const Engine*);
    /** The file of the clip playing or cued, once opened (empty if not). */
    LdString* ld_usb_play_path (const Engine*);
    float ld_usb_play_level (const Engine*, int32_t channel);
    /** A clip the player opened (pointers may be null); false if unknown. */
    bool ld_usb_play_info (const Engine*, uint64_t entry, int32_t* channels, int32_t* rate, int32_t* bits,
                           int64_t* length, bool* rateMismatch);
    /** A WAV file's header; false if it can't be read. */
    bool ld_usb_wav_info (const char* path, size_t len, int32_t* channels, int32_t* rate, int32_t* bits, int64_t* frames);
    /** Any audio file's header (WAV, FLAC, AIFF, MP3; pointers may be null). */
    bool ld_usb_file_info (const char* path, size_t len, int32_t* format, int32_t* channels, int32_t* rate, int32_t* bits,
                           int64_t* frames, int32_t* kbps);
    /** The format and MP3 bit rate of a queue entry once the player opened it. */
    bool ld_usb_play_format (const Engine*, uint64_t entry, int32_t* format, int32_t* kbps);
    int32_t ld_usb_dropouts (const Engine*);
    bool ld_usb_wait_for_disk (const Engine*, int32_t timeoutMs);
    /** The queue: a folder's audio files (kind 0) or a playlist (kind 1). */
    int32_t ld_usb_queue_len (const Engine*);
    uint64_t ld_usb_queue_version (const Engine*);
    bool ld_usb_queue_entry (const Engine*, int32_t index, uint64_t* id, bool* skip, bool* stop);
    LdString* ld_usb_queue_path (const Engine*, int32_t index);
    int32_t ld_usb_queue_index_of (const Engine*, uint64_t id);
    /** The browser's folder: the queue's files (or, with a playlist open, the folder CLOSE returns to). */
    void ld_usb_queue_set_folder (const Engine*, const char* folder, size_t len);
    void ld_usb_queue_refresh (const Engine*);
    /** RENAME moved `from` (a file or folder) to `to`: the queue's entries under it follow. */
    void ld_usb_queue_rename (const Engine*, const char* from, size_t fromLen, const char* to, size_t toLen);
    int32_t ld_usb_queue_kind (const Engine*);
    LdString* ld_usb_queue_playlist_file (const Engine*);
    bool ld_usb_queue_dirty (const Engine*);
    void ld_usb_playlist_new (const Engine*);
    void ld_usb_playlist_close (const Engine*);
    bool ld_usb_playlist_open (const Engine*, const char* path, size_t len, LdString** error);
    bool ld_usb_playlist_save (const Engine*, const char* path, size_t len, LdString** error);
    /** ADD (a folder queue becomes a new playlist): the new entry's id. */
    uint64_t ld_usb_queue_add (const Engine*, const char* path, size_t len);
    int32_t ld_usb_queue_add_all (const Engine*, const char* folder, size_t len);
    bool ld_usb_queue_remove (const Engine*, int32_t index);
    /** UP (-1) / DOWN (+1): the new index or -1. */
    int32_t ld_usb_queue_move (const Engine*, int32_t index, int32_t delta);
    void ld_usb_queue_set_skip (const Engine*, int32_t index, bool skip);
    void ld_usb_queue_set_stop (const Engine*, int32_t index, bool stop);
    void ld_usb_queue_set_stop_all (const Engine*, bool stop);
    void ld_usb_queue_set_repeat (const Engine*, bool repeat);
    bool ld_usb_queue_repeat (const Engine*);

    // ---- Audio files (any thread): the recorders' encoders and decoders, for export and
    // for reading takes as the recorder plays them. format: AudioFileFormat; bits 16, 24
    // or 32 (float, WAV / AIFF); kbps: MP3 bit rate.
    /** Creates (or truncates) the file; null on failure (*error set; may be null; free it). */
    LdAudioWriter* ld_afw_create (const char* path, size_t len, int32_t channels, int32_t rate, int32_t format, int32_t bits,
                                  int32_t kbps, LdString** error);
    bool ld_afw_write (LdAudioWriter*, const float* const* channels, int32_t numChannels, int32_t frames);
    /** Finalizes, closes and frees the writer; the frames written or -1. */
    int64_t ld_afw_finalize (LdAudioWriter*);
    /** Closes, deletes the file and frees the writer. */
    void ld_afw_abort (LdAudioWriter*);
    /** Opens a WAV, FLAC, AIFF or MP3 file (MP3: gapless, as the recorder plays it); null if unreadable. */
    LdAudioReader* ld_afr_open (const char* path, size_t len);
    bool ld_afr_info (const LdAudioReader*, int32_t* format, int32_t* channels, int32_t* rate, int32_t* bits, int64_t* frames,
                      int32_t* kbps);
    /** Reads frames into planar buffers (extra buffers repeat the last channel; zeros outside the file). */
    bool ld_afr_read (LdAudioReader*, int64_t start, float* const* channels, int32_t numChannels, int32_t frames);
    void ld_afr_close (LdAudioReader*);
    /** Why `channels` at `rate` can't be written in the format (an empty string if they can). */
    LdString* ld_audio_format_check (int32_t format, int32_t bits, int32_t kbps, int32_t channels, int32_t rate);

    // Web remote. Start, stop and status: message thread; the screen and input
    // functions: any one thread at a time.
    LdWeb* ld_web_create();
    void ld_web_destroy (LdWeb*);
    /** Port 0 = any free port; pin: 4-8 digits or empty. Restarts if running; false if
        the port could not be bound (see ld_web_status). */
    bool ld_web_start (LdWeb*, int32_t port, const char* pin, size_t pinLen, bool viewOnly);
    void ld_web_stop (LdWeb*);
    bool ld_web_running (LdWeb*);
    /** Bound port, or -1. */
    int32_t ld_web_port (LdWeb*);
    /** Tab-separated lines: "error\tmsg", "client\taddr\twatching\tseconds", "traffic\tbytes\tframes". */
    LdString* ld_web_status (LdWeb*);
    /** Whether any browser watches (snapshot only then). */
    bool ld_web_watched (LdWeb*);
    /** New screen size: all tiles unknown. Returns the generation for ld_web_put_tile. */
    uint32_t ld_web_reset_screen (LdWeb*, int32_t width, int32_t height, int32_t tile);
    /** Writes the candidate tiles whose pixels changed to `changed` (room for `count`); returns how many. */
    size_t ld_web_changed_tiles (LdWeb*, const uint8_t* pixels, int32_t stride, int32_t height, int32_t bpp,
                                 const uint32_t* candidates, size_t count, uint32_t* changed);
    /** A tile's image (format 0 PNG, 1 JPEG); false if `generation` is out of date. */
    bool ld_web_put_tile (LdWeb*, uint32_t generation, uint32_t index, int32_t format, const uint8_t* data, size_t len);
    /** Sends the tiles put since the last call. */
    void ld_web_publish (LdWeb*);
    bool ld_web_take_input (LdWeb*, LdWebInput* out);

    // ABI 38: the X32 OSC server (message thread; destroy it before the engine).
    LdX32* ld_x32_create (const Engine*);
    void ld_x32_destroy (LdX32*);
    /** (Re)starts it as console `name` on UDP `port` (0: any free port); false if the
        port couldn't be bound. */
    bool ld_x32_start (LdX32*, const char* name, size_t nameLen, int32_t port);
    void ld_x32_stop (LdX32*);
    /** Its UDP port, or -1 when it isn't running. */
    int32_t ld_x32_port (const LdX32*);

    // ABI 39: X32 scene files (.scn). What the X32 has and the engine doesn't comes
    // from (and goes to) the running server, or the handle while it's stopped.
    struct LdX32SceneRead
    {
        int32_t applied, skipped; // lines set; lines with paths Sidecar doesn't have
        LdString* name;           // the header's; caller frees
        LdString* note;
    };
    /** The console as an X32 scene file's text, or null if it isn't an X32. */
    LdString* ld_x32_scene_write (const LdX32*, const char* name, size_t nameLen, const char* note, size_t noteLen);
    /** Sets the console from a scene file's text; false if it isn't an X32. */
    bool ld_x32_scene_read (const LdX32*, const char* text, size_t len, LdX32SceneRead* out);
    /** ABI 52: X32 channel presets (.chn): the strip at `strip` ("/ch/01", "/bus/16",
        "/main/st"...) as one, or null (not an X32, not a strip). */
    LdString* ld_x32_channel_write (const LdX32*, const char* strip, size_t stripLen, const char* name, size_t nameLen);
    /** ABI 52: sets the strip at `strip` from a channel preset's text (its source
        stays); false if it isn't an X32 or a strip. `out->note` is null. */
    bool ld_x32_channel_read (const LdX32*, const char* strip, size_t stripLen, const char* text, size_t len, LdX32SceneRead* out);
    /** X32 library presets: kind 1 the effect in the slot at `target` ("/fx/1" to "/fx/8")
        as an effect preset (.efx), kind 2 the routing as a routing preset (.rou, `target`
        ignored); null if it isn't an X32, the kind is unknown or `target` isn't a slot. */
    LdString* ld_x32_library_write (const LdX32*, int32_t kind, const char* target, size_t targetLen, const char* name, size_t nameLen);
    /** Sets that slot or the routing from a library preset's text; false if it isn't an
        X32, the kind is unknown or `target` isn't a slot. `out->note` is null. */
    bool ld_x32_library_read (const LdX32*, int32_t kind, const char* target, size_t targetLen, const char* text, size_t len, LdX32SceneRead* out);
    /** ABI 52: INIT, that strip back to an X32's factory values (its source stays):
        the lines set, -1 if it isn't an X32 or a strip. */
    int32_t ld_x32_channel_init (const LdX32*, const char* strip, size_t stripLen);
    /** ABI 42: runs an OSC command's text from a MIDI SysEx message (the
        framing stripped): the answer to a query (an address alone), else
        null; `set` gets how many values were set, -1 for an unknown address. */
    LdString* ld_x32_sysex (const LdX32*, const char* text, size_t len, int32_t* set);
    /** ABI 48: keeps linked pairs alike after the app changed the engine itself (its
        panel): a change on one side goes to the other, for what /config/linkcfg
        shares; a pair just linked takes its odd strip's values. */
    void ld_x32_follow_links (LdX32*);

    // Remote control of a real X32 (message thread): connect reads the console into the
    // engine (the X32 profile) first and sends nothing that sets a value until then.
    bool ld_x32c_connect (LdX32*, const char* ip, size_t ipLen, int32_t port); // port <= 0: 10023
    void ld_x32c_disconnect (LdX32*);
    int32_t ld_x32c_state (const LdX32*); // 0 offline, 1 connecting, 2 connected, 3 lost
    /** Lines: name, model, firmware, error, then "readDone readTotal sent received"; null when offline. */
    LdString* ld_x32c_info (const LdX32*);

    // ABI 53: the Allen & Heath SQ-5's MIDI (livedaw-sq), over the engine (message
    // thread; destroy it before the engine). Does nothing unless the engine is an SQ-5.
    struct LdSq;
    LdSq* ld_sq_create (const Engine*);
    void ld_sq_destroy (LdSq*);
    void ld_sq_midi_in (LdSq*, const uint8_t* bytes, size_t len);
    /** Queues the console's changes since the last call (the first sends nothing). */
    void ld_sq_midi_poll (LdSq*);
    /** Every value again at the next poll. */
    void ld_sq_midi_resend (LdSq*);
    /** Scene `scene` (1-300) was recalled: its bank and program change go out. */
    void ld_sq_scene_recalled (LdSq*, int32_t scene);
    /** The next message into `out` (3 bytes are enough): its length, 0 for none. */
    int32_t ld_sq_midi_out (LdSq*, uint8_t* out, size_t max);
    /** The next scene the MIDI asks to recall (1-300), 0 for none. */
    int32_t ld_sq_scene_request (LdSq*);
    /** The MIDI channel (0-15) and the NRPN fader law (audio: Audio Taper). */
    void ld_sq_set_setup (LdSq*, int32_t channel, bool audio);
    /** The next Soft Key note: key + 1 (1-8) pressed, -(key + 1) released, 0 for none. */
    int32_t ld_sq_soft_key (LdSq*);
    /** Bus Config: n of the twelve mixes are Groups (0-12). */
    void ld_sq_set_groups (LdSq*, int32_t n);

    // The DM2000's MIDI (livedaw-dm2000), over the engine (message thread; destroy it
    // before the engine). Does nothing unless the engine is a DM2000.
    struct LdDm2000;
    LdDm2000* ld_dm2000_create (const Engine*);
    void ld_dm2000_destroy (LdDm2000*);
    void ld_dm2000_midi_in (LdDm2000*, const uint8_t* bytes, size_t len);
    /** Queues the console's changes since the last call and running meter data (every 50 ms). */
    void ld_dm2000_midi_poll (LdDm2000*);
    /** Every value again at the next poll. */
    void ld_dm2000_midi_resend (LdDm2000*);
    /** Scene `scene` (0-99) was recalled: its program change goes out. */
    void ld_dm2000_scene_recalled (LdDm2000*, int32_t scene);
    /** An MMC command goes out. */
    void ld_dm2000_mmc (LdDm2000*, uint8_t command);
    /** The next message into `out`: its length, 0 for none, minus the size it needs if `max` is short. */
    int32_t ld_dm2000_midi_out (LdDm2000*, uint8_t* out, size_t max);
    /** What the MIDI asks of the app: `kind` 0 recall scene `value`, 1 store, 2 a Key Remote key
        (address bytes H M L, bit 24 pressed). False when there is none. */
    bool ld_dm2000_event (LdDm2000*, int32_t* kind, int32_t* value);
    /** MIDI SETUP (28 bytes: Rx and Tx channels, the Tx, Rx, OMNI, ECHO of each of six kinds, NRPN, FADER LOW). */
    void ld_dm2000_get_setup (const LdDm2000*, uint8_t* out);
    void ld_dm2000_set_setup (LdDm2000*, const uint8_t* bytes);
    /** The program change table: 128 scene numbers (100 no assign). */
    void ld_dm2000_get_pc_table (const LdDm2000*, uint8_t* out);
    void ld_dm2000_set_pc_table (LdDm2000*, const uint8_t* bytes);
    /** The initial Control Change table (Owner's Manual pp.353-368): Control Change `cc` (0-119) of
        table `table` (0-15, a MIDI channel) as kind * 256 + target (kind 1 FADER H, 2 FADER L, 3 ON,
        4 PAN, 5 EQ ATT H, 6 EQ ATT L, 7 EQ ON; target 0-95 INPUT, 96-103 BUS, 104-115 AUX, 116-119
        MATRIX, 120 STEREO); 0 for none. */
    int32_t ld_dm2000_cc_initial (int32_t table, int32_t cc);
    /** Bulk dumps (p.220; Appendix C 13.3) in Sidecar's own layout inside Yamaha's frame. ld_dm2000_event's
        kind 3 asks for the app's data (value: the type's letter * 65536 + its number; `m` a scene 1-99,
        256 the edit buffer), answered with ld_dm2000_send_dump (reply); kind 4 is such a dump in whole,
        its data from ld_dm2000_take_dump (its length, 0 none, minus its length if `max` is too small).
        send_dump answers on the Rx channel (reply) or sends on the Tx channel: how many packets (0: too
        big). bulk_transmit sends the MIDI's own (`S` setup, `P` program change table, `a` the current
        Automix, number 256) on the Tx channel; bulk_request asks for a dump. memory_version counts the
        changes MIDI made to the setup and the program change table, for the host to keep them. */
    int32_t ld_dm2000_take_dump (LdDm2000*, uint8_t* out, size_t max);
    int32_t ld_dm2000_send_dump (LdDm2000*, uint8_t kind, int32_t number, const uint8_t* data, size_t len, bool reply);
    int32_t ld_dm2000_bulk_transmit (LdDm2000*, uint8_t kind, int32_t number);
    void ld_dm2000_bulk_request (LdDm2000*, uint8_t kind, int32_t number);
    uint64_t ld_dm2000_memory_version (const LdDm2000*);

    // The DM2000's Automix (livedaw_dm2000::automix): the takes of the Input Channels' faders,
    // ONs, pans, AUX sends and their ONs, and EQ (message thread). Attached to an engine it runs on
    // its Input Channels and keeps itself in the engine's console data (the show's); unattached,
    // each tick is handed the faders and ONs. New functions only, not an ABI bump.
    struct LdDm2000Automix;
    LdDm2000Automix* ld_dm2000_automix_create();
    void ld_dm2000_automix_destroy (LdDm2000Automix*);
    /** Runs on `engine`'s Input Channels from now on (it outlives the handle), kept in its console
        data: what that holds is read now. */
    void ld_dm2000_automix_attach (LdDm2000Automix*, const Engine* engine);
    /** Runs the clock to `now` on the attached engine: plays what is due, records the punched-in
        lanes. True when it set any. */
    bool ld_dm2000_automix_run (LdDm2000Automix*, double now);
    /** Edit Safe of Input Channel `channel` (0-95); setting it (-1: every channel) is refused, false,
        while a take records. */
    bool ld_dm2000_automix_safe (const LdDm2000Automix*, int32_t channel);
    bool ld_dm2000_automix_set_safe (LdDm2000Automix*, int32_t channel, bool safe);
    /** While running, the existing data's fader level (dB) of Input Channel `channel` (NaN: none),
        and whether its fader records now (the Fader Edit page's arrows). */
    float ld_dm2000_automix_existing (const LdDm2000Automix*, int32_t channel);
    bool ld_dm2000_automix_recording (const LdDm2000Automix*, int32_t channel);
    /** Key `key` pressed at `now` (seconds, a steady clock): 0 ENABLE, 1 REC, 2 RUN, 3 CLEAR, 4 ABORT/UNDO,
        5 SCENE CLOCK, 6 OVERWRITE FADER, 7 OVERWRITE ON, 8 AUTO-REC, 9 TOUCH, 10 LATCH, 11 [TOUCH SENSE],
        12 RELATIVE, 13 ABSOLUTE, 14 RETURN, 15 TAKEOVER, 16 OVERWRITE PAN, 17 AUX, 18 AUX ON, 19 EQ,
        20 UPDATE TO END, 21 PLAY, 22 STOP, 23 NEW, 24 INSERT (again: the values put in), 25 MOTOR,
        26 the surface's [RETURN] (OFF, RETURN, TAKEOVER). REC from stop is Record-Ready: PLAY (or
        timecode coming in) starts the take. */
    void ld_dm2000_automix_press (LdDm2000Automix*, int32_t key, double now);
    bool ld_dm2000_automix_is (const LdDm2000Automix*, int32_t key);
    /** Input Channel `channel`'s (0-95) fader knob held or let go (Touch Sense). */
    void ld_dm2000_automix_hold (LdDm2000Automix*, int32_t channel, bool held);
    /** Runs the clock to `now`: `faders` (dB) and `ons` (0 off) are the first `n` Input Channels';
        what playback sets is written back. True when it set any. */
    bool ld_dm2000_automix_tick (LdDm2000Automix*, double now, float* faders, uint8_t* ons, size_t n);
    /** A scene was recalled at `now` (the last one again: ld_dm2000_automix_recalled says which):
        with SCENE CLOCK the clock starts again. */
    void ld_dm2000_automix_scene_recalled (LdDm2000Automix*, double now);
    int32_t ld_dm2000_automix_events (const LdDm2000Automix*);
    /** The pass's position: the timecode (less OFFSET) it last ran at, seconds. */
    double ld_dm2000_automix_time (const LdDm2000Automix*);
    /** RETURN's TIME, 0.0-30.0 seconds in 0.1 steps. */
    float ld_dm2000_automix_return_time (const LdDm2000Automix*);
    void ld_dm2000_automix_set_return_time (LdDm2000Automix*, float seconds);
    /** How key `key` shows: 0 off, 1 lit, 2 flashing (REC in Record-Ready and Insert mode, [RETURN] for TAKEOVER). */
    int32_t ld_dm2000_automix_lit (const LdDm2000Automix*, int32_t key);
    /** Input Channel `channel`'s strip [AUTO] (p.199): arms it in Record-Ready, punches it in or out
        while recording, turns its playback on or off otherwise. Its lamp: 0 off, 1 green, 2 orange
        (armed), 3 red (recording), 4 red flashing (TAKEOVER under way). */
    void ld_dm2000_automix_press_auto (LdDm2000Automix*, int32_t channel);
    int32_t ld_dm2000_automix_auto_lamp (const LdDm2000Automix*, int32_t channel);
    /** MTC (quarter and full frames) or MIDI Clock (F8, FA, FB, FC, F2) received at `now`: true if it was. */
    bool ld_dm2000_automix_midi_in (LdDm2000Automix*, const uint8_t* data, size_t len, double now);
    /** The recorder's play position for TIME REFERENCE RECORDER (Sidecar's), NaN while stopped. */
    void ld_dm2000_automix_recorder_at (LdDm2000Automix*, double position, double now);
    /** A recall at `now`: `kind` 0 scene (`number` 0-99), 1 CH, 2 gate, 3 comp, 4 EQ library (on Input
        Channel `strip`), 5 effects library (processor `strip`); `by_playback` when a cue asked for it.
        Kept while a take records. take_cue gives the recalls playback asks for, one a call. */
    void ld_dm2000_automix_recalled (LdDm2000Automix*, int32_t kind, int32_t number, int32_t strip, double now, bool by_playback);
    bool ld_dm2000_automix_take_cue (LdDm2000Automix*, int32_t* kind, int32_t* number, int32_t* strip);
    /** The TIME CODE counter at `now`, and a position (IN, OUT, a capture) as the counters write it
        ("hh:mm:ss.ff", MIDI Clock's "bar:beat:clock"). Free with ld_string_free. */
    LdString* ld_dm2000_automix_counter (const LdDm2000Automix*, double now);
    LdString* ld_dm2000_automix_time_text (const LdDm2000Automix*, double seconds);
    /** Settings by number: 0 TIME REFERENCE (0 INTERNAL, 1 SMPTE, 2 MIDI CLOCK, 3 MTC, 4 MIDI, 5 RECORDER),
        1 FRAMES (0 30, 1 30D, 2 29.97, 3 29.97D, 4 25, 5 24), 2 INT START TIME, 3 OFFSET (seconds),
        4 Receive Full Frame Message, 5 Drop Out Time (seconds), 6 Mix Update Confirmation, 7 Copy
        Initial Fader, 8 Auto Inc TC Capture, 9 Clear Edit Channel after REC, 10 Timecode Display
        Relative, 11 the Capture memory chosen (0-7), 12-19 Capture memories 1-8 (seconds). */
    double ld_dm2000_automix_setting (const LdDm2000Automix*, int32_t which);
    void ld_dm2000_automix_set_setting (LdDm2000Automix*, int32_t which, double value);
    /** The Time Signature map (p.202): entry `index`; setting one past the last adds it, `beats` 0 removes it. */
    bool ld_dm2000_automix_signature (const LdDm2000Automix*, int32_t index, int32_t* bar, int32_t* beats, int32_t* note);
    bool ld_dm2000_automix_set_signature (LdDm2000Automix*, int32_t index, int32_t bar, int32_t beats, int32_t note);
    /** The 16 memories (p.173): the title of `memory` (-1 the current Automix; free with ld_string_free);
        `op` 0 STORE as `title`, 1 RECALL, 2 CLEAR, 3 PROTECT on, 4 off, 5 its title, 6 the current
        one's title (false when refused); state bit 0 stored, bit 1 protected; bytes of a memory, -1 the
        current Automix, -2 the undo buffer, -3 FREE, -4 the whole. */
    LdString* ld_dm2000_automix_title (const LdDm2000Automix*, int32_t memory);
    bool ld_dm2000_automix_memory (LdDm2000Automix*, int32_t op, int32_t memory, const uint8_t* title, size_t len);
    int32_t ld_dm2000_automix_memory_state (const LdDm2000Automix*, int32_t memory);
    int64_t ld_dm2000_automix_bytes (const LdDm2000Automix*, int32_t which);
    /** INSERT (p.203): `op` 0 into Insert mode between `from` and `to`, 1 out of it; its range while in it. */
    bool ld_dm2000_automix_insert (LdDm2000Automix*, int32_t op, double from, double to);
    bool ld_dm2000_automix_insert_range (const LdDm2000Automix*, double* from, double* to);
    /** Mix Update Confirmation: whether a stop asks to keep the take; the answer. */
    bool ld_dm2000_automix_asking (const LdDm2000Automix*);
    void ld_dm2000_automix_answer (LdDm2000Automix*, bool keep);
    /** The Event Job (p.209): `kind` 0 ERASE, 1 COPY, 2 MOVE/MERGE, 3 TRIM; `channels` 96 Input Channels
        (non-zero picked); `params` the PARAMETERS window's 41: 0 FADER, 1 ON, 2 PAN, 3 EQ, 4-7 LIB CH,
        GATE, COMP, EQ, 8 SCENE, 9-16 FX LIB 1-8, 17-28 AUX 1-12, 29-40 AUX ON 1-12; `times` IN, OUT,
        TIME (destination), TRIM IN, TRIM OUT; `source` -1 CURRENT or a memory; TRIM's LEVEL in dB. */
    bool ld_dm2000_automix_run_job (LdDm2000Automix*, int32_t kind, const uint8_t* channels, const uint8_t* params,
                                    const double* times, int32_t source, int32_t dest_channel, float trim_db);
    /** The Event Edit list (p.213) of `filter` (0 SCENE/LIB, 1 FADER, 2 ON, 3 PAN, 4 EQ-ON, 5 EQ-FREQ, 6 EQ-Q,
        7 EQ-GAIN, 8 AUX, 9 AUX ON), of Input Channel `channel` (-1 all): its length; a row's column
        (0 TIME CODE, 1 CH, 2 AUX/BAND/recall, 3 value; free with ld_string_free); a column stepped (TIME
        by frames), giving the row it is then at; `op` 0 DUPLICATE, 1 DELETE, 2 INSERT at `t` on Input
        Channel `at_channel`, 3 the row nearest `t` (SYNC, LOCATE): the row to show (-1 none). */
    int32_t ld_dm2000_automix_event_count (const LdDm2000Automix*, int32_t filter, int32_t channel);
    LdString* ld_dm2000_automix_event_text (const LdDm2000Automix*, int32_t filter, int32_t channel, int32_t row, int32_t column);
    int32_t ld_dm2000_automix_event_nudge (LdDm2000Automix*, int32_t filter, int32_t channel, int32_t row, int32_t column, int32_t steps);
    int32_t ld_dm2000_automix_event_op (LdDm2000Automix*, int32_t filter, int32_t channel, int32_t row, int32_t op, double t,
                                        int32_t at_channel);
    /** CAPTURE (p.214): the timecode now into the Capture memory chosen (then the next, with Auto Inc). */
    void ld_dm2000_automix_capture (LdDm2000Automix*, double now);

    // Allen & Heath MIDI over TCP (livedaw-ahmidi): the dLive's and SQ-5's, with the
    // console's profile naming it (RemotesC::network bit 16). Background threads; destroy
    // it before the engine.
    struct LdAhMidi;
    LdAhMidi* ld_ahmidi_create (const Engine*);
    void ld_ahmidi_destroy (LdAhMidi*);
    /** Listens on TCP `mixrack` (51325; the SQ's too) and `surface` (51328, a dLive's):
        -1 doesn't, 0 takes any free port. False if a port couldn't be bound. */
    bool ld_ahmidi_start (LdAhMidi*, int32_t mixrack, int32_t surface);
    void ld_ahmidi_stop (LdAhMidi*);
    /** The port it listens on (0 the MixRack's, 1 the Surface's), -1 for none. */
    int32_t ld_ahmidi_port (const LdAhMidi*, int32_t which);
    int32_t ld_ahmidi_clients (const LdAhMidi*);
    /** The MIDI channel from 0 (a dLive's N, at most 11), the SQ's NRPN fader law. */
    void ld_ahmidi_set_setup (LdAhMidi*, int32_t channel, bool audioTaper);
    /** The next scene (from 1) a client asked to recall, 0 for none. */
    int32_t ld_ahmidi_take_scene (LdAhMidi*);
    /** The next cue a dLive Surface client asked to recall, by its Surface Recall ID (0-1999); -1 for none. */
    int32_t ld_ahmidi_take_cue (LdAhMidi*);
    /** Scene `scene` (from 1) was recalled: the clients are told, not the one that asked. */
    void ld_ahmidi_scene_recalled (LdAhMidi*, int32_t scene);

    // ABI 44: the ProMix 01 (livedaw-promix): its own state, program libraries and
    // MIDI over the engine (message thread; destroy it before the engine). Every
    // call does nothing (or answers none) while the engine isn't a ProMix 01.
    LdProMix* ld_promix_create (const Engine*);
    void ld_promix_destroy (LdProMix*);
    /** One received MIDI message: a channel message, or a SysEx from F0 to F7. */
    void ld_promix_midi_in (LdProMix*, const uint8_t* bytes, size_t len);
    /** Queues the console's changes as control changes (the first call sends none). */
    void ld_promix_midi_poll (LdProMix*);
    /** The next poll sends every value. */
    void ld_promix_midi_resend (LdProMix*);
    /** ABI 48: MEMORY CONTROL CHANGE OUT: the Edit Buffer's control changes for the
        data types in `mask` (bit 0 ON/OFF, 1 LEVEL, 2 EQ, 3 COMP, 4 PAN, 5 SEND,
        6 EFFECT, 7 OTHERS), queued to send. */
    void ld_promix_memory_cc_out (LdProMix*, uint32_t mask);
    /** ABI 48: LOCAL OFF: a fader (0-15) moved to `value` (0-127) goes out as its
        control change; a channel's [SEL] (0-15) as program change `ch`. */
    void ld_promix_local_fader (LdProMix*, int32_t fader, int32_t value);
    void ld_promix_local_select (LdProMix*, int32_t ch);
    /** ABI 48: BAL ADJ: the fader groups let go while on. */
    bool ld_promix_bal_adj (const LdProMix*);
    void ld_promix_set_bal_adj (LdProMix*, bool on);
    /** CUE from the panel: `strip` the selected strip (0-21: CH1-16, ST IN, RTN1-2,
        SEND3-4, ST OUT; -1 no panel drives CUE, the solos are left alone), `view` the
        function shown (0 another, 1 CUE, 2 GROUP); the engine's solos follow the CUE
        mode (MIX, LAST CUE, ST FIX; GROUP's group CUE) from then on. */
    void ld_promix_set_cue_view (LdProMix*, int32_t strip, int32_t view);
    /** BULK DUMP/REQUEST from the panel: `request` false a dump, true a request, of
        data type `kind` (0 ALL, 1 SCENE, 2 EDIT BUFFER, 3 SETUP MEMORY, 4 CONTROL,
        5 PROGRAM), SCENE's memories `from` to `to` (1-50); false while BULK Tx is off. */
    bool ld_promix_bulk (LdProMix*, bool request, int32_t kind, int32_t from, int32_t to);
    /** RESET of PROGRAM CHANGE ASSIGN (`which` 0) or CONTROL CHANGE ASSIGN (1). */
    void ld_promix_reset_table (LdProMix*, int32_t which);
    /** MEMORY CONTROL CHANGE OUT of the Edit Buffer (`bytes` null) or of a scene memory's
        bytes (`ld_promix_show_scene_bytes`'): the data types in `mask`, queued. 0 sent,
        1 CONTROL Tx off, 2 a parameter without a control change ("Parameter not
        assigned.", nothing sent), 3 nothing to send. */
    int32_t ld_promix_cc_out (LdProMix*, const uint8_t* bytes, size_t len, uint32_t mask);
    /** The type of effect slot `target` (`kind` 0) or processor `target` (1) as a NAME
        page shows it in brackets (a preset's name); null for none (the EQ). Caller frees. */
    LdString* ld_promix_program_type (LdProMix*, int32_t kind, int32_t target);
    /** The Setup Memory's panel settings: LOCAL ON/OFF (OFF true; ON at power on),
        LOCAL OFF's fader levels (0-127, set without sending), MEMORY CONTROL CHANGE
        OUT's memory (0 Edit Buffer, 1-50) << 8 | its data types. */
    bool ld_promix_local_off (const LdProMix*);
    void ld_promix_set_local_off (LdProMix*, bool off);
    int32_t ld_promix_local_level (const LdProMix*, int32_t fader);
    void ld_promix_set_local_level (LdProMix*, int32_t fader, int32_t value);
    int32_t ld_promix_cc_out_settings (const LdProMix*);
    void ld_promix_set_cc_out_settings (LdProMix*, int32_t memory, int32_t mask);
    /** The Backup Memory (Sidecar's 72 bytes: MEMORY PROTECT 01-25 and 26-50, the
        memory shown, PEAK HOLD, the 20 EQ strips' current EQ programs, 0x7f none):
        copied into `out` (at most `max`), its count; and set (too short: nothing). */
    int32_t ld_promix_backup (const LdProMix*, uint8_t* out, size_t max);
    void ld_promix_set_backup (LdProMix*, const uint8_t* data, size_t len);
    /** Bumped when received MIDI, a RESET or an initialization changes the setup, the
        tables or the panel's settings: the host saves them again. */
    uint64_t ld_promix_memory_version (const LdProMix*);
    /** Initialization: the user programs, both tables and the Edit Buffer (scene 00) as
        new, Local ON; the MIDI setup stays. The scene memories are the host's. */
    void ld_promix_initialize (LdProMix*);
    /** Scene `scene` (0-50, 0 scene 00) was recalled: its program change goes out. */
    void ld_promix_scene_recalled (LdProMix*, int32_t scene);
    /** The next message to send: its length, 0 for none, minus its length if `max` is too small. */
    int32_t ld_promix_midi_out (LdProMix*, uint8_t* out, size_t max);
    struct LdProMixEvent
    {
        int32_t kind; // 0 recall scene `value` (0-50), 1 request for scene `value`'s dump,
                      // 2 dump of scene `value` (`size` bytes), 3 Key Remote button `value`,
                      // 4 a Memory Control Change Out request for scene `value`
        int32_t value, data, size;
    };
    bool ld_promix_event (LdProMix*, LdProMixEvent* out, uint8_t* bytes, size_t max);
    /** The Edit Buffer as scene bytes (408); how many were written. */
    int32_t ld_promix_scene_bytes (LdProMix*, uint8_t* out, size_t max);
    void ld_promix_load_scene_bytes (LdProMix*, const uint8_t* data, size_t len);
    /** Queues a bulk dump of scene `scene` (1-50) holding `data`. */
    void ld_promix_send_scene_dump (LdProMix*, int32_t scene, const uint8_t* data, size_t len);
    /** ABI 50: scene memory `scene` (1-50, the show's scene `scene - 1`) as scene bytes,
        without recalling it; how many were written (0: no such scene, or no mix in it). */
    int32_t ld_promix_show_scene_bytes (LdProMix*, Show*, int32_t scene, uint8_t* out, size_t max);
    /** ABI 50: stores scene bytes into scene memory `scene` without recalling it (its
        plugins kept; missing scenes up to it added as "SCENE nn"). */
    bool ld_promix_store_scene_bytes (LdProMix*, Show*, int32_t scene, const uint8_t* data, size_t len);
    struct LdProMixSetup
    {
        int32_t txChannel, rxChannel;  // 0-15
        uint8_t switches[3][4];        // program, control, bulk: TX, RX, OMNI, ECHO
        uint8_t registerMode, interval; // interval in 100 ms
    };
    void ld_promix_get_setup (const LdProMix*, LdProMixSetup* out);
    void ld_promix_set_setup (LdProMix*, const LdProMixSetup*);
    /** Parameter `n` (0-530, the CC table's): its internal value (-1 none), its
        number of values, set as the panel does, its name (caller frees). */
    int32_t ld_promix_param (LdProMix*, int32_t n);
    int32_t ld_promix_param_steps (LdProMix*, int32_t n);
    void ld_promix_set_param (LdProMix*, int32_t n, int32_t value);
    LdString* ld_promix_param_name (int32_t n);
    /** Parameter `n`'s value as the ProMix's LCD shows it ("+3dB", "L12", "ON"...),
        and its short label there ("CH3", "LOW F", "THRESHOLD"). */
    LdString* ld_promix_param_text (LdProMix*, int32_t n);
    LdString* ld_promix_param_label (LdProMix*, int32_t n);
    /** Parameter `n`'s value `value` as the LCD would show it (a choice waiting for ENTER). */
    LdString* ld_promix_value_text (LdProMix*, int32_t n, int32_t value);
    /** Program `n`'s name in library `kind` (0 effects 1-40, 1 dynamics 1-20, 2 EQ
        1-50; 0-based), null past its end; an EQ program recalled onto EQ strip
        `strip` (0-15 CH, 16 ST IN, 17-18 RTN, 19 ST OUT). */
    LdString* ld_promix_program_name (const LdProMix*, int32_t kind, int32_t n);
    void ld_promix_recall_eq (LdProMix*, int32_t strip, int32_t n);
    /** ABI 47: STORE: what's on `target` (effect slot, processor, EQ strip) as user
        program `n` of library `kind` (effects 30-39, dynamics 10-19, EQ 30-49),
        named; whether it was stored. The user programs as text, for the host
        to keep (the console's memory, not a scene's), and back. */
    bool ld_promix_store_program (LdProMix*, int32_t kind, int32_t n, int32_t target, const char* name, size_t len);
    LdString* ld_promix_library_text (const LdProMix*);
    /** ABI 47: PROGRAM CHANGE ASSIGN: the scene program `pc` (0-127) recalls (-1 none), and setting it. */
    int32_t ld_promix_pc_scene (const LdProMix*, int32_t pc);
    void ld_promix_set_pc_scene (LdProMix*, int32_t pc, int32_t scene);
    /** ABI 47: CONTROL CHANGE ASSIGN: parameter `n`'s controller as bank << 8 | cc (-1 none), and setting it. */
    int32_t ld_promix_cc_of (const LdProMix*, int32_t n);
    void ld_promix_set_cc (LdProMix*, int32_t n, int32_t code);
    void ld_promix_set_library_text (LdProMix*, const char* text, size_t len);
    /** The console's own state as text (pairs, groups, processors...), and back. */
    LdString* ld_promix_state_text (LdProMix*);
    void ld_promix_set_state_text (LdProMix*, const char* text, size_t len);
    /** Recalls scene 00, the initial data: every mix setting as a new ProMix 01 has it. */
    void ld_promix_recall_initial (LdProMix*);

    // ABI 46: the 02R (livedaw-02r): its own state, libraries and MIDI over the
    // engine. Message thread; destroy it before the engine. Every call does
    // nothing (or answers none) while the engine isn't an 02R. Its values are its
    // edit buffer's bytes at Sidecar's addresses (0-2015, livedaw_02r::params).
    LdY02R* ld_y02r_create (const Engine*);
    void ld_y02r_destroy (LdY02R*);
    /** One received message (a channel message, or a whole SysEx F0..F7). */
    void ld_y02r_midi_in (LdY02R*, const uint8_t* bytes, size_t len);
    /** Queues the console's changes since the last call (the first sends nothing). */
    void ld_y02r_midi_poll (LdY02R*);
    /** Scene `scene` (0-96) was recalled: its program change goes out. */
    void ld_y02r_scene_recalled (LdY02R*, int32_t scene);
    /** ABI 52: around a scene recall (ld_show_recall_scene): before, the fader recall
        safe and fade times become the show's fader recall (a safe fader keeps its
        level, a fader with a fade time glides); after, they are put back as they
        were (the scene's console state would bring its own). Nothing unless an 02R. */
    void ld_y02r_before_recall (LdY02R*, Show*);
    void ld_y02r_after_recall (LdY02R*);
    /** The next message to send: its length, 0 for none, minus its length if `max` is too small. */
    int32_t ld_y02r_midi_out (LdY02R*, uint8_t* out, size_t max);
    struct LdY02REvent
    {
        int32_t kind; // 0 recall scene `value` (1-96), 1 store into it (a link message's
                      // `title`, else ""), 2 request for its dump, 3 dump of it (`size` bytes,
                      // `title`), 4 key remote `value` (`data` on), 5 encoder `value` by `data`
                      // steps, 6 recall the scene UNDO (a link message)
        int32_t value, data, size;
        char title[17];
    };
    bool ld_y02r_event (LdY02R*, LdY02REvent* out, uint8_t* bytes, size_t max);
    /** The edit buffer as scene bytes (2016); how many were written. */
    int32_t ld_y02r_scene_bytes (LdY02R*, uint8_t* out, size_t max);
    void ld_y02r_load_scene_bytes (LdY02R*, const uint8_t* data, size_t len);
    /** Scene memory `scene` (1-96, the show's scene `scene - 1`) as scene bytes,
        without recalling it; how many were written (0: none, or no mix in it). */
    int32_t ld_y02r_show_scene_bytes (LdY02R*, Show*, int32_t scene, uint8_t* out, size_t max);
    /** MIDI 3/5's BULK DUMP or BULK REQUEST of type `kind` (a dump's letter: 'M'
        scenes, 'Q' 'Y' 'E' the EQ, dynamics, effects programs, 'H' the channel
        programs, 'A' the automix memories, 'S' setup, 'P' the program change
        table, 'C' the CC table), `number` (-1: all); how many queued. */
    int32_t ld_y02r_bulk (LdY02R*, int32_t kind, int32_t number, bool request);
    /** The preferences the MIDI follows: 1 Tx 02R Link Message, 2 Rx 02R Link
        Message, 4 Compact Automix Bulk, 8 Compact Scene Bulk, 16 Transmit Key Remote. */
    void ld_y02r_set_midi_flags (LdY02R*, uint32_t flags);
    /** Scene memory `scene` (0-96, 97 the scene UNDO) recalled on the panel, or
        (`stored`, 1-96) stored titled: its 02R link message (while Tx is on). */
    void ld_y02r_link_scene (LdY02R*, int32_t scene, bool stored, const char* title, size_t len);
    /** Queues a bulk dump of scene `scene` (1-96) titled `title`, holding `data`. */
    void ld_y02r_send_scene_dump (LdY02R*, int32_t scene, const char* title, size_t titleLen, const uint8_t* data,
                                  size_t len);
    struct LdY02RSetup
    {
        int32_t channel;     // 0-15
        uint8_t switches[7]; // PC RX, TX, OMNI, ECHO; PARAM RX, TX; CC RX
    };
    void ld_y02r_get_setup (const LdY02R*, LdY02RSetup* out);
    void ld_y02r_set_setup (LdY02R*, const LdY02RSetup*);
    /** The edit buffer's byte at address `a` (-1 none); set as the console's
        control does (`panel`: its fader and mute groups and gangs follow); its name. */
    int32_t ld_y02r_get (LdY02R*, int32_t a);
    void ld_y02r_set (LdY02R*, int32_t a, int32_t value, bool panel);
    LdString* ld_y02r_address_name (int32_t a);
    /** Library `kind` (0 EQ, 1 dynamics, 2 effects) program `n`'s title (caller
        frees; "" empty); recalled onto strip `strip` (the edit buffer's numbering)
        or Effect `strip` (0-1); false if nothing was. */
    LdString* ld_y02r_program_name (const LdY02R*, int32_t kind, int32_t n);
    bool ld_y02r_recall (LdY02R*, int32_t kind, int32_t n, int32_t strip);
    /** ABI 47: STORE what's on strip `strip` (or Effect `strip`) as program `n`
        of library `kind`, titled; false for a read-only preset. The user programs
        as text (the console's memory: the host keeps it), and back. */
    bool ld_y02r_store (LdY02R*, int32_t kind, int32_t n, int32_t strip, const char* name, size_t len);
    LdString* ld_y02r_library_text (const LdY02R*);
    /** ABI 49: library `kind` 3 is the channel library (programs 0-63, 64 its UNDO,
        named "U:..."): recall and store work an input strip's settings. Clearing a
        channel program puts it in the UNDO; false if it held none. */
    bool ld_y02r_clear_channel (LdY02R*, int32_t n);
    /** Program 128 of libraries 0-2 is their UNDO ("U:..."): a recall or store puts
        what was there in it. Clearing user program `n` of library `kind` (0-3) puts
        it in the UNDO; false for a preset or an empty one. Program `n` (128 the UNDO)
        of libraries 0-2 as "TOKEN v1 v2 ..." (caller frees; "" none). */
    bool ld_y02r_clear_program (LdY02R*, int32_t kind, int32_t n);
    LdString* ld_y02r_program_values (const LdY02R*, int32_t kind, int32_t n);
    /** ABI 47: Program Change Assign: the scene program `pc` (0-127) recalls (-1 none), and setting it. */
    int32_t ld_y02r_pc_scene (const LdY02R*, int32_t pc);
    void ld_y02r_set_pc_scene (LdY02R*, int32_t pc, int32_t scene);
    /** ABI 47: Control Change Assign: controller `cc`'s target (kind | extra << 3, strip << 8; 0 none), and setting it. */
    int32_t ld_y02r_cc_target (const LdY02R*, int32_t cc);
    void ld_y02r_set_cc_target (LdY02R*, int32_t cc, int32_t code);
    /* MIDI 4/5's INITIALIZE: the map preset `which` (0 Programmable Mixer 01, 1 02R, 2 03D). */
    void ld_y02r_cc_preset (LdY02R*, int32_t which);
    /* MIDI 5/5's REMOTE r (0-3): on, configuration (0 BUS/AUX MASTER, 1 MMC, 2 Programmable
       Mixer 01, 3 02R, 4 03D, 5 GM, 6 XG, 7 ProR3, 8 REV500, 9 DAW), MIDI channel 0-15, MMC
       device number, the GM page's controller. */
    void ld_y02r_remote_set (LdY02R*, int32_t r, bool on, int32_t config, int32_t channel, int32_t device, int32_t gmCc);
    /* A panel control while REMOTE r has the panel: kind 0 fader, 1 encoder (to value 0-127),
       2 a fader's ON, 3 an encoder's ON (pressed); false if the remote doesn't take it.
       An automix take keeps it as a cue of kind 5 (the remote its channel, the control's
       kind * 32 + i times 128 plus the value its number); ld_y02r_automix_tick sends those due. */
    bool ld_y02r_remote_operate (LdY02R*, int32_t r, int32_t kind, int32_t i, int32_t value);
    /* What that control shows (0-127, an ON's 1 or 0); -1 if the remote doesn't take it. */
    int32_t ld_y02r_remote_value (const LdY02R*, int32_t r, int32_t kind, int32_t i);
    /* REMOTE r's settings into out[5] (on, configuration, MIDI channel, MMC device, GM
       controller) as the console's state has them: scenes and shows keep them. */
    bool ld_y02r_remote_get (LdY02R*, int32_t r, int32_t* out);
    /* REMOTE r's RCL (program change pgm 0-127) or, pgm -1, its CONNECT. */
    void ld_y02r_remote_send (LdY02R*, int32_t r, int32_t pgm);
    void ld_y02r_set_library_text (LdY02R*, const char* text, size_t len);
    /** Recalls scene 0, the initial data. */
    void ld_y02r_recall_initial (LdY02R*);
    /** The console's own state value `what` number `i` (livedaw_02r::panel::What:
        0 pair, 1 aux pair, 2 bus pair, 3 gang, 4 fader group, 5 mute group, 6
        group on, 7 direct, 8 key in, 9 ST link, 10 IN, 11 recall safe, 12 its
        enable, 13 fade time, 14-17 the oscillator's on, level, wave, assign); -1
        none. Set as the panel does. */
    int32_t ld_y02r_state (LdY02R*, int32_t what, int32_t i);
    void ld_y02r_set_state (LdY02R*, int32_t what, int32_t i, int32_t value);
    /** The console's own state as text (pairs, groups, keys...), and back. */
    LdString* ld_y02r_state_text (LdY02R*);
    void ld_y02r_set_state_text (LdY02R*, const char* text, size_t len);
    /** The strip panel fader `n` (0-20) moves, in the edit buffer's numbering. */
    int32_t ld_y02r_panel_fader_strip (int32_t n);

    // The 02R's AUTOMIX (livedaw_02r::automix, V2 MAN pp.137-156): its takes,
    // transport, clocks, memories and editors, held by the LdY02R; the show keeps
    // it (ld_engine's console data, <ConsoleData>). New functions only.
    /** A key (automix::Key: 0 AUTO REC, 1 REC, 2 PLAY, 3 STOP, 4 ABORT, 5 ENABLE,
        6-10 Overwrite FADER, CH ON, PAN, EQ, SURROUND, 11 END, 12 RET, 13 ABSOLUTE,
        14 RELATIVE, 15 UNDO, 16 NEW, 17 MOTOR) pressed; how it shows (0 off, 1 on, 2 flashing). */
    void ld_y02r_automix_press (LdY02R*, int32_t key);
    int32_t ld_y02r_automix_lit (LdY02R*, int32_t key);
    /** Runs it to now: a scene memory (0-96) for the host to recall (then call again), or -1. */
    int32_t ld_y02r_automix_tick (LdY02R*);
    /** A scene memory recalled on the console (a take keeps it), or stored (NEW starts with it). */
    void ld_y02r_automix_scene (LdY02R*, int32_t scene, bool stored);
    /** [SEL] of automix channel `ch` (0-37 the channels, EFF1-2; 38 STEREO): arms it or drops
        it out while REC is ready (true). Whether it is armed; its fader moved (TOUCH SENSE EDIT). */
    bool ld_y02r_automix_sel (LdY02R*, int32_t ch);
    bool ld_y02r_automix_armed (const LdY02R*, int32_t ch);
    void ld_y02r_automix_touched (LdY02R*, int32_t ch);
    /** Its numbers (`what`, see livedaw-ffi's y02r/automix.rs: 0 reference, 1 frames, 2 offset,
        3 INT start, 4 RET time, 5 beats, 6 note, 7 capture i, 8 used k, 9 free k, 10 free %,
        11 current k, 12 undo k, 13 memory i k, 14 time, 15 running, 16 recording, 17 events,
        18 arming, 19 ENABLE, 20 MOTOR); setting 0-7. */
    double ld_y02r_automix_get (LdY02R*, int32_t what, int32_t i);
    void ld_y02r_automix_set (LdY02R*, int32_t what, int32_t i, double value);
    /** 0 the counter, 1 the current title, 2 memory i's title; the title set. */
    LdString* ld_y02r_automix_text (LdY02R*, int32_t what, int32_t i);
    void ld_y02r_automix_set_title (LdY02R*, const char* text, size_t len);
    /** A time as the pages show it; as its label in frames and back; the label's frames a second. */
    LdString* ld_y02r_automix_time_text (LdY02R*, double seconds);
    int64_t ld_y02r_automix_label (const LdY02R*, double seconds);
    double ld_y02r_automix_seconds (const LdY02R*, int64_t label);
    int32_t ld_y02r_automix_fps (const LdY02R*);
    /** 2/7: 0 STORE, 1 RECALL, 2 CLEAR memory n (0-15), 3 A.CLR. */
    bool ld_y02r_automix_memory (LdY02R*, int32_t op, int32_t n);
    /** Its preferences (SETUP 4/4, the app's): bit 0 REC Recall Safe Faders, 1 Surround
        X, Y Edit, 2 Automix Store Undo, 3 Copy Initial Faders, 4 Show Compact Size. */
    void ld_y02r_automix_set_prefs (LdY02R*, uint32_t bits);
    /** 4/7's choice: channels (bit ch), Parameters (automix::param), Copy To's channel (-1
        the same), Source (-1 current, else a memory), In, Out, Copy To (s). */
    struct LdY02RAutomixRange
    {
        uint64_t channels;
        uint32_t params;
        int32_t destChannel, source;
        double from, to, dest;
    };
    /** 4/7: 0 ERASE, 1 COPY, 2 MOVE (MERGE), 3 TRIM by db with its fades, 4 UNDO. */
    bool ld_y02r_automix_edit (LdY02R*, int32_t op, const LdY02RAutomixRange*, float db, double fadeIn, double fadeOut);
    /** 3/7: channel ch's fader now and (true while a pass runs) the existing data's, steps. */
    bool ld_y02r_automix_fader (LdY02R*, int32_t ch, float* now, float* existing);
    /** 5/7 and 6/7: an event (a move's channel, lane, value; a cue's kind, number, channel;
        kind 5 a MIDI Remote move, see ld_y02r_remote_operate). */
    struct LdY02RAutomixEvent
    {
        double t;
        int32_t channel, lane, kind, number;
        float value;
    };
    /** The list (cues: 5/7's; else 6/7's moves of automix::param kind; `only` a channel or -1),
        its event k, k changed (its place after), DUPLICATE (0) or DELETE (1), INSERT at t. */
    int32_t ld_y02r_automix_list (LdY02R*, bool cues, uint32_t kind, int32_t only);
    bool ld_y02r_automix_event (LdY02R*, int32_t k, LdY02RAutomixEvent* out);
    int32_t ld_y02r_automix_set_event (LdY02R*, int32_t k, const LdY02RAutomixEvent*);
    void ld_y02r_automix_event_op (LdY02R*, int32_t op, int32_t k);
    int32_t ld_y02r_automix_insert (LdY02R*, double t, int32_t ch, int32_t lane);
    /** All of it as the show keeps it. */
    LdString* ld_y02r_automix_data (LdY02R*);

    // The 01V (livedaw-01v): an LdY01V borrows the engine (message thread;
    // destroy it before the engine). Every call does nothing (or answers none)
    // while the engine isn't a 01V.
    LdY01V* ld_y01v_create (const Engine*);
    void ld_y01v_destroy (LdY01V*);
    /** One received message (a channel message, or a whole SysEx F0..F7). */
    void ld_y01v_midi_in (LdY01V*, const uint8_t* bytes, size_t len);
    /** Queues the console's changes since the last call (the first sends nothing). */
    void ld_y01v_midi_poll (LdY01V*);
    /** A recall the MIDI asked for is done: its values aren't sent back. */
    void ld_y01v_take_values (LdY01V*);
    /** Scene `scene` (0-99) was recalled: its program change, or a function call. */
    void ld_y01v_scene_recalled (LdY01V*, int32_t scene);
    /** The next message to send: its length, 0 for none, minus its length if `max` is too small. */
    int32_t ld_y01v_midi_out (LdY01V*, uint8_t* out, size_t max);
    struct LdY01VEvent
    {
        int32_t kind; // 0 recall scene `value`, 1 store into it, 2 its dump requested, 3 a dump of it
                      // (`size` bytes, `title`), 4 set its title, 5 its title requested, 6 scene 00 about
                      // to load (take the undo, then ld_y01v_recall_initial), 7 effect program `value`
                      // into EFFECT `data`, 8 key remote: key `value`, bit `data`, 9 a screen
                      // called (type 0x03): channel `value`, `data` the screen * 8 + its page,
                      // 10 a linked 01V's screen: fader mode `value`, `data` screen * 8 + page,
                      // 11 a linked 01V's solo mode: bits `value` (type 0x04)
        int32_t value, data, size;
        char title[17];
    };
    bool ld_y01v_event (LdY01V*, LdY01VEvent* out, uint8_t* bytes, size_t max);
    /** The link port (MIDI page 1's LINK PORT, type 0x04): a message that arrived; the next to
        send (as ld_y01v_midi_out); one to send (`status`, data); a scene stored (status 1) or
        retitled (2) here. */
    void ld_y01v_link_in (LdY01V*, const uint8_t* bytes, size_t len);
    int32_t ld_y01v_link_out (LdY01V*, uint8_t* out, size_t max);
    void ld_y01v_link_send (LdY01V*, int32_t status, const uint8_t* data, size_t len);
    void ld_y01v_link_scene (LdY01V*, int32_t status, int32_t scene, const char* title, size_t len);
    /** Loads scene 00, the initial data. */
    void ld_y01v_recall_initial (LdY01V*);
    /** Scene memory `scene` (1-99) as scene bytes (1014), without recalling it; how many were written. */
    int32_t ld_y01v_show_scene_bytes (LdY01V*, Show*, int32_t scene, uint8_t* out, size_t max);
    /** Stores scene bytes into scene memory `scene` without recalling it. */
    bool ld_y01v_store_scene_bytes (LdY01V*, Show*, int32_t scene, const uint8_t* data, size_t len);
    void ld_y01v_send_scene_dump (LdY01V*, int32_t scene, const char* title, size_t titleLen, const uint8_t* data, size_t len);
    void ld_y01v_send_title (LdY01V*, int32_t number, const char* title, size_t len);
    /** MIDI SETUP's value `i`, by position (see Yamaha01V::Setup); -1 for none. */
    int32_t ld_y01v_setup_value (const LdY01V*, int32_t i);
    void ld_y01v_set_setup_value (LdY01V*, int32_t i, int32_t value);
    /** MIDI page 2: the scene program `pc` (0-127) recalls (-1 none), and setting it. */
    int32_t ld_y01v_pc_scene (const LdY01V*, int32_t pc);
    void ld_y01v_set_pc_scene (LdY01V*, int32_t pc, int32_t scene);
    /** MIDI page 3: controller `cc`'s target (0: NO ASSIGN), and setting it. */
    int32_t ld_y01v_cc_target (const LdY01V*, int32_t cc);
    void ld_y01v_set_cc_target (LdY01V*, int32_t cc, int32_t code);
    /** Column `column` (0-2) of a target's code, as the page prints it. Free with ld_string_free. */
    LdString* ld_y01v_cc_label (int32_t code, int32_t column);
    /** INITIALIZE: 0 the program change table; 1 DEFAULT, 2 P.MIX 01, 3 03D the control change table. */
    void ld_y01v_init_table (LdY01V*, int32_t table);
    /** MIDI page 4: TRANSMIT or REQUEST a dump (`kind` 'M', 'S', 'P', 'C'). */
    void ld_y01v_transmit (LdY01V*, int32_t kind, int32_t number);
    void ld_y01v_request (LdY01V*, int32_t kind, int32_t number);
    // The libraries: `kind` 0 EQ, 1 dynamics (1-40 presets, 41-80 the user's), 2 effects (the
    // user's programs; the presets are the surface's). A strip is livedaw_01v::params' number:
    // 0-21 the channels, 22-23 the returns, 24-27 BUS 1-4, 28-31 AUX 1-4, 32-33 EFFECT 1-2, 34 STEREO.
    /** Program `number`'s title and model token (empty: nothing there). Free with ld_string_free. */
    LdString* ld_y01v_library_title (const LdY01V*, int32_t kind, int32_t number);
    LdString* ld_y01v_library_token (const LdY01V*, int32_t kind, int32_t number);
    /** Its values into `out`: how many it has, -1 for nothing there. */
    int32_t ld_y01v_library_values (const LdY01V*, int32_t kind, int32_t number, float* out, size_t max);
    bool ld_y01v_library_fits (LdY01V*, int32_t kind, int32_t strip);
    /** EQ or dynamics program `number` onto a strip (its function call goes out over MIDI). */
    bool ld_y01v_library_recall (LdY01V*, int32_t kind, int32_t number, int32_t strip);
    /** The surface recalled effects program `number` (1-99) into EFFECT `slot` (0-1): its function call goes out. */
    void ld_y01v_effect_recalled (LdY01V*, int32_t number, int32_t slot);
    /** A strip's EQ or dynamics into user program `number` (empty title: a default one). */
    bool ld_y01v_library_store (LdY01V*, int32_t kind, int32_t number, int32_t strip, const char* title, size_t len);
    /** A program as it is (an effect's): its model's token and values. */
    bool ld_y01v_library_store_program (LdY01V*, int32_t kind, int32_t number, const char* token, size_t tokenLen,
                                        const float* values, size_t count, const char* title, size_t titleLen);
    bool ld_y01v_library_set_title (LdY01V*, int32_t kind, int32_t number, const char* title, size_t len);
    /** The console's memory as the settings keep it: `which` 0 the libraries, 1 REMOTE's banks. */
    LdString* ld_y01v_memory_text (const LdY01V*, int32_t which);
    void ld_y01v_set_memory_text (LdY01V*, int32_t which, const char* text, size_t len);
    /** Counts changes to that memory (MIDI's or the calls'). */
    uint64_t ld_y01v_memory_version (const LdY01V*);
    /** CH COPY: channel `from` (0-13: CH 1-12, 13/14, 15/16) onto `to`, or swapped; `category`
        0 ALL, 1 EQ, 2 DELAY, 3 DYNAMICS, 4 FADER. */
    bool ld_y01v_copy_channel (LdY01V*, int32_t from, int32_t to, int32_t category, bool swap);
    /** MMC CONTROL: [ON] 1-6's transport (0-5), [SEL] 1-6's LOCATE (0-5). */
    void ld_y01v_mmc_transport (LdY01V*, int32_t key);
    void ld_y01v_mmc_locate (LdY01V*, int32_t point);
    /** REMOTE's settings: 0 MMC's DEVICE No. (1-127, 127 ALL), 1 USER DEFINE's bank (0-3), 2 its
        SOLO/ON MODE (1 LATCH), 3 + point * 4 + field a locate point's h, m, s, f. -1 for none. */
    int32_t ld_y01v_remote_setting (const LdY01V*, int32_t which);
    void ld_y01v_set_remote_setting (LdY01V*, int32_t which, int32_t value);
    /** USER DEFINE: a string's word (0-255 a byte, 256 SW, 257 FAD, 258 END; -1 none); `control`
        0-14 (1-12, 13/14, 15/16, the master), `part` 0 [SOLO], 1 [ON], 2 the fader. */
    int32_t ld_y01v_user_word (const LdY01V*, int32_t bank, int32_t control, int32_t part, int32_t word);
    void ld_y01v_set_user_word (LdY01V*, int32_t bank, int32_t control, int32_t part, int32_t word, int32_t value);
    void ld_y01v_user_initialize (LdY01V*, int32_t bank);
    /** Sends a string of the selected bank with its key's state (0 / 1) or fader's value (0-127). */
    void ld_y01v_user_send (LdY01V*, int32_t control, int32_t part, int32_t value);
    /** A control change received fills in this string (-1: none). */
    void ld_y01v_set_learn (LdY01V*, int32_t control, int32_t part);
    /** INTERNAL PARAMETER bank `bank`'s 90 bytes as the surface writes them. */
    int32_t ld_y01v_internal_bytes (const LdY01V*, int32_t bank, uint8_t* out, size_t max);
    void ld_y01v_set_internal_bytes (LdY01V*, int32_t bank, const uint8_t* data, size_t len);

    // WING remote (message thread). Destroy it before the engine.
    LdWing* ld_wing_create (const Engine*);
    void ld_wing_destroy (LdWing*);
    /** Ports: 0 = any free port. enable: 1 discovery, 2 OSC, 4 Native. Restarts if running;
        false if an enabled server could not start (the others run; see ld_wing_status). */
    bool ld_wing_start (LdWing*, const char* name, size_t len, int32_t discoveryPort, int32_t oscPort,
                        int32_t nativePort, uint32_t enable);
    void ld_wing_stop (LdWing*);
    bool ld_wing_running (LdWing*);
    void ld_wing_set_name (LdWing*, const char* name, size_t len);
    /** The model the console reports (0 full size: "ngc-full", 1 COMPACT: "wing-compact",
        2 RACK: "wing-rack"),
        at once and across restarts. */
    void ld_wing_set_model (LdWing*, int32_t model);
    /** The full-size console is the black WING: it reports "wing-bk" instead of "ngc-full"
        and "wing-fullsize" (the COMPACT stays "wing-compact"), at once and across restarts (ABI 17). */
    void ld_wing_set_black_finish (LdWing*, bool black);
    /** Bound port of server 0 discovery, 1 OSC, 2 Native; -1 if not running. */
    int32_t ld_wing_port (LdWing*, int32_t which);
    /** Tab-separated lines: "error\tmsg", "client\tnative|osc\taddr\tsubscribed\tseconds",
        "traffic\toscMessages\tnativeBytes". */
    LdString* ld_wing_status (LdWing*);
    /** Applies a WING .snap; *report gets the summary and what was not applied (or the error). */
    bool ld_wing_import_snap (LdWing*, const char* path, size_t len, LdString** report);
    /** Writes a WING .snap (experimental); false sets *message. */
    bool ld_wing_export_snap (LdWing*, const char* path, size_t len, LdString** message);
    /** Adds a WING .show's snapshot scenes to the show (the console only grows to 40 channels). */
    bool ld_wing_import_show (LdWing*, Show*, const char* path, size_t len, LdString** report);
    LdString* ld_wing_coverage();
    /** Publishes the show for /$ctl/lib (scene index -1 / tag 0: none); the host then runs the
        scene recalls clients ask for. ld_wing_clear_library: no host any more. */
    void ld_wing_set_library (LdWing*, const char* show, size_t showLen, int32_t numScenes, int32_t current,
                              const char* scene, size_t sceneLen, int32_t tag);
    void ld_wing_clear_library (LdWing*);
    /** The next scene recall a client asked for: action 1 GO (index: the scene, 0-based),
        2 GO NEXT, 3 GO PREV, 4 GO TAG (index: the tag). False if none. */
    bool ld_wing_take_library_action (LdWing*, int32_t* action, int32_t* index);
    /** Publishes the USB recorder's settings for /rec (the storage folder, REC PATH relative
        to it with "/", channels 2 / 4, bits 16 / 24); clients' REC, NEW FILE and PLAYFILE then
        reach the host (ld_wing_take_usb_action). ld_wing_clear_usb: no host any more. */
    void ld_wing_set_usb (LdWing*, const char* storage, size_t storageLen, const char* recPath, size_t recPathLen,
                          int32_t channels, int32_t bits);
    void ld_wing_clear_usb (LdWing*);
    /** The settings a client changed (recPath may be null). False if none. */
    bool ld_wing_take_usb_settings (LdWing*, int32_t* channels, int32_t* bits, LdString** recPath);
    /** The next USB action a client asked for: 1 REC (a new recording), 2 NEW FILE,
        3 PLAYFILE (*file: relative to the storage folder; may be null). False if none. */
    bool ld_wing_take_usb_action (LdWing*, int32_t* action, LdString** file);
    /** Publishes the show's global safes for /$ctl/safes (bit n = DCA / mute group / FX n+1);
        ld_wing_take_safes: the masks a client changed (false if none). */
    void ld_wing_set_safes (LdWing*, uint32_t dcas, uint32_t muteGroups, uint32_t fx);
    void ld_wing_clear_safes (LdWing*);
    bool ld_wing_take_safes (LdWing*, uint32_t* dcas, uint32_t* muteGroups, uint32_t* fx);
    /** Publishes the multitrack recorder as the WING-LIVE card's SD 1 (/cards/wlive/1):
        state 0 STOP, 1 PAUSE, 2 PLAY, 3 REC; the position, the session's length and its A->B
        range in ms; the open session and the last marker at or before the position (1-based,
        0 none); the rate (Hz) and tracks; recording time left (ms), the disk's size (GB); the
        sessions' dates and names (newest first) and the markers' names, one per line.
        ld_wing_clear_recorder: no recorder any more. */
    void ld_wing_set_recorder (LdWing*, int32_t state, double positionMs, double lengthMs, double startMs, double stopMs,
                               int32_t session, int32_t marker, int32_t rate, int32_t tracks, double freeMs, int32_t sizeGb,
                               const char* dates, size_t datesLen, const char* names, size_t namesLen,
                               const char* markers, size_t markersLen);
    void ld_wing_clear_recorder (LdWing*);
    /** The next recorder command a client gave: 1 STOP, 2 PAUSE, 3 PLAY, 4 REC, 5 LOCATE (*ms),
        6 GO TO MARKER (*index: 1-based; 0 the start, 101 the end), 7 SET MARKER, 8 EDIT MARKER
        (*index, to the position), 9 DELETE MARKER (*index), 10 OPEN SESSION (*index: 1-based,
        newest first), 11 DELETE SESSION (*index), 12 NAME SESSION (*text). False if none. */
    bool ld_wing_take_recorder_action (LdWing*, int32_t* action, int32_t* index, double* ms, LdString** text);
    /** The app settings that are WING parameters (SETUP's surface, metering, solo, MIDI and
        DAW options): their keys, one per line. The host publishes each key's text from its
        settings file (ld_wing_set_host_setting; keys it doesn't have read Sidecar's default)
        and stores what clients change (ld_wing_take_host_setting: false if nothing; either
        pointer may be null). ld_wing_clear_host_settings: no host any more. */
    LdString* ld_wing_host_setting_keys();
    void ld_wing_set_host_setting (LdWing*, const char* key, size_t keyLen, const char* value, size_t valueLen);
    bool ld_wing_take_host_setting (LdWing*, LdString** key, LdString** value);
    void ld_wing_clear_host_settings (LdWing*);
    /** The strip the host selected, for /$ctl/$stat/selidx (kind < 0: none); the strip a
        client selected there, once (true with it in *out). */
    void ld_wing_set_selection (LdWing*, StripRefC strip);
    bool ld_wing_take_selection (LdWing*, StripRefC* out);
    /** The MIDI keys' and knobs' values for their VALUE nodes (/$ctl/user/.../val): cc and
        notes each 16 channels of 128 (notes 127 on, 0 off); null: none. */
    void ld_wing_set_midi_values (LdWing*, const uint8_t* cc, const uint8_t* notes);
    /** A MIDI key's or knob's value a client set, once: true with *index into the values
        above (notes from 16 * 128, then channel * 128 + the CC or note number) and *value
        (0-127), for the host's own values to follow. */
    bool ld_wing_take_midi_value (LdWing*, int32_t* index, int32_t* value);
    /** Surface control (/$ctl/layer, /$ctl/user): applies the layer and custom control changes
        clients made to the show, then publishes its layers and custom controls with the upper
        custom control layer ccBank (0-15). Returns kWingSurface* flags; *requestedBank is the
        layer a client chose (-1 none). ld_wing_clear_surface: no host any more. */
    uint32_t ld_wing_sync_surface (LdWing*, Show*, int32_t ccBank, int32_t* requestedBank);
    void ld_wing_clear_surface (LdWing*);
    /** MIDI SYSEX CONTROL on the WING tree: cmd 2 executes a node string
        ("/ch.1.fdr=-1,mute=0"), 3 dumps a node, 5 describes one. True with
        *out the data (empty for 2), false with *out the error text. */
    bool ld_wing_sysex (LdWing*, int32_t cmd, const char* text, size_t len, LdString** out);

    // Console level: sources, talk tags, MUTE state (message thread unless noted)
    /** The source table (*count entries: hardware ports, playback channels, USB PLAYER, oscillators). */
    SourceParams* ld_engine_sources (const Engine*, int32_t* count);
    /** A source's pad (-20 dB before its gain; an SQ's Pad), by table index; saved with shows and scenes. */
    bool ld_engine_source_pad (const Engine*, int32_t index);
    void ld_engine_set_source_pad (const Engine*, int32_t index, bool on);
    /** Source table index of an input port (hardware input or playback source), -1 if none. */
    int32_t ld_source_index (int32_t port);
    int32_t ld_source_port (int32_t index);
    /** A source's GAIN range and step (dB), its WING group's (LOCAL IN -2.5 .. +45 in 2.5 dB
        steps, AES50 -3 .. +45.5 in 0.5 dB steps); false (all 0) when the group has no GAIN. */
    bool ld_source_gain_range (int32_t index, float* min, float* max, float* step);
    LdString* ld_source_name (const Engine*, int32_t index);
    void ld_source_set_name (const Engine*, int32_t index, const char* utf8, size_t len);
    /** SourceMode for the source and its pair partner (a new pair takes the first one's settings);
        channels and aux patched to the pair's first source follow it (stereo or mono). */
    void ld_source_set_mode (const Engine*, int32_t index, int32_t mode);
    /** INITIALIZE (the pair's settings and names; the pairing stays). */
    void ld_source_initialize (const Engine*, int32_t index);
    /** The oscillators (*count entries: OSC 1, OSC 2). */
    OscParams* ld_engine_oscillators (const Engine*, int32_t* count);
    /** Talkback's own HPF (TalkFilter): an SQ's, after the talkback channel and apart from its HPF. */
    TalkFilter* ld_engine_talk_filter (const Engine*);
    /** Hardware output `port` turned over, or back (an SQ's output sockets' Polarity), the
        first kPolarityPorts outputs; a reset turns them all back. */
    void ld_engine_set_output_inverted (const Engine*, int port, bool on);
    bool ld_engine_output_inverted (const Engine*, int port);
    /** A console's own oscillator, set from its surface: what it plays (mode: OscMode;
        burst: 200 ms every 4 s; exclusive: what it's assigned to carries nothing else). */
    void ld_engine_console_osc_set (const Engine*, bool on, int32_t mode, float freqHz, float levelDb, bool burst, bool exclusive);
    /** Bus, main or matrix `number` (0-based) takes it at left and right (0 0: not at all). */
    void ld_engine_console_osc_assign (const Engine*, int32_t kind, int32_t number, float left, float right);
    /** A console's own I/O as the engine plays it (set by its console text): `what` 0 output
        `index`'s delay in ms, 1 the cascade's first input port if it's on (else -1), 2 extra
        monitor source `index` (-1 none), 3 the monitor's LISTEN (1 PFL, 0 AFL), 4 main `index`'s
        right side's own delay (-1: as its left). */
    float ld_engine_console_io (const Engine*, int32_t what, int32_t index);
    /** Any thread: TalkTag bits. */
    uint32_t ld_strip_talk_tags (const Strip*);
    void ld_strip_set_talk_tags (const Strip*, uint32_t tags);
    /** Any thread: MuteState of the last block. */
    int32_t ld_strip_mute_state (const Strip*);
    /** Any thread: soloed in the last block (own solo, a soloed DCA or TALK SOLO). */
    bool ld_strip_is_soloed (const Strip*);
    MixInputParams* ld_strip_mix_input (const Strip*);
    /** ABI 56: a dLive channel's AMM settings and read-back. */
    AmmStripParams* ld_strip_amm (const Strip*);
    /** A strip's dLive settings. */
    DLiveStripParams* ld_strip_dlive (const Strip*);
    /** A strip's PRO2 settings. */
    Pro2StripParams* ld_strip_pro2 (const Strip*);
    /** A PRO2 mix linked with its neighbour (odd with even) or not; false: not a mix or no neighbour. */
    bool ld_engine_pro2_set_linked (const Engine*, const Strip*, bool on);
    /** A PRO2 aux send's mix mode (both of a linked pair); into mix minus, every input is routed. */
    void ld_engine_pro2_set_mix_mode (const Engine*, const Strip*, int32_t mode);
    /** A PRO2 VCA's safes, kPro2SafeMute | kPro2SafeFader bits: what of the VCA a scene recall
        leaves; not part of a scene, saved with the show. nullptr past the last VCA. */
    std::atomic<int32_t>* ld_engine_pro2_vca_safes (const Engine*, int32_t vca);
    /** A PRO2's monitors (Pro2MonitorParams). The solo keys: a solo that just went on (strip s, or with s
        null VCA vca; false: it went off again, the hierarchy), CLEAR and its lamp of bus 0 A or 1 B. The
        talk osc/routing group switches (kPro2Talk*: false, did nothing) and their lamps; TALK (osc false)
        or OSC (internal) on or off, both off cancelling the internal routing; a source switch's press. */
    Pro2MonitorParams* ld_engine_pro2_monitor (const Engine*);
    bool ld_engine_pro2_solo_added (const Engine*, const Strip* s, int32_t vca);
    void ld_engine_pro2_clear_solos (const Engine*, int32_t bus);
    void ld_engine_pro2_press_direct_solo (const Engine*, const Strip* s);
    bool ld_engine_pro2_bus_soloed (const Engine*, int32_t bus);
    bool ld_engine_pro2_talk_group (const Engine*, int32_t group);
    bool ld_engine_pro2_talk_group_on (const Engine*, int32_t group);
    void ld_engine_pro2_set_internal (const Engine*, bool osc, bool on);
    void ld_engine_pro2_press_source (const Engine*, int32_t monitor, int32_t bit);
    /** A PRO2's Recall Scope (which 0) and Store Scope (which 1) screens' selections, kPro2Part* bits: a
        strip's, a VCA's (0-based) and the effects rack's units (bit n = unit n + 1). Saved with the show; each
        scene the PRO2 stores takes the Recall Scope's (livedaw_session::pro2_scope). */
    int32_t ld_show_pro2_scope (Show*, int32_t which, StripRefC strip);
    void ld_show_pro2_set_scope (Show*, int32_t which, StripRefC strip, int32_t parts);
    int32_t ld_show_pro2_vca_scope (Show*, int32_t which, int32_t vca);
    void ld_show_pro2_set_vca_scope (Show*, int32_t which, int32_t vca, int32_t parts);
    uint64_t ld_show_pro2_fx_scope (Show*, int32_t which);
    void ld_show_pro2_set_fx_scope (Show*, int32_t which, uint64_t fx);
    void ld_show_pro2_clear_scope (Show*, int32_t which);
    /** The recall scope saved with a scene: a strip's sections a recall of it leaves. */
    int32_t ld_scene_pro2_scope (Show*, int32_t scene, StripRefC strip);
    /** A scene's PRO2 scene number in hundredths (210: point scene 2.10). */
    int32_t ld_scene_pro2_number (Show*, int32_t scene);
    /** The PRO2's cue list rows: each one's number and scene (-1: empty), up to `capacity`; the row count. */
    int32_t ld_show_pro2_rows (Show*, int32_t* numbers, int32_t* scenes, int32_t capacity);
    /** The Store Scene window's options for a row, bit 1 << kPro2Store*. */
    int32_t ld_show_pro2_store_options (Show*, int32_t row);
    /** The Store Scene window's OK: the console stored by `option` at `row`; `whole`: Overwrite Safe
        parameters? (the Store Scope ignored). The scene's index (now the current one), or -1 with `error`. */
    int32_t ld_show_pro2_store (Show*, const Engine*, int32_t row, int32_t option, const char* name, size_t nameLen,
                                const char* notes, size_t notesLen, bool whole, LdString** error);
    /** On a row: op 0 COPY, 1 PASTE (returns the pasted scene), 2 EXPAND, 3 UNEXPAND, 4 DELETE; -1 with `error`. */
    int32_t ld_show_pro2_scene_op (Show*, int32_t op, int32_t row, LdString** error);
    bool ld_show_pro2_has_copied (Show*);
    /** REORDER SCENES: scenes `order` (in the order picked) go where the first of them is; numbers stay put. */
    bool ld_show_pro2_reorder (Show*, const int32_t* order, int32_t n);
    /** REHEARSAL: set 0 / 1, or -1 to ask; whether it is on (a PRO2 passes skipped scenes only then). */
    bool ld_show_pro2_rehearsal (Show*, int32_t set);
    /** A PRO2's events (livedaw_session::pro2_events). `scene` is a scene's index, -1 the GLOBAL CROSSFADE
        AND EVENTS scene. The count (-1: no such scene); an event's settings, set live as the Edit Event
        window changes them; its name (which 0) or notes (1); ADD (kPro2Event*: its place, or -1); op 0
        delete, 1 copy, 2 paste at the end (its place), 3 TEST EVENT (-1: couldn't). */
    int32_t ld_show_pro2_event_count (Show*, int32_t scene);
    bool ld_show_pro2_event (Show*, int32_t scene, int32_t i, LdPro2Event* out);
    bool ld_show_pro2_set_event (Show*, int32_t scene, int32_t i, const LdPro2Event*);
    LdString* ld_show_pro2_event_text (Show*, int32_t scene, int32_t i, int32_t which);
    bool ld_show_pro2_set_event_text (Show*, int32_t scene, int32_t i, int32_t which, const char* utf8, size_t len);
    int32_t ld_show_pro2_add_event (Show*, int32_t scene, int32_t kind);
    int32_t ld_show_pro2_event_op (Show*, int32_t scene, int32_t op, int32_t i);
    bool ld_show_pro2_has_copied_event (Show*);
    /** A scene's lock (set 0 / 1, -1 to ask): its events and crossfades held. */
    bool ld_show_pro2_lock (Show*, int32_t scene, int32_t set);
    /** Crossfade groups, the example group first: count, name; op 0 New (returns it), 1 Rename, 2 Delete
        (not the example group); -1: couldn't. Members: a strip (vca -1) or VCA vca (0-based); ALL / NONE. */
    int32_t ld_show_pro2_xfade_groups (Show*);
    LdString* ld_show_pro2_xfade_group_name (Show*, int32_t g);
    int32_t ld_show_pro2_xfade_group_op (Show*, int32_t op, int32_t g, const char* utf8, size_t len);
    bool ld_show_pro2_xfade_member (Show*, const Engine*, int32_t g, StripRefC strip, int32_t vca);
    bool ld_show_pro2_set_xfade_member (Show*, const Engine*, int32_t g, StripRefC strip, int32_t vca, bool on);
    bool ld_show_pro2_set_xfade_all (Show*, const Engine*, int32_t g, bool on);
    /** Whether events wait or crossfades run (ld_show_tick moves them on); the next LAST, NEXT, NOW or
        Jump due (kPro2Do*; Jump's scene index in `scene`), for the application to recall. */
    bool ld_show_pro2_busy (Show*);
    bool ld_show_pro2_next_recall (Show*, int32_t* action, int32_t* scene);
    /** A MIDI message received (not SysEx): how many incoming events it triggered. */
    int32_t ld_show_pro2_midi_in (Show*, const Engine*, const uint8_t* bytes, size_t len);
    /** During a crossfade: key 0 CANCEL (pause; again: stop), 1 NOW (go on), 2 OK (to its end); false: did
        nothing. State 0 none, 1 running, 2 paused; the graph's crossfade. */
    bool ld_show_pro2_xfade_key (Show*, const Engine*, int32_t key);
    int32_t ld_show_pro2_xfade_state (Show*);
    bool ld_show_pro2_xfade_progress (Show*, LdPro2Progress* out);
    /** Events waiting for their time offset, up to capacity: scene number (-1 GLOBAL), place, ms to go,
        offset ms. How many wait. */
    int32_t ld_show_pro2_waiting (Show*, int32_t* numbers, int32_t* events, int32_t* leftMs, int32_t* totalMs, int32_t capacity);
    /** The last Notes event that came (false: none); clear it. */
    bool ld_show_pro2_notes (Show*, LdString** name, LdString** notes);
    void ld_show_pro2_clear_notes (Show*);
    /** A GPIO closure as the events left it: 1 high, 0 low, -1 never set. */
    int32_t ld_show_pro2_gpio (Show*, int32_t io, int32_t closure);
    /** The safe scene, scene 0: mutes off, gains 0 dB, levels and faders off but the VCAs' at 0 dB, the
        hardware safes kept; no scene current after it. Whether it was the last recalled. */
    bool ld_show_pro2_recall_safe (Show*, const Engine*);
    bool ld_show_pro2_safe_scene (Show*);
    /** An event's outgoing MIDI message as hex text ("C2 05"). */
    LdString* ld_pro2_midi_text (const LdPro2Midi*);
    /** The Show Editor's PASTE TO SCENES: sections (kPro2Edit*) of the sources as they are now into the
        scenes (indices); scenes that are files are left. How many scenes took something. */
    int32_t ld_show_pro2_editor_paste (Show*, const Engine*, const LdPro2Source* sources, int32_t count, int32_t parts,
                                       const int32_t* scenes, int32_t sceneCount);
    /** The sections (kPro2Edit*) a strip of this kind (StripKind) has. */
    int32_t ld_pro2_editor_parts (int32_t kind);
    /** A PRO2 user library (OM pp.88, 199-202): new, from a file (null with error), freed; SAVE / Save As to a file;
        Import of another's presets (how many). */
    LdPro2Library* ld_pro2_library_new (const uint8_t* name, size_t nameLen, const uint8_t* author, size_t authorLen);
    void ld_pro2_library_free (LdPro2Library*);
    LdPro2Library* ld_pro2_library_load (const uint8_t* path, size_t len, LdString** error);
    bool ld_pro2_library_save (LdPro2Library*, const uint8_t* path, size_t len, LdString** error);
    int32_t ld_pro2_library_import (LdPro2Library*, const LdPro2Library* other);
    /** The library's name (0) or author (1); changed since saved; how many presets; delete one. */
    LdString* ld_pro2_library_text (LdPro2Library*, int32_t which);
    bool ld_pro2_library_dirty (LdPro2Library*);
    int32_t ld_pro2_library_count (LdPro2Library*);
    bool ld_pro2_library_delete (LdPro2Library*, int32_t i);
    /** A preset's kind (kPro2Preset*; -1 none), a channel preset's channel type and areas; its type (0), name (1),
        notes (2), author (3) or time (4). */
    int32_t ld_pro2_preset_kind (LdPro2Library*, int32_t i, int32_t* stripKind, int32_t* areas);
    LdString* ld_pro2_preset_text (LdPro2Library*, int32_t i, int32_t which);
    /** STORE PRESET of a kind from the channel (its areas; an output's GEQ), effects unit `unit`, or scope screen `unit`
        (0 Recall, 1 Store). text: name, notes, author, time. The preset's place; -1 nothing, -2 the name is taken
        (again with overwrite). */
    int32_t ld_pro2_preset_store (LdPro2Library*, Show*, const Engine*, int32_t kind, StripRefC strip, int32_t areas, int32_t unit,
                                  const uint8_t* const* text, const size_t* lens, bool overwrite);
    /** LOAD PRESET: preset i onto the channel, into effects unit `unit` or into scope screen `unit`, by its kind. */
    bool ld_pro2_preset_load (LdPro2Library*, Show*, const Engine*, int32_t i, StripRefC strip, int32_t unit);
    /** A PRO2's copy: kPro2Area* bits of a channel (null: none of them). Free with ld_pro2_clip_free. */
    LdPro2Clip* ld_pro2_copy (const Engine*, StripRefC from, int32_t areas);
    void ld_pro2_clip_free (LdPro2Clip*);
    int32_t ld_pro2_clip_areas (const LdPro2Clip*);
    /** The kind of channel it came from (StripKind; -1: none). */
    int32_t ld_pro2_clip_kind (const LdPro2Clip*);
    /** Paste onto a channel of the same kind; Paste To All onto all of them but `from` (how many). */
    bool ld_pro2_paste (const Engine*, const LdPro2Clip*, StripRefC to);
    int32_t ld_pro2_paste_to_all (const Engine*, const LdPro2Clip*, StripRefC from);
    /** A dLive's Global Direct Output Source: 0 Post Preamp, 1 Post LPF, 2 Post Gate, 3 Post Insert A,
        4 Post PEQ, 5 Post Comp, 6 Post Insert B, 7 Post Delay. */
    int32_t ld_engine_dlive_direct_source (const Engine*);
    void ld_engine_dlive_set_direct_source (const Engine*, int32_t source);
    /** Bits: 1 Follow Fader, 2 Follow Mute, 4 Follow All; an SQ's 8 Follow DCA Fader, 16 Follow DCA
        Mute, 32 Follow Mute Group. An SQ's Direct Outs run as a dLive's (its source: 0, 1 Post HPF,
        2, 3 Post Insert Return, 4, 5, 7). */
    int32_t ld_engine_dlive_direct_follow (const Engine*);
    void ld_engine_dlive_set_direct_follow (const Engine*, int32_t bits);
    /** An SQ's Input to PAFL Source Point: 0 Post Preamp, 1 Post PEQ, 2 Post Compressor, 3 Post Delay. */
    int32_t ld_engine_sq_pafl_source (const Engine*);
    void ld_engine_sq_set_pafl_source (const Engine*, int32_t point);
    /** An SQ's PAFL Ext In (p.94): its socket (an input port, -1 Unassigned), Ext In to PAFL, its trim (-24..24 dB). */
    void ld_engine_sq_pafl_ext (const Engine*, int32_t* source, bool* on, float* trimDb);
    void ld_engine_sq_set_pafl_ext (const Engine*, int32_t source, bool on, float trimDb);
    void ld_engine_set_follow_main_pan (const Engine*, const Strip*, bool follow, bool invert);
    void ld_engine_abcd_enable (const Engine*, const Strip*, bool on);
    void ld_engine_abcd_select (const Engine*, const Strip*, int32_t which);
    /** The Actions: dca < 0 sets all channels, else that DCA's members. */
    void ld_engine_abcd_set (const Engine*, int32_t dca, int32_t which);
    void ld_engine_abcd_set_range (const Engine*, int32_t first, int32_t last, int32_t which);
    /** Source Selectors (20, each up to 20 sources). kind < 0: unassigned or empty. */
    void ld_selector_set_output (const Engine*, int32_t selector, int32_t kind, int32_t index);
    void ld_selector_set_source (const Engine*, int32_t selector, int32_t member, int32_t kind, int32_t number);
    void ld_selector_set_on_level (const Engine*, int32_t selector, int32_t member, float db);
    /** The source playing, -1 Off. */
    void ld_selector_select (const Engine*, int32_t selector, int32_t member);
    int32_t ld_selector_active (const Engine*, int32_t selector);
    void ld_selector_set_fades (const Engine*, int32_t selector, float fadeInSeconds, float fadeOutSeconds);
    /** What the setters set, for a screen (the pointers may be null). False: an unassigned output,
        an empty source, no such selector; the values are then left alone. */
    bool ld_selector_output (const Engine*, int32_t selector, int32_t* kind, int32_t* index);
    bool ld_selector_source (const Engine*, int32_t selector, int32_t member, int32_t* kind, int32_t* number, float* onDb);
    bool ld_selector_fades (const Engine*, int32_t selector, float* fadeInSeconds, float* fadeOutSeconds);
    /** ABI 56: the console's AMM settings. */
    AmmParams* ld_engine_amm (const Engine*);
    /** The MUTE key, MUTEGROUP/SIP OVERRIDE aware. */
    void ld_engine_press_mute (const Engine*, const Strip*);
    /** A channel's MAIN input as ROUTING patches it: the channel takes its source's mode (MONO, or the pair in stereo). */
    void ld_engine_patch_input (const Engine*, const Strip*, int32_t port);
    /** ABI 22: the global MAIN / ALT switch; switches the channels in GLOBAL INPUT SELECT ENABLE. */
    void ld_engine_set_global_alt (const Engine*, bool alt);
    /** Monitor paths (bit 0 = SPEAKERS, bit 1 = PHONES) DCA `dca` controls (named MON A: PHONES, MON B: SPEAKERS, MON LVL). */
    uint32_t ld_engine_dca_monitor_paths (const Engine*, int32_t dca);

    // Routing (ABI 19; livedaw-engine routing.rs, sources.rs)
    /** USR 1-24: what each user signal copies (*count entries, shared memory). */
    UserSignalParams* ld_engine_user_signals (const Engine*, int32_t* count);
    /** USR 25-56: the external source each user patch copies (*count entries). */
    UserPatchParams* ld_engine_user_patches (const Engine*, int32_t* count);
    /** User patch n (0-based) to an external source (an input index); anything else is OFF. */
    void ld_source_set_user_patch (const Engine*, int32_t n, int32_t source);
    /** The source each hardware output plays besides the strips routed there (-1 none; *count entries). */
    std::atomic<int32_t>* ld_engine_output_patch (const Engine*, int32_t* count);
    /** Message thread: `source` (an input index; a bus, main or matrix signal goes to that
        strip's output) to output `port`, replacing what fed it. False when it can't. */
    bool ld_engine_route_output_source (const Engine*, int32_t port, int32_t source);
    /** Message thread: nothing feeds output `port` (strips, monitor paths and sources are cleared). */
    void ld_engine_clear_output (const Engine*, int32_t port);
    /** Message thread: the recorder can record input `port` (the audio device has it, or it
        always exists: playback channels, the USB PLAYER, the oscillators). */
    bool ld_engine_can_record_input (const Engine*, int32_t port);
    /** The input index of a bus, main or matrix signal (StripKind, 0-based number (a bus's slot),
        side 0 L / 1 R); -1 for none (a bus past the WING's 16, a channel). */
    int32_t ld_strip_source_input (int32_t kind, int32_t number, int32_t side);

    // Monitor path processing and SOURCE SOLO (ABI 8; settings in EngineControls::monitor)
    /** DIRECT IN name ("CH.12", "AUX.6", "MTX.3"; "OFF"). */
    LdString* ld_monitor_direct_name (int32_t index);
    /** Monitor SOURCE name ("MAIN.1", "BUS.17"; "OFF"). */
    LdString* ld_monitor_source_name (int32_t index);
    /** ABI 51: the monitor SOURCE / DIRECT IN index of a strip (StripKind, 0-based number,
        a bus by its slot): the WING's number while it has one, else an extended choice
        (kExtendedSourceBase + ...) for a strip past the WING's counts; -1 for none. */
    int32_t ld_monitor_source_index (int32_t kind, int32_t number);
    int32_t ld_monitor_direct_index (int32_t kind, int32_t number);
    /** Delay in ms for a distance in meters. */
    float ld_monitor_delay_ms (float meters);
    /** dB response of path `path`'s EQ (0 SPEAKERS, 1 PHONES): the whole EQ (band < 0, flat while off) or one band. */
    void ld_monitor_eq_response (const Engine*, int32_t path, int32_t band, const float* freqs, float* outDb, int32_t n);
    /** The SOURCE SOLO host (CH39 / AUX7), nullptr when OFF. */
    const Strip* ld_engine_source_solo_host (const Engine*);
}

/// Returns nullptr if the C++ and Rust layouts agree, else a description of the mismatch.
inline const char* verifyLayout()
{
    LayoutInfo info {};
    ld_layout_info (&info);

    struct Check
    {
        int32_t rust;
        size_t cpp;
        const char* what;
    };

    const Check checks[] = {
        { info.stripParams, sizeof (StripParams), "StripParams size" },
        { info.input, sizeof (InputParams), "InputParams size" },
        { info.filter, sizeof (FilterParams), "FilterParams size" },
        { info.dynSlot, sizeof (DynSlotParams), "DynSlotParams size" },
        { info.eqBlock, sizeof (EqBlockParams), "EqBlockParams size" },
        { info.insert, sizeof (InsertParams), "InsertParams size" },
        { info.mainSend, sizeof (MainSendParams), "MainSendParams size" },
        { info.matrixSend, sizeof (MatrixSendParams), "MatrixSendParams size" },
        { info.meters, sizeof (StripMeters), "StripMeters size" },
        { info.send, sizeof (SendParams), "SendParams size" },
        { info.dca, sizeof (DcaParams), "DcaParams size" },
        { info.fx, sizeof (FxParams), "FxParams size" },
        { info.controls, sizeof (EngineControls), "EngineControls size" },
        { info.offFilter, offsetof (StripParams, filter_), "StripParams.filter" },
        { info.offGate, offsetof (StripParams, gate_), "StripParams.gate" },
        { info.offEq, offsetof (StripParams, eq_), "StripParams.eq" },
        { info.offDynamics, offsetof (StripParams, dynamics_), "StripParams.dynamics" },
        { info.offPostInsert, offsetof (StripParams, postInsert_), "StripParams.postInsert" },
        { info.offFader, offsetof (StripParams, faderDb), "StripParams.faderDb" },
        { info.offStereo, offsetof (StripParams, stereo), "StripParams.stereo" },
        { info.offMainSendLevel, offsetof (MainSendParams, levelDb), "MainSendParams.levelDb" },
        { info.offMatrixSendPan, offsetof (MatrixSendParams, pan), "MatrixSendParams.pan" },
        { info.offDcaMask, offsetof (StripParams, dcaMask), "StripParams.dcaMask" },
        { info.offDirectLevel, offsetof (StripParams, directLevelDb), "StripParams.directLevelDb" },
        { info.offColour, offsetof (StripParams, colour), "StripParams.colour" },
        { info.offRecallSafe, offsetof (StripParams, recallSafe), "StripParams.recallSafe" },
        { info.offDynValues, offsetof (DynSlotParams, values), "DynSlotParams.values" },
        { info.offDynXoDepth, offsetof (DynSlotParams, xoDepth), "DynSlotParams.xoDepth" },
        { info.offEqValues, offsetof (EqBlockParams, values), "EqBlockParams.values" },
        { info.offSendPan, offsetof (SendParams, pan), "SendParams.pan" },
        { info.offMetersAutomix, offsetof (StripMeters, automixDb), "StripMeters.automixDb" },
        { info.offControlsDcas, offsetof (EngineControls, dcas), "EngineControls.dcas" },
        { info.offControlsFx, offsetof (EngineControls, fx), "EngineControls.fx" },
        { info.offFxValues, offsetof (FxParams, values), "FxParams.values" },
        { info.offSendMode, offsetof (SendParams, mode), "SendParams.mode" },
        { info.offMatrixSendLevel, offsetof (MatrixSendParams, levelDb), "MatrixSendParams.levelDb" },
        { info.offMetersTrimPeak, offsetof (StripMeters, trimPeak), "StripMeters.trimPeak" },
        { info.offMetersPflPeak, offsetof (StripMeters, pflPeak), "StripMeters.pflPeak" },
        { info.offControlsBusSoloAfl, offsetof (EngineControls, busSoloAfl), "EngineControls.busSoloAfl" },
        { info.offControlsAutomixEnable, offsetof (EngineControls, automixEnable), "EngineControls.automixEnable" },
        { info.offControlsDimDb, offsetof (EngineControls, monitorDimDb), "EngineControls.monitorDimDb" },
        { info.offControlsMainLink, offsetof (EngineControls, mainLink), "EngineControls.mainLink" },
        { info.offAltInputLeft, offsetof (StripParams, altInputLeft), "StripParams.altInputLeft" },
        { info.offAltSelected, offsetof (StripParams, altSelected), "StripParams.altSelected" },
        { info.offControlsInputSelectOverride, offsetof (EngineControls, inputSelectOverride), "EngineControls.inputSelectOverride" },
        { info.offControlsGlobalAlt, offsetof (EngineControls, globalAlt), "EngineControls.globalAlt" },
        { info.recClip, sizeof (RecClipC), "RecClipC size" },
        { info.recPlaybackTrack, sizeof (RecPlaybackTrackC), "RecPlaybackTrackC size" },
        { info.recRecordTrack, sizeof (RecRecordTrackC), "RecRecordTrackC size" },
        { info.recTake, sizeof (RecTakeC), "RecTakeC size" },
        { info.offTapWidth, offsetof (StripParams, tapWidth), "StripParams.tapWidth" },
        { info.offTapEq, offsetof (StripParams, tapEq), "StripParams.tapEq" },
        { info.tapEq, sizeof (TapEqParams), "TapEqParams size" },
        { info.analysis, sizeof (AnalysisControls), "AnalysisControls size" },
        { info.offAnalysisEq, offsetof (AnalysisControls, eq), "AnalysisControls.eq" },
        { info.offAnalysisFilterTap, offsetof (AnalysisControls, filterTap), "AnalysisControls.filterTap" },
        { info.talk, sizeof (TalkParams), "TalkParams size" },
        { info.talkPath, sizeof (TalkPathParams), "TalkPathParams size" },
        { info.monitorSource, sizeof (MonitorSourceParams), "MonitorSourceParams size" },
        { info.monitorPath, sizeof (MonitorPathParams), "MonitorPathParams size" },
        { info.source, sizeof (SourceParams), "SourceParams size" },
        { info.offControlsSoloMode, offsetof (EngineControls, soloMode), "EngineControls.soloMode" },
        { info.offControlsTalk, offsetof (EngineControls, talk), "EngineControls.talk" },
        { info.offControlsSpeakers, offsetof (EngineControls, speakers), "EngineControls.speakers" },
        { info.offControlsPhones, offsetof (EngineControls, phones), "EngineControls.phones" },
        { info.offTalkPaths, offsetof (TalkParams, paths), "TalkParams.paths" },
        { info.offMonitorPathPeak, offsetof (MonitorPathParams, peak), "MonitorPathParams.peak" },
        { info.offSourcePeak, offsetof (SourceParams, peak), "SourceParams.peak" },
        { info.monitorDsp, sizeof (MonitorDspParams), "MonitorDspParams size" },
        { info.monitorControls, sizeof (MonitorControls), "MonitorControls size" },
        { info.offControlsMonitor, offsetof (EngineControls, monitor), "EngineControls.monitor" },
        { info.offMonitorDspEq, offsetof (MonitorDspParams, eq), "MonitorDspParams.eq" },
        { info.offMonitorDspPan, offsetof (MonitorDspParams, pan), "MonitorDspParams.pan" },
        { info.offMonitorControlsSourceSolo, offsetof (MonitorControls, sourceSolo), "MonitorControls.sourceSolo" },
        { info.offSourceMuteGroups, offsetof (SourceParams, muteGroups), "SourceParams.muteGroups" },
        { info.offMatrixSendPanReversed, offsetof (MatrixSendParams, panReversed), "MatrixSendParams.panReversed" },
        { info.offDcaIcon, offsetof (DcaParams, icon), "DcaParams.icon" },
        { info.offCustLink, offsetof (StripParams, custLink), "StripParams.custLink" },
        { info.offDcaMon, offsetof (DcaParams, mon), "DcaParams.mon" },
        { info.consoleModelInfo, sizeof (ConsoleModelInfo), "ConsoleModelInfo size" },
        { info.offDirectSource, offsetof (StripParams, directSource), "StripParams.directSource" },
        { info.userSignal, sizeof (UserSignalParams), "UserSignalParams size" },
        { info.offUserSignalPost, offsetof (UserSignalParams, post), "UserSignalParams.post" },
        { info.userPatch, sizeof (UserPatchParams), "UserPatchParams size" },
        { info.faderRef, sizeof (FaderRefC), "FaderRefC size" },
        { info.offFxSendLeft, offsetof (FxParams, sendLeft), "FxParams.sendLeft" },
        { info.offSrcAuto, offsetof (StripParams, srcAuto), "StripParams.srcAuto" },
        { info.groupSet, sizeof (GroupMask), "GroupMask size" },
        { info.offMuteGroupMask, offsetof (StripParams, muteGroupMask), "StripParams.muteGroupMask" },
        { info.scope, sizeof (ScopeC), "ScopeC size" },
        { info.offScopeFx, offsetof (ScopeC, fx), "ScopeC.fx" },
        { info.counts, sizeof (CountsC), "CountsC size" },
        { info.chainStep, sizeof (ChainStepC), "ChainStepC size" },
        { info.block, sizeof (BlockC), "BlockC size" },
        { info.offBlockMeters, offsetof (BlockC, meters), "BlockC.meters" },
        { info.blockMeters, sizeof (BlockMeters), "BlockMeters size" },
        { info.offBlockMetersOutPeak, offsetof (BlockMeters, outPeak), "BlockMeters.outPeak" },
        { info.delayBlock, sizeof (DelayBlockParams), "DelayBlockParams size" },
        { info.amm, sizeof (AmmParams), "AmmParams size" },
        { info.ammStrip, sizeof (AmmStripParams), "AmmStripParams size" },
    };

    if (info.abiVersion != kAbiVersion)
        return "ABI version";
    for (const auto& c : checks)
        if (c.rust != (int32_t) c.cpp)
            return c.what;
    return nullptr;
}

} // namespace ld

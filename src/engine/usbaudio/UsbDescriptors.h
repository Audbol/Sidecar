#pragma once

// Sidecar's own USB audio driver (docs/ANDROID-USB-AUDIO.md): what a USB audio interface is,
// read from its descriptors (USB-IF's Device Class Definition for Audio Devices, 1.0 and 2.0).
// Plain C++ with no JUCE and no Android, so it's tested on every platform.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace livedaw::usbaudio
{
enum class ClassVersion { uac1, uac2, uac3, unknown };
enum class SyncType { none, async, adaptive, sync };
enum class EndpointUsage { data, feedback, implicitFeedbackData, reserved };
/** How fast the interface is connected (Linux's numbering, USBDEVFS_GET_SPEED). */
enum class Speed { unknown = 0, low = 1, full = 2, high = 3, wireless = 4, super = 5, superPlus = 6 };

struct Endpoint
{
    uint8_t address = 0;          // bit 7 set: in, the interface to Sidecar
    uint8_t attributes = 0;       // transfer type, synchronisation, usage
    uint16_t maxPacketBytes = 0;  // per transaction
    int transactionsPerInterval = 1; // high speed: up to 3
    uint8_t interval = 0;         // bInterval as given
    uint8_t refresh = 0;          // class 1 feedback endpoints: 2^refresh ms between reports
    uint8_t syncAddress = 0;      // class 1 data endpoints: the feedback endpoint's address

    bool isIn() const noexcept { return (address & 0x80) != 0; }
    bool isIsochronous() const noexcept { return (attributes & 0x03) == 0x01; }
    SyncType sync() const noexcept { return (SyncType) ((attributes >> 2) & 0x03); }
    EndpointUsage usage() const noexcept { return (EndpointUsage) ((attributes >> 4) & 0x03); }

    /** Packets a second: 1000 at full speed, up to 8000 at high speed (2^(bInterval-1) frames or
        microframes apart). 0 when the speed isn't known. */
    int packetsPerSecond (Speed speed) const noexcept;
};

/** One alternate setting of a streaming interface: a format and its endpoints. Alternate setting
    0 (no bandwidth, the interface idle) isn't listed. */
struct AltSetting
{
    int alt = 0;
    int terminalLink = 0;         // the terminal this interface streams to or from
    int formatType = 0;           // 1: PCM and the like, one sample per channel per frame
    bool pcm = false;
    int channels = 0;
    uint32_t channelConfig = 0;   // which speaker positions; 0: none named
    int subslotBytes = 0;         // bytes a sample takes in a packet: 2, 3 or 4
    int bitResolution = 0;        // bits of it used
    std::vector<uint32_t> rates;  // class 1: the rates listed; class 2 asks the clock instead
    uint32_t rateMin = 0, rateMax = 0; // class 1: a continuous range instead of a list
    bool rateControl = false;     // class 1: the rate is set on the endpoint
    bool maxPacketsOnly = false;  // packets must be full
    std::optional<Endpoint> data;
    std::optional<Endpoint> feedback;

    /** The highest rate this setting's packets have room for. At a rate that isn't a whole number
        of frames a packet, some packets carry one frame more: a rate fits when its frames a
        packet, rounded up, do (44100 Hz needs 45 at 1000 packets a second, 48000 Hz needs 48). */
    uint32_t maxRate (Speed speed) const noexcept;
};

struct StreamingInterface
{
    int number = 0;
    std::vector<AltSetting> alts;

    /** In: recording (the interface to Sidecar); out: playback. From the first data endpoint. */
    bool isInput() const noexcept;
};

struct Terminal
{
    int id = 0;
    bool input = false;           // an input terminal (where a signal enters the function)
    uint16_t type = 0;            // 0x0101: USB streaming; others are the interface's own jacks
    int assocTerminal = 0;
    int sourceId = 0;             // output terminals: the unit or terminal feeding it
    int clockSource = 0;          // class 2: the clock entity it runs on
    int channels = 0;             // input terminals
};

struct ClockEntity
{
    enum class Kind { source, selector, multiplier };
    int id = 0;
    Kind kind = Kind::source;
    uint8_t attributes = 0;       // sources: 0 external, 1 internal fixed, 2 internal variable, 3 internal programmable; bit 2: synced to SOF
    uint8_t controls = 0;         // sources: bits 0-1 the rate, 2-3 validity; selectors: bits 0-1 the choice
    std::vector<int> inputs;      // selectors: the clocks to choose from; multipliers: the one source
    int assocTerminal = 0;

    bool rateReadable() const noexcept { return kind == Kind::source && (controls & 0x03) != 0; }
    bool rateWritable() const noexcept { return kind == Kind::source && (controls & 0x03) == 0x03; }
};

/** An audio function: its control interface and the streaming interfaces that belong to it. */
struct AudioFunction
{
    ClassVersion version = ClassVersion::unknown;
    int controlInterface = -1;
    uint16_t bcdADC = 0;
    std::vector<int> collection;  // interface numbers the control interface names (class 1), or its association (class 2)
    std::vector<Terminal> terminals;
    std::vector<ClockEntity> clocks;
    std::vector<StreamingInterface> streaming;
    std::vector<int> midiInterfaces;

    const Terminal* terminal (int id) const noexcept;
    const ClockEntity* clock (int id) const noexcept;
    /** Class 2: the clock entity a terminal runs on (0 if none). */
    int clockFor (int terminalId) const noexcept;
    /** Class 2: the clock sources a clock entity can end up at, following selectors and multipliers. */
    std::vector<int> sourcesBehind (int clockId) const;
};

struct Configuration
{
    int value = 0;
    int numInterfaces = 0;
    std::vector<AudioFunction> functions;
};

struct DeviceDescription
{
    uint16_t bcdUSB = 0, vendorId = 0, productId = 0, bcdDevice = 0;
    uint8_t deviceClass = 0;
    std::vector<Configuration> configurations;
    std::vector<std::string> warnings; // what couldn't be read

    bool valid() const noexcept { return vendorId != 0 || productId != 0 || ! configurations.empty(); }
};

/** Reads raw descriptors as Linux's usbfs (and Android's getRawDescriptors) gives them: the
    device descriptor, then each configuration with everything in it. Never throws; what
    doesn't parse ends up in warnings. */
DeviceDescription parseDescriptors (const uint8_t* data, size_t size);

/** A class 2 RANGE reply (layout 3: a count, then min, max and step of 4 bytes each). */
struct RateRange { uint32_t min = 0, max = 0, step = 0; };
std::vector<RateRange> parseRangeReply (const uint8_t* data, size_t size);
/** The usual rates (44.1 kHz to 384 kHz) the ranges contain. */
std::vector<uint32_t> ratesIn (const std::vector<RateRange>& ranges);

/** What the driver can use: class 1 or 2, type I PCM in 2, 3 or 4 bytes, isochronous. */
bool usable (const AltSetting& alt, ClassVersion version) noexcept;

/** What a clock said when it was asked (class 2), for the report. */
struct ClockReading
{
    int clockId = 0;
    std::optional<uint32_t> currentRate;
    std::optional<bool> valid;
    std::optional<int> selected;      // selectors: the input chosen, from 1
    std::vector<RateRange> ranges;
    std::string error;
};

/** A plain text report for the audio settings and for testers to send: what the interface is,
    what Sidecar can use of it, and its descriptors in hex. */
std::string describe (const DeviceDescription& device, Speed speed, const std::string& maker, const std::string& product,
                      const std::vector<ClockReading>& clocks, const uint8_t* raw, size_t rawSize);

const char* toString (ClassVersion) noexcept;
const char* toString (SyncType) noexcept;
const char* toString (Speed) noexcept;
} // namespace livedaw::usbaudio

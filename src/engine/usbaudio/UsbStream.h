#pragma once

// Sidecar's own USB audio driver (docs/ANDROID-USB-AUDIO.md): what streaming needs that isn't
// the USB itself. How many frames each packet carries, an interface's feedback, sample formats,
// and which alternate setting to use. Plain C++ with no JUCE and no Android, so it's tested on
// every platform.

#include "engine/usbaudio/UsbDescriptors.h"

#include <cstddef>
#include <cstdint>

namespace livedaw::usbaudio
{
/** Frames for each packet in one direction. Adaptive and synchronous endpoints get the nominal
    rate, a whole number of frames a packet with the remainder carried over (44100 Hz at 1000
    packets a second: 44 nine times, then 45). Asynchronous ones follow the interface's
    feedback once there is some. Never more than the packet has room for. */
class PacketClock
{
public:
    PacketClock() = default;
    PacketClock (uint32_t rate, int packetsPerSecond, int maxFrames) noexcept;

    int next() noexcept;
    /** The interface's own rate, in frames a packet (decodeFeedback); 0 goes back to nominal. */
    void setFeedback (double framesPerPacket) noexcept;
    double nominal() const noexcept { return pps > 0 ? (double) rate / pps : 0.0; }
    double feedback() const noexcept { return (double) feedback16 / 65536.0; }

private:
    uint32_t rate = 0;
    int pps = 0, maxFrames = 0;
    uint64_t remainder = 0;   // nominal: frames x packets a second, below one packet's worth
    uint32_t feedback16 = 0;  // 16.16 frames a packet; 0 while there's none
    uint32_t fraction = 0;    // feedback: the 16.16 remainder
};

/** An explicit feedback endpoint's value in frames a packet. The specifications say 10.14 in 3
    bytes at full speed (frames a millisecond) and 16.16 in 4 bytes at high speed (frames a
    microframe); some interfaces send the other one, so whichever reading is near the nominal
    rate wins. busIntervalsPerPacket: the frames or microframes between data packets. 0 when
    no reading is near. */
double decodeFeedback (const uint8_t* data, size_t size, double nominalFramesPerPacket, int busIntervalsPerPacket = 1) noexcept;

/** Interleaved float samples (-1 to 1) to a stream's PCM: signed, little-endian, the sample at
    the top of its subslot of 2, 3 or 4 bytes, bits beyond bitResolution zero. */
void toUsbPcm (const float* interleaved, size_t samples, int subslotBytes, int bitResolution, uint8_t* out) noexcept;
void fromUsbPcm (const uint8_t* in, size_t samples, int subslotBytes, float* interleaved) noexcept;

/** Whether an alternate setting can run at a rate: listed (class 1), within its range (class 1),
    or up to the clock (class 2); and its packets have room for it when the speed is known. */
bool supportsRate (const AltSetting& alt, ClassVersion version, uint32_t rate, Speed speed) noexcept;

/** The streaming interface and alternate setting to use in one direction at a rate: usable,
    the most channels, then the deepest samples. */
struct StreamChoice
{
    int interfaceNumber = -1;
    AltSetting alt;
    uint32_t rate = 0;

    bool valid() const noexcept { return interfaceNumber >= 0; }
};
StreamChoice chooseStream (const AudioFunction& function, bool input, uint32_t rate, Speed speed);

/** The rate to use in one direction: the preferred one if a usable setting runs at it, else
    48000, else 44100, else the highest a usable setting lists. 0 when nothing is usable. */
uint32_t chooseRate (const AudioFunction& function, bool input, uint32_t preferred, Speed speed);
} // namespace livedaw::usbaudio

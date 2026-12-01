#include "engine/usbaudio/UsbStream.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace livedaw::usbaudio
{
PacketClock::PacketClock (uint32_t r, int packetsPerSecond, int max) noexcept
    : rate (r), pps (packetsPerSecond), maxFrames (max)
{
}

int PacketClock::next() noexcept
{
    if (pps <= 0)
        return 0;
    int frames = 0;
    if (feedback16 != 0)
    {
        const uint64_t total = (uint64_t) fraction + feedback16;
        frames = (int) (total >> 16);
        fraction = (uint32_t) (total & 0xFFFF);
    }
    else
    {
        remainder += rate;
        frames = (int) (remainder / (uint64_t) pps);
        remainder -= (uint64_t) frames * (uint64_t) pps;
    }
    return maxFrames > 0 ? std::min (frames, maxFrames) : frames;
}

void PacketClock::setFeedback (double framesPerPacket) noexcept
{
    feedback16 = framesPerPacket > 0.0 && framesPerPacket < 65536.0 ? (uint32_t) std::lround (framesPerPacket * 65536.0) : 0;
}

double decodeFeedback (const uint8_t* data, size_t size, double nominalFramesPerPacket, int busIntervalsPerPacket) noexcept
{
    if (data == nullptr || size < 3 || nominalFramesPerPacket <= 0.0 || busIntervalsPerPacket < 1)
        return 0.0;
    const uint32_t three = (uint32_t) data[0] | ((uint32_t) data[1] << 8) | ((uint32_t) data[2] << 16);
    const uint32_t four = three | (size >= 4 ? (uint32_t) data[3] << 24 : 0u);

    double best = 0.0, bestDistance = 0.25; // within a quarter of the nominal rate
    for (const double perInterval : { three / 16384.0, size >= 4 ? four / 65536.0 : 0.0, size >= 4 ? four / 16384.0 : 0.0 })
    {
        const double perPacket = perInterval * busIntervalsPerPacket;
        const double distance = std::abs (perPacket / nominalFramesPerPacket - 1.0);
        if (perInterval > 0.0 && distance < bestDistance)
        {
            best = perPacket;
            bestDistance = distance;
        }
    }
    return best;
}

void toUsbPcm (const float* in, size_t samples, int subslotBytes, int bitResolution, uint8_t* out) noexcept
{
    const int bytes = std::clamp (subslotBytes, 1, 4);
    const uint32_t mask = bitResolution > 0 && bitResolution < 32 ? ~((1u << (32 - bitResolution)) - 1u) : ~0u;
    for (size_t i = 0; i < samples; ++i)
    {
        const double x = std::clamp ((double) in[i], -1.0, 1.0);
        const uint32_t u = (uint32_t) (int32_t) std::lrint (x * 2147483647.0) & mask;
        for (int b = 0; b < bytes; ++b)
            *out++ = (uint8_t) (u >> (8 * (4 - bytes + b)));
    }
}

void fromUsbPcm (const uint8_t* in, size_t samples, int subslotBytes, float* out) noexcept
{
    const int bytes = std::clamp (subslotBytes, 1, 4);
    for (size_t i = 0; i < samples; ++i)
    {
        uint32_t u = 0;
        for (int b = 0; b < bytes; ++b)
            u |= (uint32_t) *in++ << (8 * (4 - bytes + b));
        out[i] = (float) ((int32_t) u / 2147483648.0);
    }
}

bool supportsRate (const AltSetting& a, ClassVersion version, uint32_t rate, Speed speed) noexcept
{
    if (rate == 0 || ! usable (a, version))
        return false;
    if (const auto max = a.maxRate (speed); max != 0 && rate > max)
        return false;
    if (version == ClassVersion::uac2)
        return true; // the clock says which rates it runs at
    if (! a.rates.empty())
        return std::find (a.rates.begin(), a.rates.end(), rate) != a.rates.end();
    return a.rateMax != 0 && rate >= a.rateMin && rate <= a.rateMax;
}

StreamChoice chooseStream (const AudioFunction& f, bool input, uint32_t rate, Speed speed)
{
    StreamChoice best;
    for (const auto& s : f.streaming)
    {
        if (s.isInput() != input)
            continue;
        for (const auto& a : s.alts)
        {
            if (! supportsRate (a, f.version, rate, speed))
                continue;
            const bool better = ! best.valid()
                             || a.channels > best.alt.channels
                             || (a.channels == best.alt.channels && a.bitResolution > best.alt.bitResolution);
            if (better)
            {
                best.interfaceNumber = s.number;
                best.alt = a;
                best.rate = rate;
            }
        }
    }
    return best;
}

uint32_t chooseRate (const AudioFunction& f, bool input, uint32_t preferred, Speed speed)
{
    const auto runs = [&] (uint32_t r) { return r != 0 && chooseStream (f, input, r, speed).valid(); };
    for (const uint32_t r : { preferred, 48000u, 44100u })
        if (runs (r))
            return r;
    uint32_t best = 0;
    for (const auto& s : f.streaming)
        if (s.isInput() == input)
            for (const auto& a : s.alts)
            {
                for (const auto r : a.rates)
                    if (r > best && runs (r))
                        best = r;
                if (a.rateMax > best && runs (a.rateMax))
                    best = a.rateMax;
            }
    return best;
}
} // namespace livedaw::usbaudio

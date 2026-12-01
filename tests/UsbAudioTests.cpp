// Sidecar's own USB audio driver (docs/ANDROID-USB-AUDIO.md): reading what an interface is, and
// what streaming needs besides the USB itself. The descriptors here are built from USB-IF's
// audio class specifications; real interfaces' descriptors (from Sidecar's USB report) join
// them as testers send them.

#include "engine/usbaudio/UsbDescriptors.h"
#include "engine/usbaudio/UsbPlayer.h"
#include "engine/usbaudio/UsbStream.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

using namespace livedaw::usbaudio;

namespace
{
using Bytes = std::vector<uint8_t>;

void add (Bytes& b, std::initializer_list<int> d)
{
    for (auto x : d)
        b.push_back ((uint8_t) x);
}

/** A 32 x 32 audio class 2 interface at high speed: an association over interfaces 0-2, a
    programmable clock behind a selector, asynchronous playback with a feedback endpoint,
    asynchronous recording, and a MIDI interface. */
Bytes class2Interface()
{
    Bytes b;
    add (b, { 0x12, 0x01, 0x00, 0x02, 0xEF, 0x02, 0x01, 0x40, 0x34, 0x12, 0x78, 0x56, 0x00, 0x01, 0x01, 0x02, 0x03, 0x01 });
    add (b, { 0x09, 0x02, 0x00, 0x00, 0x04, 0x01, 0x00, 0x80, 0xFA });
    add (b, { 0x08, 0x0B, 0x00, 0x03, 0x01, 0x00, 0x20, 0x00 });
    add (b, { 0x09, 0x04, 0x00, 0x00, 0x00, 0x01, 0x01, 0x20, 0x00 });                 // control interface
    add (b, { 0x09, 0x24, 0x01, 0x00, 0x02, 0x08, 0x00, 0x00, 0x00 });                 // header 2.00
    add (b, { 0x08, 0x24, 0x0A, 41, 0x03, 0x07, 0x00, 0x00 });                         // clock source 41
    add (b, { 0x08, 0x24, 0x0B, 40, 0x01, 41, 0x03, 0x00 });                           // selector 40 <- 41
    add (b, { 0x11, 0x24, 0x02, 1, 0x01, 0x01, 0x00, 40, 32, 0, 0, 0, 0, 0, 0, 0, 0 }); // USB streaming in
    add (b, { 0x0C, 0x24, 0x03, 2, 0x01, 0x03, 0x00, 1, 40, 0, 0, 0 });               // speaker out
    add (b, { 0x11, 0x24, 0x02, 3, 0x01, 0x02, 0x00, 40, 32, 0, 0, 0, 0, 0, 0, 0, 0 }); // microphone in
    add (b, { 0x0C, 0x24, 0x03, 4, 0x01, 0x01, 0x00, 3, 40, 0, 0, 0 });               // USB streaming out
    // Playback.
    add (b, { 0x09, 0x04, 0x01, 0x00, 0x00, 0x01, 0x02, 0x20, 0x00 });
    add (b, { 0x09, 0x04, 0x01, 0x01, 0x02, 0x01, 0x02, 0x20, 0x00 });
    add (b, { 0x10, 0x24, 0x01, 1, 0x00, 0x01, 0x01, 0, 0, 0, 32, 0, 0, 0, 0, 0 });
    add (b, { 0x06, 0x24, 0x02, 0x01, 0x04, 24 });
    add (b, { 0x07, 0x05, 0x01, 0x05, 0x00, 0x04, 0x01 });                             // out, async, 1024 bytes
    add (b, { 0x08, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00 });
    add (b, { 0x07, 0x05, 0x81, 0x11, 0x04, 0x00, 0x04 });                             // feedback in
    // Recording.
    add (b, { 0x09, 0x04, 0x02, 0x00, 0x00, 0x01, 0x02, 0x20, 0x00 });
    add (b, { 0x09, 0x04, 0x02, 0x01, 0x01, 0x01, 0x02, 0x20, 0x00 });
    add (b, { 0x10, 0x24, 0x01, 4, 0x00, 0x01, 0x01, 0, 0, 0, 32, 0, 0, 0, 0, 0 });
    add (b, { 0x06, 0x24, 0x02, 0x01, 0x04, 24 });
    add (b, { 0x07, 0x05, 0x82, 0x05, 0x00, 0x04, 0x01 });
    add (b, { 0x08, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00 });
    // MIDI, outside the association.
    add (b, { 0x09, 0x04, 0x03, 0x00, 0x02, 0x01, 0x03, 0x00, 0x00 });
    return b;
}

/** A stereo audio class 1 interface at full speed: adaptive playback with the rate set on the
    endpoint, synchronous recording with a second setting that takes any rate in a range. */
Bytes class1Interface()
{
    Bytes b;
    add (b, { 0x12, 0x01, 0x10, 0x01, 0x00, 0x00, 0x00, 0x40, 0xBA, 0x0B, 0xDC, 0x0F, 0x00, 0x01, 0x01, 0x02, 0x00, 0x01 });
    add (b, { 0x09, 0x02, 0x00, 0x00, 0x03, 0x01, 0x00, 0x80, 0x32 });
    add (b, { 0x09, 0x04, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00 });
    add (b, { 0x0A, 0x24, 0x01, 0x00, 0x01, 0x00, 0x00, 0x02, 0x01, 0x02 });           // header 1.00, interfaces 1 and 2
    add (b, { 0x0C, 0x24, 0x02, 1, 0x01, 0x01, 0x00, 2, 0x03, 0x00, 0x00, 0x00 });
    add (b, { 0x09, 0x24, 0x03, 2, 0x01, 0x03, 0x00, 1, 0x00 });
    add (b, { 0x0C, 0x24, 0x02, 3, 0x01, 0x06, 0x00, 2, 0x03, 0x00, 0x00, 0x00 });
    add (b, { 0x09, 0x24, 0x03, 4, 0x01, 0x01, 0x00, 3, 0x00 });
    // Playback: 16 bit, 44.1 or 48 kHz.
    add (b, { 0x09, 0x04, 0x01, 0x00, 0x00, 0x01, 0x02, 0x00, 0x00 });
    add (b, { 0x09, 0x04, 0x01, 0x01, 0x01, 0x01, 0x02, 0x00, 0x00 });
    add (b, { 0x07, 0x24, 0x01, 1, 0x01, 0x01, 0x00 });
    add (b, { 0x0E, 0x24, 0x02, 0x01, 2, 2, 16, 2, 0x44, 0xAC, 0x00, 0x80, 0xBB, 0x00 });
    add (b, { 0x09, 0x05, 0x01, 0x09, 0xC4, 0x00, 0x01, 0x00, 0x00 });                 // out, adaptive, 196 bytes
    add (b, { 0x07, 0x25, 0x01, 0x01, 0x00, 0x00, 0x00 });
    // Recording: 16 bit at two rates, then 24 bit at anything from 44.1 to 48 kHz.
    add (b, { 0x09, 0x04, 0x02, 0x00, 0x00, 0x01, 0x02, 0x00, 0x00 });
    add (b, { 0x09, 0x04, 0x02, 0x01, 0x01, 0x01, 0x02, 0x00, 0x00 });
    add (b, { 0x07, 0x24, 0x01, 4, 0x01, 0x01, 0x00 });
    add (b, { 0x0E, 0x24, 0x02, 0x01, 2, 2, 16, 2, 0x44, 0xAC, 0x00, 0x80, 0xBB, 0x00 });
    add (b, { 0x09, 0x05, 0x82, 0x0D, 0xC4, 0x00, 0x01, 0x00, 0x00 });                 // in, synchronous
    add (b, { 0x07, 0x25, 0x01, 0x01, 0x00, 0x00, 0x00 });
    add (b, { 0x09, 0x04, 0x02, 0x02, 0x01, 0x01, 0x02, 0x00, 0x00 });
    add (b, { 0x07, 0x24, 0x01, 4, 0x01, 0x01, 0x00 });
    add (b, { 0x0E, 0x24, 0x02, 0x01, 2, 3, 24, 0, 0x44, 0xAC, 0x00, 0x80, 0xBB, 0x00 });
    add (b, { 0x09, 0x05, 0x82, 0x0D, 0x26, 0x01, 0x01, 0x00, 0x00 });
    add (b, { 0x07, 0x25, 0x01, 0x01, 0x00, 0x00, 0x00 });
    return b;
}

Bytes fromHex (const char* text)
{
    Bytes b;
    int high = -1;
    for (auto* c = text; *c != 0; ++c)
    {
        const int v = juce::CharacterFunctions::getHexDigitValue ((juce::juce_wchar) (unsigned char) *c);
        if (v < 0)
            continue;
        if (high < 0)
            high = v;
        else
        {
            b.push_back ((uint8_t) (high * 16 + v));
            high = -1;
        }
    }
    return b;
}

/** A real interface, from the owner's tablet (Sidecar's USB report, 2026-11-30): a small stereo
    interface on a common USB codec chip. Audio class 1 at full speed: adaptive playback at 32,
    44.1 and 48 kHz with no rate control, 18 recording settings (asynchronous, the 11025 Hz ones
    synchronous), and a HID interface beside the audio. */
Bytes ownersStereoInterface()
{
    return fromHex (R"(
12 01 00 02 00 00 00 08 bb 08 c0 29 00 01 01 02
00 01 09 02 45 04 04 01 00 80 32 09 04 00 00 00
01 01 00 00 0a 24 01 00 01 3e 00 02 01 02 0c 24
02 01 01 01 00 02 03 00 00 00 09 24 03 02 01 03
00 03 00 0a 24 06 03 01 01 01 02 02 00 0c 24 02
04 03 06 00 02 03 00 00 00 09 24 03 05 01 01 00
04 00 09 04 01 00 00 01 02 00 00 09 04 01 01 01
01 02 00 00 07 24 01 01 00 01 00 11 24 02 01 02
02 10 03 00 7d 00 44 ac 00 80 bb 00 09 05 02 09
c0 00 01 00 00 07 25 01 00 00 00 00 09 04 01 02
01 01 02 00 00 07 24 01 01 00 01 00 11 24 02 01
01 02 10 03 00 7d 00 44 ac 00 80 bb 00 09 05 02
09 60 00 01 00 00 07 25 01 00 00 00 00 09 04 01
03 01 01 02 00 00 07 24 01 01 00 01 00 11 24 02
01 02 01 08 03 00 7d 00 44 ac 00 80 bb 00 09 05
02 09 60 00 01 00 00 07 25 01 00 00 00 00 09 04
01 04 01 01 02 00 00 07 24 01 01 00 01 00 11 24
02 01 01 01 08 03 00 7d 00 44 ac 00 80 bb 00 09
05 02 09 30 00 01 00 00 07 25 01 00 00 00 00 09
04 02 00 00 01 02 00 00 09 04 02 01 01 01 02 00
00 07 24 01 05 00 01 00 0b 24 02 01 02 02 10 01
80 bb 00 09 05 84 05 c4 00 01 00 00 07 25 01 00
00 00 00 09 04 02 02 01 01 02 00 00 07 24 01 05
00 01 00 0b 24 02 01 01 02 10 01 80 bb 00 09 05
84 05 62 00 01 00 00 07 25 01 00 00 00 00 09 04
02 03 01 01 02 00 00 07 24 01 05 00 01 00 0b 24
02 01 02 02 10 01 44 ac 00 09 05 84 05 b4 00 01
00 00 07 25 01 00 00 00 00 09 04 02 04 01 01 02
00 00 07 24 01 05 00 01 00 0b 24 02 01 01 02 10
01 44 ac 00 09 05 84 05 5a 00 01 00 00 07 25 01
00 00 00 00 09 04 02 05 01 01 02 00 00 07 24 01
05 00 01 00 0b 24 02 01 02 02 10 01 00 7d 00 09
05 84 05 84 00 01 00 00 07 25 01 00 00 00 00 09
04 02 06 01 01 02 00 00 07 24 01 05 00 01 00 0b
24 02 01 01 02 10 01 00 7d 00 09 05 84 05 42 00
01 00 00 07 25 01 00 00 00 00 09 04 02 07 01 01
02 00 00 07 24 01 05 00 01 00 0b 24 02 01 02 02
10 01 22 56 00 09 05 84 05 5c 00 01 00 00 07 25
01 00 00 00 00 09 04 02 08 01 01 02 00 00 07 24
01 05 00 01 00 0b 24 02 01 01 02 10 01 22 56 00
09 05 84 05 2e 00 01 00 00 07 25 01 00 00 00 00
09 04 02 09 01 01 02 00 00 07 24 01 05 00 01 00
0b 24 02 01 02 02 10 01 80 3e 00 09 05 84 05 44
00 01 00 00 07 25 01 00 00 00 00 09 04 02 0a 01
01 02 00 00 07 24 01 05 00 01 00 0b 24 02 01 01
02 10 01 80 3e 00 09 05 84 05 22 00 01 00 00 07
25 01 00 00 00 00 09 04 02 0b 01 01 02 00 00 07
24 01 05 00 01 00 0b 24 02 01 02 01 08 01 80 3e
00 09 05 84 05 22 00 01 00 00 07 25 01 00 00 00
00 09 04 02 0c 01 01 02 00 00 07 24 01 05 00 01
00 0b 24 02 01 01 01 08 01 80 3e 00 09 05 84 05
11 00 01 00 00 07 25 01 00 00 00 00 09 04 02 0d
01 01 02 00 00 07 24 01 05 00 01 00 0b 24 02 01
02 01 08 01 40 1f 00 09 05 84 05 12 00 01 00 00
07 25 01 00 00 00 00 09 04 02 0e 01 01 02 00 00
07 24 01 05 00 01 00 0b 24 02 01 01 01 08 01 40
1f 00 09 05 84 05 09 00 01 00 00 07 25 01 00 00
00 00 09 04 02 0f 01 01 02 00 00 07 24 01 05 00
01 00 0b 24 02 01 02 02 10 01 11 2b 00 09 05 84
0d 30 00 01 00 00 07 25 01 00 00 00 00 09 04 02
10 01 01 02 00 00 07 24 01 05 00 01 00 0b 24 02
01 01 02 10 01 11 2b 00 09 05 84 0d 18 00 01 00
00 07 25 01 00 00 00 00 09 04 02 11 01 01 02 00
00 07 24 01 05 00 01 00 0b 24 02 01 02 01 08 01
11 2b 00 09 05 84 0d 18 00 01 00 00 07 25 01 00
00 00 00 09 04 02 12 01 01 02 00 00 07 24 01 05
00 01 00 0b 24 02 01 01 01 08 01 11 2b 00 09 05
84 0d 0c 00 01 00 00 07 25 01 00 00 00 00 09 04
03 00 01 03 00 00 00 09 21 00 01 00 01 22 1f 00
07 05 85 03 01 00 0a
)");
}

DeviceDescription parse (const Bytes& b) { return parseDescriptors (b.data(), b.size()); }
} // namespace

class UsbAudioTests final : public juce::UnitTest
{
public:
    UsbAudioTests() : juce::UnitTest ("USB audio driver", "LiveDAW") {}

    void runTest() override
    {
        beginTest ("An audio class 2 interface: clocks, formats, endpoints, feedback");
        {
            const auto raw = class2Interface();
            const auto d = parse (raw);
            expect (d.warnings.empty(), d.warnings.empty() ? juce::String() : juce::String (d.warnings.front()));
            expectEquals ((int) d.vendorId, 0x1234);
            expectEquals ((int) d.productId, 0x5678);
            expectEquals ((int) d.bcdUSB, 0x0200);
            expectEquals ((int) d.configurations.size(), 1);
            expectEquals ((int) d.configurations[0].functions.size(), 1);

            const auto& f = d.configurations[0].functions[0];
            expect (f.version == ClassVersion::uac2);
            expectEquals (f.controlInterface, 0);
            expectEquals ((int) f.bcdADC, 0x0200);
            expect (f.collection == std::vector<int> { 1, 2 });
            expect (f.midiInterfaces == std::vector<int> { 3 });
            expectEquals ((int) f.terminals.size(), 4);
            expectEquals (f.clockFor (1), 40);
            expectEquals (f.clockFor (4), 40);
            expect (f.sourcesBehind (40) == std::vector<int> { 41 });
            expect (f.clock (41) != nullptr && f.clock (41)->rateWritable());
            expect (f.clock (40) != nullptr && f.clock (40)->kind == ClockEntity::Kind::selector);

            expectEquals ((int) f.streaming.size(), 2);
            const auto& play = f.streaming[0];
            expectEquals (play.number, 1);
            expect (! play.isInput());
            expectEquals ((int) play.alts.size(), 1);
            const auto& a = play.alts[0];
            expectEquals (a.alt, 1);
            expectEquals (a.terminalLink, 1);
            expectEquals (a.channels, 32);
            expectEquals (a.subslotBytes, 4);
            expectEquals (a.bitResolution, 24);
            expect (a.pcm);
            expect (usable (a, f.version));
            expect (a.data.has_value() && a.data->address == 0x01 && a.data->sync() == SyncType::async);
            expectEquals ((int) a.data->maxPacketBytes, 1024);
            expect (a.feedback.has_value() && a.feedback->address == 0x81 && a.feedback->usage() == EndpointUsage::feedback);
            expectEquals (a.data->packetsPerSecond (Speed::high), 8000);
            expectEquals ((int) a.maxRate (Speed::high), 64000); // 8 frames of 32 x 4 bytes

            const auto& rec = f.streaming[1];
            expect (rec.isInput());
            expect (rec.alts[0].data.has_value() && rec.alts[0].data->address == 0x82);
            expect (! rec.alts[0].feedback.has_value());

            const auto text = describe (d, Speed::high, "Maker", "Interface", {}, raw.data(), raw.size());
            expect (text.find ("Sidecar can use: 32 out, 32 in") != std::string::npos, text);
            expect (text.find ("feedback on 0x81") != std::string::npos, text);
            expect (text.find ("12 01 00 02") != std::string::npos, text);
        }

        beginTest ("An audio class 1 interface: listed rates, a range, adaptive and synchronous");
        {
            const auto d = parse (class1Interface());
            expect (d.warnings.empty(), d.warnings.empty() ? juce::String() : juce::String (d.warnings.front()));
            const auto& f = d.configurations[0].functions[0];
            expect (f.version == ClassVersion::uac1);
            expect (f.collection == std::vector<int> { 1, 2 });
            expectEquals ((int) f.terminals.size(), 4);

            const auto& play = f.streaming[0].alts[0];
            expect (play.rates == std::vector<uint32_t> { 44100, 48000 });
            expect (play.rateControl);
            expect (play.pcm);
            expectEquals (play.channels, 2);
            expect (play.data->sync() == SyncType::adaptive);
            expectEquals (play.data->packetsPerSecond (Speed::full), 1000);
            expectEquals ((int) play.maxRate (Speed::full), 49000); // 49 frames of 4 bytes

            const auto& rec = f.streaming[1];
            expect (rec.isInput());
            expectEquals ((int) rec.alts.size(), 2);
            expect (rec.alts[0].data->sync() == SyncType::sync);
            expectEquals ((int) rec.alts[1].rateMin, 44100);
            expectEquals ((int) rec.alts[1].rateMax, 48000);
            expectEquals (rec.alts[1].subslotBytes, 3);
            expect (usable (rec.alts[1], f.version));

            const auto text = describe (d, Speed::full, {}, {}, {}, nullptr, 0);
            expect (text.find ("Sidecar can use: 2 out, 2 in") != std::string::npos, text);
        }

        beginTest ("A real class 1 interface (the owner's stereo one): every alternate setting, every rate fits");
        {
            const auto raw = ownersStereoInterface();
            expectEquals ((int) raw.size(), 1111);
            const auto d = parse (raw);
            expect (d.warnings.empty(), d.warnings.empty() ? juce::String() : juce::String (d.warnings.front()));
            expectEquals ((int) d.vendorId, 0x08bb);
            expectEquals ((int) d.productId, 0x29c0);
            expectEquals ((int) d.configurations.size(), 1);
            expectEquals ((int) d.configurations[0].functions.size(), 1);

            const auto& f = d.configurations[0].functions[0];
            expect (f.version == ClassVersion::uac1);
            expectEquals (f.controlInterface, 0);
            expect (f.collection == std::vector<int> { 1, 2 });
            expectEquals ((int) f.terminals.size(), 4);
            expect (f.midiInterfaces.empty());
            expectEquals ((int) f.streaming.size(), 2);

            const auto& play = f.streaming[0];
            expect (! play.isInput());
            expectEquals ((int) play.alts.size(), 4);
            const auto& p1 = play.alts[0];
            expectEquals (p1.terminalLink, 1);
            expectEquals (p1.channels, 2);
            expectEquals (p1.subslotBytes, 2);
            expectEquals (p1.bitResolution, 16);
            expect (p1.rates == std::vector<uint32_t> { 32000, 44100, 48000 });
            expect (! p1.rateControl);
            expect (p1.data.has_value() && p1.data->address == 0x02 && p1.data->sync() == SyncType::adaptive);
            expect (! p1.feedback.has_value());
            expectEquals ((int) p1.maxRate (Speed::full), 48000); // 48 frames of 2 x 2 bytes: 48 kHz exactly
            expectEquals (play.alts[3].channels, 1);
            expectEquals (play.alts[3].subslotBytes, 1);

            const auto& rec = f.streaming[1];
            expect (rec.isInput());
            expectEquals ((int) rec.alts.size(), 18);
            expect (rec.alts[0].rates == std::vector<uint32_t> { 48000 });
            expect (rec.alts[0].data->address == 0x84 && rec.alts[0].data->sync() == SyncType::async);
            expectEquals ((int) rec.alts[2].maxRate (Speed::full), 45000); // 44.1 kHz needs 45 frames a packet
            expect (rec.alts[14].rates == std::vector<uint32_t> { 11025 });
            expect (rec.alts[14].data->sync() == SyncType::sync);

            for (const auto& s : f.streaming)
                for (const auto& a : s.alts)
                {
                    expect (usable (a, f.version) == (a.subslotBytes >= 2), "alt " + juce::String (a.alt)); // not 8 bit
                    for (auto rate : a.rates)
                        expect (rate <= a.maxRate (Speed::full), "alt " + juce::String (a.alt) + " at " + juce::String (rate) + " Hz");
                }

            const auto text = describe (d, Speed::full, "Maker", "Interface", {}, raw.data(), raw.size());
            expect (text.find ("Sidecar can use: 2 out, 2 in") != std::string::npos, text);
            expect (text.find ("192 bytes a packet, 1000 a second, room up to 48000 Hz") != std::string::npos, text);
            expect (text.find ("8 bit in 1 byte, PCM") != std::string::npos, text);
            expect (text.find ("Descriptors (1111 bytes)") != std::string::npos, text);
        }

        beginTest ("Clock readings and RANGE replies");
        {
            Bytes reply;
            add (reply, { 2, 0,
                          0x44, 0xAC, 0, 0, 0x44, 0xAC, 0, 0, 0, 0, 0, 0,
                          0x80, 0xBB, 0, 0, 0x00, 0x77, 0x01, 0, 0x80, 0xBB, 0, 0 });
            const auto ranges = parseRangeReply (reply.data(), reply.size());
            expectEquals ((int) ranges.size(), 2);
            expect (ratesIn (ranges) == std::vector<uint32_t> { 44100, 48000, 96000 });
            expect (ratesIn ({ { 44100, 192000, 0 } }) == std::vector<uint32_t> { 44100, 48000, 88200, 96000, 176400, 192000 });
            expect (parseRangeReply (reply.data(), 13).empty()); // says two, carries less than one

            const auto d = parse (class2Interface());
            ClockReading r;
            r.clockId = 41;
            r.currentRate = 48000;
            r.valid = true;
            r.ranges = ranges;
            const auto text = describe (d, Speed::high, {}, {}, { r }, nullptr, 0);
            expect (text.find ("now 48000 Hz, valid; rates 44100, 48000, 96000") != std::string::npos, text);
        }

        beginTest ("Streaming: frames a packet, feedback, sample formats, which setting");
        {
            // An hour at 44.1 kHz, 1000 packets a second: 44 or 45 frames each, none lost.
            PacketClock c441 (44100, 1000, 49);
            uint64_t total = 0;
            int smallest = 1000, largest = 0;
            for (int i = 0; i < 3600 * 1000; ++i)
            {
                const int n = c441.next();
                total += (uint64_t) n;
                smallest = std::min (smallest, n);
                largest = std::max (largest, n);
            }
            expect (total == 44100ull * 3600ull);
            expectEquals (smallest, 44);
            expectEquals (largest, 45);

            PacketClock high (48000, 8000, 8);
            bool allSix = true;
            for (int i = 0; i < 80000; ++i)
                allSix = allSix && high.next() == 6;
            expect (allSix);

            // Feedback: what the interface asks for, never past the packet's room.
            PacketClock fb (48000, 1000, 49);
            fb.setFeedback (48.25);
            total = 0;
            for (int i = 0; i < 1000; ++i)
                total += (uint64_t) fb.next();
            expect (total == 48250, juce::String ((juce::int64) total));
            fb.setFeedback (60.0);
            expectEquals (fb.next(), 49);
            fb.setFeedback (0.0);
            expectEquals (fb.next(), 48);

            const uint8_t fs48[] = { 0x00, 0x00, 0x0C };       // 10.14: 48 frames a millisecond
            expectEquals (decodeFeedback (fs48, 3, 48.0), 48.0);
            const uint8_t fs441[] = { 0x66, 0x06, 0x0B };      // 10.14: 44.1
            expect (std::abs (decodeFeedback (fs441, 3, 44.1) - 44.1) < 0.001);
            const uint8_t hs6[] = { 0x00, 0x00, 0x06, 0x00 };  // 16.16: 6 frames a microframe
            expectEquals (decodeFeedback (hs6, 4, 6.0), 6.0);
            expectEquals (decodeFeedback (hs6, 4, 48.0, 8), 48.0); // a packet every 8 microframes
            const uint8_t fsIn1616[] = { 0x00, 0x00, 0x30, 0x00 }; // 16.16 at full speed, as some send
            expectEquals (decodeFeedback (fsIn1616, 4, 48.0), 48.0);
            const uint8_t nonsense[] = { 0xFF, 0xFF, 0xFF };
            expectEquals (decodeFeedback (nonsense, 3, 48.0), 0.0);
            expectEquals (decodeFeedback (fs48, 2, 48.0), 0.0);

            const float in[] = { 0.5f, -1.0f, 1.0f, 0.0f };
            uint8_t pcm16[8] {};
            toUsbPcm (in, 4, 2, 16, pcm16);
            const uint8_t want16[] = { 0x00, 0x40, 0x00, 0x80, 0xFF, 0x7F, 0x00, 0x00 };
            expect (std::equal (std::begin (want16), std::end (want16), pcm16));
            uint8_t pcm24[12] {};
            toUsbPcm (in, 4, 3, 24, pcm24);
            expect (pcm24[0] == 0x00 && pcm24[1] == 0x00 && pcm24[2] == 0x40);
            uint8_t pcm24in4[16] {};
            toUsbPcm (in, 4, 4, 24, pcm24in4);
            expect (pcm24in4[8] == 0x00 && pcm24in4[9] == 0xFF && pcm24in4[11] == 0x7F); // the low byte left empty
            float back[4] {};
            fromUsbPcm (pcm24, 4, 3, back);
            for (int i = 0; i < 4; ++i)
                expect (std::abs (back[i] - in[i]) < 1.0e-6f, juce::String (back[i]));

            const auto ownersDevice = parse (ownersStereoInterface());
            const auto& owners = ownersDevice.configurations[0].functions[0];
            auto play = chooseStream (owners, false, 48000, Speed::full);
            expect (play.valid() && play.interfaceNumber == 1 && play.alt.alt == 1 && play.alt.channels == 2);
            expect (! chooseStream (owners, false, 96000, Speed::full).valid());
            expectEquals ((int) chooseRate (owners, false, 48000, Speed::full), 48000);
            expectEquals ((int) chooseRate (owners, false, 96000, Speed::full), 48000);
            expectEquals ((int) chooseRate (owners, false, 32000, Speed::full), 32000);
            const auto rec = chooseStream (owners, true, 44100, Speed::full);
            expect (rec.valid() && rec.interfaceNumber == 2 && rec.alt.alt == 3);

            const auto c2Device = parse (class2Interface());
            const auto& c2 = c2Device.configurations[0].functions[0];
            play = chooseStream (c2, false, 48000, Speed::high);
            expect (play.valid() && play.alt.channels == 32);
            expect (! chooseStream (c2, false, 96000, Speed::high).valid()); // 8 frames a microframe at most

           #if ! defined(__linux__)
            UsbPlayer player;
            std::string error;
            expect (! player.start (-1, owners, 48000, Speed::full, 12, nullptr, error));
            expect (error == "not on this system", error);
           #endif
        }

        beginTest ("Broken descriptors: warnings, never a crash");
        {
            auto raw = class2Interface();
            raw.resize (raw.size() - 3);
            auto d = parse (raw);
            expect (! d.warnings.empty());
            expectEquals ((int) d.configurations.size(), 1);

            raw = class1Interface();
            raw[27] = 0; // the control interface's length: 0
            d = parse (raw);
            expect (! d.warnings.empty());

            expect (parseDescriptors (nullptr, 0).warnings.size() == 1);

            juce::Random random (1234);
            for (int i = 0; i < 2000; ++i)
            {
                auto bytes = i % 3 == 0 ? class2Interface() : i % 3 == 1 ? class1Interface() : ownersStereoInterface();
                for (int n = 0; n < 6; ++n)
                    bytes[(size_t) random.nextInt ((int) bytes.size())] = (uint8_t) random.nextInt (256);
                const auto fuzzed = parse (bytes);
                (void) describe (fuzzed, Speed::high, {}, {}, {}, bytes.data(), bytes.size());
            }
            expect (true);
        }
    }
};

static UsbAudioTests usbAudioTests;

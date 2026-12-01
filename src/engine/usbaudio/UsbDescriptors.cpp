#include "engine/usbaudio/UsbDescriptors.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <set>

namespace livedaw::usbaudio
{
namespace
{
constexpr uint8_t kDevice = 0x01, kConfiguration = 0x02, kInterface = 0x04, kEndpoint = 0x05, kAssociation = 0x0B;
constexpr uint8_t kCsInterface = 0x24, kCsEndpoint = 0x25;
constexpr int kClassAudio = 1, kSubControl = 1, kSubStreaming = 2, kSubMidi = 3;

uint16_t le16 (const uint8_t* p) noexcept { return (uint16_t) (p[0] | (p[1] << 8)); }
uint32_t le24 (const uint8_t* p) noexcept { return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16); }
uint32_t le32 (const uint8_t* p) noexcept { return le24 (p) | ((uint32_t) p[3] << 24); }

ClassVersion versionFromProtocol (int protocol) noexcept
{
    switch (protocol)
    {
        case 0x00: return ClassVersion::uac1;
        case 0x20: return ClassVersion::uac2;
        case 0x30: return ClassVersion::uac3;
        default:   return ClassVersion::unknown;
    }
}

std::string printed (const char* fmt, ...)
{
    char buffer[512];
    va_list args;
    va_start (args, fmt);
    std::vsnprintf (buffer, sizeof (buffer), fmt, args);
    va_end (args);
    return buffer;
}

/** Reads one configuration's descriptors after another; indices, not pointers, into vectors that grow. */
struct Parser
{
    DeviceDescription d;

    struct Association { int first = 0, count = 0; bool audio = false; };
    std::vector<Association> associations;

    int intfNumber = -1, intfAlt = 0, intfClass = 0, intfSub = 0, intfProtocol = 0;
    int functionIndex = -1, streamingIndex = -1, altIndex = -1;
    enum class Last { none, data, feedback } lastEndpoint = Last::none;

    Configuration* config() { return d.configurations.empty() ? nullptr : &d.configurations.back(); }
    AudioFunction* function() { auto* c = config(); return c != nullptr && functionIndex >= 0 ? &c->functions[(size_t) functionIndex] : nullptr; }
    AltSetting* alt()
    {
        auto* f = function();
        if (f == nullptr || streamingIndex < 0 || altIndex < 0)
            return nullptr;
        return &f->streaming[(size_t) streamingIndex].alts[(size_t) altIndex];
    }

    void warn (std::string s) { d.warnings.push_back (std::move (s)); }

    void device (const uint8_t* p, int len)
    {
        if (len < 18) return warn ("short device descriptor");
        d.bcdUSB = le16 (p + 2);
        d.deviceClass = p[4];
        d.vendorId = le16 (p + 8);
        d.productId = le16 (p + 10);
        d.bcdDevice = le16 (p + 12);
    }

    void configuration (const uint8_t* p, int len)
    {
        if (len < 9) return warn ("short configuration descriptor");
        Configuration c;
        c.numInterfaces = p[4];
        c.value = p[5];
        d.configurations.push_back (std::move (c));
        associations.clear();
        intfNumber = -1;
        functionIndex = streamingIndex = altIndex = -1;
        lastEndpoint = Last::none;
    }

    void association (const uint8_t* p, int len)
    {
        if (len < 8) return warn ("short interface association descriptor");
        associations.push_back ({ p[2], p[3], p[4] == kClassAudio });
    }

    int functionFor (int number)
    {
        auto* c = config();
        for (size_t i = 0; i < c->functions.size(); ++i)
        {
            const auto& col = c->functions[i].collection;
            if (std::find (col.begin(), col.end(), number) != col.end())
                return (int) i;
        }
        return c->functions.empty() ? -1 : (int) c->functions.size() - 1;
    }

    void interfaceDescriptor (const uint8_t* p, int len)
    {
        lastEndpoint = Last::none;
        altIndex = -1;
        if (len < 9) { intfNumber = -1; return warn ("short interface descriptor"); }
        intfNumber = p[2];
        intfAlt = p[3];
        intfClass = p[5];
        intfSub = p[6];
        intfProtocol = p[7];
        auto* c = config();
        if (c == nullptr || intfClass != kClassAudio)
            return;

        if (intfSub == kSubControl)
        {
            if (intfAlt != 0)
                return;
            AudioFunction f;
            f.version = versionFromProtocol (intfProtocol);
            f.controlInterface = intfNumber;
            for (const auto& a : associations)
                if (a.audio && intfNumber >= a.first && intfNumber < a.first + a.count)
                    for (int n = a.first; n < a.first + a.count; ++n)
                        if (n != intfNumber)
                            f.collection.push_back (n);
            c->functions.push_back (std::move (f));
            functionIndex = (int) c->functions.size() - 1;
            streamingIndex = -1;
            return;
        }

        if (intfSub != kSubStreaming && intfSub != kSubMidi)
            return;

        functionIndex = functionFor (intfNumber);
        if (functionIndex < 0)
        {
            // Streaming without a control interface before it: keep it, say so.
            AudioFunction f;
            f.version = versionFromProtocol (intfProtocol);
            c->functions.push_back (std::move (f));
            functionIndex = (int) c->functions.size() - 1;
            warn (printed ("interface %d streams without a control interface", intfNumber));
        }
        auto& f = c->functions[(size_t) functionIndex];

        if (intfSub == kSubMidi)
        {
            if (std::find (f.midiInterfaces.begin(), f.midiInterfaces.end(), intfNumber) == f.midiInterfaces.end())
                f.midiInterfaces.push_back (intfNumber);
            streamingIndex = -1;
            return;
        }

        auto s = std::find_if (f.streaming.begin(), f.streaming.end(), [this] (const StreamingInterface& x) { return x.number == intfNumber; });
        if (s == f.streaming.end())
        {
            StreamingInterface si;
            si.number = intfNumber;
            f.streaming.push_back (std::move (si));
            s = f.streaming.end() - 1;
        }
        streamingIndex = (int) (s - f.streaming.begin());
        if (intfAlt == 0)
            return; // no bandwidth: the interface idle
        AltSetting a;
        a.alt = intfAlt;
        s->alts.push_back (std::move (a));
        altIndex = (int) s->alts.size() - 1;
    }

    void controlEntity (const uint8_t* p, int len)
    {
        auto* f = function();
        if (f == nullptr || len < 3)
            return;
        const int subtype = p[2];

        if (f->version == ClassVersion::uac1)
        {
            if (subtype == 0x01 && len >= 8)
            {
                f->bcdADC = le16 (p + 3);
                const int n = p[7];
                f->collection.clear();
                for (int i = 0; i < n && 8 + i < len; ++i)
                    f->collection.push_back (p[8 + i]);
            }
            else if (subtype == 0x02 && len >= 12)
            {
                Terminal t;
                t.id = p[3]; t.input = true; t.type = le16 (p + 4); t.assocTerminal = p[6]; t.channels = p[7];
                f->terminals.push_back (t);
            }
            else if (subtype == 0x03 && len >= 9)
            {
                Terminal t;
                t.id = p[3]; t.type = le16 (p + 4); t.assocTerminal = p[6]; t.sourceId = p[7];
                f->terminals.push_back (t);
            }
            return;
        }

        if (f->version != ClassVersion::uac2)
            return;

        switch (subtype)
        {
            case 0x01:
                if (len >= 9) f->bcdADC = le16 (p + 3);
                break;
            case 0x02:
                if (len >= 17)
                {
                    Terminal t;
                    t.id = p[3]; t.input = true; t.type = le16 (p + 4); t.assocTerminal = p[6]; t.clockSource = p[7]; t.channels = p[8];
                    f->terminals.push_back (t);
                }
                break;
            case 0x03:
                if (len >= 12)
                {
                    Terminal t;
                    t.id = p[3]; t.type = le16 (p + 4); t.assocTerminal = p[6]; t.sourceId = p[7]; t.clockSource = p[8];
                    f->terminals.push_back (t);
                }
                break;
            case 0x0A:
                if (len >= 8)
                {
                    ClockEntity c;
                    c.id = p[3]; c.kind = ClockEntity::Kind::source; c.attributes = p[4]; c.controls = p[5]; c.assocTerminal = p[6];
                    f->clocks.push_back (c);
                }
                break;
            case 0x0B:
                if (len >= 5 && len >= 7 + p[4])
                {
                    ClockEntity c;
                    c.id = p[3]; c.kind = ClockEntity::Kind::selector;
                    for (int i = 0; i < p[4]; ++i)
                        c.inputs.push_back (p[5 + i]);
                    c.controls = p[5 + p[4]];
                    f->clocks.push_back (c);
                }
                break;
            case 0x0C:
                if (len >= 7)
                {
                    ClockEntity c;
                    c.id = p[3]; c.kind = ClockEntity::Kind::multiplier; c.inputs.push_back (p[4]); c.controls = p[5];
                    f->clocks.push_back (c);
                }
                break;
            default:
                break;
        }
    }

    void streamingFormat (const uint8_t* p, int len)
    {
        auto* a = alt();
        if (a == nullptr || len < 4)
            return;
        const int subtype = p[2];
        const bool v2 = versionFromProtocol (intfProtocol) == ClassVersion::uac2;

        if (subtype == 0x01) // AS_GENERAL
        {
            if (v2 && len >= 16)
            {
                a->terminalLink = p[3];
                a->formatType = p[5];
                a->pcm = p[5] == 1 && (le32 (p + 6) & 0x01) != 0;
                a->channels = p[10];
                a->channelConfig = le32 (p + 11);
            }
            else if (! v2 && len >= 7)
            {
                a->terminalLink = p[3];
                a->pcm = le16 (p + 5) == 0x0001;
            }
            return;
        }

        if (subtype != 0x02) // FORMAT_TYPE
            return;
        if (v2)
        {
            if (len >= 6)
            {
                a->formatType = p[3];
                if (p[3] == 1)
                {
                    a->subslotBytes = p[4];
                    a->bitResolution = p[5];
                }
            }
            return;
        }
        if (len < 8)
            return;
        a->formatType = p[3];
        if (p[3] != 1)
            return;
        a->channels = p[4];
        a->subslotBytes = p[5];
        a->bitResolution = p[6];
        const int rates = p[7];
        if (rates == 0)
        {
            if (len >= 14)
            {
                a->rateMin = le24 (p + 8);
                a->rateMax = le24 (p + 11);
            }
        }
        else
        {
            for (int i = 0; i < rates && 8 + 3 * i + 3 <= len; ++i)
                a->rates.push_back (le24 (p + 8 + 3 * i));
        }
    }

    void endpoint (const uint8_t* p, int len)
    {
        lastEndpoint = Last::none;
        auto* a = alt();
        if (a == nullptr)
            return;
        if (len < 7)
            return warn ("short endpoint descriptor");
        Endpoint e;
        e.address = p[2];
        e.attributes = p[3];
        const auto size = le16 (p + 4);
        e.maxPacketBytes = (uint16_t) (size & 0x07FF);
        e.transactionsPerInterval = 1 + ((size >> 11) & 0x03);
        e.interval = p[6];
        if (len >= 9)
        {
            e.refresh = p[7];
            e.syncAddress = p[8];
        }
        if (! e.isIsochronous())
            return;

        const bool feedback = e.usage() == EndpointUsage::feedback
                           || (a->data.has_value() && a->data->isIn() != e.isIn());
        if (! a->data.has_value() && e.usage() != EndpointUsage::feedback)
        {
            a->data = e;
            lastEndpoint = Last::data;
        }
        else if (feedback && ! a->feedback.has_value())
        {
            a->feedback = e;
            lastEndpoint = Last::feedback;
        }
        else
        {
            warn (printed ("interface %d alt %d: extra endpoint 0x%02x", intfNumber, a->alt, e.address));
        }
    }

    void endpointGeneral (const uint8_t* p, int len)
    {
        auto* a = alt();
        if (a == nullptr || lastEndpoint != Last::data || len < 4 || p[2] != 0x01)
            return;
        const bool v2 = versionFromProtocol (intfProtocol) == ClassVersion::uac2;
        a->maxPacketsOnly = (p[3] & 0x80) != 0;
        if (! v2)
            a->rateControl = (p[3] & 0x01) != 0;
    }

    void parse (const uint8_t* data, size_t size)
    {
        size_t pos = 0;
        while (pos + 2 <= size)
        {
            const int len = data[pos];
            const int type = data[pos + 1];
            if (len < 2)
                return warn (printed ("descriptor of length %d at byte %zu: stopped there", len, pos));
            if (pos + (size_t) len > size)
                return warn (printed ("descriptor at byte %zu runs past the end: stopped there", pos));
            const uint8_t* p = data + pos;

            if (type == kDevice)
                device (p, len);
            else if (type == kConfiguration)
                configuration (p, len);
            else if (config() != nullptr)
            {
                if (type == kAssociation)
                    association (p, len);
                else if (type == kInterface)
                    interfaceDescriptor (p, len);
                else if (type == kEndpoint)
                    endpoint (p, len);
                else if (type == kCsInterface && intfClass == kClassAudio && intfSub == kSubControl)
                    controlEntity (p, len);
                else if (type == kCsInterface && intfClass == kClassAudio && intfSub == kSubStreaming)
                    streamingFormat (p, len);
                else if (type == kCsEndpoint && intfClass == kClassAudio && intfSub == kSubStreaming)
                    endpointGeneral (p, len);
            }
            pos += (size_t) len;
        }
        if (pos != size)
            warn (printed ("%zu stray bytes at the end", size - pos));
    }
};

std::string hexByte (uint8_t b) { return printed ("%02x", b); }

const char* clockKind (uint8_t attributes) noexcept
{
    switch (attributes & 0x03)
    {
        case 0:  return "external";
        case 1:  return "internal, fixed";
        case 2:  return "internal, variable";
        default: return "internal, programmable";
    }
}

std::string joinRates (const std::vector<uint32_t>& rates)
{
    std::string s;
    for (auto r : rates)
        s += (s.empty() ? "" : ", ") + std::to_string (r);
    return s;
}

std::string syncText (const AudioFunction& f, const AltSetting& a)
{
    const auto& e = *a.data;
    switch (e.sync())
    {
        case SyncType::async:
            if (e.isIn())
                return e.usage() == EndpointUsage::implicitFeedbackData ? "asynchronous, its timing also drives playback" : "asynchronous";
            if (a.feedback.has_value())
                return printed ("asynchronous, feedback on 0x%02x", a.feedback->address);
            for (const auto& s : f.streaming)
                for (const auto& other : s.alts)
                    if (other.data.has_value() && other.data->isIn() && other.data->usage() == EndpointUsage::implicitFeedbackData)
                        return "asynchronous, timing from the recording stream";
            return "asynchronous, no feedback endpoint (timing from the recording stream assumed)";
        case SyncType::adaptive: return "adaptive";
        case SyncType::sync:     return "synchronous";
        case SyncType::none:
        default:                 return "no synchronisation given";
    }
}
} // namespace

int Endpoint::packetsPerSecond (Speed speed) const noexcept
{
    const int exponent = std::clamp ((int) interval, 1, 16) - 1;
    switch (speed)
    {
        case Speed::low:
        case Speed::full:
            return 1000 >> std::min (exponent, 9);
        case Speed::high:
        case Speed::super:
        case Speed::superPlus:
            return 8000 >> std::min (exponent, 12);
        case Speed::unknown:
        case Speed::wireless:
        default:
            return 0;
    }
}

uint32_t AltSetting::maxRate (Speed speed) const noexcept
{
    if (! data.has_value() || channels <= 0 || subslotBytes <= 0)
        return 0;
    const int pps = data->packetsPerSecond (speed);
    const int frames = data->maxPacketBytes * data->transactionsPerInterval / (channels * subslotBytes);
    return pps > 0 && frames > 0 ? (uint32_t) (frames * pps) : 0;
}

bool StreamingInterface::isInput() const noexcept
{
    for (const auto& a : alts)
        if (a.data.has_value())
            return a.data->isIn();
    return false;
}

const Terminal* AudioFunction::terminal (int id) const noexcept
{
    for (const auto& t : terminals)
        if (t.id == id)
            return &t;
    return nullptr;
}

const ClockEntity* AudioFunction::clock (int id) const noexcept
{
    for (const auto& c : clocks)
        if (c.id == id)
            return &c;
    return nullptr;
}

int AudioFunction::clockFor (int terminalId) const noexcept
{
    const auto* t = terminal (terminalId);
    return t != nullptr ? t->clockSource : 0;
}

std::vector<int> AudioFunction::sourcesBehind (int clockId) const
{
    std::vector<int> sources;
    std::set<int> seen;
    std::vector<int> todo { clockId };
    while (! todo.empty())
    {
        const int id = todo.back();
        todo.pop_back();
        if (! seen.insert (id).second)
            continue;
        const auto* c = clock (id);
        if (c == nullptr)
            continue;
        if (c->kind == ClockEntity::Kind::source)
            sources.push_back (id);
        else
            todo.insert (todo.end(), c->inputs.rbegin(), c->inputs.rend());
    }
    return sources;
}

DeviceDescription parseDescriptors (const uint8_t* data, size_t size)
{
    Parser p;
    if (data == nullptr || size == 0)
    {
        p.warn ("no descriptors");
        return p.d;
    }
    p.parse (data, size);
    return p.d;
}

std::vector<RateRange> parseRangeReply (const uint8_t* data, size_t size)
{
    std::vector<RateRange> ranges;
    if (data == nullptr || size < 2)
        return ranges;
    const int n = le16 (data);
    for (int i = 0; i < n && 2 + 12 * (size_t) i + 12 <= size; ++i)
    {
        const uint8_t* p = data + 2 + 12 * i;
        ranges.push_back ({ le32 (p), le32 (p + 4), le32 (p + 8) });
    }
    return ranges;
}

std::vector<uint32_t> ratesIn (const std::vector<RateRange>& ranges)
{
    static constexpr uint32_t common[] { 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };
    std::set<uint32_t> rates;
    for (const auto& r : ranges)
    {
        if (r.min == r.max)
        {
            if (r.min > 0)
                rates.insert (r.min);
            continue;
        }
        for (auto c : common)
            if (c >= r.min && c <= r.max && (r.step == 0 || (c - r.min) % r.step == 0))
                rates.insert (c);
    }
    return { rates.begin(), rates.end() };
}

bool usable (const AltSetting& a, ClassVersion version) noexcept
{
    return (version == ClassVersion::uac1 || version == ClassVersion::uac2)
        && a.pcm && a.formatType == 1 && a.channels > 0
        && (a.subslotBytes == 2 || a.subslotBytes == 3 || a.subslotBytes == 4)
        && a.data.has_value() && a.data->isIsochronous();
}

const char* toString (ClassVersion v) noexcept
{
    switch (v)
    {
        case ClassVersion::uac1: return "audio class 1";
        case ClassVersion::uac2: return "audio class 2";
        case ClassVersion::uac3: return "audio class 3";
        case ClassVersion::unknown:
        default:                 return "an unknown audio class";
    }
}

const char* toString (SyncType s) noexcept
{
    switch (s)
    {
        case SyncType::async:    return "asynchronous";
        case SyncType::adaptive: return "adaptive";
        case SyncType::sync:     return "synchronous";
        case SyncType::none:
        default:                 return "none";
    }
}

const char* toString (Speed s) noexcept
{
    switch (s)
    {
        case Speed::low:       return "low speed (1.5 Mbit/s)";
        case Speed::full:      return "full speed (12 Mbit/s)";
        case Speed::high:      return "high speed (480 Mbit/s)";
        case Speed::wireless:  return "wireless";
        case Speed::super:     return "SuperSpeed (5 Gbit/s)";
        case Speed::superPlus: return "SuperSpeed+ (10 Gbit/s)";
        case Speed::unknown:
        default:               return "speed unknown";
    }
}

std::string describe (const DeviceDescription& d, Speed speed, const std::string& maker, const std::string& product,
                      const std::vector<ClockReading>& clocks, const uint8_t* raw, size_t rawSize)
{
    std::string out;
    auto line = [&out] (const std::string& s) { out += s; out += '\n'; };

    std::string name = maker;
    if (! product.empty())
        name += (name.empty() ? "" : " ") + product;
    line (printed ("%s (%04x:%04x), USB %x.%02x, %s", name.empty() ? "USB device" : name.c_str(),
                  d.vendorId, d.productId, d.bcdUSB >> 8, d.bcdUSB & 0xff, toString (speed)));

    for (const auto& c : d.configurations)
    {
        line (printed ("Configuration %d, %d interfaces", c.value, c.numInterfaces));
        if (c.functions.empty())
            line ("  no audio function");

        for (const auto& f : c.functions)
        {
            std::string streams;
            for (const auto& s : f.streaming)
                streams += (streams.empty() ? "" : ", ") + std::to_string (s.number);
            line (printed ("  %s, control interface %d%s%s", toString (f.version), f.controlInterface,
                          streams.empty() ? "" : ", streaming interfaces ", streams.c_str()));

            for (const auto& clk : f.clocks)
            {
                std::string text;
                if (clk.kind == ClockEntity::Kind::source)
                {
                    text = printed ("    Clock %d: %s, rate %s%s", clk.id, clockKind (clk.attributes),
                                   clk.rateWritable() ? "settable" : clk.rateReadable() ? "read only" : "not readable",
                                   (clk.attributes & 0x04) != 0 ? ", follows USB's frames" : "");
                }
                else
                {
                    std::string ins;
                    for (auto i : clk.inputs)
                        ins += (ins.empty() ? "" : ", ") + std::to_string (i);
                    text = printed ("    Clock %s %d: from %s", clk.kind == ClockEntity::Kind::selector ? "selector" : "multiplier",
                                   clk.id, ins.c_str());
                }
                for (const auto& r : clocks)
                {
                    if (r.clockId != clk.id)
                        continue;
                    if (! r.error.empty())
                        text += "; asking it failed: " + r.error;
                    if (r.currentRate.has_value())
                        text += printed ("; now %u Hz", *r.currentRate);
                    if (r.valid.has_value())
                        text += *r.valid ? ", valid" : ", NOT valid (no clock signal)";
                    if (r.selected.has_value())
                        text += printed ("; input %d chosen", *r.selected);
                    if (! r.ranges.empty())
                        text += "; rates " + joinRates (ratesIn (r.ranges));
                }
                line (text);
            }

            int playback = 0, recording = 0;
            for (const auto& s : f.streaming)
            {
                const bool in = s.isInput();
                const int link = s.alts.empty() ? 0 : s.alts.front().terminalLink;
                std::string clockText;
                if (f.version == ClassVersion::uac2 && link != 0)
                    if (const int clk = f.clockFor (link); clk != 0)
                        clockText = printed (", clock %d", clk);
                line (printed ("    %s: interface %d, terminal %d%s", in ? "Recording" : "Playback", s.number, link, clockText.c_str()));
                if (s.alts.empty())
                    line ("      no formats");

                for (const auto& a : s.alts)
                {
                    std::string text = printed ("      alt %d: %d ch, %d bit in %d %s%s", a.alt, a.channels, a.bitResolution, a.subslotBytes,
                                               a.subslotBytes == 1 ? "byte" : "bytes", a.pcm ? ", PCM" : ", not PCM");
                    if (! a.rates.empty())
                        text += ", " + joinRates (a.rates) + " Hz";
                    else if (a.rateMax != 0)
                        text += printed (", %u to %u Hz", a.rateMin, a.rateMax);
                    line (text);
                    if (a.data.has_value())
                    {
                        const auto& e = *a.data;
                        const int pps = e.packetsPerSecond (speed);
                        std::string ep = printed ("        %s 0x%02x, %s; %d bytes", e.isIn() ? "in" : "out", e.address, syncText (f, a).c_str(),
                                                 e.maxPacketBytes);
                        if (e.transactionsPerInterval > 1)
                            ep += printed (" x %d", e.transactionsPerInterval);
                        ep += pps > 0 ? printed (" a packet, %d a second", pps) : printed (" a packet, interval %d", e.interval);
                        if (const auto max = a.maxRate (speed); max != 0)
                            ep += printed (", room up to %u Hz", max);
                        if (a.maxPacketsOnly)
                            ep += ", full packets only";
                        line (ep);
                    }
                    else
                    {
                        line ("        no isochronous endpoint");
                    }
                    if (a.feedback.has_value())
                        line (printed ("        feedback %s 0x%02x, %d bytes", a.feedback->isIn() ? "in" : "out", a.feedback->address,
                                      a.feedback->maxPacketBytes));

                    if (usable (a, f.version))
                        (in ? recording : playback) = std::max (in ? recording : playback, a.channels);
                }
            }
            for (auto m : f.midiInterfaces)
                line (printed ("    MIDI: interface %d (not used yet)", m));

            if (f.version == ClassVersion::uac3)
                line ("  Sidecar can't use audio class 3 yet");
            else if (playback == 0 && recording == 0)
                line ("  Sidecar can use: nothing (no PCM format it can stream)");
            else
                line (printed ("  Sidecar can use: %d out, %d in", playback, recording));
        }
    }

    for (const auto& w : d.warnings)
        line ("Warning: " + w);

    if (raw != nullptr && rawSize > 0)
    {
        line (printed ("Descriptors (%zu bytes):", rawSize));
        std::string row;
        for (size_t i = 0; i < rawSize; ++i)
        {
            row += (row.empty() ? "" : " ") + hexByte (raw[i]);
            if (i % 16 == 15 || i + 1 == rawSize)
            {
                line (row);
                row.clear();
            }
        }
    }
    return out;
}
} // namespace livedaw::usbaudio

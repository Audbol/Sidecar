#include "engine/usbaudio/UsbFs.h"

#include <algorithm>

#if defined(__linux__)
 #include <cerrno>
 #include <cstring>
 #include <linux/usbdevice_fs.h>
 #include <sys/ioctl.h>
#endif

namespace livedaw::usbaudio
{
#if defined(__linux__)
namespace
{
std::string failed (const char* what)
{
    return std::string (what) + ": " + std::strerror (errno);
}

bool connectDriver (int fd, int number, bool connect)
{
    usbdevfs_ioctl command {};
    command.ifno = number;
    command.ioctl_code = connect ? USBDEVFS_CONNECT : USBDEVFS_DISCONNECT;
    command.data = nullptr;
    return ::ioctl (fd, USBDEVFS_IOCTL, &command) >= 0;
}
} // namespace

Speed UsbFs::speed() const noexcept
{
   #ifdef USBDEVFS_GET_SPEED
    const int s = ::ioctl (fd, USBDEVFS_GET_SPEED);
    return s >= 0 && s <= 6 ? (Speed) s : Speed::unknown;
   #else
    return Speed::unknown;
   #endif
}

bool UsbFs::claim (int number, bool takeFromSystem, std::string& error) const
{
    // ENODATA: no driver had it.
    if (takeFromSystem && ! connectDriver (fd, number, false) && errno != ENODATA)
    {
        error = failed ("taking the interface from the system");
        return false;
    }
    unsigned int n = (unsigned int) number;
    if (::ioctl (fd, USBDEVFS_CLAIMINTERFACE, &n) < 0)
    {
        error = failed ("claiming the interface");
        return false;
    }
    return true;
}

void UsbFs::release (int number, bool giveBackToSystem) const
{
    unsigned int n = (unsigned int) number;
    ::ioctl (fd, USBDEVFS_RELEASEINTERFACE, &n);
    if (giveBackToSystem)
        connectDriver (fd, number, true);
}

bool UsbFs::setAlt (int number, int alt, std::string& error) const
{
    usbdevfs_setinterface s {};
    s.interface = (unsigned int) number;
    s.altsetting = (unsigned int) alt;
    if (::ioctl (fd, USBDEVFS_SETINTERFACE, &s) < 0)
    {
        error = failed ("choosing the alternate setting");
        return false;
    }
    return true;
}

int UsbFs::control (uint8_t requestType, uint8_t request, uint16_t value, uint16_t index,
                    uint8_t* data, uint16_t length, unsigned timeoutMs, std::string& error) const
{
    usbdevfs_ctrltransfer t {};
    t.bRequestType = requestType;
    t.bRequest = request;
    t.wValue = value;
    t.wIndex = index;
    t.wLength = length;
    t.timeout = timeoutMs;
    t.data = data;
    const int r = ::ioctl (fd, USBDEVFS_CONTROL, &t);
    if (r < 0)
        error = failed ("a control request");
    return r;
}
#else
Speed UsbFs::speed() const noexcept { return Speed::unknown; }
bool UsbFs::claim (int, bool, std::string& error) const { error = "not on this system"; return false; }
void UsbFs::release (int, bool) const {}
bool UsbFs::setAlt (int, int, std::string& error) const { error = "not on this system"; return false; }
int UsbFs::control (uint8_t, uint8_t, uint16_t, uint16_t, uint8_t*, uint16_t, unsigned, std::string& error) const
{
    error = "not on this system";
    return -1;
}
#endif

std::vector<ClockReading> readClocks (const UsbFs& usb, const AudioFunction& f, std::string& error)
{
    std::vector<ClockReading> readings;
    if (f.version != ClassVersion::uac2 || f.clocks.empty() || f.controlInterface < 0)
        return readings;
    if (! usb.claim (f.controlInterface, true, error))
        return readings;

    // Class 2 requests to an entity of the control interface: class, interface, device to host.
    constexpr uint8_t kGet = 0xA1, kCur = 0x01, kRange = 0x02;
    constexpr uint16_t kRateOrChoice = 0x0100, kValid = 0x0200;
    constexpr unsigned kTimeout = 1000;

    for (const auto& c : f.clocks)
    {
        ClockReading r;
        r.clockId = c.id;
        const auto index = (uint16_t) ((c.id << 8) | (f.controlInterface & 0xff));
        std::string e;

        if (c.kind == ClockEntity::Kind::source)
        {
            if ((c.controls & 0x03) != 0)
            {
                uint8_t cur[4] {};
                if (usb.control (kGet, kCur, kRateOrChoice, index, cur, 4, kTimeout, e) == 4)
                    r.currentRate = (uint32_t) cur[0] | ((uint32_t) cur[1] << 8) | ((uint32_t) cur[2] << 16) | ((uint32_t) cur[3] << 24);

                // The number of ranges first, then all of them, as interfaces expect.
                uint8_t count[2] {};
                if (usb.control (kGet, kRange, kRateOrChoice, index, count, 2, kTimeout, e) == 2)
                {
                    const int n = std::min (count[0] | (count[1] << 8), 64);
                    if (n > 0)
                    {
                        std::vector<uint8_t> all ((size_t) (2 + 12 * n));
                        const int got = usb.control (kGet, kRange, kRateOrChoice, index, all.data(), (uint16_t) all.size(), kTimeout, e);
                        if (got > 0)
                            r.ranges = parseRangeReply (all.data(), (size_t) got);
                    }
                }
            }
            if ((c.controls & 0x0C) != 0)
            {
                uint8_t v = 0;
                if (usb.control (kGet, kCur, kValid, index, &v, 1, kTimeout, e) == 1)
                    r.valid = v != 0;
            }
        }
        else if (c.kind == ClockEntity::Kind::selector && (c.controls & 0x03) != 0)
        {
            uint8_t v = 0;
            if (usb.control (kGet, kCur, kRateOrChoice, index, &v, 1, kTimeout, e) == 1)
                r.selected = v;
        }
        r.error = e;
        readings.push_back (std::move (r));
    }

    usb.release (f.controlInterface, true);
    return readings;
}
} // namespace livedaw::usbaudio

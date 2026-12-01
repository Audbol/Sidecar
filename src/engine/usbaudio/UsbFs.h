#pragma once

// Sidecar's own USB audio driver (docs/ANDROID-USB-AUDIO.md): Linux's usbfs on a USB device's
// file descriptor, which Android's UsbDeviceConnection hands over. Android's Java USB API can't
// do isochronous transfers, and usbfs is what both Android and a Linux computer have.

#include "engine/usbaudio/UsbDescriptors.h"

#include <string>
#include <vector>

namespace livedaw::usbaudio
{
/** Doesn't own the descriptor. On systems without usbfs every call fails ("not on this system"). */
class UsbFs
{
public:
    explicit UsbFs (int fileDescriptor) noexcept : fd (fileDescriptor) {}

    Speed speed() const noexcept;

    /** Claims an interface; takeFromSystem first makes the system's own driver let go of it. */
    bool claim (int number, bool takeFromSystem, std::string& error) const;
    /** Releases it; giveBackToSystem lets the system's own driver have it again. */
    void release (int number, bool giveBackToSystem) const;
    bool setAlt (int number, int alt, std::string& error) const;
    /** A control transfer: the bytes moved, or -1 with error set. */
    int control (uint8_t requestType, uint8_t request, uint16_t value, uint16_t index,
                 uint8_t* data, uint16_t length, unsigned timeoutMs, std::string& error) const;

private:
    int fd;
};

/** Class 2: asks each clock entity of the function its rate, whether it's valid, its rates and
    (selectors) its choice. Claims the control interface for the time, which takes the interface
    from the system's own driver; it's offered back afterwards. Empty for class 1. */
std::vector<ClockReading> readClocks (const UsbFs& usb, const AudioFunction& function, std::string& error);
} // namespace livedaw::usbaudio

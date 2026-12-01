#pragma once

// Sidecar's own USB audio driver (docs/ANDROID-USB-AUDIO.md): Android's side, through
// packaging/android/java/org/sidecar/usb/UsbAudio.java. Finding USB devices with an audio
// interface, the user's permission, and opening them; usbfs (UsbFs.h) does the rest on the
// file descriptor. Call from the message thread. Elsewhere than on Android: no devices.

#include <cstdint>
#include <string>
#include <vector>

namespace livedaw::usbaudio::androidusb
{
struct DeviceEntry
{
    std::string name;            // Android's name for it, e.g. /dev/bus/usb/001/002
    int vendorId = 0, productId = 0;
    bool permitted = false;
    std::string maker, product;
};

/** Whether the Java side (UsbAudio.java) is in the app: false everywhere but Android. */
bool available();
std::vector<DeviceEntry> listDevices();
/** Shows Android's question; listDevices() says when it's been answered yes. */
void requestPermission (const std::string& name);
/** The device's file descriptor, opening it if needed; -1 without permission or when it fails. */
int open (const std::string& name);
/** The descriptors of an open device, as usbfs gives them (UsbDescriptors.h). */
std::vector<uint8_t> rawDescriptors (const std::string& name);
void close (const std::string& name);
/** Android's id for the built-in speaker (an audio output), 0 when there's none. */
int builtInSpeaker();
} // namespace livedaw::usbaudio::androidusb

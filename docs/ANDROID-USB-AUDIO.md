# Sidecar's own USB audio driver for Android (plan)

Android's audio (AAudio, through Oboe) is fast only where the tablet's own audio hardware has
a direct path to apps. A USB interface goes through Android's mixer: often tens of
milliseconds round trip, and on many tablets only one or two channels. Sidecar already asks
Android for its fastest mode (exclusive, low latency), so nothing above Android's audio path
can do better.

The way past it is to drive the interface ourselves: Sidecar takes the USB interface over
from Android and streams audio to and from it directly. That gives every channel the
interface has, the interface's own clock, and a latency set by Sidecar's buffer, not
Android's.

## Scope

- **In:** class-compliant USB Audio Class 1 and 2 interfaces (the ones a Mac runs without a
  maker's driver), PCM at 16, 24 or 32 bits, 44.1 to 192 kHz, full speed and high speed USB, Android 10
  and newer (the app's minimum).
- **Out, for now:** USB Audio Class 3, DSD, interfaces that need a maker's driver, the
  interface's own mixer and level controls, USB MIDI (see "Known limits").
- Oboe stays: for the tablet's own audio, and whenever no interface is plugged in or allowed.

## How it works

```
Java (UsbAudio.java)                      native (src/engine/usbaudio/)
  list devices, ask permission    ->        Descriptors   parse what the interface is
  open, claim the audio interfaces          Controls      sample rate, clock source
  (Android's own driver lets go)            Streamer      isochronous transfers, feedback
  hand over the file descriptor   ->        UsbAudioIODevice   a JUCE audio device type
  and the raw descriptors                    -> MixerEngine, as with any other device
  report unplugging               ->
```

**Java side** (`packaging/android/java/org/sidecar/usb/UsbAudio.java`, compiled by
`build-android.ps1` next to JUCE's classes): finds devices with an audio-class interface,
asks the user's permission, opens the device and claims its audio control and streaming
interfaces with `force`, which makes Android's own USB audio driver let go. It passes the
file descriptor and `getRawDescriptors()` to native code, and reports unplugging
(`ACTION_USB_DEVICE_DETACHED`). An intent filter for audio-class devices lets Android offer
Sidecar when an interface is plugged in; "always open with Sidecar" there saves the
permission question next time.

**Native side**, in layers. The lower ones are plain C++ with no JUCE and no Android, so the
tests run on every platform:

- **Descriptors:** the audio class version; terminals; for class 2 the clock sources,
  selectors and multipliers; each streaming interface's alternate settings (channels, slot
  size, bit depth, class 1 sample rates); endpoints (address, packet size, interval,
  synchronisation type, explicit feedback endpoint or implicit feedback).
- **Controls:** class 1 sets the rate on the endpoint; class 2 asks the clock source for its
  rates (RANGE), sets one (CUR) and checks the clock is valid, choosing a clock selector's
  input where there is one.
- **Streamer:** isochronous transfers through Linux's usbdevfs on the descriptor Android
  gave us (submit, reap and discard URBs, set the alternate setting, control requests).
  Android's Java USB API can't do isochronous transfers, so this is native. Each direction
  keeps a few URBs in flight, each a few packets long (1 ms at full speed, 125 us per
  packet at high speed). How much the playback side sends per packet follows the
  interface's clock:
  - asynchronous interfaces send feedback (10.14 or 16.16 fixed point), smoothed;
  - implicit feedback interfaces: playback packets follow the sizes of the recorded ones;
  - adaptive and synchronous interfaces: the nominal rate with a fractional accumulator.
- **UsbAudioIODevice** and its device type (a `juce::AudioIODeviceType`, as
  `src/engine/VirtualAudioDevice` is): names, channels, sample rates and buffer sizes. One
  high-priority thread reaps the recording URBs, converts to float, calls the engine in
  blocks of the chosen buffer size through small FIFOs (a packet carries 47, 48 or 49 frames
  at 48 kHz), converts the engine's output and refills the playback URBs. It registers next
  to Oboe on Android only (`Main.cpp`, where the virtual device type is added).

**Priority.** An app can't normally give its own thread real-time priority on Android;
AAudio's callbacks get it from Android's audio server. What works best is measured in step 3:
Android's performance hints (ADPF, Android 12+) to keep the CPU clocks up, the highest
priority an app may set, a fast CPU core, and a thread started from an AAudio callback
(which inherits that callback's real-time priority).

**Latency target:** under 10 ms round trip at 48 kHz with a 64-sample buffer on a USB 2
interface, where the tablet's USB controller allows it.

## Steps

0. **Baseline** (already in the plan, 7a): the arm64 build on a real tablet with Oboe, a
   USB interface's channels and round-trip latency through Android's path. The number to
   beat.
1. **Find and describe.** The Java side (permission, claiming, unplugging), the descriptor
   parser, and a USB report in Sidecar's audio settings: each interface's class version,
   channels, rates and synchronisation. Unit tests with the descriptors of the owner's
   interfaces. Done when both of the owner's USB interfaces (a 32 x 32 USB 2 console card
   and a stereo USB 1 mixer) are described correctly.
2. **Playback.** Set the alternate setting and the rate, stream a test tone, follow the
   feedback. Done when the tone runs clean for 10 minutes on both interfaces with no clicks
   and no drift.
3. **Recording and full duplex.** Implicit feedback, the JUCE device type, the engine
   running on it, the priority options above measured, round-trip latency measured with a
   loopback cable. Done when a 1-hour run shows no dropouts at the target buffer.
4. **Into the app.** The device type in the audio settings ("USB direct"), picked when an
   allowed interface is plugged in, back to Oboe when it's unplugged (the audio watchdog),
   never opened by itself in safe mode, errors in the event log; `docs/ANDROID.md`,
   CHANGELOG, the start-up notice's percentages, a private test build.
5. **Later.** USB MIDI on the same device (see below), quirks for interfaces testers report,
   keeping audio going with the screen off (a foreground service).

## Testing

- **Every platform, in the test suite:** descriptor parsing from saved descriptor dumps,
  feedback decoding, packet sizes over a long run (frame count exact), the FIFO's block
  sizes, sample format conversion.
- **Linux, optional:** usbdevfs is Linux's, so the streamer also runs on a Linux computer or
  a Raspberry Pi; a small test program there can play and loop audio without Android.
- **The tablet:** debugging over Wi-Fi (wireless debugging), since the interface takes the
  USB port; a loopback cable from an output to an input for latency; long runs counting
  missed packets and URB errors.

## Known limits and risks

- **USB MIDI:** taking the interface from Android also takes its USB MIDI ports, if it has
  any, away from Android's MIDI. Class-compliant USB MIDI is simple (bulk transfers), so the
  driver can carry it later (step 5).
- **Priority** (above) is the main unknown: it decides how small the buffer can go.
- **Tablets' USB controllers** differ; some handle high-speed isochronous transfers poorly.
  Bus-powered interfaces may want more power than a tablet gives.
- **Interface quirks** (the order of the rate and alternate setting requests, requests
  ignored): a table filled from tests. Linux's own USB audio driver is GPL 2 only and can't
  be copied into Sidecar (AGPL 3): work from the USB-IF specifications and measurements.

## References

To keep in the reference library (`Sidecar-reference`), public documents only:

- USB-IF: Device Class Definition for Audio Devices 1.0 and 2.0, and their Audio Data
  Formats documents.
- Linux: `linux/usbdevice_fs.h` (in the NDK), the usbdevfs interface.
- Android: `UsbManager`, `UsbDeviceConnection`, USB host and accessory guide; AAudio and
  performance hint (ADPF) documentation.

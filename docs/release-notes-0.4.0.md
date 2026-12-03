# Sidecar 0.4.0 (beta)

**Your computer's audio as routing groups:** on the WING and the Universal Mixer, the
computer's audio devices are groups of their own, VIRGIL (Virgil's network soundcard) and
INTERFACE (any other audio device), with their own channel names and as many tiles as the
device has channels, instead of standing in for the console's LOCAL IN or AES50. Shows,
scenes and presets saved before move their patches across when they load and sound as
before; the INTERFACE PATCH page is gone.

**Virgil without ASIO:** a "Virgil" audio device type uses Virgil's network soundcard
directly on Windows, macOS and Linux, on Virgil's network clock (no resampling, no drift). If
Virgil's service stops, the inputs go silent while the mixer carries on, and Sidecar picks
Virgil up again when it's back. It needs Virgil 0.8.4 or later.

**Virgil + another device:** Virgil and a second audio device (an ASIO interface, say) as one
device, both at once. Virgil leads the clock; the second device comes across through a
resampler that follows the drift between the two, at the cost of a few milliseconds on that
device's channels. Either one can drop out and come back while the other carries on.

**Tablets:** a console opens on its screen, and the rest of the surface shows one part at a
time at finger size, picked from a bar of tabs (WHOLE shows it all). On the WING a finger
swipes the list pop-ups, and holding a finger still is a right-click.

**Android (experimental):** no plug-ins offered, as the Android build hosts none. The first
parts of Sidecar's own USB audio driver: USB INTERFACES in the audio settings describes each
USB audio interface plugged in, and TEST TONE plays a tone straight to it. No audio through
it yet.

**Also new:** the multitrack recorder records FLAC 16-bit; the EQ screens' RTA leaves out
bands under -70 dB, so an input at rest no longer fills the graph; the audio thread does about
30 % less work per block on a 32-in, 32-out setup; the Raspberry Pi package starts on Raspberry
Pi OS Bookworm as well as Trixie.

**Fixes:** the audio device settings scroll instead of running off the page; the WING's
SETUP > SIDECAR shows every console's name in full; many fixes from a review of everything
since 0.3.2.

See the CHANGELOG for the detail.

## Download

| Platform | File |
| --- | --- |
| Windows 10/11 (64-bit) | `Sidecar-0.4.0-Windows-x64-Setup.exe` or `Sidecar-0.4.0-Windows-x64.zip` |
| macOS 11+ (Apple silicon and Intel) | `Sidecar-0.4.0-macOS.dmg` |
| Linux x86_64 (glibc 2.38+) | `Sidecar-0.4.0-Linux-x86_64.AppImage` or `.tar.gz` |
| Linux arm64 (Raspberry Pi 4 or 5, 64-bit Raspberry Pi OS Bookworm or Trixie; experimental) | `Sidecar-0.4.0-Linux-aarch64.tar.gz` |
| Android tablets, arm64 (**experimental**) | `Sidecar-0.4.0-Android.apk` |

**Android is experimental**, so expect it to behave differently from a computer, or not to
start at all. To install it, open the APK on the tablet and allow installing from that
source, or run `adb install -r -g Sidecar-0.4.0-Android.apk`. If it stops, `adb logcat`
output in an issue helps a lot.

Sidecar is a hobby project, made for fun and practice. Use it at your own risk, and test it
well before a show. It is not affiliated with any console maker. Questions and feedback:
the [Sidecar Discord server](https://discord.gg/TEE8q979x).

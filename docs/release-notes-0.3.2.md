# Sidecar 0.3.2 (beta)

A release shaped by testers' reports. Thank you all!

**WING:** the surface is easier to read: larger, brighter key prints, taller SELECT, SOLO
and MUTE keys, larger screen keys, and the whole surface grows on a 4K screen. LIBRARY's
shows and snaps work as on a WING: snaps are files, a show is a list of linked scenes (#31).
A MIDI key's or knob's value set by a remote stays (#30).

**Windows:** one bar instead of two: each console's top bar is the window's title bar, with
minimise, maximise and close at its right end (drag it to move or snap the window).

**New:** each console keeps its own setup, so you can switch between, say, a WING and a PRO2
without losing either; Universal Mixer views can have windows of their own for other
screens (#25). GAIN BYPASS, for inputs that already went through a real preamp (#28).

**Android tablets (experimental):** a first Android build for arm64 tablets, with every
console. Not yet tried on a real tablet; see below.

**Universal Mixer:** keys and menus overhauled: a key that opens a list looks like one,
slimmer header, less clutter on strips and blocks.

**Consoles:** DM2000 automix overwrites and bulk dumps; dLive right-screen pages; PRO2 solo
B, scenes and safes; SQ-5 cue list and side chains; 02R automix and its real display; 01V
libraries and CH COPY; ProMix 01 CUE pages; surfaces matched to photos.

**Start-up:** the notice (what Sidecar is, how complete each console is) now comes first,
and START SIDECAR after it.

**Fixes:** audio drivers that are slow to start no longer freeze Sidecar, and safe mode
starts with the audio off (#29); an insert's FX picker no longer lets two inserts share one
FX slot by accident (#26); START SIDECAR no longer crashes when Enter picks a console; the
benchmark page no longer freezes the window; many fixes from a review of the whole code.

See the CHANGELOG for the detail.

## Download

| Platform | File |
| --- | --- |
| Windows 10/11 (64-bit) | `Sidecar-0.3.2-Windows-x64-Setup.exe` or `Sidecar-0.3.2-Windows-x64.zip` |
| macOS 11+ (Apple silicon and Intel) | `Sidecar-0.3.2-macOS.dmg` |
| Linux x86_64 (glibc 2.38+) | `Sidecar-0.3.2-Linux-x86_64.AppImage` or `.tar.gz` |
| Linux arm64 (Raspberry Pi 4 or 5, 64-bit OS; experimental) | `Sidecar-0.3.2-Linux-aarch64.tar.gz` |
| Android tablets, arm64 (**experimental**) | `Sidecar-0.3.2-Android.apk` |

**Android is experimental.** It has only been tried in an emulator so far, not on a real
tablet, so expect it to behave differently or not to start at all. To install it, open the
APK on the tablet and allow installing from that source, or run
`adb install -r -g Sidecar-0.3.2-Android.apk`. If it stops, `adb logcat` output in an issue
helps a lot.

Sidecar is a hobby project, made for fun and practice. Use it at your own risk, and test it
well before a show. It is not affiliated with any console maker. Questions and feedback:
the [Sidecar Discord server](https://discord.gg/TEE8q979x).

# Contributing to Sidecar

Thanks for helping. Sidecar is a hobby project, so replies may take a while, but bug
reports, tests with real audio interfaces and controllers, and pull requests are all
welcome.

## Reporting bugs and ideas

Use the [issue templates](https://github.com/Audbol/Sidecar/issues/new/choose).
For a bug, say which OS, audio interface, driver, sample rate and buffer size you
used, and what the event log (SETUP > LOG) shows. Security problems: see
[SECURITY.md](SECURITY.md).

Questions, testing reports and ideas you want to talk over first are welcome on the
[Sidecar Discord server](https://discord.gg/TEE8q979x).

## Building and testing

See [Building from source](README.md#building-from-source). Before opening a pull
request, run:

```bash
cmake --build build --parallel && ctest --test-dir build --output-on-failure

cd rust
cargo fmt --all --check
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace
```

The C++ build must stay free of warnings (JUCE's recommended warning flags are on).

A crash of `LiveDAWTests` prints the test it happened in and the stack (named
functions on Windows, where the tests are built with symbols). Tests that open
windows skip them without an X display (Linux CI); `test::hasDisplay()` says so.

**Monkey tests.** `ctest` runs one (the *Monkey* test: random FX slot, plugin,
direct out, scene and plugin overview operations while audio runs; set
`LIVEDAW_MONKEY_SEED` / `LIVEDAW_MONKEY_SECONDS` to replay a seed or run longer). For
changes to the UI, also run the whole-program monkey, which opens the real Sidecar
window on the virtual audio device and sends it random clicks, drags, wheel turns and
keys:

```bash
build/SidecarMonkey_artefacts/Release/SidecarMonkey --seconds 180 --buffer 128
```

It runs with a home folder of its own (`SIDECAR_HOME`, under the temp folder: your
settings and documents aren't touched), no network servers and no file manager
windows, and fails on a crash, non-finite audio, a message-thread stall or an audio
dropout (a block that takes longer to process than it lasts, a block the engine
silences, a device xrun). `monkey.log` in its home folder lists every action; the
seed (`--seed`) replays a run. On Windows a crash's entry names the exception, or for
an abort, an uncaught exception or another C runtime fail-fast, the stack (the
monkey is built with symbols).

**What a console redraws.** A surface should repaint only what changed: a timer that
repaints every tick costs a lot of a computer that draws in software (no graphics card,
a remote desktop). `--idle --interface x32 --paints 15` leaves a console alone and lists
every component painted in 15 seconds, the most paint time first, in `paints.txt` in its
home folder. At rest only a clock and the plugin overview's readouts should show; for a
screen too involved to track by hand, `RepaintOnChange` (`src/ui/PaintSignature.h`)
repaints it only when its paint would draw something else.

**Soak test.** Before a release, run Sidecar through a long show (overnight is best):

```powershell
powershell -File tools\soak.ps1 -Hours 8
```

It is the whole-program monkey with `--soak` (`tests/MonkeySoak.h`). It plays signals
into all 64 inputs: tones, noise, a kick, a voice that pauses, bursts, and now and then a
clipped input, a DC offset, input values too small for a normal float, or a long
silence. Meanwhile an engineer rides faders, pans and sends, mutes, solos, changes EQ,
dynamics, gates, filters and their models, changes FX slots (any console's effects, Sidecar's
test plug-in, or nothing) and inserts, patches inputs and direct outs, recalls and stores
scenes and saves the show.
Every 8 to 18 minutes it switches to another console (any of the eleven, picked up where it
was left or fresh the first time), gives it every strip up and scenes of its own, and goes
back to the first console for each reference check. Every 10 to 20 minutes it records every
channel (up to 64 tracks) for 20 to 60 s into a new project, in WAV 32F, WAV 24, FLAC 24 or
AIFF 24 in turn: every take must be there, readable, as long as the recording and not
silent, with no disk buffer dropouts. Six times in ten it then plays the takes back through
virtual soundcheck, in PLAY (with a jump), LOOP or A->B: the position must move, stay in the
loop, and A->B must stop at B. The project is then deleted. Every third recording is instead
on the recorder's own tracks, 4 to 64 of them made as ADD TRACK makes them (each records the
computer's input of its number), with the audio device in turn Virgil alone, "Virgil + another
device" (32 + 32, with more than 32 tracks) and an interface: each must start, and the first and last four takes must
carry their input's signal. The device is an interface again afterwards; on Virgil alone the
outputs may be silent, as the console's patches are to INTERFACE. Every 30 to 60 minutes it changes
the buffer size and now and then the sample rate (44.1 to 96 kHz), never to shorter blocks
than the run's own, and goes back to them for each reference check. `-Without` leaves parts
out (`switch`, `record`, `playback`, `fx`, `routing`, `device`). Dropouts in the 3 s after a
console switch or a device change are counted on their own and don't fail the run (both
rebuild the audio, as a show load does).
The monkey keeps its watch for crashes, dropouts and stalls; with `-UiActionsPerMinute`
it also clicks now and then. The soak adds four checks:

- **Reference show:** every 20 minutes it reloads the show it started with and plays a
  test tone on each input. Every output must measure what it did at the start.
- **Outputs:** none may go silent for 30 s or rise past +80 dBFS.
- **Growth:** memory, handles, GDI/USER objects and threads must not keep growing. It
  judges each by its low points (the lowest value in each twelfth of the run), since memory
  rises and falls by a few hundred MB as shows are saved and screens drawn. A leak lifts
  the low points, and keeps lifting them in the second half of the run.
- **Slowdown:** block times must not creep up over the run.

`soak-report.txt` lists every fault found; `soak.csv` has the resources and block times
every 30 s; `monkey.log` has every event. The script prints the folder.

Leave the window open; if it is minimised, the monkey puts it back (and logs it), since a
minimised window paints nothing and has nothing to click. The run keeps the PC awake and
its display on: a server left idle with its display off held the message threads of three
runs for 17 minutes. Several runs can share a machine (each has its own folder), and on a
remote PC a scheduled task set to run only when the user is logged on opens the window in
that user's desktop, which an SSH session can't do.

`tools\soak-loop.ps1` runs soak tests back to back, all day: four at a time for 8 hours,
rotating through all eleven consoles (the last of each round clicks too), with a line per run in
`%TEMP%\SidecarSoak\soak-history.txt`. With `-Update` it pulls and builds before each
round; results older than two weeks are deleted. Create `%TEMP%\SidecarSoak\STOP` to stop
it after the round that is running.

A dropout's cause: set `LIVEDAW_TRACE_SLOW` to a file and every block that takes
longer than it lasts appends a line there, with each stage's time and the audio
thread's CPU cycles, and for the parallel stages the longest task (its time, cycles,
page faults and the worker that ran it) and the audio thread's wait for the workers.
A stage that took milliseconds of cycles for microseconds of work is the machine, not
the code: on the Windows test server (two Xeon E5-2650 v2), the cores of the second
socket (CPUs 16-31) pause for up to 4 ms at a time, with nothing of Sidecar's running
(both hyperthreads of a core together). Run the monkey on the first socket there:
`--cpus FFFF`. `LIVEDAW_WORKERS` sets the engine's worker count.

**Screenshots.** The Universal Mixer's pictures in `docs/images` (`universal-*.png`)
are rendered by a test category of their own, on a demo console
(`tests/ScreenshotTests.cpp`). After changing its views, render them again from the
repository's folder:

```bash
LIVEDAW_SCREENSHOTS=docs/images build/LiveDAWTests_artefacts/Release/LiveDAWTests Screenshots
```

**Releases and the updater.** Sidecar's updater (`src/engine/Updater.h`) reads the
public release list, so a release's files are what it installs. It expects tags
`vMAJOR.MINOR.PATCH[-pre]`, the Windows installer named
`Sidecar-<version>-Windows-x64-Setup.exe`, and a `SHA256SUMS.txt` that lists it (CI's
*Publish release* job writes one). When a release's files are replaced by hand, upload
a fresh `SHA256SUMS.txt` with them (`sha256sum -- * > SHA256SUMS.txt`): an installer it
doesn't list, or whose checksum differs, is not installed. A release marked as a
pre-release is offered only with OFFER PRE-RELEASES on, and drafts (test builds) never.
Keep the installer's `AppId` (`packaging/windows/sidecar.iss`): the new installer
finds the copy it updates by it.
CI builds and tests Windows, macOS and Linux, and runs the tests under
AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer.

## Code guidelines

- **The audio thread is sacred:** no allocations, locks, file or network I/O, or
  logging on it. Structural changes go through the engine's lock-free swaps. See
  [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).
- DSP, mixing and session logic belong in the Rust crates (`rust/`); the C++ side
  hosts devices and plugins and draws the UI. The C ABI is in
  `rust/crates/livedaw-ffi/include/livedaw_engine.h`.
- Add tests for behaviour you add or fix (Rust tests next to the code or in
  `tests/`, C++ tests in `tests/`).
- Rust: `rustfmt` with the repository's `rust/rustfmt.toml`, clippy clean, no new
  third-party crates without discussing it first. C++: follow the surrounding style
  (JUCE style, C++20).
- Follow the real console: screens, names and behaviour should match it. Where
  Sidecar must differ, say so in the user guide or the known limitations.
- Keep the docs in step: `README.md`, `docs/USER_GUIDE.md`, `docs/ARCHITECTURE.md`
  and, for limitations, the start-up notice (`src/ui/StartupNotice.cpp`).

## Clean-room rule

Sidecar emulates each console from public information only: its manuals and
protocol documents as references, open-source projects (with their licences
respected and credited in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)), and
observing the console's behaviour.

- **Never add any console maker's firmware, binaries, software (such as editor or
  remote apps), decompiled or disassembled code, manual pages, screenshots, logos or other
  artwork** to the repository, and don't base code on them.
- Parameter names, paths and ranges needed for interoperability are fine; say where
  they come from.
- Code or data from other projects needs a compatible licence (AGPLv3-compatible)
  and an entry in `THIRD_PARTY_NOTICES.md`.

## Licence

By contributing, you agree that your contributions are licensed under the GNU AGPLv3,
the licence of the project ([LICENSE](LICENSE)).

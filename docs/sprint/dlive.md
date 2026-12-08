# dLive sprint (branch claude/sprint-dlive-3c7e13)

## Changelog (user-facing)

- dLive: 5.1 surround panning (pad, Divergence, LFE, Non-LFE) and LCR+ panning windows on the Routing page.
- dLive: gangs are saved with the show and recalled by scenes; Global Scene Safes has an Other tab for Ganging and Talkback Groups.
- dLive: Ext In's SigGen and Talkback keys work (SigGen a side at a time on stereo mixes).
- dLive: MixRack's Talkback (twelve named groups, Select/Assign, Additive Mode; latching, PAFL dim, talkback channel and preamp), Mute Groups, SigGen (mixes, type, level, frequency, mute) and Controllers tabs.
- dLive: Source Selector members can have their own name and colour (a second touch), kept in scenes.
- dLive: Setup held (or a right-click) on the Preamp tab turns ABCD on or off on every channel; on a channel's Routing page it opens the Direct Out's Follow options.
- dLive: Tie Lines patch input sockets straight onto outputs; Virtual SoundCheck plays the recorder's playback channels into the input channels (1:1 by default), with a per-channel key on the Preamp tab.
- dLive: help for each MixRack tab.

## PLAN.md section 3 items

- Done: "Still without a screen" (5.1 panning, SigGen/Talkback on Ext In, member name and colour, Follow and ABCD behind held Setup).
- Done: gangs in the show and scenes, with Global Scene Safes.
- Done: MixRack's Talkback, Mute Groups, SigGen and Controllers tabs (from the guide V1.9's pictures).
- Done: Scenes/I-O: Tie Lines and Virtual SoundCheck (Record Send stays dimmed).
- Found already done: Bank as columns (commit 2669e0f); Help (HelpPanel exists).
- Left: RackUltra's 8 extra stereo send mixes and 8 return channels as strips (engine work); the still-dimmed items list; Actions.

## Completion estimate

About 93 % (was 89 %): every screen in the guide now has a page; what is left is engine-level (RackUltra strips), dimmed preferences and unverified layouts.

## Shared-file changes

- rust/crates/livedaw-ffi/src/lib.rs and include/livedaw_engine.h: additive `ld_engine_console_data`, `ld_engine_console_data_version`, `ld_engine_set_console_data` (show-only console data, no ABI struct change).
- rust/crates/livedaw-engine/src/oscillator.rs: OSC_BUSES 32 to 80, OSC_MAINS 4 to 6, OSC_MATRICES 8 to 64 (dLive's mix counts).
- New dLive-only src/ui/DLiveConsole.h (header only, no CMake change).

## Test status

- NOT YET VERIFIED: a full build was started on the server slot `dlive` from commit 71f0a4b's patch (before the later commits); its result was not read. Rebuild with the current branch and run the "Universal Mixer screenshots" test plus `cargo test -p livedaw-engine -p livedaw-ffi`.
- Tests added in tests/ScreenshotTests.cpp (dliveC3500Surface, dliveMainModes): surround windows, Ext In keys, Talkback groups and settings, SigGen, Mute Groups, Controllers, member labels, gangs recalled by scenes and kept by the safe, ABCD on all channels, Tie Lines, Virtual SoundCheck. The old gang test's settings check now reads the show.

## Questions for the owner's console

- LCR+: is the mode per channel or only the Main's?
- Ext In Talkback with groups: which group does the key add the mix to?
- SigGen level reference (Sidecar: 0 dB = 0 dBu = -18 dBFS).
- Talkback HPF: Sidecar's talkback has none (drawn dimmed).
- Talk key latching: the surfaces still toggle the talk key; Enable Latching sets the engine's mode but the keys don't use talkKey yet.
- Gang safe edge case: a show load with identical console data before the surface refreshes.
- Virtual SoundCheck: is the ALT patch kept in scenes on the real console?

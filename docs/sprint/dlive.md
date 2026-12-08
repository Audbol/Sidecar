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
- dLive: Surface Preferences' No Sends On Faders works: a mix's Mix key then selects the mix and leaves the faders as they are.
- dLive: DCA Spills work. With Spill Active on, a DCA's Mix key (or a SoftKey set to the DCA's Mix) puts the DCA's members on the faders until it is pressed again. Order, Frozen Strips In Spill, Place DCA On Surface, Layout (Auto or Manual banks) and Right To Left are on Setup > Control > DCA Spills, and Spill Active can go on a SoftKey too.
- dLive: the surfaces' Talk keys follow the talk Switch Mode (Auto holds or latches, Push holds, Latch toggles).
- dLive: changing the Main mode (say 5.1 to LCR+) no longer warns about Mains it drops.
- dLive: the RackUltra card's 8 stereo UFX sends (after the mixes, outside the 64) and FX returns 17-24 are strips of their own; each UFX send feeds its UFX engine (FX 17-24). Older dLive shows get them on loading.

## PLAN.md section 3 items

- Done: "Still without a screen" (5.1 panning, SigGen/Talkback on Ext In, member name and colour, Follow and ABCD behind held Setup).
- Done: gangs in the show and scenes, with Global Scene Safes.
- Done: MixRack's Talkback, Mute Groups, SigGen and Controllers tabs (from the guide V1.9's pictures).
- Done: Scenes/I-O: Tie Lines and Virtual SoundCheck (Record Send stays dimmed).
- Found already done: Bank as columns (commit 2669e0f); Help (HelpPanel exists).
- Done (engine side): RackUltra's 8 extra stereo send mixes and 8 return channels as strips (bus slots `DLiveLayout::ufx_at()`.., aux slots 16-23, labels UFX/UFXR, names UFX1/Ufx1Rtn). Not done: their MIDI-over-TCP addresses (the protocol puts UFX sends/returns at N+4; note numbers unknown here), and a Mixer Config change still resets the UFX sends with the mixes.
- Dimmed items: No Sends On Faders is now backed (a Sidecar setting, `dlive.noSendsOnFaders`), and so are the DCA Spills (`dlive.spill*` settings; MCA stays dimmed, Sidecar has none). Still dimmed: Global Tap Tempo, Mix Follows Input PAFL (meaning not clear from the guide), PAFL Number, Display Parameter Values On LCD, Roles, Dimmer, MCA, Metering Ballistics, Network, Target MixRack, Date/Time, Calibration, Diagnostic, Security, factory libraries, Allow Surface Only Recall.
- Left: the other dimmed items; Actions (no public description); keeping the UFX sends through a Mixer Config change (see the question below).

## Completion estimate

About 96 % (was 95 %; DCA Spills now work): every screen in the guide has a page and the RackUltra sends and returns are strips; what is left is the UFX MIDI addresses, dimmed preferences, Actions and layouts only the owner's console can check.

## Shared-file changes

- rust/crates/livedaw-ffi/src/lib.rs and include/livedaw_engine.h: additive `ld_engine_console_data`, `ld_engine_console_data_version`, `ld_engine_set_console_data` (show-only console data, no ABI struct change).
- rust/crates/livedaw-engine/src/oscillator.rs: OSC_BUSES 32 to 80, OSC_MAINS 4 to 6, OSC_MATRICES 8 to 64 (dLive's mix counts).
- New dLive-only src/ui/DLiveConsole.h (header only, no CMake change).
- rust/crates/livedaw-engine/src/config.rs: `Counts::DLIVE` aux 16 to 24, buses 32 to 40 (the RackUltra returns and sends).
- rust/crates/livedaw-engine/src/profile.rs (dLive parts only): `DLiveLayout::ufx_at`, `UFX_SENDS`, `UFX_RETURNS_AT`, UFX and UFXR slot ranges, names; `dlive::UFX`, `dlive::UFX_RETURNS`.
- rust/crates/livedaw-engine/src/engine.rs: additive private `feed_ufx_sends`, called from `configure` (dLive only) and `settle_mix_layout`.
- rust/crates/livedaw-session/src/console.rs `read_config`: a dLive show's aux and buses are at least the profile's (old shows had 16 and 32). `apply_dlive_layout`: drops the Mains a new Main mode lacks (was a load warning).
- tests/UniversalUiTests.cpp: a dLive Mixer Config test's bus count 36 to 44.

## Test status

- DCA Spills (2026-12-08, slot `dlive`): build OK, "Universal Mixer screenshots" all pass (C++ only; no Rust change). New test in dliveC3500Surface: Spill Active off and on, Numerical order on the other bank, the layout back, Manual with Place DCA On Surface, a layer key and Spill Active off ending it.
- No Sends On Faders (2026-12-08, slot `dlive`): build OK, "Universal Mixer screenshots" all pass (C++ only; no Rust change).
- Verified 2026-12-08 on slot `dlive` (whole branch plus this commit): build OK; "Universal Mixer screenshots" and "Universal Mixer UI" all pass; `cargo test --release --no-fail-fast -p livedaw-engine -p livedaw-ffi -p livedaw-session -p livedaw-ahmidi` all pass after the fixes below (dlive_ufx and null_render rerun alone).
- Fixed from the first run: the old `gang::load` compile error was already gone; the gang scene test stored into a scene that didn't exist (now adds its own); 5.1 to LCR+ warned "Unknown main skipped" (engine fix); `analyser::tests::the_thread_publishes_bands` failed once under load and passed on the rerun.
- null_reference.txt: only the dLive line is new (148 ports: the 16 new stereo strips' outputs; the rig sends every channel to every mix and every mix to LR, so the UFX sends change the LR). The X32 line the server wrote differed only within the test's tolerance and was not taken.
- Tests added in tests/ScreenshotTests.cpp (dliveC3500Surface, dliveMainModes): surround windows, Ext In keys, Talkback groups and settings, SigGen, Mute Groups, Controllers, member labels, gangs recalled by scenes and kept by the safe, ABCD on all channels, Tie Lines, Virtual SoundCheck. The old gang test's settings check now reads the show.

## Questions for the owner's console

- LCR+: is the mode per channel or only the Main's?
- Ext In Talkback with groups: which group does the key add the mix to?
- SigGen level reference (Sidecar: 0 dB = 0 dBu = -18 dBFS).
- Talkback HPF: Sidecar's talkback has none (drawn dimmed).
- Talk key: the surfaces' Talk keys now follow the Switch Mode (fixed); is Enable Latching's hold time the console's?
- DCA Spills: which order does Right To Left fill (Sidecar: the banks from the right, strips still left to right in each, so it changes nothing on the C1500's single bank)? What happens to members past the spill's strips (Sidecar leaves them off)? Does a layer key end a spill (Sidecar: yes, as Home does)? The Active Mix display's red square during a spill isn't drawn yet.
- RackUltra: on the console, does a Mixer Config change keep the UFX sends' settings (Sidecar resets them with the mixes)? Which MIDI-over-TCP note numbers do UFX sends and returns use?
- The C3500's Talk Active light: already repainted in its own area (the earlier note about it was out of date).
- Gang safe edge case: a show load with identical console data before the surface refreshes.
- Virtual SoundCheck: is the ALT patch kept in scenes on the real console?

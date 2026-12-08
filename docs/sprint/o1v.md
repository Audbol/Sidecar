# 01V sprint (slot o1v, branch claude/sprint-01v-951d25)

## Changelog lines
- 01V: the STEREO OUT delay sets its left and right sides apart.
- 01V: the monitor's LISTEN (PFL) works.
- 01V: REMOTE page 1 reaches the delay's MIX and FB GAIN, and the aux pans.
- 01V: paired AUX 1/2 and 3/4 get their own pan page (AUX PAN, INPUT PAN LINK), and stereo channels reach a mono AUX whole.
- 01V: MIDI notes play FREEZE and sweep the dynamic effects (SOURCE = MIDI).
- 01V: the effects library answers MIDI: recall, store, titles and program dumps.
- 01V: MIDI's remote meter: a request gets five seconds of meter levels.
- 01V: MIDI can call the LCD's screens, and the key remote presses the panel's SEL, function, fader mode, cursor and EQ band keys, and FREEZE's REC and PLAY.
- 01V: two 01Vs can be linked over the second MIDI port (TO HOST, MIDI page 1's LINK PORT): scene recall, store and titles, the screen and fader mode, and the solo mode follow each other.

## PLAN.md items
Done: STEREO OUT delay sides, monitor LISTEN, REMOTE MIX/FB GAIN, aux pans and pairs, MIDI notes for effects, effects library MIDI, the remote meter (type 0x05), the LCD-Fader mode controller (type 0x03), the key remote's panel keys, multiple linking (type 0x04) on a second port.
Not done: LOCAL CONTROL off (left out on purpose: the surface would need a second whole mixer to show and drive, which is the planned remote mode for real consoles, PLAN.md's "Universal Mixer as a remote" item, starting with the 01V; until then meter data received is ignored and MIDI page 5 stays at ON), the OMNI OUT delays' page check, the unphotographed LCD pages against the manual.

## Test status
7a9acc2 built and tested on the slot (2026-12-08): all Rust tests of livedaw-01v, livedaw-dsp, livedaw-engine and livedaw-ffi passed, and all C++ tests passed except the two Benchmark ones (a DSP score of 0 while the server was busy). Run again alone, those passed. The Windows pop-up menu test failed once in an earlier run and passed in this one.
The cascade link built and tested on the slot (2026-12-08): all C++ tests and the Rust tests of livedaw-01v and livedaw-ffi passed.

## Completion estimate
About 92 %: every MIDI item is in. What's left is LOCAL CONTROL off (with the remote mode) and checks of the LCD pages that have no photos, which want the owner's photos of the real screens.

## Shared files changed (all additive)
- livedaw-dsp delay.rs: process_sides (two delay times).
- livedaw-engine strip.rs: delay_right, pair_side.
- livedaw-engine engine.rs: monitor PFL; 01V-only y01v_aux_gains / add_folded in add_bus_send.
- livedaw-engine tests/console_io.rs: monitor PFL and aux tests.
- livedaw-dsp y01v/fx.rs: FREEZE MIDI TRG, dyna effects' MIDI source, midi_note.
- livedaw-ffi console.rs (what 3/4), y01v.rs (ld_y01v_effect_recalled; event kind 9, a screen call), include/livedaw_engine.h (those two).
- livedaw-ffi y01v.rs and livedaw_engine.h: ld_y01v_link_in, ld_y01v_link_out, ld_y01v_link_send, ld_y01v_link_scene; event kinds 10 and 11.
- tests/ScreenshotTests.cpp: AUX PAN page test; MIDI screens, keys and linked screen and solo mode at the end of the 01V block.
- tests/MidiTests.cpp: the 01V's link port.

## Sidecar's own readings (the manual gives no table)
- Remote meter numbers: 0 CH 1-16, 1 CH 17-24, 2 the returns' L and R, 3 BUS 1-4, AUX 1-4, EFFECT 1-2, 4 STEREO L and R; all after the fader. The gr byte is the deepest dynamics gain reduction among them, in whole dB. Data goes every 50 ms (the app's poll), not 30.
- Multiple linking (type 0x04): the manual gives the statuses but not their data. Here a recall carries the scene number; a store and a title edit the number and up to 8 letters; the display call the fader mode (0-8), the screen (type 0x03's numbers) and the page; the solo mode one byte of bits (6 ENABLE, 2 RECORDING SOLO, 1 LAST SOLO, 0 AFL; bit 5 isn't sent). Metering point and PEAK HOLD are ignored: Sidecar's 01V has neither. The link port is a second MIDI port (devices in y01vmidi.linkInput / linkOutput, the app's virtual port by default); MIDI page 1 still shows PORT MIDI, LINK PORT HOST.
- Type 0x03 screens: 0 HOME, 1 MEMORY, 2-5 AUX 1-4, 6-7 EFFECT 1-2, 8 OPTION I/O, 9 REMOTE, 10-17 DYNAMICS, EQ/ATT, PHASE/DELAY, PAN/ROUTING, UTILITY, MIDI, SETUP, VIEW (the key remote's order).

## Questions for the real 01V
- Stereo source into an unpaired AUX: level of L+R (summed at full here)?
- Aux pan law; default aux pans for 13/14; INPUT PAN LINK default (off here).
- Is DUAL PITCH Effect 2 only (the manual names HQ.PITCH and FREEZE)?
- MIDI TRG note naming (C3 = note 60 here).
- 2TR OUT before or after the STEREO delay?
- The remote meter's numbers and the type 0x03 screen numbers (a capture of an editor or a second 01V would settle them).
- Note for lead: the DM2000 shares the FREEZE/dyna devices; its wrapper does not forward MIDI notes.

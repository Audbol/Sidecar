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

## PLAN.md items
Done: STEREO OUT delay sides, monitor LISTEN, REMOTE MIX/FB GAIN, aux pans and pairs, MIDI notes for effects, effects library MIDI, the remote meter (type 0x05), the LCD-Fader mode controller (type 0x03), the key remote's panel keys.
Not done: cascade links (type 0x04; needs a LINK PORT field on MIDI page 1), LOCAL CONTROL off (needs a whole second parameter set; left out on purpose, so meter data received is ignored), the OMNI OUT delays' page check, the unphotographed LCD pages against the manual.

## Test status
d0b162e built on the slot: all livedaw-01v tests passed. The only C++ failures were the Windows pop-up menu test and Benchmark tests, which don't touch the 01V (the server's desktop is shared). The livedaw-dsp failures were the effects cost check (wing/fx/mod.rs:504), which fails when the server is busy. The commit after it is being built and tested now (see the final report).

## Completion estimate
About 90 % (was 85 %): what's left is the cascade link, LOCAL CONTROL, and checks of LCD pages without photos.

## Shared files changed (all additive)
- livedaw-dsp delay.rs: process_sides (two delay times).
- livedaw-engine strip.rs: delay_right, pair_side.
- livedaw-engine engine.rs: monitor PFL; 01V-only y01v_aux_gains / add_folded in add_bus_send.
- livedaw-engine tests/console_io.rs: monitor PFL and aux tests.
- livedaw-dsp y01v/fx.rs: FREEZE MIDI TRG, dyna effects' MIDI source, midi_note.
- livedaw-ffi console.rs (what 3/4), y01v.rs (ld_y01v_effect_recalled; event kind 9, a screen call), include/livedaw_engine.h (those two).
- tests/ScreenshotTests.cpp: AUX PAN page test; MIDI screens and keys test at the end of the 01V block.

## Sidecar's own readings (the manual gives no table)
- Remote meter numbers: 0 CH 1-16, 1 CH 17-24, 2 the returns' L and R, 3 BUS 1-4, AUX 1-4, EFFECT 1-2, 4 STEREO L and R; all after the fader. The gr byte is the deepest dynamics gain reduction among them, in whole dB. Data goes every 50 ms (the app's poll), not 30.
- Type 0x03 screens: 0 HOME, 1 MEMORY, 2-5 AUX 1-4, 6-7 EFFECT 1-2, 8 OPTION I/O, 9 REMOTE, 10-17 DYNAMICS, EQ/ATT, PHASE/DELAY, PAN/ROUTING, UTILITY, MIDI, SETUP, VIEW (the key remote's order).

## Questions for the real 01V
- Stereo source into an unpaired AUX: level of L+R (summed at full here)?
- Aux pan law; default aux pans for 13/14; INPUT PAN LINK default (off here).
- Is DUAL PITCH Effect 2 only (the manual names HQ.PITCH and FREEZE)?
- MIDI TRG note naming (C3 = note 60 here).
- 2TR OUT before or after the STEREO delay?
- The remote meter's numbers and the type 0x03 screen numbers (a capture of an editor or a second 01V would settle them).
- Note for lead: the DM2000 shares the FREEZE/dyna devices; its wrapper does not forward MIDI notes.

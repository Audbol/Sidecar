# 01V sprint (slot o1v, branch claude/sprint-01v-951d25)

## Changelog lines
- 01V: the STEREO OUT delay sets its left and right sides apart.
- 01V: the monitor's LISTEN (PFL) works.
- 01V: REMOTE page 1 reaches the delay's MIX and FB GAIN, and the aux pans.
- 01V: paired AUX 1/2 and 3/4 get their own pan page (AUX PAN, INPUT PAN LINK), and stereo channels reach a mono AUX whole.
- 01V: MIDI notes play FREEZE and sweep the dynamic effects (SOURCE = MIDI).
- 01V: the effects library answers MIDI: recall, store, titles and program dumps.

## PLAN.md items
Done: STEREO OUT delay sides, monitor LISTEN, REMOTE MIX/FB GAIN, aux pans and pairs, MIDI notes for effects, effects library MIDI.
Not done: OMNI OUT delays' own page check, LOCAL CONTROL off (needs a whole second parameter set; left out on purpose), MIDI type 0x03 (controller), 0x04 (cascade link; needs a LINK PORT field on MIDI page 1), 0x05 remote meter, unphotographed LCD pages vs manual.

## Test status
The last commit (aux pans, MIDI notes, effects library MIDI, REMOTE page 1) is NOT yet built or tested on the server: the usage limit came first. The slot's earlier build was still running. Next: send the patch with filter Screenshots and RustArgs "-p livedaw-01v -p livedaw-dsp -p livedaw-engine -p livedaw-ffi".

## Completion estimate
About 88 % (was 85 %): the open items above are MIDI remote extras and LCD checks.

## Shared files changed (all additive)
- livedaw-dsp delay.rs: process_sides (two delay times).
- livedaw-engine strip.rs: delay_right, pair_side.
- livedaw-engine engine.rs: monitor PFL; 01V-only y01v_aux_gains / add_folded in add_bus_send.
- livedaw-engine tests/console_io.rs: monitor PFL and aux tests.
- livedaw-dsp y01v/fx.rs: FREEZE MIDI TRG, dyna effects' MIDI source, midi_note.
- livedaw-ffi console.rs (what 3/4), y01v.rs (ld_y01v_effect_recalled), include/livedaw_engine.h.
- tests/ScreenshotTests.cpp: AUX PAN page test.

## Questions for the real 01V
- Stereo source into an unpaired AUX: level of L+R (summed at full here)?
- Aux pan law; default aux pans for 13/14; INPUT PAN LINK default (off here).
- Is DUAL PITCH Effect 2 only (manual names HQ.PITCH and FREEZE)?
- MIDI TRG note naming (C3 = note 60 here).
- 2TR OUT before or after the STEREO delay?
- Note for lead: the DM2000 shares the FREEZE/dyna devices; its wrapper does not forward MIDI notes.

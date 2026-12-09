# Sprint 2026-12-07: the WING family (WING, WING COMPACT, WING RACK)

Branch `claude/sprint-wing-c8baca`. Built and tested on the server's `wing` slot.

## For the changelog

- WING RACK: the FADERS screen has the left toolbar the MONITOR screen has (TALK A / B,
  PHONES, SPEAKERS, PH+SPK, DIM, MUTE, MONO, LR SWAP), as the manual shows it.
- WING RACK: its key combinations without a blank key. Hold SETUP and UTILITY and press
  CLR SOLO to turn the screen's touch off; UTILITY (or SETUP) and CLR SOLO turn it on
  again. Hold CLR SOLO and turn the knob beside the screen for the screen's brightness.
  CLR SOLO and UTILITY still take a screenshot. (A right-click on a key holds it for a
  few seconds, for combinations with a mouse.)
- WING RACK: choosing a layer from a remote app (or a scene) while the four-channel
  section shows the custom controls, the mute groups or a transport brings the channels
  back, showing the new layer.
- WING remote: remote apps can see and choose the RACK's and the COMPACT's fader layers
  (`/$ctl/layer/RCK` and `/$ctl/layer/CMPCT`), as they can on the real consoles.
- WING remote: remote apps' recorder pages now drive the multitrack recorder. It shows as
  the WING-LIVE card's first SD card: play, stop and record, the position, the sessions
  (open, rename, delete) and the open session's markers (add, move to the position,
  delete, go to). Before, those parameters were only kept.
- WING remote: more of what remote apps write now reads back as written: a name given to
  a fixed layer key (CH1-12, DCA), the SOURCE SOLO input group when it is LOCAL or AUX
  (the same ports as A here), the SOURCE SOLO switch before a host channel is chosen, and
  a recorder output set to LOCAL. Ending a spill from a remote app shows the layer's key
  again at once, and on a RACK remote apps see CHANNELS chosen from the start.
- WING: the custom controls' SD RECORDER keys are complete. New: PLAY MARKER and GO TO
  MARKER (the last marker passed, else the session's start), PREV and NEXT SESSION (open
  the session above or below the open one), SELECT SESSION (shows the recorder screen),
  and SESSION 1-20 and MARKER 1-20 (open that session, go to that marker; a MARKER key
  lights while it is the last one passed). Remote apps set them as the WING's SD-1
  RECORDER, SD-1 SESSION and SD-1 MARKER keys.
- WING: a custom control's encoder can be the SD-1 RECORDER: POS moves the play
  position, MARKER steps through the session's start and its markers, going to each, and
  SESSION picks a session that the SELECT SESSION key then opens. Remote apps set it as
  the encoder's SD A mode (SD B stays unsupported: there is one recorder).

## docs/PLAN.md, section 6 (WING)

- Mixing Station write coverage: a new test writes every writable parameter of the 3.1
  tree the way a remote app does and reads it back; see "Remote writes" below for what
  it found.
- RACK: `/$ctl/layer/RCK` (done), the FADERS screen's left toolbar (done), the chapter 10
  key combinations (done), looked at in renders at full HD, 2K, 4K and 1366 x 728.

## Remote writes

The new test (`every_writable_parameter_takes_a_remote_write` in the livedaw-wing crate)
writes a new value to each of the 27,379 writable parameters of the 3.1 tree and its
slot models, reads it back and undoes it. The first run: 25,853 took the write, 70 kinds
didn't. Fixed:
- `$ctl/layer/<section>/spidx` back to 0 left `sel` reading 22 (spill) until the next
  poll, so the section's other writes missed the shown key; it now shows the key again.
- The names of the fixed layer keys (CH1-12, DCA, CHANNELS...) answered the console's
  name whatever was written; a written name is kept and answered (Sidecar's own keys keep
  their names).
- `/cfg/solo/$srcsgrp` written AUX or LCL read back A (one port here); it reads back as
  set while it names the soloed port. `/cfg/solo/$srcsolo` written without a host
  channel read 0; the switch reads as set.
- `/io/out/REC/<n>/grp` written LCL read back A; as set now (as the other outputs did).
- On a RACK, `/$ctl/layer/RCK/sel` read 8 (no key) until a key was chosen: the default
  selection is the full console's CH1-12, which is the RACK's CHANNELS.
- The safes (`/$ctl/safes/...`) were fine: the test wrote text that isn't a safes list;
  it now turns a flag over.

Sidecar answers these with its own state on purpose (the test lists them):
- The spills' contents (`$spill/...`): a spill shows what it spills. The virtual
  section's `spidx` (it doesn't spill on a full-size WING).
- The scroll position (`ofs`) of a key that isn't shown: Sidecar scrolls the shown layer
  only, and a layer chosen again starts at its first fader.
- Actions that read back the state: `/play/$action`, `/rec/$action`; `/$ctl/lib/$action`
  without a show; `/$globals/clkrate` (the audio device sets the rate).
- Preamp gains on their source's own steps: `/io/in/A/<n>/g` lands on LOCAL IN's 2.5 dB
  steps (A and LOCAL IN are the same sources here; the tree gives A 0.5 dB steps), and a
  strip whose source has no preamp (AUX 2 plays the USB player) keeps 0.

## Completion estimate

About 90 % for the WING family (88 % before). The RACK now has everything the manual
gives it (the FADERS screen's toolbar, the chapter 10 key combinations, its layer
section for remote apps); remote apps' recorder pages drive Sidecar's multitrack
recorder; and a test of every writable parameter shows remote apps' writes take, apart
from a short list Sidecar answers on purpose. Since then the SD RECORDER keys are
complete, the custom controls' encoder has the SD-1 RECORDER, and the RACK's FADERS
screen was checked against the manual (it matches). Left: the WING-LIVE card's second SD
card (stored) and the owner questions below.

## Changes to shared files

All additive:

- `rust/crates/livedaw-ffi/src/wing.rs` and `include/livedaw_engine.h`: three new
  functions, `ld_wing_set_recorder`, `ld_wing_clear_recorder` and
  `ld_wing_take_recorder_action` (no struct changed, no ABI bump).
- `src/ui/MainComponent.cpp`: two lines, `engine.getWing().setRecording (recording.get())`
  beside `setHostSettings`, and `setRecording (nullptr)` before the recording session is
  destroyed.

The rest is in the WING's own files: `livedaw-wing` (`surface.rs`, `map.rs`, the new
`wlive.rs`, `osc.rs` and `native.rs` for the renamed `list_items`), `src/engine/WingRemote.*`,
`src/ui/MainDisplay.*`, `MonitorsPage.*`, `ViewPages.*`, `RackSection.*`,
`tests/WingTests.cpp`, `tests/WingUiTests.cpp` (a second test class, `WING RACK`,
registered by its own static instance like the first), the new `src/engine/WingRecorder.h`
(the recorder's session list and markers, shared by the remote and the keys),
`src/ui/CustomControlsPage.cpp` (the WING's CC EDIT) and `docs/WING_GAPS.md`.
`rust/crates/livedaw-session/src/custom.rs`: SD RECORDER's option list grew (append-only:
five keys, then SESSION 1-20 and MARKER 1-20; `SD_SESSION_FIRST`, `SD_MARKER_FIRST`,
`SD_NUMBERED`), and a new encoder category 11, SD RECORDER (`ENCODER_SD_RECORDER_CATEGORY`,
`SD_ENCODER_FUNCTIONS`: POS, MARKER, SESSION). `src/ui/CustomControlsPage.h`: the matching
`EncSdRecorder` at the end of the encoder categories.

## Sidecar's choices made this sprint

- A console key beside the screen (SETUP, UTILITY, CLR SOLO...) counts as held only
  while the pointer holds it or after a right-click; a click from code always counts as
  a press. (A key clicked from code stayed down until painted, so an off-screen display
  took it as held and ignored the next presses.)

- The RACK's touch-on combination: the series manual (chapter 10) says SETUP + CLR SOLO,
  the RACK's quick start guide says UTILITY + CLR SOLO. Both work.
- `/$ctl/layer/RCK` and `/$ctl/layer/CMPCT` are the left section on that model: on a RACK,
  RCK takes edits (sel, ofs, spill, the layers' names and faders) and CMPCT only shows the
  COMPACT's layers; on a COMPACT the other way round. A layer's faders edited through either
  are the left section's, so both show them.
- A layer chosen elsewhere brings the RACK's section back to the channels (it already did
  for an FX spill).
- The WING-LIVE card over the network (`/cards/wlive/1`): the remote protocol document
  names the nodes but not all their meanings. Sidecar's readings: the session list is
  numbered from 1, newest first (as Sidecar's recorder screen lists them); GOTOMARKER 0 is
  the session's start and 101 its end; EDITMARKER moves a marker to the play position (the
  recorder screen's UPDATE); PAUSE stops, keeping the position (Sidecar's recorder has no
  pause), so the state reads STOP, PLAY or REC; opening another session saves the open
  one's changes first (a card has nothing unsaved); deleting a session moves its folder to
  the trash and never deletes the open one. Card 2 stays stored (one recorder).
- The SD RECORDER keys the manual doesn't describe: PLAY / GO TO MARKER act on the last
  marker at or before the play position (else the session's start); PREV / NEXT SESSION
  open the neighbouring session in the recorder's list (newest first) rather than moving
  a cursor; SELECT SESSION opens the session the SD encoder picked, else shows the
  recorder screen, where a session is chosen. SESSION keys don't light (their list is a
  folder scan, too slow for the keys' timer).
- The SD-1 RECORDER encoder, which the manual names only: POS moves the play position
  over the recorder screen's timeline (as the knob under it does); MARKER steps through
  the session's start and its markers and goes to each; SESSION picks a session in the
  recorder's list without opening it (opening one per detent would save and load at
  every step), and SELECT SESSION opens it. Nothing moves while recording.
- The RACK's FADERS screen keeps the WING's fixed strip width, right-aligned against the
  layer column, so its four strips leave an empty area right of the toolbar. The manual
  has no picture of that screen; its WING FADERS and OVERVIEW screens (figures 53 and 56,
  pp. 61 and 64) leave the same kind of empty area when a section has fewer strips.

## Questions only the owner's console can settle

- WING RACK: the panel drawings show a small round control under the knob beside the
  screen, where the full-size WING has its blank key, but chapter 10 says the RACK has no
  blank key (CLR SOLO stands in). Sidecar keeps drawing the small key there. What is it?
- WING RACK: touch back on with UTILITY + CLR SOLO (quick start guide) or SETUP + CLR SOLO
  (manual)? Both work in Sidecar.
- WING RACK: does choosing a layer from a remote app while CUST, the mute groups or a
  transport shows switch the section back to its channels?
- On a full-size WING, what do `/$ctl/layer/RCK` and `/$ctl/layer/CMPCT` answer?
- Does each layer key keep its own scroll position (`ofs`) on the real WING, so a layer
  chosen again shows the faders it was scrolled to? (Sidecar starts it at its first.)
- Can a remote app rename the fixed layer keys (CH1-12, DCA), and does the surface show
  the new name? (Sidecar keeps and answers the name; its surface shows its own.)
- WING-LIVE over the network: what do GOTOMARKER 0 and 101, EDITMARKER and the session
  list's numbers mean on a real card, and what does `$stat/sessionlist`'s number after
  the date ("+10", " 10") count?
- SD-1 RECORDER keys: do PLAYMARKER and GOMARKER act on a marker chosen with the SD
  encoder (MARKER mode) or on the last one passed? Do PREV_S / NEXT_S move a cursor that
  SELSESSION then opens, or open the session at once? Does the SD encoder's SESSION open
  sessions as it turns, or only pick one (as in Sidecar)?
- WING RACK FADERS screen: do the four strips sit against the layer column (as on the
  WING's screens) or next to the toolbar?

## Status (2026-12-08)

Server runs: build OK; `WING RACK` (all parts), `WING surface UI` and `WING remote` pass;
`cargo test -p livedaw-wing` passes, the whole-tree write test included. (`WING remote`'s
recorder test needed the engine to run blocks after PLAY and STOP, waiting for the disk
to prime: the transport takes effect in the audio thread.)

Later the same day (the SD keys): build OK; `WING surface UI` and `WING remote` pass;
`cargo test -p livedaw-wing -p livedaw-session` passes.

Then (the SD encoder, on the main branch merged in): build OK; `WING surface UI` passes;
`cargo test -p livedaw-wing -p livedaw-session` passes.

CI fixes (the main branch's sanitizer and Raspberry Pi jobs, the WING-LIVE recorder
test): the remote's session and marker numbers were checked with a test that lets 0
through, forming element -1 of an empty list (now 1-based checks); and the session list's
order depended on how Linux lists a folder (sessions made in the same second tie, and a
rename moves Linux's "creation" time). Ties now go by path, and the remote keeps its
earlier order across scans (a renamed session keeps its number; new sessions go first). Server: build OK; `WING remote` and
`WING surface UI` pass.

Done since: the RACK's FADERS screen checked against the manual (figure 72 is the
MONITORS screen, whose toolbar matches; the WING's own FADERS and OVERVIEW screens leave
the same empty area beside fewer strips, so the layout stays), the SD RECORDER keys and
the SD-1 RECORDER encoder.

Still to do:
- Anything else the manuals show that Sidecar lacks (being checked).

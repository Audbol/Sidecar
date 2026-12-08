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

## docs/PLAN.md, section 6 (WING)

- Mixing Station write coverage: a new test writes every writable parameter of the 3.1
  tree the way a remote app does and reads it back; see "Remote writes" below for what
  it found.
- RACK: `/$ctl/layer/RCK` (done), the FADERS screen's left toolbar (done), the chapter 10
  key combinations (done), looked at in renders at full HD, 2K, 4K and 1366 x 728.

## Remote writes

(Filled in from the server's run.)

## Completion estimate

(Filled in at the end.)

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
registered by its own static instance like the first) and `docs/WING_GAPS.md`.

## Sidecar's choices made this sprint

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

## Questions only the owner's console can settle

- WING RACK: the panel drawings show a small round control under the knob beside the
  screen, where the full-size WING has its blank key, but chapter 10 says the RACK has no
  blank key (CLR SOLO stands in). Sidecar keeps drawing the small key there. What is it?
- WING RACK: touch back on with UTILITY + CLR SOLO (quick start guide) or SETUP + CLR SOLO
  (manual)? Both work in Sidecar.
- WING RACK: does choosing a layer from a remote app while CUST, the mute groups or a
  transport shows switch the section back to its channels?
- On a full-size WING, what do `/$ctl/layer/RCK` and `/$ctl/layer/CMPCT` answer?
- WING-LIVE over the network: what do GOTOMARKER 0 and 101, EDITMARKER and the session
  list's numbers mean on a real card, and what does `$stat/sessionlist`'s number after
  the date ("+10", " 10") count?

## Status when the session stopped (usage limit)

First server run (commit e2919fd, before the recorder bridge): build OK. Failing, to fix next:
- `WING RACK` renders: only 7 labelled surface keys visible (the test wants 12): check the RACK's keys in the pictures (`slots/wing/shots`), then the expectation.
- `WING RACK` touch keys: touch goes off but not on again, and the full-size WING case fails: a latched key (right-click) seems to stay held, or `triggerClick` doesn't reach `onPress` after a latch; look at `ConsoleKey::holdDone`.
- Rust: `coverage_counts` (new numbers), `stored_parameters...` (line ~6062), `the_rack_and_compact_sections...` (line ~5747) and the whole-tree write test (its report lists the writes that don't take; see `rust.log`).
Commit a4a4c97 (the WING-LIVE recorder bridge) has not been built yet.

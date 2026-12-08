# PRO2 sprint (branch `claude/sprint-pro2-707353`)

Work on the Midas PRO2 from `docs/PRO2_GAPS.md` and PLAN.md section 8, most used first.
Facts come from the PRO2 Owner's Manual (pages given); nothing of the maker's software was used.

## Changelog lines (plain words)

- PRO2: scenes can have events, as on the console. A MIDI event sends a message when its scene is
  entered, left or recalled again (after a time offset if you like); an incoming event waits for a
  MIDI message instead. Internal events recall LAST, NEXT, NOW or jump to a scene, or show notes on
  the Automation screen. GPIO events keep and show the closure's state (Sidecar has no GPIO
  hardware).
- PRO2: crossfades. A crossfade event moves a crossfade group's faders, mutes or pans to the
  scene's values over a fade up or fade down time, with a two-part curve (% of travel in % of
  time). CANCEL pauses a crossfade and stops it when pressed again, NOW carries on, OK jumps to
  the end. Moving a fader by hand takes it out of the crossfade.
- PRO2: the GLOBAL CROSSFADE AND EVENTS scene at the top of the cue list: its events go with
  every recall, and a scene's own crossfade of a control wins over the global one.
- PRO2: the Crossfade Groups screen (Automation menu): New, Rename, Delete, and every source in
  panels by type with ALL, INVERT and NONE. The example group holds everything until edited.
- PRO2: Edit Scene Properties has a Lock box: a locked scene's events and crossfades are held,
  and locking one ends what it still had waiting (to break a loop of events).
- PRO2: the safe scene, 0.00, at the top of the cue list: mutes off, gains at 0 dB, levels and
  faders off but the VCAs at 0 dB, the hardware safes kept. LAST from the first scene goes to it,
  NEXT from it goes to the first scene.
- PRO2: the cue list has Lock, Type and Time columns, events under their scenes (a blue bar counts
  down an event's time offset), the Show window (the eye) to leave out empty scenes or kinds of
  event, and Zoom List.

## PLAN.md items finished or found

- Finished: "events and crossfade groups (pp.185-198) with lock and Show Editor (p.86)" — events,
  crossfades, crossfade groups and lock are done; the Show Editor is next.
- Finished: "scene 0" (p.165).
- Found: a recall during a crossfade ends the crossfades of the controls the new scene sets;
  those it leaves (safes, recall scope) carry on. The manual doesn't say; this is Sidecar's reading.

## Completion estimate

About 83 % (was about 80 %): events, crossfades, lock and the safe scene were the largest missing
part of the automation section. Still missing: the Show Editor, the sheets, the Preset Manager,
the other solos, surround.

## Changes to shared files

- `rust/crates/livedaw-session/src/show.rs`: a `pro2_events` field on `Scene` (saved as
  `<Pro2Events>` in the scene); `recall_scene` asks `pro2_events::before_recall` before and calls
  `after_recall` after a recall; `tick_at` moves the PRO2's events on; new `push_midi` and
  `clear_current_scene` (crate only).
- `rust/crates/livedaw-session/src/lib.rs`: `pub mod pro2_events;`.
- `rust/crates/livedaw-ffi/src/lib.rs`: `pub mod pro2;` (the new file `src/pro2.rs`).
- `rust/crates/livedaw-ffi/include/livedaw_engine.h`: new constants (`kPro2Event*`, `kPro2When*`,
  `kPro2Do*`, `kPro2Msg*`, `kPro2Xfade*`), new structs `LdPro2Midi`, `LdPro2Event`,
  `LdPro2Progress` and the `ld_show_pro2_*` event functions. Nothing existing changed, so the ABI
  version stays.
- `src/engine/Show.h/.cpp`: a block of PRO2 event wrappers; the show's timer keeps going while the
  events are busy and runs the recalls they ask for (one a tick) and their MIDI; `afterRecall`
  starts the timer when events wait.
- `src/engine/MidiRemote.cpp`: a message on the external MIDI port also goes to
  `Show::pro2MidiIn` (the PRO2's incoming events; nothing on other consoles).
- `CMakeLists.txt`: `tests/Pro2Tests.cpp` added to LiveDAWTests.

## Questions only the real console can settle

- When a scene is recalled during a crossfade, does the running crossfade stop, or run on for the
  controls the new scene doesn't set? (Sidecar: it stops where the new scene sets the control.)
- Does an event with "Scene Recall" fire when the scene is entered (first recall), or only when
  recalled again while current? (Sidecar: only when recalled again; "Entry And Recall" does both.)
- Do the global events go on a recall of a locked scene? (Sidecar: no.)
- Is NOW during a paused crossfade the only way on, or does NOW also recall the highlighted scene
  at the same time? (Sidecar: it only carries on.)

## Show Editor (in progress, untested)

- Rust `livedaw-session/src/pro2_editor.rs`: PASTE TO SCENES (OM p.86, Appendix K). Sources: channels/outputs, an output's GEQ, an effects unit, a VCA's membership. Sections: Config, Dyn, Gate, EQ, Aux Sends, Mtx Sends, Fader, Recall Scope, Routing. Tests in `tests/pro2_editor.rs`.
- C ABI: `ld_show_pro2_editor_paste`, `ld_pro2_editor_parts`, struct `LdPro2Source` (16 bytes) and the `kPro2Edit*` constants in `livedaw_engine.h` (additive; ABI not bumped). Shared files changed: `livedaw-session/src/lib.rs` (`pub mod pro2_editor;`), `livedaw-ffi/src/pro2.rs`, the header.
- Not compiled yet. Still to do: build and test on slot pro2; the Show wrapper, a Show Editor page with its menu entry and a SHOW EDITOR button on Automation, and C++ tests.
- Sidecar keeps no store scope in a scene, so there is no Store Scope section; POP groups are the surface's, not a scene's.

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
- PRO2: the Show Editor (Automation menu, or SHOW EDITOR on the Automation screen): pick channels,
  outputs, GEQs, effects units or VCAs, the sections to copy (Config, dynamics, gates, EQ, aux and
  matrix sends, the fader section, recall scope, routing) and the scenes, then PASTE TO SCENES puts
  those settings, as they are now, into the scenes.
- PRO2: the Input, Output, Group and Effects Sheets (the menu's Naming Sheet, Group Sheet and
  Effects Sheet): each channel's, group's, effects unit's and GEQ's name, typed or picked from a
  list, and colour from the palette; a VCA's or POPulation group's FILL gives its members its colour.

## PLAN.md items finished or found

- Finished: "events and crossfade groups (pp.185-198) with lock and Show Editor (p.86)" — events,
  crossfades, crossfade groups, lock and the Show Editor are done.
- Finished: "scene 0" (p.165).
- Finished: "the naming, group and effects sheets" (p.213).
- Found: a recall during a crossfade ends the crossfades of the controls the new scene sets;
  those it leaves (safes, recall scope) carry on. The manual doesn't say; this is Sidecar's reading.

## Completion estimate

About 85 % (was about 80 %): events, crossfades, lock, the safe scene and the Show Editor were the
largest missing part of the automation section; the sheets fill in the naming screens. Still
missing: the Preset Manager (and the scope screens' presets), the other solos, surround.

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
- Should the inputs/outputs and vcas screen access keys open the sheets (as the manual says) rather
  than the channel banks and the VCA Groups screen?
- Is NOW during a paused crossfade the only way on, or does NOW also recall the highlighted scene
  at the same time? (Sidecar: it only carries on.)

## Show Editor and the sheets: notes

- Shared files: `livedaw-session/src/lib.rs` (`pub mod pro2_editor;`); `livedaw-ffi/src/pro2.rs`
  (`ld_show_pro2_editor_paste`, `ld_pro2_editor_parts`, `LdPro2Source`); the header (those and the
  `kPro2Edit*` constants; additive, ABI not bumped); `src/engine/Show.h/.cpp` (`pro2EditorPaste`,
  `getPro2EditorParts`).
- Sidecar's readings: there is no Store Scope section (Sidecar keeps no store scope in a scene);
  POPulation groups are the surface's, not a scene's, so the Show Editor's groups are the VCAs. The
  remote amplifier's gain and 48V are the stage box source's, so Config leaves them. An effects
  unit's settings go with any section but Recall Scope and Routing, its input patch with Routing; a
  VCA's membership goes with any section but Recall Scope; a GEQ with EQ.
- Sheets: a POPulation group's name and colour, an auto-mute group's colour and the effects units'
  and GEQs' names and colours are kept in the app's settings (like the POPulation groups' members),
  not in the show. The name lists are Sidecar's own; the console's Set Name Lists preference isn't
  built. The screen access keys still open what they opened (the manual has inputs/outputs open the
  Input and Output Sheets and vcas the Group Sheet): an owner question, see above.

## Test runs

- 2026-12-08, slot pro2, the whole branch: build OK; LiveDAWTests "PRO2" (events, crossfades, lock,
  safe scene, the Show Editor, the sheets) passed; `cargo test -p livedaw-session -p livedaw-ffi`
  passed (with the new `pro2_events` and `pro2_editor` tests).

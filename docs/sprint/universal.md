# Sprint: the Universal Mixer (December 2026)

Branch `claude/sprint-universal-8d158e`, cut from 3617841. Slot `universal` on the server.

## Changelog lines (user-facing, plain words)

- COPY FROM has a window of its own (SETUP > PREFERENCES > COPY FROM ANOTHER CONSOLE...): the console it
  copies from and what both consoles have, a tick-list of what to copy (NAME, PREAMP, GATE, EQ, DYNAMICS,
  SENDS, FADER, ROUTING, GROUPS) with PRESETS for the usual sets, which strips (channels, aux, buses, mains,
  matrices), all channels or a range (FROM, TO) onto any channel here (ONTO HERE: their 1-24 onto 25-48 here),
  FIT TO THIS CONSOLE or KEEP THEIRS, and a line saying what COPY will do and what will find no place. The
  report shows in the same window, with UNDO COPY. The ticks are remembered.
- A channel's STRIP page (in the inspector) has COPY FROM ANOTHER CONSOLE...: that one channel from another
  console's channel, in the same window.
- MONITORING has the console's two oscillators (OSC 1 and OSC 2): on and off, sine, pink noise, white noise or a
  band of noise, level, frequency with 440 Hz, 1 kHz and 10 kHz keys, and which channels take it.
- The console can be locked (MENU > Lock the console, or Ctrl+L): nothing on it moves until UNLOCK is held for two
  seconds; windows of their own lock with it.
- A user layer's ADD key adds a range of strips at once (CH 25-32, every bus, all the matrices) as well as a DCA.
- Pop-ups from a view in a window of its own (a section window) are drawn in the Universal Mixer's theme, over that
  window, like those over the main window.
- A strip's gate, EQ and dynamics have PRESETS in the block editor: save the block alone as a preset in the Library
  folder, and load any preset's gate, EQ or dynamics onto it (a whole channel preset lends that block alone).
- The MIXER has a gang: Ctrl or Shift and a tap on strips' name tabs (or the strip's menu) gangs them; their faders
  move by the same travel and their MUTE and SOLO go together; PASTE on a ganged strip goes onto the whole gang. It
  lasts until Esc or the menu's End the gang.
- A recall-safe strip's name tab in the MIXER says SAFE.
- FADERS > METERS chooses where the MIXER's strip meters read: the input, after the trim, before or after the fader.
- LIBRARY's FOLDER key also lists the USB folder (the WING surface's LIBRARY USB) and the open show's folder; SAVE
  SCENE writes into the folder shown.
- LIBRARY's OTHER filter lists WING snapshots and shows and audio clips: LOAD brings a WING snapshot onto the
  console and a WING show's snapshots in as scenes; ADD TO SHOW makes a clip a scene.
- SCENES has UNDO RECALL: the console as it was before the last recall; pressed again, that recall again.
- A strip's menu in the MIXER (right-click or long-press its name tab) has Rename..., Colour and Recall safe.

## Changelog lines after test.4

- ROUTING > INPUTS: a channel takes its source's mode, as on the WING: a stereo channel patched to a mono input
  goes mono instead of taking the next input too.

## PLAN.md items

- Section 5, COPY FROM: "still open from 2: a channel range and a tick-list in the window" is done, and step 5's
  "a strip offset" and "copying a single channel from another console from the strip's own menu" with it.
  Left of step 5: COPY FROM on the consoles' own SETUP pages (their surfaces belong to other sessions).
- Section 5, third pass, "Left: pop-ups from a section window in the WING's colours": done (a pop-up layer in each
  section window).
- Section 5, "Look at it again in the renders after that pass": a test renders every view (see below).
- Section 5, user-defined layers: adding a range of strips at once. Left there: the check against real consoles.

## Tests added

- `Universal Mixer COPY FROM window` (UniversalUiTests.cpp): the source read from a file, ticks and presets, the
  range and ONTO lines, a copy onto other channels, the report, UNDO COPY, the strip's own COPY FROM.
- `Universal Mixer oscillator`, `Universal Mixer layer ADD`, `Universal Mixer lock`, and a case in
  `Universal Mixer section windows` for a pop-up in a section window.
- `Universal Mixer block presets`, `Universal Mixer gang` (with PASTE onto the gang).
- `Universal Mixer pictures` (category `UniversalPictures`, not in the default run): every view and page with a
  band's show (dark at 1920 x 1080, light at 1280 x 720, high contrast at 1500 x 900), checking nothing is cut off;
  `LIVEDAW_UI_SNAPSHOTS=<folder>` keeps the pictures.
- Rust `copy_console`: a range onto other channels; channels moved past the end reported.
- The ROUTING case in UniversalUiTests: a stereo channel on a mono input goes mono; on a stereo pair it is stereo.

## Completion estimate

About 79% (from 78%; 73% before the sprint): ROUTING's source mode since test.4.
Before that: about 78% (from 73%): COPY FROM's open items, the oscillators, the lock, a gang, block presets, a meter point and the
section windows' pop-ups are in; left are the hosted pages' own type, the user layers' check against real consoles, and
COPY FROM on the consoles' own SETUP pages.

## Status

- Built and passed on the server: everything up to f3718ea (the lead merged it into the main branch, full tests
  passed there; the lead loosened the gang fader test's tolerance to 1.0e-3 on main: leave that line alone here).
- d3050a0 merged into main (the lead); main merged into this branch (2026-12-08) for the engine's `patchInput`.
- Built and tested on the slot (2026-12-08 15:28, category LiveDAW): ROUTING's channel taking its source's mode
  (b812f91). All passed. Then main (f581bdbc) merged in (3d56eb2).
- Pictures run on the merged branch (2026-12-08 15:45): built, every case passed. SCENES at 1280 x 720: UNDO RECALL
  on one line in the run group, dim until a recall. Pictures deleted.
- Pictures run (2026-12-08 10:29): built; 185 of 187 cases passed. The two failures were one fault: a strip's
  section divider 4 px above a short column when the meters collapse (fixed, `StripColumn::resized`). Looked at
  (light 1280 x 720 and dark 1920 x 1080): the USB page (whole at 1280, its keys' words fit), the gang's marks, the
  COPY FROM window, the lock, LIBRARY with OTHER, MONITORING, the inspector's chain with PRESETS. Nothing else to
  fix seen. Pictures deleted.
- Built and tested on the slot (2026-12-08 11:41, category LiveDAW): UNDO RECALL in SCENES, the strip menu's
  Rename..., Colour and Recall safe, the divider fix. All passed but "A ganged fader moves the others...", 0.000146
  off its 1.0e-4 tolerance: the lead loosened that line on main to 1.0e-3 (left alone here as asked).

## Shared files changed (all additive)

- `CMakeLists.txt`: `src/ui/universal/CopyFromPanel.cpp` added to the app's sources, after SetupView.cpp.
- `rust/crates/livedaw-session/src/copy.rs`: `CopyPlan::onto` (the channel here the first copied channel goes
  onto); left-out channels moved past the end are worded "they would go past this console's N".
- `rust/crates/livedaw-ffi/src/session.rs` and `include/livedaw_engine.h`: `ld_show_copy_from`'s `kinds` bits
  16-31 carry that channel (0: the same numbers); the signature is unchanged, only its comment grew.
- `src/engine/Show.h/.cpp`: `Show::copyFrom` takes `ontoChannel` (a last argument, 0 by default).
- `src/ui/universal/Widgets.h/.cpp` (the Universal widgets, which console surfaces use too): `FaderControl::onUserMove`,
  called after a user's move; unset by default, so the surfaces are unchanged.
- `docs/USER_GUIDE.md`: the Universal Mixer chapter only (MENU's lock, the gang, block PRESETS, the oscillators, the
  COPY FROM window, the layer editor's ADD).

## Questions only the owner (or a real console) can settle

- COPY FROM: should a strip's own COPY FROM also be offered on buses, mains and matrices (it would copy the one
  of the same number; only channels take a range today)?
- Lock: should the lock keep the scene GO and the recorder's transport working (some consoles leave GO live)?
  Today everything is locked.

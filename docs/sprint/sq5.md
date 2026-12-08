# SQ-5 sprint (branch `claude/sprint-sq5-b096c8`, from 3617841)

## Changelog lines (for the user)

- SQ-5: an on-screen keyboard names scenes, channels and DCAs, as the console's does: Shift (held: caps lock),
  a numbers page, a colour page for channels and DCAs, Cancel, Apply and X. The Scene Manager's name field
  opens it; with no scene picked, the name you type stores a new scene. A channel's or DCA's name on
  Processing, Routing and their overviews opens it too, and it stays up while you select other channels.
- SQ-5: Crossfade Time works: 0 to 20 seconds per scene. As on the console, a recall glides the sends and
  pans (an input's, FX return's and Group's level to LR is a send) and sets the mix masters and DCAs at once.
- SQ-5: scenes keep the SoftKeys, Strip Assign, the footswitch, Ganging and the USB patch, and their Recall and
  Global Filter items now work. Soft Rotaries, SQ-Control and the ME patch stay dim (an SQ-5 has no soft
  rotaries; Sidecar has no ME system).
- SQ-5: the Meters RTA's Stereo view: 1/3rd-octave bars of the left side above the right's.
- SQ-5: the I/O screen as the console has it: Inputs (Input Channel, Mix Ext In), Outputs (Direct Outs, Mix Outs,
  Rack FX, Listen Out) and Tie Lines; Local and USB sockets; the Patch switch (Safe I/O Patching in Surface
  Prefs); sequential patching (hold an open block, turn the touchscreen rotary, touch it again); a local input
  socket's pop-up (48V held, Pad, Gain); sockets in use shown dark; drag both ways.
- SQ-5: USB Meters: the USB player's and the USB recorder's levels, named for what they feed and take.
- SQ-5: Talkback's Pad is its channel's socket's, as its Gain and 48V are.
- SQ-5: I/O's Input Channel Patch library (the Library key on Inputs > Input Channel): store and recall every input
  channel's sockets; two factory items patch one to one from the local and from the USB sockets.
- SQ-5: Confirm Scene Operations works (on by default): Go, Store and Delete in the Scene Manager ask for a second
  touch.
- SQ-5: Data's Store New asks for the show's name, and the Name field renames a stored show.
- SQ-5: the DCA/Mute Groups page's View keys: every channel that can be in the group, members lit, touch to assign.
- SQ-5: Surface Prefs' Processing Screens Follow Surface (off by default): turning the Preamp, HPF, Gate, Comp or
  EQ rotaries, or pressing an In key, shows that processing page with the value picked. PEQ Band Follow Screen
  (on by default): picking a band's value on the PEQ page moves the surface's band keys to it.
- SQ-5: Surface Prefs' Delay Units (milliseconds, meters, feet or samples) and Temperature (-20 to 40 degrees,
  for meters and feet): the Preamp page's delay, an input's or a mix's, reads in them.
- SQ-5: Talkback's HPF works: the talkback's own (20 Hz to 2 kHz, 24 dB/octave), on the talk signal after its
  channel's processing, apart from the channel's HPF. Saved with the show.
- SQ-5: Surface Prefs' Brightness works, and Home's Brightness key opens it: Touchscreen dims the screen, LEDs
  the keys, rotary centres, Pk and meter lights, Channel Strip LCDs the strips' backlights, and Light Bar
  Brightness and Balance the lit bar under the screen and its colour, cooler or warmer.
- SQ-5: an output socket's number on the I/O screen opens its pop-up with Polarity, which turns that output
  over. Saved with the show.

## PLAN.md section 6

- Done: "SQ-5, still dim": Crossfade Time, the Control filters (SoftKeys, Strip Assign, Footswitches, Ganging),
  the USB patch filter, the RTA's Stereo view, the scene name field.
- Still dim, with reasons: the Soft Rotaries and SQ-Control filters (an SQ-5 has neither), the ME patch filter
  (no ME system), SLink, ME and I/O Port sockets (nothing behind them), Digital I/O's choices (Sidecar runs on
  the audio device's clock and rate), I/O Port (no option card), Mix Ext In from
  SLink, Talkback and Listen outputs on Listen Out.
- Done since: Processing Screens Follow Surface, PEQ Band Follow Screen, Delay Units and Temperature,
  Talkback's HPF, the brightness settings (and Home's Brightness key), output sockets' Polarity.
- Network, Users, Sync, USB Format, Calibration and DAW Control stay dim by the owner's choice.

## Completion estimate

About 93% (was 85%). The scene, naming, RTA and I/O gaps the plan listed are closed, Surface Prefs all act,
and output sockets turn over; what is left is mostly what Sidecar has no hardware or engine part for
(SLink/ME/option cards, Digital I/O's clocking), Listen Out's Talkback and Listen outputs, and the owner's
checks on a real console.

## Changes to shared files

- `CMakeLists.txt`: one line, `target_sources(LiveDAWTests PRIVATE tests/Sq5Tests.cpp)` (the new test file).
- `rust/crates/livedaw-session/src/show.rs`: `Scene::surface` (a console surface's own text for the scene,
  saved as the scene's `surface` attribute when not empty); `start_fade`, on the SQ-5 profile only, sets the
  masters and DCAs at once (`sq_scenes::crossfade_jumps`).
- `rust/crates/livedaw-session/src/sq_scenes.rs`: `crossfade_jumps`; the Control and Output Sockets items that are
  now modelled.
- `rust/crates/livedaw-engine/src/analyser.rs`: the RTA ring keeps left and right (two channels); a stereo flag
  (`Analyser::set_stereo`), the right side's bands (`read_rta_right`). Mono (the default) is unchanged: one RTA
  of the sum.
- `rust/crates/livedaw-ffi`: `ld_scene_surface`, `ld_scene_set_surface` (session.rs), `ld_rta_set_stereo`,
  `ld_rta_read_right` (analysis.rs); their declarations in `include/livedaw_engine.h`. No struct changed.
- `src/engine/Show.h/.cpp`: `getSceneSurface`, `setSceneSurface`, and two hooks a surface sets while it is up:
  `captureSurface` (called by `addScene` and `storeScene`) and `onSceneRecalled` (after any scene recall).
- `src/engine/Analysis.h`: `setStereo`, `readRight`.
- `rust/crates/livedaw-engine/src/talk.rs`: `TalkFilter` (talkback's own HPF: on, frequency) and its audio side;
  `TalkBlock::filter` and `TalkBlock::signal` (the talk signal, filtered while the filter is on).
  `engine.rs`: `Engine::talk_filter`, its state in `AudioState`, the filter run after the channels; the
  destinations take `talk.signal` in place of the channel's PFL. Off (the default), nothing changes.
  `tests/console.rs`: one test. `livedaw-session/src/globals.rs`: the Talk element's `hpfOn` and `hpfHz`.
  `livedaw-ffi`: `ld_engine_talk_filter` (console.rs), and `TalkFilter`, `kTalkHpfMinHz/MaxHz` and the
  function in the header. EngineControls and TalkParams are unchanged.
- Output sockets' Polarity, on the main branch's `console_io` (merged into this branch once, as the lead
  asked): `livedaw-ffi` console.rs `ld_engine_set_output_inverted`, `ld_engine_output_inverted` (and a
  compile-time check that `POLARITY_PORTS` is the header's `kPolarityPorts`, 256); their declarations and
  `kPolarityPorts` in the header. `livedaw-session/src/globals.rs`: an `OutPolarity` element (the outputs turned
  over) saved with the show; a show with it turns the others back, an older show without it leaves them.
  `tests/globals.rs`: one test. The engine is unchanged.
- `tests/ScreenshotTests.cpp` (the SQ-5 part only): the I/O patch check turns the Patch switch on and touches
  blocks by name; Data's Store New goes through the keyboard; Stereo and the Control/USB filter items are expected
  lit; the Scene Manager's Store and Go are touched twice (Confirm Scene Operations).

## Questions only the owner's console can settle

- Names: how many characters a channel, DCA and scene name take (Sidecar: 8, 8 and 16), and the keyboard's
  numbers page (Sidecar: 1-0, then - / : ; ( ) & @ ', then . , ? ! # % *).
- Crossfade: do the mix masters and DCAs really jump (the guide says sends and pans only), and do an
  input's fader moves count as its send to LR (Sidecar: yes, they glide)?
- The Stereo RTA: is the left row above the right one, and are its bars 31 (Sidecar: 30 of 1/3rd octave)?
- Rack FX outputs: the FX unit's own output (Sidecar: its return's input), and which sources Listen Out lists.
- Sequential patching on the console is "hold and turn"; Sidecar's is hold, turn, then touch the block again
  (a mouse can't hold and turn at once). Does the console's run stop at a block already patched?
- The socket pop-up's 48V asks to be held: how long?
- Brightness: is the "light bar" the lit strip under the screen (Sidecar takes it so), what colours does its
  Balance run between (Sidecar: bluer to warmer white), and does each setting step in 5s from 0 to 100?

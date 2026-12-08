# Sidecar user guide

A tour of what Sidecar does, section by section. For installing, the first steps
and building from source, see the [README](../README.md); for how it works inside,
see [ARCHITECTURE.md](ARCHITECTURE.md).

Sidecar follows the Behringer WING's own screens and terms, so the WING's manual is
a good companion; this guide says where Sidecar differs. Sidecar is not affiliated
with or endorsed by Behringer or Music Tribe; "WING" is their trademark.

## Starting Sidecar

Sidecar opens with a window that asks how to start:

- **CONTINUE WHERE YOU LEFT OFF** keeps the console from your last session, as the
  autosave restored it, with the mixer it was on. **Esc** does the same.
- **A new mixer** starts a fresh console: WING (experimental), UNIVERSAL, X32, PROMIX 01,
  02R (very experimental) or PLUGIN HOST. It clears the console and its scenes. The session you
  left is kept as `autosave-previous.lshow` in Sidecar's data folder (see below).

The window doesn't open in safe mode, or when files in the LIBRARY's STARTUP folder
chose the show. Audio runs while it is open. SETUP > SIDECAR > INTERFACE changes the
mixer later.

Sidecar opens the audio device you used last (the very first start: the first ASIO
driver of an audio interface on Windows, JACK on Linux). If that device isn't there
(unplugged, or its driver or Virgil's service not running), it opens the system's
default device, and the event log (SETUP > LOG) says which; the next start tries yours
again.

### Getting a session back

Started a new mixer by mistake? The session you left is in `autosave-previous.lshow`,
in the folder that holds the autosave:

- Windows: `%APPDATA%\Sidecar`
- macOS: `~/Library/Sidecar`
- Linux: `~/.config/Sidecar`

Copy it into `Documents/Sidecar/Library`, then open it from the LIBRARY (the show's
OPEN). It holds the whole console, its scenes and its plugins as they were when you
quit. Each new mixer replaces it, so copy it before starting another one.

## A WING on your computer

- **Console topology:** 40 input channels, 8 aux channels, 16 stereo buses, 4 stereo
  mains, 8 stereo matrices, 16 DCAs, 8 mute groups and 16 FX slots. Unlike the
  hardware, the channel count is only limited by CPU, more buses can be added and
  **SETUP > SIDECAR > FX SLOTS** gives up to 64 FX slots (see *More FX slots* below).
- **Channel processing, in the WING's order:**
  - **INPUT:** trim, balance, polarity and delay (m, ft, ms or samples, converted as
    the WING does: 0.3 m per ms, 0.1 to 150 m, at least 16 samples).
  - **FILTER:** low cut (6-24 dB/oct), high cut (6/12 dB/oct) and the tool filter
    (TILT, MAX, AP1, AP2).
  - **GATE slot and DYNAMICS slot:** each holds any of the WING's **32 dynamics models**
    (gate, ducker, Even 88, Soul 9000, 160 VCA, LA leveler, 1176-style, Fair Kid,
    Bus comp, NSTR, limiters, de-esser...), with sidechain filter and source
    (KEY SOURCE: the strip itself or any input channel, taken at the KEY TAP: IN,
    FILT, 3, 4, 5, PFL, AFL or POST), and a crossover band on the dynamics slot. Aux,
    buses, mains and matrices key their DYNAMICS from the strip itself or any bus,
    main, matrix or aux, as on the WING, taken at BUS, DYN, PRE FDR, POST FDR, EQ or
    INS 2. A key from a strip that runs later in the block (a bus keyed by a main) is
    one audio block late.
  - **EQ:** the 6-band WING EQ (8 bands on buses) or the analog models (SOUL, E88,
    E84, F110, PULSAR, MACH4, PIA on buses), with blend/mix.
  - **PRE INSERT and POST INSERT** use the FX slots (16, or up to 64); the post insert can also join
    automix group X or Y (gain sharing; a channel is a member while its INS 2 is set
    to AUTO X / AUTO Y and ON, and its group's X / Y ENABLE is on).
  - Gate, EQ, dynamics and the pre insert run in any of the **24 process orders**, and
    bus sends tap at IN, FILT, 3, 4, 5, PFL, AFL or POST.
  - Fader, DCAs, mute groups, width and pan; sends to the 16 buses (PRE, POST or GRP
    mode, with pan), to the 4 mains and the 8 matrices. A mono channel pans like the
    WING: 0 dB on both sides at centre, the near side rising to +3 dB and the far side
    falling to off at the edge (a stereo channel's pan is a balance: unity at centre,
    the far side turned down).
- **Every bus feeds every other bus** (BUS → BUS, as the WING's 16): a bus runs after
  the buses sending to it, so a chain arrives in the same block; a loop (Bus 3 → Bus 7 →
  Bus 3) is cut at its lowest bus, whose loop send takes the previous audio block (the
  WING delays every bus to bus send by 8 samples). Matrices take the mains and a
  **DIRECT INPUT**: OFF, AES (no AES/EBU input here: silent), the PHONES (MON.PH), the
  SPEAKERS (MON.SPK) or the solo bus (MON.BUS), a block late, with its level and
  INVERT.
- **Buses, mains and matrices are channel sources** (ROUTING > CHANNELS, groups BUS,
  MAIN, MATRIX), a block late; **user signals** copy any strip and **user patches** any
  port (ROUTING > SOURCES, USER SIGNAL); any source plays on an output without a
  channel (ROUTING > OUTPUTS).
- **FX rack:** 16 slots, used by any strip's insert, each holding one of the WING's
  devices:
  - **26 premium effects** (slots 1-8): 16 reverbs (hall, room, chamber, plate,
    concert, ambience, vintage room/reverb/plate, gated, reverse, delay+reverb,
    shimmer, spring, VSS3, blue plate), dimension chorus, stereo chorus and flanger,
    stereo, ultratap, tape, oil can and BBD delays, stereo and dual pitch.
  - **32 standard effects:** graphic EQs, the analog EQs (Soul, Even 88/84,
    Fortissimo 110, Pulsar, Mach EQ4), dynamic EQ, multiband compressor, limiter,
    de-esser, enhancer, exciter, psycho bass, sub octaver and sub monster, phaser,
    tremolo/panner, rotary speaker, mood filter, tape machine, double vocal, pitch fix,
    five guitar/bass amps, body resonance, stereo imager and speaker manager.
  - **5 channel strips:** EVEN, SOUL, VINTAGE, BUS and MASTER.
  - **EXT:** a **VST3, AU (macOS) or LV2 (Linux) plugin**, or a **chain of up to 8
    plugins** in series (see *Plugin chains*), or the WING's **EXTERNAL** effect: an
    **outboard insert** through your interface's outputs and inputs (see *Outboard
    inserts*).
- **Outboard inserts** (WING manual 11.11, EXTERNAL): the EXT device's **SOURCE**
  key chooses **PLUGIN** or **OUTBOARD** (the FX slot menu has **Outboard insert
  (SEND / RETURN)** too); OUTBOARD asks first when the slot holds a plugin, which it
  unloads. An outboard slot sends what its strip inserts to its **FX
  SEND** and takes its **RETURN** back in its place. Its page, **EXTERNAL EFFECT**,
  is laid out as the console's: **SEND** shows the two outputs FX SEND is patched to
  (tap it for ROUTING > OUTPUTS, source group FX SEND: slot n's send is FX SEND 2n-1
  / 2n, shown as FX nL / nR) and **TRIM** (the send level, -18 to +18 dB); **FX MODE**
  **MONO** (one send and one return input, on both sides), **STEREO** (two each) or
  **MID/SIDE** (sends mid and side, decodes the return back to left and right);
  **RETURN** the input the gear comes back on (tap it: LCL, A, B, C, CRD or PLAY and
  the first input; STEREO and MID/SIDE take it and the next one; OFF passes the
  signal through, the send still going out), with the round trip under it; and
  **LATENCY** (0-800 samples; the WING tree gives no unit and counts insert latency in
  samples, the manual says ms). The return can only come back in the next audio
  block, so the slot's latency is one block plus the latency your interface reports
  both ways, plus LATENCY for the gear's own delay or what the interface doesn't report; delay
  compensation and the FX MIX's dry signal use it as a plugin's. Measure the round
  trip and set LATENCY if the direct and returned signals don't line up. The return
  source's GAIN, MUTE and pairing (ROUTING > SOURCES) apply. Shows and scenes keep
  the EXT settings and the FX SEND outputs (FX presets leave the outputs out); an
  EXT slot from an older show is a plugin slot, as before.
- **Plugin chains:** an EXT slot can run several plugins one after the other, and
  shows them in one window (OPEN EDITOR, or tapping a plugin slot).
  - **Chain bar** across the top: **IN ▸ plugin ▸ plugin ▸ … ▸ OUT**, then **+**
    (adds a plugin from the plugin list; the FX slot menu has **Add to chain** too).
    Each chip shows the plugin's name, a dot (green: running, hollow: bypassed, red:
    faulted; click it to bypass) and its latency when it has one. Click a chip to go
    to that plugin; drag it to move the plugin in the chain; right-click it for
    Bypass, Clear fault, Move earlier / later, Zoom, Collapse and Remove.
  - **Cards:** below the bar each plugin's editor sits under a slim title row:
    collapse ▾, the name, **BYP**, zoom **−** / **%** / **+** and remove (✕). A
    collapsed plugin shrinks to a thin column (ROW) so the others move up close;
    click it to open it again. Bypassed and faulted plugins are dimmed.
  - **ROW / FOCUS** (right end of the bar): ROW shows the editors side by side,
    scrolling sideways; FOCUS shows one at a time, with the chips as its tabs. The
    choice and the window's size are kept per FX slot.
  - **Zoom:** 50, 67, 75, 85 or 100 % per plugin; **FIT** picks for every plugin the
    largest step at which the whole chain fits the window's height. Sidecar shrinks
    an editor the best way it allows: a resizable editor is resized; a VST3 / VST /
    LV2 editor is asked to draw at a smaller scale (kept only if it gets smaller);
    generic controls, the sandbox panel and other built-in editors are scaled down. A
    plugin whose own window can't be scaled (most fixed-size VST3/AU editors without
    scaling support) shows **FIXED** with its zoom keys greyed out: collapse it
    instead. For a sandboxed plugin the zoom applies to Sidecar's panel, not to the
    plugin's own window (SHOW PLUGIN WINDOW). Zoom and collapse are saved per plugin
    with the show, and with its state in scenes and snippets: recalling one puts them
    back (scenes stored before keep the current view).

  A plugin without an editor gets generic controls, and a sandboxed plugin shows SHOW
  PLUGIN WINDOW with its generic controls. The EFFECTS tile names the chain
  ("TAL-Reverb + Pro-Q 3", or the first plugin and "+2" for three or more). The slot's
  FX MIX, bypass and CPU meter cover the whole chain. **A plugin that fails bypasses
  only itself:** if a plugin of a chain of two or more throws, outputs NaN/Inf or (in
  the sandbox) misses its block or loses its helper, its input passes straight on to
  the next plugin and the rest of the chain keeps running. Its header and chip show
  FAULT in red, the EFFECTS tile shows "1 PLUGIN FAULTED", and the event log names it
  ("FX 3: Pro-Q 3 (plugin 2 of 3) output NaN/Inf; bypassed, the rest of the chain
  keeps running"). **CLEAR** in its header (or BYP off and on, the chip's menu, or
  clearing the slot's fault) runs it again; a sandboxed plugin's helper is restarted
  meanwhile as for a single plugin. A faulted plugin counts as bypassed for the
  latency, and faults aren't saved. A plugin on its own (or a chain of one) faults
  the whole slot as before. A plugin's BYP takes it out of the chain and out of the
  latency. Adding, removing and moving plugins swaps the new chain in without
  stopping the audio; the plugins that stay keep running with their state. Removing
  the last plugin empties the slot.
- **More FX slots:** **SETUP > SIDECAR > FX SLOTS** sets how many FX slots
  the console has: **WING** (16, the default) or 32, 48 or 64 with **-** / **+** (16
  at a time). It is an app setting, kept between runs. EFFECTS then shows the rack in
  banks of 16 (keys **FX 1-16**, **FX 17-32** ... in the status bar; premium devices
  stay in FX 1-8), and so do the inserts' SELECT FX PROCESSOR window, the scene SCOPE
  and GLOBAL SAFE windows, ROUTING's FX SEND group, custom controls and the plugin
  latency list. **-** won't go below a slot in use (a device, a plugin, an outboard
  insert, or an insert assigned to it, even switched off): empty the last slots
  first. A show that uses more slots than set brings them along when it loads; shows
  save every slot in use. The WING remote (WING Edit) and the MIDI remote see FX 1-16
  only: a strip inserting FX 17 or above shows it as `FX17` there, and the slots
  above 16 can't be edited from them.
- **Plugin overview:** every plugin of every FX slot in a window of its own, to keep
  in view during a show, for instance on a second screen. Open it with **SETUP >
  SIDECAR > PLUGINS > PLUGIN OVERVIEW** or **Ctrl+Shift+P**. **CARDS** (the default) shows a
  card per slot: the slot and its state (**RUNNING** green, **BYPASS** / **NOT USED**
  grey, **PLUGIN FAULT** amber when a plugin of its chain faulted on its own, **FAULT**
  or **DOUBLE** red), the strips whose inserts use it, a picture of each plugin's
  editor in chain order (dimmed and marked when bypassed, framed red when faulted,
  with how old the picture is), the slot's IN / OUT meters, its CPU share and its
  latency. **LIST** shows one compact row per slot with a small picture. The title
  row sums it up (plugins, faults, DSP load, delay compensation). Touch a slot to
  open its plugin window. **ON TOP** keeps the window above the others; **-** / **+**
  scale it to read from further away. The window remembers its place (screen
  included), size, layout and scale, and opens again when Sidecar starts if it was
  open when Sidecar quit. It only reads the slots: nothing in it changes a plugin.
  - **Pictures:** a plugin draws its editor only while its window is open, so the
    overview shows the last picture taken. A plugin window takes one of each plugin
    it shows shortly after it opens and every 3 seconds while it is open (also when
    other windows cover it, on Windows); **CAPTURE ALL** opens each slot's plugin
    window in turn for about a second to take them, and closes the ones it opened. A
    plugin without a picture yet shows its name. On macOS and Linux only editors
    Sidecar draws itself (generic controls, the sandbox panel) can be pictured;
    native plugin views show as blank there.
- **Plugin delay compensation:** plugins that report a latency (lookahead limiters,
  linear-phase EQs...) delay their signal. Sidecar reads each plugin's latency and
  delays the other sources summed into the same bus, main or matrix by the
  difference, so parallel paths stay in time: a channel going to Main 1 directly and
  through a bus with a plugin arrives once, not twice. The compensation follows the
  bus stages (buses into the buses they feed, buses into mains, mains into matrices;
  a bus send closing a loop and the other block-late paths aren't compensated) and
  the tap of each send (an insert counts only once the send's tap point is past it).
  A plugin's FX MIX delays its dry signal by the plugin's latency too; an outboard
  insert counts as a plugin with its round trip as latency. It is on by
  default; **SETUP > SIDECAR > PLUGINS > DELAY COMPENSATION** turns it off, and the panel
  below shows the total compensation (the longest path the console is aligned to)
  and each loaded plugin's latency (a chain's is the sum of its plugins' that aren't
  bypassed or faulted). Compensation stops at 8192 samples (about 170
  ms at 48 kHz): a plugin reporting more is written to the event log and the panel
  shows the limit. Solo, the monitor paths, direct outs and the recorder's taps are
  not compensated, and a bypassed plugin adds no latency (the others are realigned
  within a tenth of a second).
- Processing models are recreated from the WING's parameter set (controls, ranges and
  behaviour), not circuit-modelled. The model tables are generated from the console's
  published parameter map. A model starts with the console's own defaults (the values
  WING Edit, which runs the WING's firmware, gives it: a HALL starts at PRE DLY 50 ms,
  DECAY 1.57 s, DAMPING 5k7 Hz), and FX RESET returns to them. Values read as on the
  console: fixed decimals per parameter, kHz with the k as the decimal point
  ("5k7 Hz", "2k99 Hz") and times in ms however long ("1503 ms").

## The surface

The window is a WING control surface and resizes to any screen, including ultrawides.
The smallest window, 1280 x 640, still holds every section of the surface, so a
1366 x 768 screen (the smallest supported) shows the whole console, maximized or not;
fader sections set wider than 12 + 8 + 4 faders (SETUP > SURFACE) need a wider window
for the whole custom controls and 4-Channel sections. The window first opens fitted
to the screen. In short windows the main display keeps a legible screen (as in a
1680 x 1000 window): the channel strip and the monitoring column narrow, and below
about 100 px of fader travel the strips fold their meter blocks away. For the
largest screen, show the display on its own (F10).
The screens follow the WING's own: the same panels, keys, colours and layout, set in
Barlow Condensed. The surface around them looks like the silver WING: a light grey
surface with mid grey decks (monitoring, channel strip, 4-Channel, custom controls),
light grey keys and dark grey SELECT / SOLO / MUTE keys, black fader caps, and the
scribble strips, meters and LCDs in black windows. SETUP > SIDECAR > SURFACE
FINISH **BLACK** shows the black WING instead: a black surface with printed
frames, keys backlit lavender in black bezels and silver fader caps. The finish is
an app preference (not saved in shows) and changes the surface at once; the
touchscreen looks the same in both. WING remote clients see the black WING as model
`wing-bk`.

SETUP > SIDECAR > INTERFACE chooses the window's interface: **WING** (the
surface described in this guide, the default) or **UNIVERSAL**, the Universal Mixer's
own interface (see *The Universal Mixer (preview)*). The window changes at once and the
choice is an app preference. Shows, scenes, the recorder, plugins and the remotes keep
working whichever interface shows. A show of a console that isn't a WING (more mains or
matrices, say) opens in the Universal Mixer; choosing WING then offers to make the
console a fresh WING.

SETUP > SIDECAR > CONSOLE MODEL **COMPACT** shows a WING COMPACT instead of
the full-size WING. The surface changes at once, and the choice is an app preference
like the finish. The COMPACT is black, so it always shows the black finish. It fits a
1366 x 768 window.

- **Top row:** the display unit (screen keys, screen, knob and CLR SOLO, the six
  encoders) and, at its right, the panel with USB AUDIO/DATA and MONITORING/TALKBACK.
- **Fader section:** 12 faders in three modules of four, with the COMPACT's layer
  column: **VIEW**, `1-12`, `13-24`, `25-36`, `37-48 AUX IN`, `BUS MASTER`,
  `MAIN MATRIX`, `DCA`, `USER 1`, `USER 2` and the shift keys. The section width
  settings don't apply: it always has 12 faders.
- **Key section:** **BUS**, **DCA**, **MAIN MATRIX** and **USER** choose what the 16
  keys do.
  - BUS: keys 1-16 are BUS 1-16. A press turns on Sends on Fader to the bus; held, it
    spills the bus (the sources sending to it come onto the faders). Either way the
    bus goes on fader 13. SETUP > SURFACE > BUS SPILL swaps press and hold.
  - MAIN MATRIX: keys 1-4 are MAIN 1-4, keys 5-8 the custom control keys of the set
    M/M, keys 9-16 MATRIX 1-8. A MAIN key pressed turns on Sends on Fader to the main
    (the faders show the channels' main sends); held, it spills the main: the
    channels, aux and buses feeding it come onto the faders (MAIN SPILL swaps them). A
    MATRIX key pressed spills the matrix: the channels, aux, buses and mains sending to
    it come onto the faders as their send levels; held, it turns on Sends on Fader to
    the matrix (MATRIX SPILL, on at first as on a factory-set WING, off swaps them).
    Either way the main or matrix goes on fader 13.
  - DCA: a press (or a hold) spills the DCA, its members coming onto the faders, and
    puts it on fader 13, both, as on a WING COMPACT. With USE DCA BUTTONS 1-16 AS CC
    on, the keys are the custom control keys of the sets D1-D4.
  - USER: the custom control keys of the sets U1-U4 (keys 1-4 U1, 5-8 U2, 9-12 U3,
    13-16 U4).
  - A key pressed again lets its bus, main, matrix or DCA go: fader 13 goes back to
    MAIN FADER, and Sends on Fader or the spill ends.
  - DCA assignment, as on the console: press a DCA key, hold fader 13's SELECT,
    and press the SELECT keys of the strips to put in the DCA (or take out; the
    layer keys still work meanwhile). While SELECT is held, the strips' SELECT
    keys light on the DCA's members.
- **VIEW** opens the FADERS screen. Hold it for CUSTOM CONTROLS on the keys' set (USER
  1-4 in USER mode, MAIN/MTX 5-8 in MAIN MATRIX mode, DCA 1-4 in DCA mode, DAW KEYS
  1-4 in DAW mode); ‹ › step through the sets. Each set has four keys, each with a function, a name and a
  colour. The colour shows beside the key's name on the LCD. A key with a parameter
  (FX PAR) also hands it to the knob right of the display, as the COMPACT's "hold the
  custom control and use the knob to the right of the main display". **DAW
  LAYER** (CC EDIT > OTHER) is the COMPACT's way into DAW remote control: assign it
  to a key, and that key switches DAW mode on and off as the full-size WING's DAW key
  does. In DAW mode the 16 keys and the four mode keys do nothing until you assign
  them, as on a WING COMPACT: they play sets of their own, **DAW KEYS 1-4** .. **DAW
  KEYS 13-16** (keys 1-16) and **DAW MODE KEYS** (BUS, DCA, MAIN MATRIX, USER), empty
  at first. Hold VIEW in DAW mode to edit them on CC EDIT (any function: DAW BUTTONS,
  MIDI, mutes ...). A key acts as long as it's held, and the LCD (which reads DAW)
  names it. So that you can get out again, a key whose DAW control is empty but whose
  control in the mode's own set is DAW LAYER still switches DAW mode off. The sets are
  saved with the show (custom control layers 33-37); WING remote clients don't see
  them, as the WING has no node for them.
- **Fader 13** is the main fader: SETUP > SURFACE > MAIN FADER > SOURCE (OFF, a main,
  a matrix or a DCA), MAIN 1 at first. The BUS and MAIN MATRIX keys put another bus,
  main or matrix on it while their key is selected. KEEP MAIN FADER leaves it on MAIN
  FADER whatever key is pressed. It has no scribble strip, only its meter: the small
  LCD beside it shows what fader 13 controls and what the 16 keys are, a lit key's
  cell filled.
- SETUP > SURFACE has the COMPACT's own rows: USE DCA BUTTONS 1-16 AS CC, MAIN FADER,
  KEEP MAIN FADER, **DCA SPILL ON SELECT** (the COMPACT's one DCA spill setting, off
  at first: on, SELECT on a DCA strip spills it, as the full-size WING's DCA SPILL; a
  DCA key always spills its DCA and puts it on fader 13), **BUS SPILL**, **MAIN
  SPILL** and **MATRIX SPILL** (on: the key's press spills and its hold turns on Sends
  on Fader; off: the other way round; at first BUS and MAIN off, MATRIX on). Settings
  from an earlier Sidecar with its own DCA SELECT SPILL row on turn DCA SPILL ON SELECT
  on. The full-size WING's rows
  USE F1-F3 AS CUSTOM CONTROLS, RIGHT SECTION SENDS ON FADER, USER LAYER LINK and DCA
  SPILL are hidden.
- The COMPACT has no channel strip section, custom controls section, 4-Channel
  section, center or right fader section, wheel or DAW key; Sidecar leaves them out.
- The VIEW screens show the COMPACT's two sections at the foot of the layer column:
  **COMPACT** (the fader section) and **VIRTUAL**, which only the screens have (WING
  manual 5.7): eight layers of its own, eight faders wide, empty and unnamed at first
  (the empty keys in the column). Fill them on VIEW > CONFIG and name them with
  RENAME, then mix them on FADERS or OVERVIEW. They are saved with the show, and the
  full-size WING keeps them.
  ROUTING has no AUX IN or AUX OUT group, as the COMPACT has no local aux inputs or
  outputs. SETUP > SURFACE > CH AUTOSELECT has one key, **CMPCT**.
- CONSOLE MODEL **RACK** shows a WING RACK: one row, black, with no faders. Left, the
  display unit without the six encoders under the screen (the parameter bar on the
  screen stays; use the knob right of the screen or drag on the screen). Right of it,
  the four-channel section: an LCD in four parts, an encoder for each channel's level,
  a MUTE and a SOLO key under each.
  - **INPUT AUX**, **BUSES MAIN**, **DCA MUTE** and **CUST TRANS** each toggle between
    two layers: channels 1-40 and aux 1-8; buses 1-16 and main 1-4 with matrix 1-8;
    DCA 1-16 and the eight mute groups (on the eight keys; the encoders do nothing);
    the custom controls and the transports (the USB player's, then the multitrack
    recorder's).
  - **<4** and **4>** step four channels through the layer; held, they jump to its
    first and last. On CUST they step through the 16 custom control layers. The
    two-digit display shows the page, or the custom control layer.
  - **VIEW** opens OVERVIEW of the layer; pressed again, FADERS; held, CONFIG. On CUST
    it opens CUSTOM CONTROLS. **HOME** opens FADERS and, pressed again, OVERVIEW: click
    a fader's name there (or the title tile) for the channel's HOME screen. Channels
    are selected on the screen: the RACK has no SELECT keys.
  - **LEVEL** is the PHONES level. The RACK has no MONITOR LEVEL, TALK, DIM or MONO
    controls: put them on custom controls. Sends on Fader and the DAW layer are custom
    controls too. FX SPILL puts a device's parameters on the four encoders.
  - The VIEW screens show **RACK** and **VIRTUAL** at the foot of the layer column.
    ROUTING has no AUX IN or AUX OUT group. CH AUTOSELECT has one key, **RCK**.
  - WING remote clients see model `wing-rack`.
- WING remote clients see a COMPACT: Sidecar answers with model `wing-compact`.
  Fader 13, the keys' mode and CH AUTOSELECT CMPCT are `/$ctl/cfg/mfdr`, `cscmode`
  and `autosel_CMPCT`, both ways; KEEP MAIN FADER, DCA SPILL ON SELECT, BUS, MAIN and
  MATRIX SPILL and USE DCA BUTTONS 1-16 AS CC are `mfdrkeep`, `dcaspill`, `busspill`,
  `mainspill`, `mtxspill` and `dcacc`. The
  key sets are `/$ctl/user/U1`-`U4`, `MM` and `D1`-`D4`, so WING Edit and Mixing
  Station see and set them (on the full-size WING too, as WING Edit lists them there),
  and the virtual layers are `/$ctl/layer/VRT/1`-`8`.
- The COMPACT has 24 local MIDAS PRO preamps where the full-size WING has 8, no local
  aux inputs and outputs, and 1x2 GPIO instead of 2x2. Sidecar's sources are its
  audio interface's inputs either way, so this changes no routing; LCL 1-24 all have
  LOCAL IN's GAIN range (-2.5 to +45 dB in 2.5 dB steps).

- **Three fader sections:** left (12 faders), center (8) and right (4), each with the
  WING's layer column: **VIEW** (the section's OVERVIEW; hold for CONFIG), the layer
  keys (left `1-12` ... `37-40 AUX IN`, `BUS MASTER`; center `DCA`, `MAIN MATRIX`,
  `AUX IN`, `BUS MASTER`; right `MAIN MATRIX`, `DCA`, `INPUTS`, `AUX IN`,
  `BUS MASTER`; all with `USER 1` / `USER 2` for your own banks) and the shift keys
  **◄4 / 4►**, which scroll longer layers four faders at a time (hold: to the start /
  end). Set a section to **Auto** (SETUP > SURFACE) and it shows as many faders as fit,
  which suits big channel counts. Layers hold strips, DCAs, **send levels** and **FX
  parameters**.
- **Spill** puts a computed layer on a section: a DCA's members (DCA SPILL in SETUP >
  SURFACE, then SELECT on the DCA), a strip's sends (SPILL on BUS / MATRIX SENDS), the
  channels, aux and buses feeding a main (FADER SPILL > MAIN on a CC key), the sends of
  the strips sending to a matrix (FADER SPILL > MTX) or an FX device's parameters (FX
  SPILL on the insert screens; MUTE sets a parameter to its default, an EQ gain to
  0 dB). Spill from the right section goes to the center section, a FADER SPILL key
  to its AREA (LEFT, CENTER or RIGHT), everything else to the left; the same key again
  brings back the layer and its scroll position. With SETUP > AUDIO > BUS SoF/SPILL
  ACTIVATES SOLO a bus, main or matrix spilled is soloed.
- **Fader strips** follow the WING's: a colour light bar (the strip's colour), the
  scribble strip (one backlight colour on every strip; number,
  source ports or mono, icon, the name on an inverted bar), SELECT, SOLO, the meter
  block (DYN LED, a stereo six-segment meter, GATE LED), MUTE and the fader with
  its printed scale. The meter reads PRE or POST as SETUP > SURFACE > METERING sets
  for the kind of strip (PRE for channels and DCAs, POST for the others at first): PRE
  is after TRIM and before the EQ and dynamics (TRIM moves it, the EQ doesn't, as on
  the console), POST after the fader; a DCA's shows its loudest member. The LEDs are
  green below -18 dB, orange from -18 dB and red at CLIP. SELECT on the selected strip again opens its HOME screen. With
  SETUP > SURFACE > SEL DBL CLICK **BUSFX** (the default), a bus, main or matrix opens
  its INS 1 screen instead, or INS 2 when INS 1 has no FX. MUTE
  flashes while a mute group, a DCA mute or SIP mutes the strip; with MUTEGROUP/SIP
  OVERRIDE, pressing it unmutes the strip until that mute changes.
- **SOF FLIP (Sends on Fader):** select a bus, main or matrix and the input faders set
  their send to it; select an input and the bus, main and matrix faders set its sends.
  With SETUP > SURFACE > ALTERNATIVE SOF MODE, hold SOF FLIP for this standard SOF,
  hold a strip's SELECT for the alternative one (its destination stays), and press SOF
  FLIP to end either (manual 4.9).
- Surface keys act on a press; keys with a second function act on **hold** (half a
  second, or right-click): slot on/off, VIEW for CONFIG, the shift keys.
- **Main display**, a 16:10 screen with the seven screen keys on its left (over its
  full height) and, on its right, **CLR SOLO**, the main L/R meter, the knob for fine
  adjustments of the last touched control and the blank key. The meter shows the MAIN
  METER SOURCE of SETUP > SURFACE (or a right-click on it): MAIN 1-4, MTX 1-8, PHONES,
  SPEAKERS or SEL CH (the selected strip). The blank key taps the tempo of a delay
  open on EFFECTS or on an INS 1 / INS 2 screen: the time between two taps becomes its
  TIME (OILCAN's TIME and BBD's DELAY dials turn to that delay time). Its LED blinks
  at that tempo while it can tap, and is lit where the screen gives it another
  function.
  - **Surface lock:** hold **HOME** to lock the surface and the touchscreen; the audio
    and the remotes go on. Hold other keys beside the display together with HOME (or
    right-click them just before) and they become the password: only HOME with the
    same keys unlocks. Ctrl+L is HOME alone. With SETUP > GENERAL > SHOW METER PAGE
    WHEN LOCKED, the METERS screen shows while locked. Restarting Sidecar unlocks.
  - **Screen only** (F10, Ctrl+Shift+F, the maximize key under the right-hand
  column or a double-click on an empty part of the status bar; Esc returns) shows just
  the display with its keys and knobs, as large as the window allows; **F11** makes the
  window full screen. Both work together and are remembered. On Windows the WING's top
  bar stays above the screen: it is the window's title bar.
  - On a window larger than about 2560 x 1400 (a 4K screen at 100 % scaling) the whole
  surface is drawn larger, as Windows' display scaling would, so it fills the window.
  - **The title bar (Windows):** Sidecar's window has no separate title bar. Each console's
  top bar (the console's name, UNIVERSAL MIXER) and the Universal Mixer's first header row
  take its place, with minimise, maximise and close at the right end. Drag an empty part
  of the bar to move the window (to a screen edge to snap it), double-click it to maximise,
  point at maximise for Windows' snap layouts, and size the window from its edges. The
  SQ-5, whose panel has no top bar, gets a slim one. Full screen (F11) has no bar. macOS
  and Linux keep their own title bars.
  - The **status bar**: the selected channel's tab in its colour (number box, icon,
    name; the number opens **CHANNEL SELECT**, the rest Channel Home; a red TALKBACK
    frame on the talkback channel and while talking), the status tiles (the SIP badge
    lights with SOLO MODE SIP, filled while it mutes; the sample rate and clock; the
    AES50 A B C and SC chips, grey here; the DSP load is on UTILITY), the screen's own
    keys (INIT / COPY / SETTINGS on the HOME tabs) and the clock.
  - The **parameter bar** under the screen: six controls that follow what the screen
    shows (drag, mouse wheel, double-click to reset), values coloured by type as on
    the console; touching one outlines the control it changes.
  - **HOME** for the selected strip: the toolbar (thumbnails at the WING's fixed rows,
    the fader bar with the TAP point, MAIN, SENDS; on Channel Home also the on keys
    and the wrench to drag the slots and the TAP point), the **OVERVIEW** (INPUT,
    FILTER, LEVEL, EQ and MAIN panels; INPUT has the source's +48V and GAIN; as on
    the console, hold the +48V key for 2 s to switch it: it fills up meanwhile, and a
    tap does nothing; MAIN follows the SOLO MODE: SOLO BUS in LIVE, the mains in a row
    with their PRE badges in STUDIO, and in SIP the **SOLO SAFE** locks on input and aux
    channels: closed, SIP never mutes the channel),
    **ICON/COLOR**, **NAME**, **TAGS** (DCAs, mute groups, the talk tags TALK ON / TALK
    SOLO for both talk keys, A or B), Sidecar's **CHAIN** and the **SAFE** key. CHAIN
    lists the strip's processing top to bottom as the engine runs it, a row per block
    with its model or setting and ON, PRE-FADER / FADER / POST as dividers, and the
    blocks and taps added in the Universal Mixer in gold (the WING's screens don't show
    them); the tab reads **CHAIN +n** while the strip has n of them, and the block
    column on the left has a gold **+n** notch under the block they follow. They are edited in the Universal Mixer. As on a factory-initialized
    WING the faders start at -oo (buses 9-16 at 0 dB), the EQs off, and channels and
    aux have **LINK CUSTOMIZATION TO SOURCE** on: the strip shows the name, colour and
    icon of the source it listens to, and ICON/COLOR and NAME edit the source (the link key on those tabs, or NONE /
    ALL for every channel, turns it off; the channel then shows its own). Touching the
    MAIN tile on the INPUT screen opens **SELECT MAIN INPUT**: the source groups, NONE,
    the source's M / ST / M/S pairing, and COPY CUSTOMIZATION between the channel and
    its source (<< and >>). The slot screens follow chapter 6 of the manual: INPUT (CHANNEL
    INPUT with MAIN / ALT and INPUT SELECT INDIVIDUAL / GLOBAL, TRIM & BALANCE pad,
    FILTER, DELAY), FILTER SETUP, GATE / COMP with the
    model's faceplate (the KEY FILTER and XOVER MODE `>` keys open GATE KEY FILTER /
    COMP XOVER with the filter's response, FREQ and, for a band pass, notch or PEAK, Q
    (the crossover's DEPTH too) in boxes and on the knobs; for PEAK the XOVER page draws
    the signal with the band taken down by DEPTH; KEY SOURCE opens SELECT CHANNEL;
    the model fields open the WING's picture lists), EQ, INS 1 / INS 2 (with
    automix), MAIN SENDS and BUS / MATRIX SENDS. On INS 1 / INS 2, FX PROCESSOR opens
    **SELECT FX PROCESSOR** (NONE and the 16 slots, who uses each and its device) and FX
    TYPE the device list (see EFFECTS). A new channel starts as a
    factory-set WING: GATE -40 dB, 1:3, RANGE 40 dB, 10 / 10 / 200 ms; COMP -10 dB,
    3:1, KNEE 3, 50 / 20 / 150 ms, RMS, AUTO ENV on (aux: the WING GATE at -36 dB);
    key filters 1k0 Hz Q 2.00; LC 100.2 Hz (24 dB/oct), HC 10k02 Hz; the EQ bands at
    80.2, 200, 601.4 Hz, 1k50, 3k99 and 12k00 at Q 1.00 (buses, mains and matrices
    from 60.1 Hz to 12k00). On MATRIX SENDS a channel's or aux's send has **PAN LINK** as on BUS SENDS
    (touch the pan ring: OFF, LINK or LINK REVERSED): linked (the default) its pan
    follows the channel's, LINK REVERSED mirrors it, OFF gives it its own PAN; buses and mains send their
    panned output. **INIT** and **COPY** open CHANNEL INIT / COPY (scope and destinations);
    a bus, main or matrix's feed grid (on HOME, or the INPUT screen's BUS FEED / FEED
    box) opens its **FEED CONFIGURATION** (WING 3.0.5): the CHANNEL, AUX and BUS
    sources (disabled sends greyed out), selected by touch and drag or with NONE /
    ALL / ALL CH / ALL AUX / ALL BUS, then SEND MODE, IGNORE CHANNEL MUTE, SEND
    PANNING, SEND LEVEL and SEND ENABLE, each with KEEP, changed on APPLY. Holding an
    EQ band key resets that band.
  - **EFFECTS:** the FX rack, slots 1-8 premium and 9-16 standard. Each slot shows its
    device and its main control (DECAY, TIME ...), and while a strip inserts it, the
    strip (PRE/POST) and ON; a device inserted nowhere is shown dimmed. Tapping a slot opens the
    device on its **faceplate**, drawn like the hardware it recreates (a LARC remote
    for the vintage reverbs, a black 1176-style limiter with its VU meter...). The
    meters on a page show the device's live signal: gain reduction, the C5-COMBINATOR's
    bands moving over the input's spectrum, the de-esser's band LEDs, the enhancer's,
    psycho bass's and tape machine's VUs, the velvet imager's meters, correlation and
    scope, the speaker manager's live DYN EQ curve, each channel-strip section's own
    reduction, the EXTERNAL EFFECT's SEND and RETURN; levels move like every other
    meter (see *How the meters move*). The PRECISION LIMITER's 1 ms look-ahead is
    compensated (delay compensation and FX MIX). On the reverbs, delays, modulation
    and pitch devices: VINTAGE ROOM's INPUTS / OUTPUTS, DIMENSION CRS's OUTPUT, TAPE
    DELAY's record-level VUs (0 VU = -18 dBFS), VINTAGE PLATE's VU, STEREO DELAY's
    tube, DUAL PITCH's output LEDs, TREMOLO/PANNER's L-C-R needle, the envelope of
    PHASER and TREMOLO/PANNER filling their envelope graph, and PITCH FIX's LED over
    the note it hears. The
    device list shows a tile per device: NONE and EXTERNAL (a plugin or an outboard
    insert, see *Outboard inserts*) first, then the
    tabs **FX1-8** (the premium devices, slots 1-8 only), **STD** and **CH** (the EQs and
    channel strips), in the console's order. The GATE, EQ and
    DYNAMICS screens show their model's faceplate too.
  - **METERS:** meters of the channels in groups of eight, AUX, BUS 1-8 / 9-16, DCA,
    MAIN and MATRIX, with number keys in the strips' colours (select) and M keys (mute).
    **SETTINGS** in the status bar sets PRE or POST for CHANNELS (and aux), BUSES, MAINS,
    MATRICES and DCAS, as on the console: PRE for channels and DCAs, POST for the others
    at first; PRE is after TRIM, before the EQ (as the surface's PRE). The surface's
    meters have their own (SETUP > SURFACE > METERING), as on the console. The
    segments are green below -18 dB, amber above and red at CLIP. A group's header opens
    its section's FADERS screen. Bigger consoles page.
  - **How the meters move:** every level meter (the screens, the fader strips' and the
    channel strip's LEDs, the main meter, ROUTING's tiles, the remote meter stream)
    reads the sample peak and moves the same way, as a real WING's: a peak shows in
    full at once (even a single click), the level then falls 60 dB a second (a steady
    -6 dB signal pulled out leaves the strip LEDs dark in 0.9 s), with no peak hold:
    after a drum hit the meters fall straight away and the surface's CLIP goes out at
    once. Only the METERS screen draws a peak-hold dash (red when it holds a CLIP) that
    stays 1 s before falling at the same rate. A meter's top segment (CLIP, red) lights
    from -0.1 dBFS (0 dBFS on the screens). The channel strip's LEVEL meter is after
    TRIM. The main meter and the LEDs are green below -18 dB and orange from -18 dB (no
    yellow). Gain reduction meters show the processor's own gain.
  - **ROUTING** (status-bar keys CHANNELS / SOURCES / OUTPUTS), laid out as the
    console's: pick a channel, then its source. **MAIN / ALT** (CHANNEL INPUT) are the
    channel's own input switch, as on HOME > INPUT: they light the input the channel
    listens to, which is the one you patch, and switch it when pressed (the ALT input,
    WING INPUT SELECT, can be a recorder playback channel; a GLOBAL channel the global
    switch holds keeps it, and the key only picks which input you patch). A channel
    takes its source's mode: mono on a mono source, stereo on a pair. **+1 AUTO** moves on to the next channel; the
    lock (red when locked, green when open) protects the patch; as on the console it
    is locked on a new console and after INITIALIZE CONSOLE. Unlocked, **NONE**
    (clears the patch) and **M** / **ST** / **M/S** (the pairing of the channel's
    source: mono, stereo or mid-side with its neighbour; the channels on it follow)
    appear; locked hides them, as on the console. Ports are named as on the WING:
    LCL 1 ..., B 1 ..., C 1 ... (on the source tiles, HOME, SELECT MAIN INPUT, the
    ALT list and the scribble strips' source tag); a name you give a source stays
    its name. The **SOURCE GROUP** selector opens the console's group menu. Sidecar's
    ports sit in the groups they stand in for, through your audio interface's own page
    (below): straight through, **LOCAL IN** is your audio interface's
    inputs 1-48 (LCL 1 ..., 24 tiles as on the console, more for bigger interfaces;
    tiles past the interface's inputs read n/a but can be patched), inputs 49-96 and
    97-144 are **AES50 B** / **C** (as the WING remote protocol numbers them),
    **WLIVE PLAY** the multitrack recorder's 64 playback channels (PLAY 1 ...),
    **USB PLAYER** the USB player and **OSCILLATOR** OSC 1 / 2. **BUS**, **MAIN** and
    **MATRIX** hold the strips as sources (manual 2.6), two tiles each (BUS 1L, BUS 1R
    ...) in the strip's colour with its name and icon: a touch patches the strip to the
    channel in stereo. The channel hears it one audio block later (the WING: 38
    samples); a channel sending to the bus it listens to is a feedback loop, as on the
    console. **USER SIGNAL** holds USR 1-56 (below). The other groups (AUX IN,
    AES/EBU, AES50 A, ST CONNECT, USB AUDIO, DANTE) can be selected and show n/a
    tiles, like a console without that card.
    The fourth key at the bottom, named after your interface's driver (**ASIO**, **CORE
    AUDIO**, **ALSA**, **JACK**, **WASAPI**), opens Sidecar's page for the interface
    itself, a device of its own beside the console's port groups, like a stagebox: a
    row per interface input with the console input port it feeds (LOCAL IN, AES50 B or
    C; NONE), a row per interface output with the console output port it plays, each
    with the driver's own name for the channel; tap the port to change it. Straight
    through by default (input n is LCL n, output n plays LOCAL OUT n); **STRAIGHT** puts
    it back. The patch belongs to the computer, not the show: Sidecar keeps it per
    driver and device and brings it back when you choose that interface again, so a
    show moves between computers with its LOCAL IN patching intact.
    SOURCES sets each input's source (drag over the tiles to select several: every
    change then goes to all of them, each GAIN in its group's range; the first one's
    settings show, and a touch selects one again):
    name (RENAME), colour and icon, GAIN (digital here, in the WING's range for the
    group: LOCAL IN -2.5 to +45 dB in 2.5 dB steps, AES50 B / C -3 to +45.5 dB in
    0.5 dB steps; WLIVE PLAY and the USB player have none, as on the WING), +48V
    (stored; hold the key 2 s), POL, MUTE
    and MONO / STEREO / MID-SIDE pairs (a channel patched to a pair becomes stereo),
    its mute groups (TAGS), with its meter and the channels using it (as tiles under
    the tabs); channels get the source's processing first. REMOTE (stage-box preamps) and RCV
    CUST are shown but have nothing to control here. With SOURCE SOLO on, **SRC
    SOLO** solos the selected source
    through CH39 or AUX7 (the solo follows the selection; CLR SOLO ends it). The
    **OSCILLATOR** source group holds the WING's signal generator, OSC 1 and OSC 2:
    patch them to channels like any input. Selecting one on SOURCES shows SINE /
    PINK / WHITE (in the REMOTE column), FREQ (the sine's frequency, 20 Hz to 20 kHz:
    click for the usual test frequencies, or use the wheel or the FREQ knob) and LEVEL
    (-40 to -6 dBFS, the sine's peak; the noises have the same RMS) in place of +48V,
    POL and GAIN; MUTE switches it off. STEREO pairs OSC 1 and 2 on OSC 1's settings
    (the sine in phase on both sides, the noises uncorrelated), MID/SIDE decodes them
    as for other sources. The settings are saved with the show. The **USER SIGNAL**
    group (manual 2.6): USR 1-24 are **user signals**, USR 25-56 **user patches**.
    Selecting one on SOURCES shows SOURCE in place of +48V (click: the group, then
    the strip or port), POL and MUTE (no gain, as on the WING); a user signal also has
    L+R / L / R (which side of a stereo strip; L+R mixes both at half; a mono channel
    is the same either way) in the REMOTE column and TAP **PRE** (the strip's tap
    point) / **POST** (after its processing: an input channel before its pan, a bus,
    main or matrix its output) in place of RCV CUST. A user signal copies CH 1-40, AUX,
    BUS, MAIN or MTX; channels patched to it hear it a block late, outputs at once. A
    user patch copies a LOCAL IN, AES50, WLIVE PLAY or USB PLAYER port, in the same
    block: two adjacent USR sources set to STEREO or MID/SIDE make a pair from any two
    ports, each with its own gain on its port and its own polarity. OUTPUTS works
    output-first: pick an output (OUTPUT GROUP **LOCAL OUT** is the interface's
    outputs; **RECORDER** taps a signal for the USB recorder), then the signal feeding
    it from the source group: **BUS**, **MAIN**, **MATRIX** (each L / R), **MONITOR**
    (PHONES 1L / 1R, SPEAKERS 2L / 2R), **FX SEND** (FX 1L ... FX 16R: the FX
    slots' outboard insert sends), **CH DIRECT** and **BUS DIRECT** (Sidecar's own
    direct outs, below), **USER SIGNAL** (USR 1-56) or any input group
    (LOCAL IN, AES50 B / C, OSCILLATOR, WLIVE PLAY, USB PLAYER: the source after its
    gain, mute and polarity, straight to the output, as the manual's "route any
    Source to any digital or analog output"). An output has one signal: patching one
    replaces what fed it. **Direct outs** (CH DIRECT: the input channels, then the
    aux; BUS DIRECT: the buses; each L / R, a mono channel one tile) feed an output, or
    a RECORDER port, straight from a channel's or bus's signal, tapped where the
    **PRE FADER** / **POST FADER** keys (in place of the meter scale) say: PRE FADER
    after INS 1 where PFL listens, so the fader and mute don't touch it; POST FADER
    after the fader, mute, INS 2 and the post-fader delay, before pan. The keys set the
    tap of the next tiles you touch, and switch the selected output's tap at once if a
    direct out feeds it; selecting such an output shows its tap. Its tile reads "CH 3
    PRE" or "BUS 2L POST". A strip's outputs stay as they are, and one strip can feed
    any number of direct outs. Direct outs are saved with the show and recalled with
    ROUTING; like solo they aren't delay compensated. The WING has no such group (it
    makes direct outs with user signals): the WING remote shows these outputs as OFF.
    Direct outs of channels from older shows still play and show
    on their outputs (user signals now make them). Defaults: every interface input on its channel (the
    console patches its eight local inputs to channels 1-8) and MAIN 1 on LOCAL OUT
    1-2 (the console uses LOCAL OUT 7-8 and feeds buses 1-6 to 1-6).
  - **SETUP:** GENERAL (lighting, clock, console info, OPERATION, OPTIONS),
    AUDIO (clock rate, INPUT SELECT: the global MAIN / ALT switch, and the channel grid,
    which opens the INPUT SELECT window: MAIN/ALT INPUT switches a channel, GLOBAL
    INPUT SELECT ENABLE puts it under the global switch, as HOME's INDIVIDUAL / GLOBAL;
    preferences such as MAIN LINK, DCA MUTEGROUPS, MUTEGROUP/SIP OVERRIDE, GLOBAL INPUT
    SELECT OVERRIDE (on: a GLOBAL channel's own MAIN / ALT still works; off: only the
    global switch moves it), SOURCE SOLO (CH39 / AUX7) and the TALKBACK channel, SOLO SYSTEM with SOLO MODE LIVE / STUDIO /
    SIP, PFL/AFL per strip type and the solo / select preferences (BUS SoF/SPILL ACTIVATES SOLO: Sends on Fader or a spill of a bus or main solos it),
    AUTOMIX), SURFACE (meter taps, SEL DBL CLICK, SOF and scribble options, CH
    AUTOSELECT, FADER SPEED, paging, user layer link, alternative SOF; the **SECTIONS**
    key in the FADERS header opens Sidecar's FADER SECTIONS: section widths, SHIFT STEP
    and FADER VALUES), REMOTE (MIDI REMOTE CONTROL with the DIN and USB MIDI ports under
    it, HA REMOTE, NETWORK, REMOTE LOCK (OSC or TCP on: that protocol's clients can still read and meter, but their changes are refused) and Sidecar's WING REMOTE and WEB REMOTE) and DAW (DAW CONTROL,
    DAW PORTS; see *MIDI and DAW remote control*) and Sidecar's own **SIDECAR** (gold): everything
    a WING doesn't have, behind three keys. **SETTINGS**: the console's size (CHANNELS,
    BUSES, FX SLOTS), the surface's finish SILVER / BLACK, the CONSOLE MODEL FULL /
    COMPACT, the INTERFACE (WING / UNIVERSAL), the audio device (DEVICE, IN/OUT) and the
    OUTPUTS' protection (OUTPUT PROTECTION, CEILING). **PLUGINS**: scanning, PLUGIN
    OVERVIEW, delay compensation, RUN PLUGINS IN SANDBOX (see *Stability*). **LOG**:
    system health and the event log (the UTILITY key opens it). The web and WING remotes
    stay on REMOTE with the console's other remotes. With INITIALIZE CONSOLE and SHUTDOWN. **INITIALIZE CONSOLE** opens a page
    like the LIBRARY's scope window: pick strips, the CONTENTS to reset, DCAs, mute
    groups, FX slots and SOURCE groups (LCL: the audio interface's inputs, CRD: the
    playback channels, PLAY: the USB player, OSC), then INIT. With everything picked it
    resets the whole console to a fresh 40-channel one, as before. The status bar has MONITORS (the
    toolbar with the talk keys, PHONES / SPEAKERS / PH+SPK, DIM, MUTE, MONO, LR SWAP;
    TALK A / B: switch mode, AUTO DIM, USE SEND LEVELS and the bus, matrix and main
    destinations, the talk side dim with TALKBACK DISABLED while no talkback channel is
    set (touch it to pick one); PHONES and SPEAKERS, each its own: SOURCE (OFF: only
    the solo bus and DIRECT IN; MAIN, MATRIX, BUS or AUX), SRC LEVEL,
    SRC MIX, DIM, PFL DIM, BAND SOLO, DIRECT IN (any channel, bus, main or matrix, at
    its own level), the EQ (MONITORS EQ: 8 bands, PAN, WIDTH, and an RTA of the path,
    PRE or POST its EQ as EQ/RTA SETTINGS' RTA SOURCE says), the DIST slider (0.1-100 m,
    linear) with INVERT and DELAY, LIMITER with its gain reduction beside the meter, and
    the level; laid out as on a WING with firmware 3.1) and
    CC EDIT (also SETUP pressed twice): the custom control layers, a function list and
    the target lists, COLOR (NONE turns the control's light off and keeps its colour,
    as COLOR > LIGHT), CLR ALL and NAME, saved with the show. The function lists
    follow WING Edit's order. Keys also have
    **CH INSERT PRE / POST ON/OFF** (a strip's INS 1 / INS 2), **FX PAR** (an FX
    slot's parameter or MIX: a press toggles a switch or steps a list; held, the
    encoder above it sets it; on a delay's TIME the key taps the tempo and flashes as
    SETUP > GENERAL > TAP TEMPO FLASH says: OFF, 8X for eight beats after the time
    changes, or ON), **OVERVIEW PAGE** (the OVERVIEW screen of a section on a layer
    key or bank) and the whole OTHER list: TALKBACK A / B (as the TALK keys), GLOBAL
    MAIN/ALT (the global input switch: the GLOBAL channels), DAW LAYER, MONITOR PHONES / SPEAKERS / PH+SPK
    (the monitoring path), MONITOR DIM / MONO / SWAP / MUTE, FADER -oo / -10 dB /
    0 dB, AUTOMIX X / Y, CHANNEL PREV / NEXT, CH / BUS / MAIN / MTX SOLO TAP (PFL /
    AFL, lit for AFL), CH / BUS / MAIN / MTX / DCA METER TAP (PRE / POST, lit for
    POST), and Sidecar's CC BANK UP / DOWN and SOF OFF. **FADER START** lights while
    its strip's fader is up (the console's fader start contact), **DAW V-POTS** on a
    key pushes a V-pot while held or turns it (or the jog wheel) a step per press,
    FADER SPILL has an **AREA** (the section it spills to), GLOBAL PAGE has SOURCE SETUP,
    OUTPUT ROUTING and USB PLAY/REC, USB PLAY/REC has TOGGLE PLAY/STOP and PLAY/PAUSE.
    Encoders: MONITORING sets the PHONES, SPEAKERS or TALKBACK level (or Sidecar's DIM
    AMOUNT), OTHER the LAMP, GLOW or PATCH brightness of SETUP > GENERAL. A control
    without a name shows its function as the console names it ("1 MUTE", "B1 SOF",
    "1 FDR", "SEND B1", "FX3 TIME", "TALK A", "SCN GO", "CC 1:7").
  - **LIBRARY:** a file browser with the locations INT (`Documents/Sidecar/Library`),
    USB (a folder of your choice) and SHOW (the show's scenes and snippets: tags, SKIP,
    LINK, REMOVE, RENAME, UP / DOWN), with FOLDER, RENAME, DELETE and sorting. Tabs:
    SHOW (open and save shows, also from the list; **SEND MIDI**: MIDI data the
    selected scene sends each time it is recalled, see *MIDI and DAW remote control*),
    SNAP (SAVE, UPDATE, PARTIAL UPDATE,
    LOAD, PARTIAL LOAD with NO GLOB, RESTORE, EDIT SCOPE, IMPORT / EXPORT scene files),
    SNIP (REC / STOP with the counter of changed parameters, SAVE, UPDATE, PARTIAL LOAD,
    REC FOCUS, ADD / REMOVE ITEMS, CLEAR ALL, IMPORT / EXPORT snippet files), CLIP (the
    clip player, see [Scene and snippet files, clips](#scene-and-snippet-files-clips)),
    FX and CHAN presets, GO PREV / GO NEXT /
    PREV / NEXT / GO, the SCOPE window (strips, DCAs, mute groups, FX slots, the console
    settings and contents) and the GLOBAL safes in the status bar.
  - **VIEW screens** (a fader section's VIEW key), laid out as on a WING with firmware
    3.1: the layer column on the right picks the section's layer (DCA, MAIN, AUX,
    BUSES, USER1, USER2) and the section (LEFT / CENTER / RIGHT); the bank keys left of
    it (1-8 ... 33-40, AUX, BUS 1-8, BUS 9-16, MAIN, MTX, DCA 1-8, DCA 9-16) show one
    bank of eight instead of the layer, the arrows under them page. OVERVIEW (every
    strip's blocks, EXCL SOLO in the status bar on a page with channels; a DCA shows its
    members, and touching it opens its assign screen: the DCA's tile in the title, the
    eight DCAs as tabs, the channels, aux, buses, mains and matrices as tiles, members
    framed gold, UNASSIGN and CLOSE; touching the DCA's tile in the title opens the
    DCA's panel: LIGHT and the 18 colours in a row, the icon gallery, SOLO BUS (phones
    and/or speakers: where the members' solo goes in SOLO MODE LIVE), the name field
    and the keyboard, every change applying at once; the "DCA" at a DCA column's foot
    is yellow while the DCA is soloed), FADERS (a DCA's name opens nothing, as on the console; its
    label at the foot is yellow while it's soloed; send faders of a layer, and Sends on
    Fader, show and set the send level, MUTE switching the send; AUTO RIDER in the COMP
    slot shows its square, lit while it rides), SENDS (sends on faders to one bus, main
    or matrix; with SETUP > AUDIO > SEND PAGE ACTIVATES SOLO the destination chosen is
    soloed), CONFIG (edit any layer key; see *Editing user layers*
    below; a **MIDI CC** fader sends its CC, 0-127, out of EXTERNAL MIDI CONTROL and
    follows the CC coming in; with SENDS or BUS -> BUS, **SOURCE CUSTOMIZATION** /
    **BUS CUSTOMIZATION** choose whether the send faders assigned show their source's
    or their destination's name, colour and icon, and the **S** item (a white S box,
    the selected channel's name over it) is the selected channel's send to the
    destination: on the surface it follows the selection) and MUTE GROUPS (the eight groups'
    members, a column red while its group is engaged, the group keys on the right; a
    column's header (MGRP.n over its number) opens the MUTE GROUP n window, a name
    field and the keyboard, the name changing as it's typed; touching the rest of a
    column opens the group's assign screen like a DCA's, with a SOURCE tab for the
    sources it mutes: one source group at a time as ROUTING's tiles, eight to a row,
    the groups (LOCAL IN ... USER SIGNAL) as tiles on the right).
  - **UTILITY:** system health and the event log (also on SETUP > SIDECAR > LOG).
  - **RECORDER** (the status bar's **LIVE** card icon, red while recording): laid out
    like the WING-LIVE screens. See *Multitrack recording* below.
- **Editing user layers** (VIEW > CONFIG): as on the WING, a layer's slots are
  fixed, a slot can be blank, and the same channel can sit in more than one slot. A
  blank slot is an inactive strip on the surface: a dark scribble strip, light bar
  off, the fader doing nothing and SELECT / SOLO / MUTE unlit; on CONFIG it shows its
  number over EMPTY. Two slots holding the same channel are two faders on that
  channel: move one and the other follows. The page's slots sit at the bottom in
  groups of four (as many as the section has faders); the arrows page, one page past
  the end to add more.
  - **Assign:** pick items in the grid (CHANNELS, BUS/MAIN, DCA, SENDS, BUS -> BUS,
    FX, MIDI CC) and drag them onto a slot, or tap the slot: the item goes into
    exactly that slot, replacing what was there (several items fill that slot and
    the next ones). Nothing shifts, so you can leave gaps. An item that is already in
    the layer is added again; its other slot keeps it.
  - **Insert:** drop (or tap) near the boundary between two slots, where a gold bar
    with arrow heads appears: the items go in there and the slots after it move one
    place to the right. A blank slot at the end of the layer makes room; if the
    layer's last slot (1024) is in use the bar turns red and the drop is refused
    (LAYER FULL), so nothing is pushed off the end.
  - **Move:** drag a filled slot onto another slot. Onto a blank slot it moves there;
    onto a filled one the two swap. Dropped between two slots it is inserted there and
    its old slot turns blank.
  - **Slot menu:** right-click a slot (long-press on a touch screen). CLEAR SLOT
    blanks it; INSERT EMPTY SLOT puts a blank slot before it, moving it and the slots
    after it one place to the right. Dragging a slot off the slots blanks it too, and
    CLEAR in the top panel blanks the whole layer.
  - NEW copies the layer shown into a new user layer, blanks included; DELETE
    removes a user layer (RESTORE gives an edited layer key its own faders back).
    The layer keys other than USER 1 / USER 2 can be edited the same way. Blank
    slots and duplicates are saved with the show; older shows load unchanged.
- **Channel strip section** (top left): the CHANNEL STRIP DETAILS LED panel (sources,
  filters, LEVEL and GR meters, bus sends, groups) around a small screen; CHANNEL
  PROCESSING with an encoder over each of INPUT, FILTER, GATE, COMP, INSERT and MAIN
  (press: show it on the screen, again: next parameter; hold: on/off); CHANNEL
  EQUALIZER with SHIFT, four band encoders, BLEND/MIX, EQ and GAIN / WIDTH / FREQ;
  VIEW opens the shown slot on HOME. Pointing at an encoder shows its slot on the small
  screen; grabbing or turning one also opens it on the display while SETUP > SURFACE >
  CH STRIP TOUCH SELECT is on (the default), as touching one does on the WING. With
  the WING EQ the encoders are bands 1-4 and
  SHIFT gives the shelves (bus EQs: bands 5-8 and the shelves); GAIN / WIDTH / FREQ
  choose what they set. With an analog EQ model the encoders set the model's
  parameters in the order of its screen, four at a time: each SHIFT press moves on to
  the next four (1-4, 5-8, 9-12, 13-16, then back to 1-4; SHIFT lights past the first
  four), the caption under SHIFT shows which four, and the names under the encoders
  show the parameter on each.
- **USB / monitoring panel** (top right): VIEW (the MONITORS screen; held: the USB
  recorder / player), TALK LEVEL,
  PHONES LEVEL, MONITOR LEVEL, **TALK A / TALK B** (AUTO: held talks while held, a
  short press latches; PUSH; LATCH), **DIM** (hold: mute the monitor) and **MONO**
  (hold: swap left and right) on the selected monitoring path; held functions blink,
  a press ends them. DCAs named MON A, MON B or MON LVL set the phones, speakers or
  both levels.
- **4-Channel section** (under the monitoring panel): GAIN, GATE, COMP, FILTER, F1-F3
  and PAN keys give the four strips of the right fader section an encoder and a key
  each (trim and the source's +48V, switched by holding the key 2 s; gate / comp
  threshold and on; low / high cut; bus sends; pan / width and MAIN 1), with their
  scribble strips on a four-way LCD. With SETUP > SURFACE > USE F1-F3 AS CUSTOM
  CONTROLS, F1-F3 mirror the custom control layers 1-3, as on the console: F1 gives
  the four encoders and the four upper keys of layer 1, F2 of layer 2, F3 of layer 3
  (CC EDIT assigns them; the LCD reads CC1-CC3). Shows saved by earlier versions,
  which kept F1-F3 on layers of their own, move those assignments to layers 1-3
  where those controls are free.
- **Custom controls** (between the center and right sections): the upper part's 16
  layers of four encoders and eight keys (assigned on CC EDIT; UP / DOWN; names and
  colours on the LCD), the lower layers **USER** (eight assignable keys), **2-TRACK
  TRANSP** (the USB recorder / player: previous / next clip, NEW FILE, REPEAT, PAUSE,
  STOP, PLAY, REC; VIEW opens its screen), **MULTI
  TRANSP** (the recorder's transport: previous / next marker, MARK, LOOP over START,
  STOP, PLAY, REC; VIEW opens the recorder screen), **MUTE GROUPS** (the eight mute
  groups) and **SHOW CNTRL** (scene back, GO, SCENES; the wheel picks the scene GO
  recalls); the **DAW** key switches DAW remote control on and off (held, or with DAW
  control off: the multitrack editor). With USE CRSR/WHEEL the arrows and the wheel
  edit the display. Holding a key with a parameter (FX PAR) gives it to the encoder
  above the key until it is let go (WING manual 4.8).

## The Universal Mixer (preview)

Sidecar is growing into an emulator of several consoles, built on a mixer core
without any one console's limits (docs/UNIVERSAL_MIXER.md). The Universal Mixer is
that core's own interface: a touch-friendly mixer for a console of any size, dark,
with large keys. It is a preview, and the WING surface stays the default.

To open it, choose **UNIVERSAL** in SETUP > SIDECAR > INTERFACE on the WING
surface. The **WING SURFACE** key at its top right goes back, and its SETUP >
PREFERENCES > INTERFACE switches too. The window changes at once, and the console,
the show, plugins, the recorder and the remotes carry on as they were. A show of a
console that isn't a WING opens in the Universal Mixer.

![The Universal Mixer's MIXER view: a band on a 32-channel console, each strip with its pan, MUTE, SOLO, overview and fader](images/universal-mixer.png)

### The top bar and the views

A key looks like what it does. A **tab** (the views, the strip filters) has a line
under it while it is shown. A **switch** (JUMP, CHANNEL, MUTE, DIM) has a light and
fills with its colour while on. A **menu key** is a field with a chevron (▾) and its
current choice at the left: a tap opens its list (the show, MENU, the bank, SOF, FADERS,
ADD). Any other key does one thing when pressed (CLEAR SOLO, COPY). The menus match the
keys: a tick before the choice that is on, a shortcut at the right, a heading over a
group, and rows tall enough for a finger.

The top bar shows the console's counts and, on its right, the show's name as a menu
key (UNTITLED SHOW until it is saved): **New show**, **Open...**, **Save** and **Save
as...**, as on the WING's LIBRARY. Beside it are **CONNECT** (only on a console Sidecar
can control a real one of: the X32 for now), the way back to the console's surface and
**MENU**. The view keys show one view at a time:
**MIXER**, **ROUTING**, **FX RACK**, **MONITORING**, **SCENES**, **LIBRARY**,
**RECORDER**, **CONTROLS** and **SETUP**. A window too narrow for them (a tablet held
upright) has one **VIEW** key instead, named after the view shown, with the views in
its list. The inspector of the selected strip opens beside any of them.

The second row has three groups, with a line between each. At the left, the MIXER's
strip keys (in another view, the console's counts). In the middle, the current scene
between two arrows: the left one recalls the previous scene, the right one the next.
At the right, **CLEAR SOLO** (lit while anything is soloed) and, on a wide window,
**DIM**, **TALK A** and **TALK B**. **MENU > Second header row** puts the row away for
taller strips, and brings it back. The top bar also shows the DSP load and the time.

**MENU** holds what has no key: undo and redo, the theme, the strip width, the windows,
the second header row, resetting the strips' sections, the keyboard shortcuts and
**Lock the console** (**Ctrl+L**): nothing on the console moves, and no key does anything,
until you hold **UNLOCK** for two seconds. The meters keep running under it, and the
windows on other screens lock with it. An action whose key isn't on
screen (on a narrow window, with the second row put away, or JUMP outside the MIXER)
is in MENU until its key is back, so each one is in one place at a time.

### Windows on other screens

Any view but **MIXER**, and the inspector (the **CHANNEL STRIP**), can have a window
of its own, to put on another screen: right-click or hold its view key and choose
**In a window of its own**, use **MENU > Windows**, or press **Shift** with its
function key (**Shift+F2** to **Shift+F9**). The first time, the window fills most of
another screen if there is one. Its view key then shows a thin line, and a tap on it
brings the window forward; the main window keeps the **MIXER** (with the inspector in
its own window, the strips take its place). **F11** in a section's window makes it
full screen on its screen. Closing the window, or **MENU > Windows > Every window back
into this one**, puts the view back. Sidecar remembers which windows are open and
where, so they come back after a restart (a window whose screen is gone comes back on
one that is there).

Every control works the same way. A drag moves it by how far your finger or the mouse
travels, so touching a fader never makes it jump; Shift makes the move finer. A
double tap sets its default (0 dB for a fader, centre for a pan), and the mouse
wheel steps it.

A part that comes from one console's emulation carries that console's name as a tag:
**WING** marks the strip's own blocks (its WING template), the model lists (EQ,
dynamics, filter tools, FX devices), the routing groups, the send modes, the monitor
sources, the solo modes, the recorder pages and the fader law. The Universal Mixer's
own parts (extra blocks, user taps, the patch matrix, FX slots) have no tag. Other
consoles' parts will carry their names.

### MIXER

A column for every strip of the console, channels first and matrices last, then the
DCAs and the mute groups, scrolled sideways (drag with a finger, or use the scroll
bar). **ALL** shows everything; **CHANNELS**, **AUX**, **BUSES**, **MAINS** and
**MATRICES** one kind; **DCAS** the DCAs and the mute groups. A strip's column has:

- the strip's colour, its label and its name: a tap selects the strip and opens the
  inspector; **SAFE** beside the label when the strip is recall safe (SCENES > SAFES: a
  scene leaves it as it is);
- its pan (drag sideways);
- **MUTE**, lit for the strip's own mute and outlined while a mute group, a DCA or SIP
  mutes it, and **SOLO**;
- its overview: **IN** (its level after trim), **GATE** and **DYN** (their gain
  reduction, the name lit while the block is on), its **EQ** curve as the engine runs
  it, and **OUT** (its output level);
- its fader with the output meter beside it, both on the fader's scale (the meter's
  colour turns at -18 dB, -6 dB and 0 dBFS), and the fader's value under them.

**FADERS** chooses what the columns show under their processing: **Faders**, **Knobs**
(more strips fit) or **No faders**, where the overview takes the whole column to watch
the processing. The key is named after the choice. Its **METERS** choose where the strips'
meters read: the **Input (before the trim)**, **After the trim**, **Before the fader** or
**After the fader** (the default), as a console's meter point; Sidecar remembers it.

The first main stays in view at the right of the columns whatever is scrolled. A tap
on a strip's overview opens what you tapped in the inspector: **IN**, **GATE**, **DYN**
or the **EQ** curve its block's editor, **OUT** its sends.

**SOF** (sends on fader) puts a bus, main or matrix on the faders: choose it from the
key's list, and each column's fader moves that strip's send to it, in the destination's
colour, with a key over the overview for the send's ON. **Off** in the list goes back.
The main keeps its own fader.

A **DCA**'s column has its colour, number and name (a tap offers **Spill members**, to
show only that DCA's strips until a filter key goes back, renaming and its colour),
**MUTE**, **SOLO** and its fader; a DCA has no meter, as on a console. The
strips a DCA controls are chosen on their STRIP page in the inspector.

A strip's menu (right-click or long-press its name tab) has **Rename...**, **Colour** and
**Recall safe** (the name tab then says SAFE), the user layers it can be added to, and the
gang's items below.

A **gang** moves several strips together. Hold **Ctrl** or **Shift** and tap a strip's name
tab: it joins the selected strip in a gang (another tap with Ctrl or Shift takes it out).
The strip's menu (right-click or long-press its name tab) has the same, **Gang with...**,
**Take out of the gang** and **End the gang**. The ganged strips' name tabs are ringed and
marked GANG. Moving one of their faders moves the others by as much travel (one at the
bottom stays there), and their **MUTE** and **SOLO** go on and off together. **PASTE** on a
ganged strip's STRIP page goes onto every strip of the gang (copy one channel, gang the
others, paste its EQ onto them all). The gang lasts until **Esc** or **End the gang**; selecting
another strip keeps it.

**MUTE GROUPS**, beside the DCAs, has a key per group, named if the group has a name of
its own: a tap engages the group (it mutes its members) or releases it; **ALL OFF**
releases them all. The members are chosen on their STRIP page.

![The DCAS view: six DCAs with their faders, one muted and soloed, and the mute groups' keys](images/universal-dcas.png)

Across the top, the **channel panel** shows the selected strip whole: **INPUT** (trim,
balance, invert, delay), **FILTER**, **GATE**, **EQ** and **DYNAMICS** with their curves,
its **CHAIN** in order (the blocks and taps you added in the accent colour) and its
**SENDS**, a line each (ON, level, where it takes the signal). A tap on a section's title
or a CHAIN row opens that block in the inspector. With the inspector open or on a smaller
window CHAIN and SENDS give their room to the curves, since the inspector has both.
**CHANNEL** hides or shows the panel; hidden, the columns take its room. Both keys are
remembered.

The selected strip shows in one place at a time. While the panel is on (and the window
tall enough for it), the MIXER shows the strip there and the inspector stays closed
until you ask for it: a card's **EDIT**, a CHAIN row, a strip's overview, or a tap on
the panel's strip name (its **STRIP** page: name, colour, DCAs and mute groups). With
CHANNEL off, on a short window, or in any other view, the inspector is where the
selected strip shows.

The curves have handles, here and in the inspector: an EQ's bands (drag one for its
frequency and gain, turn the wheel over it for its Q, double tap it for its default), a
filter's cuts while they are on (drag sideways), and on a gate's or compressor's curve
its threshold (drag along the curve) and its ratio, or a gate's range (drag up for
less, down for more). The gain reduction shows at the curve's right.

![The MIXER view with FADERS off: each column is its overview, input level, gate and compression, EQ curve and output](images/universal-overview.png)

### The inspector

Selecting a strip opens the inspector beside the view, except in the MIXER while its
CHANNEL panel shows the strip; **CLOSE** hides it until you select a strip again.

**CHAIN** lists the strip's processing in order: its own blocks (INPUT, FILTER, the
GATE, EQ, DYNAMICS and INSERT 1 of its process order, each marked with its place in
the order, INSERT 2, DELAY), the fader between **PRE-FADER** and **POST**, and any
extra blocks and user taps. A green light means the block is on.

- **ADD** puts a filter, EQ, dynamics, insert or delay block, or a user tap, after the
  selected row (before PRE-FADER with nothing selected).
- Drag an extra block or a user tap by its grip to move it; **REMOVE** takes it away.
  The strip's own blocks stay where its process order puts them.

Under the list, the selected block's editor: its keys, its **MODEL** (EQ, dynamics,
the filter's tool; a tap shows the models' front panels to choose from), its curve with
its handles, a dynamics block's curve and gain reduction and every parameter of its
model. The strip's own blocks and extra blocks have the same editors. A delay
keeps its time when you change its unit.

A strip's own **GATE**, **EQ** and **DYNAMICS** have **PRESETS** at the right of the editor's
title: **Save this EQ as a preset...** keeps the block alone (a channel preset holding only
that section) in the Library folder, and the list under it loads one onto the block. It lists
the presets that hold this block: the block presets and whole channel presets, of which only
this block loads. A channel's presets load onto channels and aux, a bus's onto buses, mains and
matrices.

On a Universal console the MODEL and DEVICE lists hold every emulated console's
models: the WING's, then the X32's, the ProMix 01's and the 02R's, named with their
console (**X32 Gate**, **PROMIX 01 Compressor**, **02R 4-Band PEQ**, **02R
Chorus->Reverb**). Any of them goes on any strip: an X32 compressor on one channel and
a WING one on the next, the 02R's compander on a bus, the ProMix 01's EQ on a matrix.
The X32's send effects take FX 1-8, as the WING's premium ones. A console of another profile
(WING, X32...) offers only its own models.

![The inspector on the lead vocal: its chain with an EQ block after DYNAMICS, and the EQ block's editor](images/universal-inspector.png)

**SENDS** lists every bus, main and matrix the strip can send to (buses take channels,
aux and other buses; mains the same; matrices everything but matrices), each with
**ON**, its level and **FROM**: where the send takes the signal. That is PRE or POST
(a bus send's GRP too), or one of the strip's user taps, so a send can take the signal
anywhere in the chain.

**STRIP** has the strip's **NAME** (**RENAME**), its **COLOUR** (a tap on a swatch of the
console's palette), the **DCAS** it belongs to and its **MUTE GROUPS**: a key per group, lit
while the strip is a member, a tap assigns or unassigns. As on the console, a channel
with LINK CUSTOMIZATION TO SOURCE on (as a factory WING's are) takes its name and colour
from its source: renaming or recolouring it changes the source's, which the page says.
**SAVE PRESET** saves the strip as a channel preset (every section but its routing, as
the WING's LIBRARY saves one) to a .lchn file, in the Library folder unless you choose
another; **LOAD PRESET** loads one onto the strip.

![The inspector's STRIP page: a bus's name, its colour among the palette's, its DCAs and its mute groups (one assigned)](images/universal-strip-page.png)

![The inspector's SENDS: the lead vocal's sends, the one to the reverb bus taking its signal from a user tap](images/universal-sends.png)

### ROUTING

A patch matrix. The third tab, named after your interface's driver (**ASIO**, **CORE
AUDIO**, **ALSA**, **JACK**, **WASAPI**), is the interface's own patch (as on the WING
surface's ROUTING, below). **INPUTS** has the channels and aux down the side and the sources of
the **GROUP** chosen across the top: LOCAL IN (the audio interface's inputs, AES50 B
and C beyond 48), the oscillators, playback, the USB player, the buses', mains' and
matrices' signals and the user signals. A tap on a point patches that source to the
channel, and the channel takes the source's mode: a stereo source or a strip's signal
gives it the pair, in stereo (the second side shows dimmer); a mono source the one input,
and a stereo channel goes mono. A tap on a lit point takes the patch away.

**OUTPUTS** has the interface's outputs down the side and every bus, main and matrix
side and the two monitor paths across. A point feeds that output; an output takes one
signal, so the new one replaces what fed it.

![ROUTING > INPUTS: the channels against the interface's inputs, each channel on its own input](images/universal-routing.png)

### FX RACK

A tile per FX slot in use: its device or plugin, how many inserts use it and its
level. Under them, the selected slot: **DEVICE** (the devices' front panels to choose from; premium
devices in FX 1-8 only),
**PLUGIN** (load a plugin, open its window, bypass or remove it; a slot with a plugin
is EXT) and the device's controls, its front panel (**FRONT PANEL**) or the list of its
parameters.
**SAVE PRESET** saves the selected slot (its device and settings) to a .lfx file, **LOAD
PRESET** loads one into it; both in the Library folder unless you choose another, the
same files as the WING's LIBRARY > FX.

![The FX RACK: reverbs, a delay and a chorus in FX 1-4, a limiter and a de-esser in FX 9-10, the hall's parameters](images/universal-fx.png)

### MONITORING

**SPEAKERS** and **PHONES**: their source (any main, matrix, bus or aux of the
console, past a WING's 16 buses, 4 mains and 8 matrices too) and source level, their level, **DIM**,
**MONO** and **MUTE** for the speakers, how far DIM takes them down, their outputs and
meters. Under them each path's **PROCESSING**, in the order it runs: **DIRECT IN** (any
channel, aux, bus, main or matrix of the console added to the path, with its level), the **EQ** (its
key turns it on; eight bands: a low shelf, six peaking bands and a high shelf, set on
the curve by their handles as a strip's EQ), **INVERT**, **PAN** and **WIDTH**,
**DELAY** (its key turns it on; **DISTANCE** sets it in metres, its time in ms beside
them) and the **LIMITER**'s threshold, with its gain reduction under it.

**SOLO**: where solos go (**SOLO TO**), the solo mode (LIVE, STUDIO, SIP), PFL or AFL
for channels, buses, mains and matrices, and **CLEAR SOLO**, lit while anything is
soloed.

**OSCILLATOR**: the console's two oscillators, **OSC 1** and **OSC 2**: **ON** (lit while it
sounds), its **MODE** (**SINE**, **PINK NOISE**, **WHITE NOISE** or **BAND OF NOISE**), its
**LEVEL** in dBFS and, for a sine or a band of noise, its **FREQ** with keys for 440 Hz,
1 kHz and 10 kHz. Under them, the channels that take it; a channel takes an oscillator as its
input on ROUTING > INPUTS (the OSC group).

**TALKBACK**: the **TALK CHANNEL** (an input or aux channel with the talkback mic, or
OFF), **TALK LEVEL**, and the **TALK A** and **TALK B** keys, which act as on the console:
in AUTO a tap latches and a hold talks while held, PUSH talks while held, LATCH
toggles. **A** and **B** show a talk path's settings: its **MODE**, how far it dims the
monitors and the buses (**MONITOR DIM**, **BUS DIM**), **USE SEND LEVELS** (the talkback
channel's send levels instead of TALK LEVEL), and the buses (B1...), mains (M1...) and
matrices (X1...) it talks to, a key each: every one of the console's, up to 256 of each.

![MONITORING: the speakers and phones paths with their EQ, delay and limiter, the solo settings and talkback](images/universal-monitoring.png)

### SCENES

The show's scenes, the current one marked, with LINK, SKIP and tags shown. **GO**
recalls the selected scene; **PREV** and **NEXT** recall the show's previous and next
ones (skipping as the WING does). **UNDO RECALL** takes the last recall back, the console
as it was before it (only what that recall changed); pressed again, it recalls it again. **ADD** captures the console as a new scene after the
selected one, **STORE** captures it into the selected one, **RENAME** names it, **UP**
and **DOWN** move it, and **REMOVE** deletes it. STORE and REMOVE ask first.

**SNIPPETS**, at the right, are the selected scene's: **NEW** makes one of the strip
selected in the inspector (every section), **GO** recalls the selected snippet (only its
strips change), **STORE** captures the console into it (asking first), **RENAME**, **FIRE
WITH SCENE** (it fires whenever its scene is recalled) and **REMOVE** (asking first).
Under them, the snippet's scope: **+ STRIP** captures the strip selected in the inspector
into it (in the snippet's sections), **- STRIP** drops that strip, and a section's key
(**NAME**, **ROUTING**, **INPUT**, **GATE**, **EQ**, **DYNAMICS**, **INSERTS**, **SENDS**,
**FADER**, **GROUPS**; lit while the snippet holds it) drops that section from all its
strips, or captures it from them as they are now. A snippet's DCAs, mute groups, FX
slots and console settings are the WING surface's LIBRARY's.

![SCENES: a show's scenes, Song 1 selected](images/universal-scenes.png)

### LIBRARY

The files in the Library folder (`Documents/Sidecar/Library`, the WING surface's
LIBRARY INT), in a list that **ALL**, **SCENES**, **SNIPPETS**, **CHANNEL**, **FX** and
**OTHER** narrow (OTHER: WING snapshots and shows, and audio clips). The **FOLDER** key beside them (named after the folder shown) lists the files of
another folder: **USB**, the folder the WING surface's LIBRARY USB uses (chosen once,
the first time), or **the show's folder**, where the open show is saved. Each row shows
the file's kind, name, what it holds and when it was saved. For the file selected:

- **LOAD** puts a scene or snippet file onto the console, a channel preset onto the
  selected strip, and an FX preset into the **FX SLOT** chosen beside the keys. A WING
  snapshot comes in onto the console, and a WING show's snapshots become scenes of the
  show.
- **ADD TO SHOW** makes it a scene of the show: a scene file is imported, and a snippet
  or preset becomes a scene of its own (a channel preset's loads onto the selected
  strip, an FX preset's into the FX SLOT), and a clip a scene that plays it.
- **RENAME**, and **DELETE**, which moves it to the bin after asking.
- **SAVE SCENE** writes the show's current scene, with its snippets, as a scene file in
  the folder shown.

What a key did shows under the keys.

![LIBRARY: a channel preset and a scene file in the Library folder](images/universal-library.png)

### RECORDER

The WING display's recorder pages: **MULTITRACK** (see *Multitrack recording*) and
the **USB** recorder and player (see *USB recorder / player*). **MULTITRACK EDITOR**
opens the multitrack editor over the window.

### SETUP

**CONSOLE** is the console's configuration: how many channels, aux, buses, mains,
matrices, DCAs, mute groups and FX slots it has. The -8, -1, +1 and +8 keys set the
new numbers (shown with an arrow), **APPLY** makes them so without a reset and
**REVERT** forgets them.

- New ones come at the end; everything else stays as it was.
- Fewer take from the end, after a warning that names them. Channels and aux go with
  their settings. A bus, main or matrix that something sends to, a DCA or mute group
  with members and an FX slot in use stay, with those before them, and SETUP says
  which stayed.

**AUDIO** chooses the audio device.

**REMOTE** has the remotes' settings, the same ones as the WING surface's SETUP >
REMOTE and DAW (kept in the app settings and applied at once):

- **WING REMOTE**: **ENABLE WING REMOTE**, the three servers WING apps use
  (**DISCOVERY**, **OSC**, **NATIVE**), each with its port (tap it to change it; red while
  it is on but its port is taken), the **CONSOLE NAME** apps list, and the clients
  connected. On an X32 the same key starts the X32's OSC server.
- **WEB REMOTE**: **ENABLE WEB REMOTE**, its **PORT**, a **PIN** (4 to 8 digits, or none),
  **VIEW ONLY**, and the addresses to open in a browser with how many are watching.
- **MIDI**: each MIDI REMOTE CONTROL function's route (OFF, DIN or USB), the DIN and USB
  ports' devices (NONE, Sidecar's virtual port where the system has them, a device of
  the computer; one that isn't connected reads NOT FOUND), **DAW CONTROL** with its
  **EMULATION** (MCU or HUI) and the MIDI DAW 1 port's devices.

![SETUP > REMOTE: the WING remote's servers and console name, the web remote's port and PIN, and the MIDI routes and devices](images/universal-remote.png)

**PREFERENCES** has the interface, delay
compensation and output protection.

**COPY FROM ANOTHER CONSOLE...** (on PREFERENCES, under the interface) copies another
console's settings into this one, for a mix made on one console and wanted on another. It
opens a window of its own. Its first key chooses where from: a console Sidecar ran before (it
keeps each one when it turns into another) or **A SHOW FILE...**; the window says what that
console has and what this one has. Then tick what to copy: **NAME**, **PREAMP**, **GATE**,
**EQ**, **DYNAMICS**, **SENDS**, **FADER**, **ROUTING** and **GROUPS** (**PRESETS** sets the
usual choices: names, preamp, gate, EQ, dynamics, sends and faders; all of it; names only;
gate, EQ and dynamics; faders and sends), and which strips: **CHANNELS**, **AUX**, **BUSES**,
**MAINS** and **MATRICES**. **ALL CHANNELS** copies each channel onto the one with the same
number; turn it off for a range, **FROM** and **TO**, and **ONTO HERE**, the channel here the
first of them goes onto (their 1-24 onto 25-48 here). Each bus, main and matrix goes onto the
one with the same number. A line under the choices says what **COPY** will do and what finds
no place here. A name shown from the other console's input source comes across as the strip's
own. Effects and scenes stay as they are. The report then shows in the window (what had no
place here: channels past this console's count, sends to buses it doesn't have), and its
**UNDO COPY** puts the console back as it was. The window remembers the ticks. A channel's
STRIP page in the inspector has **COPY FROM ANOTHER CONSOLE...** too, which opens the same
window for that one channel. An EQ this console doesn't have is set on
this console's own EQ, as close to the other console's curve as it gets; the report says how
close ("within 0.2 dB of the original"). A console with fewer or fixed bands gets as near as
its knobs allow. A gate or compressor goes onto this console's own model of its kind (an
expander onto an expander, a ducker onto a ducker), its threshold, ratio, attack, hold,
release, range, knee and make-up gain carried over in this console's units and steps; a
setting this console has no control for is named in the report. A vintage compressor whose
knobs have no units can't be matched and stays the other console's. **KEEP THEIRS** (in place of
**FIT TO THIS CONSOLE**) keeps the other console's EQ, gate and compressor instead: exact, but only the Universal
Mixer edits them.
Not offered while a real console is under remote control.

![SETUP > CONSOLE: the configuration, the buses about to go from 16 to 24](images/universal-setup.png)

### Themes

MENU > Theme offers nine looks: Flagship Black, Brushed Silver, Midnight Blue, Vintage Warm,
Daylight, High Contrast, Studio Slate, Studio Graphite and Studio Olive. The change applies
at once and is remembered. Every theme is checked for readable text; High Contrast goes
furthest. Pick the one that suits your room and your screen.

![The MIXER view in Studio Slate](images/universal-mixer-slate.png)

### The CHANNEL panel

Select a strip and press CHANNEL in the header to see it whole. The panel has a header
(number, name and colour, polarity, COPY and PASTE; MUTE and SOLO are on the strip's
column) over one card per block, in signal order. Tap a card's title to open it large in
place; EDIT opens the inspector. Tap the strip's name for the inspector's STRIP page.

- **EQ handles:** on every console's EQ, drag a band's handle for frequency and gain.
  Turn the wheel (or pinch) for Q. A cut filter's handle moves sideways only.
- **RTA:** a live analyser of the strip sits behind the EQ curve. The RTA key on the card
  turns it off. It only runs while the panel is shown.
- **Dynamics:** drag the threshold handle on the curve.
- **Size:** drag the bar at the panel's edge to size it. MAXIMISE fills the view, and a
  double tap restores it. The height is remembered.

![The CHANNEL panel maximised, with EQ handles and an RTA](images/channel-panel-maximised.png)

### Swapping blocks between consoles

Any console's blocks can go on any console's strips. In the inspector, a block's model list
shows the strip's own console first, then the others. Pick a WING EQ for a ProMix 01 strip,
or a DM2000 compressor for an X32 strip. The block's tag names its console; blocks of the
console you are running carry no tag, so a tag always means a borrowed block. Shows and scenes
keep the swap. A console's own surface shows a foreign block by its console (for example
"WING EQ") and never offers one itself. While a real console is under remote control no
foreign block is offered, so the real console never gets one.

![A WING EQ on a ProMix 01 strip](images/foreign-blocks.png)

### User layers and drag editing

LAYERS in the header opens the layer editor: NEW, RENAME, COLOUR, DELETE, DUPLICATE, EXPORT
and IMPORT, and for the strips ADD SELECTED, ADD, SPACER, REMOVE, UP and DOWN. **ADD** puts a
range of strips in at once (**CH 25-32**, every bus, all the matrices) or a DCA. Each layer gets a
key in the header (one menu key when there are more than three). A layer shows exactly its
strips in order, with a spacer as a gap, and the filters and ALL work inside it.

You can also drag. Long-press a strip's or DCA's name tab (or drag with the mouse) to pick it
up. In a layer, drop it between columns to reorder. Drop it on a layer's key to add it.
Drop it anywhere else to take it out. From ALL, drop it on a key to add it. The editor
drags the same way. These are the show's own user layers, so the consoles' surfaces share
them, and they are saved with the show.

![A user layer with its editor](images/user-layers.png)

### Knob mode

When the window is short, or the FADERS key in the header hides the faders, a strip's fader
turns into a knob. Drag it up and down to set the level. Use it to fit more strips on a
small screen.

### Plug-in blocks

A strip's chain takes a PLUG-IN block: press ADD in the inspector and choose it. It hosts a
VST3, AU or LV2 plug-in, or a chain of them, without using an FX slot. A faulty plug-in
bypasses only its own block. Its latency is counted in the strip's delay compensation. The
CHANNEL panel shows a card with the plug-in's name, vendor and latency, an EDIT key and a bypass
key. Plug-in blocks are not offered while a real console is under remote control.

![A plug-in block's card](images/plugin-block.png)

### The PLUGIN HOST RACK

A strip can also take a PLUGIN HOST RACK, on any console: press ADD in the inspector and choose
PLUGIN HOST RACK, next to PLUG-IN. It is a plug-in block with the PLUGIN HOST's rack on top
of it, so a WING, an X32 or a Q1202USB strip can hold a whole chain of plug-ins that you can see at a
glance. Like a plug-in block it is not offered while a real console is under remote control.

The CHANNEL panel's card, titled PLUGIN HOST RACK, lists the plug-ins' names (a bypassed one is
dim) and the rack's total latency. It has the ON and PLUG-IN keys and two small knobs, the hot
knobs of the rack's first plug-in that has any: drag one up or down to turn the parameter it
follows. OPEN opens the RACK page over the mixer, with CLOSE to go back. It works as on the
PLUGIN HOST (see below): drag the tiles to reorder, hold one for its menu, tap + to add a plug-in
or a built-in block, and the plug-in's window docks beside the tiles. SAFE, and ASSIGN HOT 1 and 2,
are there too. KEY, shown when the selected plug-in has a sidechain input, keys it from any of
the console's channels, before or after its blocks.

![A PLUGIN HOST RACK on a WING strip: the CHANNEL panel's card above, the opened RACK page below](images/universal-pluginhost-rack.png)

What is not here: MIDI learn. It stays on the PLUGIN HOST's own surface. A plug-in in the
sandbox does not dock here either, and has no key.

### Benchmark

SETUP > BENCHMARK measures what this PC can run. It works offline on a low-priority
thread with engines of its own: there is no sound, and your audio interface and live
engine are left alone. It reports each block model of each console and every effect, as
a share of the audio block's time budget (mean, 99th percentile and worst), at the
current sample rate and buffer size and any others you choose. Use it to find how many
strips of a heavy model your machine can carry before a show.

![The benchmark's results](images/benchmark-results.png)

### Still on the WING surface

Custom controls are on the WING surface for now, and so are a
snippet's DCAs, mute groups, FX slots and console settings. The show's NEW, OPEN and SAVE are on
the top bar's SHOW key, SCENES runs the show's scenes and makes and runs their
snippets, LIBRARY browses the Library folder, channel and FX presets are saved and loaded on the inspector's STRIP page and on FX
RACK, and the remotes' settings are on SETUP > REMOTE. Also on the WING surface: the WING's REMOTE LOCK and HA
REMOTE, and the DAW's surface layout and presets. The WING
surface addresses the WING's ranges: a console with other aux, main, matrix, DCA or
mute group counts opens in the Universal Mixer, and choosing the WING surface offers to
make it a WING first.

### Each console keeps its own setup

Sidecar runs one console at a time, but it doesn't forget the others. Whenever it turns the
console into another one (choosing another console's surface on SETUP, or another mixer in the
start-up window), it keeps the running console's whole setup first: channels, routing, FX,
scenes and the show file it came from. Choosing that console again later offers
**PICK UP THE ... WHERE YOU LEFT IT** or **A FRESH ...**. So a WING set up for a theatre show
and a PRO2 set up for a band can live side by side. The kept setups are in the `consoles`
folder of Sidecar's data folder, one file per console.

## The X32 surface (preview)

Sidecar also emulates a Behringer X32: an X32 console has the X32's 32 channels, 8 aux
inputs and 8 FX returns, 16 buses, the LR and M/C mains, 6 matrices, 8 DCAs and 6 mute
groups, its gate, compressor and EQ models and its fader law, and answers X32 remote
apps (OSC on UDP 10023, SETUP > REMOTE) and the X32's MIDI map. Sidecar isn't affiliated
with Behringer, and none of their artwork is used: the surface is drawn in Sidecar's own
style.

To make the console an X32, choose **X32** in SETUP > SIDECAR > INTERFACE on the WING
surface (SETUP > PREFERENCES > INTERFACE on the Universal Mixer). Sidecar asks first: the
console is cleared and becomes a fresh X32, as an initialised X32 is (scenes stay). A
show of an X32 opens on the X32 surface; its **UNIVERSAL MIXER** key at the top right
switches to the Universal Mixer, whose **X32 SURFACE** key comes back.

![The X32 surface: the channel strip section and the display along the top, the input and group faders below](images/x32-surface.png)

- **Faders.** The input faders and their layer keys at the left (CH 1-16, CH 17-32,
  AUX / FX RTN, BUS MASTER), the group faders and theirs (DCA 1-8, BUS 1-8, BUS 9-16,
  MTX 1-6 / M/C, the M/C on the last fader), the main LR at the right. Each has its
  scribble strip in the X32's colours, a meter, SELECT, SOLO and MUTE. DCAs can't be
  selected, as on an X32.
- **Channel strip.** The selected strip's CONFIG / PREAMP, GATE, DYNAMICS,
  EQUALIZER, BUS SENDS and MAIN BUS controls. Each section's **VIEW** key opens its tab
  on the display.
- **Monitor and talkback.** At the right of the display: **MONITOR**
  and **PHONES** set the speakers' and the phones' level; **DIM**, **MONO** and
  **MUTE** act on the monitor; **TALK** sets the talkback level, and **TALK A** and
  **TALK B** switch talkback on and off (they latch). The channel the talkback
  microphone comes in on is the sixth encoder of MONITOR's talk tabs (**TALK CH**:
  OFF, an input, an aux in or an FX return; an X32 has its own talkback socket). The MONITOR screen's tabs follow the
  manual's encoders: **monitor** the monitor gain, the solo options (EXCLUSIVE, SOLO
  FOLLOWS SEL, SEL FOLLOWS SOLO, CHANNEL AFL, MIX BUS AFL, DCA AFL, USE MASTER FADER;
  push to switch the one shown), the monitor delay (push on), the dim depth (push DIM),
  the source trim (push MONO) and the source; **talk a / talk b** push TALK, push EXT
  MIC, the talk gain (push AUTO DIM), the destinations (MIX BUS 1-16, LR, C/M; push to
  assign the one shown), push LATCH (`/config/talk`) and TALK CH; **osc** the X32's
  oscillator: its level (push: on / off), F1, F2 (push: switch between them),
  SINE, PINK or WHITE, and one destination (mix bus
  1-16, main L, R, L+R, M/C, matrix 1-6), as `/config/osc` and `/-stat/osc/on`; it plays
  straight onto that destination and the show keeps it. (The WING's OSC 1 and OSC 2
  sources stay for routing.) The USB screen's home tab: STOP, PLAY, rewind and fast
  forward (five seconds), REC, and the tracks (push to play the one shown).
- **Assign.** Right of the main fader, the X32's user controls: **SET A**, **SET B**
  and **SET C** each hold four encoders and eight buttons (5-12). What each does is
  its X32 function code, set on the display's ASSIGN screen (its set a / b / c
  tabs: the control, its type, its target, and a send's bus or an effect's
  parameter), from an X32 remote app (`/config/userctrl`) or a scene file. ASSIGN
  sets an encoder to a fader, pan, send, effect parameter or the selected
  channel's fader or dynamics, and a button to a mute, insert, mute group, scene,
  PREV, NEXT or GO; other codes (MIDI, pages) come from the apps and show as
  themselves. An encoder can turn a fader, a pan, a send, an effect parameter, the selected
  channel's fader or dynamics, or send MIDI; a button can mute a strip, DCA or mute
  group, switch an insert, recall a scene (or PREV / NEXT / GO), open a page of the
  display or send MIDI. Each control shows what it's set to.
- **Sends on fader.** The **SENDS ON FADER** key (top right) turns faders into
  sends: select a bus (its SELECT on BUS 1-8 or BUS 9-16) and the input faders set
  each channel's send to it; select a channel and the BUS 1-8 / BUS 9-16 layers set
  its sends to the buses; with a bus selected, the MTX layer sets its matrix sends.
  An amber band on the scribble strip shows where a fader sends. Press the key again
  for the faders.
- **Display.** Its status bar shows the selected strip, the scene (and the next one),
  the sample rate and the time. The keys beside it choose the screen (HOME, METERS,
  ROUTING, SETUP, LIBRARY, EFFECTS, MUTE GRP, UTILITY), **<** and **>** the tab, and
  **LAYER** HOME's second row of encoders. Under it, six encoders turn what the screen
  shows above them, and their keys push them, as on an X32: on HOME's home tab gain,
  gate, insert, the compressor's position, its threshold and pan; on gate, dyn and eq
  each block's own controls; on sends four sends at a time. LIBRARY recalls a scene
  (the sixth encoder, its key GO); MUTE GRP has the six mute groups.
- **X32 scene files.** LIBRARY's **IMPORT .scn** loads an X32 scene file (from an
  X32's USB stick or X32-Edit) onto the console and keeps it as a new scene of the
  show; **EXPORT .scn** saves the console as one, which an X32 can load. The
  Universal Mixer's SCENES has the same two keys on an X32. What Sidecar doesn't
  emulate is skipped, and the import says how many lines that was.
- **X32 channel presets.** LIBRARY's channel tab has **IMPORT .chn** on its fifth
  encoder's key, which loads an X32 channel preset file onto the selected strip, and
  **EXPORT .chn** on its sixth, which saves the strip as one. A preset keeps the
  strip's source, as an X32's does, and head amp lines are skipped. The file's
  header follows public descriptions of the X32's: a file Sidecar writes hasn't
  been tried on an X32 yet.
- **Outputs.** The interface's outputs are numbered as an X32 numbers its own: 1-16
  the local outputs, 17-22 aux out, 33-80 AES50 A, 81-128 AES50 B, 129-160 the card,
  161-176 P16. As on a full-size X32, outputs 1-14 play buses 1-14 and **15-16 the
  main LR**, the same on AES50 A and B, and the card's outputs carry the local
  inputs (for recording). On the display, ROUTING's tabs set them as on an X32:
  **out 1-16**, **aux out** and **p16 out** choose an output (encoder 1) and what it
  plays (encoder 3 the category, 4 the signal, pushed to ASSIGN; 5 the TAP; out 1-16's
  DELAY on 6, pushed on or off),
  **card out**, **aes50-a** and **aes50-b** what each block of eight outputs
  plays, and **xlr out** which output signals the rear XLR outputs play, four at a
  time. X32 remote apps and scene files set the same, and the Universal Mixer's
  routing pages show the same groups (LOCAL IN, AUX IN, AES50 A and B, CARD, LOCAL
  OUT, AUX OUT, P16) on an X32.
- **Touch.** Unlike an X32's, the screen takes touch: tap a tab, drag up or down on
  an encoder's cell to turn it, tap the cell to push it, and drag the EQ's bands on
  its graph.
- **X32 COMPACT.** SETUP's first encoder switches the surface between the X32 and the
  X32 COMPACT: 8 input faders, in the layers CH 1-8 .. CH 25-32, AUX IN / USB, FX RTN,
  BUS 1-8 and BUS 9-16. The console is the same.
- **MIDI.** An X32 console speaks the X32's MIDI map: on MIDI channel 1 the faders
  (CC 0-79, 95 is 0 dB) and scenes (program change), on channel 2 the mutes, the
  mute groups (CC 80-85) and the current scene's snippets (program change), on
  channel 3 the pans, and OSC commands as text in SysEx. SETUP's **remote** tab
  chooses the MIDI IN and MIDI OUT devices (turn the encoder to one, push **USE**)
  and, per kind, whether it is received, sent, both or neither; its second LAYER
  turns OSC over SysEx on or off and **SEND ALL** sends every value again.

- **Effects.** An X32 console has the X32's effects rack: FX 1-4 take any of its 61
  models (reverbs, delays, modulation, pitch and the insert models), FX 5-8 its 34
  insert models (graphic EQs, dynamics, enhancers, amps), and a new X32 starts with
  its factory rack (Vintage Room, Hall, Stereo Delay, Stereo Chorus, graphic EQs).
  As on an X32, FX 1-4 are fed from buses 13-16 (each effect's SOURCE can be any
  bus or M/C, or INS to use it as an insert) and come back on the FX return channels
  (FX RTN), ready to fade up.
  On the display, **EFFECTS** has them: on home, encoder 1 picks a slot, encoder 2
  its effect (FX 5-8 take the insert effects only) and its key **EDIT** opens the
  slot's tab, and encoders 3-4 set FX 1-4's SOURCE; the tabs fx1-fx8 list a slot's
  parameters and turn them six at a time (LAYER for the next six).
  X32 remote apps and scene files see and set them. Every one of the X32's effects
  works, most on the WING's devices of the same design; they haven't yet been measured against a real X32, so their
  sound may differ from the console's in detail.

- **Inputs.** The audio interface's inputs are numbered as an X32 numbers its own:
  1-32 the local inputs, 33-80 AES50 A, 81-128 AES50 B, 129-160 the card, 161-166
  aux in. As on a full-size X32, channels 1-32 take interface inputs 1-32, aux in 1-6
  the aux inputs and aux in 7-8 the USB player. X32 remote apps and scene files
  change it as on an X32:
  the input routing blocks, each channel's source, and the head amps' gain and
  phantom power (on the interface's inputs, as SOURCE GAIN). On the display,
  **ROUTING** sets the blocks: encoders 1-4 choose what feeds inputs 1-8 .. 25-32
  (AN = local, A and B = AES50, CARD), encoder 5 aux in 1-6, and encoder 6 switches
  between the recording blocks and the playback ones (as an X32's REC / PLAY); each
  row says which interface inputs that is. The channel strip's **GAIN** turns the
  head amp of the channel's input (-12 to +60 dB), or the digital TRIM when the
  channel takes no interface input.

- **Shows.** LIBRARY's **show** tab: **NEW SHOW**, **OPEN**, **SAVE** and **SAVE AS**
  (encoders 1-4), the same as the menus of the other surfaces.
- **Copy and paste.** UTILITY: select a strip and push **COPY**, select another and
  push **PASTE**. Encoders 3-6 choose what is pasted: preamp and gate, dynamics, EQ,
  sends and fader (all four at first). UTILITY's **init** tab puts the selected strip
  back to an X32's factory settings: push **INIT** twice (the first push only arms
  it). The strip keeps its source. Channel presets are on LIBRARY's channel tab.

## The ProMix 01 surface (preview)

Sidecar also emulates a Yamaha ProMix 01, the 1994 digital mixer controlled over MIDI: a
ProMix 01 console has its 16 channels, the stereo input (ST IN), its two internal effects
and their returns (RTN1, RTN2), SEND1-4 and the stereo output (ST OUT); its 3-band EQ on
every input, the returns and ST OUT; three dynamics processors (compressor, gate or
ducking) patched where you need them; its 30 effects programs; its 128-step faders; and its
MIDI. Sidecar isn't affiliated with Yamaha, and none of their artwork is used: the surface
is drawn in Sidecar's own style.

To make the console a ProMix 01, choose **PROMIX 01** in SETUP > SIDECAR > INTERFACE on
the WING surface (SETUP > PREFERENCES > INTERFACE on the Universal Mixer). Sidecar asks
first: the console is cleared and becomes a fresh ProMix 01 (scenes stay). A show of a
ProMix 01 opens on the ProMix surface; its **UNIVERSAL MIXER** key switches to the
Universal Mixer, whose **PROMIX SURFACE** key comes back.

![The ProMix 01 surface: the LCD with its function keys, the scene memory, the cursor keys and the PARAMETER wheel along the top, the 16 channel faders, ST IN, RTN / SEND and ST OUT below](images/promix-surface.png)

- **Faders.** CH 1-16, ST IN, RTN / SEND and ST OUT, each with **SEL** and **ON**. They
  have the console's 128 steps (+6 dB to -66 dB, then off); double-click a fader for 0 dB.
  RTN / SEND's SEL steps through RTN1, RTN2, SEND3 and SEND4 (RTN1, RTN2 and SEND3-4 while
  SEND3-4 is a stereo pair), and its fader and ON follow; SEL CH shows the send.
  While a **SEND** function is on the LCD the channel and ST IN faders are their send
  levels to it, and RTN / SEND is the effect's return (SEND1-2) or the send's master
  (SEND3-4), as on the console; a small fader flashes in the LCD's FUNCTION area then. A
  paired channel's fader moves its partner; a grouped one moves its group.
- **The LCD** is laid out as the console's: down its left the function, the MEMORY area
  (the title of the scene last recalled, the memory number, and **EDIT** once the console
  has changed since it was recalled or stored; **MIDI** while MIDI comes in) and the
  selected channel; the page at the
  right shows the function its key calls: **METER** (the inputs; the cursor keys for
  ST IN, the returns and SEND3-4), **PAN / PHASE** (pressed again: the stereo strips'
  pans and balances, then PHASE; a channel's SEL puts the cursor on its knob), **COMP**
  (pressed again: the next of the three processors; its ON/OFF, PATCH, KEYIN and IN, three of its programs, and **STORE**,
  **RECALL** (ENTER recalls the program chosen in the list) and **EDIT** (its EDIT page,
  as is the cursor past the last field: the program's name, its parameters as a list,
  "Threshold= 0dB", beside the gain curve, ON/OFF and PATCH, and **EXIT**); at the right
  its gain reduction and output), **CUE**, **SEND1-4** (SEND1-2: the effect's program list,
  PRE / POST and its return's meter, then its EDIT page: the program's name, its
  parameters as a list, "[1]Rev.Time= 2.8s", and **EXIT**; SEND3-4: PRE / POST and, as a
  stereo pair, the pans on a second page: the key again, or the cursor past PRE / POST). An
  EDIT page (COMP's, SEND1's, SEND2's) left for another function comes back when its key is
  pressed again; ENTER twice on a parameter leaves it, as EXIT does. **EQ
  LOW / MID / HIGH** (the selected strip's EQ: its curve, a dotted line at the band under
  the cursor, and the G, F and Q of LOW, MID and HIGH; a band's key again steps through
  them), **LIBRARY** (the
  EQ library's 50 programs, four at a time, the curve at the right, **STORE** and
  **RECALL**), **GROUP**, **PAIR**, **UTILITY** and **MIDI** (each a menu, as p.96's map
  lists it: ENTER opens the item chosen, **EXIT** or the key again comes back; UTILITY's
  OSCILLATOR, SEND3,4 CONFIGURATION, OUTPUT COMP PATCH POINT, MEMORY PROTECT,
  BATTERY CHECK and Sidecar's INITIALIZE; MIDI's MIDI SETUP, PROGRAM CHANGE ASSIGN, CONTROL CHANGE ASSIGN, BULK
  DUMP/REQUEST, LOCAL ON/OFF and MEMORY CONTROL CHANGE OUT; PROGRAM CHANGE ASSIGN and
  CONTROL CHANGE ASSIGN have **RESET**, which asks first, NO or YES, and puts the table back
  as a new console's). STORE and RECALL show
  **SCENE MEMORY**: five memories, the list going round ("01=InitData", an empty one
  "MEMORY02"), under ≡Press "RECALL" to recall.≡, PROTECT over a protected one; a name
  is edited on its line, the characters around the cursor's scrolling above it, ENTER
  keeps it and **CANCEL** leaves it. A stored effects or dynamics program's name page
  shows its type in brackets under the name, "(REVERB HALL 1)". The cursor
  keys move between the page's values, the **PARAMETER** wheel changes the one under the
  cursor, **ENTER** switches it, or sets a choice that waits for it (a program to recall, a
  processor's PATCH and KEY IN, a pair's option, the CUE mode, a scene memory): such a
  choice flashes until ENTER, the current one framed meanwhile, and the program last
  recalled or stored is marked "=" (on LIBRARY, the strip's). The screen also takes touch: tap a
  value to put the cursor on it, drag up or down to turn it.
- **SEL** selects a channel for EQ, PHASE and LIBRARY. In GROUP it puts the channel in
  the group shown or takes it out (a channel is in one group at most); in CUE with the MIX
  mode it puts the channel in the cue or takes it out.
- **CUE** is what the monitor outputs play (Sidecar's solo bus), as the CUE function's mode
  sets it. **LAST CUE**: the selected channel (a pair both), before its fader. **MIX**: while
  the CUE function shows, the channels SEL puts in the cue (their SEL keys lit, "Select a
  channel to CUE" on the page); elsewhere LAST CUE. **ST FIX**: ST OUT, after its fader,
  whatever shows. While GROUP shows (MIX or LAST CUE), the cue is the group's channels,
  after their faders. The wheel picks a mode and ENTER sets it. CUE follows the ProMix
  surface's selection while it shows; on the Universal Mixer the SOLO keys are yours. With
  nothing to cue (an empty MIX or group) the monitor plays its source, ST OUT. The CUE page
  shows the selected strip at a glance; with SEND3, SEND4 or SEND3-4 selected (RTN / SEND's
  SEL), its ON, output fader, a processor patched to it and its meter (SEND3-4's balance
  too). SEL CH shows **STEREO** over a pair ("CH1-2") and over SEND3-4.
- **Messages.** The LCD says why something is refused, for two seconds, in a box over the
  page: STORE on scene 00 or a protected memory, pairing channels whose processor patch is
  cancelled ("CAUTION! COMP1 patch will be cancelled."), a patch another processor uses
  ("This COMP is still in use."), a channel already in another group ("Duplicate
  Grouping!"), MEMORY CONTROL CHANGE OUT or a bulk dump with its Tx off, a parameter
  without a control change ("Parameter not assigned."), a bulk dump cancelled.
- **SCENE MEMORY.** INC and DEC choose a number, STORE stores the console as that scene
  of the show (a new scene at the end if the show has fewer), RECALL recalls it. 00 is the
  console's initial data: RECALL resets the mix. The LCD shows the scene last recalled.
- **MIDI.** The ProMix 01's MIDI is its only remote: its 531 parameters by control change
  (Channel or Register mode), scenes by program change (1-50, 128 for scene 00), Yamaha
  bulk dumps of the Edit Buffer, the scene memories, the tables and the setup (a request
  for scene n answers with the show's scene n as it is stored, and a dump into scene n
  stores it there, neither recalling it; a dump past the show's last scene adds scenes up
  to it, named "SCENE nn"). **BULK DUMP/REQUEST** sends from the panel: its MODE (BULK
  DUMP or BULK REQUEST), then ENTER on ALL, SCENE (its first and last memories set with the
  wheel), EDIT BUFFER, SETUP MEMORY, CONTROL or PROGRAM sends that data, or asks another
  device for it; a scene goes out as the show has it, without a recall. The blocks go
  out **INTERVAL TIME** apart (300 ms on a new console, as the guide advises between two
  ProMix 01s; 0 ms sends them at once), the one going named on the page's bottom line in
  brackets; a cursor key or another function cancels the rest. The MIDI page sets
  the Tx and Rx channels, the mode and each kind's TX, RX, OMNI and ECHO; the devices are in the app
  settings (`promixmidi.input`, `.output`; the app's virtual port where the system has
  them). MIDI SETUP, both tables and the rest of the Setup Memory (MEMORY CONTROL CHANGE
  OUT's choices, LOCAL's fader levels) are the console's memory, kept in the app settings
  whether MIDI runs or not, and saved again when a dump or RESET changes them. ALL is the
  scene memories, the Edit Buffer, both tables, the setup and the user programs; a user
  program's dump received is stored as that user program. A dump's bytes are Sidecar's
  layout: dumps come back into Sidecar, not into a ProMix 01.
- **MEMORY CONTROL CHANGE OUT** (MIDI's menu) sends a memory's settings as control
  changes: ENTER on OUTPUT:EXECUTE sends the data types set ON (ON/OFF, LEVEL, EQ, COMP,
  PAN, SEND, EFFECT, OTHERS; all OFF on a new console) of the MEMORY chosen, the Edit
  Buffer or a stored scene memory (as the show holds it, not recalled), with the pairs and
  SEND3-4's configuration. A parameter without a control change stops it ("Parameter not
  assigned."). Another device can ask for it too (Yamaha's Memory Control Change Out
  request).

The UTILITY page's oscillator plays: ON, its level (the fader's scale, as dBFS), 100 Hz,
1 kHz, 10 kHz or pink noise, onto SEND3, SEND4 (with SEND3-4 a stereo pair, the left
and right of its bus) and ST OUT. It goes off when its page does, as on the console.

**LOCAL ON/OFF** (MIDI's menu): with Local OFF, while that page shows, the faders and
CH1-16 [SEL] control another device instead (their control changes and program
changes go out, the mix stays). Local OFF lasts until Sidecar quits (it is ON at start,
as the console at power on); the faders' values are kept, and the faders go back to
them whenever the page shows with Local OFF.

**INITIALIZE** (UTILITY's last item, Sidecar's: the console initializes when switched on
with STORE and INC+ held) clears the console's memory: ENTER on EXECUTE asks twice, then
the scene memories 01-50 (the show's first fifty scenes) are removed, the user programs
and both MIDI tables are as a new console's, and the mix is scene 00's. MIDI SETUP and
MEMORY PROTECT stay. It can't be undone.

Not there yet: the GAIN and PAD controls (the console's are analog; use the strip's
trim on the Universal Mixer); LOCAL's fader levels in the setup dump.
The fader's steps, the effects' algorithms and the compressor's ratio steps are Sidecar's
reading of the User's Guide, not measured on a console.

## The 02R surface (preview)

Sidecar also emulates a Yamaha 02R (Version 2), the 1995 digital recording console
controlled over MIDI. An 02R console has:

- **Inputs:** MIC/LINE 1-16, LINE 17/18-23/24 as four stereo channels, and the 16 tape
  returns (TAPE 1-16) as full channels.
- **Effects:** its two internal effects, fed by AUX 7-8, returning on EFF1-2.
- **Outputs:** BUS 1-8, AUX 1-8 and STEREO.
- **Processing:** a 4-band EQ on every input, return and STEREO; a dynamics processor
  (compressor, expander, compander, gate or ducking) on the inputs, BUS 1-8 and STEREO.
- **Libraries:** 40 presets each of EQ, dynamics and effects.
- **Faders:** 128 steps.
- **Remote:** its MIDI.

Sidecar isn't affiliated with Yamaha, and none of their artwork is used: the surface is
drawn in Sidecar's own style.

To make the console an 02R, choose **02R** in SETUP > SIDECAR > INTERFACE on the WING
surface (SETUP > PREFERENCES > INTERFACE on the Universal Mixer). Sidecar asks first: the
console is cleared and becomes a fresh 02R (scenes stay). A show of an 02R opens on the
02R surface; its **UNIVERSAL MIXER** key switches to the Universal Mixer, whose **02R
SURFACE** key comes back.

![The 02R surface: the display and its function keys, the SELECTED CHANNEL section, the scene memory and the stereo meter along the top; the TAPE and EFF encoders; the 21 faders below](images/y02r-surface.png)

- **Faders.** MIC/LINE 1-16, LINE 17/18-23/24 and STEREO, each with **SEL** and **ON**.
  - They have the console's 128 steps and its scales: the channels +10 to -90 dB, STEREO
    0 to -120 dB. Double-click a fader for 0 dB.
  - **FLIP** puts TAPE 1-16 on faders 1-16 and MIC 1-16 on the encoders.
  - While an **AUX** function is on the display, the faders are the inputs' sends to that
    aux, and STEREO's fader is the aux master.
  - A paired channel's fader moves its partner; a fader group moves together.
- **Encoders.** TAPE 1-16 and EFF1-2, with **SEL** and **ON**: drag or scroll to turn them.
- **The display** shows the function its key calls, for the channel SEL chose. The
  CONFIGURATION keys:
  - **SCENE MEMORY:** three pages. The first lists the scenes around the SCENE MEMORY
    number (INC and DEC scroll it) beside **TITLE EDIT**: the cursor keys pick a
    character, the wheel changes it, and the next STORE keeps the title with the
    scene. INSERT and DELETE work at the character under the cursor, COPY takes a
    scene's title (its wheel picks the scene) and PASTE puts it in. **CLEAR** (its
    wheel picks the scene too) empties a scene, asking first as STORE does. **U**,
    after 96, is the UNDO: it holds the scene the last STORE or CLEAR replaced, and
    RECALL on U brings it back. **Memory Protect** refuses STORE and CLEAR, and a
    scene's bulk dump or store arriving over MIDI. An empty scene can't be recalled.
    In the show a cleared scene stays as a skipped scene without a title, and storing
    past the show's end adds the scenes before it empty. The other two pages are the channels' recall
    safe and fade times. On a scene recall a recall-safe fader (with ENABLE on) keeps
    its level, and a fader with a fade time glides to the scene's level over that
    time; the others move at once. A recall leaves these settings as they are, rather
    than bringing back the ones stored with the scene (Sidecar's reading: the User's
    Guide doesn't settle it).
  - **UTILITY:** the oscillator, which plays: its level (dB below 0 as dBFS), a 100 Hz,
    1 kHz or 10 kHz sine or pink noise, onto BUS 1-8, STEREO and AUX 1-8.
  - **MIDI:** five pages, as the manual's.
    - MIDI SETUP.
    - Program Change Assign.
    - **Bulk Dump & Request.** Pick a TYPE and a NUMBER, then BULK DUMP, BULK REQUEST,
      DUMP ALL or REQUEST ALL. STATUS shows what went out. A scene's dump is read from
      the show without recalling it. The automix and the channel library have no dump.
    - Control Change Assign.
    - **Remote.** REMOTE 1-4, each with a configuration and a MIDI channel. With a
      **BUS/AUX MASTER** remote on, faders 1-8 are BUS 1-8 and faders 9-16 AUX 1-8 while
      the page shows. The other configurations are kept but send nothing yet.
  - **GROUP:** groups A-H, the channel's fader and mute group.
  - **PAIR:** the channel's pair, the aux and bus pairs.
  - **DIGITAL I/O:** the clock and inputs, shown as fixed: they're your audio
    interface's.
  - **SETUP:** four pages. SOLO sets where the channels and the outputs are heard
    (PRE FADER or AFTER PAN). AUX OUTPUT SELECT is fixed. PREFERENCES 1 and 2 hold
    the preferences Sidecar acts on: AUTO EQ, PAN, ROUTING and SOLO DISPLAY, STORE and
    RECALL CONFIRMATION, INITIAL DATA NOMINAL, TOUCH SENSE SELECT, TOUCH SENSE EDIT (a
    fader moved during an AUTOMIX take arms its channel) and **FADER START**.
    With Fader Start on, raising MIC 9, 11, 13 or 15 or a LINE fader from -∞ sends
    MIDI note 37-44, and lowering it to -∞ sends the note again at velocity 0. The
    preferences are kept in the app settings.
  - **AUTOMIX:** seven pages, as the manual's. It records the channels' faders, sends,
    ON keys, pans, EQ and surround pans, and the scenes and library programs recalled,
    against timecode, and plays them back. The show keeps the current mix, the 16
    memories and the pages' settings (not the UNDO). It runs while the 02R surface shows.
    - **Automix Main (1/7).** The timecode counter, the memory free, and the sizes of the
      current mix and its UNDO. **Offset** plays the mix that much later on the incoming
      timecode. **INT Start Time** is where the internal timecode starts. **Frames** is
      30, 30D, 25 or 24. **Time Reference** is **INT** (Sidecar's own timecode, started by
      PLAY), **MTC** or **MIDI** (MIDI Clock, a quarter note being half a second of the
      mix's time) on the 02R's MIDI input, or SMPTE (Sidecar has no SMPTE input).
      **ENABLE** must be on for anything to run. The **Overwrite** boxes choose what a
      take records: FADER (with the sends), CH ON, PAN, EQ, SURROUND; ENTER twice on one
      leaves it alone on. **Edit Out:** **RET** glides a fader back to what was recorded,
      over 3/7's Time, when you drop the channel out or stop; **END** keeps the fader
      where it stopped to the end of the mix. **ABSOLUTE** replaces what was recorded;
      **RELATIVE** moves it by as much as you move the fader.
    - **The transport,** along the bottom of the first three pages. **REC** makes the
      automix ready to record, and flashes. **PLAY** starts the internal timecode, or with
      MTC or MIDI Clock coming in starts the mix; while the mix plays with REC ready it
      starts a punch-in. **STOP** keeps what was recorded. **ABORT** throws the take away
      (UNDO brings it back). **AUTO REC** records every pass. With MTC or MIDI Clock the
      mix also starts when the timecode starts and stops when it stops.
    - **Recording.** With REC ready, press a channel's **SEL** to arm it; its LED flashes.
      Only the armed channels record, and SEL again drops a channel out. Scene and library
      recalls are recorded whatever is armed. A take replaces what it records over, from
      the moment the channel is armed.
    - **Memory Management (2/7).** The 16 memories, TITLE EDIT for the current mix's title,
      STORE, RECALL and CLEAR (the wheel on them picks the memory), A.CLR, COPY and PASTE
      for a title, INS. and DEL., UNDO, and **NEW**: a new mix that starts with the last
      scene stored or recalled. STORE, RECALL, CLEAR, A.CLR and NEW ask first; a STORE
      that doesn't fit the 480K shows "Memory Full!".
    - **Fader Edit (3/7).** Every fader as a bar. While a pass runs, an armed fader also
      shows what was recorded and an arrow back to it. **MOTOR OFF** keeps the faders
      still during playback; the levels still change. RET's **Time** is 0.0 to 3.0 seconds.
    - **Event Copy (4/7).** Pick the channels and the Parameters (ENTER twice: ONE or
      ALL), an In and an Out Time. **ERASE** deletes, **COPY** and **MOVE** put the events
      at Copy To's time (with one channel picked, on Copy To's channel too), **TRIM** moves
      the faders and sends by some dB, with fades of up to 10 seconds in and out. With
      the Source on a memory, COPY copies from it and MOVE merges it in. UNDO takes the
      last edit back.
    - **Event Edit (5/7 and 6/7).** The scene and library recalls, or the CH ON, PAN or
      FADER moves, as a list. Up and down move through it; the wheel changes the chosen
      event's time (the list sorts itself again), kind, number, channel or value.
      **Selected CH** lists only the selected channel's. DUPLICATE and DELETE; **SYNC**
      goes to the pass's time; **CAPTURE** keeps that time in one of eight addresses,
      **LOCATE** goes to the chosen address and **INSERT** adds an event there.
    - **Time Signature (7/7).** For MIDI Clock: the beats in a bar and the beat's note.

  The MIXING keys:
  - **METER:** every strip.
  - **VIEW:** the channel at a glance, laid out as the console's page.
    - Phase and ATT, PAN (ENTER gangs a pair), MS and the **PAIR** heart.
    - **ROUTING** 1-8 and S.
    - **DELAY** in samples or ms: the cursor picks the unit, ENTER switches it on or off.
    - The meter beside its odd / even neighbour's, and its point (ENTER steps it).
    - The fader as it stands, and the groups A-H (ENTER sets or cancels one).
    - The eight sends: ENTER switches PRE / POST.
    - EQ and DYNAMICS with their ON. ENTER on a curve opens its page; on an effect
      return, ENTER on the effect's name opens its EDIT.

    Its second page (VIEW again, or LIB) is the **CHANNEL LIBRARY**: 64 programs of an
    input strip's settings.
  - **ROUTING:** BUS 1-8, ST, DIRECT.
  - **Ø / ATT, DELAY, PAN.** ENTER on a channel's pan gangs it with its odd / even
    neighbour (dotted lines join them), or ungangs it.
  - **EQ:** its curve, the four bands, HPF and LPF. The second page (EQ again, or LIB)
    is its library.
  - **DYNAMICS:** the type and its values, KEY IN, ST.LINK and IN. The **KEY IN map**
    shows the channel's side, each channel's key source as an icon over its number.
    The wheel changes a channel's source, and ENTER selects that channel (the way to
    a bus's dynamics). LINK under each pair is its ST.LINK. The second page is the
    library.

  **AUX 1-8:** the channel's send level, ON and PRE / POST, and the aux master. AUX 7-8
  also have their effect's EDIT page: its parameters as knobs, with a small picture of
  the effect. After it comes its library.

  **The libraries** (EQ, dynamics, effects, channel) look alike: the programs' list in
  the middle, the one under the list's cursor drawn small beside it, TITLE EDIT, and
  the icons along the bottom. The wheel on **STORE**, **RECALL**, **CLEAR**, **COPY**
  or **PASTE** scrolls the list; ENTER does it to the program chosen. STORE uses TITLE
  EDIT's title; the presets refuse ("Preset is read only!"). **U:**, after the last
  program, is the UNDO: a recall, store or clear keeps what was there in it, so
  recalling U: takes the step back. **INS.** and **DEL.** work at TITLE EDIT's cursor.
  **LIB** (EXIT on the channel library) goes back to the function's first page.

  The cursor keys move between the page's values, the wheel changes the one under the
  cursor, and **ENTER** switches it or does what its icon says. The screen takes touch:
  tap a value to put the cursor on it, drag up or down to turn it. Messages such as
  "Scene 0 is read only!" show over the page for a moment.
- **SELECTED CHANNEL**, for the channel SEL chose:
  - **ROUTING:** 1-8, ST, DIRECT.
  - **AUX:** an aux key picks the send, **SEND LEVEL** turns it, **ON** switches it.
  - **PAN.** On a mono pair, **L/ODD** and **R/EVEN** select the pair's odd or even
    channel; on a stereo channel they pick its side. To gang the pair's pans, hold
    L/ODD and press R/EVEN (or right-click R/EVEN); do it again to ungang. Ganged,
    both LEDs light and the selected channel's flashes.
  - **EQUALIZER:** a band key picks the band for **Q**, **F** and **G**, and **EQ ON**.
- **The monitor column.** **MONO** and **DIM** are the monitor's, **SLATE** and **T/B**
  the talkback paths, and **C-R LEVEL** the monitor level. **SOLO** lights while
  anything is soloed, and a press clears every solo. The source keys are dark:
  Sidecar's monitor follows the solo bus and the main.
- **SCENE MEMORY.** ▲ and ▼ choose a number, STORE stores the console as that scene of the
  show, and RECALL recalls it. If the show has fewer scenes, the ones before it are added
  empty. 00 is the console's initial data: RECALL resets the mix. U, after 96, is the
  UNDO.
- **MIDI.** The 02R's MIDI is its only remote:
  - **Program changes** recall scenes (1-96; 97 is scene 0).
  - **Control changes** follow the 02R preset map: the faders, ON keys, pans and AUX 7
    sends.
  - **SysEx:**
    - parameter changes and requests
    - recall and store of scenes and library programs
    - the fader and encoder remote
  - **Yamaha bulk dumps** of scenes, the tables, the setup and the library programs,
    answered and sent from MIDI 3/5. A recall of a library program over MIDI fills its
    UNDO, as the display's RECALL does.

  The MIDI page sets the channel and each kind's switches; the devices are in the app
  settings (`y02rmidi.input`, `.output`). The parameter changes' addresses and the dumps'
  bytes are Sidecar's layout (the 02R's own aren't published): they come back into
  Sidecar, not into an 02R.

Not there yet:
- the analog controls (gain, pad, phantom power)
- the hardware's settings on DIGITAL I/O and SETUP
- AUTOMIX's SMPTE input, its MIDI Remote events and the preferences MIX UPDATE CONFIRMATION,
  REC RECALL SAFE FADERS, RESTORE LAST EDIT CH and the surround and compact-bulk ones
- MIDI 5/5's remotes other than BUS/AUX MASTER
- soloing a channel from the 02R surface, and the monitor's source keys
- surround panning

The fader steps, part of the Q table, the dynamics' time tables and the effects'
algorithms are Sidecar's reading of the User's Guides, not measured on a console.

## More consoles (0.3)

Each of these consoles has its own surface, and all share the Universal Mixer's core. Choose
one in SETUP > SIDECAR > INTERFACE, or in the start-up picker. Each is a preview: some
pages and details are still missing, and the start-up notice gives a rough completion
figure for each.

### The start-up tile picker

When Sidecar starts it shows every console as a tile, with a picture of its front panel.
Click or tap a tile, or use the arrow keys and Enter. CONTINUE (or Esc) keeps the console
you were last using, with its show. Starting a new console clears the show and its scenes,
so the window says so first. The grid scrolls by wheel or finger when it is long.

![The start-up tile picker](images/console-picker.png)

### WING COMPACT and WING RACK

Both are models of the WING surface (SETUP > SIDECAR > CONSOLE MODEL). The COMPACT has one
12-fader section. The RACK is a front panel in one row: the display, four level encoders, the
four-channel section and its keys.

### 01V

The 01V's surface and LCD are matched to photographs of a real console. It has the EQ,
dynamics, effects, routing, pan, memory, MIDI, SETUP, OPTION and REMOTE pages, with fader
groups, pairs and libraries. Groups and pairs are saved in shows and scenes.

- **Libraries.** Press EQ/ATT or DYNAMICS twice for the library. Programs 1-40 are the
  console's presets (marked R, read only); store your own in 41-80. The EQ library is for the
  4-band EQs only, not CH 17-24's two bands. A recalled dynamics program brings its type with it.
  The libraries are kept with Sidecar's settings, not in the show, like the console's own memory.
- **CH COPY.** VIEW's third page copies one channel's settings onto another, or swaps two:
  pick SOURCE, DESTINATION and a CATEGORY (ALL, EQ, DELAY, DYNAMICS or FADER), then COPY or
  SWAP. It works on CH 1-12, 13/14 and 15/16. A pan only goes between two mono or two stereo
  channels.
- **OMNI OUT delays.** DELAY page 4 has a delay for each OMNI OUT (up to 300 ms), after what
  that OMNI OUT plays. They are saved in shows and scenes.
- **Monitor sources.** On SETUP page 2 you can pick several SOURCE switches at once (STEREO
  OUT, ST CASCADE IN, AUX 1-4, BUS 1-4); the monitor and phones play them all. A solo still
  takes over.
- **STEREO CASCADE.** PAN/ROUT page 4's ON/OFF puts the coaxial DIGITAL IN onto the stereo bus
  (with FLIP, CH 13/14's jacks instead). Saved in shows and scenes.
- **REMOTE.** Page 1 can now put a dynamics parameter on a fader (RATIO, KNEE/HOLD,
  THRESHOLD, ATTACK, G/RANGE or REL/DECAY: whichever the processor's type has in that place).
  Page 2, MMC CONTROL: set the DEVICE No. and six locate times; [ON] 1-6 send rewind, fast
  forward, stop, play, pause and record, and [SEL] 1-6 locate. Page 3, USER DEFINE: each [SOLO],
  [ON] and fader of 1-16 and the master sends its own MIDI string (bytes in hexadecimal, SW for
  the key, FAD for the fader, END to finish), in four banks; while the page shows, a control
  change that arrives is written into the string you picked. The other controls do nothing on
  pages 2 and 3.
- **MIDI.** BULK (MIDI page 4) also sends and requests the libraries' user programs and
  REMOTE's banks and locate points. Library recalls go out over MIDI, and another device can
  recall, store and name library programs.

### SQ-5

The SQ-5's surface and touchscreen with its pages (processing, routing, meters, FX, scenes,
setup, utility and I/O), MIDI and MIDI over TCP.

- **Side chains.** On the Gate and Compressor pages, touch Self Keyed to key the block from
  another input channel (after all that channel's processing), or back to Self Keyed. The key
  under it switches the filter between HPF, BPF and LPF; Freq sets it and Filter In switches it
  in. The meter at the graph's left shows the side chain's level.
- **Direct Out.** Routing's Dir Out page sets the channel's direct out level and, for all
  channels, the source point and whether the direct outs follow the fader, mute, DCA fader, DCA
  mute and mute groups. Patch a channel's direct out on I/O > Outputs, under the mixes.
- **PAFL.** Setup > Audio > PAFL sets where an input's PFL is taken (Post Preamp, Post PEQ, Post
  Compressor, Post Delay/AMM) and a delay of up to 682.6 ms on what you listen to. Its Ext In
  puts a local socket into what you listen to: pick the Ext In Source, set its Gain and Trim and
  touch Ext In to PAFL. You hear it even while you listen to channels; it is saved with the show.
- **Ext In on a mix.** A mix's Preamp page picks the Ext In Source, a socket added straight into
  the mix (a stereo mix takes it and the next one), with the socket's 48V, Pad and Gain, and Trim
  and Polarity for it. The mix's Delay is on the same page.
- **Pad.** The Pad key on a Preamp page takes 20 dB off the socket before its gain; PAD lights in
  the bank view. It is saved with the show and in scenes.
- **Signal generator.** Band-pass noise is noise a third of an octave wide around the
  Frequency.
- **RTA.** Meters > RTA shows the PAFL signal, or a channel you pick as the RTA Source, with its
  settings along the top: Trim, Average and Max/Peak (Slow, Medium, Fast), Max-Off-Peak (the peak
  marks) and LF Damping (the lowest bands settle more slowly). The PEQ page's RTA key opens the
  channel RTA's settings: On/Off, Source (the selected channel or a fixed one, which follows your
  selection while Follow this device is lit), Trim, Opacity, Bar-Line and the same ballistics;
  touch PEQ to go back. These settings are kept with Sidecar's settings, not in the show.
- **Cue List.** On Scenes > Scene Manager, touch Cue List to see the cue list instead of all the
  scenes (the show keeps the choice). Go recalls the picked cue's scene and, with Auto Increment,
  moves on to the next cue; the SoftKeys' Scene Next, Previous and Go follow the cue list too.
  Add New stores the console as a new scene and adds a cue for it after the picked one; Remove
  takes the cue out and leaves the scene; Delete deletes the scene and its cues. Scenes > Cue List
  Editor adds a cue for the scene picked on the left after the cue picked on the right; a new cue
  is numbered between its neighbours (1.10 between 1.00 and 2.00), so the others keep theirs.
  Remove All, touched twice, empties the list. Renumber: touch the first and the last cue of a
  range, set Start at and Increment by, then Apply (it is dim while the numbers would clash with
  other cues; the range moves to where its numbers belong).
- **Scene filters.** Scenes > Global Filter, and a scene's own Recall Filter (on the Scene Manager),
  have the Input/FX, Mix and Other tabs: touch a key to block that kind of setting for that type of
  channel (red) or allow it again. A recall leaves alone what either filter blocks; a red dot marks
  a tab with something blocked, and an F marks a scene with a filter of its own. A scene you add
  on an SQ holds all the mix settings, the input and output patch and the preamps too, as on the
  console (older scenes keep what they recalled before); block what a recall should leave. The PAFL and
  listen settings, the signal generator and the PAFL Ext In's preamp are the show's and are never
  recalled by a scene. The dimmed keys (SoftKeys and the other controls, USB and ME patch) have
  nothing to block in Sidecar's scenes.
- **Channel libraries.** On the Processing overview, press Library: Store New keeps the selected
  channel's processing with its name and colour, Recall brings it back (with the name and colour
  if Name and Colour is lit), Overwrite replaces the chosen item and Delete, touched twice,
  removes it. Input channels and mixes have libraries of their own.
- **Key colours.** A mix key lights blue for an Aux and magenta for a Group; each SoftKey lights
  in the colour of what it does.

### dLive (C3500 and C1500)

Two surfaces with their touchscreens: the C3500 is the default, with the C1500 as another
choice. They have the processing, scenes, meters, I/O, FX and softkeys, MIDI over TCP and
the RackUltra effects.

The Processing screen's **Gate** tab is laid out as the console's: Side Chain Source on the left
(the key, the filter's frequency, In and the HPF, BPF and LPF shapes, with its curve), the gate's
times over its curve with Threshold and Depth beside it, and the gain reduction meter, Library and
In below; the menu at the bottom left changes the gate's model. The **Comp** tab has the model's
controls over Parallel Path (Dry and Wet), SCF (the side chain in place of the model), the gain
reduction meter, Library and In.

The other tabs follow the pictures in the console's guide. **Overview** shows each section in a
panel with a small graph (yellow or blue when in, grey when out); touch one to open it. **Preamp**
has Channel Source (choose Sockets, touch the Socket box, turn the data rotary, then Apply),
Socket Preamp (gain and 48V), Trim with Polarity and its meter, Stereo Image, and ABCD at the right.
**Filter** puts the HPF (frequency, In, slope) and the LPF (frequency, In) under their graph. **Ins A**
and **Ins B** have In, Unassign and the device; Sidecar's inserts are FX units and Dyn8 engines, so
the Operating Level is dimmed. **Delay** shows every input's delay, 32 to a page (on a mix, every
Group's, Aux's, Main's or Matrix's), with the selected strip's in orange. Keys that are dimmed have
nothing behind them in Sidecar.

The **Routing** page shows the selected strip's sends and assignments. For an input: an overview
of every send at the left (a bar a send, green for pre-fade and purple for post-fade, filled when
it's on; a dot a group); touch or drag it, or use the mouse wheel, to bring sends into the
controls beside it, which set each send's level, pan, Pre/Post and On. DCA and Mute Group
assignments are at the right, the Direct Out's level under them (touch its words for Follow Fader,
Follow Mute and Follow All), and the Global Direct Out Source at the top. For a mix: its Source
Point, tabs for the inputs, FX returns and groups that send to it (an overview over a row of
controls) and its own DCAs and mute groups. On a stereo Aux or Matrix, Follow Main Pan opens the
settings for every stereo mix: Follow and Invert each, Set All, then Apply or Discard. Patching
is on the I/O page.

The Scenes page's Scene Manager stores, recalls, locks, copies and pastes scenes. Its other keys:

- **Copy Filter To...** gives the selected scene's recall filter to one other scene, a range of
  them or all of them. Locked scenes keep their own.
- **Embedded Recall** recalls other scenes of the show a while after the selected one (0 to 4
  minutes each). Pick the scene number and the delay, then Add; choose a line and Remove. If you
  recall another scene, or press Undo Go, the embedded recalls still waiting are dropped. An
  embedded recall doesn't start its own scene's embedded recalls, so two scenes can't keep
  recalling each other.
- **Custom MIDI** holds MIDI bytes in hexadecimal (`B0 07 64`) that Sidecar sends from its MIDI
  out each time the scene is recalled, the same as SEND MIDI. The console sends them over MIDI
  over TCP, which Sidecar doesn't do yet.
- Each scene's row shows icons for stored, locked, filtered, crossfade time, embedded recalls
  and last recalled.
- Hold Setup (or right-click) and touch the page for its preferences: Scene Overwrite
  Confirmation, Scene Recall Confirmation, Display Last Recalled, Disable Surface Controls (the
  panel's Prev, Next and GO do nothing), Auto Store (the console goes into the last recalled scene
  before each recall), Track Embedded, Auto Increment and Go on Touch (touching a scene recalls
  it, without asking; the selected scene turns orange). They are kept in Sidecar's settings.
- Hold Reset and press GO to undo the last recall, as Undo Go does.
- The **Cues** side tab, under Modify, puts the cue list keys there instead: the list shown, Edit
  (it opens in the Cue List Editor), Prev Cue and Next Cue, and the selected cue's Surface Recall ID.

**Import** brings scenes in from another show of the same console. Press Select Show, touch the
scenes you want (or use Select All or Select Range), then drag them into Local Scenes. They go
in where you drop them, and the scenes below move down. The console itself doesn't change.

**Update** stores into several scenes at once. Touch the scenes (Range picks a run of them), then
Apply; locked scenes are passed over, and the last recalled scene stays the current one.

- **Scope.** Manual stores the kinds of settings you tick. Auto Tracking stores only what you
  change after touching it: an orange pop-up stays on the screen while it is on, and touching it
  brings you back to Update. Apply or Cancel ends it.
- **Mode.** Absolute puts the console's values into the scenes as they are. Relative moves the
  gains, trims, faders, sends and DCA masters by as much as you moved them: a fader you push up
  3 dB goes up 3 dB in every chosen scene, whatever it was in each. Other settings go in as they
  are. A fader taken to or from -inf goes in as it is, and one that is off in a scene stays off.
  With Manual, Relative takes only what changed since the last recalled scene, so recall one
  first.

**Cue List Editor** makes cue lists: the show's scenes in any order, a scene as often as you like.

- The menu at the top left chooses the list to edit, or adds one (Add New Cue List); Rename,
  Duplicate and Delete work on it.
- Touch scenes on the right (or Select All, Select Range), then drag them into the list on the
  left: they go in where you drop them. Drag a cue to move it. The menu over the scenes shows all
  of them, those not in this list yet, or those in another list.
- Touch cues to choose them, then Indent, Remove or Surface Recall ID. Spacer puts a gap after
  the chosen cue. Renumber numbers the cues 1, 2, 3...; with Auto Number or Auto Indent on, the
  cues you drop in are numbered or indented.
- The Scene Manager's All Scenes menu shows a cue list instead of all the scenes. Next, Prev and
  GO then follow its cues and pass over the spacers.
- Cue lists are saved with the show and follow its scenes: a deleted scene's cues go too.
- A Cue List Recall over MIDI over TCP, on the Surface's port (51328), recalls the cue with that
  Surface Recall ID: the list the Scene Manager shows is looked in first, then the others. The
  Scene Manager shows that list and recalls the cue as GO would.

The right screen's other pages are drawn in the console's style too (on a C1500 they fill the
middle of its one screen):

- **FX.** The FX units run along the top: touch one (the mouse wheel scrolls them). Front Panel
  shows its device's controls either side of a plate with its name; Device changes the device, or
  loads a plug-in, and Bypass passes the signal through. Back Panel says what the unit is used as:
  Unassigned, Insert (choose a channel: Sidecar uses its Insert A) or Mix->Return (choose the mix
  that feeds it); press Apply. View Outputs patches its return onto an FX return channel, Unassign
  unpatches it. Along the bottom: Library and Store New, then for an insert its In, Dry and Wet
  (one Wet/Dry mix behind the two boxes) and its meters, or for a Mix->Return the send's and the
  return's meters, PAFL, Mute and faders; the return's PEQ key opens it on the Processing screen.
- **Ganging.** Sixteen gangs, numbered along the top (yellow when one has members). Choose Ip or
  Mix at the left, touch the members, then the attributes they share (Trim, Filter, Gate, Inserts,
  PEQ, Compressor, Delay, Fader, Mute, Pan, Routing, Direct Out), and press Apply. A strip belongs
  to one gang at most, and a gang of mixes takes one kind of mix. A change on one member goes to
  the others while the dLive surface is up. Gangs are kept in Sidecar's settings, not in the show,
  so scenes don't recall them.
- **Util/Shows.** Memory's Show Manager lists the console's shows (the shows in Sidecar's Library
  folder) with the four templates at the top, FoH, Mon, Surround and FoH LCR+, and the USB shows
  (a folder you choose with Choose USB Folder; the WING library's USB folder is the same one).
  Recall, Store Show, Overwrite, Info, Delete and Rename work on the selected show; the middle keys
  copy one show, or all of them, between the two. A template's Recall lays the mixes out as the
  template has them (the mixes reset, everything else stays); New Show in Sidecar's menu clears the
  rest. Library Manager does the same for presets. Utility's History is Sidecar's event log (Copy
  Logs To USB writes it to the USB folder) and Firmware Sidecar's version; Control's MIDI sets the
  MIDI channel, as MixRack > Network does.
- **Library.** Lib, or Library on a processing tab or the FX page, opens the presets of what you
  are working on: a whole input or mix channel, its gate, PEQ or compressor, or an FX unit. Touch
  one in User (Sidecar's Library folder) or USB, then Recall; Store New keeps what is set now under
  a name, Overwrite replaces the chosen one, Delete moves it to the bin. Sidecar has no factory
  presets.
- **Setup.** Control: Surface Prefs sets the custom rotaries' functions and, on a C3500, Layer Link
  (with both banks linked, a layer key changes both banks). Audio: PAFL (below), SIP (Enable SIP
  solos channels in place, and Solo Safe keeps an input, Group or FX return from being muted), USB
  Audio (Sidecar's USB player and recorder: the transport and the Play and Record folders), I/O
  Port (the audio device: driver, output, input, sample rate and buffer) and Audio Sync (the clock
  is the audio device's). Sidecar: the interface, delay compensation, output protection and gain
  bypass, and Sidecar Setup for Sidecar's own setup page (remote control, the benchmark, Copy
  From). The pages Sidecar has nothing behind (Dimmer, DCA Spills, Metering, Network, Target
  MixRack) are dimmed. Setup lit still makes a SoftKey or rotary key open its assignment.
- **PAFL** (on Setup > Audio and on Listen). Additive Mode on (as before) adds each PAFL to the
  others; off, a PAFL key clears the others. Sel Follows PAFL selects the strip whose PAFL you
  press; Mix Follows Mix PAFL makes a mix's Mix key active when you press its PAFL. Output AFL and
  Input AFL choose AFL or PFL. Delay delays what you hear (both monitor paths), PFL Trim lowers PFL
  against AFL, Ext Ip Talk To PAFL adds a channel or mix to it, and Mains To PAFL chooses the mix you
  hear with no PAFL on and its level.
- **Listen.** On the console, Listen is held and a point of the signal path touched. Here its page
  has the selected strip's points: PAFL, Gate Key and Comp Key (each side chain after its filter);
  the right side shows what is on the PAFL bus. Clear ends them all. Monitor has the headphones
  and the monitor outputs (level, Dim, Mono, Mute, outputs); Sidecar Monitor opens Sidecar's own
  monitor page for the EQ, delay, limiter and talkback.

### DM2000

Its surface and dot-matrix LCD pages, with MIDI. Fader groups and pairs are saved in shows, and
so is the Automix.

- **Delay MIX and FB.GAIN.** An Input Channel's delay mixes the delayed signal with the dry one
  and can feed it back. Push the SELECTED CHANNEL's FB/MIX knob to switch between FB.GAIN and MIX
  (the FB and MIX lamps show which); the Delay pages list both for every channel.
- **Delay scale and gang.** The Delay pages' DELAY SCALE shows each delay in meters, feet, samples,
  beats or frames under the msec value, and you can set it in those units. For beats, set the NOTE
  and BPM beside the scale (a quarter note at 120 BPM is 500 ms). GANG moves a pair's two delays
  together, keeping the difference between them.
- **Pan mode.** The Pan pages' MODE sets how paired channels pan: INDIVIDUAL, GANG (both the same)
  or INV GANG (mirrored, for a stereo width).
- **Vertical pairs.** On a Pair page, PAIR MODE VERTICAL pairs a channel with its counterpart on the
  next layer (1 with 25, 49 with 73). Each half (1-48, 49-96) has its own mode; changing it releases
  that half's pairs. [L] and [R] select the two channels of a pair. The Input Patch pages then show
  the partners side by side (1, 25, 2, 26 and so on).
- **Direct Out PRE EQ.** The Direct Out Destination pages offer PRE EQ, PRE FADER and POST FADER for
  every Input Channel's Direct Out.
- **Control room sources.** CONTROL ROOM 2TR D1-D3 and A1-A2 play the 2TR inputs as they come in;
  ASSIGN 1 and ASSIGN 2 play the Bus Out, Aux Send or Matrix Send chosen on the MONITOR page. STUDIO
  CONTROL ROOM makes the studio monitor follow the control room.
- **Automix.** It records the Input Channels' faders and ON keys, pans, AUX 1-12 sends and their ON
  keys, and EQ (each band's Q, F and G, the HPF and LPF switches, EQ ON), as the OVERWRITE keys
  (FADER, ON, PAN, AUX, AUX ON, EQ) allow; SURROUND records nothing, as Sidecar's DM2000 has no
  surround pan. RUN plays it back, REC records a pass. AUTO-REC records every run; with TOUCH SENSE
  a recording pass changes only the faders you hold, and an ON key, pan, send or EQ value from the moment you
  move it to the end of the pass; the others play their take. Choose TOUCH or LATCH on the AUTOMIX
  page: with LATCH a fader you touch keeps recording until the pass stops. RELATIVE moves the existing
  take up or down by as much as you move the fader, instead of replacing it. RETURN glides a fader you
  let go back to its take over the page's TIME; TAKEOVER keeps recording it until the take meets it.
  Stopping a pass with RETURN on glides the faders still recording back too. With UPDATE TO END on,
  stopping a pass erases what follows of everything still recording, so it stays where you left it
  to the end (with RETURN, after the glide back). ABORT/UNDO aborts a pass, throwing its take away,
  and undoes while stopped. The Automix is saved with the show.
- **Edit Safe.** The AUTOMIX FADER1-48 and FADER49-96 pages show the faders as bars, with arrows while
  you record over a take (down: the fader is above it, up: below). The small button under each bar
  makes the channel safe: it records nothing, but its take still plays and its controls still work.
  Press ENTER twice on a button to make every channel safe (or none, from a safe one), after a
  question. The safes can't change while a pass records.
- **Bulk dumps.** The MIDI BULK page sends (TRANSMIT) or asks for (REQUEST) the scenes (ALL, 1-99 or
  CURRENT, the console now), the current Automix, MIDI SETUP and the program change table. TRANSMIT
  needs MIDI SETUP's bulk Tx on and goes out on the Tx channel; a dump or request comes in with bulk
  Rx on, on the Rx channel, and a request is answered on it. INTERVAL spaces the packets. What a
  DM2000 dump holds isn't published, so these hold Sidecar's own data (its scene files, its Automix,
  its setup) inside the DM2000's dump format: they go back into Sidecar, not into a real DM2000. A
  scene that arrives goes into its number as STORE would, CURRENT onto the console. The libraries,
  banks, CTL TABLE and plug-in cards aren't sent.
- **Locator.** LOCATOR IN and OUT locate the recorder's loop start and end. Press SET first and the next
  IN or OUT stores the current position there instead. PRE locates the in point less the LOCATOR
  page's PREROLL time, POST the out point plus POSTROLL; ROLL BACK goes back by ROLLBACK (all three
  0-99 seconds, 5 at first, kept in the settings). With AUDITION lit, PRE, IN, OUT and POST also start
  playback there. MTR is lit: Sidecar's recorder is the one machine the locator runs.

### PRO2

Its own surface (a first pass): the bays, the channel strip detail areas, outputs, scene keys and
its screen.

- **Aux send modes.** Select an aux send and open its configuration area (the quick access
  button by the gain, or the config section of its fast strip): MODE cycles mix, group and mix
  minus. A group takes each input at its fader's level, with ON alone. In mix minus every input
  is routed when you switch to it; an input's switch, now called minus, takes it out.
- **Stereo pairs.** LINK in the same area pairs an aux send or a matrix with its neighbour (1 with
  2, 3 with 4). A pair is one stereo mix: the odd mix's knob in the mix section becomes the pan,
  the even one's the level, and the pair takes the odd mix's mode. Aux sends 9-16 start as four
  stereo groups on the masters, as the console's Normal (FOH) mode sets them.
- **MCA groups.** Select an aux send or matrix with its output's select key and press MCA: the
  mix bay's faders are that mix's eight MCAs, named as the VCAs. Each adds its level on top of
  the sends of its VCA's members to that mix. Groups and mix minus have no level for it to trim.
- **Direct outputs.** An input's direct MUTE is on the surface; its configuration area has the
  tap-off point (post fade and mute, pre mute before or after the processing), the level (up to
  +10 dB) and dest, the output it goes to. The Patching screen's From section has a Dir. Out tab
  with every input channel's dest; drag a field to choose its output.
- **Channel safes.** Each channel's safes section has six keys: EQ, DYN, MIC, AUTO, MUTE and
  FADER (also in its configuration area on the screen). A safe keeps its part of the channel as
  it is when a scene is recalled: EQ the EQ, the filters and the processing order; DYN the gate
  and compressor; MIC an input's gain, 48V, trim, phase, delay, insert and direct output (level,
  mode and dest), or an output's insert and direct input; MUTE the mute (and the direct
  output's); FADER the fader, pan, ST, MON and SIS, and on an output its trim, delay and mode
  too. AUTO keeps the whole channel. Aux returns have no DYN safe. The safes are saved with the
  show; a RESTORE or a NO GLOB load ignores them.
- **VCA safes and the Hardware Safe screen.** A VCA has two safes, MUTE and FADER, on the VCA
  Groups screen: a recall leaves a safe VCA's mute or level as it is. The Hardware Safe screen
  (home, Automation, Hardware Safe) shows every channel's six safes and the VCAs' two in blocks
  of eight; press a square to switch one. KEY shows which colour is which.
- **30 Hz filter and input zone.** The round 30 key by the gain switches an input channel's or
  aux return's 30 Hz filter, a gentle high pass ahead of everything else on the channel (also in
  its configuration area). An aux return, matrix or master has an input zone switch in its
  configuration area: it is kept with the scenes and by MIC safe, but changes nothing you can
  hear here, as Sidecar has no converter delay for the zones to line up.
- **The GUI menu.** home, top left of the screen, opens the console's menu: Default, the input
  and output banks, VCA Groups, Mute Groups, Graphic EQs, Effects, Automation, Hardware Safe,
  Recall Scope, Store Scope, Console Overview, Monitors and Patching. An option with an arrow
  opens its submenu; options Sidecar hasn't got are dimmed. Press anywhere else to close it.
- **Mute Groups screen.** The six auto-mutes with MUTE and SELECT: SELECT one, then press the
  channels on top to add them to it or take them out.
- **Scene numbers and point scenes.** The Automation screen's cue list numbers its scenes 1.00,
  2.00 and on. Under each scene there is room for nine point scenes (2.10 to 2.90), and under
  each of those nine more (2.11 to 2.19); they are scenes like any other and LAST, NOW and NEXT
  go through them in number order. EXPAND shows the highlighted scene's empty point scenes,
  UNEXPAND hides them again (only while they are all empty). After each scene there is an empty
  row for the next one. Scenes stored on another console take the next whole number.
- **Storing a scene.** store on the surface (or STORE SCENE on the screen) opens the Store Scene
  window. Type a name and notes, then choose: Insert before scene (between the highlighted row
  and the scene before it, as a point scene if need be), Store to empty scene (into the
  highlighted empty row), Store to next scene (into the empty row after it) or Overwrite scene.
  Options that don't fit the highlighted row are greyed; you can highlight another row while the
  window is open. ok (or OK in the window) stores, cancel closes it. Sidecar picks the empty row
  for you when there is one, never Overwrite. Overwrite Safe parameters? stores everything,
  whatever the Store Scope screen leaves out.
- **Scene properties, copy, paste, delete.** EDIT opens the highlighted scene's properties: its
  name and notes (type into them), and Skip. COPY takes the highlighted scene; PASTE puts it
  before the highlighted scene, or into the highlighted empty row. DELETE removes a scene after
  you say OK, but not the scene last recalled or stored.
- **Reorder and rehearsal.** REORDER SCENES, then pick scenes in the Edit column in the order you
  want them, then REORDER SCENES again and OK: the picked scenes move, in that order, to where
  the first one picked was, and the numbers stay where they were. REHEARSAL makes LAST, NOW and
  NEXT miss out the skipped scenes (the Skip arrow turns red); out of a rehearsal a skipped
  scene is recalled as any other.
- **Recall Scope and Store Scope.** home, Automation, Recall Scope (or the RECALL SCOPE key on the
  Automation screen) shows every channel's eight sections (Routing, All, Mic Amp, EQ, Dynamics,
  Bus Sends, Mute, Fader; each type only those it has), the VCAs' All, Mute and Fader, and the
  six effects. A green section is out of scene: a recall leaves it as it is, as a safe would.
  SINGLE selects one section (a linked pair's partner with it), BY CHANNEL TYPE that section on
  every channel of the type, INDV. CHANNEL all of a channel's sections, CONSOLE WIDE that section
  everywhere; ALL and NONE do everything. The selection goes into each scene stored from then on
  (to change a scene's, select and then overwrite it); a recall doesn't change the screen. The
  Store Scope screen works the same way, but what it selects is left out of a store: an
  overwritten scene keeps its own values there, a new one holds none, so its recalls leave them.
  Both selections are saved with the show.
- **Copy and paste.** The status bar's copy takes the selected channel's detail area (the
  configuration, compressor, gate, EQ, the aux or matrix sends, or the fader and master
  routing; in the overview, all of them); paste puts it on the selected channel, as often as
  you like. Right-click copy (or the trackball's right key) for Copy All, paste for Paste To All
  (every other channel of that type). Only channels of the same type take it; names, safes,
  routing and groups are never copied. The paste key shows what it holds.
- **On the Universal Mixer.** A send the PRO2 ignores is dimmed: an input's level and FROM to an
  aux send in group or mix minus mode (ON alone counts), and every send to the even mix of a
  linked pair, which takes the odd one's. The monitor view's SOURCE and DIRECT IN do nothing on a
  PRO2 (its monitors take their sources from the Monitors screen); its DIM, mute, MONO and swap
  keys still work.
- **SIS.** The SIS key in the masters section feeds the channel to left, centre (the mono master)
  and right, over ST and MON. Its mono level knob becomes the image: fully down is ordinary
  stereo panning, fully up full LCR, and half way a centred channel is equal in all three.
- **Solo A and solo B.** There are two solo buses. A channel solos to A; its B key (beside SOLO
  on the screen's fast strip and in the masters area) sends its solo to B. PFL takes the signal
  before the fader, summed to mono; with PFL off you hear it after the fader (AFL). Without ADD
  a new solo cancels the others; with ADD they add up. CLEAR cancels them and is lit while
  anything is soloed. An input's solo always wins: while one is on, the solos of aux sends,
  matrices and masters (and of channels soloed only from their VCA) are held off and come back
  when it ends, and an output can't be soloed at all. In normal mode A and B work as one system,
  sharing A's PFL and ADD. In broadcast mode every channel solos to B, monitor A keeps playing
  the stereo masters, and B has its own PFL, ADD and CLEAR. The surface's solo keys work bus A,
  or bus B while monitor b's C/O is on.
- **The Monitors screen.** home, Monitors (or the monitors key under the screen). Monitors A and
  B each have a fader, meters, left and right MUTE and DIM (20 dB down); a source section (ST,
  the stereo master, MON, the mono master, or EXT, the external input: one at a time; TALK adds
  the talkback input on top); an output section (MON sums left and right 3 dB down, PHS turns
  the right side over, LFT puts the left on both sides, RGT the right, both swap them) with the
  outputs they go to; and a delay of up to 500 ms, shown in ms and m. A monitor's source goes
  quiet while a solo reaches it. The solo system section has the pfl level, afl level and talk
  back knobs (off to +10 dB) and the patches of the talkback input, the PFL and AFL direct
  inputs (an outside solo signal into solo A, heard while A is PFL or AFL to match) and the
  external input. The headphones carry monitor A before its fader, at the phones level; choose
  their outputs in the headphones section. A new PRO2 has monitor A on MONITOR OUT 1-2, B on
  3-4, the headphones on PHONES OUT and the talk output on TALK OUT.
- **On the surface.** The monitor section works monitor A; its C/O (monitor b) moves the fader,
  MUTEs, DIM and meters to B. phones is the headphones' level; its C/O puts it on the monitor
  fader instead.
- **Solo in place (SIP).** The SIP key (under its cover on the surface, or on the Monitors
  screen) asks "Activate SIP ?" first; OK switches it on. While an input channel solos to A,
  every input channel that solos to A and isn't soloed is muted, so the masters carry only the
  solo. Channels set to B, aux returns and channels with their MUTE safe on are left alone, and a
  channel you mute yourself stays muted. A press switches SIP off; the solos stay. SIP is not
  saved with the show.
- **The signal generator and talk.** The generator plays a sine from 50 Hz to 5 kHz, a fixed
  1 kHz (1K) or pink noise (PNK), at a level from off to +10 dB over 0 dBu. OSC (internal)
  puts it on the outputs whose TALK key is on, OSC (external) on the talk output. The talk
  osc/routing keys switch the TALK keys of all outputs (ALL), all aux sends (AUX) or all
  matrices (MTX) at once, once TALK or OSC (internal) is on; INP, the input channels, is not
  built. Switching both TALK and OSC (internal) off clears the outputs' TALK keys. TALK
  (external) also plays on the talk output. The generator's settings are saved with the show,
  its OSC keys are not.

### XENYX Q1202USB

An analog mixer with its panel drawn as the real top view: channels as rows (4 mono with
GAIN, low cut, a one-knob compressor, 3-band EQ, FX, PAN and LEVEL; 4 stereo pairs), then the
main section with the FX send, PHONES and CTRL ROOM, the USB and 2-TRACK keys and +48 V.

The jacks patch. Click MAIN OUT L or R, FX SEND, PHONES, CTRL ROOM L or R or 2-TRACK OUT on
the jack panel for a menu of your interface's outputs; a green ring marks a plugged jack. A port
takes one jack, so plugging one where another was pulls the other out. PHONES is a stereo jack
and takes two ports. 2-TRACK OUT is wired with the USB send, so it may be on several ports at once
(click a ticked port to take it off). The stereo channels' LINE IN jacks and 2-TRACK IN pick your
interface's inputs the same way; with only L plugged a stereo channel is mono. ROUTING shows the
same patch as grids.

The keys work as on the mixer: PHONES and CTRL ROOM play the main mix; USB/2-TR TO PHONES/CTRL RM
adds the 2-track return beside it; FX TO CTRL RM plays the FX send instead of both;
USB/2-TR TO MAIN MIX puts the 2-track on the main mix and mutes what 2-TRACK OUT and the USB send
carry, so a recording can't feed back into itself.

How the compressor, EQ, soft clip and fader laws sound is Sidecar's estimate until a real mixer
is measured. `tools/q1202/MEASURING.md` in the repository is a 40-minute procedure for doing that
with a computer, one cable and the mixer's own USB audio.

### PLUGIN HOST

An insert host for a real console, with its own surface. It has its own chapter, below.

### Console tape

The ProMix 01, 02R and 01V have no name displays. Sidecar shows a strip of tape at each
fader, following the layer. Tap the tape to write the strip's name. The Universal Mixer does the
same: the name tab above each fader is the strip's label, in the strip's colour.

### Remote control of a real X32

Sidecar can drive a real X32 over the network (OSC on UDP port 10023) and mirror it.

1. Put the computer and the X32 on the same network, and find the X32's IP address.
2. Choose the X32 as the console, in the surface or in the Universal Mixer.
3. Press CONNECT in the top bar (the Universal Mixer's header, or the X32 surface's top bar)
   and enter the IP address. Sidecar remembers it.
4. The status reads OFFLINE, CONNECTING, CONNECTED or LOST. DISCONNECT ends the link.

What happens: on connect Sidecar reads the console first and the console wins, so nothing
of yours is pushed to it. After that your changes send only the address you touched, and the
console's changes come back to you. Scene recall is followed too.

What is safe: connecting only reads. Fader, mute, EQ, dynamics and routing changes you make
afterwards go to the real console as if you touched it, so mind the show. While you are
connected, other consoles' blocks and plug-in blocks are not offered, because the real X32
cannot take them. This is new and has not been tested on every X32 setup or every page, so
try it first on a console that is not in use.

## The PLUGIN HOST console (preview)

PLUGIN HOST is Sidecar's own console, not a copy of a maker's. It is an insert host for a
real console: audio comes in from the console's inserts, goes through plug-ins, and goes back
out. It is not a mixer. It has no buses, mains, sends or faders, and it mixes nothing. Each
channel takes one interface input through its own rack of plug-ins to one interface output. A
channel's BYPASS passes its input straight through.

Choose it in the start-up picker or in SETUP > PREFERENCES > INTERFACE. The screen is drawn as a
touchscreen on a rack unit, with eight channel strips under it. Each strip has a SELECT key, a name,
an input meter, a gain-reduction meter, BYPASS and two hot knobs (endless, with LED rings). The
BANK keys move the strips through the channels. To the right are a data wheel, the SCENE keys
(PREV and NEXT cue, GO recalls) and a readout of the selected channel's latency and the CPU.
F10 or a double-click on the screen enlarges it.

![The PLUGIN HOST: the RACK page](images/pluginhost-rack.png)

### 16, 32 or 64 channels

The size is chosen in SYSTEM, in the CHANNELS panel. Tap the new size, then tap it again to
confirm. The channels that stay keep their racks, plug-ins, settings and patch. New channels
come at the end, empty. Channels past the new count go with their racks, and so do the MIDI
mappings that pointed at them. Nothing else is lost.

### RACK

The home page. The selected channel's chain is a row of large tiles in signal order: name,
maker, latency and bypass. Drag a tile to reorder. Tap + to add a plug-in (it opens the BROWSER) or a
built-in block. Hold a tile for its menu: replace, copy, paste, save preset and SAFE.

The plug-in's own window docks on the right of the tiles. PIN keeps it up while you change
channel. A faulty plug-in bypasses only itself. ASSIGN HOT 1 and 2 in the dock's header give the
channel strip's knobs a parameter (see CONTROL).

A plug-in that runs in the sandbox does not dock, because its window belongs to another process. It
shows generic controls and an OPEN key instead.

### OVERVIEW

Every channel as a column of small tiles, so you can see all the racks at once: the channel's number,
name and BYPASS, then a tile for each block with its name, its latency and BYP, FAULT, MISSING
or EMPTY where that applies. A long chain shows "+N MORE". Tap a tile to select that channel
and plug-in and jump to RACK. With 32 or 64 channels the page scrolls sideways.

![OVERVIEW](images/pluginhost-overview.png)

### ROUTING

INPUTS and OUTPUTS are patch grids. In INPUTS the interface's inputs run across and the channels
down. A tap patches one input to a channel, one input per channel. In OUTPUTS the channels run
across and the interface's outputs down. RESET 1:1 puts input N on channel N again, and asks
to be pressed twice.

![ROUTING](images/pluginhost-routing.png)

KEYS is for sidechains. It lists the selected channel's plug-ins that have a sidechain input, and
keys each from any channel's input (before its plug-ins) or its output (after them). A channel
cannot key itself from its own output. The key is saved with the show and the scenes. If the keying
channel is processed after the keyed one, the key arrives one block late.

A plug-in that runs in the sandbox has no sidechain input, so no key is offered for it.

![KEYS: a sidechain from another channel](images/pluginhost-routing-keys.png)

### SCENES

A scene recalls whole racks, not just levels: each plug-in's full state and bypass, the rack's order
and which plug-ins are there, the sidechain keys and the patch. A plug-in the scene lacks is taken
out. One it has is made again.

![SCENES](images/pluginhost-scenes.png)

The list shows each scene's number, name, mode and fade time, with a mark on the active one and the
cued one. A tap cues a scene. RECALL or GO recalls it. STORE NEW, OVERWRITE and DELETE each ask
twice: the key turns to CONFIRM for a few seconds. RENAME opens the on-screen keyboard.

- **SNAP** (the default) applies the plug-ins' states at once.
- **GLIDE** moves a plug-in's continuous parameters from where they are to the scene's values over the
  fade time, then applies the whole state. Stepped parameters, and plug-ins in the sandbox, snap
  at the start. A GLIDE makes one extra copy of each plug-in for as long as it runs.

**SAFE** keeps something out of a recall. The SAFES panel lists every channel and, under it, every
plug-in. A safe channel is left alone completely. A safe plug-in keeps its state, bypass, key and
place, and stays even if the scene lacks it. RESTORE ignores the safes.

### CONTROL

Two ways to put a plug-in under your hands.

**Hot knobs.** Each plug-in has up to two hot parameters. A channel strip's two knobs turn those of the
channel's focused plug-in: the one selected on RACK while that channel is shown, otherwise the first
plug-in in the chain that has any. The ring shows the value and the strip's LCD names the parameter
while you touch the knob. Assign them with ASSIGN HOT 1 and 2 on RACK (tap, then touch a control in
the plug-in), or from the HOT KNOBS panel, which lists the plug-ins' parameters.

**MIDI learn.** MIDI DEVICES switches the MIDI inputs on. Tap LEARN, tap or touch what you want to
control, then move a MIDI control. The target can be a plug-in's parameter, a hot knob, a channel's
SELECT or BYPASS, or the scene PREV, GO and NEXT keys. A control can be absolute, relative
(an endless encoder) or a note that toggles; set it with MODE. One control has one target. MAPPINGS lists them
with DELETE, and CLEAR ALL asks twice. 14-bit controllers are not supported. A plug-in's mappings are saved with
it, so they follow it when the rack is reordered and go with it when it is removed. Scenes leave
the mappings alone.

![CONTROL](images/pluginhost-control.png)

### BROWSER

Every scanned plug-in, with a star for favourites, your own tags and a search (it uses the on-screen
keyboard). ALL, FAVOURITES and RECENT choose the list. A tap on a plug-in adds it to the selected
channel's rack. SCAN opens the plug-in scanner. RESCAN forgets the plug-ins that failed first, then scans
again. The scan report lists what failed and, for this run, why. Favourites, tags and recent belong to
the app, not the show.

![BROWSER](images/pluginhost-browser.png)

### SYSTEM

The audio device, sample rate and buffer, with AUDIO SETTINGS and the BENCHMARK, the channel count (see
above), latency and the CPU guard.

![SYSTEM](images/pluginhost-system.png)

**Latency.** Each channel's latency is the sum of what its plug-ins report. Two modes:

- **AS IS** (the default): each channel has only its own delay.
- **ALIGNED**: every channel is delayed to match the longest, so phase-related sources such as drum mics stay
  together. The OUT / IN key on a channel's row leaves it out. The delay follows changes within a fraction of a
  second, and jumps in one step when it changes.

ALIGNED counts plug-in latency only. It does not count the audio interface's converters or buffer, and it
does not align anything outside Sidecar.

**CPU guard.** Before a plug-in is added, the CPU is compared with a threshold (70 % at first, set with - and +).
Above it, a warning shows on BROWSER and SYSTEM and goes in the event log. It only warns: the plug-in is
added anyway. If you have saved a benchmark, the page uses it too. Without one it suggests running the BENCHMARK.

### What is not tested yet

PLUGIN HOST has been tried with test plug-ins and a pretend MIDI controller, not with real
plug-ins or a real MIDI controller. Try it on a console that is not in use first. The start-up
notice gives its completion figure.

## Multitrack recording

Sidecar records up to 64 tracks and plays up to 64 tracks back into the console, like
a WING with a WING-LIVE card, and edits them in a DAW-style editor.

- **Projects (sessions).** A project is a folder, `Documents/Sidecar/Recordings/<name>/`,
  holding `<name>.ldproj` and the `Audio` folder. Recording into an unsaved project
  creates a dated one. Projects autosave every 30 s; unsaved changes are offered
  back when the project is opened next. The last project reopens at start-up.
  **FILE > Projects folder** in the editor puts new projects (and so their
  recordings) in another folder, on another drive for instance (Choose..., or back to
  the Default); existing projects stay where they are. A chosen folder whose drive
  isn't connected is not created anew: Sidecar asks for another one. If Windows
  can't tell Sidecar where Documents is, the default is the `Documents` folder in
  your user folder; if a project still can't be created there, choose a folder you
  can write to in **FILE > Projects folder**.
- **Recorder screen** (status-bar **LIVE** icon, or MULTI TRANSP > VIEW): the PLAYER
  (armed channels, rate, meters of the armed tracks, the red time, transport with the
  marker keys, free disk and record time left, timeline), the SESSIONS (click to open;
  NAME renames, DELETE moves a session to the trash), the MARKERS (click to jump;
  UPDATE moves the selected one to the position), the tracks (click to arm), and:
  - **RECORD ALL CHANNELS**: a track per input channel, named and coloured like it,
    recording its input port, armed, each on its own playback channels (a channel with no
    input, or one the recorder can't take, such as an FX return or a port the audio
    interface doesn't have, records its pre-fader signal; the event log names them);
  - **VIRTUAL SOUNDCHECK**: each channel's ALT input becomes its track's playback
    channel and those channels go to ALT and into GLOBAL INPUT SELECT ENABLE, so the
    band's recording plays through the console and AUTO INPUT SELECT switches them;
    press again to go back to the live inputs (MAIN);
  - **EDIT** (status bar, header) opens the editor. The knobs move the position and
    the range (START, END).
  - **MODE** (next to the transport) steps PLAY, A->B and LOOP. PLAY plays on. A->B
    plays from the range's start and stops at its end. LOOP plays the range again and
    again. The mode is kept in the project.
  - **SETTINGS** (status bar): **SHOW METERS** shows or hides the meters. **AUTO
    INPUT SELECT** with **[STOP] / [PLAY] / [RECORD] INPUT** (KEEP, MAIN or ALT)
    switches the channels in GLOBAL INPUT SELECT ENABLE that are routed to or from
    the recorder (a playback channel as MAIN or ALT input, or a track recording the
    channel or its input) to MAIN or ALT when the recorder stops, plays or records
    (VIRTUAL SOUNDCHECK sets them up).
    For a virtual soundcheck: STOP and RECORD on MAIN, PLAY on ALT.
  - **Record format** (the header's format key, or FILE > Record format in the
    editor): WAV 32-bit float (the default), WAV / AIFF / FLAC 24-bit, or MP3 320 /
    256 / 192 / 128 kbit/s (MP3 needs 32, 44.1 or 48 kHz). Takes get the format's
    extension (`Audio/CH_1.flac`) and play back like any clip.
- **Editor** (Ctrl+E, EDIT, holding the DAW key; Esc or CONSOLE goes back): the top bar
  (FILE menu, transport, position in min:sec or bars|beats, tempo and time signature
  of the grid, snap OFF / GRID / BARS / BEATS / SECONDS, zoom, follow, undo / redo,
  disk load, dropouts and record time left), the track headers (colour, name, R / M /
  S, record source: hardware input, channel / aux pre or post fader, bus / main /
  matrix post; playback channel, gain, record meter, height; drag the name to reorder,
  right-click for more), the ruler (click to locate, drag to set the loop range,
  markers below it) and the clips.
  - **Clips:** click / shift / ctrl-click / rubber band to select; drag to move (also
    to another track; ctrl-drag copies); drag the edges to trim; drag the handles at
    the top corners for fades (right-click: linear, equal power, S-curve); drag the
    gain line or alt + wheel for clip gain. Moves snap to the grid, clip edges,
    markers and the playhead (hold shift to place freely). Overlapping clips are
    summed, and overlaps get crossfades automatically (FILE menu option).
  - **Import:** FILE > Import or drop files from the desktop (WAV, AIFF, FLAC, MP3...),
    placed at the playhead (or where dropped), on the selected track and the ones
    below. **FILE > Import** chooses what happens to the files:
    - **COPY TO PROJECT** (the default): each file is converted to WAV at the
      project's rate in its Audio folder.
    - **KEEP IN PLACE**: the clips play the files where they are (a sample library on
      another drive, say), nothing is copied. This works for WAV, AIFF and FLAC files
      at the project's rate with one or two channels. Any other file still gets a
      converted copy, and the event log says why for each one ("pad: resampled copy:
      44.1 kHz file in a 48 kHz project"; MP3 and other compressed files get a
      decoded copy).
    - **ASK EACH TIME**: every import asks KEEP IN PLACE or COPY TO PROJECT;
      *Remember my choice* makes that the setting.

    **Multichannel recordings** (more than two channels, such as an X32's X-LIVE or
    a WING's WING-LIVE SD card takes) are split into a mono track per channel,
    "<name> 1", "<name> 2", ..., with either setting (the mono files go into the
    project's Audio folder, at the project's rate). The cards split a long take into
    numbered parts (`00000001.WAV`, `00000002.WAV`, ... in the take's session
    folder): parts with consecutive numbers are joined back into one clip per track,
    named after the folder. Drop the session folder on the editor, choose it with
    **FILE > Import a folder (X32 / WING SD card session)**, or select its WAVs in
    FILE > Import audio. A recording spread over two cards has a session folder on
    each: import one, then the other. The import first checks that the
    project's drive has room for the copies (32-bit float: an hour of 32 channels at
    48 kHz is about 22 GB).

    A referenced file keeps its full path in the project, so Save As to another
    folder keeps it playing. If it goes missing (a drive unplugged, a file moved),
    its clips show **OFFLINE** (hatched red, with the path) and play silence while
    the rest plays on; they play again as soon as the file is back. **FILE > Collect
    files into project** copies every file the clips play from outside the project's
    folder into its Audio folder and points the clips to the copies (the originals
    stay; undoable), so the project folder can be moved or archived on its own.
    Recordings always go into the project's Audio folder, and Sidecar never writes
    to a referenced file.
  - **Export:** FILE > Export tracks renders every track (clip gains, fades, track
    gain) from the start of the timeline into the project's Export folder, as WAV
    (32-bit float, 24, 16), AIFF (24, 16), FLAC (24, 16) or MP3 (320 - 128 kbit/s).
  - **Keys:** space play / stop, R record (again: stop), Home / End, L loop, M marker,
    S split at the playhead (shift+S at the mouse), Delete, Ctrl+Z / Ctrl+Shift+Z,
    Ctrl+D duplicate, Ctrl+X / C / V (paste at the playhead), Ctrl+A, Ctrl+M mute clips,
    arrows nudge (alt: fine; without a selection they move the playhead), Ctrl+arrows
    previous / next marker, up / down select the track, F zoom to fit, + / - zoom,
    Ctrl+wheel zoom, shift+wheel scroll, Ctrl+S / Ctrl+Shift+S / Ctrl+O / Ctrl+I.

## USB recorder / player

The WING's 2/4-track USB recorder and player (manual 8.2), with a folder on the
computer as the "USB stick": `Documents/Sidecar/USB` by default (hold or right-click
the USB key on the screen to choose another folder).

- **Screen** (the status bar's **USB** icon, red while recording, or hold VIEW on the
  monitoring panel), laid out as the console's: the browser on the left (USB | PLAYLIST
  | ADD ALL | FOLDER | RENAME | DELETE | REC PATH; folders, WAV / FLAC / AIFF / MP3 files and playlists; a
  folder's `>` opens it, inside a folder its row at the top goes up a level, a double click plays;
  ADD ALL with no clip selected adds the folder shown, ADD a selected clip),
  the **4-TRACK RECORDER**, the playlist keys and the **4-TRACK PLAYER** with its
  timeline on the right.
- **Recorder:** records the RECORDER output group (four ports, OFF on a new console
  as on the WING; ROUTING > OUTPUTS > group RECORDER taps any strip's output without moving
  its own outputs) to a 2-CH or 4-CH, 16 or 24 bit file `R_YYYYMMDD-HHMMSS.<ext>` in
  the REC PATH folder, at the console's rate. **FORMAT** (a list next to 2-CH | 4-CH)
  picks WAV, FLAC, AIFF or MP3; for MP3 a **BIT RATE** list (128 - 320 kbit/s)
  replaces 16 | 24 bit and the recording has two channels. REC, PAUSE (the file stays
  open), STOP (REC then starts a new file) and NEW FILE (the next file starts on the
  next sample). SETUP > GENERAL > USB HOST SPEED FS limits it to 2 channels at 16 bit,
  as on the console. The format is kept in the app settings.
- **Player:** plays 1- to 4-channel WAV (16/24/32 bit), FLAC, AIFF and MP3 files (a file at another sample
  rate is resampled and its rate chip turns orange) into the **USB PLAYER** source
  group, which channels patch on ROUTING like any input (PLAYER 1-4, with source
  settings). PLAY, PAUSE, STOP, `<` `>`, and the timeline (drag the cursor while
  paused). Choose a clip first (select or double-click it): the files of the browsed folder
  then play one at a time; until then PLAY is off and the player blank, as on the console.
- **Playlists:** CREATE PLAYLIST (or ADD a clip, ADD ALL for a folder), then on the
  PLAYLIST page (its key shows N SONGS while a playlist is open) REPEAT, REMOVE, SKIP (passed over), STOP (stop after the clip; held: all
  clips), UP / DOWN; clips follow each other without a gap. SAVE / OPEN / CLOSE
  PLAYLIST store M3U files in the USB folder.
- **Custom controls:** the USB PLAY/REC functions (PLAY, PAUSE, STOP, PREV, NEXT,
  REC, REC PAUSE, REC STOP, NEW FILE, REPEAT) on any CC key, and **CC BANK 1-16**
  (WING 3.0.6): a CC key that switches the custom controls to a bank.
- **FADER SPILL** on any CC key: spills a DCA, the sources sending to a bus, the
  strips feeding a main, an FX slot's parameters, automix group X or Y, or the selected channel's sends onto the
  left fader section (lit while it shows; pressed again, the section's layer comes
  back). **SD RECORDER** drives the multitrack recorder, which stands in for the WING-LIVE card: STOP, PLAY, RECORD, PAUSE (keeps the position; a recording can't pause), TOGGLE PLAY/STOP, TOGGLE PLAY/PAUSE, ADD / PREV / NEXT MARKER. GPIO needs the console's contacts and stays disabled.

## Shows, scenes and snippets

- A **show** is the file. It holds the console (channels, buses, FX devices and plugins,
  patching, DCAs, mute groups, fader banks) and all of its scenes. Shows saved by this
  version (show format 4) also hold the console's configuration (how many channels,
  buses, mains, matrices, DCAs and mute groups it has) and don't open in Sidecar 0.1.x;
  shows from 0.1.x open as before.
- A **scene** is a console snapshot with a **recall scope**: the sections (Name,
  Routing, Input, Gate, EQ, Dynamics, Inserts, Sends, Fader, DCA/Mute), which strips,
  DCAs, mute groups and FX slots, and the console settings (monitor setup, INPUT
  SELECT, automix enables; with Routing, the sources: their name, GAIN, MUTE,
  polarity, pairing and look, as the WING's SOURCE groups); an optional **fade
  time**, and notes. A fade glides the
  continuous values: channel, aux, bus, main, matrix and DCA faders, pan and width,
  and the send levels and pans (bus, main and matrix sends). Levels move along the
  fader's travel, as a moving fader would (a fade up from -oo is heard from the start),
  pans and widths in a straight line. Everything else (mutes,
  ON keys, send modes, links, routing, processing) is set when the fade starts. Moving
  a fader or knob that is fading (on the surface, the screen, from MIDI, a DAW or a
  WING remote) takes it out of the fade: it stays where you put it while the rest
  carries on. A new recall finishes a running fade first. **Recall-safe** strips and the **GLOBAL safes** (DCAs, mute groups, FX
  slots, sections, console settings, and the **SOURCE** and **OUTPUT** groups) are
  skipped. GLOBAL's SOURCE and OUTPUT tiles (LCL, A, B, C, and CRD, PLAY and OSC for
  sources; dimly lit when only part of a group is safe) protect sources and output
  patches: a safe source keeps its settings and name, a safe output keeps the signal
  that feeds it (a strip, the monitor or an FX SEND). They belong to the console,
  like the strips' SAFE keys: saved with the show and cleared by a new one. Scenes
  saved before sources were recalled leave them alone. **PARTIAL LOAD** recalls a chosen
  scope (**NO GLOB** ignores the safes), **RESTORE** all of the scene, **PARTIAL
  UPDATE** stores a chosen scope into it; both partial keys keep their last scope. Use
  **GO >** and **<** (or `Ctrl+G`) to step through scenes during a show.
- A **snippet** belongs to a scene and recalls only the strips and sections you choose
  (and DCAs, mute groups, FX slots). **REC**, change parameters, **STOP** and **SAVE**:
  the snippet holds exactly the parameters you changed (within REC FOCUS). Fire it by
  hand, or mark it to **fire with its scene**.
- Plugins are saved with their state; a chain with all of its plugins in order, with
  each one's BYP, state, zoom and collapsed state (a single plugin is saved as before,
  so shows without chains still open in earlier versions). Scenes, snippets and FX presets recall a chain's
  states and BYP keys into the same plugins in the same order only, and report a
  slot whose chain differs. In safe mode no plugin is loaded; **Reload with plugins** loads each
  plugin of a chain on its own (one that fails is left out and reported), and a plugin
  that crashes the app while loading is blacklisted, as for single plugins.
- **Presets** are files: an FX slot's device and settings (`.lfx`, loads into any slot)
  and a strip's settings with a scope (`.lchn`, loads onto another strip of the same
  family; UPDATE SCOPE changes what it loads).
- **Files in a show.** As on the WING, a scene can also be a file: a snippet, an audio
  clip, an FX preset or a channel preset. **ADD ITEM TO SHOW** (SHOW tab, or **ADD**
  in the status bar) adds the file selected at INT or USB after the selected scene.
  An FX preset loads into the slot chosen on the FX tab, a channel preset onto the
  selected strip. A scene file comes in as a scene. **SAVE + ADD** on SNIP, FX and
  CHAN saves and adds in one go (on SNAP, SAVE already adds the scene). Recalling the
  scene loads the file: the snippet, the preset, or the clip on the USB player (patch
  the USB PLAYER sources to hear it). The list shows the type (SNIP, WAV, FX, CHAN);
  a renamed one also shows its file's name. The show keeps the snippet and presets;
  a clip stays where it is.
- **STARTUP.** A show, scene and snippet whose names start with `STARTUP` (for
  example `STARTUP_gig.lshow`, `STARTUP.lsnip`) in `Documents/Sidecar/Library/STARTUP`
  load when Sidecar starts: the show first, then the scene and the snippet. WING
  `.show` and `.snap` files work too. Hold SHIFT while Sidecar starts (the WING:
  LIBRARY) or start it with `--no-startup` to skip them.
- Recalling a scene or snippet never creates or destroys channels or plugins, so it
  can't cause a dropout. Built-in FX devices and their settings are recalled.
- Shows from earlier Sidecar versions are converted when they load: channels stay
  channels, aux and group buses become buses, the master becomes Main 1, the gate,
  4-band EQ and compressor become the GATE, WING EQ and COMP models, and each strip's
  plugins move to FX slots on its inserts.

### The WING surface's LIBRARY: snaps are files, a show is a list

On the WING surface's LIBRARY, shows and snaps work as on a WING (manual 5.6):

- **Snaps and snips without a show.** With INT or USB shown in the file list, the SNAP
  tab's keys work on snap files (`.lsnap`) in that folder, and no show is needed:
  - **SAVE** and **SAVE +SCOPE** write the console to a new file there (you name it).
  - **UPDATE** and **PARTIAL UPDATE** store the console into the file selected.
  - **EDIT SCOPE** changes what that file recalls.
  - **LOAD**, **PARTIAL LOAD** (with NO GLOB) and **RESTORE** load it.

  On the SNIP tab, **SAVE** writes the snippet (what REC / STOP recorded, or the REC
  FOCUS) to a snippet file (`.lsnip`) there, and **LOAD** loads the one selected.
- **A show is a list of scenes, not the console.** On the SHOW tab:
  - **CREATE** makes a show file with no scenes in the folder shown at INT or USB.
  - **OPEN** opens the show selected there (or chosen in a file dialog). It takes the
    show's scenes and recalls nothing.
  - **CLOSE** closes the show.

  None of the three changes the console: no reset, no channels lost. The app's own
  **New show** and **Open show** (the menus, the other surfaces) still start or load a
  whole console.
- **The show's scenes are links to snap files.**
  - Once the show has a file, **SAVE** on the SNAP tab with SHOW shown saves the new scene
    as a snap file of its own, in a folder named after the show beside the show file,
    and adds a link to it.
  - **ADD ITEM TO SHOW** with a snap file selected adds a link to that file.
  - **UPDATE**, **PARTIAL UPDATE** and **EDIT SCOPE** on a linked scene also write to its
    file.
  - Saving that file at INT or USB updates the scene in the open show.
  - Opening a show takes each linked scene from its file as the file is now.
  - The show keeps a copy of each scene, used while a file is missing. The scene's name,
    tag, SKIP, LINK, MIDI, fade and snippets belong to the show.

### Scene and snippet files, clips

On the WING, LIBRARY saves single scenes and snippets to a USB stick and loads them
into another show. In Sidecar the "stick" is the INT folder (`Documents/Sidecar/Library`)
or the USB folder of the file list.

- **EXPORT** on the SNAP tab saves the selected scene, with its snippets, as a scene
  file (`.lsnap`) in the folder shown at INT / USB (at SHOW: the INT folder); on the
  SNIP tab it saves the selected snippet as a snippet file (`.lsnip`). You are asked
  for the file name; the scene or snippet in the file takes that name.
- **IMPORT** on the SNAP tab adds the scene file selected at INT / USB (or chosen in a
  file dialog) after the selected scene; on the SNIP tab it adds the snippet file to
  the selected scene. Double-clicking a file in the list imports it too. Importing
  never changes the console: load the scene or snippet when you want it.
- The files are Sidecar's own XML, like show files and presets. They are not the WING's
  `.snap` / `.snip` files; a WING snapshot selected in the list is applied with LOAD (or
  IMPORT WING on the SHOW tab).
  A scene refers to strips by number, so strips the console doesn't have are skipped
  when it is recalled.
- **CLIP** plays an audio clip (WAV, FLAC, AIFF or MP3) selected in the file list at
  INT / USB: PLAY (or double-click the clip), PAUSE (pause / go on) and STOP, with the
  player's meter, time, time left and format chips. The clip plays on the USB player,
  so it comes in on the **USB PLAYER** sources: patch PLAYER 1-4 to channels on
  ROUTING to hear it. The USB RECORDER / PLAYER screen shows and controls the same
  playback (its browser moves to the clip's folder). If a playlist with unsaved
  changes is open, you are asked before the clip replaces it.

## MIDI and DAW remote control

The WING's MIDI remote control and DAW remote control (WING MIDI and DAW
documentation, firmware 1.07+), on the computer's MIDI devices.

- **Ports.** The WING's DIN socket and its USB MIDI ports become MIDI devices of the
  computer: SETUP > REMOTE, under MIDI REMOTE CONTROL, picks an input and an output for DIN and for
  USB (the WING's "MIDI Control" port), SETUP > DAW > DAW PORTS for MIDI DAW 1-3. Where
  the system allows it (Linux, macOS) a port can be the app's own **virtual port**
  ("Sidecar MIDI Control", "Sidecar MIDI DAW 1"...), which other apps then see like a
  connected WING; on Windows use a loopback driver (e.g. loopMIDI). Devices that are
  unplugged come back on their own.
- **MIDI REMOTE CONTROL** (SETUP > REMOTE; each row OFF / DIN / USB, touch its name for
  its MIDI map): **CH CONTROL** faders on MIDI channel 1, mutes on 2, pans on 3 (CC
  12-31 CH 1-20, 44-63 CH 21-40, 70-77 AUX, 78-93 BUS, 94/95 and 102/103 MAIN, 104-111
  MTX), DCA faders on 4, DCA mutes and mute groups on 5, CC 9 requests all values;
  **FX PARAMETER CONTROL** on channels 9-16 (insert on, mix, model, parameters);
  **CUSTOM CONTROLS (RX ONLY)** on channel 6 (encoders of layers 1-16 by CC, keys by
  note); **SYSEX CONTROL** (`F0 00 20 32 57 <cmd> <data> F7`: identity, execute node
  strings like `/ch.1.fdr=-3,mute=1`, dump and describe nodes of the WING tree);
  **EXTERNAL MIDI CONTROL** (where the custom controls' MIDI CC encoders and MIDI CC /
  NOTE / PGM keys, the MIDI CC faders of the layers and the scenes' SEND MIDI send); **SCENE CHANGE** (channel 7: program change, bank for scenes
  past 128); **SHOW CONTROL** (channel 8: scene tags; channel 9: GO, PREV, NEXT, GO
  PREV, GO NEXT); **SCENE MIDI TX** (recalls go out as channel 7 program changes).
  Console changes made anywhere go back out for CH CONTROL and FX PARAMETER CONTROL.
- **DAW remote control** (SETUP > DAW): DAW ENABLE, CONNECTION (USB: up to three units
  on MIDI DAW 1-3; DIN: one), EMULATION **MCU** (Mackie Control, with extenders) or
  **HUI**, CONFIGURATION (CUSTOM CONTROLS ONLY, SINGLE MCU, MCU + EXTENDER, MCU + 2x
  EXTENDER), USE UPPER CC FOR DAW, DISABLE WHEEL DURING PLAY, and PRESET + LOAD (Cubase,
  Live, Logic X, Nuendo, Pro Tools, Reaper, Studio One) for the four DAW layers. Set up
  the DAW as for a WING: a Mackie Control (or HUI) on MIDI DAW 1 and extenders on MIDI
  DAW 2 and 3.
- **DAW mode** (the **DAW** key): the fader sections become the DAW's 24 channels
  (left 1-12, center 13-20, right 21-24) with the DAW's track names, SELECT / SOLO /
  MUTE, meters and motor faders; their layer keys become NAME/VALUE, TRACK, PAN, SEND,
  EQ, PLUG-IN (HUI: SEND A-E), the banks of eight (USER 1 / 2) and single channels
  (◄4 / 4►). The lower custom controls' layer keys become **DAW 1-4** (DAW BUTTONS:
  transport, automation, markers, ... assigned on CC EDIT, its VIEW key opens it); with
  USE UPPER CC FOR DAW the upper part is four channels' V-pots (push on the upper keys,
  REC on the lower ones, UP / DOWN by four, the DAW's two-digit display on the layer
  display). The wheel is the jog wheel, the arrows the DAW's cursor keys.
- **Custom controls:** DAW BUTTONS (the WING's MCU / HUI command list), DAW V-POTS,
  MIDI CC encoders and MIDI CC / NOTE (toggle or push) / PGM CHANGE keys.
- **MIDI CC faders:** VIEW > CONFIG's MIDI CC field picks a MIDI channel and 32 of its
  CCs; drag them into any layer. The fader sends its CC (0-127) on EXTERNAL MIDI
  CONTROL's port; the scribble strip shows the CC, its value and the MIDI channel.
- **SEND MIDI** (LIBRARY > SHOW, for the selected scene): the EDIT MIDI TEXT STRING
  window takes hexadecimal MIDI bytes, with or without separators (`C002`,
  `B0,01,7F`, several messages in a row, SysEx as `F0 ... F7`); `U:` or `D:` before
  the bytes sends them (and what follows) to the USB or DIN port instead of EXTERNAL
  MIDI CONTROL's (that port has to be in use by a MIDI REMOTE CONTROL row). They go
  out each time the scene is recalled (GO, GO NEXT / PREV, by tag, by MIDI; a linked
  scene sends its own after the first), with EXTERNAL MIDI CONTROL on DIN or USB.
  Data that isn't MIDI is refused with the reason.

## WING remote apps and WING files

Sidecar can answer the Behringer WING's network protocols, so WING remote software
can find it and drive the console. This is clean-room work from public documentation
and open-source projects (see below), and it is **experimental**.

- **Turn it on:** SETUP > REMOTE > WING REMOTE > ENABLE. The console name (also
  SETUP > GENERAL > CONSOLE NAME), the ports and which servers run are saved in the
  app settings, and the servers start with the app when enabled. The panel below
  shows what is listening and which clients are connected.
- **Discovery** (UDP 2222) answers `WING?` with the console name, the model, serial
  `SIDECAR0001` and firmware `3.1-...` (Sidecar speaks the WING 3.1 parameter tree).
  The model is the WING's own: `ngc-full` for the full-size console, `wing-bk` for
  the black one (SURFACE FINISH BLACK), `wing-compact` with CONSOLE MODEL COMPACT,
  `wing-rack` with CONSOLE MODEL RACK
  (`/$syscfg/$cnscfg`, which WING Edit reads for its ACTIVE WING MODEL:
  `wing-fullsize`, `wing-bk`, `wing-compact` or `wing-rack`), so WING Edit and Mixing Station show
  the right one. The
  serial and the firmware's `sidecar` tell Sidecar apart.
- **OSC** (UDP 2223): get and set any parameter by path or by `#id`, toggles, node
  lists, node dumps and descriptions, node strings (`/ch.1.fdr=-3,mute=1`), and the
  `/*s`, `/*S` and `/*b` subscriptions (renew every 10 s). Changes from the UI, scene
  recalls and other clients are pushed to the subscribers: unlike the console, which
  serves only the last client to subscribe, Sidecar serves every client that does, so
  two OSC remotes don't take the event stream from each other. Events after a scene
  recall are paced (8 per millisecond) so a phone or tablet doesn't drop them. A slow
  Native client (a tablet on busy Wi-Fi) waits in its own queue and holds up no one
  else. Replies and descriptions are
  formatted as a WING 3.1 formats them (checked against a factory-set console): values
  with the parameter's fixed decimals and kHz notation (`100.2`, `1k50`, `1k0`),
  running times as `0:00`, descriptions such as `lin [-15.0 .. +15.0 dB], 301 steps`,
  `int [0 .. 100 %]`, `list [48000.0, 44100.0]` and `(node)`, and an integer's number
  counted from the bottom of its range (`/ch/1/col` 1 replies `"1" 0.0 0`). Like the
  console, Sidecar keeps a float set over OSC or the Native protocol (or from a
  snapshot) on the nearest of the parameter's steps, so a Q of 1.00 reads back
  0.9979702 and 100 Hz on the TAP EQ 99.68543.
- **WebSocket on the Native port** (experimental): a client that opens TCP 2222 with
  an HTTP upgrade gets the Native protocol in WebSocket messages, for apps that are web
  pages. Only a page served by the device itself may (an app's WebView), never a web
  site in a browser. WING-Q connects this way: enter the computer's address under
  MANUAL if it isn't found.
- **Native protocol** (TCP 2222): node definitions and data, set/get by id, navigation,
  change notifications to every connected client, and meters over UDP: a frame every
  50 ms, as the console, with the levels as Sidecar's meters show them (the full peak
  at once, a 60 dB/s fall, no hold: WING Edit draws the stream's values as they come,
  so the console's stream carries its meters' ballistics). Channel, aux, bus, main and
  matrix meters (V1 and V2), DCAs (the loudest member PRE, after its trim, and after
  its fader), the
  monitor (solo as SPEAKERS, MON 1 = PHONES, MON 2 = SPEAKERS) and FX band gains; the
  WING gate's gain reduction on its 60 dB scale, the other models' on 20 dB. Source,
  output and RTA meters read silence.
- **Comparing with a real WING:** `tools/wing/wing_compare.py` (Python 3.8 or newer,
  nothing to install) reads every parameter from a console over OSC, read-only, and
  reports the differences. With Sidecar's WING REMOTE enabled and a WING on the same
  network: `python3 wing_compare.py discover` lists both (Sidecar answers with serial
  `SIDECAR0001`), then `python3 wing_compare.py compare WING_IP SIDECAR_IP` writes
  `wing.json`, `sidecar.json` and `report.md` to a new `wing_compare-...` folder. The
  report lists the parameters only one side has and every value, type, range and
  choice that differs, per top-level node. Initialize both consoles (or load the same
  show) first; `dump` and `diff` run the two steps separately.
- **Comparing the sound with a real WING:** `tools/wing/audio_compare` (Python 3.8+ with
  numpy and scipy) writes test signals to play on the WING's USB player, a test plan
  (EQ, filters, gate, compressor and other dynamics models, FX) with the settings for
  channel 1, and reports, from the WING's USB recordings, how Sidecar's processing of
  the same signals differs: frequency and phase response, distortion, static curves,
  attack and release, reverb decay, delay echoes. Sidecar's side is rendered offline
  by its engine (`cargo run --release -p livedaw-wing --example render`). See the
  kit's README for the steps.
- **What is tested:** libwing's own clients (`wingprop`, `wingmon`, `wingdrive`'s
  test battery and model capture, its OSC client), and every OSC path the Bitfocus
  Companion WING module builds that exists in the 3.1 tree. Testers use **Mixing
  Station** with it; **WING Copilot has not been tried**, so it may not work.
- **WING Edit 3.3.4** (Behringer's desktop editor) was tested against Sidecar on both
  console models. What works: discovery (SETUP > CONNECT > RESCAN, or MANUAL IP
  ADDRESS), CONNECT, SYNCHRONIZE in both directions (MIXER -> PC reads the whole
  console; PC -> MIXER writes it back and changes nothing that was read), the ACTIVE
  WING MODEL (`wing-fullsize` / `wing-compact`, also when CONSOLE MODEL is switched
  while connected), and live control both ways: faders, mutes, names, colours and
  icons (with LINK CUSTOMIZATION TO SOURCE on, the channel shows its source's), the
  GATE / EQ / DYNAMICS models and their parameters, the FX rack (models in the
  premium slots 1-8 and standard slots 9-16, parameters, FX MIX) and the inserts (INS
  1 / INS 2 take an FX slot, and the engine runs it there). An FX slot hosting a
  plugin shows as an **EXTERNAL** effect; choosing another model for it in WING Edit
  is refused and WING Edit is told the slot is still EXT (load and remove plugins on
  Sidecar's EFFECTS screen). Choosing EXTERNAL for another slot in WING Edit makes it
  an outboard insert, and WING Edit's EXTERNAL EFFECT editor drives it: TRIM, FX MODE,
  LATENCY, the RETURN source window, and SEND shows the outputs patched to its FX SEND. Limits: WING Edit 3.3.4 knows a few hundred parameters
  of firmware newer than 3.1 (a monitor level, StageConnect source settings, a surface
  block); Sidecar ignores them, as a 3.1 console would. LOCAL OUT n and AES50 A n are
  one port in Sidecar, so a WING Edit file made on a real WING that patches them
  differently ends up with A n's patch after PC -> MIXER.
- **What maps:** every parameter of the WING 3.1 tree but one answers (79,325 of
  79,326, counting every processing model's parameters and every custom control
  mode's function nodes). 73,812 of them (93.0 %) drive the engine or the show, 89
  are Sidecar's SETUP settings, and the 5,424 Sidecar has no equivalent for answer what a factory-initialized WING answers (see below). Driving the engine: channels, aux, buses, mains
  and matrices (name, colour, icon, input and ALT patch, INPUT SELECT with `srcauto`, trim, filters, gate, EQ and
  dynamics models with all their parameters, inserts, fader, mute, pan, width, sends,
  main sends, solo, TAP WIDTH and TAP EQ, every bus's sends to the other buses, the
  matrices' `dir/in`), DCAs (with their SOLO BUS), mute groups, the FX rack, output
  routing (LOCAL OUT is A 1-8, as on ROUTING; any input group's source too), the
  USER SIGNAL group (`/io/in/USR/1-56`: the source settings and `user/grp`, `in`,
  `lr`, `tap`), the USB recorder's RECORDER ports
  (`/io/out/REC/1-4`: any bus, main, matrix or source), the sources of the LOCAL IN
  (the same ports as AES50 A), AES50 A/B/C, WING-LIVE card and USB player (`PLAY`)
  groups (name, colour, icon, gain, mute, polarity, +48V, mode, mute-group tags),
  the buses, mains and matrices as sources (`/io/in/$BUS`, `$MAIN`, `$MTX`: name,
  colour, icon, tags, read only), the oscillator (the OSC
  group: its sources and `osc/mode`, `lvl`, `f`), SOLO MODE, the solo bus,
  MUTEGROUP/SIP OVERRIDE and SOURCE SOLO, talkback, both monitor paths (`/cfg/mon`:
  source, levels, DIM, PFL DIM, BAND SOLO, DIRECT IN, EQ, PAN, WIDTH, INVERT, DELAY,
  LIMITER), the RTA settings and other console settings. Clients can also use
  LISTEN (BAND SOLO, KEY SOLO and XOVER SOLO: `eq/$solo`, `$solobd`, `gatesc/$solo`,
  `dynsc/$solo`, `dynxo/$solo`), see the inserts' state (`$stat`) and which strip
  uses each FX slot (`/fx/N/$a_chn`, `$a_pos`), set a channel's source GAIN and
  +48V from the channel (`in/set/$g`, `$vph`), and recall scenes (`/$ctl/lib`:
  `$actionidx` with GO, GO NEXT, GO PREV, GO TAG; PREV / NEXT move the selection;
  `$active`, `$activeid` (the scene's tag) and `$actshow` show the current scene and
  show). They also drive the matrix sends' PAN LINK (`send/MXn/plink`), a strip's
  MUTEGROUP/SIP OVERRIDE state (`$muteovr`), a DCA's icon and scribble strip light,
  the USB recorder and player (`/rec`, `/play`: REC, PAUSE, STOP, NEW FILE, PLAY,
  NEXT, PREV, PLAYFILE with `$playfile` relative to the USB folder, the position,
  REPEAT, REC PATH and the recording format; state, file, time and the clip's format
  read back) and the recall safes (`/$ctl/safes`: `ch`, `aux`, `bus`, `main`, `mtx`
  are the strips' SAFE keys, `dca`, `mute`, `fx` the GLOBAL safes, `source/LCL`,
  `A`, `B`, `C`, `CRD`, `PLAY`, `OSC` and `output/LCL`, `A`, `B`, `C` the safe
  sources and outputs; in the console's format, a `+` or a space per item, as `+ +`
  for 1 and 3; lists such as `1,3,5-8` are taken too). The EXTERNAL effect is the
  outboard insert: selecting `EXT` as an FX slot's `mdl` makes it one, its
  `egrp` / `ein` (RETURN), `emode` (FX MODE), `lat` (LATENCY) and `trim` drive it, and
  an output patched to `SEND` n (`/io/out/../grp`, `in`) carries FX slot (n+1)/2's
  send; WING Edit's EXTERNAL EFFECT editor works on it. A slot holding a plugin
  reads as EXT too, and a remote can't replace its plugin. SETUP's options are
  Sidecar's settings, both ways: METERING's taps
  (`/cfg/mtr/mtrpage`, `mtrsfc`: one setting per strip type for both), MAIN METER
  (`/cfg/mtr/mainmtr`: every source) and MAIN METER TAP,
  the GENERAL, SURFACE and SOLO SYSTEM options (`/$ctl/cfg`, `/$ctl/$globals`:
  confirm load, wheel, touch fader select and resolution, fader speed, SOF button,
  frame and mode, autoselect, user layer link, DCA spill, solo exclusive and
  follows, the brightness tiles, the time and date format, SHOW METER PAGE WHEN
  LOCKED...), the surface lock's string (`/$ctl/$stat/cnslock`, read only), MIDI REMOTE CONTROL
  (`/$ctl/midi`) and DAW (`/$ctl/daw`: enable, connection, emulation, upper CC,
  wheel, preset) and the rows of features Sidecar doesn't have (MOUSE DISABLES
  TOUCH, the OSC and TCP remote locks), which are only kept. `/$globals/clkrate` is the audio device's rate. Not mapped:
  DAW CONFIGURATION (`/$ctl/daw/config`), whose 3.1 choices (CC, MSTR) can't show
  Sidecar's MCU with extenders. The fader sections' layers (`/$ctl/layer/L`, `C`, `R`) and the custom
  controls (`/$ctl/user`) are the show's, both ways: clients select layer keys
  (`sel`), spill (`spidx`: DCA, FX, a bus's sources, a matrix's, a main's, automix X
  / Y), scroll the
  shown layer (`ofs`), name the USER keys' user layers and assign faders (`type`,
  `i`, `dst`: channels, buses, DCAs, sends, FX parameters, MIDI CCs; a default key
  becomes an edited key as on VIEW > CONFIG), and set each custom control's
  functions (`mode`) with their targets and options (the mode's own nodes, as WING
  Edit's CC EDIT sets them: `ch`, `fx` / `par`, `other` / `CCBK`, `area` / `bank`,
  `pg`, `tgt`, `btn`, `send`, `mgrp`, `dca`, `tag`, `action`, `usbpr`, MIDI `ch` /
  `cc` / `note`, `enc`), name and colour and the CC layer (`sel`); `$fname` reads
  each function's name as the console writes it ("|1 MUTE", "|DAW STOP"); the console's
  changes show to clients within a tenth of a second. As on the console, a
  layer's slots are fixed: OFF blanks a slot, and a fader assigned past the end
  leaves blank slots before it. Only the shown layer has a scroll position, and a new
  function starts at its first target. The encoding of fader assignments is an
  educated guess. What Sidecar has no equivalent for
  (the cards, the console's hardware, network and status, the other WING models'
  layers, the 4-Channel and button section modes, the input groups Sidecar doesn't
  have (AUX, AES, SC, USB, MOD, USR), a DCA's monitor bus, a channel's TAP SOLO,
  the player's song tags, the safes of source and output groups Sidecar doesn't have, bus-to-bus sends
  the engine doesn't have, ...) starts at the factory-initialized WING's value
  (`livedaw-wing/data/wing_factory.tsv`) and is remembered so clients can read back
  what they wrote (read-only ones as the WING marks them), but does nothing.
  `cargo run -p livedaw-wing --example wing_coverage` prints the full report.
- **Files:** as on the WING, select a WING snapshot (`.snap`) at INT or USB on LIBRARY >
  SNAP and press **LOAD** (or double-click it) to apply it to the console. LIBRARY > SHOW
  > **IMPORT WING** does the same from a file dialog, or adds a WING show's (`.show`)
  snapshots as scenes. The log lists
  what could not be applied. Sidecar's ports are the AES50 blocks (LCL n is A n), and
  the WING's LOCAL, AUX, StageConnect, USB, MOD and AES/EBU inputs land on the port of
  the same number: when a snapshot patches two inputs that land on one port (A 1 and
  LOCAL 1, say), the second moves to a free AES50 B / C port with its source settings,
  its patches follow, and the log lists it (*Moved: LCL 1 (VOZ 1) shared LCL 1 with
  A 1 (KICK): now B 7*). **EXPORT WING** writes the console as a
  WING snapshot (experimental: its format follows snapshots saved by WING consoles on
  firmware 2.1 and 3.1, and it reads back into Sidecar, but it has not been loaded
  into a WING or WING Edit).
- Sources: Patrick-Gilles Maillot's *WING Remote Protocols* document, libwing (its
  parameter map is compiled into the app), the Companion WING module, and snapshot and
  show files that WING users have published.

Testing against libwing: `tools/wing/libwing_tools.sh DIR` builds its clients, then
`LIBWING_TOOLS=DIR/tools/target/release cargo test -p livedaw-wing --test libwing`.
`cargo run -p livedaw-wing --example wing_emulator` runs the protocols without the app.

## Web remote

Any browser on the local network (a tablet, a phone, another computer) can show
Sidecar's window and control it: the page shows exactly what the window shows, and
clicks, drags, the wheel and keys in the page act on Sidecar as if done here.

- **Turn it on:** SETUP > REMOTE > WEB REMOTE > ENABLE (off by default). **PORT** is
  8080 unless changed (touch the box). The column beside HA REMOTE lists the addresses
  to open, such as `http://192.168.1.20:8080`, and how many browsers are watching. The
  settings are saved in the app settings and the server starts with the app when enabled.
- **PIN:** touch the PIN box and enter 4 to 8 digits (empty: no PIN). The page asks for
  it before it shows anything; the PIN is checked by Sidecar, and wrong guesses lock the
  address out for a while (3 tries, then 5 s, doubling up to 5 minutes; 20 wrong PINs
  a minute from anywhere lock everybody out for a minute). Without a PIN anybody on the
  network can control the console.
- **VIEW ONLY:** browsers watch, their input is ignored.
- **In the page:** the screen is fitted to the browser window. A mouse works as here
  (right-click, double-click, wheel); keys go to Sidecar while the screen has the focus
  (the browser keeps F5, F11, F12 and its Ctrl+R, L, T, W, N, Q). On a touch screen one
  finger is the mouse (a press waits 90 ms, or until the finger moves, so that a second
  finger can still start a pinch); two fingers pinch and pan the page's view, and
  Ctrl+wheel (a trackpad pinch) zooms it. **FIT** shows the whole screen again,
  **RIGHT** makes the next touch a right-click, **FULL** fills the screen. The bar shows
  the frames and kilobytes per second and the round trip. The page reconnects by itself.
- **Limits:** one shared view: the page follows what the window shows and every browser
  sees the same. Menus and alerts over the window are shown; other windows (plugin
  editors, the scope, file choosers) are not. A browser's press moves this computer's
  mouse pointer there (menus open at the pointer); the last input wins when someone
  works here and in a browser at once. Up to 8 browsers at a time, at up to 30 frames a
  second: only what changed is sent (64-pixel tiles, PNG, JPEG for busy pictures), so a
  still screen costs nothing and a moving fader some 100-200 KB/s. The page is plain
  HTTP: use it on a network you trust. Nothing but the screen is served.

## Drivers and performance

- **Audio drivers:** ASIO and WASAPI on Windows, CoreAudio on macOS, ALSA and JACK on Linux.
- Strips are processed in parallel on a pool of realtime worker threads. A full
  40-channel console with gates, EQs, dynamics and 16 bus sends per channel takes about
  0.45 ms of a 2.7 ms block (48 kHz, 128 samples) in the test suite.
- **Unused channels are free:** a channel with no input patched skips its DSP, so a big
  console only costs CPU for the channels you use.

## Stability

Live sound gets no second take, so stability is designed in at every layer:

| Layer | Protection |
|---|---|
| Audio thread | No allocations, locks or file I/O. Denormals are flushed. Channel/bus/plugin changes are lock-free swaps with deferred deletion. |
| Plugins | A plugin that outputs NaN/Inf or throws is **auto-bypassed on the spot**. Its input passes through, and the FX slot is flagged. In a plugin chain of two or more only that plugin is bypassed (the rest keeps running) and the event log names it. Two inserts on one slot never run it concurrently. Per-slot CPU is measured. |
| Plugin scanning | Scans run **in a separate process**, so a plugin that crashes during a scan only kills the scanner. |
| Plugin loading | The plugin being loaded is recorded on disk first. If it crashes the app, it's blacklisted on the next start. |
| Plugin sandbox (experimental) | With **SETUP > SIDECAR > PLUGINS > RUN PLUGINS IN SANDBOX** on, each plugin loaded afterwards runs in its own helper process (see below): a plugin that crashes or hangs only takes its helper down. Its FX slot is bypassed, the event log says so, and the console keeps running. |
| Strips | Every strip checks its own output. NaN/Inf is silenced and the DSP reset before it can poison a bus. |
| Outputs | A brick-wall **safety clip** (adjustable ceiling) protects the amplifiers and speakers. |
| Device | A **watchdog** reopens the audio device if it errors, disappears or stops calling back. Retries back off. |
| Crashes | The show is autosaved every 30 s. After an unclean exit, the app restarts in **safe mode** (console restored without plugins) and offers to reload the plugins. |
| Files | Show files are written atomically (temp file, verify, rename) with a `.bak` of the previous version. A corrupt file falls back to the backup. |
| Shutdown | SIGTERM/SIGINT quit cleanly (state saved), so OS shutdowns aren't mistaken for crashes. |
| Testing | Unit, integration (real LV2 plugins) and multi-threaded stress tests run under AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer in CI. |

The **UTILITY** screen shows device health, xruns, DSP load, fault counters and an event log.

### Plugin sandbox (experimental)

**SETUP > SIDECAR > PLUGINS > RUN PLUGINS IN SANDBOX** (off by default) runs every plugin you
load from then on in its own helper process (`SidecarPluginHost`, installed with
Sidecar). Plugins already loaded keep running where they are until you load them
again (or reload the show); shows store only the plugin and its state, so they open
either way. Each plugin of a chain is sandboxed on its own (it may mix with plugins
running in-process, depending on when each was loaded).

- **Faults:** if the plugin crashes, or doesn't deliver a block in time, its FX slot is
  bypassed on the spot (the dry signal passes; the slot shows FAULT - BYPASSED) and
  the event log says what happened. In a chain of two or more only that plugin is
  bypassed, and CLEAR in its header runs it again. Sidecar restarts the helper with the plugin's last
  known state (from the last show save, or at most 10 s old); the slot stays bypassed
  until you clear the fault (EFFECTS, UTILITY). A plugin that fails three times in a
  minute stays off until you load it again.
- **Latency:** the sandbox adds one audio block (the buffer size, e.g. 128 samples) on
  top of the plugin's own latency (per sandboxed plugin of a chain). The plugin reports the sum, so delay compensation
  lines the other paths up with it and FX MIX delays its dry signal to match, as for
  any plugin with latency (EFFECTS and SETUP > SIDECAR > PLUGINS show it). The insert's own
  strip still comes that much later through the uncompensated paths (solo, monitoring,
  direct outs, recorder taps), and while the slot is bypassed after a fault the
  console is realigned without it.
- **Editor:** opening the plugin shows a Sidecar window with SHOW PLUGIN WINDOW and
  generic controls for its parameters; the plugin's own editor opens in a separate
  window of the helper. If it can't open (no display, or the plugin refuses), the
  window says so and the generic controls still work.
- **State and automation:** saving and loading shows, scenes that recall plugin state
  and parameter changes from Sidecar all go through the sandbox. Plugins run in stereo
  and take no MIDI, as in-process.
- Each sandboxed plugin is a process of its own, and every block makes a round trip
  to it, so the sandbox costs some memory and CPU per plugin. Restarting a helper
  briefly holds up the screens while the plugin reloads.

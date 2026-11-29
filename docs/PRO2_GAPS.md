# PRO2: what Sidecar has and hasn't, against the manual

An audit of the Midas PRO2 emulation against the PRO2 Live Audio System Owner's Manual
(DOC02-DL2 Issue A, October 2011; kept outside the repository, see
`Sidecar-reference/midas-pro/SOURCES.md`). Page numbers are the manual's printed ones. Written
in our own words, November 2026, the way `WING_GAPS.md` audits the WING.

Status words:

- **Complete**: there and working as described.
- **Partial**: there, but something is missing (it says what).
- **Drawn only**: on the surface or screen, but does nothing yet.
- **Missing**: not there, and it could be built without new hardware.
- **Impossible here**: needs hardware a computer doesn't have.

"Sidecar's reading" marks a place where the manual leaves something open.

## The short version

The PRO2's channel strips, mixes, groups, effects and GEQs are there and work; its
automation, its GUI screens beyond the main ones and some surface keys are thinner.

Built by this audit:

| Page | What | Before | Now |
| --- | --- | --- | --- |
| pp.174-175, 430 | VCAs' MUTE and FADER safes | Missing | A recall leaves a safe VCA's mute or level; saved with the show; on the VCA Groups and Hardware Safe screens |
| pp.174-175 | Hardware Safe screen | Missing | Every channel's six safes and the VCAs' two, in blocks of eight, with the Key window |
| pp.70, 246 | 30 Hz filter | Drawn only | A 12 dB/oct high pass at 30 Hz ahead of an input channel's or aux return's processing; the surface key, the configuration area; recalled, kept by MIC safe |
| p.219, Appendix H | Input zone | Missing | An aux return's, matrix's or master's switch: recalled, kept by MIC safe (a setting only, see 29) |
| pp.42, 283-286 | GUI menu | home went to the default display | home opens the menu and its submenus; what Sidecar hasn't got is dimmed |
| pp.147-149 | Mute Groups screen | Missing | The six auto-mutes: MUTE, SELECT, and the selected one's members by a press |
| pp.168-169 | Edit Scene Properties, DELETE | Missing | EDIT shows the highlighted scene's name and notes and switches its Skip; DELETE asks, then removes it |

Built in the second round (November 2026):

| Page | What | Before | Now |
| --- | --- | --- | --- |
| pp.165-167, 320-321 | Scene numbers, point scenes, EXPAND, UNEXPAND | Missing | Each scene has a number (2.00; point scenes 2.10 and 2.11); EXPAND shows a scene's empty point scenes, UNEXPAND hides them while they are empty; saved with the show |
| pp.84-85, 170 | Store Scene window | Missing | Name and notes, Insert before / Store to empty / Store to next / Overwrite (greyed when they don't fit), Overwrite Safe parameters?, OK and CANCEL on the surface and screen |
| p.169 | COPY, PASTE | Missing | A scene copied, pasted before the highlighted scene or into an empty row |
| p.170 | REORDER SCENES | Missing | Scenes picked in the Edit column in order, moved where the first was, after OK |
| p.173 | REHEARSAL | Missing | Skipped scenes missed out by LAST, NOW and NEXT only in a rehearsal |
| p.168 | Editing a scene's name and notes | Missing | Typed into the Edit Scene Properties window |
| pp.177-183, Appendix F | Recall Scope and Store Scope screens | Missing | Every channel's eight sections, the VCAs' three, the six effects; SINGLE, BY CHANNEL TYPE, INDV. CHANNEL, CONSOLE WIDE, ALL, NONE, KEY; saved with the show and in each scene; the recall and the store use them |
| pp.87, 151, Appendix I | Copy and paste of channels | Drawn only | The detail area or Copy All, onto the selected channel or Paste To All, by channel type |

Built in the third round (November 2026):

| Page | What | Before | Now |
| --- | --- | --- | --- |
| pp.103-105, 114-115 | Solo A and solo B | One solo bus | Two: each strip's B (the fast strip's and the masters area's) sends its solo to B; PFL (mono) and AFL at the pfl and afl levels; ADD, CLEAR; the hierarchy (an input's solo holds off the outputs' and the VCA-only ones; an output can't solo while an input does); normal mode (A and B one system, A's switches) and broadcast (every channel to B, A on the stereo masters, B's own switches). The strips' B is saved with the show, not in a scene (Appendix F) |
| pp.109-115 | Monitors A and B, the Monitors screen | Partial; no screen | Each monitor's fader, meters, MUTE left and right, DIM; source ST, MON, EXT (cut while a solo reaches it) and TALK; output MON, PHS, LFT, RGT and its outputs; delay 0-500 ms in ms and m. Monitor b's C/O on the surface. Saved with the show, not in a scene (p.109) |
| pp.104, 115, 55-56 | The solo system | Missing | pfl level, afl level and talk back knobs; the talkback input, the PFL and AFL direct inputs into solo A, the external input |
| p.113 | The headphones | The PHONES knob was the second path's level | Monitor A before its fader at the phones level, with phones C/O to the fader; their own outputs (PHONES OUT) |
| pp.104-105, 112-113 | SIP | Drawn only | "Activate SIP ?", then the input channels soloing to A and not soloed are muted (not those set to B, aux returns, or MUTE safe ones; a channel's own mute stays); off at a press. Not saved (Sidecar's reading) |
| p.116 | Signal generator | Drawn only | Sine 50 Hz to 5 kHz, 1K, pink noise (PNK), level off to +10 dB over 0 dBu; OSC (internal) onto the outputs whose TALK is on, OSC (external) onto the talk output (TALK OUT) |
| p.117 | Talk osc/routing | Missing | ALL, AUX, MTX switch the outputs' TALK while TALK or OSC (internal) is on; both off cancels the routing. INP drawn only |
| pp.118, 53 | TALK (external) | Its own engine path only | Also on the talk output, with the generator |

Still missing, most used first:

1. **Events and crossfade groups** (pp.185-198), with a scene's lock and its crossfade times, and
   the **Show Editor** (p.86, copying through scenes).
2. **Scene 0**, the safe scene (p.165), the cue list's zoom and Show window (pp.168, 171), the
   scope screens' bus select window (p.182), the Automate Patching and global Overwrite Safe
   parameters preferences (pp.170-171).
3. **The naming, group and effects sheets** (p.213), **Preset Manager** (pp.199-202), with the
   scope screens' STORE PRESET and LOAD PRESET.
4. **The other solos**: an input's direct output solo and solo B, an output's direct input solo B,
   side chain listen as a solo (Appendix H lists them; the hierarchy, p.105), the latch-or-hold
   SOLO key (p.103), and the talk osc/routing INP switch.
5. **Surround panning** (pp.89, 100-101).
6. The other drawn-only keys: STRIP TALK, SC MENU, TAP, ENTER, FADERS TO STRIP, the talk mic's
   gain and limiter; the talk mic's own input (the Mon. tab's Talk Input Source: Sidecar's talk
   takes a channel).

## Working with the GUI (pp.37-42)

| Item | Status | Notes |
| --- | --- | --- |
| Screen layout: status bar, main area, detail area | Complete | |
| home and the GUI menu (p.42, pp.283-286) | Partial | The menu and submenus open on a press (the console opens a submenu as the pointer reaches its arrow: Sidecar's reading for touch); options for screens Sidecar hasn't got are dimmed |
| Back and forward arrows | Drawn only | |
| Copy and paste buttons | Complete | See "Copy and paste"; their right-click menus open with a right-click or the trackball's right key |
| Trackball and its keys, a cursor on the screen | Complete | The right key is a right-click |
| Text editing with a USB keyboard | Partial | The Store Scene and Edit Scene Properties windows' name and notes take the computer's keyboard; other names come from Sidecar's own dialogs |

## Navigation (pp.43-46)

| Item | Status | Notes |
| --- | --- | --- |
| Bays, banks, SCROLL, INPUT / OUTPUT | Complete | |
| FLIP, EXTEND, mix bay VCA / OUTPUT / GEQ / MCA | Complete | |
| VCA and POP unfolding, area B | Complete | POP groups are kept in the app's settings (the engine has none) |
| FADERS TO STRIP, ENTER | Drawn only | |
| The arrows (cross-hair) | Partial | Sidecar's reading: left and right step the channel, up and down the detail area |

## Patching (pp.47-67)

| Item | Status | Notes |
| --- | --- | --- |
| Inputs' sources, the outputs' patch, the Dir. Out tab | Partial | An overview with a field per channel; the console's From and To panels with their connectors are not built |
| The Mon. tab (pp.53, 55-56) | Partial | Its sources and outputs are fields on the Monitors screen (the headphones' too); not a tab here |
| Devices (DL251, DL431, DL451), stage box IDs | Impossible here | Sidecar's ports stand for them |
| Patching tooltips | Missing | |

## Channel strips (pp.69-73, 237-282)

| Item | Status | Notes |
| --- | --- | --- |
| Gain, 48V, phase, digital trim, gain swap | Complete | Gain and 48V are the source's; 48V is stored only |
| 30 Hz filter | Complete | Built by this audit; off on a new strip (Sidecar's reading: the manual recommends it on but names no default) |
| High and low pass with slopes, delay, C/O | Complete | |
| Compressor (four modes; five on outputs), gate, side chain | Complete | SC MENU is drawn only |
| Insert, four-band EQ with shelf modes, six-band output EQ | Complete | |
| Mixes: aux send modes, linked pairs, MCAs | Complete | |
| Masters: ST, MON, mono level, SIS, pan | Complete | |
| Direct output: MUTE, mode, level, dest | Complete | |
| STRIP TALK | Drawn only | |
| Solo B (the strips' B) | Complete | Built in the third round: on the fast strips and in the masters area (GUI only, as on the console) |
| Outputs' GEQ in place of the PEQ | Complete | |
| An output's direct input, its level, MODE and SOLO B | Partial | The external input or a matrix's direct in; the input zone switch is built, the direct input's own SOLO and SOLO B are not |

## Stereo linking, panning (pp.95-101)

| Item | Status | Notes |
| --- | --- | --- |
| Linking mixes and matrices | Complete | |
| Linking options (p.96) | Missing | |
| Stereo panning, SIS | Complete | |
| Surround panning, speaker placement | Missing | |

## Soloing, muting, monitors and comms (pp.103-119)

| Item | Status | Notes |
| --- | --- | --- |
| Solo A, PFL, ADD, SOLO CLEAR | Complete | Per bus. Sidecar's readings: PFL is the mono sum of the pre-fader signal (p.114: "mono pre-fader listen"); the pfl and afl levels act on both buses; the surface's solo keys work the bus of the monitor section's assignment (A, or B with its C/O) |
| Solo B, solo hierarchy, solo modes | Complete | Built in the third round. Sidecar's readings: a monitor's source is cut only while a solo reaches that monitor (in normal mode too); a VCA's solo counts as bus A's (B in broadcast) for ADD and CLEAR, its members going to their own buses; solos switched on together all stay (p.114). Missing: the latch-or-hold SOLO key (p.103), the direct outputs' and direct inputs' solos |
| SIP | Complete | Built in the third round. Sidecar's readings: aux returns are not "input channels" so SIP leaves them; it does nothing in broadcast (every channel solos to B) |
| Mute, auto-mutes | Complete | |
| Monitors A and B: level, DIM, mutes, sources, outputs, delay | Complete | Built in the third round. Sidecar's readings: ST, MON and EXT are one choice at a time (p.114: "the possible 'primary' choice"), TALK on its own; a new PRO2's monitors play ST, PFL on, ADD off, the delays at 0 ms; monitor A on MONITOR OUT 1-2, B on 3-4. On the Universal Mixer the monitor view's SOURCE and DIRECT IN give way to these switches; its DIM, mute, MONO and swap keys still work |
| Headphones | Complete | Built in the third round: monitor A before its fader, at the phones knob, on PHONES OUT (Sidecar's reading: the delay, DIM and mutes are the speakers') |
| Monitors screen | Complete | Built in the third round; Sidecar's own layout (the manual has no picture of the whole screen). The Patching screen's Mon. tab is not built: its patches are on the Monitors screen |
| Signal generator, talk oscillator | Complete | Built in the third round. Sidecar's reading: the level knob is in dB over 0 dBu (full scale +21 dBu) |
| Talk osc/routing groups | Partial | ALL, AUX, MTX; INP (the input section) is drawn only |
| Talk: TALK INT / EXT, level | Complete | TALK (external) and OSC (external) play on the talk output. MIC GAIN and LIMITER are drawn only; the talk mic's input is Sidecar's talkback channel |

## Graphic EQ and internal effects (pp.121-142)

| Item | Status | Notes |
| --- | --- | --- |
| GEQ screen and window, GEQ on the mix bay | Complete | |
| Number of GEQs and effects, copying between GEQs | Missing | |
| Effects rack of six; Delay, DN780, Flanger, Phaser, Pitch Shifter, 3-Band Compressor, Dynamic EQ | Complete | |
| SQ1 Dynamics | Missing | |
| Effect programs | Missing | |

## Control groups (pp.143-150)

| Item | Status | Notes |
| --- | --- | --- |
| VCA groups: level, MUTE, SOLO, members | Complete | |
| VCA safes on the VCA Groups screen | Complete | Built by this audit |
| POPulation groups | Complete | |
| MCA groups | Complete | |
| Auto-mute groups and the Mute Groups screen | Complete | The screen built by this audit |
| Group Sheet (names, colours) | Missing | Names come from Sidecar's own dialogs |

## Copy and paste (pp.87, 151-152, Appendix I)

| Item | Status | Notes |
| --- | --- | --- |
| Copy and paste by channel or detail area | Complete | The configuration, compressor, gate, EQ (an output's GEQ with it), the aux and matrix sends, the fader and master routing; Copy All, Paste To All; only onto the same type; names, safes, routing and groups stay. Sidecar's readings: the mic gain is the stage box source's, shared by the channels patched to it, so it isn't copied; the insert has no area (Appendix I lists none); in the overview, copy takes all |
| Copying through channels and scenes | Partial | Scenes copy and paste (see below); the Show Editor, copying through scenes, is missing |

## Assignable controls (pp.153-160)

| Item | Status | Notes |
| --- | --- | --- |
| Knobs and keys over the channel bay | Partial | They follow the detail area; the Assignable Controls window is missing |
| Controlling an effect or GEQ from them | Partial | |

## Scenes and shows (pp.161-176)

| Item | Status | Notes |
| --- | --- | --- |
| STORE, OK, CANCEL, LAST, NOW, NEXT | Complete | |
| Automation screen: cue list, current, next and last | Partial | Scene numbers, expand and unexpand built; no NEW / LOAD / SAVE (Sidecar's own show files), no zoom, no Show window |
| Edit Scene Properties: name, notes, skip, lock | Partial | Name and notes typed into it, Skip; lock is missing (there are no events or crossfades to lock) |
| Rehearsal | Complete | REHEARSAL: LAST, NOW and NEXT miss out the skipped scenes only then (on other consoles Sidecar's SKIP skips always) |
| Point scenes, scene 0 | Partial | Point scenes built (numbers in hundredths, two levels, EXPAND shows the empty ones). Sidecar's readings: a scene stored elsewhere takes the next whole number; Insert before takes the coarsest free number after the scene before. Scene 0 is missing |
| Delete a scene | Complete | DELETE, then OK; not the scene last recalled or stored (p.324). A deleted point scene's row stays open |
| Store Scene window's options, copy, paste, reorder | Complete | Built in the second round. Sidecar's readings: the window opens with the highlighted scene's name and notes and the empty row's option chosen (never Overwrite); PASTE onto an empty row stores into it; REORDER puts the picked scenes, in order, where the first was, and the numbers stay with the places; a stored scene becomes the current one, a pasted one doesn't |
| Show files, Files screen | Missing | Sidecar's own show files |
| Channel safes: EQ, DYN, MIC, AUT, MTE, FDR | Complete | |
| VCA safes: MTE, FDR | Complete | Built by this audit. Appendix H (p.429) also lists an AUT safe for the VCAs; the chapter (p.174) and the screen give them MUTE and FADER only, which Sidecar follows |
| Hardware Safe screen and its Key window | Complete | Built by this audit |

## Scope, events, crossfades (pp.177-198)

| Item | Status | Notes |
| --- | --- | --- |
| Recall Scope and Store Scope screens | Partial | Built in the second round: every channel's eight sections, the VCAs' three and the six effects, the four ways of selecting, ALL, NONE, KEY; saved with the show; a stored scene takes the Recall Scope's (a recall leaves those sections, as the safes of the same names would), the Store Scope's is left out of a store (an overwritten scene keeps its own, a new one holds none and leaves them). Missing: the bus select window (a channel's buses go together), STORE PRESET and LOAD PRESET. Sidecar's readings: a recall doesn't change the screen; a VCA's All is its mute and level; an output's GEQ goes with its EQ; Routing (the input patch) only matters in a scene that recalls its routing, which the PRO2's scenes don't unless set so (Automate Patching, p.171, isn't built) |
| Events (MIDI, GPIO, internal) | Missing | Sidecar's scenes can send MIDI |
| Crossfades, crossfade groups, global events | Missing | Sidecar's scenes have a fade time |

## User libraries, files, other devices, preferences (pp.199-214)

| Item | Status | Notes |
| --- | --- | --- |
| Preset Manager | Missing | |
| Files screen | Missing | Sidecar's own show files |
| Multiple consoles, external monitor, mouse, keyboard | Impossible here | Or the computer's own |
| Preferences | Partial | In Sidecar's own SETUP; no Preferences screen |
| Lock | Missing | |

## Delay compensation (pp.215-226)

| Item | Status | Notes |
| --- | --- | --- |
| Insert and GEQ compensation | Partial | Sidecar's own plug-in delay compensation; the GUI options are not built |
| Monitor Mode (Align with Masters) | Missing | |
| Zones: the input zone switch | Partial | Built by this audit as a setting: Sidecar's inputs carry no converter latency, so both zones line up alike (Sidecar's reading) |
| Masters to matrix tap-off point | Missing | |

## Control surface extras

| Item | Status | Notes |
| --- | --- | --- |
| screen access keys | Complete | automation, effects / graphics, patching / metering, inputs / outputs, monitors / preferences (the Monitors screen; the preferences are Sidecar's SETUP), vcas |
| TAP (global) | Drawn only | |
| Lamps, fan, foot switches, GPIO | Impossible here | |

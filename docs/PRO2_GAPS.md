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

Still missing, most used first:

1. **More scene work on the Automation screen** (pp.84-85, 161-176): the Store Scene window's
   options (insert before, store to empty or next, overwrite), copy, paste and reorder, point
   scenes, lock, rehearsal, crossfade times, editing the notes. Sidecar's shows already hold
   fade times and MIDI per scene, so most of it can be backed.
2. **Copy and paste** (pp.87, 151, Appendix I): the status bar's copy and paste are drawn only.
3. **Recall Scope and Store Scope screens** (pp.177-184): Sidecar's scenes have a scope and the
   show a global safe, by section, not by channel.
4. **Monitors screen, Solo B, SIP, the signal generator** (pp.103-119): one solo bus; the OSC keys,
   the strips' B, SIP and monitor B's C/O are drawn only.
5. **Events and crossfade groups** (pp.185-198), **Show Editor** (p.86).
6. **The naming, group and effects sheets** (p.213), **Preset Manager** (pp.199-202).
7. **Surround panning** (pp.89, 100-101).
8. The other drawn-only keys: STRIP TALK, SC MENU, TAP, ENTER, FADERS TO STRIP, the talk mic's
   gain and limiter.

## Working with the GUI (pp.37-42)

| Item | Status | Notes |
| --- | --- | --- |
| Screen layout: status bar, main area, detail area | Complete | |
| home and the GUI menu (p.42, pp.283-286) | Partial | The menu and submenus open on a press (the console opens a submenu as the pointer reaches its arrow: Sidecar's reading for touch); options for screens Sidecar hasn't got are dimmed |
| Back and forward arrows | Drawn only | |
| Copy and paste buttons | Drawn only | See "Copy and paste" |
| Trackball and its keys, a cursor on the screen | Complete | |
| Text editing with a USB keyboard | Missing | Names come from Sidecar's own dialogs |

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
| Solo B (the strips' B) | Drawn only | One solo bus |
| Outputs' GEQ in place of the PEQ | Complete | |
| An output's direct input, its level, MODE and SOLO B | Partial | The external input or a matrix's direct in; the input zone switch is built, SOLO B is not |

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
| Solo A, PFL, ADD, SOLO CLEAR | Complete | |
| Solo B, solo hierarchy, solo modes | Missing | One solo bus |
| SIP | Drawn only | Under its cover |
| Mute, auto-mutes | Complete | |
| Monitors A and B: level, DIM | Partial | Monitor B's C/O is drawn only; no Monitors screen |
| Signal generator, talk oscillator | Drawn only | The OSC keys |
| Talk: TALK INT / EXT, level | Complete | MIC GAIN and LIMITER are drawn only |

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
| Copy and paste by channel or detail area | Drawn only | |
| Copying through channels and scenes | Missing | |

## Assignable controls (pp.153-160)

| Item | Status | Notes |
| --- | --- | --- |
| Knobs and keys over the channel bay | Partial | They follow the detail area; the Assignable Controls window is missing |
| Controlling an effect or GEQ from them | Partial | |

## Scenes and shows (pp.161-176)

| Item | Status | Notes |
| --- | --- | --- |
| STORE, OK, CANCEL, LAST, NOW, NEXT | Complete | |
| Automation screen: cue list, current, next and last | Partial | No NEW / LOAD / SAVE (Sidecar's own show files), no zoom, no expand |
| Edit Scene Properties: name, notes, skip, lock | Partial | Built by this audit: the name and notes are shown, Skip switches (Sidecar's SKIP, which works in a rehearsal or not: Sidecar's reading); lock and editing the text are missing |
| Rehearsal | Missing | |
| Point scenes, scene 0 | Missing | |
| Delete a scene | Complete | Built by this audit: DELETE, then OK |
| Store Scene window's options, copy, paste, reorder | Missing | Add, move and copy are in Sidecar's own SCENES window |
| Show files, Files screen | Missing | Sidecar's own show files |
| Channel safes: EQ, DYN, MIC, AUT, MTE, FDR | Complete | |
| VCA safes: MTE, FDR | Complete | Built by this audit. Appendix H (p.429) also lists an AUT safe for the VCAs; the chapter (p.174) and the screen give them MUTE and FADER only, which Sidecar follows |
| Hardware Safe screen and its Key window | Complete | Built by this audit |

## Scope, events, crossfades (pp.177-198)

| Item | Status | Notes |
| --- | --- | --- |
| Recall Scope and Store Scope screens | Missing | Sidecar's scenes have a scope by section; the PRO2's is by channel |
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
| screen access keys | Partial | automation, effects / graphics, patching / metering, inputs / outputs, vcas; monitors / preferences does nothing (Sidecar's SETUP) |
| TAP (global) | Drawn only | |
| Lamps, fan, foot switches, GPIO | Impossible here | |

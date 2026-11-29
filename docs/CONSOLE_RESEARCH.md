# Console research: what the public web adds

Researched 9 November 2026. Facts only, in our own words. Nothing from firmware, decompiled code or
leaked material. Companion to `DLIVE_RESEARCH.md` and `UNIVERSAL_MIXER.md`.

**Reliability labels**

| Label | Meaning |
| --- | --- |
| **[Maker]** | The maker's own document, read directly |
| **[Maker-x]** | The maker's document, but seen only as a search-engine excerpt (page not opened) |
| **[Review]** | Magazine review: good for what the reviewer saw, weak on internals |
| **[Photo]** | What can be seen in a photo, by our own look at it |
| **[Measured]** | Someone's stated measurement, with a method |
| **[Forum]** | Forum post, read directly. Hearsay |
| **[Forum-x]** | Forum post seen only as a search-engine excerpt. Weakest |

"Sibling" means the fact comes from a sister product and needs care.

Several sites refused automated reading (support.allen-heath.com, allen-heath.com pages,
manuals.plus, behringer.world, Reverb, vintagedigital.com.au, rapmag.com, blue-room.org.uk). Those
pages were left alone, so anything from them is excerpt-only or missing, and marked as such.

---

## 1. Yamaha 02R (original and Version 2)

**Sources**

- **SM**: Yamaha 02R Service Manual, PA 011295, printed December 1995, 205 pages.
  https://www.lost-manuals.com/en/manufacturer/yamaha/02r (saved, see end). Page numbers are as
  printed. It predates Version 2 (it says 64 scenes; Version 2 has 96). Read so far: cover, pp.2, 3,
  6, 18, 115, 117, 120 to 122. Not read: inspections (108 to 114), LSI pins (50 on), MIDI format (148).
- **SOS96**: Sound On Sound review, 1996, three pages. https://www.soundonsound.com/reviews/yamaha-02r
  (also `?page=2`, `?page=3`). Its photos are named `1996-02` (saved, see end).
- **SOS95**: Sound On Sound preview, August 1995. https://www.soundonsound.com/reviews/yamaha-02r-0
- **SOSF**: Sound On Sound forum thread on the 02R (2023).
  https://forum.soundonsound.com/phpbb/viewtopic.php?t=55293&p=890194&embed=true
- **AF**: Audiofanzine user reviews. https://en.audiofanzine.com/digital-mixer/yamaha/02R/user_reviews/
- **MAN** and **V2 MAN**: Yamaha's own Owner's Manuals, version 1 (`02R1E.pdf`) and Version 2
  (`02Rv2E.pdf`), English, each a Getting Started Guide and a User's Guide, from Yamaha's public
  manual library (data.yamaha.com), saved 28 November 2026 outside the repository
  (`Sidecar-reference/yamaha-02r/manuals-yamaha`, with its SOURCES.md). Pages are the User's
  Guide's, as printed. **[Maker]**

### The photos and what each shows **[Photo]**

Five photos from SOS96, the only clear public ones found. Page: the SOS96 URL. Files under
`https://dt7v1i9vyp3mf.cloudfront.net/styles/news_large/s3/imagelibrary/1/`:

| File | Shows |
| --- | --- |
| `1996-02-yamaha02r-1-N9ZhVGENCcYRskg6Mrg1Fgk5VH4WCvvn.jpg` | The whole console from above at an angle, powered, LCD lit. The best overall view |
| `1996-02-yamaha02r-2-TTii7MvSbKnf9c33J.TJunokykSFMmHe.jpg` | Rear panel, connectors and card slots |
| `1996-02-yamaha02r-3-PFW3lzz99xBRbyT3gylmbueadUpIaMDo.jpg` | Close-up of Selected Channel, Studio, Control Room, Talkback |
| `1996-02-yamaha02r-5-81ucMG0xKTp0VGfA.A9SUfQlnFW766Uz.jpg` | LCD close-up: the DYNAMICS page with its Library window open |
| `1996-02-yamaha02r-7-Cw7gAf9vxuavITixYNBRyfdLFyWuL0jw.jpg` | LCD close-up: the EQUALIZER page |

Other pictures: the SM cover has a small black-and-white photo; SM pp.28 to 33 are panel layout
drawings; lost-manuals' product page has one photo (not examined).

### Colours and panel **[Photo]**

These are 1996 magazine scans with a colour cast, so treat hues as right and any number as a rough
guide. The hex values are samples of flat areas, varying with the light.

- **Body:** dark green-tinged grey (about #7B887C), wooden end cheeks optional (W02SP, SM p.6).
- **LCD hood:** a raised trapezoid, darker grey (about #424844 to #4E5850).
- **Display Access block, left of the hood:** three groups of 8 keys (24 in all, agreeing with
  SOS96), on a light grey plate with white label strips: DISPLAY ACCESS keys cream/off-white (about
  #EBE7D8); CONFIGURATION keys orange/amber; MIXING and AUX keys pale blue (about #B9C9DC to #D7DFEA).
- **In the hood, left of the LCD:** a 2-digit red 7-segment SCENE MEMORY; FADER STATUS LEDs (INPUT,
  AUX, then 1 to 8); a 2-digit red 7-segment SELECTED CHANNEL; red LEDs MIC/LINE, TAPE/RTN, OUTPUT.
- **In the hood, right of the LCD:** a stereo L/R LED meter column with a dB scale from CLIP down, then
  a CONTRAST knob.
- **Selected Channel plate, right of the hood:** light grey (about #BDBFBE), white label strips.
  - ROUTING: keys 1 to 8 and DIRECT dark grey/black, **ST red**.
  - AUX: eight **light blue** keys (AUX 7 is EFF1, AUX 8 is EFF2), a light blue LEVEL knob beside a
    small vertical LED column, a white PRE key.
  - PAN: white L/MONO and R keys, a horizontal LED bar marked L/ODD to R/EVEN, a white knob.
  - EQ: **teal** keys LOW/HPF, LMID, HMID, HIGH/LPF and EQ ON (about #A2CCD5), three **teal** knobs,
    and three stacked red 3-digit 7-segment readouts (OCT; Hz/kHz with two LEDs; dB).
- **Far right:** STUDIO, CONTROL ROOM, TALKBACK and SOLO groups, all white keys with an LED dot, on a
  darker plate.
- **Encoders:** a row of 16 under the hood with knurled cream caps on dark collars.
- **Channel keys:** SEL keys dark, ON keys white with a red LED.
- **Fader caps:** channels 1 to 16 white/cream; 17/18 to 23/24 black; **STEREO red**.
- **Bottom right:** SCENE MEMORY arrow keys, a large dark data wheel with a finger dimple, ENTER,
  CURSOR keys in a cross.
- **Top strip:** pad and phantom switches, dark gain knobs, PEAK and SIGNAL LEDs per input (PEAK red,
  lit 3 dB below clipping; SIGNAL green, lit 10 dB below nominal: **[Maker: SM p.2]**).

### LCD **[Photo]**

Pale sky-blue background (about #A1D0DE) with darker blue line art and dark blue selection blocks, a
4:3-looking screen. Dark-on-light as photographed.

- **Header on both pages shown:** a number pair at left ("1 4"), a short text ("02R3", probably a
  scene title; unconfirmed), the page name in a box, the channel name at right ("MIC2").
- **Footer on both pages shown:** 16 small filled knob icons numbered 1 to 16, then two outlined
  ones, E1 and E2. SOS96 says this strip shows the 16 channels and two returns on the encoders.
- **EQUALIZER page:** a library (LIB) icon at top left; a wide response graph with gridlines at 100,
  1.0K and 10K; a two-bar meter at right (CLIP, -6, -12, -18, -30, -48). Below, four columns LOW, LO
  MID, HI MID, HIGH by three rows Q, F, G of knob icons with values under them; an ATT. knob at lower
  left; an inverted ON flag. As photographed: LOW L.SHLF, 105 Hz, 0 dB; LO MID Q 4.5, 1.00 kHz, 0
  dB; HI MID Q 4.5, 4.00 kHz, 0 dB; HIGH H.SHLF, 12.6 kHz, 0 dB; ATT -9.0 dB. That is one unit's
  state, not a proven initial state.
- **DYNAMICS page with Library open:** a status box (DYNAMICS on/off, KEYIN source and pre/post EQ,
  ST.LINK), a transfer-curve graph, a GR meter (0 to -18) beside the level meter. The Library window
  lists programs (numbers 5 to 12 visible: COMP HEAVY 1 and 2, LIMIT FAST, LIMIT SLOW, GATE FAST,
  GATE SLOW, DUCKING, BGM DUCKING), a preview curve with attack and release (0 ms, 4.61 s shown for
  LIMIT SLOW), a TITLE EDIT box, and soft keys STORE, RECALL, COPY, PASTE, INS., DEL., EXIT.

### EQ, dynamics, faders **[Maker: SM p.3]**

Input channels, as printed:

- **EQ:** four bands LOW/HPF, L-MID, H-MID, HIGH/LPF. Q 10 to 0.1 in 41 steps on all four; LOW also
  has low shelf and HPF, HIGH also has high shelf and LPF, the filters at 12 dB/oct. F 21 Hz to 20.1
  kHz in 1/12-octave steps. G ±18 dB in 0.5 dB steps. HPF and LPF have their own on/off.
- **Compressor / Expander:** threshold -54 to 0 dB in 1 dB; ratio 1, 1.1, 1.3, 1.5, 1.7, 2, 2.5, 3,
  4, 3.5, 5, 6, 8, 10, 20, infinity (16 points; **the table prints 4 before 3.5**, apparently a
  misprint, the companders' row has them in order); out gain 0 to +18 dB in 0.5; knee hard or 1 to 5
  (6 points); attack 0 to 120 ms in 1 ms; release 160 points, 5 ms to 42.3 s at 48 kHz, 6 ms to 46.0
  s at 44.1, 8 ms to 63.4 s at 32 (so the release table scales with sample rate).
- **Gate / Ducking:** threshold -54 to 0 in 1 dB; range -70 to 0 in 1 dB; attack 0 to 120 ms in 1 ms;
  hold 216 points, 0.02 ms to 1.96 s at 48 kHz (2.135 s at 44.1, 2.94 s at 32); decay as release.
- **CompanderH / CompanderS:** threshold -54 to 0; ratio 1 to 20 (15 points, no infinity); out gain
  -18 to 0 in 0.5; width 1 to 90 dB in 1 dB; attack 0 to 120 ms; release as above.
- **Other:** delay 0 to 2600 samples; attenuator 0 to -96 dB in 1 dB (p.2); phase normal or reverse.
- **Faders:** 100 mm motorised; +10 to -90 dB, then off, in 128 steps on the inputs; 0 to -120 dB,
  then off, in 128 steps on STEREO (p.2). Twenty channel faders plus STEREO; the channel faders switch
  between input level and Aux 1 to 8.
- **Libraries (p.6):** effects 40 factory and 88 user; dynamics 40 and 88; EQ 32 and 96; channel 64
  user. Agrees with SOS96.
- **Signal delay:** under 2.5 ms MIC/LINE in to STEREO out at 48 kHz. A/D 20-bit, 64x oversampling.
  Internal 44.1 or 48 kHz, external 32 kHz -6% to 48 kHz +6%.

**Block diagram [Maker: SM p.18].** Input: A/D, DC cut, ATT, PHASE, 4-band EQ, DYNAMICS, DELAY, ON,
fader, then routing (ATT before PHASE; the 01V's diagram draws them the other way round). Meter taps and a gain-reduction meter are drawn. Effect returns EFF1 and EFF2
have ATT, PHASE, EQ, delay and no dynamics, and **EFF1 can't be sent to AUX 7, nor EFF2 to AUX 8**.
Stereo out has ATT, EQ, dynamics, fader, dither.

**Test program [Maker: SM pp.115, 117, 120].** Hold STEREO SEL and cursor-right at power-on. Menu of
16: Initial, DSP, DSP & MEG, LCD, LED, Switch, Encoder, Communication, Fader, Slot, 2TR In/Out, two
blank (shown as ????), Fader Aging, Factory Preset, Exit. It can also be started by a SysEx message
(p.115, not transcribed). The LCD test flips the screen white and black. **Fader test:** after
automatic calibration, it times each fader's full run up and down; the sample screens read about
0.10 to 0.15 s. NG appears past a limit the page doesn't state.

### Behaviour

- Faders sometimes judder while moving (no effect on audio); unselected faders resist with their
  motors; selecting an Aux makes the faders jump to that send's levels. **[Review: SOS96 p.2]**
- No zipper noise or clicks heard on automation; console delay negligible. **[Review: SOS96 p.3]**
- High/Low become shelves at maximum bandwidth, by turning Q. SOS96 calls that 12 dB/oct; SM gives 12
  dB/oct for the HPF and LPF, so go by SM. Enter works as dynamics on/off while editing dynamics.
  **[Review: SOS96 p.3]**
- Scene fades up to 10 s per channel; Flip status is stored in scenes; automix undo is one level.
  **[Review: SOS96 p.2]**
- Yamaha's factory reset recalibrates the faders, finishing with all at the bottom. **[Forum: SOSF,
  quoting Yamaha]**
- Opinions on sound split, some finding it punchy and others gritty, with no measurements. One user
  found the EQ a little soft.
  **[Forum: SOSF; AF]**
- Backup battery CR2032, status on UTILITY page 4, replaced via the rear panel.
  **[Forum-x: https://www.controlbooth.com/threads/battery-change-o2r.8625/]**

### Couldn't find

- **The 02R's LCD resolution, in words.** Careful: the "320 x 240" often quoted turned out to be the **03D's**
  (https://www.soundonsound.com/node/4926100) and the **02R96's**
  (https://www.soundonsound.com/node/4917765), both siblings. The SM pages read don't give it.
  **Counted instead (November 2026):** SOS96's photo of the scene title page fills its 1000 x 752 frame
  with the screen; the checkered band round the page repeats every 6.06 pixels (one lit and one dark
  dot), so a dot is 3.03 pixels and the frame holds about 330 x 248 dots, the screen with a little of
  its edge: **320 x 240**, 4:3, as the photos' outline shows. Its look from the same photos: a pale cyan
  field, the dots a clear blue (about #B2DDEF and #0A76BC), the page framed by a checkered band, the
  encoders' row (16 filled discs, E1 and E2 open) along the bottom, the title bar's scene, function and
  channel in a tall bold face.
- The fader taper between its end points (only range and 128 steps are published).
- EQ filter design, compressor detector type or knee curves. SM p.3 gives only the control values.
- How the Version 2 panel differs from Version 1, if at all. No photos labelled V2 turned up.
- Any calibrated colours or Pantone-style references.

### What Sidecar has and hasn't, against V2 MAN **[Maker]**

An audit of the 02R surface (`src/ui/Y02RSurface.*`) against the Version 2 User's Guide, page
by page, November 2026, in the style of `WING_GAPS.md`. Status words: **Complete** (there and
working as described), **Partial** (there, something missing: it says what), **Drawn** (on the
display or panel, does nothing), **Missing** (not there; could be built without new hardware),
**Impossible here** (needs hardware a computer doesn't have).

Fixed by this audit:

| Page | What | Before | Now |
| --- | --- | --- | --- |
| pp.55-57, 87-89, 109-111 | EQ, dynamics and effects libraries | A LIBRARY and a STORE field on EQ, DYNAMICS and the AUX 7/8 page | Their own pages as the pictures: EQ 2/2, DYNAMICS 2/2, AUX 7/8 3/3 (LIB on the first page goes there): the programs' list round its cursor, the highlighted program's small curve (EQ, dynamics with its type and times) or effect type, TITLE EDIT on the page, STORE, RECALL, CLEAR, COPY, PASTE, INS., DEL. |
| pp.57, 89, 111 | The UNDO ("U:") and CLEAR of the EQ, dynamics and effects libraries | Only the channel library had them | All four: a recall, store or clear keeps what was there in the UNDO |
| pp.48-50 | CHANNEL LIBRARY (VIEW 2/2) | Four tiles and a list | As the other libraries, EXIT for LIB |
| p.131 | SCENE 1/5 | The stored scenes as tiles, ENTER recalling | The list round the SCENE MEMORY number, TITLE EDIT naming the edit buffer's scene (STORE keeps it), the character table, INSERT, DELETE, COPY, PASTE, the memory free, Memory Protect |
| p.132 | TITLE EDIT's characters | 89, reordered, without the backslash, caret, grave accent, braces, bar and tilde | All 95 printable ASCII characters in their order |
| p.37 | PAN gang | Only on VIEW, as a check box | ENTER on PAN gangs a pair's pans, dotted lines between them |
| p.134, p.252 | STORE on scene 0, or with Memory Protect | Silent | "Scene 0 is read only!", "Scene Memory Protected!"; a preset: "Preset is read only!"; a cancelled dialog flashes "Cancelled." |
| pp.104-110 | AUX 7/8's pages | EDIT titled 2/3, the library a field | 2/3 EDIT with LIB and AUX keys, 3/3 the library |
| pp.44-47 | VIEW 1/2 | ATT, pan, gang and MS, meter, fader, groups, sends, curves, LIB | As the picture's columns: NOR / REV over ATT, PAN (ENTER gangs a pair, dotted lines), MS and the PAIR heart (a stereo channel's other pan in their place); ROUTING 1-8 and S; DELAY in samples and ms (the cursor picks the unit, ENTER switches it); the meter with the odd / even neighbour's and its point (ENTER steps it); the fader as it stands (not moved from here, p.46), its dB and ON; the groups A-H as icons; the sends' knobs (ENTER: PRE / POST); EQ and DYNAMICS ON and their curves (ENTER shows the page), an effect return's program (ENTER shows its EFFECT EDIT) |
| p.108 | AUX 7/8 2/3, EFFECT EDIT | Tiles | LIB, the effect's type lit, a picture of it (Sidecar's own: a reverb's decay, a delay's repeats, a modulation's wave), the return's meter; the parameters as knobs, five a row, framed with the effect's name; AUX |
| p.86 | DYNAMICS 1/2's KEY IN map | One field | The selected channel's side (MIC or TAPE 1-16, BUS 1-8), each channel's KEY IN as an icon over its number (Sidecar's icons: an arrow down for SELF, from the left for LEFT, hollow POST EQ, filled PRE EQ; A1, A2, B1-B8, ST), the wheel changing it, ENTER selecting that channel (the way to a bus's dynamics); LINK under each pair; the processor's knobs three by two beside it |
| pp.129-133 | Scene CLEAR and the scene UNDO | Drawn | CLEAR (its wheel picks the memory, asked as STORE is) empties a memory; U, after 96, holds what the last STORE or CLEAR replaced, RECALL brings it back; scenes 0 and U read-only; an empty memory refuses RECALL |
| p.38 | The PAN keys on a mono pair | Only a stereo channel's side | L/ODD and R/EVEN select the pair's odd or even channel; L/ODD held (or a right-click on R/EVEN) and R/EVEN gangs the pans, both LEDs lit, the selected one flashing |
| pp.161-163 | MIDI 3/5 Bulk Dump & Request, Fader Start | Missing | TYPE, NUMBER (with its title), BULK DUMP, BULK REQUEST, DUMP ALL, REQUEST ALL, STATUS; a scene's dump read from the show without recalling it; Fader Start a preference: MIC 9-15 and LINE faders send notes 37-44 |
| pp.165-167 | MIDI 5/5 Remote | Missing | REMOTE 1-4, each a configuration and a MIDI channel (not MIDI 1/5's); BUS/AUX MASTER puts BUS 1-8 and AUX 1-8 on faders 1-16; ">>>> REMOTE <<<<" flashes |
| p.134 | Memory Protect | STORE only | Also ignores a scene's bulk dump and a store over MIDI |
| p.57 | A library recall over MIDI | Not in the UNDO | Fills the library's UNDO, as RECALL on the display does |

Choices where the manual doesn't settle it (Sidecar's): a cleared memory stays in the show
as a skipped scene without a title (the show's last ones, once empty, are dropped), and a
STORE past the show's end adds the memories before it empty; "Scene U is read only!" and
"Scene Memory Empty!" are Sidecar's wording (p.252 lists neither); CLEAR is refused under
Memory Protect; U is lost when Sidecar closes.

Fixed since (November 2026): **AUTOMIX 1/7 to 7/7** (pp.137-156, and the Getting Started
Guide's tutorial pp.68-89), on Sidecar's automix, which the DM2000 now shares (`livedaw-automix`;
the 02R's transport, clocks, memories and editors `livedaw_02r::automix`):

| Page | What |
| --- | --- |
| 1/7 Automix Main (pp.144-147) | The counter; Free as a bar, k and %; Size (Current, Undo); Offset; INT Start Time; Frames 30, 30D, 25, 24; Time Reference SMPTE, MTC, INT, MIDI; ENABLE; Overwrite FADER (with the sends and the encoders' levels), CH ON, PAN, EQ, SURROUND (a double ENTER leaves one alone on, Getting Started p.76); Edit Out END and RET; ABSOLUTE / RELATIVE; UNDO; AUTO REC, REC (flashing while ready), PLAY (a punch-in during playback), STOP, ABORT (kept for UNDO) |
| Recording (pp.146-147) | Only the channels armed with [SEL] while REC is ready record (their SEL flashes); [SEL] again drops one out (RET then glides it back); the scene and library recalls are recorded whatever is armed; a take replaces the data of its Overwrite types from the arming on |
| 2/7 Memory Management (pp.148-150) | The 16 memories round the list's cursor, TITLE EDIT of the current mix, PASTE, COPY, INS., DEL., STORE, RECALL, CLEAR, A.CLR; ENABLE, Overwrite, Edit Out, the counter, Free, UNDO, NEW (the last scene stored or recalled at 00:00:00.00); 480K shared by the current mix, its UNDO and the memories ("Memory Full!") |
| 3/7 Fader Edit (pp.151-152) | TAPE 1-16, E1, E2, STEREO over MIC 1-16 and 17/18-23/24 as bars; in a pass an armed fader's recorded level and the arrow back to it; MOTOR ON / OFF; Fader Edit Out END, RET and Time (0.0-3.0 s); END rewrites to the end at a stop, RET glides back, both back and to the end, both with RELATIVE nothing (p.152) |
| 4/7 Event Copy (pp.153-154) | The 39 channel icons and 22 Parameters (ONE / ALL on a double ENTER), In Time, Out Time, ERASE, Copy To with its channel, Trim Edit (In and Out 0.0-10.0 s, the level in dB, TRIM), Source Current or a memory (MOVE becomes MERGE), COPY, MOVE, UNDO; each asked |
| 5/7, 6/7 Event Edit (pp.155-156) | The recalls (SCENE, EQ.Lib., DY.Lib., EF.Lib., CH.Lib.: time, number, channel) or the CH ON, PAN or FADER moves (time, channel, value) as lists that re-sort; Selected CH, DUPLICATE, DELETE, SYNC, the counter, eight CAPTURE addresses (kept with the show), LOCATE, INSERT |
| 7/7 Time Signature | The addendum isn't in the guide we have: Sidecar's page, the beats a bar and the beat's note for MIDI Clock's bars, beats and clocks |
| SETUP 4/4 (p.201) | TOUCH SENSE EDIT: a fader moved in a take with FADER on arms its channel |

Sidecar's choices where the guides don't settle it: INT is the Time Reference at first (no SMPTE
input here; the picture's is SMPTE); with MIDI Clock the automix's time is the song position, a
quarter note half a second, and the edit pages' times show as hh:mm:ss.ff of it; the Offset delays
the mix on the incoming timecode (an event at 0 plays at the Offset); MTC's own rate bits decode it,
Frames is the display's; a pass started after the start recalls the last scene before it and the
library programs after that, and sets each channel to what the mix had by then; RET at a STOP writes
the glide into the take (the fader goes back at once, the clock being stopped); the arming ends with
the pass; the memory's size is Sidecar's reckoning (512 bytes a mix and 8 an event: a new mix is
1k); STORE, RECALL, CLEAR, A.CLR, NEW and the Event Copy edits always ask; "Automix is Running!",
"Automix Memory Empty!" and "No Channel Selected!" are Sidecar's wording; a pass runs while the 02R
surface shows; the Event Edit lists' changes aren't undone (the guide's UNDO list doesn't name them).

Still missing or partial, most used first:

1. **LOCAL's fader levels in the setup dump** (p.99): kept in the app settings, not in the dump (they
   don't fit Sidecar's layout of the guide's 26 bytes).
2. **The Backup Memory dump** (Add-21, 72 bytes): neither sent nor taken; the guide doesn't say what
   it holds beyond the battery-backed memory the other types already cover.

Chapter by chapter:

| Chapter, pages | Item | Status | Notes |
| --- | --- | --- | --- |
| 1, pp.2-15 | Analog inputs (pad, phantom, A/B, gain), rear panel, analog outputs | Impossible here | The panel's analog row is drawn; the audio interface stands in |
| 2, pp.18-24 | DISPLAY ACCESS keys, the display's title bar and encoder row, CURSOR, wheel, ENTER, SCENE MEMORY keys, SELECTED CHANNEL | Complete | |
| 2, p.20 | Page numbers in the title bar | Partial | SCENE, UTILITY and DIGITAL I/O count only the pages Sidecar has; MIDI's and AUTOMIX's are the manual's five and seven |
| 3, pp.26-30 | SEL, ON, faders, FLIP | Complete | |
| 3, pp.29-30 | Monitor selectors and levels | Partial | The keys and C-R LEVEL are there; the 2TR inputs and studio outputs are hardware |
| 4, pp.32-35 | phase / ATT, DELAY (both halves, digit by digit, ENTER twice for all) | Complete | |
| 4, pp.36-38 | PAN 1/1, pan gang, stereo width, the PAN keys | Complete | |
| 4, pp.39-40 | ROUTING 1/2, the ROUTING keys | Complete | |
| 4, pp.41-43 | METER 1/3 to 3/3, the meter point | Complete | |
| 4, pp.44-47 | VIEW 1/2 | Complete | |
| 4, pp.48-50 | CHANNEL LIBRARY | Complete | 64 programs and the UNDO |
| 4, pp.51-62 | EQ 1/2, the EQ keys and knobs, EQ 2/2 and its 40 presets | Complete | Programs 33-40 presets a user may overwrite (p.54) |
| 5, pp.63-73 | Surround pan: modes, the pan graph, trajectories, ST LINK, CSR | Complete | |
| 6, pp.76-96 | Six processor types, 40 presets, DYNAMICS 1/2 and 2/2 with the KEY IN map, GR meter | Complete | |
| 7, pp.97-102 | AUX 1-8, PRE / POST, ON, the faders as sends, monitor mixes | Complete | |
| 8, pp.104-126 | Two effects, 40 presets, AUX 7/8 1/3 to 3/3 | Complete | The effect's picture Sidecar's own |
| 9, pp.128-136 | 96 scenes, scene 0 and U, STORE, RECALL and CLEAR with their dialogs, titles, Memory Protect, recall safe, fade times | Complete | |
| 10, pp.137-156 | Automix | Partial | All seven pages; no SMPTE input, no MIDI Remote events (see 1 above) |
| 11, pp.158-164 | MIDI SETUP, Program Change Assign, Bulk Dump & Request, Fader Start, Control Change Assign | Complete | MIDI 1/5 to 4/5 |
| 11, pp.165-180 | MIDI Remote | Partial | BUS/AUX MASTER; see 2 above |
| 12, pp.182-186 | Fader and mute groups, pairs, aux and bus pairs, MS decoding | Complete | |
| 13, pp.188-195 | Word clock, input select, cascade, dither, slot outputs | Impossible here | DIGITAL I/O shows Sidecar's clock and inputs, read-only |
| 13, pp.196-197 | SETUP 1/4, solo | Complete | Mixdown solo; the solo safes aren't Sidecar's |
| 13, pp.198-203 | SETUP 2/4 to 4/4 | Partial | See 4 above; AUX OUTPUT SELECT fixed |
| 13, pp.204-208 | 24-bit recording, input patching (SCENE 4/5, 5/5) | Impossible here | Cards and recorder tracks |
| 13, p.209 | UTILITY 1/4, oscillator | Complete | |
| 13, pp.210-215 | Emphasis, channel status, battery, communication speed (UTILITY 2/4-4/4) | Impossible here | |
| 14 | Cards, cascade kit, MB02 meter bridge | Impossible here | |

---

## 2. Yamaha 01V (original, not the 01V96)

**Sources**

- **SM**: Yamaha 01V Service Manual, PA 011401, printed March 1997, 145 pages.
  https://www.lost-manuals.com/en/manufacturer/yamaha/01v (saved, see end). Pages as printed. The
  scan's pages are stored mirrored and sideways, so a viewer may show them turned. Read so far: cover,
  pp.2, 20, 21, 22, 73, 74.
- **SOS**: Sound On Sound review, July 1998. https://www.soundonsound.com/reviews/yamaha-01v
- **FF**: forum thread on 60 mm faders.
  https://recording.org/forum-topic/pro-audio-repair-modifications/60-mm-fader-yamaha-03d-01v-promix-01-aw4416-aw2816

### Found

- **Fader resolution [Maker: SM p.2]:** 60 mm motorised, 15 of them, all 128 steps. Master faders
  except ST OUT: 0 to -72 dB then off. Other faders: +6 to -72 dB then off. ST OUT: 0 to -96 dB then off.
- **Hardware [Maker: SM p.21]:** LCD 320 x 80 dots. Main CPU SH7034 (20 MHz crystal). Four DSP3 chips:
  #1 to #3 on the main path (#3 with DRAM), **#4 labelled EFFECT, with its own DRAM**. LED meter 12 elements x
  2. Each fader has its own motor driver. Encoders: PAN, F, G, RETURN 1 and 2, PARAMETER.
- **Software block and level diagram [Maker: SM p.20]:** input path A/D, polarity, ATT, 4-band EQ,
  DYNAMICS, DELAY, ON, fader. The level diagram has analogue and digital dB scales and marks the DSP
  noise floor, with stages ADC, Phase, ATT, EQ, Dynamics, Delay, On, Level, Pan, Stereo bus, EQ,
  Master, Dynamics, Balance, Master On, Meter, DAC. The small print is worth reading off at full size.
- **Signal delay [Maker: SM p.2]:** under 2.5 ms CH IN to ST OUT at 44.1 kHz. Clock 44.1 kHz -10% to
  48 kHz +6%.
- **Fader test [Maker: SM pp.73, 74]:** calibrates, then times each fader up and down; the sample
  screens show 0.11 to 0.15 s.
- **EQ [Review: SOS]:** 21 Hz to 20 kHz in 1/12-octave steps, ±18 dB in 0.5, Q 10 to 0.1; outer bands
  gain a high/low-pass at the narrow end and a shelf at the broad end. Reset to flat by pressing the
  high and low band buttons together (not marked on the panel).
- **LCD pages [Review: SOS]:** EQ page has three virtual knobs, a response graph and a table of all
  12 parameters. Two dynamics pages with a transfer curve. Three effects pages (recall, save, edit,
  pre/post source).
- **Effects [Review: SOS]:** two engines, derived from ProR3 and REV500. 33 listed: Reverb Hall, Room,
  Stage, Plate; Early Reflections; Gate and Reverse Gate; Mono, Stereo, Modulated, LCR Delay; Echo;
  Chorus; Flange; Symphonic; Phaser; Autopan; Tremolo; HQ Pitch; Dual Pitch; Rotary; Ring Mod;
  Modulated Filter; Distortion; Amp Simulator; Dyna-Filter, Dyna-Flange, Dyna-Phaser; Rev/Chorus,
  Rev/Flange, Rev/Sympho, Rev/Pan; Delay/ER; Delay/Reverb; Distortion/Delay; Multi Filter; Freeze.
  **HQ Pitch and Freeze only on effect 2.**
- **Other figures [Review: SOS]:** channel delay to 250 ms (metres, samples or ms); output delay to
  300 ms on Omni and main; 40 EQ and 34 dynamics presets; 100 scenes with crossfades to 25 s; 32-bit
  fixed point; overall gain about 6 dB lower than the 03D's.
- **Quirks [Review: SOS]:**
  - Raising compressor out gain lowered the gain reduction shown on the meter (Yamaha said a fix was
    coming).
  - The main stereo Balance control behaves with an unusual 12 dB offset.
  - Monitoring is pre-fader, so moving the main fader changes the recording but not what you hear.
  - Swapping digital and analogue channels swaps the entire signal path.
  - Analogue controls (pads, phantom, gain) aren't stored in scenes.
- **Library presets [Maker: Owner's Manual pp.67, 71-74, 163, 177-181]:** 40 EQ and 40 dynamics
  presets, with every value printed (Sidecar has them as data). SOS's "34 dynamics presets" doesn't
  match the manual's 40. The EQ presets are the 02R's set under 12-character titles, but the 01V's
  pages print three of them differently from the 02R's guide as Sidecar has it: Brass Sec. and
  Chorus&Harmo with L-MID -1.0 dB, Male Vocal 2 with H-MID -2.5 dB, Fine-EQ Cass with L-MID
  -18.0 dB. The dynamics list starts with six templates (Comp, Gate, Expand, Ducking, Compander(H),
  Compander(S)); Limiter1 here is its own (-9 dB, 3:1, 20 ms, -3.0 dB, width 90, 3.90 s), not a
  copy of the soft compander.
- **REMOTE [Maker: Owner's Manual pp.195, 236-238, 286-287]:** page 1 offers the dynamics' six
  parameters by place (RATIO, KNEE/HOLD, THRESHOLD, ATTACK, G/RANGE, REL/DECAY); page 2 sends
  standard MMC (rewind 05, fast forward 04, stop 01, play 02, pause 09, record 06) to a DEVICE No.
  1-127 or ALL; page 3's strings are 16 words (00-FF, SW, FAD, END). The bulk dumps give only sizes:
  INTERNAL PARAMETER 90 bytes a bank, MMC 24, USER DEFINE 1440 a bank. The manual shows SOLO 1's
  string as C0 00 but not the other initial strings.
- The same 60 mm motor fader is shared with the 03D, ProMix 01, AW4416 and AW2816, going by a repair
  thread's title. Part number VZ523400 was suggested as a replacement, unverified. **[Forum-x: FF]**
- User reports: T-DIF cards wouldn't take word clock sync, while ADAT timing was solid; the reviewer
  also preferred the 01V's effects to those of a later 02R V2. One opinion, 2001. **[Forum]**
  https://en.audiofanzine.com/digital-mixer/yamaha/01V/user_reviews/r.93796.html

### Couldn't find

- Any measurement of the fader law. Only range and steps are published.
- Effects algorithm internals. The SOS review notes only their ancestry.
- A full catalogue of LCD pages from an outside source (the owner's manual remains the reference).

---

## 3. Yamaha ProMix 01

**Sources**

- **SOS**: Sound On Sound review, January 1995. https://www.soundonsound.com/reviews/yamaha-promix-01
- **MEF**: repair thread (January 2013). https://music-electronics-forum.com/forum/music-electronics/32729-yamaha-01-mixer-repair-help
- **UG**: Yamaha, *ProMix 01 User's Guide* (English), from Yamaha's manual library; kept with the reference
  notes outside the repository. The audit below.

### Found

- LCD 240 x 64 dots, backlit. 12-segment LED pair for master level. **[Review: SOS]**
- 60 mm motorised faders, moving under MIDI. Four fader groups, any fader in any or all. **[Review: SOS]**
- Internal 24-bit linear, EQ 36-bit linear; 48 kHz only; A/D 20-bit 64x; stereo D/A 20-bit 8x, monitor
  and Aux 3/4 18-bit 8x. **[Review: SOS]**
- EQ: three parametric bands, 32 Hz to 18 kHz, Low and High shelving by default and switchable to
  peaking; 30 presets, 20 user. **[Review: SOS]**
- Three dynamics processors, patchable to inputs, effect sends or stereo out; 10 preset, 10 user
  programs. **[Review: SOS]**
- Two effects from Aux 1 and 2; 30 presets and 10 user; similar to SPX90/SPX900. Named by the
  reviewer: Reverb Hall 1, Reverb Vocal, Flange > Reverb, Vocal Doubler, Symphonic, Auto Pan.
  **[Review: SOS]**
- 50 scenes, recalled by front panel or MIDI Program Change. **[Review: SOS]**

**What the manual leaves out (from the review and users):**

- No solo keys; a single signal is heard by muting the others or with CUE. **[Review: SOS]**
- The faders feel light, and the unit delicate for road use. **[Review: SOS]**
- At review time, EQ couldn't be controlled from the computer through the Logic/Cubase mixer maps
  (a limit of the maps or the firmware then; not known which). **[Review: SOS]**
- Phantom is one switch for inputs 1 to 8. No proper multi-desk linking; it goes through the stereo
  input. **[Review: SOS]**
- With nothing plugged into the stereo-in jacks, the 2-track input feeds the stereo input channel,
  so a finished stereo mix can take EQ. **[Review: SOS]**
- A long-term user (8 to 9 years) names the fader belts as weak and calls the sound cold and a bit
  metallic. Machine-translated and partly ambiguous. **[Forum]**
  https://en.audiofanzine.com/digital-mixer/yamaha/Promix-01/user_reviews/r.44590.html
- Panel keys sit on a scan matrix, with channels 1 to 8 and 9 to 16 on rows SC4 and SC5 and columns
  SD0 to SD7. A service manual exists (one poster cites p.51, holding METER and CUE at power-on for a
  test mode, which didn't work for him). **[Forum: MEF]**

### Couldn't find

- A free, verifiable copy of the service manual. MEF's links are a dead koston.us PDF and an
  elektrotanya listing that wasn't findable; a paid copy is listed (see Documents to consider).
- Fader law measurements, block diagram information beyond the user guide, effects internals.

### What Sidecar has and hasn't, against the User's Guide **[Maker]**

An audit of the ProMix 01 (`src/ui/ProMixSurface.*`, `livedaw-promix`) against Yamaha's *ProMix 01
User's Guide* (English, pages as printed, `Add-n` for its Additions), chapter by chapter, November
2026, in the style of the 02R's above. Status words as there: **Complete**, **Partial**, **Drawn**,
**Missing**, **Impossible here**.

Fixed by this audit:

| Page | What | Before | Now |
| --- | --- | --- | --- |
| pp.50-51, 56 | CUE modes and group CUE | The mode was kept, and [SEL] in the CUE function cued a strip whatever the mode | The monitor's solo bus follows the mode: LAST CUE the selected strip (a pair both; SEND3-4 as a stereo pair its bus), pre-fader; MIX, in the CUE function only, the strips [SEL] puts in it (their SEL LEDs lit, "Select a channel to CUE" over the curve), LAST CUE elsewhere; GROUP shown, the group's channels post-fader; ST FIX, ST OUT post-fader whatever shows. The wheel offers MIX, LAST CUE and ST FIX; the MIX is kept with the show. `Console::apply_cue`, `ld_promix_set_cue_view` |
| pp.100-103 | The console's messages | STORE on 00 or a protected memory, a pairing that cancels a patch, a patch in use, a second group: silent | A framed box over the page for two seconds: "Scene memory 00 is read only.", "Scene memories 01-25 (26-50) are protected.", "CAUTION! COMPn patch will be cancelled.", "This COMP is still in use.", "Duplicate Grouping!" (a channel stays in its one group), "Control Change Transmit(TX) OFF!", "BULK Transmit(TX) OFF!" |
| p.85 | BULK DUMP/REQUEST | INTERVAL TIME only | MODE (BULK DUMP, BULK REQUEST); ALL, SCENE with its first and last memory, EDIT BUFFER, SETUP MEMORY, CONTROL, PROGRAM, ENTER on one sending it (a scene from the show, without a recall) or its request (ALL as the All request); the status in the message box. `Midi::panel_bulk`, `ld_promix_bulk` |
| pp.82, 84 | RESET of PROGRAM CHANGE ASSIGN and CONTROL CHANGE ASSIGN | Missing | RESET on both pages, asking first (NO, YES); the table as a new console's, kept in the app settings. `ld_promix_reset_table` |
| pp.32, 35, 72, 76 | SEND1's, SEND2's and COMP's EDIT | Always the program list; EXIT only | A function left on its EDIT page comes back to it; ENTER twice on a parameter leaves it, as EXIT does |
| pp.26-27 | PAN's second display | Unreachable (the page count said one) | PAN, again for ST IN, RTN1-2, ST OUT's and SEND3-4's balances, again PHASE; [SEL] puts the cursor on its strip's knob, on its display (PHASE too) |
| pp.14, 46-47 | SEND3-4 as a stereo pair | RTN / SEND's [SEL] stepped through four; SEL CH never a send; the pans on the one page | [SEL] steps RTN1, RTN2, SEND3-4 (both arrows lit); SEL CH shows SEND3, SEND4 or SEND3-4; SEND3-4's second display has the pans ([SEND3] or [SEND4] again, or the cursor past the last value), the first PRE / POST and the meter |
| p.25 | The faders as sends | Nothing on the LCD | A fader flashing in the FUNCTION area while a SEND function shows |
| p.80 | The MIDI indicator | Missing | "MIDI" in the MEMORY area while MIDI comes in |
| p.90 | OSC | Stayed on | OFF once the OSCILLATOR page goes |

Choices where the guide doesn't settle it (Sidecar's): CUE is the engine's solo bus on the monitor
outputs, so with MIX and nothing in it, or GROUP with an empty group, the monitor plays its source
(ST OUT) rather than silence; group CUE is post-fader after the pan (the guide says before it); ST
FIX is ST OUT after its fader; the solos follow the panel only while the ProMix surface shows, and
are left as they were when it goes (the Universal Mixer's SOLO keys work there); GROUP CUE, the CC
table's third CUE mode, works as LAST CUE when it comes over MIDI; the messages show for two seconds,
in a box (the guide has no picture of one).

Fixed in the second round (November 2026), the list's seven and two more:

| Page | What | Before | Now |
| --- | --- | --- | --- |
| p.53 | The CUE function's pages for SEND3, SEND4 and SEND3-4 | The last EQ strip's page | As its pictures: the send's ON over its output fader ("SEND"), SEND3-4's output balance under BAL, CUE: and a processor patched to the send ("COMP1:ON"), no EQ; at the right the processor's GR and the send's meter (SEND3-4's two), "3", "4" or "34" under them. SEL CH shows "STEREO" and its mark over SEND3-4, and over a pair's "CH1-2" (p.52) |
| p.87, p.103 | MEMORY CONTROL CHANGE OUT of a stored scene; "Parameter not assigned." | The Edit Buffer only; nothing checked | MEMORY: EDIT BUFFER or a stored memory 01-50 (as the show holds it, not recalled; what the Edit Buffer last sent stays); OUTPUT:EXECUTE first, as the picture. A data type with a parameter without a control change sends nothing and says "Parameter not assigned."; a received Memory Control Change Out request for a scene (Add-27) answers with its control changes. `Midi::cc_out`, `ld_promix_cc_out` |
| pp.22, 34, 51, 58, 63, 72-73, 77 | A chosen program, memory, mode, option, PATCH or KEYIN flashing | Framed, or marked "?" | Another than the current one flashes until ENTER (half a second on, half off, as the fader icon), the current one framed meanwhile; STORE's user program too. EQ LIBRARY's current program is the one last recalled or stored on the strip (its "="); a stored effects or dynamics program becomes the current one |
| pp.36, 77 | The program's type on a NAME page | Missing | In brackets under the name: the preset the effect's or processor's type comes from ("(REVERB HALL 1)", "(TOTAL COMP     )"); none on the EQ's (p.22). `Console::program_type`, `ld_promix_program_type` |
| p.85, p.103 | INTERVAL TIME | Kept, not used | The bulk blocks (dumps and requests, the panel's or a request's answers) go out INTERVAL TIME apart (0 ms: at once); the block going out named on the page's bracketed status line; a cursor key or another function cancels the rest ("BULK transmission will be cancelled."); "....DONE" once the last has gone. `ProMixMidi` |
| p.92 | Initialization | Missing | UTILITY's INITIALIZE (Sidecar's page: the console's is at power on with STORE and INC+ held): EXECUTE asks twice, then clears the scene memories 01-50 (the show's first fifty scenes), the user programs and both tables, the Edit Buffer to scene 00, Local ON, memory 01 shown; "Initializing Memory". `ld_promix_initialize` |
| Add-24 to Add-26 | User program dumps received | Answered, never stored | An effects, dynamics or EQ user program's dump is stored as that user program (a preset can't be), kept in the app settings. `fx_program_of_bytes` and the others, `Midi::take_program` |
| Add-29, note 18 | ALL | The scenes, the Edit Buffer, the setup and the tables | Also the 40 user programs, in the note's order (the scenes, the Edit Buffer, the two tables, the setup, the user programs), from the panel and in answer to the All request |
| p.99 | The Setup Memory's LOCAL ON/OFF, fader levels and MEMORY CONTROL CHANGE OUT settings | The panel's, lost with it | The console's (`Midi`): LOCAL ON/OFF for the session (ON at power on, p.86); LOCAL's fader levels (the faders stand there again under Local OFF) and MEMORY CONTROL CHANGE OUT's memory and data types in the app settings (`promixmidi.panel`); the setup dump carries LOCAL ON/OFF and MEMORY CONTROL CHANGE OUT's settings. MIDI SETUP, the tables and these load with the surface, MIDI running or not, and a received dump or a RESET saves them again |

Choices in the second round (Sidecar's): CUE's send pages keep the MIX frame ("Select a channel to
CUE") in MIX mode, as the other strips' do; "flashing" is the chosen item's highlight going on and off
(the guide doesn't say whether the text or its inversion flashes), and the current item is framed
meanwhile; the type in brackets is the preset last recalled on the slot or processor if it still has
that type, else the type's first preset (Sidecar's models stand for the console's types), padded to
13 characters for an effect and 15 for a processor as the two pictures print them; the EQ library's
current program isn't kept with a scene; MEMORY offers the Edit Buffer and the memories the show
holds; a received Memory Control Change Out request for a scene sends every data type; INTERVAL TIME
spaces requests as well as dumps, and the status line names the block last sent; LOCAL's sixteen
fader levels don't fit the guide's 26 Setup Memory bytes, so the setup dump leaves them out (bytes 16,
17 and 18 are LOCAL ON/OFF, MEMORY CONTROL CHANGE OUT's memory and its data types); MEMORY CONTROL
CHANGE OUT's data types start OFF, as p.87's picture; initialization keeps MIDI SETUP and MEMORY
PROTECT (p.92 doesn't list them), and removes the show's first fifty scenes (any past 50 move up).

Still missing or partial, most used first:

1. **The CUE function's pages for SEND3, SEND4 and SEND3-4** (p.53): Partial. An input, ST IN, a
   return and ST OUT have theirs; with a send as SEL CH the page shows the last EQ strip's.
2. **MEMORY CONTROL CHANGE OUT of a stored scene** (p.87): Partial. The Edit Buffer only; "Parameter
   not assigned." isn't shown.
3. **A chosen program, memory, mode or pair option flashing** (pp.22, 34, 51, 58, 63): Partial. It's
   framed or marked "?" instead.
4. **The program's type on a NAME page** (pp.36, 77): Missing (the effect's or processor's type in
   brackets under the name).
5. **The bulk INTERVAL TIME** (p.85): kept, not used (the messages go at once).
6. **Initialization** (p.92): Missing: clearing the scenes, user programs and tables at once.
7. **The Setup Memory's LOCAL ON/OFF, fader levels and MEMORY CONTROL CHANGE OUT settings** (p.99):
   the panel's, not kept.

Chapter by chapter:

| Chapter, pages | Item | Status | Notes |
| --- | --- | --- | --- |
| 1, pp.2-7 | PAD, GAIN, PHANTOM, MONITOR and PHONES levels, CUE/2TR IN, LCD contrast, the rear panel | Impossible here | Analog; the panel's analog row is drawn; the audio interface stands in, the strips' trim on the Universal Mixer |
| 1, pp.8-9 | The block diagram | Complete | The chains as drawn (the dynamics post-EQ, pre-fader on the inputs; before or after the fader on the outputs) |
| 2, pp.12-13 | FUNCTION, MEMORY and SEL CH; the display's left and right icons; cursor keys, wheel, ENTER | Complete | |
| 2, p.14 | [SEL], RTN / SEND's [SEL], the SEND keys choosing RTN / SEND | Complete | Fixed: SEND3-4 |
| 2, p.15 | The LCD functions | Complete | |
| 3, p.18 | Phantom, pad, gain | Impossible here | |
| 3, p.19 | METER's two displays, PEAK HOLD, the meter points, the LED meter | Complete | |
| 3, p.20 | PHASE | Complete | |
| 3, pp.21-24 | EQ: three bands, the Q table, SHELF, the band keys, ON | Complete | |
| 3, pp.22-24 | LIBRARY: 30 presets, 20 user programs, STORE from 31, names | Complete | Fixed: the chosen program flashes; the current one (=) is the strip's last recalled or stored |
| 3, p.25 | Faders: 128 steps, the sends in a SEND function, the fader icon | Complete | Fixed: the icon |
| 3, p.25 | ON | Complete | |
| 3, pp.26-27 | PAN's two displays, ST OUT's balance, a pair's dual knob, GANG / INDIVIDUAL, width | Complete | Fixed: the second display, [SEL] |
| 4, pp.30-33 | SEND1-2, PRE / POST, the returns' meters, EQ, CUE, ON, pan | Complete | |
| 4, pp.34-36 | Effects programs: RECALL, EFFECT EDIT, STORE (31-40), names | Complete | Fixed: EDIT comes back, ENTER twice; the type on PROGRAM NAME; the chosen program flashes |
| 4, pp.37-44 | The 30 presets and their parameters | Complete | The algorithms Sidecar's |
| 4, p.45 | SEND3, SEND4: the master, the meter, PRE / POST | Complete | |
| 4, pp.46-48 | SEND3-4 as a stereo pair | Complete | Fixed: its two displays, RTN / SEND |
| 5, pp.50-51 | CUE modes, group CUE, the sources | Complete | Fixed; Sidecar's choices above |
| 5, p.51 | CUE/2TR IN | Impossible here | A switch on the panel; Sidecar's monitor plays the solo bus |
| 5, pp.52-54 | The CUE function's information | Complete | Fixed: SEND3, SEND4, SEND3-4; SEL CH's STEREO over a pair |
| 6, pp.56-57 | Groups A-D, BAL ADJ, group CUE | Complete | Fixed: one group a channel, group CUE |
| 6, pp.58-59 | Pairs | Complete | Fixed: the warning; the chosen option flashes |
| 7, pp.62-65 | 50 scenes and 00, the Edit Buffer, EDIT, STORE with a name, RECALL, MEMORY PROTECT | Complete | Fixed: the refusals' messages; the chosen memory flashes |
| 8, pp.68-78 | Three processors, their types, PATCH, KEY IN, IN, GR, the patch points, 20 programs | Complete | Fixed: COMP EDIT comes back, ENTER twice, "still in use"; the type on COMP NAME; PATCH, KEYIN and the program flash |
| 9, p.80 | MIDI, ECHO, the indicator | Complete | Fixed: the indicator |
| 9, p.81 | MIDI SETUP | Complete | |
| 9, p.82 | PROGRAM CHANGE ASSIGN | Complete | Fixed: RESET |
| 9, pp.83-84 | CONTROL CHANGE ASSIGN, Channel and Register modes | Complete | Fixed: RESET; MODE sits on MIDI SETUP |
| 9, p.85 | BULK DUMP/REQUEST | Complete | Fixed: the page; INTERVAL TIME, the status line, cancelling |
| 9, p.86 | LOCAL ON/OFF | Complete | Fixed: the console's, its levels kept (3 above) |
| 9, p.87 | MEMORY CONTROL CHANGE OUT | Complete | Fixed: a stored memory, "Parameter not assigned.", its settings kept |
| 10, p.90 | The oscillator | Complete | Fixed: OFF when its page goes |
| 10, p.91 | BATTERY CHECK | Complete | Always OK: Sidecar keeps its memory on disk |
| 10, p.92 | Initialization | Complete | Fixed: UTILITY's INITIALIZE (Sidecar's page) |
| 10, p.92 | Fader calibration | Impossible here | Motors |
| App., p.96 | The LCD function map | Complete | UTILITY's and MIDI's menus |
| App., p.97 | The button protector | Impossible here | A sticker |
| App., pp.98-99 | Data types | Partial | Fixed: the Setup Memory kept; LOCAL's levels not in its dump (3 above) |
| App., pp.100-103 | Error messages | Complete | Fixed: the ones Sidecar can meet, "Parameter not assigned." and "BULK transmission will be cancelled." too; the CPU, MIDI framing and battery errors are the hardware's |
| App., pp.105-107 | Specifications, digital out | Impossible here | |
| Add-16 to Add-29 | MIDI data format | Complete | The dumps' bytes Sidecar's layout; fixed: received user programs stored, ALL with them; the Backup Memory dump not (2 above) |

---

## 4. Allen & Heath dLive

Status of the questions in `DLIVE_RESEARCH.md`: **none is settled by public sources.** A&H's support
articles refused automated reading, so what follows is mainly forum posts and search excerpts.

### The two open conflicts

- **Does a mix's compressor go pre/post PEQ?** Not settled. Forum users describe the option on
  **input** channels (the order is PEQ/Comp or Comp/PEQ, and that decides which Mix Source tap sees
  compression). None mentions mixes.
  **[Forum]** https://forums.allen-heath.com/t/dlive-input-compressor-routing/8084
- **Where does AMM's gain sit?** Only more of the same. A&H's AMM article says it uses its own
  post-fade gain element, affects post-fade sends and not pre-fade ones, and detects before the
  insert. That agrees with the guide's text against the diagram. Nothing independent.
  **[Maker-x]** https://support.allen-heath.com/hc/en-gb/articles/39867820612625-AMM
  - An older thread has a user saying AMM seemed pre-fader (console and firmware unclear).
    **[Forum-x]** https://forums.allen-heath.com/t/automatic-mixer/9149
  - PFL didn't work on channels active in AMM for one user on V2.11; another says it does. Unresolved.
    **[Forum-x]** https://forums.allen-heath.com/t/pafl-needs-to-work-on-channels-when-amm-is-engaged/32298

### Factory defaults

- **Mix Source default:** not found. Tap point is per mix (Post Preamp, Post Insert A Return, Post PEQ,
  Post Delay). One user found Mixes 1 to 8 weren't set to Post Delay, which is no statement of a default.
  **[Forum]** the routing thread above, and https://forums.allen-heath.com/t/tap-points/4635
- Sibling: an A&H forum reply says the **SQ's** default is Post PEQ.
  **[Forum-x, sibling]** https://forums.allen-heath.com/t/sq-5-ducker-routing-issue/12658
- **New Aux sends pre or post-fade:** not found for dLive. Sibling: on the **iLive**, users say Auxes
  default post-fade. **[Forum, sibling]** https://forums.allen-heath.com/t/aux-pre-post/966 and
  https://forums.allen-heath.com/t/change-aux-sends-to-pre-fade/599 . The dLive Surface Getting
  Started Guide (Issue 4, p.12, held) covers toggling only, not the default.
- All Pre/Post at once: hold Pre/Post and press a master Mix or Sel.
  **[Forum]** https://forums.allen-heath.com/t/aux-sends-global-pre-post/11638

### Ranges and tapers

- **Dyn8:** no published ranges found. Effects add-ons on the SQ are said to come from the dLive
  range (see section 5), so the RackExtra numbers remain the nearest guide.
- **Effect knob ranges:** nothing beyond what `DLIVE_RESEARCH.md` already holds.
- **Manual compressor attack and release:** not found. Sibling figures: Qu-32 attack 300 µs to 300
  ms, release 100 ms to 2 s. **[Maker-x, sibling]**
  https://www.allen-heath.com/content/uploads/2023/06/Qu-32-v1.8-Chrome-Technical-Datasheet.pdf
- **Automatic compressors:** the designer (iLive, 2011) said the Vocal mode trades attack speed for
  low distortion, so it's slow on fast transients; for a fast compressor with acceptable distortion he
  suggests 16T; auto modes use smoothing and modelling, not fixed attack/release. No numbers.
  **[Forum, sibling]** https://forums.allen-heath.com/t/compressor-type-profile-specifics/890
- **Surface fader taper:** not found. Hints only:
  - On a **GLD** photo, list posters noted -20 to -30 takes much more travel than -10 to -20 and
    called it a custom taper. **[Forum-x, sibling]**
    https://lists.linuxaudio.org/archives/linux-audio-dev/2014-August/035159.html
  - A QLab post gives a fader-to-MIDI mapping, value = (dB + 54) / 64 x 127, console unstated. That's
    the protocol's scale, not a physical taper. **[Forum-x]**
    https://groups.google.com/g/qlab/c/mLLheQdHQtc

### What Director shows (not downloaded)

- Launch coverage (V1.2, June 2016): touch-friendly, mirrors the Surface layout, resizable fader
  banks; used to prepare shows offline or mix from a Windows tablet. **[Review]**
  https://audioxpress.com/news/allen-heath-introduces-surfaceless-mixing-and-preamp-modeling-for-dlive
- It copies the desk's layout, one fader bank at a time. Since V1.42 a "Windowed" option in the System
  menu lets faders and touchscreen view run on separate screens, and more than 12 faders fit.
  **[Forum]** https://forums.allen-heath.com/t/dlive-director-fader-screen/5790
- Channels not assigned to the Surface can't be edited; soft keys are large and take space; the I/O
  tab's zoom steps jump. **[Forum]** https://forums.allen-heath.com/t/where-is-it/4904
- Offline it's a full system; online it's a surface only; an offline system can't drive an online
  Surface. **[Forum]** https://forums.allen-heath.com/t/console-in-off-line-mode/6886
- No detailed public walkthrough of its screens was read.

### Also noticed

- A dLive forum thread (still active in 2026) complains the reference guide's PDF is gone, and A&H's
  old V1.9.2 PDF URL now returns 404. The web version may be the only official one.
  https://forums.allen-heath.com/c/dlive/7

### Couldn't find

Mix Source factory default; dLive's pre/post-fade default; Dyn8 ranges; effect knob ranges beyond
those held; the Surface's fader taper; manual compressor ranges; anything settling either conflict.
A console or Director would settle most of these.

---

## 5. Allen & Heath SQ-5

Nothing here is about the SQ-5+, which the owner keeps out.

- All DEEP and FX add-ons come from the dLive range, says a forum reply pointing users to the dLive
  guide's DynEQ4 section. The poster reads as A&H staff but isn't labelled so. **[Forum]**
  https://forums.allen-heath.com/t/user-manual-for-dyneq/13784
  So the RackExtra ranges in `DLIVE_RESEARCH.md` (MultiBD, DynEQ4, De-Esser, Bucket Brigade, Echo,
  Hypabass) are the best available, as a **sibling** figure.
- The SQ guide's add-ons chapter we hold is only about 1,100 characters of text and gives no ranges.
- DEEP compressors named as Opto, 16T, 16VU, PeakLimiter76, Mighty, OptTronik, Bus.
  **[Dealer listing, excerpt; SQ-Rack, sibling]** https://stagesupply.co.uk/?p=71
- MIDI over TCP: port 51325 for non-A&H clients. **[Maker-x]**
  https://support.allen-heath.com/hc/en-gb/articles/47793519540497-SQ-MIDI-Protocol-V1-6
- No authentication on that port, and sending the Bank + Program bytes for Scene 1 recalls it. From
  excerpts of these threads, exact post not pinned down. **[Forum-x]**
  https://forums.allen-heath.com/t/tcp-protocol-spec/13701 ,
  https://forums.allen-heath.com/t/sq-api-midi-tcp-ip-control-documentation/15136 ,
  https://forums.allen-heath.com/t/sq-preset-reacll-from-ahm/14150
- Bitfocus Companion SQ module, MIT licence (no protocol detail on its main page).
  **[Maker of module]** https://github.com/bitfocus/companion-module-allenheath-sq

### Couldn't find

Control ranges specific to the SQ's add-ons; ranges for the DEEP compressor models.

---

## 6. Behringer WING

Against the list in `UNIVERSAL_MIXER.md`, "Still open from the WING work".

**Source. EG:** WING Effects Guide, firmware 3.0 (V0.0), from Thomann's document store (saved, see
end). https://images.static-thomann.de/pics/atg/atgdata/document/info/599924_m_be_0603-aen_wing_effects_guide_dark1_ww.pdf

- **STARTUP-skip key: answered.** Hold **LIBRARY** while powering on: the console doesn't auto-load
  STARTUP show, snapshot or snippet files. **[Maker-x]** WING manual excerpts,
  https://www.manualowl.com/m/Behringer/WING/Manual/613436 and
  https://manuals.online/behringer/music-mixer/wing/user-manual/toyu (excerpts garbled, so check).
  The excerpts say Behringer's remote protocol document describes the same bypass. Also from them:
  hold **CLR SOLO** at power-up to skip the saved state (for boot loops).
- **VSS3 preset list: not found.** EG says only that it's based on the TC Electronic Reverb 6000, is
  true stereo, has presets on a menu loaded with Load, and has an expand arrow for early reflection,
  tail, modulation and general controls. It lists no names. **[Maker: EG]** A Russian community guide
  to 3.0.5 doesn't either. https://m.vk.ru/@tridentsound-rukovodstvo-po-effektam-wing-chast-1
- **Reverb or delay tail on bypass: not found.** Not covered in EG or in posts read.
- **EXTERNAL effect LATENCY unit: not found.** EG calls it a knob to time-align the wet and dry
  signals and states no unit. **[Maker: EG]** One reviewer measured about 1.14 ms extra through
  the External FX route with Waves SuperRack, which doesn't reveal the knob's unit.
  **[Measured, excerpt]** https://drewbrashler.com/?p=42827
- **Sources recalled with ROUTING: partly.** The manual's colour legend: blue is recalled with a
  snapshot, grey isn't, red is protected by Safe. Nothing specific to sources. **[Maker-x]** as above.
- **FX / CHAN preset show items:** a channel preset can go to any strip.
  **[Forum-x]** https://behringer.world/viewtopic.php?p=6375
  Show Control (firmware 2.0 on) groups snapshots, snippets, recordings, FX and channel presets, per
  a search excerpt whose page wasn't identified. Where each item loads isn't stated anywhere found.
- Other facts in EG: Premium effects need external memory and only run in slots 1 to 8; standard
  effects run in all 16. Gate, compressor and EQ plug-ins add no channel latency; effects in an insert
  may add a very small delay. **[Maker: EG]**

### Couldn't find

VSS3 preset names; tail behaviour; the LATENCY unit; WING Edit's COMPACT fallback; whether a real
console stores newer firmware's parameters or snaps values to steps; the DAW-mode escape. The Windows
repaint seam and the storage and snap questions are Sidecar's own, not web questions.

---

## 7. Behringer X32

- **Latency [Measured]** (pink noise, dual FFT, 48 kHz, X32 Compact, firmware 1.15, 2014):
  https://trbtr.de/pmw/pmwiki.php/Text/X32 . AD in to DA out 0.83 ms in every routing tried;
  tap point didn't matter; with a GEQ in any insert 1.50 ms; via S16 stage box AD 0.93 ms, S16 AD and
  DA 1.04 ms; Aux in to DA out 0.85 ms. **Note: X32 Compact, a close sibling.**
- Published figure: 0.8 ms local, 1.1 ms networked. Seen in a search excerpt of a product listing or
  manual, page not pinned down (possibly https://www.adorama.com/bex32k.html ). **[Maker-x]**
- **Not the X32's own effects:** Waves plug-ins through the X-WSG card add 0.67 ms (compressors) to
  1.42 ms. **[Blog tied to Waves, excerpt]** https://drewbrashler.com/2017/waves-x-wsg-latency/
- Round trip via USB: 8.9 ms at a 64-sample buffer at 48 kHz, against 4.4 ms for an RME Babyface.
  **[Measured, Forum-x]** https://forum.rme-audio.de/viewtopic.php?id=39427
- X-Dante to stage box, round trip 4.5 ms by Smaart. **[Measured, Forum-x]**
  https://www.behringer.world/viewtopic.php?p=7663
- **Fader law [Forum-x, transcribing Maillot's OSC document p.132]:** float f (0 to 1) to dB, in four
  straight pieces: f >= 0.5: 40f - 30; 0.25 to 0.5: 80f - 50; 0.0625 to 0.25: 160f - 70; below
  0.0625: 480f - 90 (bottom is off). Checked: 0.75 is 0 dB, 0.5 is -10, 0.25 is -30, 0.0625 is -60.
  https://behringer.world/viewtopic.php?p=8838 and https://behringer.world/viewtopic.php?p=11070
  (not openable here; confirm against the document).
- **Open-source and protocol projects:**
  - Patrick-Gilles Maillot's X32 tools and an OSC-only X32 emulator: GPL v3 or later per the README.
    https://github.com/pmaillot/X32-Behringer . Some compiled utilities on his site are separately
    freeware for non-commercial use. https://www.sites.google.com/site/patrickmaillot/x32
  - His unofficial OSC protocol document (updated June 2021), the de facto reference. See Documents
    to consider.
  - Bitfocus Companion X32 module, MIT. https://github.com/bitfocus/companion-module-behringer-x32
    (its changelog mentions a fader curve update, with no values on the page).

### Couldn't find

Any published measurement of the X32's EQ curves or its compressor behaviour (attack, knee, ratio).
Beware false matches: a "Wadia X-32" measurement page is a different product entirely.

---

## Saved to `C:\Users\schul\Claude\Sidecar-reference\`

Downloaded on the owner's later permission, each in its own new folder, none in the repository.

| Saved at | Source | Size |
| --- | --- | --- |
| `yamaha-02r\service-manual-1995\yamaha--02r--service--ID9851.pdf` | https://www.lost-manuals.com/pdf/yamaha--02r--service--ID9851.pdf (via https://www.lost-manuals.com/en/manufacturer/yamaha/02r) | 12.4 MB, 205 pp |
| `yamaha-01v\service-manual-1997\yamaha--01v--service--ID9893.pdf` | https://www.lost-manuals.com/pdf/yamaha--01v--service--ID9893.pdf (via https://www.lost-manuals.com/en/manufacturer/yamaha/01v) | 10.6 MB, 145 pp |
| `yamaha-02r\photos-sos-1996-02\` (5 JPEGs named in section 1) | Sound On Sound's image store, from https://www.soundonsound.com/reviews/yamaha-02r | 1.8 MB |
| `behringer-wing\effects-guide\wing_effects_guide_thomann_599924.pdf` | Thomann URL in section 6 | 12.7 MB |

Notes: lost-manuals says its manuals are for personal use and meant for qualified technicians.
Both service manuals are image-only scans with no text layer. The Sound On Sound photos are the
magazine's, for private reference only.

## Documents to consider

Not downloaded. Owner to decide.

| Document | URL | Size | Why it was left, and what it offers |
| --- | --- | --- | --- |
| Unofficial X32 OSC Protocol (Maillot, June 2021) | https://drive.google.com/file/d/1Yt_S1mpPt3CAzeq3Dnpe_IqctQ-1GlTz/view?usp=drive_link | Not shown | A personal Drive, not a maker's site or library. The standard X32 protocol reference, with the fader law at p.132 |
| X32 OSC Remote Protocol (Behringer) | http://www.behringer.com/assets/X32_OSC_Remote_Protocol.pdf | Not shown | Old forum link, not checked. Maker's own protocol document, if it still exists |
| OSC Remote Control Documentation for WING (Maillot, 2020) | https://drive.google.com/file/d/1-iptgd2Uxw4qPEbmegG2Sqccf8AbRRfk/view | Not shown | Named in search results only |
| VSS3 TDM manual (TC Electronic; sibling of WING's VSS3) | https://service-tcgroup.tcelectronic.com/media/VSS3_TDM_US.pdf | Not shown | Host didn't resolve from here. May show the original's preset names |
| ProMix 01 Service Manual | https://www.emanuals.com/yamaha-pro-mix-01-service-manual.html | Not shown | Paid storefront, unverified |
| dLive Firmware Reference Guide V2.1 (third-party copy) | https://manuals.plus/m/36e4e47b9bec34063dbe44a6efc3a6e00f4434016d5566daa6d6fb9cce10cd75 | Not shown | Not confirmed official, and refuses automated reading. Would help the dLive defaults search |
| dLive Firmware Reference Guide V1.9.2 (third-party copy) | https://manualmachine.com/allenheath/dm0/27244858-allenheath-dlive-firmware-reference-guide-v1-9-2 | Not shown | Older; A&H's own copy is now 404 |
| SQ MIDI Protocol, Firmware V2.0.3 (web article) | https://support.allen-heath.com/hc/en-gb/articles/47793537575953-SQ-MIDI-Protocol-Firmware-V2-0-3 | Web page | Newer than the V1.6 held, but it may belong to the SQ+ line. Owner to say whether it is wanted |

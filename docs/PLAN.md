# What's left to do

The working list, in the order we plan to do it. Written November 2026; cross things off as
they land. The detail behind each console is in `UNIVERSAL_MIXER.md` and `DLIVE_RESEARCH.md`.

## 1. Save and try what exists

- [x] Commit the 01V, dLive and fast-build work.
- [x] XENYX Q1202USB: blocks, routing, panel, console tape and scenes (first analog mixer). The panel's jacks (MAIN OUT, FX SEND, CTRL ROOM, PHONES, 2-TRACK OUT, the stereo inputs) patch to the interface's ports; CTRL ROOM is its own path, with the monitor keys; one calibration table in dBu and a measurement kit (`q1202_measure`, `tools/q1202/MEASURING.md`).
- [ ] Q1202USB: measure the owner's mixer with the kit and paste the table in (preamp gain range, compressor law, EQ widths, soft clip, fader and LEVEL laws, pan, the USB codec's level); map the measured attack and release onto Sidecar's settings (not written yet).
- [x] Push the commits (gh is signed in as Audbol on this PC).
- [x] Try test.6 by hand: the 01V's surface first, then the dLive.

## 2. Finish the 01V (while the console is on hand)

- [ ] LCD photos of the remaining pages.
- [x] MEMORY's scene page, RECALL UNDO (the engine's recall undo: `Show::undoRecall`).
- [x] Pages turn with a repeated key press. EFFECT edit, library and PRE/POST, AUX PRE/POST.
- [x] UTILITY: the oscillator (on the engine, with burst noise and bus priority), preferences.
- [x] OPTION page 2: CH 17-24's routing, sends with PRE/POST, attenuator and 2-band EQ.
- [x] MIDI's pages: SETUP, PROGRAM CHANGE, CONTROL CHANGE, BULK, LOCAL CONTROL (its OFF isn't built).
- [x] Pages: SETUP's five, OPTION's five, PAN/ROUT's bus masters and OMNI OUT, OUTPUT DELAY, the libraries' STORE and
      TITLE EDIT, the rest of the preferences. Fader and [ON] groups, pairs, REMOTE page 1, 2TR IN, CH 13/14's FLIP.
- [x] The EQ and dynamics libraries' 40 presets each (the manual's tables as values), user programs 41-80
      kept with the console's memory; CH COPY (VIEW page 3); the OMNI OUTs' delays; several monitor
      sources at once, ST CASCADE IN among them; STEREO CASCADE; the dynamics on REMOTE page 1; REMOTE's
      MMC CONTROL (page 2) and USER DEFINE (page 3, with learning a received control change).
- [x] MIDI: parameter changes, control changes, program changes, bulk (scene memories, setup, the
      two tables, the EQ and dynamics libraries' programs, a channel's current EQ and dynamics, an
      effect, REMOTE's banks and locate points), the libraries' function calls (recall both ways,
      store, titles), MMC, USER DEFINE strings. Sidecar's bytes inside the dumps.
- [x] Note On for effects (FREEZE, the dyna effects' MIDI source), the fader and LCD remotes (type 0x03)
      and the key remote's panel keys, cascade links (type 0x04, on a second MIDI port), the effects
      library's MIDI (its recall and store calls, its program dumps), the remote meter; the STEREO OUT
      delay's two sides apart; the monitor's own LISTEN (PFL); REMOTE page 1's delay MIX and FB GAIN, the
      OMNI OUTs' delays, the aux pans and BALANCE; AUX 1/2 and 3/4 paired with their own pan page.
- [ ] Still open: LOCAL CONTROL off (it needs the surface to show and drive a second whole mixer, the
      "Universal Mixer as a remote" item in section 8, starting with the 01V; until then meter data
      received is ignored and MIDI page 5 stays at ON); a check of the OMNI OUT delays' page.

## 3. Finish the dLive

Structure:

- [x] Mixer Config and IP Stereo Config.
- [x] Each mix's Ext In and Mix Source (Bus mixes, from sockets).
- [x] Main modes: LR+Msum, LR+M, LCR, LCR+, 5.1, None; PAFL busses counted in Mixer Config. The engine
      side: the screens don't offer them yet (FFI: `ld_show_apply_dlive_structure`).
- [x] Ext In from mixes and PAFL. Mix Source on the Matrices and Main.

Processing:

- [x] NEQ-12 (the engine's EQ parameter limit grew to 64).
- [x] Dyn8's DSP and model (`DLVDYN8`, `dlive_fx`), on Universal.
- [x] A dLive's 64 Dyn8 engines in the signal path (engine side, `livedaw_engine::ufx`): an array of their own,
      an insert names Dyn8 n as FX `64 + n`; each with a key source; in shows and scenes.
- [x] Screens for the Dyn8 engines: Ins A and Ins B pick one (an engine another insert has is dimmed), with its panel
      (a multiband page and a dynamic EQ page) and key source; on both surfaces. The layout is Sidecar's: no public picture
      of the console's own Dyn8 page.
- [x] The two preamp models.
- [x] AMM, NOM and D-Classic.

Effects:

- [x] The 20 RackExtra effects. Ranges and algorithms are largely Sidecar's reading.
- [x] The RackUltra models and channel strip DSP (`dlive_fx/ultra`), the 11 models on Universal.
- [x] A dLive's 8 UFX engines in the engine: FX 17-24 (a dLive has 24 FX now), their strip around the device, sends and
      returns (24 FX returns), the Global Key, MIDI notes and key sources; in shows and scenes.
- [x] Screens for the UFX strip, the key source and the Global Key: a UFX page on the Processing screen (an Aux strip's
      UFX tab, or the Overview's UFX tile) with the engine, its device, the strip's five sections, the key source, the
      Global Key and note keys; MIDI notes from the MIDI inputs reach the devices. Sidecar's layout, not the console's.
- [x] The RackUltra card's 8 extra stereo send mixes and 8 return channels as strips of their own (the UFX sends after
      the mixes, outside the 64, each feeding its UFX engine; FX returns 17-24); older dLive shows get them on loading.
      Not done: their MIDI over TCP addresses (the protocol puts UFX sends and returns at N+4; the note numbers aren't
      known here).
- [ ] A Mixer Config change resets the UFX sends with the mixes; keep their settings if the console does (an owner question).

Console features:

- [x] MIDI over TCP (`livedaw-ahmidi`): TCP 51325 (MixRack) and 51328 (Surface), the protocol's whole message set,
      replies and state feedback; the Surface's Cue List Recall (a cue by its Surface Recall ID). Not done: its TLS ports
      (51327, 51329), the Surface's Go/Next/Previous, the pad, UFX, Mains 2-6, MIDI Strips.
- [x] Engine and shows: Source Selectors, ABCD inputs, Direct Out options, Group to Group's source point,
      Follow Main Pan, stereo image modes.
- [x] Their screens (the guide's pictures; not yet seen against a console): the Processing screen's Ext In tab on a mix, ABCD
      and Stereo Image on Preamp, a Routing tab (a channel's Direct Out and the console's source point and follows; a mix's
      Mix Source and Follow Main Pan), MixRack > Audio > Source Selector live, the MIDI channel and the MIDI over TCP
      connections on MixRack > Network (the console has them on Utility > Control > MIDI). FFI getters for the selectors
      (`ld_selector_output`, `_source`, `_fades`).
- [x] Group to Group's source point: a Group's Processing > Routing tab (Post Comp or Post Delay; no picture of the console's).
- [x] Screens for what had none: a channel's 5.1 panning (panning mode, the 5.0 picture, Divergence,
      LFE and Non-LFE levels) and LCR+ panning, SigGen and Talkback on the Ext In tab, a Source Selector member's own name and
      colour, the Follow and ABCD settings behind a held Setup key.
- [x] The Main mode's strips on the surfaces: a C1500's mix layer ends on LR and makes room beside it for M or C, LFE and
      Ls/Rs; a C3500's last layer has the four. Strip Assign shows the same.
- [ ] Mute Group override: no public description of how it works (firmware V2.11).
- [ ] Group to Group's added delay of 4 or 8 samples, and which source point has which.
- [x] Its own surface, started from photos of a C1500. Its keys and rotaries work; its screen hosts
      the Universal pages.
- [x] The C3500's own surface, the default for a dLive, from photos of a real one: 24 strips in two
      banks, two touchscreens, soft rotaries. The C1500 stays, a key on each switches between them.
- [x] Copy, Paste, Reset, Safes, Freeze and the GEQ on the faders, on both surfaces. The held keys latch.
- [x] The left screen's PEQ page and the right screen's Scene Manager, matched to photos.
- [x] MixRack's Config and Audio tabs, from photos. Dimmed where Sidecar has no counterpart: Network's IP settings,
      User Profiles, Audio Sync.
- [x] The Meters page and its RTAs, from photos; the four PEQ bands on View. Sono, LF Damp, Dual View, the
      ballistics knobs and the User pages' Setup aren't built, and UFX stays idle until RackUltra.
- [x] MixRack's Talkback, Mute Groups, SigGen and Controllers tabs, from the Reference Guide V1.9's pictures, with help for
      each MixRack tab.
- [x] The C1500's screen in the same style: Processing, Scenes, Meters, MixRack and I/O in one frame, from photos; Routing, FX,
      Ganging, Util/Shows, Library, Setup and Listen in the same frame.
- [x] SoftKeys and the custom rotaries assignable (Setup lit and the key, or the Surface page), Strip Assign, Help, the right
      screen's View, the Scene Manager's Lock and Copy/Paste. Strip Assign and the assignments live in Sidecar's settings, per
      surface, until the show file can hold them; Lock lasts while the show is open.
- [x] Gate and Comp tabs in the console's layout, from Sound On Sound's pictures of Director: the gate's Side Chain
      Source panel (key, filter, HPF/BPF/LPF), its times over the curve with Threshold and Depth beside it, the gain
      reduction meter, Library and In; the comp's Parallel Path (Dry, Wet), SCF (the side chain), Library and In. The
      emulations' faceplates aren't drawn (the maker's artwork).
- [x] The other processing tabs from the Reference Guide V1.9's pictures: Overview (a panel a section with its graph, a
      touch opens it), Preamp (Channel Source with Apply and Cancel, Socket Preamp, Trim, Stereo Image, ABCD), Filter (HPF and
      LPF panels under the graph), Ins A/B (In, Unassign; Send and Return), Delay (every input's, 32 to a page, or every mix's of a
      kind). Dimmed, nothing behind them: Pad, Preamp Scene Recall Safe, Preamp On Surface, Gain Tracking, RF Info, Operating Level.
- [x] Bank (the guide's columns of the bank's strips).
- [x] The right screen's Routing page from the guide's pictures (chapter 6): an input's sends overview and controls, DCAs and
      mute groups, Direct Out; a mix's Source Point, sends from inputs, FX returns and groups, its own assignments, Follow Main Pan
      Settings. On both surfaces (the I/O patch matrix stays on I/O).
- [x] The right screen's other pages in the console's own style (`DLivePages`, `DLiveSetupPages`), on both surfaces:
      FX from the guide's pictures (chapter 4: the slots, Front Panel with the device's controls, Back Panel's Unassigned, Insert
      and Mix->Return with Apply, View Outputs; Library, Store New; the insert's In, Dry/Wet and meters, or the send's and the
      return's meters, PAFL, Mute, faders and the return's PEQ); Ganging (chapter 8: 16 gangs of inputs or of one kind of mix,
      twelve attributes, the surface making the members follow each other); Util/Shows (chapter 11: Show Manager with the FoH,
      Mon, Surround and FoH LCR+ templates laying out the mixes, a USB folder and the copy keys, Library Manager, History as
      Sidecar's log, Firmware, MIDI); the Library window (Factory, User, USB for a channel, its gate, PEQ or compressor, or an FX
      unit); Setup (chapter 10: Surface Prefs with the custom rotaries and Layer Link, PAFL with its preferences on the strips'
      PAFL keys, SIP and Solo Safe, USB Audio, I/O Port as the audio device, Audio Sync, Sidecar's preferences); Listen (the
      selected strip's PAFL, gate key and comp key, the PAFL tab, the monitor outputs). Sidecar's own Setup and Monitor pages sit
      behind a key on Setup and Listen for what the console has no page for.
- [x] Gangs saved with the show and recalled by scenes; Global Scene Safes' Other tab (Ganging, Talkback Groups).
- [x] No Sends On Faders and DCA Spills (Spill Active, Order, Frozen Strips In Spill, Place DCA On Surface, Layout, Right To
      Left; Sidecar settings, `dlive.noSendsOnFaders` and `dlive.spill*`). The surfaces' Talk keys follow the Switch Mode.
- [ ] Still dimmed on those pages, nothing behind them: Global Tap Tempo, Mix Follows Input PAFL (its meaning isn't clear from
      the guide), PAFL Number (one PAFL system), Display Parameter Values On LCD, Roles, Dimmer, MCA Spills (Sidecar has no
      MCAs), Metering Ballistics, Network, Target MixRack, Utility's Date/Time, Calibration, Diagnostic and Security, factory
      libraries, Allow Surface Only Recall.
- [ ] DCA Spills: the Active Mix display's red square during a spill.
- [x] Scenes' other tabs and the I/O page from photos. Update stores into chosen scenes; Global Safes works by
      whole rows and columns; Outputs and Inputs patch for real.
- [x] dLive routing grid: drag the page to move around the whole matrix (owner), on both surfaces. The I/O page's grids still to check.
- [x] Scene Manager: Undo Go, Lock, Copy/Paste, Copy Filter To, Embedded Recall, Custom MIDI (MIDI port; not over MIDI over TCP), the list's icons,
      the Setup preferences, Reset+GO, Import from a show and Update's Range work. Update's Auto Tracking (with its pop-up) and Relative
      mode (`scope::apply_changes`). Cue lists (`livedaw_session::cues`, saved with the show): the Cue List Editor as photographed, and the
      Scene Manager showing a list, with Next, Prev and GO following its cues.
- [x] Cue lists' loose ends: a Cue List Recall over MIDI over TCP (Surface port) recalls the cue with that Surface Recall ID
      (`ld_ahmidi_take_cue`); the Scene Manager's Cues side tab; the Cue List Editor's scene filter (All Scenes, Not in This List,
      In a list). The side tab and the filter's choices are Sidecar's reading.
- [x] Tie Lines (input sockets straight onto outputs) and Virtual SoundCheck (the recorder's playback channels into the
      input channels, a key per channel on Preamp); Record Send stays dimmed.
- [ ] Scenes, still to do: Actions (no public description).
- [x] The RTA on the PEQ graph (PEQ+RTA1, purple with its peaks).
- [x] Help.

## 4. Bring the older surfaces up to the 01V's standard

- [x] ProMix 01's panel and 240 x 64 dot LCD, from the owner's photos. Its LCD shares the 01V's fonts.
- [x] ProMix 01: METER, PAN, COMP and EQ dot for dot from the owner's LCD photos; panel colours sampled.
- [ ] ProMix 01: check the other LCD pages against the owner's console. Meanwhile they follow the User's Guide's
      pictures, which are dot-exact (with screenshots on, a test writes Sidecar's dots for each pictured page). Done:
      SEND1 and SEND2 with their EFFECT EDIT pages, SEND3, SEND4 and SEND3-4, the EQ library, PHASE, METER's second page,
      the UTILITY and MIDI menus and title bars, MIDI SETUP (MODE moved to CONTROL CHANGE ASSIGN). Still to match: the
      CUE pages (pp.51-54, a whole channel strip beside the settings), PAN's second page, SEND3-4 PAN (p.47), COMP EDIT,
      GROUP, PAIR, the scene memory pages, the NAME pages, the other MIDI pages (PROGRAM CHANGE, CONTROL CHANGE, BULK,
      LOCAL, MEMORY CC OUT; CONTROL CHANGE ASSIGN as its picture) and the UTILITY pages.
- [ ] ProMix 01: after those pages, what the guide has that Sidecar lacks (`CONSOLE_RESEARCH.md` section 3), and a first
      try on the owner's console over MIDI.
- [x] ProMix 01: audited against its User's Guide (`CONSOLE_RESEARCH.md` section 3). From it: CUE's modes (MIX, LAST CUE,
      ST FIX) and group CUE on the monitor's solo bus; the console's messages (read-only, protected, a cancelled patch, a
      patch in use, Duplicate Grouping, TX off); BULK DUMP/REQUEST from the panel; RESET of the program and control change
      tables; SEND1-2's and COMP's EDIT coming back, ENTER twice to leave; PAN's second display and [SEL] on PAN and PHASE;
      SEND3-4's two displays, RTN / SEND and SEL CH as a stereo pair; the flashing fader icon; the MIDI indicator; OSC off
      with its page.
- [x] ProMix 01, the audit's second round: CUE's pages for SEND3, SEND4 and SEND3-4 (and STEREO over a pair in SEL CH);
      MEMORY CONTROL CHANGE OUT of a stored scene, "Parameter not assigned."; a chosen program, memory, mode or option
      flashing until ENTER; the type in brackets on the NAME pages; INTERVAL TIME between bulk blocks, the status line
      and cancelling; UTILITY's INITIALIZE, asked twice; the Setup Memory's LOCAL and MEMORY CONTROL CHANGE OUT kept;
      received user program dumps stored; ALL with the user programs.
- [x] ProMix 01, the audit's rest: LOCAL's fader levels (and all of MIDI SETUP) in the setup dump; the Backup Memory dump.
- [x] 02R's colours, plates and hood, from public photos (no console to photograph).
- [x] 02R: its LCD as dots, 320 x 240 (counted from photos of its pages, `CONSOLE_RESEARCH.md`), 4:3, in the photos' look.
- [x] 02R: audited against Yamaha's own Version 2 Owner's Manual (`CONSOLE_RESEARCH.md`); the EQ, dynamics, effects and channel
      libraries on their own pages with their UNDO and CLEAR, SCENE 1/5 with TITLE EDIT and Memory Protect, PAN's gang by ENTER.
- [x] 02R, from that audit: VIEW 1/2 as its picture (ROUTING, DELAY, PAIR, the groups, the sends' PRE / POST, the curves);
      EFFECT EDIT's knobs; DYNAMICS' KEY IN map; scene CLEAR and the scene UNDO (U); the PAN keys on a mono pair; MIDI 3/5
      Bulk Dump & Request, 5/5 Remote (BUS/AUX MASTER), Fader Start; Memory Protect ignoring a scene's bulk dump; a library
      recall over MIDI filling the UNDO.
- [x] 02R, from that audit: AUTOMIX 1/7 to 7/7 (V2 MAN pp.137-156) on Sidecar's automix, now shared with the DM2000
      (`livedaw-automix`): FADER (with the sends), CH ON, PAN, EQ and SURROUND takes of the channels armed with [SEL],
      the scene and library recalls; AUTO REC, REC, PLAY, STOP, ABORT; INT, MTC and MIDI Clock, Frames, Offset, INT
      Start Time; END, RET and its time, ABSOLUTE / RELATIVE; the current mix, its UNDO and 16 memories (480K), NEW;
      Fader Edit with MOTOR; Event Copy (ERASE, COPY, MOVE / MERGE, TRIM); the two Event Edit lists with SYNC, CAPTURE,
      LOCATE, INSERT; Time Signature; TOUCH SENSE EDIT. The show keeps it (`<ConsoleData>`, not the scenes).
- [x] 02R, still from that audit: MIDI 5/5's remotes for MMC, the mixers and the GM tone generator; the channel library's
      and the automix's bulk dumps; the automix memories' recall and store over MIDI (V2 MAN pp.270-271); AUTOMIX's MIDI
      Remote events (p.147) and its other preferences; the 02R link; scenes keeping the remotes' settings; the page counts
      of SCENE, UTILITY and DIGITAL I/O.
- [ ] 02R: MIDI 5/5's XG, effects and DAW remote pages are kept but send nothing: the manual doesn't give their messages.
- [ ] 02R: SCENE 4/5's Input Patching for real, above all a TAPE channel taking its bus out (bus out monitoring,
      subgroups) with the manual's feedback check. It needs a bus-to-channel path in the engine.
- [ ] 02R: carry on the V2 manual audit: a pass over chapters 11-13 for details the earlier audit marked Complete.

- [x] An accuracy pass over the 01V, ProMix 01, 02R, SQ-5 and X32, against photos and manuals.
- [x] From that pass: the 02R's LCD is 4:3 now; the SQ-5's knobs are fluted silver with the jewel in the middle.
- [x] Still open from it: 01V D routing, group boxes and KEYIN work now (D lights with the channel's direct out on an output; VIEW's group switches are the GROUP page's; KEY IN picks SELF or CH 1-16).

## 5. The Universal Mixer's interface

The owner wants a lot of work done here; what comes first is theirs to say.

- [x] A first pass over every view: keys that stayed dark, collisions, the inspector's and the block editor's layout; the
      first main pinned, sends on fader, DCA spill, the show's keys beside the view keys, scene SKIP / LINK / tag / fade / notes,
      PATCH 1:1, strip copy and paste; CONTROLS (the custom controls, played here; CC EDIT embedded).
- [x] Second pass: scene scope and recall safes, a snippet's items, banks and JUMP, FX bypass on the tiles, ROUTING's levels,
      crosshair and range drag, light theme and MENU.
- [x] Third pass: the recorder, CC EDIT, INTERFACE pages and WING pop-ups in the Universal theme (light and dark), LIBRARY /
      RECORDER / SETUP spacing checked at 1280 x 720, 1500 x 900 and 1920 x 1080, the view and each view's page kept when the theme
      changes; pop-ups from a section window too, over that window.
- [x] Universal Mixer: a design pass so it looks and works like a professional tool (owner, November 2026): consistent type, spacing and colour across every view, polished meters, faders and keys, and every feature you would expect.
- [x] Any console's blocks on any console (`ProfileSpec::run_models`, `UNIVERSAL_MIXER.md` "Foreign models"): lists, tags, shows, remote-mode guard. The X32's HOME tabs show a foreign gate, compressor or EQ as a page of its own (six parameters on the encoders per layer). Still to do: the other surfaces' own pages for a foreign block (today inert or by parameter id), and trying a swapped show on a real X32 (remote control hides them).
- [x] A built-in benchmark (owner, November 2026): measure this computer at the chosen sample rate and buffer size (DSP cost per block and per console, how many channels of each console's processing fit, effects, plug-ins, multitrack recording to disk, the interface's frame rate) and report it plainly with recommendations (buffer size, channel counts, what to switch off). Very thorough, and shows everything as it runs (owner): each test live with its progress, the measured times and loads, a log, and the full results kept and exportable.
- [x] A plug-in block type (owner, November 2026): a block in any strip's chain that hosts a VST3, AU or LV2 plug-in (or a chain of them) directly, without an FX slot: its editor, bypass, latency compensation, the sandbox option, saved with shows and scenes, and a card in the Universal Mixer.
- [ ] Universal Mixer user-defined layers (owner, November 2026; big; steps one and two done: the show's user layers (WING USER layers, coloured, exported and imported as .sidecarlayers) with header keys, an editor and drag editing in the Universal Mixer, and the SQ-5's layers A-F and the dLive C1500/C3500 layers shown and edited as the same layers, each layer marking its console bank; the X32, ProMix, 02R, 01V, PRO2, Q1202USB and DM2000 have no user layers; the touchscreen pass is done: keys, rows and handles of the layer editor and the header at least 44 px with gaps, a long press or right-click opens the menu of a layer, an entry or a strip, one-finger drag with an edge scroll and a drop marker, spacers by touch, naming on the on-screen keyboard, a grid of colour swatches, and 44 px menus; the ADD key adds a range of strips at once; left: a check against the real consoles): any strips in any order, a strip may sit in several layers, named and coloured, spacers; header keys to switch; drag to edit; saved with the show, with export and import between shows; the same layers as every console surface's user or custom layers (WING, X32, dLive, SQ-5, DM2000 remote layers and the others).
- [x] Keys and menus overhaul (owner, November 2026: "SOF twice", "massive overhaul"), each action in one place, in three passes:
      1 the header rows and MENU (done: SOF once, MENU only what has no key on screen, VIEW key on a narrow window, the
      second row in groups); 2 the CHANNEL panel and the inspector as one place for the selected strip (done: the panel in
      the MIXER while CHANNEL is on, the inspector when asked for and everywhere else; the panel's MUTE and SOLO gone); 3 the strips' small INPUT and FILTER boxes and the "WING" tags on every block (done: only a
      borrowed block's tag is drawn, no second line repeating a box's name, shorter INPUT, insert and delay text);
      4 (owner: "you can do better") keys by role (tab, switch with a light, menu key with a chevron, plain action), menus
      in the keys' style with real shortcuts and ticks, a slimmer header (the show named on its key, MORE / LESS in MENU,
      scene arrows round the scene's name, FADERS a list) and one set of words (done). Left: the console surfaces' own
      Sidecar keys, if the owner wants them in the same style.
- [ ] Look at it again in the renders after that pass (done: `Universal Mixer pictures` renders every view and page, dark at
      1920 x 1080, light at 1280 x 720 and high contrast at 1500 x 900, and checks nothing is cut off); then the list in `UNIVERSAL_MIXER.md`, "Interface pass".
- [ ] COPY FROM (owner, November 2026): copy a kept console's (or a show file's) names, preamp, EQ, dynamics, faders and sends
      into the running console, the EQ fitted to this console's own EQ. Plan in `COPY_BETWEEN_CONSOLES.md`: 1 session layer,
      2 the SETUP window, 3 EQ fitting (all done: presets of what to copy, UNDO COPY in the report, FIT TO THIS
      CONSOLE or KEEP THEIRS, `livedaw_dsp::eq_fit`), 4 dynamics mapping (done: `livedaw_dsp::dyn_map`); the window of its
      own with a tick-list and a channel range, step 5's strip offset (ONTO HERE) and one channel from the strip's own
      STRIP page (done). Left of step 5: COPY FROM on the consoles' own SETUP pages.

## 6. The other consoles

- [ ] Every console but the Q1202USB: a stereo channel sent to a mono bus (an aux, a matrix) reaches only the bus's
      left side; it should take both sides as a mono sum, as the Q1202USB now does (`folds_to_mono` in the engine).
- [x] SQ-5: MIDI over TCP (`livedaw-ahmidi`, TCP 51325), its Get messages.
- [x] SQ-5: Ganging, Network, Users, Digital I/O, I/O Port, Footswitch, Mix Stereo, Data, USB Utility, SQ-Drive, Calibration and the
      Soft Keys' SQ-Drive types are built; what stays inert is listed in `UNIVERSAL_MIXER.md`. To check in renders.
- [x] SQ-5: side chains, Direct Out's settings (on the dLive's direct outs, three more follows), PAFL's source point and
      delay, band-pass noise, the Meters and PEQ RTAs, the Input and Mix Channel libraries, the mix keys' magenta for a
      Group and the SoftKeys' colours by function.
- [x] SQ-5: the Cue List (the Scene Manager's Cue List mode, the Cue List Editor and its Renumber pop-up, numbers to two
      decimals, saved with the show), the Global Filter and each scene's Recall Filter (`sq_scenes`, in real recalls; an
      SQ's scenes now hold everything, its PAFL settings are the show's), PAFL's and the mixes' Ext In, the RTA settings
      (Meters RTA row, the PEQ's RTA page) and the Pad (-20 dB, a source's, kept outside `SourceParams`).
- [x] SQ-5, once dim: Crossfade Time, the Control filters (SoftKeys, Strip Assign, Footswitches, Ganging) and the USB patch
      filter, the RTA's Stereo view, the scene name field (with the console's on-screen keyboard); then Processing Screens
      Follow Surface, PEQ Band Follow Screen, Delay Units and Temperature, Talkback's HPF, the brightness settings (and
      Home's Brightness key), output sockets' Polarity, the I/O screen's Inputs, Outputs and Tie Lines with the Patch
      switch and sequential patching, and the Input Channel Patch library.
- [ ] SQ-5, still dim: Listen Out's Talkback and Listen outputs. Dim for want of hardware or an engine part: the Soft
      Rotaries and SQ-Control filters (an SQ-5 has neither), the ME patch filter (no ME system), the SLink, ME and I/O Port
      sockets, Digital I/O's choices (Sidecar runs on the audio device's clock and rate), I/O Port (no option card), Mix
      Ext In from SLink. Network, Users, Sync, USB Format, Calibration and DAW Control stay dim by the owner's choice.
- [x] WING: Mixing Station write coverage: a test writes every writable parameter of the 3.1 tree as a remote app does and
      reads it back (`every_writable_parameter_takes_a_remote_write`); what it found is fixed, and what Sidecar answers
      with its own state on purpose is listed in the test.
- [ ] WING: the owner's open questions (`UNIVERSAL_MIXER.md`, "Still open from the WING work"; the December sprint's in
      `docs/sprint/wing.md`).
- [ ] WING: the WING-LIVE card's second SD card (kept only: Sidecar has one recorder, so the custom controls' SD B stays
      unsupported); anything else the manuals show that Sidecar lacks (being checked).
- [x] WING: page-by-page audit against the manual (`WING_GAPS.md`); BALANCE, REMOTE LOCK and the SD RECORDER keys fixed.
- [x] WING and WING COMPACT legibility (a tester on a 27-inch 2K screen): larger print on every surface key, bigger
      SELECT / SOLO / MUTE and layer keys, brighter print on the dark keys; `WingUiTests` checks the print on 2K and full HD.
- [x] One bar for the title bar and the surfaces' top bars on Windows (a tester's request; `ui::windowchrome`, `Skin::windowControlAt`,
      checked on every surface by "Window title bar"). Still to try on the real window: dragging, snapping, maximise, edges, two screens.
- [x] WING RACK as a console model: its front panel (the display and the four-channel section), its five layers, the mute
      groups, custom controls and transports on its eight keys, VIEW and HOME as the manual's RACK tables, `wing-rack` to remote clients.
- [x] WING RACK: looked at in renders (full HD, 2K, 4K and 1366 x 728); the FADERS screen's left toolbar (manual 5.1
      p. 30, Fig. 72); the RACK's key combinations of chapter 10 (UTILITY, SETUP and CLR SOLO stand in for the blank key);
      `/$ctl/layer/RCK` (and `CMPCT`) for remote clients; its completion is the WING's figure in `src/ui/StartupNotice.cpp`.
- [x] X32 display menus, narrowed (November 2026): done are SETUP's time and date (the computer's, readouts), sync (the
      interface's clock, a readout), the DAW protocol and port of SETUP > remote (OFF, MCU or HUI; USB or DIN, the DAW
      remote's settings), LIBRARY's .efx / .rou import and export (`livedaw_x32::library`, `ld_x32_library_*`; the format
      is from public descriptions, not compared with a file a console wrote) and the Monitor Source's LR+C/M (LR plus
      Main 2 on the speakers' DIRECT IN) and LR P / LR A (LR kept under a solo, the channel solo's tap set). Then (December
      2026): USB's recorder trim (`ld_usb_rec_trim` / `ld_usb_set_rec_trim`), SYS CONTROL's shutdown (save and quit),
      reboot (the audio interface reopened) and firmware update (Sidecar's updater), editing the time (a console clock,
      `x32.clockOffsetMs`), METERS > automix, the outputs' INVERT and delay. Kept for remotes only (`/-prefs`): lamp, card
      mode, network fields, iQ, most of config; `clockrate` answers the interface's rate.
- [ ] X32: ROUTING > USER (user routing slots; drawn, dimmed). The console keeps them as `/config/userrout/in` (32 values)
      and `out` (48), saved in scenes; what each value means needs a newer edition of the OSC document or the owner's console.
- [x] X32: measured corrections recovered from the original session (real X32 Compact, firmware 4.09), with tools and tables in `tools/x32`.

## 7. Releases

- [x] 01V and DM2000: fader groups, mute groups and pairs save with scenes (owner checked a real 01V: they do).
- [x] First run: the start-up window asks which console (it already does: with nothing to continue, a console must be chosen).
- [x] Analog mixers: reuse the Q1202USB's console tape and scene bar as the template (`AnalogSurface`, `docs/ANALOG_MIXERS.md`).
- [ ] Consoles: controls Sidecar cannot back stay drawn but dim.
- [x] Regenerate the README screenshots after the Universal Mixer design pass, before v0.3.0.
- With every update: review each console's completion percentage in `src/ui/StartupNotice.cpp`.
- [x] v0.3.0, published November 2026 for Windows, macOS, Linux and Linux arm64.
- [x] v0.3.1, published 20 November 2026 for the same platforms.
- [x] v0.3.2, published 30 November 2026 for the same platforms.
- [x] v0.4.0, published 3 December 2026 for the same platforms.
      Release notes: brief, an overview of what changed and what was added (owner).
- [x] 0.3.1: the PLUGIN HOST console, planned in `docs/PLUGIN_HOST.md`. Built in eight steps; still to try with real plug-ins and a real MIDI controller.
- [ ] 0.3.1: a private test build for the owner to try PLUGIN HOST, then the release.
- [ ] MIDI remote control of the owner's 01V, ProMix 01 and DM2000, in a session on the computer they are connected to (prompt ready).
- [x] Raspberry Pi: build the Linux arm64 package on Debian Bookworm (a container on the arm runner, from 2026-12-02), so it
      runs on Raspberry Pi OS Bookworm. 0.3.0's needs glibc 2.38, GLIBCXX 3.4.32 and ALSA 1.2.10 (a user's
      Pi 5 could not start it); Raspberry Pi OS Trixie has them.

## 7a. Android tablets (experimental, `docs/ANDROID.md`)

- [x] Build an APK on Windows without Gradle (`packaging/android/build-android.ps1`); runs in a
      Pixel Tablet emulator: every console, Oboe audio with the microphone, full screen, drawn
      through OpenGL ES (about 50 frames a second), touch as a mouse.
- [x] arm64: runs on the owner's tablet (0.3.3-test.1, 2026-11-30). Under the emulator's arm
      translation it stops about 2 s in (an early thread jumps to address 0): the translation's
      doing, not Sidecar's.
- [ ] Try it on a real tablet: speed, a USB interface's channels and latency, the buffer size
      (the emulator offers 4800 samples). It starts, and the USB report works.
- [ ] Sidecar's own USB audio driver (`docs/ANDROID-USB-AUDIO.md`): every channel of a
      class-compliant interface at low latency, past Android's audio path.
  - [ ] Find and describe: permission, claiming, the descriptor parser, a USB report.
        Tested with descriptors built from the specifications, and on the owner's tablet with
        a stereo class 1 interface (read right; its descriptors are a test now). Still to
        try: a class 2 interface, with READ CLOCKS (the owner's 32-channel console card, not at
        hand for now: steps 2 and 3 go ahead on the stereo one).
  - [ ] Playback: rate, alternate setting, feedback; a clean tone for 10 minutes.
        Written (`UsbStream`, `UsbPlayer`, TEST TONE in the USB report, counting packets,
        errors and gaps). First run on the tablet (0.3.3-test.2, 12 ms queued, nice -19):
        10 minutes, no bus errors, but clicks every few seconds and about 2 ms a second
        missing (-2200 ppm): the thread comes back too late now and then. 0.3.3-test.4
        (counting gaps properly, QUEUE 6 to 48 ms): 12 ms queued, 36 gaps in 2 minutes with
        the longest wait 21.9 ms; 24 ms queued, 2 gaps but one wait of 54 ms. More queue
        isn't the answer. 0.3.3-test.5 also refills from a low-latency AAudio stream's
        callback (silence on the tablet's own output), which Android runs at real-time
        priority, and reads how long the thread sat ready with no CPU (schedstat): that
        tells a late thread from completions the kernel hands back late. It stuttered the
        whole time (-45%): the stream got 20 ms calls at normal priority, most likely on the
        USB interface Android still thinks it has. 0.3.3-test.6: WAKE picks the thread alone
        or the thread plus that stream, now on the built-in speaker.
  - [ ] Recording and full duplex: implicit feedback, the engine on it, priority and
        latency measured; an hour without dropouts.
  - [ ] Into the app: "USB direct" in the audio settings, plug and unplug, safe mode, docs.
  - [ ] Later: USB MIDI on the same device, interface quirks, audio with the screen off.
- [ ] Touch for what needs a right-click, the mouse wheel or a hover (the owner's note, 2026-12-01:
      "the entire app doesn't feel very touch friendly"; on the tablet and touch screens alike).
      `ui/TouchGestures.h`: `touch::Swipe` (a finger swipes a list that scrolls by rows; a row is
      picked by a tap) and `touch::Hold` (a finger held still is a right-click).
  - [x] WING: the list pop-ups and the custom controls lists swipe; held: a source on ROUTING
        (a stereo channel's right input), an FX slot's menu, HOME's wrench (process order), the
        plugin chain's cards and chips. Most keys already switch on a hold, as on the console.
  - [ ] The other consoles' lists that scroll only by the wheel: dLive (scenes, routing, meters,
        MixRack, the right-hand pages), PRO2 screen, the plugin host's pages, SQ-5, DM2000/ProMix
        displays, 01V/02R.
  - [ ] Right-click menus elsewhere: the DAW (timeline, tracks; zoom by pinch instead of
        Ctrl + wheel), the recorder, the PRO2 screen, the Universal skin's menu.
  - [ ] Shift for fine adjustment while dragging; the EQ graphs' Q (the wheel only); tooltips.
  - [x] The tablet (1280 x 800 dp on 11"): a whole surface drew at about half a finger's size
        (the WING's keys ~18 dp). The owner chose (2026-12-01): open on the screen, and the surface
        one part at a time at finger size, on every console but the Q1202USB. `ui/SurfaceParts`:
        the surface laid out twice the window's size, one part zoomed to fill the window, a bar of
        finger-sized tabs along the bottom (the parts, then WHOLE); each skin names its parts
        (`Skin::surfaceParts`, the screen first). On by default on Android (`ui.surfaceParts`).
  - [ ] Tablet parts, next: try on the owner's tablet; a key that opens a screen page while
        another part shows (the WING's VIEW keys) could switch to the screen; a SETUP switch for
        touch screens on computers; the parts' sizes checked against fingers on each console.
- [ ] Alert windows sit off centre until the window has gone full screen.
- [ ] Shows and recordings: open and save through Android's file picker, not only the app's storage.
- [x] No plug-ins on Android (the owner's note, 2026-12-01): one switch, `kHasPlugins` in
      `ui/UiContext.h`. Gone there: PLUGIN HOST from the console lists and the start-up
      notice, the plug-in items of the FX slot menu (the outboard insert stays) and of the
      Universal's chain list (PLUG-IN, PLUGIN HOST RACK), the plug-in scanner and overview
      (Ctrl+Shift+P), the benchmark's plug-in test; SETUP > SIDECAR's PLUGINS tab is OPTIONS
      (DELAY COMPENSATION, GAIN BYPASS). A show from a computer keeps its plug-in slots.
- [ ] A test-build path for the CI (Windows runner) once it's worth it; iOS after Android.

## 7b. Virgil, the owner's network soundcard, without ASIO

- [x] A "Virgil" audio device type of Sidecar's own (`src/engine/VirgilAudioDevice.cpp`, Virgil's
      client library in `third_party/virgil`): the mixer runs on Virgil's network clock, reading
      and writing its shared memory as Virgil's own drivers do, on Windows, macOS and Linux.
      Tested against a stand-in for Virgil's service (every frame in order, outputs where
      Virgil takes them, the service stopping and coming back).
- [x] Tried with the owner's Virgil 0.8.4 on the shop computer (Elite1, 2026-12-01): Sidecar
      connects and plays (test.7). That computer stalls up to ~9 ms every few seconds, which
      drops Virgil's own network audio both ways. Not Sidecar (2026-12-02): with Sidecar
      closed (only Virgil's desktop audio app connected) it stalls the same, ~9 dropouts a
      minute. LatencyMon's worst there is ~2 ms (a thread woken 2.06 ms late; the network
      driver 2.1 ms in one go), so the other ~7 ms are likely in how Virgil's own threads
      wait: one for Virgil, not Sidecar. Elite1 also has Hyper-V ("vEthernet (Default Switch)").
      The PC this is built on has an old Virgil 0.6.0 (layout 2), not for testing.
- [x] "Virgil + another device" (`src/engine/VirgilPlusDevice.cpp`): Virgil and a second
      device (an ASIO interface, say) as one device, so both run together. Virgil leads the
      clock; the second device comes across through Virgil's adaptive bridge
      (`third_party/virgil/include/virgil/resampler.h`), set up as Virgil's own ASIO host sets
      it up, timed by Virgil's media clock; Virgil's channels first, then the other's; more
      than 64 channels in groups that stay in step; Virgil's own drivers left out of the list.
- [x] Dropouts ride out: either part stopping leaves the other running (an error would make
      Sidecar's watchdog reopen both); the second device is picked up again when its driver
      restarts itself (another block size: new bridges) or by opening it again with back-off;
      one that never sends a block is left open (issue #29). Said on the UTILITY page
      (MISSING, BRIDGE) and in the log (`src/engine/AudioDeviceNotes.h`).
- [ ] Try the pair with real gear (an ASIO interface beside the owner's Virgil): the bridge's
      latency (one of Virgil's blocks, two of the interface's and 2 ms; a block more out),
      dropouts over an hour, unplugging the interface while playing.
- [ ] Decide: which clock leads. Virgil now; the interface leading would keep its outputs
      (a PA on it, say) clear of anything on the network side, and could read Virgil's rings
      straight from the clock anchor with no FIFO (as Virgil's own drivers do).
- [ ] Decide: line the two sets of channels up (a fixed bridge delay, Virgil's inputs read
      that much further back) at the cost of latency on Virgil's, or leave them as they are.
      The outboard insert round trip (EXT) uses Virgil's latency for both sets now.
- [ ] Better time stamps from ASIO drivers (JUCE drops ASIOTime's system time; Virgil's own
      ASIO host keeps it).

## 7c. The computer's audio devices as routing groups of their own

The owner's call (2026-12-01): the computer's devices must not occupy a console's own I/O
(LOCAL IN, AES50, CARD...): that tangles shows and is confusing. They are groups of their own,
VIRGIL and INTERFACE, numbered apart in the engine (`sources::DEVICE_SOURCE_BASE`).

- [x] Engine: VIRGIL n and INTERFACE n as sources and output ports (`ProfileSpec::device_ports`);
      a console with them has nothing on its own ports; `prepare_devices` splits the device
      (Virgil's channels first); output patch and safes by slot; a trim of -18 .. +48 dB.
- [x] Old shows, scenes and presets move their patches to INTERFACE when loaded
      (`livedaw-session/src/device_ports.rs`, through the old INTERFACE PATCH from the
      settings); saved again they say so (`devicePorts="1"`).
- [x] WING and Universal: VIRGIL and INTERFACE first in the group menus (set apart), the
      console's own ports n/a; HOME source select and ALT list by device; the WING remote's
      USB and MOD groups are INTERFACE and VIRGIL. The INTERFACE PATCH page is gone.
- [x] The audio settings scroll instead of running off the page (note 3 of the test.7 notes).
- [x] X32: its CARD slot is INTERFACE 1-32, in and out (the owner's call, 2026-12-08); VIRGIL shows only in
      the Universal Mixer's routing; a new show's IN 1-32 take CARD 1-32; old shows move over, and the OSC
      map reads its block choices back from the engine's patch.
- [ ] SQ-5, dLive, PRO2, DM2000 and the plug-in host: the groups in their routing
      pages (each keeps the old wiring, its own ports carrying the device, until then).
- [ ] 01V, 02R, ProMix 01 and Xenyx (channels wired to the desk's own inputs): a CABLING page
      in SETUP saying which device channel plugs into each of the desk's inputs and outputs.
      The Q1202USB's panel jacks already patch to the interface's ports.
- [ ] The WING remote's outputs to USB / MOD tested with WING apps; the outboard insert's
      RETURN on INTERFACE.
- [x] Notes 1-2 of the test.7 notes: the WING's SETUP > SIDECAR console keys in two rows
      (names in full); SETUP > SIDECAR > PLUGINS' rows get their height (the sandbox key shows).

## 8. Consoles after these

Research is in `NEW_CONSOLES_RESEARCH.md`; documents and photos are outside the repository.

- [x] Yamaha DM2000: selectable (SETUP > SIDECAR > INTERFACE), on its own surface.
- [ ] Yamaha DM2000: its surface and LCD pages, its MIDI.
  - [x] LCD: MIDI SETUP, PGM and CTL ASGN, OUTPUT PATCH, Direct Outs, PAIR, the libraries, PREFER1-2, UTILITY, DIO, User Defined Keys, REMOTE (drawn); COPY/PASTE; the printed fader legends.
  - [x] Its processing blocks and profile (`dm2000`, `Profile::Dm2000`), the manual's order of
        processing, ranges and steps, on Universal strips as well.
  - [x] Its stereo effect types on the 01V's devices, ST REVERB, M.BAND DYNA.
  - [x] Its surface, the 320 x 240 dot LCD and its pages: EQ EDIT, ATT, GATE and COMP EDIT, the
        Insert page with POSITION (the twelve process orders), PHASE, DELAY in samples, PAN, ROUTING,
        BUS TO ST, AUX and MATRIX SEND, ENCODER ASSIGN, PARAMETER VIEW, FADER VIEW, METER, the fader and
        mute groups, GROUP MASTER, FX EDIT and TYPE, GEQ EDIT (six units), SCENE MEMORY, INPUT PATCH,
        MONITOR (`UNIVERSAL_MIXER.md`).
  - [x] Its other pages: the libraries, OUTPUT PATCH, PAIR, MIDI (SETUP, PGM, CTL, BULK), REMOTE 1-4, SETUP (PREFER1-2), UTILITY,
        Automix (MAIN, MEMORY, the two Fader Edit pages, EVENT JOB and EVENT EDIT; SETUP's PREFER3, TIME REF and TIME
        SIG), Locator, Track Arming, User Defined Keys, Data; the plug-in cards open Sidecar's plug-in overview. Several
        groups have fewer pages than the console.
  - [x] Its MIDI (`livedaw-dm2000`, from Yamaha's V2 MIDI specification): parameter changes and requests, Control and
        Program Changes, Key Remote, meter data, MMC out, bulk dumps and requests (the scenes 1-99 and the edit buffer, the
        current Automix, the setup, the program change table: Sidecar's own data inside Yamaha's frame, `bulk.rs`).
        Not done: NRPN numbers and effect parameter tables (unpublished); the libraries', banks', CTL table's and plug-in
        cards' dumps.
  - [x] Automix (fader and ON takes against a clock or the scene), Track Arming and Locator on the multitrack recorder, Data on shows, monitor source keys, PLUG-INS, CHANNEL INSERTS, Output Insert In patch.
  - [x] DELAY MIX/FB, VERTICAL pairs, Direct Out PRE EQ, the CONTROL ROOM 2TR, ASSIGN and STUDIO keys, Automix AUTO-REC and TOUCH SENSE
        (readings to check on the owner's console: `NEW_CONSOLES_RESEARCH.md`, DM2000 item 6).
  - [x] The Delay pages' DELAY SCALE (meter, feet, sample, beat with NOTE and BPM, frame) and GANG; pan MODE (INDIVIDUAL,
        GANG, INVERSE GANG); the Input Patch pages' vertical order; Automix TOUCH/LATCH, RELATIVE, and Edit Out RETURN (with its
        TIME) and TAKEOVER, the takes in Rust (`livedaw_dm2000::automix`); LOCATOR IN, OUT and SET (the recorder's loop points).
  - [x] Automix's PAN, AUX, AUX ON and EQ overwrites (run on the engine's Input Channels through the shared automix, a
        moved value punching in under TOUCH SENSE), UPDATE TO END, Edit Safe (the Fader Edit pages), ABORT; the Automix
        saved with the show (`Engine::console_data`). LOCATOR AUDITION, PRE, POST, MTR and the PREROLL, POSTROLL and
        ROLLBACK times (readings to check: `NEW_CONSOLES_RESEARCH.md`, DM2000 item 6).
  - [x] The strip [AUTO] keys (arm, punch, playback off, with their lamps); REC as Record-Ready; Automix's timecode
        (internal, MTC, MIDI Clock, the recorder's position) with TIME REF and TIME SIG; its 16 memories, Event Copy
        (EVENT JOB) and Event Edit, INSERT and MOTOR; recalls recorded; the Mix Update question; PREFER3.
  - [ ] Still inert: PAN LINK/GRAB/EFFECT (surround and the joystick), surround and the SURROUND overwrite; the
        libraries' bulk dumps; LOCATOR ONLINE, QUICK PUNCH, REHEARSAL and MASTER.
  - [ ] Automix, left: the flashing green [AUTO] lamp (fader inactive) and the fader held off under TAKEOVER until let
        go; the preferences Auto EQ Edit In, Touch Sense Edit In All, Show Compact Size, Automix Store Undo, Lock Time,
        Frame Jump Error and Fader REC Accuracy; Event Job beyond the Input Channels; the Event Edit FADER list's SEC
        column; scene recalls by MIDI Program Change recorded in the Automix.
  - [ ] Surround-format effects and monitoring. VCM Add-On effects: proprietary, not planned.
- [ ] Midas PRO series: the PRO2 first (`midas_pro`, `Profile::MidasPro2`).
  - [x] Its processing blocks and profile, in the Normal (FOH) mode's state, on Universal strips as well.
  - [x] Its effects but SQ1 Dynamics (Delay, Virtual DN780, Flanger, Phaser, Pitch Shifter, 3-Band Compressor, Dynamic EQ).
  - [x] The C++ side of the profile and its surface (`Pro2Surface`, `Pro2Screen`), first pass.
  - [x] MCA groups, the direct output, the aux send modes, stereo-linked sends and matrices, SIS panning (`livedaw-engine` `pro2.rs`).
  - [x] The channel safes but AUTO (EQ, DYN, MIC, MUTE, FADER): kept parts of a strip in scene recall (`livedaw-session` `pro2_safes.rs`), on the surface and screen, saved with the show.
  - [x] PRO2 on the Universal Mixer: a group's or mix minus's send levels and a linked pair's even sends are dimmed (sends panel, sends on faders); the Patching screen's Dir. Out tab.
  - [x] The VCAs' MUTE and FADER safes, the Hardware Safe screen, the 30 Hz filter, the returns' input zone (a setting).
  - [x] The GUI menu (home), the Mute Groups screen, scene properties (Skip) and DELETE on the Automation screen.
  - [x] The Automation screen's scene work: scene numbers with point scenes (EXPAND, UNEXPAND), the Store Scene window's
        four options and Overwrite Safe parameters?, COPY, PASTE, REORDER SCENES, REHEARSAL, editing a scene's name and
        notes (`livedaw-session` `pro2_scenes.rs`); the Recall Scope and Store Scope screens, saved with the show and
        in each scene, used by the recall and the store (`pro2_scope.rs`); copy and paste of a channel's detail areas,
        Copy All and Paste To All (`pro2_copy.rs`).
  - [x] Solo A and B with the hierarchy, normal and broadcast modes; monitors A and B (sources, output switches,
        DIM, mutes, delay), the headphones, SIP, the solo system's levels and patches, the signal generator and the
        talk osc/routing groups; the Monitors screen (`livedaw-engine` `pro2.rs`, `build_monitor_pro2`;
        `livedaw-session` `pro2_monitor.rs`).
  - [x] Events and crossfades (MIDI, internal and GPIO events, crossfade groups, the global crossfade and events scene)
        with a scene's lock, the Show Editor, scene 0 (the safe scene), the Input, Output, Group and Effects Sheets, the
        Preset Manager and the user library (with the scope screens' presets) (`livedaw-session` `pro2_events.rs`,
        `pro2_editor.rs`, `pro2_presets.rs`).
  - [ ] Still to do, most used first (`docs/PRO2_GAPS.md`): the direct outputs' and inputs' solos, surround, smaller
        screens and keys; the console's Set Name Lists preference (the sheets' name lists are Sidecar's own).
- [x] DM2000: accuracy pass against the owner's photos (`photos-owner` in the reference folder), and its meter bridge (the owner's console has one: on by default, a METER BRIDGE key in the top bar hides it).
- [x] Remote control, X32: tried on a real X32 by the owner (test.10, November 2026) and works. Meters from the console are in (`/meters/0`, `/1` and `/2`, asked for every 5 s; tested against Sidecar's own server only). Still to do: the meters, and the X32's new settings, tried on the owner's real X32; the 01V and others. Done in code: the livedaw-x32 client, RemoteSession, CONNECT keys. Later (owner: for sure): Universal Mixer as a remote for real consoles: audio off, the profile loaded, moves sent to the console and its changes shown, full state read on connect, a clear connected state. Start with the 01V (owner has one), then the X32 and WING, the MIDI Yamahas, partial SQ-5 and dLive. Not the PRO2 (no published protocol) or analog mixers.
- [ ] Analog mixers: Sidecar will branch out to cover them as well.
- [ ] Then, as wanted: Midas M32, Yamaha CL, QL, TF and DM7, Allen & Heath Avantis, DiGiCo SD and
      Quantum.

## Only a real console can settle

- dLive: its Surface's fader taper, whether a mix's compressor can go before its PEQ, where AMM's
  gain sits, its manual compressors' attack and release ranges, most effect knob ranges.
- 01V: PAD's exact behaviour in Sidecar's gain structure, the levels of the fader steps.
- ProMix 01: how a chosen item flashes (its text or its highlight), whether the current one stays
  highlighted meanwhile, the bracketed type's padding and what it shows for a user program, the
  CUE page of a send in MIX mode, the bulk status line while a dump goes out, the real Setup Memory
  and Backup Memory dump layouts (Sidecar's are its own), where a program list's window starts.

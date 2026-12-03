# Architecture

Sidecar emulates a Behringer WING: the console topology, the processing models and
the control surface with its main display. The audio engine, DSP and sessions are
Rust; audio devices, plugin hosting and the UI are C++ with JUCE.

The engine is becoming the *Universal core* that several console emulations will be
built on (`docs/UNIVERSAL_MIXER.md`). Since Phase 1 the console's counts are a
configuration (*Console configuration and groups*) and a strip's processing is a chain
(*Strip chains*); the WING is the default configuration and its strips are templates of
that chain, so everything below describes the WING as it runs on that core.

## Signal flow

```
 hardware inputs   recorder playback channels 1-64 (PLAY n = input 0x10000 + n-1),
       │           USB PLAYER 1-4 (input 0x20000 + n-1), OSC 1-2 (input 0x30000 + n-1)
       │                 │
       ▼                 ▼   sources: gain · mute · Ø · MONO / STEREO / MID-SIDE pairs
       │                 │   USR 25-56 user patches (input 0x50000 + 24..55): copies of ports
       │                 │   ┄┄ one block late (return rings): BUS / MAIN / MTX signals
       │                 │      (input 0x40000 + n), USR 1-24 user signals (0x50000 + n),
       │                 │      send effects' FX returns (0x60000 + 2 * slot + side)
       ▼                 ▼   (each input / aux channel: MAIN or ALT source, INPUT SELECT)
┌──────────── input channels and aux (parallel stage 1) ─────────────────────────────────┐
│ channel: INPUT trim · balance · Ø ─ IN ─ FILTER ─ FILT                                 │
│          G / E / D / INS 1 in one of 24 process orders ─ taps 3, 4, 5                  │
│          ─ PFL ─ fader (+ DCAs; mute, mute groups, DCA mutes) ─ AFL                    │
│          ─ INS 2 (FX slot or automix X/Y) ─ DELAY (POST) ─ POST ─ width / pan ─► out   │
│ aux:     INPUT ─ delay ─ DYN ─ EQ ─ INS 1 ─ PFL (= tap) ─ fader ─ POST ─ pan ─► out    │
└───┬──────────────────────────────────┬──────────────────────────────┬──────────────────┘
    │ bus sends (TAP/PRE at the tap     │ main sends (pre: tap, else out) │ matrix sends, direct outs
    │ point, POST, GROUP)               │                                │
    ▼                                   │                                │
 buses (parallel stage 2/3, in waves:   │                                │
   a bus after the buses sending to it; │                                │
   a send closing a loop: a block late) │                                │
    ▼                                   ▼                                │
 mains 1-4 (parallel stage 4: inputs + buses)                            │
    ▼                                                                    ▼
 matrices 1-8 (parallel stage 5: inputs, buses, mains + DIRECT IN: the PHONES, SPEAKERS
    │          or solo bus of the previous block)
    │       (talkback: the talk channel's PFL into the buses / matrices / mains of TALK A, B)
 user signals USR 1-24 copy their strips (PRE: the tap, POST) ─► source processing
 solo (PFL/AFL per strip type, routed by SOLO MODE) ─► monitor paths SPEAKERS and PHONES:
    solo bus + SOURCE (Main 1 by default; SRC MIX while soloing) + DIRECT IN ─► EQ
    ─ PAN / WIDTH ─ INVERT ─ DELAY ─► level (+ MON DCAs) · DIM · mute · talk MON DIM
    · MONO / SWAP (on the selected path) ─► LIMITER ─► its outputs
 every strip ─► its hardware outputs; the output patch: sources (ports, USR ...) straight
    to outputs; each outboard insert's FX SEND ─► output protection (safety clip)
 RECORDER 1-4 (the USB recorder) tap strip outputs or sources after stage 6

 bus / main / matrix strip:
   summed sends ─ INPUT trim · balance ─ DYN ─ INS 1 ─ PFL (= tap) ─ fader (+ DCAs,
   mutes; Mains 2-4 + Main 1's level with MAIN LINK) ─ EQ (post-fader) ─ INS 2 ─ delay
   ─ POST ─ width / pan ─► out
```

- Input and aux channels take their signal from a source: a hardware input or one of
  the recorder's 64 playback channels (`PLAYBACK_SOURCE_BASE` + n, valid wherever a
  hardware input index is: strip inputs, ALT inputs, sidechain keys, record ports).
  Each has a MAIN (`input_left`/`input_right`) and an ALT source (`alt_input_left`/
  `alt_input_right`, -1 = none). It uses ALT when it has one and its own switch
  `alt_selected` is on ALT (WING INPUT SELECT, manual p. 44-45, 68-69). The audio
  thread reads only that switch: the global MAIN / ALT switch
  (`Engine::set_global_alt`, `/io/altsw`) sets the switches of the strips in GLOBAL
  INPUT SELECT ENABLE (`src_auto`, ABI 22) on the message thread; the console's keys
  refuse a GLOBAL strip's own switch unless GLOBAL INPUT SELECT OVERRIDE
  (`input_select_override`, `/io/autoaltovr`; `Strip::can_switch_input`). A switch
  between MAIN and ALT is instant (no crossfade).
- The order follows the WING Operation Manual (chapter 6). Input channels choose their
  process order and tap point (`TAP_POINTS`: INPUT, FILTER, TAP 3-5, PRE FDR, POST FDR,
  POST PROC); aux, buses, mains and matrices tap after INS 1 (`tap::PFL`), whatever
  `StripParams::tap` says. Aux channels have no filter, gate or INS 2 and delay before the
  fader; everything else delays after INS 2.
- Buses, mains and matrices use the 8-band bus EQ table. `ld_strip_response` draws the
  EQ alone, so its graph doesn't depend on where the EQ sits.
- PFL solo, direct outs and the pre-fader meter
  (`StripMeters::pfl_peak`) read the PFL copy; AFL solo and post-fader sends read the
  output. `trim_peak` measures after trim, `input_peak` before it.
- Pan laws (`livedaw-dsp/util.rs`; a strip pans by its profile's `PanLaw`, the
  WING's on both profiles today): a mono strip pans with the WING's law
  (`wing_mono_pan`, measured on a WING 3.1): unity on both sides at centre, the near
  side rising linearly to +3 dB (gain √2) and the far side falling linearly to off at the
  edge (L50: +1.63 / -6.02 dB). A stereo strip's PAN is a balance (`stereo_balance`:
  the far side attenuated, unity at centre; not yet measured on a console). Sends
  that pan a mono source themselves (TAP/PRE, a send's own pan) use the same laws
  (`pre_gains`); the monitor paths' PAN is a balance.
- Send modes: TAP/PRE reads the tap point and is cut while the source is muted (own
  mute, mute groups, DCA mutes when DCA MUTEGROUPS is on), unless an input or aux
  channel's send has IGNORE CHANNEL MUTE (`SendParams::ignore_mute`,
  `MatrixSendParams::ignore_mute`); pre-fader main sends always follow the mute. POST
  reads after INS 2 and the delay, panned with the send pan (linked, linked reversed or
  its own). GROUP reads the panned output at unity: it has no send level.
- Bus sends are stored in a paged `SendBank`, so buses can be added beyond the WING's
  16. Every bus feeds every other bus (`routing::bus_feeds_bus`; manual 5.10).
- **Routing beyond the strips' own patch** (`routing.rs`, manual 2.6, 5.4, 6.4, 6.6):
  - *Return rings.* Signals from later in the chain are read one block late through a
    `ReturnRing`: two device blocks per channel, each sample stored twice (any block is
    one contiguous slice), all rings written at one `ReturnClock` position per chunk
    and read one block (`max_block` samples) behind it. The delay is constant whatever
    the chunk lengths (the recorder shortens chunks), and the read window never
    overlaps the write window, so a reader may run while the writer runs. A
    bus, main or matrix keeps OUT and TAP rings (`Strip::write_returns`), written only
    while a reader asks for them this block (`want_return` before the stages,
    `commit_returns`: a ring that starts being written starts silent); the matrices'
    DIRECT IN reads the monitor paths' rings, the channels the user signals' ring.
    The processing order therefore never has a cycle; feedback through these paths
    recirculates once per block, as the WING allows it (with its 8 / 38 samples).
  - *Strip sources*: input `STRIP_SOURCE_BASE` (0x40000) + n is the WING's `$BUS`
    (n 0-31: slot * 2 + side), `$MAIN` (32-39) and `$MTX` (40-55) signal: a channel
    hears the strip's output (after pan) one block late (the WING: 38 samples). Before
    stage 1 the audio thread marks the strips the channels' active inputs (and SOURCE
    SOLO) name, and hands the channels pointers into their rings (`SourceDsp`'s
    internal pointer list, `sources::internal`). Only the WING's 16 buses are sources.
  - *USR sources* (`sources.rs`, input `USR_SOURCE_BASE` 0x50000 + n, table entries
    after the oscillators): USR 25-56, the user patches, copy a processed external
    source (a port, playback channel or the USB player) and are processed with the
    sources before stage 1, in the same block. USR 1-24, the user signals, copy a strip
    (`UserSignalParams`: group, number, side, PRE = the tap signal / POST = an input's
    post-fader signal before its pan, a bus's, main's or matrix's output; L+R = half of
    each side) after stage 6 (`Engine::user_signals`), get their source processing
    there, and go to the outputs and the RECORDER in that block and into a ring the
    channels read the next block.
  - *FX returns* (`sources.rs`, input `FX_RETURN_SOURCE_BASE` 0x60000 + 2 * slot +
    side, slots 1-8): a send effect (an X32's FX 1-4: `FxParams::source_left` /
    `source_right` name strip signals; -1 = an insert) runs before stage 1
    (`Engine::send_effects`) on its sources' last block, read like a channel reads
    them, into buffers the channels read in the same block. Inserted on a strip, a
    send effect passes through.
  - *The output patch* (`OutputPatch`, 576 `AtomicI32`s, `ld_engine_output_patch`): a
    source per hardware output, added after the strips in `write_outputs` (the source
    processed: gain, mute, polarity). `Engine::route_output_source` keeps one source per
    output: it clears the strips and monitor paths routed there (`clear_output`), and a
    bus, main or matrix signal goes to the strip's own output instead.
  - *Direct outs* (`routing::DirectSource`, codes from `DIRECT_SOURCE_BASE` =
    `ld::kDirectSourceBase`, C++ `DirectOut`): an input channel's, aux's or bus's side
    PRE FADER (its `pfl` copy, after INS 1) or POST FADER (its `post` copy, after the
    fader, INS 2 and the post delay, before pan), as an output patch source or a
    RECORDER tap (`RecTap::Direct`, an opaque code the recorder crate passes back).
    `write_outputs` and `record_usb` read the strip's buffer after the strips ran
    (`direct_signal`, nothing for an idle or missing strip); not delay compensated.
  - *Bus to bus* (`BusSchedule`): each block the audio thread orders the buses by
    their enabled bus-to-bus sends into waves (Kahn's algorithm on 64-bit masks, no
    allocation): a bus runs in a wave after every bus feeding it, so chains arrive in
    the same block; when only loops remain, the lowest-numbered bus left runs next and
    the sends that close the loop read their source's previous block (OUT for POST /
    GROUP, TAP for PRE; the send's own pan balances it; the source's own MUTE cuts a
    PRE one), never its buffers, which may be running. Without bus-to-bus sends the
    bus stage is one wave (one fork/join); delay compensation (`update_pdc`) walks the
    same order and leaves the loop sends out.
  - *Matrix DIRECT IN* (`StripParams::direct_source`, `MATRIX_DIRECT_INPUTS`): OFF,
    AES (none here: silent), MON.PH / MON.SPK (the path after its limiter) or MON.BUS
    (the selected path's solo bus before its SOURCE), from the monitor rings, a block
    late; ON, level and INVERT as before. Shows from before (a channel's index)
    become that channel's matrix send (`console::apply_legacy_direct_input`).
- INS 2 of input channels can run an FX slot or join automix group X or Y (each with its
  ENABLE switch in `EngineControls::automix_enable`). The audio thread computes the
  gain sharing between stages 1 and 2 (`engine.rs`, `automix`) from the post-fader level,
  so the channel fader shapes it; channels leaving automix glide back to unity. A
  channel is a member when INS 2 is AUTO X / AUTO Y *and* ON (`Strip::automix_group`,
  `Strip::automixGroup` in C++): gain sharing, the automix screen, AUTOMIX spills and
  the surface's AUTO LEDs all use that one rule.
- **KEY TAP** (`keytap.rs`): a GATE or DYNAMICS slot keyed from an input channel
  (`DynSlotParams::sc_source`) takes the key at that channel's tap point `sc_tap`
  (IN, FILT, 3, 4, 5, PFL, AFL, POST as in `TAP_POINTS`; mono, a stereo channel's
  L + R / 2; POST with the channel's automix gain of the previous block, since
  automix runs after stage 1). The source writes each tap a key uses into a buffer
  of its own (allocated by `Engine::update_keys` from `collect`, published through
  an `AtomicPtr` and retired through the garbage list like the PDC rings; until it
  exists the key is the channel's input). Processing order: before stage 1 the
  audio thread sorts the input and aux channels into up to four *waves* by key
  dependency (`KeySchedule`, no allocation) and runs the waves one after the other,
  each in parallel; a key reads its source's tap of this block when the source ran
  in an earlier wave (buses, mains and matrices always do), else the previous
  block's. So keys from a channel later in the console are on time, while cycles (A
  keys B and B keys A, a channel keyed by itself) and chains deeper than four waves
  are one block late. Each buffer has two halves by block parity: a source writes
  the half of the current block while same-wave readers take the other, so parallel
  strips never share memory being written. An idle (unpatched) source writes
  silence. Without keys from other channels stage 1 is one wave, as before.
  Aux, bus, main and matrix DYNAMICS keyed from an aux, bus, main or matrix take
  this block's tap when the source runs in an earlier stage of the block
  (`keytap::stage_of`: aux, then the buses by their wave of this block's
  `BusSchedule`, mains, matrices), else the previous block's; a bus's key never
  changes the bus order.
- **Sources** (`sources.rs`): every hardware input port (the first 576) and playback
  channel has a source with gain, mute, polarity, +48 V (stored only), colour, icon,
  name and a pairing with its neighbour (ports 1-2, 3-4, ...: STEREO, or MID/SIDE
  decoded to M + S / M - S; a pair runs on its first source's settings) and mute
  groups (SOURCES > TAGS: muted while one is engaged). Before stage
  1 the audio thread processes the sources that change their signal into buffers of
  their own and hands those to the channels and the recorder's input streams; sources
  at their defaults pass their port through. Changes are ramped (gains per source,
  the mid-side matrix per pair).
- **Oscillator** (`sources.rs`, `livedaw-dsp/src/generator.rs`): the WING's OSC
  source group, two sources after the USB PLAYER (table indices
  `OSC_SOURCE_INDEX`.., input `OSC_SOURCE_BASE + n`). Each block the audio thread
  runs the two generators (`SignalGenerator`: a phase-accumulator sine, white noise
  from a xorshift generator, pink noise through Paul Kellet's filter with its poles
  moved for the sample rate and its RMS normalised) into buffers of their own, which
  then go through the source processing like any port, so MUTE (the WING's on / off)
  and MONO / STEREO / MID-SIDE work as for other sources; a pair runs on OSC 1's
  settings (the second sine takes the first's phase, the noises stay
  uncorrelated). LEVEL is the sine's peak; the noises have the same RMS. The
  settings (`OscParams`: MODE, LEVEL, FREQ; `ld_engine_oscillators`) are atomics,
  saved with the sources in shows and mapped to `/io/in/OSC/n/osc/*`.
- **Console oscillator** (`oscillator.rs`, `Engine::oscillator`): a console's own
  oscillator, switched straight onto buses, mains and matrices rather than patched to
  a channel (the ProMix 01's, the 02R's, the X32's). One `SignalGenerator` runs once a
  block before the buses (`process_peak`: its level in dBFS up to 0, not the WING's
  LEVEL range); each bus, main and matrix task adds it after its sum and talkback,
  each side at its own gain, ramped over a block. The consoles set it from their own
  state: the engine calls a hook with the console text whenever it changes
  (`Engine::set_console_hook`; the host's `ld_engine_create` sets
  `livedaw-ffi::console_hook`, which hands the text to `livedaw-promix`,
  `livedaw-02r` or `livedaw-x32` by profile), so the panel, MIDI, OSC, shows and
  scenes all reach it. A reset clears it.
- **SOURCE SOLO** (`monitor.rs`, `MonitorControls`): with SOURCE SOLO on CH39 or
  AUX7, a soloed source (`source_solo_port`; ROUTING > SOURCES' SRC SOLO, the
  WING's `$srcsolo`, or the host's own SOLO) is patched to that channel for the
  block (`ProcessContext::source_solo`, read in `read_hardware_inputs`; a pair plays
  in stereo) and the channel solos (`solo::console_pass`), so SOLO MODE routes it.
  The channel's own patch is untouched.
- **Solo and mute** (`solo.rs`): AFL (POST) solo reads the strip's output, after
  width and pan, so it follows the pan for inputs, aux and DCA members (WING 3.0.6;
  `post_solo_follows_the_pan`). Also before stage 1 the engine works out every strip's
  effective solo (own, a DCA's or a TALK SOLO tag) and the console's mute decision,
  which the strip's fader stage applies over its own mute (own, mute groups, DCA
  mutes) through `StripConsole::apply_mute`: SIP (SOLO MODE) mutes the input and aux
  channels that are neither soloed nor SOLO SAFE while an input or aux is soloed;
  MUTEGROUP/SIP OVERRIDE lets MUTE unmute a strip muted by a group, DCA or SIP until
  that cause changes; TALK ON tags unmute while their talk key is on. Strips report
  their MUTE state (`ld_strip_mute_state`; group mutes flash on the surface).
- **Monitor paths**: SPEAKERS (the `monitor_*` fields plus `speakers`) and PHONES
  (`phones`). Each has a SOURCE (MAIN.1-4, MTX.1-8, BUS.1-16, AUX.1-8, cross-
  faded when changed), SRC LEVEL, SRC MIX (the source's level while a solo reaches
  the path), PFL DIM, level, DIM amount and outputs. LIVE solos each strip to its
  `monitor_bus` (A = PHONES, B = SPEAKERS, A+B, as the WING's PH / SPK / PH+SPK) unless a
  path is picked while soloing
  (`solo_bus_override`); STUDIO and SIP solo to `solo_bus`, the selected path, which
  DIM, MUTE, MONO, SWAP and the talk MON DIM act on. DCAs named MON A / MON B / MON
  LVL add their level (and mute) to the PHONES, the SPEAKERS or both. The solo bus feed goes through
  `solo_tap` in `engine.rs`, the hook for solo-tap overrides (band, key, xover solo);
  LISTEN plays on the first selected path, a BAND SOLO boosted by that path's BAND
  SOLO.
- **Monitor path processing** (`monitor.rs`, `EngineControls::monitor`, path 0 =
  SPEAKERS, 1 = PHONES): DIRECT IN adds any input, aux, bus, main or matrix output
  at its own level (crossfaded when it changes); the EQ is the bus WING EQ (model
  STD: low shelf, 6 PEQ, high shelf; `WingEq`, so it glides like the strips');
  PAN, WIDTH and INVERT are one 2x2 matrix crossfaded over a block; DELAY (0.1-100
  m) crossfades between the old and new tap of a line that is always written; the
  LIMITER (-40..0 dB) is a stereo-linked peak limiter with instant attack and an 80
  ms release that meters its gain reduction (`limiter_gr_db`). A path that turns
  non-finite is reset and silenced for the block. The RTA of MONITORS EQ reads a
  path before or after its EQ: `AnalysisControls::strip_kind` = `ANALYSE_MONITOR`
  (-2), `strip_id` = the path, view `rta_view::MONITOR` (`analyser.rs`).
- **Talkback** (`talk.rs`, `EngineControls::talk`): the talkback channel (any input or
  aux channel; CH40 / AUX8 on SETUP) feeds its PFL copy to the buses (1-16), matrices
  and mains each talk path selects while its key is on, at TALK LEVEL or (USE SEND
  LEVELS) at the channel's own send levels, added to the destination's sum before its
  processing; the buses talked to are dimmed by BUS DIM and the selected monitor path
  by MON DIM. The application applies the keys' AUTO / PUSH / LATCH
  (`MixerEngine::talkKey`). Talk ramps belong to the destination tasks.
- Console-wide switches in `EngineControls`: PFL/AFL per strip type (`solo_afl` for
  input and aux channels, `bus_solo_afl`, `main_solo_afl`, `matrix_solo_afl`), the
  monitor keys (`monitor_dim` with `monitor_dim_db`, `monitor_mute`, `monitor_mono`,
  `monitor_swap`, ramped so they don't click), `dca_mute_groups`, `main_link` and
  `startup_main_mute` (applied by the application through
  `ld_engine_apply_startup_main_mute`).

## Console configuration and groups

The engine is moving to the *Universal core* (`docs/UNIVERSAL_MIXER.md`): a console
of any size, of which the WING is one configuration.

- `ConsoleConfig` / `Counts` (`livedaw-engine/src/config.rs`): how many channels,
  aux, buses, mains, matrices, DCAs, mute groups and FX slots the console has.
  `ConsoleConfig::wing()` is the WING's (40 / 8 / 16 / 4 / 8 / 16 / 8 / 16).
  `Engine::configure` makes the engine a fresh console of a configuration (a reset
  that builds its counts; `reset` keeps the configuration); `Engine::counts` says
  what it has now (channels and buses can be added beyond the configuration).
- `Profile` / `ProfileSpec` (`livedaw-engine/src/profile.rs`, Phase 3): the console a
  configuration emulates (`ConsoleConfig::profile`: the WING, or the Universal for no
  console's limits) and what that console is: its name, a new console's counts, its
  strips' chain templates and pre-fader orders (`ProfileSpec::template`,
  `pre_fader_order`, the WING's 24 process orders). `Profile::fits` says whether
  counts are the profile's; the engine makes a console the Universal when they leave
  them (`Engine::set_config`, `set_num_strips`). A strip keeps its console's
  `ProfileSpec` (`Strip::of_profile`; `Strip::new` is a WING strip) and runs its
  template. Shows store the profile (`<Console profile="...">`); C ABI 30
  `ld_engine_profile`. A console's own state beyond its strips (a ProMix 01's pairs,
  groups, processors) is text the engine keeps for its profile's code
  (`Engine::console_text` / `set_console_text`, versioned, cleared by a reset);
  shows and scenes store it (`<ConsoleState>`, with the FADER, SENDS, GROUPS and
  DYNAMICS sections). The profiles: the Universal, the WING, the X32 (Phase 4) and
  the Yamaha ProMix 01 (Phase 5: `Counts::PROMIX01`, `FaderLaw::PROMIX01`,
  `PROMIX01_PORT_GROUPS`, `Palette::PROMIX01`; C ABI 43 profile 3; its models in
  `livedaw_dsp::promix`, its chains `chain::PROMIX01_*`) and the Yamaha 02R (Phase
  6: `Counts::Y02R`, `FaderLaw::Y02R` and STEREO's `Y02R_STEREO` (a profile's mains
  may have their own law: `ProfileSpec::main_fader`, `fader_for`; C ABI 45
  `ld_engine_fader_law_of`), `Y02R_PORT_GROUPS`, `Palette::Y02R`, the strip slots
  of `profile::y02r`; C ABI 45 profile 4; its models in `livedaw_dsp::y02r`
  (`Y2EQ`, `Y2CMP`...; the compander a curve of its own, `Curve::Compand`), its
  effect types `livedaw_dsp::y02r::fx` (`Y2...` tokens, on the ProMix 01's
  `Stage` and `Taps` and the WING's AMBI, GATED and REVERSE), its chains
  `chain::Y02R_*`). A strip's factory settings, colour
  and name come from its slot (`Strip::of_profile_in`): a bus's id is its slot, a
  channel's isn't. A profile's buses, mains
  and matrices may have several orders (`ProfileSpec::output_orders`, picked by the
  strip's process order: the ProMix's dynamics PRE or POST fader).
- `livedaw-promix` (Phase 5): the ProMix 01 over the engine. `State` (its three
  dynamics processors, pairs, groups, SEND3-4 stereo, oscillator; as text),
  `Console` (its panel's operations on the engine's strips: pairs linked, groups,
  a processor written onto the dynamics block of the strip it is patched into),
  `library` (its effects, dynamics and EQ programs) and `params` (its 531
  parameters as internal values, what its control changes carry), `midi` (its
  MIDI: the control change and program change tables, Channel and Register modes,
  the value scaling, bulk dumps and requests, Key Remote; `Midi::receive`, `poll`,
  queued messages and events for the app; a show's scene memory read or written
  without a recall through a scratch engine, `ld_promix_show_scene_bytes` /
  `_store_scene_bytes`). C ABI 44 `ld_promix_*`
  (`livedaw-ffi/src/promix.rs`); the app's `ProMix` (`src/engine/ProMix.h`, held by
  the MixerEngine) and `ProMixMidi` (`src/engine/ProMixMidi.*`, a `MidiProtocol`
  over one port). Its effect
  types are `livedaw_dsp::promix::fx` (`FX_MODELS`, `PM...` tokens; the devices
  run the WING's in series and `Taps`, a delay of their own).
- `livedaw-01v`: the Yamaha 01V's edit buffer and MIDI (`params`, `midi`) over the engine, its
  libraries' presets and user programs (`library`), CH COPY (`copy`), REMOTE's MMC and USER DEFINE
  (`remote`) and its own state in the console text (`console`: the OMNI OUT delays, monitor sources and
  STEREO CASCADE it sets on the engine's `console_io`); its MIDI protocol is `Y01VMidi`
  (`src/engine/Y01VMidi.*`, a `MidiProtocol` over one port), its setup, tables and memory are `Yamaha01V`
  (held by the MixerEngine).
- `livedaw-02r` (Phase 6): the Yamaha 02R over the engine, as `livedaw-promix` is the
  ProMix 01's (whose value steps and pans it reuses). `State`:
  - pairs, aux and bus pairs, fader and mute groups, gangs
  - the stereo strips' pans, direct outs
  - the dynamics processors' keys, recall safe and fade times, the oscillator
  - written and read as text

  `library` holds its EQ, dynamics and effects programs (40 presets each,
  user programs). `Console` (`Y2Strip`, the strips by the engine's numbering)
  is its panel's operations on the engine's strips:
  - pairs linked, fader groups by steps, mute groups flipping, gangs by offset
  - aux sends and routing
  - EQ and dynamics steps, the keys as the engine's `sc_source` / `sc_tap`

  `params` is its edit buffer as 2016 bytes at Sidecar's addresses (the
  guides give none): 55 strips of 28 bytes, then the inputs' aux sends. Its
  parameter changes address them and its scene dumps carry them. `midi` is
  its MIDI: program changes, control changes through its assign table,
  SysEx (parameter change, recall / store, key and fader remote), bulk dumps.

  C ABI 46 `ld_y02r_*` (`livedaw-ffi/src/y02r.rs`): the panel's values as
  edit buffer bytes (`ld_y02r_get` / `set`). The app's `Yamaha02R`
  (`src/engine/Yamaha02R.h`, held by the MixerEngine) and `Y02RMidi`
  (`src/engine/Y02RMidi.*`, a `MidiProtocol` over one port). Its surface is
  `Y02RSurface` (`src/ui/Y02RSurface.*`): the panel's values as edit buffer
  bytes and state values.
- Laws (Phase 3 step 3): a `ProfileSpec` names its fader law (`FaderLaw`,
  `livedaw-dsp/fader.rs`: (position, dB) breakpoints and an optional step count, so
  a 128 position fader fits) and its pan law (`PanLaw`, `util.rs`: the mono and
  stereo gain functions); both profiles use the WING's (`FaderLaw::WING`,
  `PanLaw::WING`). Strips pan by their spec's law, scene fades run along the
  console's fader law, and the app reads it through C ABI 31 `ld_engine_fader_law`
  (`FaderLawC`; C++ `FaderLaw`, `src/engine/FaderLaw.*`). The UI's `ui::fader` uses
  the law `MainComponent::refreshAll` sets from the engine; a console's protocol
  keeps its own (`MidiRemote` and `livedaw-wing` use the WING's, `FaderLaw::wing()`
  and `fader_to_pos`).
- Port groups (`livedaw-engine/src/ports.rs`, Phase 3 step 3): a `ProfileSpec`
  names its console's sources and destinations as its routing pages group them
  (`PortGroup`: name, label prefix, inputs and/or outputs, the engine index of its
  first port or none for n/a tiles and the app's own groups, its size and how far
  it grows). The WING's 25 (`WING_PORT_GROUPS`) are ranges of the engine's one
  numbering (`sources.rs`, `routing.rs`); `group_of` finds an index's group. C ABI 31
  `ld_engine_port_groups` (`PortGroupC`, `MixerEngine::getPortGroups`), and C ABI 34
  `ld_profile_port_groups` without an engine. The routing pages
  (`src/ui/RoutingGroups.h`) show the console's profile's (`routing::setProfile`,
  set by `MainComponent::refreshAll`; a `Group` is a place in the profile's list):
  names, tile prefixes, sizes and the tiles' sources and output ports; the menus'
  arrangement is the WING's.
- Colours (Phase 3 step 7): a `ProfileSpec` names its `Palette` (named RGB colours,
  the colour picker's order, a new strip's); a strip's, source's or DCA's colour is
  an index into it. A profile also names its strips' labels ("CH" of "CH 1",
  `ProfileSpec::label`). The interface shows the console's (`setShownProfile` in
  `src/engine/Strip.h`, set by `MainComponent::refreshAll`: `label`, `consoleColour`,
  `consoleColourName`, `consoleColourAtGrid`; C ABI 34 `ld_profile_colour_*`,
  `ld_profile_strip_label`). The WING's and the Universal's are the WING's.
- Remote protocols (Phase 3 step 6): a `ProfileSpec` names its `Remotes`: a
  `MidiProtocol` (or none) over the app's MIDI ports and the `NetworkProtocol`s its
  servers run (bits in C ABI 33 `ld_engine_remotes`). The WING's and the Universal's
  are `Remotes::WING`. `livedaw_wing::profile` is that crate as the WING's profile:
  its servers run only the protocols the console's profile names
  (`Config::limited_to`, applied by `ld_wing_start`).
- The strip's own blocks (Phase 3 step 5): FILTER, GATE, EQ, DYNAMICS, INS 1 and
  INS 2 are `Block`s like the extra ones (parameters and DSP state together), kept by
  `OwnBlocks` in `StripParams` and run by the template's nodes; the slots' meters
  stay in `StripMeters`. Code reaches them through `StripParams::filter()`...
  (`own_block(k)` for the DSP state); the C ABI's `StripParams` holds pointers to
  their parameters (ABI 32), which the C++ accessors (`filter()`...) follow.
- Processing models (Phase 3 step 4): a `ProfileSpec` names the models its blocks
  may hold (`models: &ModelTables`, `livedaw-dsp/src/model.rs`: the dynamics, aux
  dynamics, channel and bus EQ, filter tool and FX tables). The WING's and the
  Universal's are `livedaw_dsp::wing::MODELS`; the host's model calls
  (`ld_model_*`) number the tables by `ModelTables::table`.
- Sends (`sends.rs`): a strip's sends to buses, mains and matrices are paged banks
  (`Bank<T>`) by the destination's index: `sends` (by bus slot, up to `MAX_BUSES`),
  `mains` and `matrices` (up to `MAX_MAINS` / `MAX_MATRICES`, 256). Pages are added
  by the message thread and freed with the strip, so the audio thread reads them
  lock-free (`find`; no page = no send). Each send holds its own gain ramp, owned by
  the task that sums its destination. The engine creates a new strip's sends to the
  console's mains and matrices (`Strip::create_sends`), with the factory settings
  (`BankItem::factory`: channels and aux feed Main 1, a WING's buses 9-16 too). C++
  reaches them as `strip.mains[i]` / `strip.matrix[i]` (`ld_strip_main_send`,
  `ld_strip_matrix_send`, ABI 26).
- DCAs and mute groups: the engine holds 256 of each (`MAX_DCAS`,
  `MAX_MUTE_GROUPS`) and the console uses the first `num_dcas` / `num_mute_groups`
  (`set_num_dcas`, `set_num_mute_groups`: never below a group in use, so a hidden
  group never acts on a strip). A strip's memberships, the engaged mute groups and a
  source's mute groups are `AtomicGroupSet`s (`groups.rs`: four `AtomicU64`s; C++
  `ld::GroupMask`, its value `ld::GroupBits`); the audio thread walks only the set
  bits. A strip's mute cause (`solo.rs`), which MUTEGROUP/SIP OVERRIDE compares
  block to block, is a 64-bit signature of the groups, DCAs and SIP muting it. Show
  files store a set as a decimal mask while only groups 0-63 are in it (what shows
  always stored), else as four hex words (`GroupSet::to_attr`); scopes, safes and
  snippets carry group sets too (`LdScope`, ABI 25).
- The WING's surface, screens and remotes address its 16 DCAs and 8 mute groups
  (`WING_DCAS`, `WING_MUTE_GROUPS`; C++ `kWingDcas`, `kWingMuteGroups`); setting the
  WING's memberships (`/ch/n/tags`) keeps the groups beyond them.

## Strip chains

A strip runs its processing as a chain of nodes (`livedaw-engine/src/chain.rs`,
`Strip::run_chain`): blocks (`Input`, `Delay`, `Filter`, `Gate`, `Eq`, `Dynamics`,
`PreInsert`, `PostInsert`, `Fader`, the `Pfl` and `Post` copies, `TapShaper`), tap
markers (`Tap`: the TAP-mode copy and the key taps, `strip::tap` and `keytap.rs`)
and RTA markers (`Rta`). A strip's chain is its profile's template
(`ProfileSpec::template`); the WING's (`chain::template`) are
channels, aux, and buses / mains / matrices, as in the signal flow above. A
channel's four `Slot` nodes are the GATE, EQ, DYNAMICS and INS 1 slots in its process
order, resolved through `PROCESS_ORDERS` each block, so the 24 orders are
permutations of one group and TAP 3 / 4 / 5 stay after the 1st / 2nd / 3rd block.
Each node reads the strip's channel count when it runs (an insert can widen a mono
strip).

Extra blocks (`blocks.rs`): a strip can have up to `MAX_EXTRA_BLOCKS` (32) more
filters, EQs, dynamics, inserts and delays anywhere among its template's nodes. They
live in a `ChainLayout` (`Step::Node` / `Step::Block`) that the message thread builds
and publishes on the strip (`Strip::set_layout`, an `AtomicPtr`; null = the template;
the old layout goes to the garbage list). A `Block` (`Arc`, shared between layouts)
holds its parameters (the same `#[repr(C)]` blocks as the strip's own, or
`DelayParams`), its meters and its DSP state, prepared on the message thread, so it
keeps its settings and state when the chain around it changes. `Engine::insert_block`
/ `restore_block` / `move_block` / `remove_block` / `clear_blocks`; a block's place is
an index into `Strip::steps`. An EQ block uses its strip's EQ table; a dynamics block
keys like the strip's slots; an insert block runs an FX slot like INS 1 (FX slot use,
`fx_in_use` and the delay compensation's tap latencies walk the chain:
`Strip::own_latency`). Shows store a strip's blocks as `<Chain><B uid kind at>` with
the block's settings when its section is captured (filter and delay: PREAMP, EQ, DYN,
inserts: INSERTS); a console load rebuilds the chain, a scene recall only sets the
blocks' settings (by `uid`), and snippet REC pairs them by `uid`.

User taps (`taps.rs`): a strip's taps have ids, 0-9 the WING's (`strip::tap`,
`keytap::TAP_EQ_POST`, `TAP_INS2`) and 16-47 user taps, placed as `Node::Tap(id)` steps
of the chain layout (`Engine::insert_tap` / `restore_tap` / `move_tap` / `remove_tap`). A send to a
bus, main or matrix whose `tap` names one takes its source's signal there like a
pre-fader send (cut by the source's mute unless it ignores it; the send's pan or the
source's). The strip copies the tap into a stereo buffer of its own (`StripTaps`)
when it runs the node, but only for taps a send reads: `Engine::update_taps` (from
`collect`) plans the buffers and retires the others through the garbage list. A
buffer carries the block it holds; a destination takes it only when written this
block (the source runs in an earlier stage), else silence, and a bus send closing a
loop can't take one. User taps are not delay compensated. Shows store them as `<T id
at>` in `<Chain>` and a send's `tap` when it has one.

The C ABI gives the chain to C++ (ABI 28, `livedaw-ffi/src/chain.rs`, message thread).
`ld_strip_chain` lists the steps in processing order (`LdChainStep`: what runs; a tap's
id, an RTA point or a block's kind; a block's id; and for a process order slot, the
slot, with the block it runs now as what runs). `ld_strip_block` gives a block's
parameters (by its kind) and meters (`LdBlock`, `BlockMeters`), which live like strip
pointers: until the block is removed and `ld_engine_collect` has run.
`ld_engine_insert_block` / `move_block` / `remove_block` / `clear_chain` and
`ld_engine_insert_tap` / `move_tap` / `remove_tap` change the chain;
`ld_strip_set_block_model` and `ld_strip_block_response` (the curves of EQ, filter and
dynamics blocks) serve block editors. The C++ facades are `Strip::getChain`
(`ChainStep`), `getBlock` (`ChainBlock`: typed parameters, meters), `insertBlock`,
`moveBlock`, `removeBlock`, `clearChain`, `insertTap`, `moveTap`, `removeTap`,
`setBlockModel`, `getBlockResponse`, and `MixerEngine::setConfig`
(`ld_engine_set_config`: a configuration's structure without its channels).

## Processing models

A model is described in console-neutral terms in `rust/crates/livedaw-dsp/src/model.rs`
(`ModelSpec`, `ParamSpec`, `ParamKind`, `ModelCategory`, `Params`, `ModelTables`; value
text keeps the WING's conventions for now). `livedaw_dsp::wing` re-exports them for its
own code. `rust/crates/livedaw-dsp/src/wing/models_gen.rs` holds the WING's model tables: the 32
dynamics models, the channel and bus EQ models, the filter tools, the 24 process
orders and the tap points. `tools/wing/gen_models.py` generates the file from libwing's
parameter map (`propmap.jsonl`, WING firmware 3.1) and the console's defaults in
`tools/wing/model_defaults.json` (what WING Edit 3.3.4, which runs the console's
firmware, saves for each model selected without parameters). Each model is a list of
parameters (id, kind, range, unit, choices, default). `ParamSpec::display` writes a
value as the console does: the parameter's fixed decimals, kHz with the k as the
decimal point, times in ms. A block stores its values as a flat array
of atomics in table order (`DynSlotParams.values`, `EqBlockParams.values`), and
choosing a model loads its defaults. The DSP recreates each model from its controls,
ranges and behaviour; nothing is circuit-modelled. The C++ side and the UI read the
same tables through `ld_model_*` (`livedaw-ffi/src/models.rs`, `src/engine/Models.*`).

## Rust engine and C++ host

| Layer | Language | Where |
|---|---|---|
| DSP (filters, EQ models, dynamics models, the FX rack's devices, delay) | Rust | `rust/crates/livedaw-dsp` |
| Realtime engine (the console's configuration, strips and their chains, extra blocks and taps, sends, DCAs, mute groups, FX slots, automix, solo, monitor, output protection, worker pool, deferred frees) | Rust | `rust/crates/livedaw-engine` |
| Recorder (SPSC rings, WAV / RF64, AIFF, FLAC and MP3 codecs, transport, disk reader and writer threads, playlist rendering) and the USB recorder / player (`usb`) | Rust | `rust/crates/livedaw-recorder` |
| Sessions (console state, Show > Scene > Snippet, fades, fader banks, show files, legacy import) | Rust | `rust/crates/livedaw-session` |
| WING interoperability (parameter tree, mapping, discovery / OSC / native servers, .snap / .show files) | Rust | `rust/crates/livedaw-wing` |
| Web remote server (HTTP + WebSocket, PIN, screen tiles, browser input) | Rust | `rust/crates/livedaw-web` |
| C ABI | Rust + C++ header | `rust/crates/livedaw-ffi`, `include/livedaw_engine.h` |
| Audio devices (ASIO, CoreAudio, ALSA, JACK, WASAPI), plugin hosting (VST3/AU/LV2), UI | C++ / JUCE | `src/` |

`src/engine/MixerEngine`, `Strip`, `FxSlots`, `Models`, `Show`, `Recorder`, `UsbRecorder` and `LayerSet` are thin
C++ facades over the Rust code. `Strip` and `FxSlots` are stateless views: names,
colours and slot state live in the engine, and `MixerEngine::syncStrips()` rebuilds the
views after a show load changes the console from Rust.

- **Shared parameters.** Strip parameters, meters, sends, DCAs, FX slot controls and
  engine controls are `#[repr(C)]` blocks of atomics owned by Rust (a strip's own
  blocks through pointers in its `StripParams`). C++ sees the same
  memory as `std::atomic<float/bool/int32_t>` structs, and the UI writes them directly
  with no FFI call. Both sides describe the layout; `ld::verifyLayout()` compares the
  two at startup and in the tests (ABI version 42), and the app refuses to run if they
  differ.
- **FX meters (ABI 23).** A device reports its screen's live values with
  `FxAlgo::readouts` (48 floats laid out per device, documented in each device's
  module; 0 = idle; levels linear peaks falling 60 dB/s or VU levels, reductions in dB
  following the processor's envelope; helpers in `livedaw-dsp/src/wing/fx/meters.rs`).
  `FxRack` copies them into atomics after each block and meters the slot's input and
  output (FX SEND and RETURN for the outboard insert) with the same fall, so screens
  poll any time (`ld_fx_readouts`). The faceplates bind an element to a readout
  (`fp::Element::meter`, `fp::rd`), poll at 30 Hz with `meters::Ballistics` and
  repaint only the live elements that moved (`paintDesign` culls the rest).
  `FxAlgo::latency` (the PRECISION LIMITER's look-ahead) feeds the slot's latency, the
  delay compensation and FX MIX's dry delay.
- **FX slots.** The engine holds `MAX_FX` (64) slots: `EngineControls::fx` and the
  racks are fixed arrays, so the audio thread never sees them grow. `Engine::num_fx`
  (SETUP > GENERAL > FX SLOTS, `ld_engine_set_num_fx`) is how many the console uses:
  the WING's 16 (`WING_FX`) by default; `set_num_fx` never goes below a slot in use
  (`fx_in_use`: any model but NONE, or an insert assigned to it), and loading a show
  or recalling a scene raises it to cover what they fill (`console::fit_fx_slots`);
  `Engine::collect` does the same for a slot used any other way (a channel preset's
  insert, a copy, a remote), so the console always shows every slot that runs.
  Shows save the slots in use; scope and safe masks are 64-bit. A dLive's 64 Dyn8 engines
  are therefore not FX slots but racks of their own (`ufx.rs`), named by an insert as
  `DYN8_FX_BASE + n`, with their settings outside `EngineControls`; the same module holds
  every FX engine's key source, the Global Key, the MIDI note queue and a dLive's RackUltra
  channel strips (FX 17-24), which `FxRack::process` runs around the slot's device. The WING remote and
  the MIDI remote map FX 1-16 only. The first 16 slots are the WING's FX rack. Each holds one device from the
  console's FX table (`FX_MODELS`, generated like the processing models): the 26
  premium effects (reverbs, chorus/flanger/phaser, delays, pitch; slots 1-8 only), the
  32 standard effects (EQs, dynamics, enhancers, amps, utilities) and the 5 channel
  strips, or **EXT**: a VST3/AU/LV2 plugin, or with SOURCE OUTBOARD the WING's
  EXTERNAL effect, an outboard insert (below).
  - Built-in devices live in `livedaw-dsp/src/wing/fx` (one module per family, shared
    building blocks in `blocks.rs`). A device is an `FxAlgo`: it is created on the
    message thread (allocating its buffers for the sample rate and block size), then
    swapped into the slot (`AtomicPtr`) and runs on the audio thread without
    allocating or locking. `FxDevice` feeds it the slot's parameter atomics
    (`FxParams::values`) when they change. A replaced device is freed through the
    epoch garbage list. Setting the model through the parameters (a scene recall, the
    UI) is picked up by `ld_engine_collect`, which builds the device.
  - Plugin instances stay in C++ (`FxSlots`). Each loaded slot registers `process`
    and `release` callbacks with the engine (`ld_fx_set`, which also sets the model to
    EXT). A replaced plugin's `release` runs on the message thread once no audio
    callback can still reach it.
  - A slot's plugin may be a `PluginChain` (`src/engine/PluginChain.*`): up to 8
    plugins in series behind one `AudioPluginInstance`, so the engine, fault
    detection and the slot's CPU meter see one plugin. Chains are immutable; adding,
    removing or moving a plugin (`FxSlots::addToChain`...) builds a new chain that
    shares the members (`shared_ptr`, with their bypass flag and what they were
    prepared for) and swaps it in through `ld_fx_set`. The engine runs one chain or
    the other, never both, and members already prepared aren't prepared again, so they
    keep running. In a chain of several, the chain checks each member on its own
    (exceptions, NaN/Inf per block, a sandboxed member's missed block): a failing
    member is marked faulted (an atomic on the shared member) and passed through,
    and the slot doesn't fault; `MixerEngine::pollPlugins` logs it. A chain of one
    fails the block, so the engine auto-bypasses the slot as for a plugin on its
    own. The chain's latency is the sum of its members' that are neither bypassed nor
    faulted. Shows store a chain as a `<PLUGINCHAIN>` element in place of `<PLUGIN>`
    (the Rust session passes either through the plugin bridge), with each member's
    chain window zoom and collapsed state; a chain of one with default settings is
    stored as a plain plugin.
  - Rust runs the slot from whichever thread runs the strip whose PRE or POST insert
    uses it, keeps a dry copy for the slot's FX MIX, and auto-bypasses the slot if a
    plugin reports an error (a C++ exception is caught in the callback) or a device or
    plugin returns NaN/inf. A slot runs for one strip per block: a second insert on
    the same slot passes its signal through and the slot is flagged as double
    assigned. The engine measures each slot's load.
  - Devices are stereo. A mono strip feeds both inputs and takes the average of the
    two outputs back.
  - **Outboard inserts** (`fx.rs`, WING manual 11.11 p. 164). EXT's parameters are
    the WING's `/fx/N/EXT/*` (`egrp`, `ein`, `emode`, `lat`, `trim`, generated with
    the other models) plus Sidecar's `src` (PLUGIN / OUTBOARD; `params::ext`). An EXT
    slot without a plugin and with SOURCE OUTBOARD writes its input, at TRIM and in
    FX MODE (mono sum, L/R, or mid/side), into a send buffer of its own, stamps it
    with the block, and puts the RETURN in its place: the processed source of
    `egrp`/`ein` and, STEREO or MID/SIDE, the next one (`ext_return_input`, the same
    mapping as the remote's patch), decoded back to L/R. The output stage adds each
    slot's send of this block to the ports in `FxParams::send_left` / `send_right`
    (ABI 21; WING FX SEND 2n-1 / 2n, ROUTING > OUTPUTS), like a strip's outputs. No
    allocation or lock: the buffers are sized in `prepare`. The send leaves in this
    block and can only return in a later one, so the slot's latency is the round
    trip (`Engine::set_io_latency`: one block plus the interface's reported input
    and output latency, `ld_engine_set_io_latency` from `MixerEngine`) plus LATENCY
    in samples (the tree's `lat` has no unit, unlike the console's ms parameters);
    `effective_latency` gives it to the delay compensation and the FX MIX's dry
    ring as a plugin's. Without a RETURN the slot passes its signal through
    (the send still goes out) and adds no latency. Installing a plugin sets SOURCE
    PLUGIN and keeps the other EXT values; a slot with a plugin always runs the
    plugin. Remote clients see the slot as EXT either way; their `mdl` EXT makes an
    outboard insert (`livedaw-wing` `set_fx_model`).
- **Plugin delay compensation** (`livedaw-engine/src/pdc.rs`). `FxSlots` passes each
  plugin's `getLatencySamples()` to its slot (`ld_fx_set_latency`, an atomic store,
  also from the plugin's latency-change notification). On the message thread,
  `Engine::update_pdc` (run by `ld_engine_collect`) works out a plan stage by stage:
  each strip's tap latencies (TAP, PFL, POST, OUT) from its inserts, and for every
  bus, main and matrix the latency of its latest enabled source, which it aligns
  the others to and carries on into its own taps. The audio thread reads a source
  delayed by `target - latency` from a history ring of that tap: one ring per
  (strip, tap) serves every destination, holds 8192 samples plus a block, stores
  each sample twice so any window is contiguous, and is allocated by the plan only
  where a delay is needed (retired when none is). Input channels write their rings
  after automix, the others right after they run. A slot's FX MIX delays its dry
  copy by the plugin's latency from a ring of its own. An outboard insert's latency
  is its round trip plus LATENCY.
- **FX in sessions.** A slot saves its device and parameter values (EXT's too, beside
  a plugin) and its FX SEND outputs (`sendL` / `sendR`; FX presets drop them). An
  EXT slot with SOURCE OUTBOARD recalls like a built-in device (in safe mode too);
  shows from before the outboard insert have no `src`, so their EXT slots stay
  plugin slots. Plugins are
  reached through a *plugin bridge* implemented by `Show`: capture a slot (description
  XML + base64 state), restore one (state only, or by creating the plugin on show load)
  and clear one.
- **Panics.** Every FFI entry point and every worker task runs under `catch_unwind`.
  A panic in the audio path outputs silence for that block and increments
  `engineFaults`. It never unwinds into C++.

## Threads

| Thread | Does |
|---|---|
| Message (UI) thread | Adds/removes strips, loads plugins, writes parameters, collects garbage (`ld_engine_collect`, 10 Hz), runs scene fades (`ld_show_tick`, 60 Hz). |
| Audio thread | `ld_engine_process`. Never allocates, locks or frees. |
| DSP workers | Realtime-priority JUCE threads lent to the Rust pool (`ld_engine_run_worker`). They process strips in parallel with the audio thread. |
| Disk reader | Rust thread (started on the recorder's first use). Renders the playlist ahead of the play position into the playback rings. |
| Disk writer | Rust thread. Writes the record rings to WAV files, computes the recording peaks, finalizes the takes. |
| USB disk | Rust thread (the USB recorder / player, started on its first use). Primes and tops up the player's ring, writes the USB recordings. |

### Parameters
The UI writes the shared atomics and the audio thread snapshots them once per block.
Gains are ramped across the block, and filter and EQ coefficients are smoothed.

### Structure changes
The engine keeps an immutable topology (`Arc<Strip>` lists) behind an `AtomicPtr`.
Adding or removing a strip builds a new topology on the message thread and swaps the
pointer. The old topology, removed strips and released plugins go to an epoch-based
`Garbage` list. It frees them on the message thread once the audio callback has
completed a full cycle, so no running callback can still hold a pointer to them.

### Parallel processing
`WorkerPool::parallel_for` is a fork/join with no allocation. The audio thread
publishes a job (generation, task count and next index packed into one 64-bit atomic),
wakes the workers (spin, then park/unpark) and helps with the work itself. Each block
has four parallel stages: channels and aux, buses, mains, matrices.
Channels and aux run in more than one fork/join (waves) only when keys come from
other channels (*KEY TAP* above), buses only when buses send to buses (*Bus to
bus* above).
Automix, the user signals, the monitor and writing the outputs run on the audio thread.
The send effects (the FX slots a bus feeds) run side by side, one task each, ahead of the
channels, each with a key buffer of its own.

### Measuring the CPU use
`cargo run --release -p livedaw-engine --example bench_blocks` times the audio callback
headless at 48 kHz and 128 samples on the WING (40 channels, gate, dynamics, EQ and filters
on, sends to every bus and matrix), the X32, a dLive at its full size and the PLUG-IN HOST
with 64 channels, and prints the mean, the median, the 99th percentile and the worst time
per block, the thread's CPU cycles per block and the realtime load (`--workers N` lends the
engine N worker threads; with none the engine runs on one thread, the cleanest measure of
the work). The consoles and their fixed input are `tests/common/rigs.rs`, shared with
`tests/null_render.rs`: that test renders the same signal through the same four consoles and
compares every output sample's bits with a checksum made before the CPU work (`null_reference.txt`),
so an optimisation that changes the sound fails it. `NULL_DUMP=<dir>` writes the raw output
and `NULL_COMPARE=<dir>` reports how far a build is from such a dump.

### Measuring start-up and loading
`LiveDAWTests StartupBench` (`tests/StartupBenchTests.cpp`, a category of its own) times, headless and in
ms, the steps of a start (plug-in host, engine, autosave read, audio device types, main component, first
paint, the mixer chooser), switching through all twelve consoles (a fresh console, cold first round and
warm rounds), loading and saving a large WING show (40 processed channels, an effect in each slot, 100
scenes) and recalling scenes on the WING and the PLUGIN HOST with fake plug-ins. It prints the mean and
the worst case. `STARTBENCH_PROFILE=startup|switch|load|recall` runs one phase under a sampling profiler
(`tests/SampleProfiler.h`, Windows) that names the functions the time went in (`STARTBENCH_KIND=<console>`
narrows `switch` to one console).

## Recorder

`rust/crates/livedaw-recorder` (no dependencies), owned by the engine; C++ facade
`src/engine/Recorder.*` over `ld_rec_*`. The UI owns the project (tracks, clips,
undo, files); the recorder knows the playlist it was last given and the takes it
recorded.

- **Transport** (`audio.rs`, audio thread): Stopped / Starting / Playing / Recording,
  the position (samples at the engine rate) and a loop range. The message thread sends
  commands through an SPSC queue; getters already show a command the audio thread
  hasn't taken (play reads Starting at once, a locate its target).
- **Per chunk** (`engine.rs` `process_inner`): `begin_chunk` takes the commands, starts
  rolling once the reader has primed, shortens the chunk at the loop end and at a
  pending ring switch (every chunk is contiguous on the timeline) and fills the 64
  playback buffers (silence unless rolling, and while Starting); the strips run
  (playback channels are sources); hardware inputs are recorded at the start of the
  chunk, strip taps after stage 6 (`StripPreFader` = the PFL tap, `StripPostFader` =
  after fader and pan; strips by kind and number as shown, CH 3 = 3, BUS 12 = slot 11;
  a missing strip records silence); `end_chunk` commits the recorded frames and
  advances the position. Sample accuracy: playback sample i of a chunk at position p
  is p + i; recorded sample k of a take is its start + k.
- **Playback rings** (`reader.rs`): two planar rings ("slots") of 2 s, one lane per
  playback channel the playlist uses. Play or locate puts the transport in Starting
  with a new epoch: the audio thread uses no ring; the reader primes slot 0 from the
  position (0.25 s), publishes it, rolling begins with a 256-sample fade-in. A locate
  or stop while rolling fades the chunk out first (256 samples). A playlist or loop
  change while rolling: the reader renders the new content into the other slot from a
  transport frame S a little ahead (50 ms, doubled after a miss), publishes a switch
  request (seqlock); the audio thread splits its chunk to land on S and crossfades
  over 512 samples, or reports a miss and keeps playing the old ring. The audio thread
  never waits. An underrun plays silence, counts a dropout and skips the missing
  frames later, so playback stays aligned.
- **Rendering** (`playlist.rs`): clips (file offset, start, length, gain, fade in /
  out with Linear, EqualPower or SCurve curves; a linear crossfade sums to 1),
  overlapping clips summed, track gain and mute; mono files feed both sides of a
  stereo track, stereo files are averaged on a mono one. Recording never loops.
- **Recording** (`writer.rs`): `record` creates the files in the record format
  (`set_record_format`: 32-bit float WAV by default, `codec::create_writer`; or fails),
  one record ring (4 s, one lane per mono stream) per recording. The writer drains it,
  computes min/max peaks per 256 samples (`getRecordingPeaks`), rewrites the headers
  every 2 s and, once the audio thread has let go (stop, locate, device restart,
  shutdown), finalizes the files; only then does a take appear in
  `takeFinishedTakes`. The take ends with the chunk that saw the stop. An overrun
  becomes silence in the file (a gap record), so the take stays aligned. Record meters
  (`getRecordLevel`) are peaks the audio thread stores.
- **WAV** (`wav.rs`): the writer reserves a `JUNK` chunk the size of `ds64`; past
  4 GB the header is rewritten in place as RF64. A file whose header is behind its
  data (crash) reads to its end. The reader takes 16/24/32-bit integer and 32-bit
  float, plain, `WAVE_FORMAT_EXTENSIBLE` or RF64.
- **Codecs** (`codec/`, no dependencies, written from the format specifications):
  `AudioWriter` / `AudioReader` traits, `create_writer` (by `EncodeFormat`) and
  `open_reader` (recognizes the format by its contents), used by both recorders'
  writer threads and by the playlist renderer and the USB player's reader. AIFF
  (`aiff.rs`: big-endian 16/24-bit, AIFF-C `fl32`; headers rewritten every 2 s like
  WAV), FLAC (`flac.rs`: 4096-sample blocks, constant / fixed 0-4 / LPC up to order 12
  with Rice or Rice2 residuals in partitions, stereo decorrelation, verbatim fallback;
  STREAMINFO says "unknown length" until `finalize` patches the total and the MD5; the
  decoder checks CRC-16, seeks by SEEKTABLE or by bisecting on frame headers, and
  measures a stream cut short from its last frames), MP3 (`mp3/`: MPEG-1 Layer III,
  CBR 128-320 kbit/s at 32 / 44.1 / 48 kHz; polyphase analysis, MDCT, alias
  butterflies, a spreading masking model, the two nested loops, Huffman coding with
  the standard tables, mid/side; no bit reservoir; an `Info` frame in the LAME layout
  carries frames, encoder delay and padding, patched on finalize; the decoder handles
  any MPEG-1 Layer III stream (reservoir, short / mixed blocks, M/S and intensity),
  skips the delays (gapless, sample-aligned with what was recorded), indexes frames
  lazily and restarts 10 frames before a seek target). Tests cross-check with ffmpeg
  when it is installed (FLAC bit-exact, every Huffman code, LAME / shine files).
  C ABI `ld_afw_*` / `ld_afr_*` for the C++ side (`src/engine/AudioFileFormat.*`:
  `AudioFileWriter`, `AudioFileReader`, and `EngineMp3AudioFormat` registered first in
  the project's `AudioFormatManager`). MP3 encoding costs about 1/50 of a core per
  mono track.
- **Health**: `getDropouts` counts ring under/overruns and write errors;
  `getDiskLoad` is the fullest record ring / emptiest playback ring. Offline drivers
  (tests, rendering faster than real time) call `waitForDisk` between blocks.
- **Virtual device** (`src/engine/VirtualAudioDevice.*`): the device type
  "Virtual (no hardware)" runs the callback from a clocked thread with 64 silent
  inputs and 64 outputs. `Main.cpp` registers it after the platform types, so it is
  only used when chosen (SETUP > SIDECAR or the saved device settings).

## USB recorder / player

`rust/crates/livedaw-recorder/src/usb` (`UsbDeck`, owned by the engine next to the
multitrack recorder; C ABI `ld_usb_*`, scalars and strings only; C++ facade
`src/engine/UsbRecorder.*`; screen `src/ui/UsbRecorderPage.*`). The WING's USB
recorder (`/rec`) and player (`/play`), on the multitrack recorder's rings, codecs
and disk-thread design.

- **Engine hooks** (`engine.rs`, "USB deck hooks"): `begin_chunk` / `end_chunk` run
  next to the multitrack recorder's in each chunk. The four player buffers are sources
  after the playback channels (`SourceDsp`, table indices `USB_PLAYER_SOURCE_INDEX`..,
  input `USB_PLAYER_SOURCE_BASE + n`, resolved by `source_ptr`), so channels patch and
  process them like any input. After stage 6, `record_usb` writes the four RECORDER
  ports: each holds a `RecTap` (an `AtomicI32` code: off, a source's input index, or a
  strip by kind and number and its channel), read as the strip's hardware output
  carries it (input / aux channels their PFL direct out, the others after fader and
  pan). The ports are metered while not recording. ROUTING shows them as the output
  group RECORDER; a tap leaves the strip's own outputs alone.
- **Recorder** (audio thread `usb/audio.rs`, disk thread `usb/disk.rs`): REC creates
  the first file on the message thread (an error is reported at once) and hands a
  `RecSession` (a 2- or 4-lane ring of 4 s, an event queue, the files to come) to the
  disk thread and, through an `AtomicPtr`, to the audio thread. PAUSE stops writing
  (the file stays open); NEW FILE creates the next file first, then the audio thread
  queues a `NewFile` event at the ring frame it reached, where the disk thread switches
  files: no sample is lost or doubled. Overruns become gap events (silence). STOP ends
  the session at the frames committed; the disk thread drains it and finalizes the
  file (`RecFormat`: WAV / FLAC / AIFF 16/24-bit or 2-channel MP3 through
  `codec::create_writer`; a file that got no sample is deleted).
- **Player:** one ring of `PLAY_RING_FRAMES` (4 lanes). As in the multitrack reader,
  each start, cue, seek or stop is a new epoch: the audio thread stops reading, the
  disk thread resets the ring, opens the clip (the queue resolves its id; a missing or
  unreadable file reports an error), primes 0.2 s and publishes `ready(epoch)`. The disk
  thread keeps the ring full; at the end of a clip it waits until 0.5 s is left, asks
  the queue what follows (`Queue::after`: the next clip not skipped, REPEAT wrapping,
  STOP after a clip, one file at a time for a folder) and pushes a `Boundary` with the
  ring frame where it starts (or where playback stops, with the clip to cue), so clips
  follow without a gap and late playlist edits count. Positions and lengths are in
  engine frames; a file at another rate is resampled (`usb/resample.rs`: 64-tap
  windowed sinc with interpolated phases, positions exact in integers) and flagged.
  Play, pause, stop and seeks fade in or out over 256 samples; an underrun plays
  silence and waits for the disk.
- **Queue** (`usb/queue.rs`, behind a mutex shared with the disk thread): a folder's
  audio files (WAV, FLAC, AIFF, MP3) or a playlist of entries with stable ids, SKIP and STOP flags and REPEAT;
  playlists are extended M3U files (`#LIVEDAW:` lines for the flags).
- **Facade and screen:** `UsbRecorder` adds the storage folder (default
  `Documents/Sidecar/USB`), the browser listing, FOLDER / RENAME / DELETE, file names
  `R_YYYYMMDD-HHMMSS.<ext>` in the REC PATH and the settings (app settings `usb.*`,
  including the RECORDER taps, USB HOST SPEED and the FORMAT `usb.recFormat` /
  `usb.recKbps`). The page draws figs. 78 / 79 itself (keys, seven-segment times,
  reels, meters; FORMAT and BIT RATE open WING lists) and is opened from the status bar's USB
  icon or by holding the monitoring VIEW key; the CC section's 2-TRACK TRANSP layer and
  the USB PLAY/REC custom-control functions drive the same facade.
- **Tests:** `livedaw-recorder/tests/usb.rs` (bit-exact 2/4-channel 16/24-bit
  recordings in WAV, FLAC and AIFF and MP3 recordings, each played back; pause and NEW
  FILE in every format, dropping the deck mid-recording, playlists with SKIP / STOP /
  REPEAT, seeks, rate conversion, missing files; a counting allocator checks that the audio-thread calls
  never allocate), `livedaw-engine/tests/usb.rs` (RECORDER taps and USB PLAYER sources
  end to end), `tests/UsbRecorderTests.cpp` (the facade; JUCE reads the files back).

## Idle channels

An input with no hardware source patched and no inserts takes a fast path: its
buffers stay zeroed, its chain is skipped and the bus, main and matrix sums skip it
too. Its DSP state is reset when it becomes active again, so it can't click. A big
console only costs CPU for the channels in use.

## Hardware channels
JUCE delivers only the *active* device channels, packed together. The engine maps
hardware channel numbers to active-buffer indices when the device starts. Strips
always refer to hardware channel numbers, so enabling or disabling channels in the
audio setup doesn't move your patching.

## Shows, scenes and snippets

`livedaw-session/src/console.rs` serialises strips **per section** (Name, Routing (CONN:
input patch, ALT inputs, outputs; with the console's INPUT SELECT switches),
Input, Gate, EQ, Dynamics, Inserts, Sends, Fader, DCA/Mute). Model parameters are saved
by id with the model's token, so a show doesn't depend on table order. Every captured
strip records which sections it holds, and `apply()` only touches the intersection of
*captured* and *requested* sections. Strips are referenced by a stable `StripRef`
(kind + id), so references survive removing channels and reloading the show. Loading
a console runs in two passes (structure first, then state), so sends to buses added by
the same load are kept.

`livedaw-session/src/show.rs` (show format version 4; 3 was the WING layout, read as a
WING; older ones go through `legacy.rs`, whose converter applies below version 3):

```
Show
 ├─ Console     profile ("wing" or "universal": `Engine::profile`), Config (the counts:
 │              `Engine::config`, restored first with `Engine::set_config`; the FX
 │              slots in use stay an app setting),
 │              full structure with each strip's <Chain>, DCAs, mute groups, FX slots
 │              (via the bridge)
 ├─ Layers      section widths, user banks, selected banks
 ├─ GlobalSafe  DCAs, mute groups, FX slots, sections, console settings
 ├─ PartialScope  the scope PARTIAL LOAD / UPDATE last used
 └─ Scene[]     State (all sections) + recall scope + fade time + notes
     ├─ Snippet[]   State (each strip with its own sections) + scope + "fire with scene"
     └─ Item        or, instead of a State: a file added to the show (a snippet, a clip's
                    path, an FX preset + slot, a channel preset + strip)
```

- `livedaw-session/src/scope.rs`: a `Scope` is sections + strips (or all) + DCA,
  mute group and FX slot masks + the console-wide settings. Scoped recall filters the
  captured `<State>` (strips outside the scope, items outside the masks or GLOBAL
  safe, console parts) and hands the rest to `console::apply`, so DCAs, mute groups and
  FX slots still apply with their section (FADER, GROUPS, INSERTS). PARTIAL UPDATE
  merges a scoped capture into the stored state (a strip's captured children replace
  the stored ones). Snippet REC captures the console once per section at REC and
  compares at STOP: the changed (strip, section) pairs, DCAs, mute groups and FX slots
  become the snippet (each strip element keeps its own `sections`), and the number of
  changed values is its parameter count. Plugins are left out of the comparison.
- `livedaw-session/src/presets.rs`: FX presets (`.lfx`, one `<Slot>` through the same
  per-slot capture / apply as shows) and channel presets (`.lchn`, one `<Strip>` with a
  scope, applied to another strip of the same family by rewriting its `ref`).
- `livedaw-session/src/library.rs`: scene files (`.lsnap`, a `<LiveDAWScene>` with one
  `<Scene>` and its snippets) and snippet files (`.lsnip`, a `<LiveDAWSnippet>` with
  one `<Snippet>`), written and read by the same functions as the show file's scene
  list. Importing inserts into the show and never touches the console.
  `item_from_file` makes a show item of a snippet, clip or preset file (ADD ITEM TO
  SHOW); `read_file` hands a scene or snippet to `Show::apply_scene` /
  `apply_snippet` for the STARTUP folder, which loads without joining the show.

- The console also keeps the console-level state of `livedaw-session/src/globals.rs`:
  SOLO MODE, the solo bus, MUTEGROUP/SIP OVERRIDE and SOURCE SOLO, talkback, the
  strips' talk tags and the sources (only those that differ from the defaults, with
  their mute groups; the USR sources' with them). The monitor paths (sources, PHONES,
  each path's processing as `<Dsp>`) are part of the monitor setup, which scenes
  recall with ROUTING, like `<Patch>` (`globals::capture_routing`): the output patch
  and what each user signal and user patch copies; a state without it (older) leaves
  them as they are, a show without it loads them OFF.
- Scene recall applies the state within the scene's scope and skips recall-safe strips.
  It then applies the scene's auto-fire snippets.
- Snippets ignore recall safes, which makes them the tool for deliberately changing a
  protected channel.
- Fades collect fade targets (strip and DCA faders, pan, width, bus / main / matrix
  send levels and bus / matrix send pans) instead of setting them, and
  `ld_show_tick` interpolates the atomics; everything else applies at the start. A
  fade target holds its strip (`Arc`), so removing a strip mid-fade is safe. Each
  target remembers the value it last wrote: a value that differs (by more than 0.01)
  was moved by the surface, the UI, MIDI or a remote, and leaves the fade, as a moved
  fader does on a console. A new recall finishes any fade still running, leaving
  the moved values alone.
- FX slots recall their built-in device and its parameters. A plugin's state is
  recalled only when the same plugin is already in that slot; recalls never
  instantiate or remove plugins, and a premium device is refused in slots 9-16.
- Scenes capture the sources with ROUTING (as `<Sources>`, the console-wide part
  show files keep; `globals::apply_scene_sources`): listed sources take their
  settings, the others go back to the factory's; scenes without the element leave
  the sources alone.
- **Source and output safes** (`livedaw-engine/src/iosafes.rs`, G5.6.3) are the
  engine's, like the strips' recall safe: bit sets by source table index and output
  port, saved with the console (`<IoSafes>`), cleared by `Engine::reset`, set from
  GLOBAL SAFE (`ld_engine_set_io_safe`) and the remote (`/$ctl/safes/source/*`,
  `output/*`). A recall that respects recall safes (scene LOAD, GO; not RESTORE,
  NO GLOB or snippets) skips safe sources, and `console::apply` snapshots every
  output patch (strips, monitor paths, FX SEND) first and afterwards puts back any
  patch that moved onto or off a safe output.
- Show files are XML. Saving writes a temporary file, verifies it, renames it over the
  show and keeps the previous version as `.bak`; loading falls back to the `.bak` if
  the show is damaged.
- `livedaw-session/src/legacy.rs` converts shows from earlier versions (v1 sessions
  and v2 shows) on load: inputs become channels, aux and group buses become buses, the
  master becomes Main 1, the gate / 4-band EQ / compressor become the GATE, WING EQ and
  COMP models, and each strip's first two plugins move to FX slots on its inserts
  (any more are dropped with a warning).

## Fader banks

`livedaw-session/src/layers.rs` (`LayerSet`, owned by the show; C++ view in
`src/engine/Layers.*`):

- Three sections like the WING's surface: left 12 faders, center 8, right 4. A width
  of 0 means Auto: the UI reports how many faders fit (`setFittedWidth`).
- Each section has the WING's seven layer keys, computed from the console whenever
  they're asked for so they can't go stale: left `1-12` `13-24` `25-36`
  `37-40 AUX IN` `BUS MASTER` `USER 1` `USER 2`; center `DCA` `MAIN MATRIX` `AUX IN`
  `BUS MASTER` `USER 1` `USER 2`; right `MAIN MATRIX` `DCA` `INPUTS` `AUX IN`
  `BUS MASTER` `USER 1` `USER 2`. A layer longer than its section stays one key; the
  surface scrolls it with the shift keys. Ids are stable, and ids of older shows
  (`bus-2`, `dca-2`, `all`, ...) resolve to the key that holds those faders now.
- A bank holds `FaderRef`s: a strip, a DCA, a send level (`send:ch:3>bus:0`) or an
  FX parameter (`fxp:2.5`). User banks are saved with the show; the first two are on
  the USER 1 / USER 2 keys, further ones get keys of their own under the shift keys. A
  reference to a removed strip is skipped.
- **Spill** (`SpillKind`): a computed layer (id `spill`) shown by a section until it
  ends: a DCA's members, the sources sending to a bus, the strips feeding a main
  (their own faders), the sends of the strips sending to a matrix, an FX device's
  continuous parameters, an automix group, a
  strip's sends. `spill_target` sends a spill from the
  right section to the center, the rest to the left. The layer set keeps each
  section's scroll offset, so ending a spill restores the layer and the offset; a
  layer key ends it without going back.
- **Console model** (`livedaw-session/src/model.rs`, `ConsoleModel`: FULL or COMPACT,
  an app setting the host passes in with `set_model`, kept by `reset` and show
  loads): on the WING COMPACT the left section is its 12 faders whatever the width
  setting, with the COMPACT's nine keys (the left keys plus `MAIN MATRIX` and `DCA`).
  `ModelIo` lists each model's surface and local I/O (C ABI `ld_console_model_info`).

## The UI

The window (`MainComponent`) is a shell around one *skin* (`Skin.h`): the WING surface
(`WingSurface`, the default), the ProMix 01 surface (`ProMixSurface`, while the console
is a ProMix 01), the X32 surface (`X32Surface`, while the console is an
X32) or the Universal Mixer (`UniversalSkin`, a preview while Phase 2 of
`docs/UNIVERSAL_MIXER.md` builds it), chosen by the app setting
`ui.interface` (SETUP > GENERAL > INTERFACE, `ctx.setInterface`) and switched live: the
shell destroys one skin and builds the other. The shell owns what both share: the
`UiContext` and its services, the selection and the solo system (`SoloWatcher`), the
plugin windows, the plugin scanner and overview, the recorder session and the
multitrack editor (which covers the skin: `Skin::setCovered`), the MIDI and web
remotes, the show files, full screen and the start-up notice. It tells the skin what
changed (`refreshAll`, `refreshLayers`, `selectionChanged`, `sendsOnFaderChanged`,
`showChanged`, `customControlsChanged`), opens pop-ups over `Skin::popupHost` and offers
it the keys it doesn't use (`skinKeyPressed`). A skin sets the context functions that
reach its own views (the WING surface: `showScreen`, `revealFader`, screen only, the
surface lock...) and resets them to no-ops when it goes. A console that isn't a WING
(`MainComponent::isWingConsole`: other aux, main, matrix, DCA or mute group counts)
shows the Universal Mixer; choosing the WING surface then offers `Engine::configure`
to a WING.

The Universal Mixer's views live in `src/ui/universal/`. `Theme.h` holds its design
tokens (colours by role, sizes with a 44 px smallest touch target, a type scale) and
draws nothing itself: views take every colour and size from a `Theme` (dark first;
`contrastRatio` checks a theme reads). `Widgets.h` has its controls, each bound to an
engine value and refreshed by its view's timer (`refresh()` repaints only what moved):
`FaderControl` (the console's fader law, `ui::fader`), `MeterControl` (on the fader's scale,
reading `MeterBank`, the window's single reader of the engine's peaks), `PanControl`
and `ToggleKey`. A drag moves a control by how far it travels, a double tap resets
it, and a control's drag doesn't scroll the view it sits in
(`setViewportIgnoreDragFlag`; touch drags elsewhere do: `ScrollOnDragMode::nonHover`).
`MixerView.h`: `StripColumn` (one strip of any kind: colour, label and name, pan,
MUTE through `MixerEngine::pressMute`, SOLO, fader and meter) and `MixerView` (a
column per strip in a `Viewport`, kinds apart, filter keys; it rebuilds when the
engine's structure version changes and refreshes its columns 30 times a second).
`UniversalSkin` puts a top bar over the MIXER view, with the inspector of the
selected strip beside it (`Inspector.h`, opened by `selectionChanged`). The audio interface's patch (`engine/InterfacePatch`) sits between the device and the
console's ports: `MixerEngine::processDeviceBlock` (the device callback) points each
console input port (3 x 48) at the interface input patched to it, runs the engine on
the ports, and copies each interface output's port; straight through it calls
`processBlock` with the device's channels as before, and its buffers are allocated when
the device starts. `ui/InterfacePage` (ROUTING's page named by the driver, on both
skins) edits it; it is kept in the app settings per driver and device
(`loadInterfacePatch` on `MixerEngine::onDeviceChanged`), not in the show. The MIXER
view's `ChannelPanel` shows the selected strip whole (its own blocks' curves from
`ld_strip_response`, the transfer curves from `models::dynStaticCurve`, a compact
`SendsPanel`). The curves take handles: `ResponseView::Handle` (an atomic frequency,
gain and Q with their ranges; `eqHandles` finds a model's bands by its `<band>f / g / q`
parameters, so any console's EQ models get them) and `TransferView` (the `thr` and
`ratio` / `range` parameters of a dynamics model). A `ChoiceBar` with `paintItem` opens
a `PictureGrid` (in a `CallOutBox`) instead of a menu: MODEL and DEVICE draw the WING's
front panels (`Faceplate::paintThumbnail`). What a
skin shows of a chain is shared (`ui/ChainSummary.h`: `stepName`, `stepOn`, `isShown`,
`isExtra`, `blockDetail`, `countExtras`), so every console's surface shows the same
chain: the WING surface's HOME > CHAIN (Sidecar's, with the Universal Mixer's extra
blocks and user taps in gold) and the Universal Mixer's inspector. The
inspector's CHAIN page is a `ChainList` (the strip's chain from `Strip::getChain`
without its RTA points and the WING's own taps; ADD, REMOVE and drag to reorder
through `insertBlock` / `moveBlock` / `removeBlock` / `insertTap` / `moveTap` /
`removeTap`) over a `BlockEditor` for the selected row: `BlockTarget::of` turns a step
into what to edit (the strip's own blocks through `StripParams`, an extra block's
parameters by its kind) with its model setter (`Strip::setModel` /
`setBlockModel`), its curve (`ld_strip_response` / `getBlockResponse`) and its gain
reduction. `ValueControls.h` has the editor's controls: `ValueBar` (linear, log
frequency, fader-law level or a model parameter's own scale and text),
`ChoiceBar`, `ResponseView` and `ParamPanel` (a model's parameters from the model
tables, rebuilt when the model changes). The SENDS page (`SendsPanel`) has a row per
destination the strip feeds (buses from channels, aux and other buses; mains from
those; matrices from all but matrices) with ON, level and the source (the send's
modes, then the strip's user taps, as `tap`). The inspector re-resolves the selected
strip when the engine's structure version changes before it reads anything, and a
block's editor lets go of the block before the list removes it. The delay units (M,
FT, MS, SMP) are shared with the WING screens (`ui/DelayUnits.h`).

Keys under the top bar show one view at a time (`UniversalSkin::showView`; a hidden
view's timer does nothing). ROUTING (`RoutingView.h`) is a `PatchGrid` (a crosspoint
matrix over a `Model` of rows, columns, states and a toggle, its labels kept in view
as it scrolls): INPUTS has the channels and aux against one of the WING's source
groups (`ui::routing`: `tileCount`, `sourceAt`, `sourceLabel`), a point being the
strip's `inputLeft` (a stereo source or a strip signal takes the pair, as ROUTING >
CHANNELS patches); OUTPUTS has the output ports (`outputPorts`: LOCAL OUT, AES50 B / C
when the interface has them) against every bus, main and matrix side and the
monitor paths, a point setting that side's output after `MixerEngine::clearOutput`
(one signal per port). FX RACK (`FxRackView.h`) tiles the FX slots in use
(`FxSlots::describe`, `getNumUsers`, `getReadouts`) over the selected slot's DEVICE
(`FxSlots::setModel`, `isAllowed`), PLUGIN (`showFxSlotMenu`, shared with the WING
screens) and its controls: the WING's front panel (`ui::Faceplate`) or a
`ParamPanel` on the FX table. MONITORING (`MonitorView.h`) binds the speakers'
(`monitorLevelDb`, `monitorDim`...) and phones' (`MixerEngine::phones`) paths, the
solo bus (`setSoloBus`), solo mode, PFL / AFL (`setSoloAfl`) and CLEAR SOLO (every
strip and every DCA in use).

SCENES (`ScenesView.h`) runs and edits the show's scenes through `Show` (`recallScene`,
`recallNext` / `recallPrevious`, `addScene`, `storeScene`, `moveScene`, `removeScene`,
`setSceneName`; recalls are logged with `logRecall`). LIBRARY (`LibraryView.h`) lists
`ShowPanel::libraryFolder()`'s files (`Show::readLibraryFile`, `readPreset`) and runs
them through `Show` (`applyLibraryFile`, `loadChannelPreset`, `loadFxPreset`,
`addItem`, `exportScene`). RECORDER (`RecorderView.h`)
embeds the WING display's `RecorderPage` (on `UiContext::recording`) and
`UsbRecorderPage`, with `showEditor` for the multitrack editor. SETUP (`SetupView.h`):
the configuration editor applies its counts with `MixerEngine::setNumStrips`
(`Engine::set_num_strips`, C ABI 29: aux, buses, mains and matrices without a reset,
counts beyond the WING's making the console's profile the Universal,
new strips at the end with factory settings and every strip's factory sends to new
mains and matrices, a main or matrix added again starting clean; strips go from the
end but never one that something feeds, nor those before it), `setNumChannels`,
`setNumDcas`, `setNumMuteGroups` and `FxSlots::setNumSlots`, then
`UiContext::structureChanged`; AUDIO is JUCE's `AudioDeviceSelectorComponent`. A strip
column's `StripOverview` draws the strip's trim and output levels (`MeterBank`), its
GATE and DYNAMICS gain reduction (`StripMeters`) and its EQ curve (`ld_strip_response`,
taken again only when the EQ's model or values change); the MIXER view's FADERS key
(`uiprefs::universalFaders`) hides the faders and gives the overview the column.

The user guide's pictures of the Universal Mixer are rendered, not captured:
`tests/ScreenshotTests.cpp` (the test category "Screenshots", not run with the
others) sets up a demo console and snapshots each view to `LIVEDAW_SCREENSHOTS`
(`docs/images/universal-*.png`).

Device tags: the Universal Mixer will hold several emulations, so a part that one
console's emulation defines shows its name (`devices::wing`, drawn by
`drawDeviceTag`): `ChainList::Row::device` and `BlockTarget::device` (the strip's own
blocks are its WING template's; extra blocks are the core's, untagged),
`ChoiceBar::device` (the WING's model tables, lists and port groups), the FX tiles of
built-in devices and the MIXER view's fader law.

The ProMix 01 surface (`ProMixSurface.*`, Phase 5 step 7) lays the ProMix's panel out
the same way: 19 `promix::Fader`s (128 steps on the console's law, each moving a ProMix
parameter through `ProMix::set`, so a pair or a group follows as on the console; in a
SEND function they move the send levels), SEL and ON keys, the function keys, the scene
memory and the `promix::Display` LCD: each function a page of fields bound to ProMix
parameters (values and labels from `ld_promix_param_text` / `_label`, a choice waiting
for ENTER from `ld_promix_value_text`, the libraries' names from
`ld_promix_program_name`), moved by the cursor keys, the wheel and touch. `ProMixSurface`
is shown while the console is a ProMix 01 (`InterfaceKind::ProMix`, the setting
`promix`); choosing it on another console makes the console a fresh ProMix 01 (asking first).

The X32 surface (`X32Surface.*`) lays an X32's top panel out in the same style: its
fader banks and layers (`x32::FaderStrip`), the channel strip section
(`X32ChannelSection.*`) and the display (`X32Display.*`: status bar, screen keys,
tabs, six push-encoders mapped per tab as an X32's are, a screen that takes touch).
Its knobs are `DisplayKnob`s bound through the console's models. The FX rack runs the
console's own devices (`Engine::fx_models`, the profile's `ModelTables::fx`): an X32's
are `livedaw_dsp::x32::FX_MODELS` (generated by `tools/x32/gen_fx_models.py`), their
algorithms in `livedaw_dsp::x32::fx`. `X32Surface::Model`
(the app setting `ui.x32Model`) is the X32 or the X32 COMPACT: 16 or 8 input faders
and their layers. Choosing the X32 interface on another console makes it a fresh X32
(`MainComponent::setInterface`, `MixerEngine::configureProfile`).

`src/ui/` draws the WING surface (`WingSurface`): three fader sections (`FaderSection.*`,
`FaderStrip.*`) with VIEW, the layer and shift keys, colour bars and scribble strips,
SELECT / SOLO / MUTE, LED meters and scaled faders; the custom controls section
between the center and right sections (mute groups, show control); and the top row
laid out as on the console: the WING panel with USB AUDIO/DATA and MONITORING/TALKBACK
(left), the main display with the screen keys, the channel strip section with its LED
panel and screen (`SurfaceSections.*`), and the 4-Channel section
(`FourChannelSection.*`, the right fader section's four strips) at the right. Windows
too narrow for that keep the channel strip at the left and the monitoring panel over
the 4-Channel section (or the custom controls' lower part) at the right. The minimum
window, 1344 x 680, keeps every section with the default layers (12 + 8 + 4 faders,
strips 40 px wide); only wider fader sections can push the custom controls' upper part
and the 4-Channel section out. As a WING COMPACT (`ConsoleLook::model`) the main
component lays out the display, the monitoring panel, the left fader section and the
COMPACT's key section with fader 13 (`CompactSection.*`) from `layout::compact`
(`SurfaceLayout.h`, header-only, checked by the tests at 1366 x 768). SETUP
shows CUSTOM CONTROLS (`CustomControlsPage.*`, also the assignments' model and what
each function does) and MONITORS (`MonitorsPage.*`) in place of its tabs. The
preferences the surface, the status bar and the pages share are `uiprefs::` keys in
`UiContext.h`. Surface keys
(`SurfaceKey` in `WingWidgets.h`) know press, hold (500 ms or right-click) and
blinking LEDs.

- **Look.** `ConsoleLookAndFeel` (`LookAndFeel.*`) holds the WING palette (black
  screen, grey panels with header bars, amber channel tab, yellow ON keys, lime knob
  rings, cyan selections) and uses Barlow Condensed (SIL OFL, `resources/fonts/`,
  embedded with `juce_add_binary_data`). The surface's hardware colours come from a
  `SurfacePalette`, one per finish, read through `surfaceColours()`: the silver WING
  (a light grey surface with mid grey decks (`drawDeck`), light grey key caps, black
  fader caps) or the black WING BK (a black surface with printed frames for decks,
  lighter grey layer key columns, key caps backlit lavender in black bezels (grey for a
  key with nothing to do), silver fader caps). The layout, print, key face and the periwinkle scribble LCDs are the same in
  both (an LCD is one colour on every strip; only the light bar above it shows the
  strip's colour), and the touchscreen's colours never change. SELECT, SOLO, MUTE and
  SOF FLIP are backlit keys (`SurfaceKey::backlit`): a dark face in a rim that carries
  the light, rim and print pale lavender unlit (washed out to light grey on the silver
  finish, as daylight does) and in the key's colour lit (`Colours::keySelect`,
  `keySolo`, `keyMute`; SOF FLIP light orange, `keyLayer`, as the lit layer keys) while the
  face stays dark. The meter block's GATE LED lights
  red while the gate is closed, the DYN LED orange while the dynamics work.
- **Console look and model.** `ConsoleLook` (`ConsoleLook.h`) is how the console
  looks, kept in the app settings, not the show: today the surface FINISH (SILVER /
  BLACK, SETUP > SIDECAR), which `MainComponent` applies at start-up and
  SETUP applies at once (`setSurfaceFinish`, then a repaint of the window). Planned
  beside it: a console MODEL, WING (full-size), WING COMPACT or WING RACK. The models
  differ in surface layout and features (the compact's smaller fader sections and
  surface, the rack's lack of a fader surface beyond the screen), so the model will
  choose which sections the surface view builds and which features apply, while the
  finish stays a palette. Only the full-size WING is modelled so far; FINISH applies
  to it, and the finishes of the compact and rack models are still to be decided.
- **Scribble strips** (`drawScribble`, `ScribbleInfo` in `FaderStrip.*`) follow the
  3.x firmware: a negative LCD (light ink on the finish's backlight) with a top row under a rule (an
  input's number and its source on an inverted tag, `5 | IN5`, `IN7/8`, the ALT
  source while active, `MONO` / `ST` with SHOW SOURCE ON SCRIBBLE off; other strips
  the kind on the tag and the number at the right, `BUS | 1`), the WING icon centred
  (none when unset), the name centred (empty for a default name). A value in large type
  with a caption replaces the icon (SHOW FADER VALUE ON SCRIBBLE, FX SPILL, the
  4-Channel section's knob with the key state as a footer); Sends on Fader puts an
  outlined send tag (`> BUS 1`, `< BUS1`) at the right. SCRIBBLE dims the backlight,
  SCR CONT the ink; the colour bar is off without a source (1.10). The fader strips,
  the custom controls' LCDs, the 4-Channel section and the DAW strips share it, with
  `drawScribbleFrame` for the rim and the rules between strips. Sizes follow the LCD,
  so it stays crisp in F11 full screen and readable at the minimum window.
- `Icons.*` draws the screen icons as vectors; `WingWidgets.h` has the screen keys, ON chips and segmented keys.
- **Main display** (`MainDisplay.*`): the screen keys, the 16:10 screen and the column
  right of it (CLR SOLO, main meter, fine-adjust knob, blank key); the status bar
  (channel tab in the strip's colour, status tiles, the page's `getStatusKeys()`,
  clock), the page, and the parameter bar with six controls that follow the page
  (`DisplayPage::getKnobs`, styled by `getKnobStyles`), plus CHANNEL SELECT.
- **Screen only** (`MainComponent::setScreenMaximized`, `UiContext::setScreenMaximized`;
  F10, the display's maximize key, a double-click on the status bar): the other
  sections are hidden but stay alive and laid out; the display takes the window
  (`MainDisplay::setMaximized` shrinks its frame around the largest 16:10 screen and
  centres it on black). Windows taller than 1100 px lay it out at 1100 px and scale it
  up with a component transform, so the screens keep their proportions. F11 is full
  screen (kiosk mode). Settings `ui.screenMaximized`, `ui.fullScreen`.
- **Start-up notice** (`StartupNotice.*`, `popups::notice`): what the project is and
  how it differs from a WING, shown at start (after safe-mode recovery) unless turned
  off for the running version (`ui.noticeDismissedFor`); SETUP > GENERAL > ABOUT and
  the LOG tab's ABOUT show it again. Keep its list in step with *Known limitations*.
- **Screens:** HOME (`HomePage.*`: the toolbar, OVERVIEW, ICON/COLOR, NAME, TAGS and
  the INIT / COPY / SETTINGS / FEED overlays; `HomeScreens.*`: INPUT, FILTER SETUP,
  GATE / COMP, EQ, INS 1 / INS 2, MAIN SENDS, BUS / MATRIX SENDS and the overlays;
  `HomeWidgets.h`: their shared widgets),
  EFFECTS, METERS, ROUTING, SETUP, LIBRARY (`ShowPanel.*`: the scene / snippet list and the INT / USB file list;
  `ScopeWindow.*`: the SCOPE and GLOBAL window) and UTILITY, and the VIEW screens
  (`ViewPages.*`: OVERVIEW, FADERS, SENDS, CONFIG, MUTE GROUPS, for the section in
  `UiContext::viewSection`). `ScreenWidgets.h` holds the darker widgets of the SETUP,
  LIBRARY and VIEW screens (tab row, choice keys, ON key, dropdown fields, settings
  panels, overlays) and the console preferences kept in the app settings
  (`prefs::`, e.g. CONFIRM LIBRARY LOAD, TOUCH FADER RES, the meter taps).
- **Faceplates** (`Faceplate.*`): every FX device and dynamics/EQ model is drawn as the
  unit it recreates. Drawn designs (`FaceplateDesign.h`, `FaceplateDraw.cpp`,
  `FaceplateDesigns.cpp`) lay a unit out in the screen's faceplate frame (1156 x 479
  px: scratched backdrop, inset plate), measured off the console's screen: knob looks,
  scales, toggles, keys with LEDs, VU / LED meters showing the gain reduction, 7-segment
  and dot-matrix displays, an EQ response graph, and tabbed pages for units whose keys
  page their controls; bitmaps are rendered at the shown pixel scale. Models without a
  design get a generic panel styled per model token (panel colour, knob style, meter). EFFECTS opens a
  slot's faceplate in its editor; the GATE, EQ and DYNAMICS screens show the model's.
  The device menu groups the table like the console (PREMIUM, STANDARD, CHANNEL
  STRIPS, PLUGIN).
- **Dynamics graphs** (`DynamicsGraph.*`): the WING's own gate, ducker, compressor and
  expander show the transfer graph and the ENVELOPE panel instead of a faceplate. The
  curve is the DSP's static curve (`ld_dyn_static_curve`, the same configuration the
  audio thread runs); the level dot, GR meter and output ticks read the slot's meters
  (`StripMeters` gate/dyn key level, reduction and output peak). The model list is the
  3.1 tile grid (`ModelSelector::chooseDynamics`).
- Views poll the shared atomics on timers (4-25 Hz); meters read `MeterBank`, the one
  reader of the engine's "peak since last read" meters (input, post-trim, pre-fader
  and output, the monitor paths, the ROUTING sources). It moves every meter on at
  40 Hz with the time that passed, through `MeterBallistics.h` (the full peak at once,
  60 dB/s fall; a 1 s peak hold only the METERS screen draws), so all views of a
  signal read the same; the views never smooth on their own. Every PRE meter setting
  reads the post-trim point (`prefs::tapPoint`), POST the output. The WING remote's
  meter stream is the second reader: the engine keeps a copy of the strips' input,
  post-trim (PRE) and output peaks and of the
  monitor paths (`RemotePeaks`, `Engine::monitor_remote_peaks`, outside the C ABI).
- **Plugin overview** (`PluginOverviewWindow.*`, owned by `MainComponent`): a
  top-level `DocumentWindow` of its own (so it can sit on another screen) that polls
  `FxSlots` at 15 Hz and repaints only when what it shows changes (state, chain,
  users, meters to the dB, pictures). Its pictures come from `PluginPictures`
  (`ctx.pluginPictures`): each `PluginChainWindow` grabs the editors it shows
  (`PluginChainView::forEachShownEditor`) after opening and every 3 s; on Windows
  `PluginPictures::grab` has the window draw itself into a bitmap (`PrintWindow`,
  `PW_RENDERFULLCONTENT`), so native plugin views (child HWNDs, GPU-drawn ones too)
  are in it whether the window is covered or not; elsewhere a component snapshot.
  Pictures are keyed by plugin instance and checked by name (an address can be
  reused); `pluginRemoved` forgets them and prunes those no slot holds. The overview
  draws what it read at its last poll, so a plugin it shows may be gone by the time it
  paints: `PluginPictures::find` takes the name read with the pointer and never
  touches the plugin.
  `ctx.capturePluginPictures` (CAPTURE ALL) opens each slot's window in turn
  (`MainComponent::captureNextPluginPicture`, 1.2 s each) and closes those it opened.

### Multitrack projects, the editor and the recorder screen

- **Project model** (`src/daw/`, no UI, unit tested in `tests/DawTests.cpp`).
  `daw::Project` holds a project in a `juce::ValueTree` (tracks of clips, markers,
  loop range, tempo / time signature for the grid, sample rate) and every edit goes
  through its `UndoManager` (`beginEdit()` starts an action; arming and track heights
  aren't undoable). A project is a folder `<name>/<name>.ldproj` (XML, written
  atomically with a `.bak`) plus `Audio/` (takes, imports), `Peaks/` (cached
  waveforms) and `Export/`; clip paths inside the folder are relative.
  `clipmath` does the edit arithmetic (split, trims, moves, range clearing,
  crossfades, fade curves), `TimeGrid` the snapping and time formats,
  `AudioFiles` the import (any JUCE format incl. FLAC and MP3, resampled with a
  windowed sinc to the project's rate, 32-bit float WAV) and the track export (any
  `AudioFileFormat`: WAV, AIFF, FLAC, MP3, through `AudioFileWriter`). The session's
  record format (`daw.recordFormat`, 32-bit float WAV by default; the RECORDER
  header's format key and the editor's FILE menu) names the takes' extension.
- **`daw::Session`** ties the project to the engine's `Recorder`: it rebuilds the
  playlist whenever the project changes (throttled during drags; muted, solo-excluded
  tracks muted, muted clips and missing files left out), follows the loop, records the
  armed tracks into `Audio/`, collects the takes into clips (one undoable "Record"
  action, replacing what they cover) and saves the project, polls record levels and
  the peaks of the takes in progress for the views, runs imports and exports on a
  worker thread, autosaves to `<name>.ldproj.autosave` every 30 s (offered when the
  project is opened next) and remembers recent projects. `MainComponent` owns it and
  reopens the last project at start-up; `UiContext::recording` hands it to the views.
- **Editor** (`src/ui/daw/`): `DawEditor` replaces the console view (Ctrl+E, EDIT,
  holding the surface's DAW key; Esc / CONSOLE return). `DawEditorState` holds the view
  (zoom, scroll, snap), the selection and a copy of the tracks and clips refreshed
  once per message-loop turn after project changes, plus the edit operations.
  `DawTrackList` / `DawTrackHeader` draw the headers (hit areas, no child buttons),
  `DawRuler` the ruler, loop and markers, `DawLanes` the clips (waveforms from
  `juce::AudioThumbnail` with a cache that keeps finished thumbnails in `Peaks/`;
  takes in progress from `Recorder::getRecordingPeaks`). The lanes and ruler are
  buffered to images, so the playhead (its own component, moved on a
  `VBlankAttachment`) only blits; a growing take repaints only its new pixels.
- **Recorder screen** (`RecorderPage`, `Screen::Recorder`): the WING-LIVE layout
  (PLAYER, SESSIONS, MARKERS, the tracks to arm, RECORD ALL CHANNELS and VIRTUAL
  SOUNDCHECK), opened from the status bar's LIVE card tile or MULTI TRANSP's VIEW.
  VIRTUAL SOUNDCHECK sets each channel's ALT input to the playback channel of the
  track recording it (`Session::virtualSoundcheckRoutes`), puts those channels in
  GLOBAL INPUT SELECT ENABLE and switches them to ALT (OFF restores them). AUTO INPUT
  SELECT (`MainComponent`, on the session's transport changes) switches the GLOBAL
  channels routed to or from the recorder. ROUTING (MAIN / ALT keys, PLAY source
  groups), HOME > INPUT (ALT tile, MAIN / ALT, INDIVIDUAL / GLOBAL) and SETUP > AUDIO
  (the INPUT SELECT window, GLOBAL INPUT SELECT OVERRIDE) edit the ALT inputs.

## Stability mechanisms

- The engine checks every strip's output: NaN/Inf is silenced, the strip's DSP reset
  and `dspFaults` incremented, before it can reach a bus.
- FX slots: errors and non-finite output restore the dry signal and bypass the slot
  until the fault is cleared (EFFECTS, UTILITY).
- Output protection clips every hardware output at the ceiling and zeroes any
  non-finite block (`outputClipEvents` counts the blocks it engaged).
- `OutOfProcessScanner` / `PluginScannerWorker` scan plugins in a child copy of the app
  (`ChildProcessCoordinator`). If the child dies, that plugin is marked failed and a new
  scanner is started.
- `PluginHost::createInstance` writes a "plugin being loaded" marker. On the next start,
  `checkForCrashDuringPluginLoad()` blacklists the plugin if the marker is still there.
- The plugin sandbox (below, optional) moves a plugin's crashes and hangs out of the
  process.
- `DeviceWatchdog` (Main.cpp) watches the device manager and the engine's
  last-callback timestamp. It reopens the device with a back-off.
- A `running.lock` file marks an unclean exit. The next start loads the autosave
  without plugins (safe mode) and autosaves to a separate file until the user reloads
  the plugins.

## Plugin sandbox

Experimental, off by default (SETUP > SIDECAR > PLUGINS > RUN PLUGINS IN SANDBOX, setting
`plugins.sandbox`). With it on, `PluginHost::createInstance` returns a
`SandboxedPlugin` (`src/engine/SandboxedPlugin.*`): an `AudioPluginInstance` whose
plugin runs in a helper process, `SidecarPluginHost` (`src/sandbox/HostProcess.cpp`, a
separate CMake target copied next to the app's executable, or into
`Sidecar.app/Contents/Helpers` on macOS; the packaging scripts ship it). One helper per
plugin. Everything else (`FxSlots`, `Show`'s plugin bridge, the editor window, the
generic controls) sees an ordinary plugin; with the option off nothing changes, and the
setting only affects plugins loaded afterwards.

- **Control** goes through a named pipe (`sandbox::PingingConnection`, a JUCE
  `InterprocessConnection` that pings every second from its own thread; 10 s of
  silence counts as a lost connection, and the helper then exits). Requests: load,
  prepare, get / set state, parameter text, program, open / close editor, quit.
  Sidecar starts the helper with `juce::ChildProcess`, so it can kill it.
- **Audio** goes through a shared memory block (`sandbox::SharedBlock`: POSIX
  `shm_open` or a Windows file mapping, pages touched on creation) and a named
  semaphore. On the audio thread `processBlock` first collects the output of the
  previous block: it spins (yielding) until the helper's `doneSeq` matches, at most
  until (1 + `waitFraction`) block durations after that block was handed over (0.5 by
  default). Then it copies the new input in, bumps `requestSeq` (release) and posts the
  semaphore (never blocks). Output plays from a small FIFO one block late, so the
  latency is exactly one prepared block whatever the callback sizes; it is reported
  with `setLatencySamples` (plus the plugin's own latency, which the supervisor
  follows), so `FxSlots`' latency listener passes it to the plugin delay compensation
  (`pdc.rs`) and the FX MIX dry delay like any plugin's latency. After an idle gap (the slot bypassed or unassigned) the FIFO restarts from
  silence. No locks or allocations; the helper's processing thread is a realtime
  thread blocked on the semaphore.
- **Faults:** a missed deadline or a lost helper makes the block fail; `FxSlots`
  returns an error from the slot callback, so the engine restores the dry signal and
  auto-bypasses the slot (the existing policy). A message-thread timer
  (`SandboxedPlugin::supervise`, 20 Hz) then restarts a dead helper; for a timed-out
  block it resumes if the helper catches up, or kills and restarts it after
  `hangTimeoutMs` (2 s); each event goes to the event log. A restart reloads the plugin
  and restores the last known state (cached from every get / set state and refreshed
  every 10 s). After `maxRestarts` (3) in a minute the plugin stays off. The slot stays
  bypassed until the fault is cleared, as for any plugin fault.
- **Handshake with the message thread:** the audio thread raises `inProcess`, then
  checks `status`; the message thread moves `status` away from running and waits for
  `inProcess` to drop (both sequentially consistent) before it touches the pipeline
  (prepare, restart). The audio thread only moves `status` from running to faulted
  (compare-exchange).
- **Parameters** are mirrored through shared memory, lock-free both ways: Sidecar
  writes `toHelper[i]` (value, then a serial; any thread), which the helper applies at
  the start of the next block (or from a 15 Hz timer while no audio flows); the helper
  publishes values the plugin changed (its editor, a state restore) in `fromHelper[]`,
  which the supervisor mirrors into the proxy's parameters (a value set in Sidecar
  within the last 300 ms wins). Parameter text is a synchronous request with a short
  timeout. Up to 4096 parameters; the list is fixed at load.
- **Editor:** `createEditor()` returns Sidecar's own editor: the sandbox state, a SHOW
  PLUGIN WINDOW key and a `GenericAudioProcessorEditor` of the proxy. The plugin's own
  editor opens in a top-level window of the helper (`AllowSetForegroundWindow` on
  Windows; an `LSUIElement` helper app on macOS). Without a display the helper says so
  and the generic controls remain.
- **Tests** (`tests/SandboxTests.cpp`) run the real helper with its test plugins
  (`src/sandbox/TestPlugins.*`, offered only with `SIDECAR_SANDBOX_TEST_PLUGINS=1`):
  output identical to the in-process plugin one block later with varying block sizes,
  parameters and state through the sandbox, and plugins that crash or hang when a
  parameter is automated (slot faulted, dry signal, the rest of the engine running,
  helper restarted with its state, processing again once the fault is cleared).

## WING remote and WING files

`rust/crates/livedaw-wing` makes Sidecar look like a WING to remote software. It is
clean-room: built from Patrick-Gilles Maillot's *WING Remote Protocols* document,
libwing (Apache-2.0; its `propmap.jsonl` is the source of the tree) and the Bitfocus
Companion module. No Behringer firmware or WING Edit code is used. It has no
dependencies beyond the other Sidecar crates.

- **Tree** (`schema.rs`). `tools/wing/gen_tree.py` compiles libwing's parameter map
  (WING firmware 3.1) into `data/wing_tree.bin`, embedded in the binary: rows (node
  id, name, parent, definition), shared definitions and enums, and the processing
  model families. A model's parameters are addressed by position in their slot
  (`Node::Param { slot, index }`), as on the console, where the ids depend on the slot
  and position and the active model decides names and types. Paths, ids, children
  and definitions are resolved against the live models.
- **Mapping** (`map.rs`). `bind()` gives every row a `Binding` (a strip field, a DCA
  or mute group field, an FX slot, a console control, an output patch...) and
  `Console` gets and sets values in WING units (dB, Hz, enums by name, fader law with
  -144 for -oo), converting to the engine's parameters, model tables and port
  numbers. Ports: AES50 A/B/C 1-48 are hardware ports 1-144 (LCL is A), the
  WING-LIVE card (CRD) is the recorder's playback channels and PLAY the USB player.
  SETUP options the app keeps in its settings file are `Binding::Host` (`host.rs`:
  the node, the settings key, Sidecar's default, the value encoding); the app
  publishes and stores them (`WingRemote::setHostSettings`). Nodes without a Sidecar
  equivalent are `Binding::Stored`: they answer the factory-initialized WING's
  value (`data/wing_factory.tsv`, written from a console dump by
  `examples/wing_factory.rs`) and live in a **shadow store** (`WingState`) so
  clients and snapshots read back what they wrote; they do nothing.
  `map::coverage()` counts what maps (79,325 of 79,326 leaves, the processing models' and the custom control modes' parameters counted; 73,764 engine- or show-backed).
  `tests/data/wing_desc.tsv` holds the same console's descriptions, which a unit
  test compares with every parameter's.
  The console level maps too: TAP WIDTH / TAP EQ (`/ch/N/tapwid`, `peq`), `/cfg/solo`
  (mode, the solo bus, mute, SOURCE SOLO), `/$ctl/cfg/muteovr`, `/cfg/talk`, both
  monitor paths (`/cfg/mon/1` PHONES, `/2` SPEAKERS), the RTA settings and the
  sources of the A/B/C and CRD groups (`/io/in/G/N`: name, colour, icon, gain, mute,
  polarity, +48 V, mode, `#M` tags); the MONITOR outputs are MON 1/2 (PHONES L/R)
  and 3/4 (SPEAKERS L/R). The strips' `$solo` / `$solobd` nodes drive LISTEN
  (`AnalysisControls::listen_*`, one strip and block at a time, as the LISTEN key),
  `in/set/$g` / `$vph` the source the strip is patched to, and the inserts' `$stat`
  and the FX slots' `$a_chn` / `$a_pos` are computed from the inserts. A strip's
  `$muteovr` is `StripConsole::mute_override` (the console pass drops it once the
  cause it overrode changes), matrix sends' `plink` is `MatrixSendParams::pan_link`
  / `pan_reversed`, a DCA's `icon` / `led` are `DcaParams::icon` / `led`.
- **Scene control** (`/$ctl/lib`). The show lives on the message thread, so
  `WingState::library` holds what the host publishes (show name, number of scenes,
  current scene, its name and tag) and `$action` queues `LibAction`s (GO, GO NEXT,
  GO PREV, GO TAG; PREV / NEXT only move `$actionidx`). `WingRemote::attachShow`
  (from `MainComponent`) polls them at 10 Hz through `ld_wing_take_library_action`,
  recalls through `Show` like MIDI does and republishes with `ld_wing_set_library`.
  Without an attached show `$action` is refused.
- **USB recorder and safes** (`/play`, `/rec`, `/$ctl/safes`). The transport runs on
  the engine's `UsbDeck` directly (PLAY, PAUSE, STOP, NEXT, PREV, seek, REPEAT, a
  paused recording's REC / PAUSE, STOP; state, position, the clip's format). File
  names belong to the host's `UsbRecorder` (USB folder, REC PATH, format), so REC
  from STOP, NEW FILE and PLAYFILE queue `UsbAction`s, and REC PATH, channels and
  resolution are `WingState::usb_settings`, which the host publishes
  (`ld_wing_set_usb`) and takes back when a client changed them
  (`ld_wing_take_usb_settings`, a dirty flag so a publish never undoes a change not
  yet taken). The strips' recall safes (`ch`, `aux`, `bus`, `main`, `mtx`) are
  `StripParams::recall_safe`; the show's GLOBAL safes for DCAs, mute groups and FX
  go the same way as the USB settings (`ld_wing_set_safes`, `ld_wing_take_safes`).
  `WingRemote::pump` does all of it on the 10 Hz timer. Safes lists are written
  "1,3,5-8"; lists and 0/1 flag strings are read (the console's own format is not
  documented).
- **Surface control** (`surface.rs`: `/$ctl/layer/L|C|R`, `/$ctl/user`). The layers
  and custom controls are the show's (`LayerSet`, `CustomControls`), so the same
  pattern: the host's timer calls `ld_wing_sync_surface` (through
  `Show::syncWingSurface`), which applies the `SurfaceEdit`s clients queued and
  publishes a `Surface` (the show in WING terms: each section's `sel`, `spidx`,
  scroll position, layer keys with their faders as TYPE / FDR INDEX / DEST INDEX,
  the spill; each control's functions as `mode` items, name, colour; the CC layer)
  under one lock, so no edit lands in between. A client's set updates the published
  surface at once (reads return it) and queues the edit; the host reports what
  changed (`WingRemote::setSurfaceCallbacks`: `MainComponent` reloads the custom
  controls and refreshes the fader sections). Until a show is attached the nodes are
  shadow. The console model and the black finish are in `WingState` too
  (`set_console_model`, `set_black_finish`): they set the identity (`ngc-full` /
  `wing-fullsize`, `wing-bk` for the black full-size WING, `wing-compact`,
  `wing-rack`: `$cnsmdl` and `$cnscfg` as WING Remote Protocols V 3.0.5 p. 34 lists them).
  The RACK (`ConsoleModel::Rack`, 2): `LayerSet` gives its left section four faders and
  the layers `inputs`, `aux`, `bus-1`, `out-1`, `dca-1`; `RackSection` is its front
  panel section, with `FaderSection` / `FaderStrip` in their RACK style as its four
  channels and `CustomControlSection` in its RACK mode as its custom controls, mute
  groups and transports (`layout::rack` holds the geometry).
  `U1`-`U4`, `MM` and `D1`-`D4` are the COMPACT's key sets on either model, and
  `VRT` the virtual layers. A key's or encoder's mode-dependent nodes (its
  function's targets and options: `ch`, `fx`, `par`, `other` ...) share one id per
  position across the modes, like the processing models' parameters: `schema.rs`
  adds those slots (a family for the keys and one for the encoders, the modes as
  models, the nodes from the protocol document's tables) from
  `data/wing_cc_ids.tsv`, ids captured from WING Edit, since libwing's sweep only
  caught the modes its console had set; `surface.rs` maps them to the show's
  functions. The module docs list the meanings taken from the protocol document
  and the guesses (fader encoding). Not mapped: the Compact's, Rack's and EXT
  layers, the button and 4-Channel section modes, LEDs and GPIO keys.
- **Servers** (`server.rs`, `osc.rs`, `native.rs`, `meters.rs`). Plain `std::net`
  threads, started and stopped from the app: discovery (UDP), OSC (UDP), the native
  protocol (TCP, one thread per client, up to 16; meters as UDP datagrams) and a
  poller. They read and write the engine's shared atomics like the UI does, never
  touching the audio thread, and every thread runs under `catch_unwind`. A client's
  change is applied and pushed to the other clients at once; the poller diffs the
  mapped leaves every 100 ms to push changes made elsewhere (UI, scene recalls) and
  sends meters on a fixed 50 ms grid: `meters::MeterClock` takes the remote peaks
  once per frame and applies the same ballistics as `MeterBallistics.h` (clients
  such as WING Edit draw the words as they come). It takes its snapshot without blocking client sets and
  drops a snapshot that raced one (generation counter).
- **Files** (`snap.rs`, `json.rs`). Snapshot import sets each value through the same
  mapping (models first, input group before number), keeps unmapped values in the
  shadow store and reports what was not applied. Export walks the tree and writes the
  console's `snapshot.11` layout. A `.show` becomes scenes: each snapshot is applied
  to a scratch engine copied from the live console and captured there.
- **C ABI / C++.** `livedaw-ffi/src/wing.rs` (`ld_wing_*`) owns the server and state;
  `src/engine/WingRemote` wraps it, owned by `MixerEngine`, which destroys it before
  the engine. SETUP > REMOTE starts it from the app settings (`wing.*` keys and the
  console name), with only the network protocols the console's profile names
  (`MixerEngine::getRemotes`, `WingRemote::refreshProtocols`): the WING's servers, or
  on an X32 the X32's OSC server (`livedaw-x32`, `livedaw-ffi/src/x32.rs`, `ld_x32_*`,
  UDP 10023); LIBRARY > SHOW imports and exports files. X32 scene files (`.scn`,
  `livedaw-x32::scn`, `ld_x32_scene_*`) are written and read through the same tree
  as its `/node` and `/` commands; the values the engine has no place for come from
  the running server's state, or the handle's own while it's stopped
  (`WingRemote::writeX32Scene` / `readX32Scene`, `ui/X32SceneFiles`).
- **Tests.** `tests/remote.rs` drives the servers over sockets, `tests/snapshot.rs`
  imports an authored fixture and round-trips exports, `tests/libwing.rs` runs
  libwing's own clients when `LIBWING_TOOLS` is set (`tools/wing/libwing_tools.sh`),
  and `tools/wing/check_companion.py` checks the Companion module's paths.

- **WING Edit** (3.3.4, tested; `tests/wingedit.rs` replays what it does). It takes
  the model from discovery, reads the whole console with `ROOT DATA?` (MIXER -> PC),
  sets `/$syscfg/$cnsmdl` to "ModelRequest" once after connecting (a refused Native
  set answers the value that stands, so it gets the model back) and follows `$cnscfg`
  notifications. PC -> MIXER writes every value back in tree order, a model before
  its parameters, so `set` switches models at once (the device is built later by
  `collect`). Floats read on their nearest step (an engine default between steps would
  read differently in WING Edit, which snaps). A slot whose model changed pushes all
  the new model's parameters (`Shared::slot_models`), as WING Edit starts a model from
  its own defaults. An output nobody patched reads OFF, so LCL n and A n (one port)
  agree in the round trip.

Limits: WING Copilot is untested. One output patch per strip (the WING
can send a source to many outputs; extra ones are kept in the shadow store). Input
groups other than AES50 A/B/C, CRD and OSC collapse onto the port with the same number
(their source settings stay in the shadow store). A talkback channel other than
CH40 / AUX8 reads as OFF, and DIRECT IN's level has no node.
Meters are approximate (RTA, source and output meters stay silent). Getting a model
parameter position the active model doesn't have gets no answer (libwing's
`wingdrive --probe-echo` relies on the console answering it). Export is unvalidated
on a console.

## Web remote

A screen mirror for browsers on the local network (SETUP > REMOTE > WEB REMOTE).

- **Server** (`rust/crates/livedaw-web`, std only): a listener thread and, per
  connection, a thread reading the HTTP request (`http.rs`: a table of embedded
  assets, `/` is `web/mirror.html`, one self-contained page, and `/ws` the WebSocket;
  Host must be an address, `localhost` or a `.local` / single-label name against DNS
  rebinding, and a WebSocket's Origin must match its Host) and then the WebSocket
  messages (`ws.rs`, with its own SHA-1 and base64 for the handshake). The PIN
  (`auth.rs`) is checked before anything is sent; wrong guesses are slowed per
  address and overall. A second thread per browser writes frames.
- **Tiles** (`screen.rs`): the host reports which candidate tiles changed (a hash per
  64 px tile) and puts their encoded images; the screen keeps only the newest image of
  each tile with a version, and each browser's `View` the versions it has. A browser
  acknowledges every frame it has drawn and may have two outstanding, and each frame
  carries everything it lacks, so a slow browser gets fewer frames, never a backlog,
  and a new one gets the whole screen at once. Nothing waits on the network but the
  writer threads.
- **Window side** (`src/ui/WebMirror.*`, owned by `MainComponent`; the server wrapper
  and the settings are `src/engine/WebRemote.*`, C ABI `ld_web_*`). While a browser
  watches, a `CachedComponentImage` installed on the top-level window (and on menus
  and alerts over it) only listens: JUCE reports every repaint in the window there.
  At most 30 times a second the dirty areas are painted into an RGB image with
  `paintEntireComponent` under a clip (the cost follows what changed: a still screen
  costs nothing), the touched tiles are hashed in Rust, and the changed ones go to an
  encoder thread (PNG, JPEG at 0.85 when that is under half the size) that replaces
  tiles still waiting with newer copies. Input from the page (normalised positions)
  is played on the message thread through the window's (or an overlay's)
  `ComponentPeer::handleMouseEvent` / `handleMouseWheel` / `handleKeyPress` as the
  main mouse source, so components see ordinary JUCE events (drags, double-clicks,
  right-clicks). A press first moves the system pointer there and waits a round, as
  `PopupMenu::Options::withMousePosition` and other code read the real pointer.
  With nobody watching the tracker is removed and the timer polls at 4 Hz.

## MIDI remote control and DAW remote control

`src/engine/MidiProtocol.*` (a console's MIDI protocol, the interface the app drives:
messages in, feedback out, its ports; `MidiProtocol::create` makes the one the
console's profile names, `ld_engine_remotes`; owned by `MainComponent`, which remakes
it when the console's protocol changes, `syncRemotes`), `src/engine/MidiRemote.*` (the
WING's protocol, `UiContext::midi` while the console speaks it), `X32Midi` and
`ProMixMidi` (the X32's and the ProMix 01's) and
`src/engine/DawRemote.*` (the MCU / HUI protocols); `src/ui/MidiRemoteUi.*` connects
them to the views, `src/ui/DawSurface.*` is the fader sections' DAW mode. Sources: the
WING MIDI and DAW documentation (firmware 1.07), the DAW translation table, Patrick-
Gilles Maillot's *WING Remote Protocols* (MIDI chapter, the MCU command lists), the
public Mackie Control and reverse-engineered HUI protocol descriptions.

- **Ports** (`src/engine/MidiPorts.*`, console-neutral: another emulation's MIDI
  protocol uses them too). `MidiPorts` holds named ports, each with an input and an
  output device (JUCE `MidiInput` / `MidiOutput`, chosen by name) or the app's virtual
  port ("Sidecar MIDI <name>"); `open` takes what each port should have open,
  `MidiDeviceListConnection` and a 2 s retry reopen devices that come back, the input
  callbacks queue and `onMessage` delivers on the message thread; it counts what each
  port sent and received. `MidiRemote` is the WING's protocol over five of them, as on
  the WING: DIN, USB (MIDI Control), MIDI DAW 1-3; a port opens only while a function
  or the DAW uses it. Settings: `midi.*` and `daw.*` in the app settings
  (`MidiRemote::Settings`).
- **Threads.** Device callbacks only queue the message (a locked vector) and trigger
  an `AsyncUpdater`; `handleMessage()` runs on the message thread, where it writes the
  engine's shared atomics (as the UI and the WING remote do), recalls scenes and calls
  the UI's hooks (custom controls received over MIDI). Tests call `handleMessage()`
  and read `onSend`; `useDevices = false` keeps them off the MIDI system.
- **MIDI REMOTE CONTROL.** Each function (`/$ctl/midi`) is OFF / DIN / USB and handles
  only its port's messages. The CC maps are static (`stripForCc`, `fxControl`,
  `customEncoder`); fader values use the WING fader law (`FaderLaw::wing()`, 0..127 =
  position, whatever the console's law), pans
  64 = centre, mutes >= 64 = on. Feedback: a 25 Hz timer diffs the mapped values
  against what was last sent or received (no echo of received values; the first pass
  after a route change only learns) and sends the changes; CC 9 sends everything.
  SYSEX CONTROL execute / dump / describe go through `ld_wing_sysex`
  (`livedaw-wing/src/sysex.rs`, the snapshot node-string grammar on the WING tree).
  SCENE MIDI TX sends a program change when the current scene changes on the console
  (not for recalls MIDI asked for).
- **DAW remote.** `DawRemote` emulates up to three units (MCU + 2 extenders, or 3
  HUI) of eight strips; `output (unit, message)` goes to MIDI DAW 1-3 (DIN: unit 0).
  Surface -> DAW: faders (MCU pitch bend 14-bit / HUI zone faders) with touch, V-pots
  (relative), strip keys, the DAW BUTTONS commands (code, MCU note, HUI zone / port;
  greyed in the other protocol), jog, and the special keys (FADER TOUCH [MUTE], V-POT
  CTRL, RECRDY / AUTO / V-SEL / INSERT [SEL]). DAW -> surface: motor faders, LEDs
  (on / blink), V-pot rings, meters (decaying 300 ms per segment), the LCD (2 x 56
  per unit, 7 characters per strip; HUI 4-character names and the 2 x 40 display),
  timecode and the assignment display; the MCU handshake (device query -> serial and
  challenge, connection reply -> confirmation, version) and the HUI ping are answered.
  DAW mode (`setOn`, the DAW key) only decides whether the surface drives the DAW; the
  state stays current either way. The views poll `getRevision()`.
- **Surface.** DAW mode: `DawFaderSection` lies over each fader section (shown while
  DAW mode is on and the CONFIGURATION gives faders); the custom controls section
  switches its lower layer keys to the DAW layers (custom control layers 20-23,
  `livedaw-session/custom.rs`) and, with USE UPPER CC FOR DAW, its upper part to four
  V-pots (blocks of four). Custom control functions DAW BUTTONS, DAW V-POTS, MIDI CC and
  MIDI CC/NOTE/PGM call `midiui` (keys get press and release).

Limits: virtual ports need ALSA (Linux) or CoreMIDI (macOS); the WING's per-scene SEND
MIDI strings, the HUI's extra encoder section (upper VIEW), the 4-Channel section in
DAW mode and DAW meters on the right section's 4-Channel strips are not done; the DAW
presets are Sidecar's own (built from the translation table), not the WING's files.

## Known limitations / roadmap

The user-facing summary is the start-up notice (`src/ui/StartupNotice.cpp`) and the
README's *Known limitations*; keep the three in step.

- The Universal core (Phase 1, `docs/UNIVERSAL_MIXER.md`): user taps feed sends only
  (not keys or direct outs) and aren't delay compensated,
  every strip has the WING's own blocks (chain blocks since Phase 3 step 5; a
  profile's own set comes with Phase 4), and the strip sources cover the WING's
  buses, mains and matrices only (the monitor SOURCE / DIRECT IN lists and the
  talkback destinations reach every strip). The Universal Mixer's interface is a
  preview: it covers the mixer, chains, sends, routing, FX, monitoring (with the
  monitor paths' processing and talkback), DCAs and mute groups, scenes and
  snippets, the Library folder's files, the recorder, the show's files and setup for
  any configuration, and the remotes' settings; custom controls are on the WING
  surface, which addresses the WING's ranges.

- Hardware: on the WING and the Universal the computer's audio devices are routing
  groups of their own (VIRGIL, INTERFACE; `ProfileSpec::device_ports`); on the other
  consoles the audio interface's ports stand in for the console's. No StageConnect,
  AES50 or Dante; source GAIN is digital and +48V is only stored.
- The MP3 encoder is basic: constant bit rate, no bit reservoir, a simple masking
  model.
- MIDI and DAW remote control (MCU / HUI) have not been tried with real hardware;
  the WING remote has been tried with WING Edit 3.3.4 but not WING Copilot, and exported
  snapshots have not been loaded into a console.
- Plugins run inside the mixer process by default. Bad output and exceptions are
  contained, but a plugin that segfaults takes the app down (safe mode then recovers
  the show). The plugin sandbox (experimental, off by default; see *Plugin sandbox*)
  isolates each plugin in a helper process. Not done there yet: several plugins in one
  helper, parameter lists that change after loading, MIDI and more than stereo,
  moving loaded plugins in or out of the sandbox without reloading them, and a
  restart that doesn't block the message thread while the plugin reloads.
- The FX devices recreate each unit's controls and characteristic sound, not the
  console's exact algorithms.
- Plugin delay compensation covers the paths into buses, mains and matrices (up to
  8192 samples); solo, monitoring, direct outs and recorder taps are not compensated.
- Plugins always run in stereo. A mono strip feeds both plugin inputs and takes the
  left output back (built-in devices return the average of both).
- Custom controls (`CustomControlsPage.*`; stored with the show by
  `livedaw-session/custom.rs`) cover the phase-1 functions: faders, pan, DCAs, bus
  sends, FX parameters, monitoring, mutes / solos, mute groups, sends on fader, pages,
  show control, scene recall, single actions, the USB PLAY/REC functions, DAW buttons /
  V-pots, MIDI CC / note / program change and FADER SPILL (the layer set's spills:
  DCA, bus sources, main sources, matrix sources, FX slot, automix group, selected
  strip's sends, with the section it spills to), fader start, DAW V-POTS on a key; SD
  and GPIO functions are listed disabled (no hardware). Layers 24-32 are the WING
  COMPACT's key sets (`/$ctl/user/U1`-`U4`, `MM`, `D1`-`D4`): four upper keys each,
  played by its 16 keys in USER mode, by keys 5-8 in MAIN MATRIX mode and in DCA mode
  with DCA AS CC on. The WING remote binds those nodes to them only while the console
  is a COMPACT (`UserF::for_model`).
- LIBRARY: scene and snippet files are Sidecar's XML (`.lsnap` / `.lsnip`), not the
  WING's; files added to a show (ADD ITEM TO SHOW, SAVE + ADD) are `SceneItem`s
  of their scene (`livedaw-session/show.rs`): the snippet and presets are kept in
  the show, a clip by its path (`take_pending_clips` after each recall; the C++
  `Show` plays it on the USB player); 10 content sections instead of the
  console's 17 (CONTENTS keys sharing a section light together); the SCOPE window's
  SFC, PREFS and L / C / R tiles (surface and preferences in scenes) are disabled; the
  CLIP tab drives the USB player rather than a player of its own. SEND MIDI is a
  scene's text (`livedaw-session/show.rs`), collected by each recall and parsed and
  sent by `MidiRemote` on EXTERNAL MIDI CONTROL's port.
- Not yet: remote preamp control (HA REMOTE, RCV CUST; drawn disabled).
- Recorder: no transport without a running audio device (play stays in Starting);
  a loop change while rolling plays the old content for ~50 ms before the
  crossfade; take files are flushed every 2 s but only synced to disk when
  finalized; no latency compensation of takes (the UI doesn't shift them yet).
- Projects: one tempo and time signature for the whole timeline (for the grid only);
  Save As keeps referring to the old folder's audio instead of copying it; playback
  assumes the project's sample rate is the console's (a mismatch is flagged).

# Measuring a Q1202USB

Sidecar's Q1202USB sounds the way one table says (`Calibration` in
`rust/crates/livedaw-dsp/src/xenyx1202.rs`): the EQ's corners and widths, what the COMP knob
does, how the soft clip bends into the ceiling, the LEVEL and MAIN MIX laws. Until a real mixer
is measured the table holds Sidecar's estimates. This is how to measure one with a computer, a
cable and the mixer's own USB audio, in about 40 minutes, and how to turn the recordings into a
table.

The kit plays test signals from the computer into channel 1 and records the mixer's USB output
(the main mix). Every value is read against another take of the same session (the EQ against a
flat take, the compressor against COMP 0), so the computer's output level and the USB codec
cancel out. The mixer's own ceiling (+22 dBu, where the channel stops getting louder) is the
level everything else is placed against, which is also how Sidecar sets its full scale.

## What you need

- The Q1202USB connected to the computer by USB (the computer sees a "USB Audio CODEC").
- A cable from the computer's headphone or line output to CH 1's LINE IN: a 3.5 mm stereo plug
  to a 6.35 mm mono plug works (the left channel goes in; the signals are the same on both).
- A program that plays a file while it records: Audacity does (Transport > Transport Options >
  Overdub on, Software Playthrough off). Any DAW works too.
- The kit's tool, built from this repository (Rust; in `rust/`):

  ```powershell
  cargo run --release -p livedaw-engine --example q1202_measure -- signals q1202-signals
  ```

  This writes five files into `q1202-signals`: `sweep.wav`, `levels.wav`, `jumps.wav`,
  `tone.wav`, `gain.wav` (48 kHz, 24-bit). `q1202_measure -- takes` lists the takes below.

## Setting up the computer

- Windows sound settings, the output you play from: audio enhancements, spatial sound and
  loudness equalisation off; volume around 75 %, and leave it there for the whole session.
- Recording device: the mixer's USB Audio CODEC, 2 channels, 48 kHz.
- Each take is one file played while recording. Start the recording with the playback (or a
  moment before it) and let it run to the end of the file: every signal begins with half a
  second of silence and a short beep that the analysis finds.

## Setting up the mixer (once)

1. Every channel but CH 1: LEVEL fully down. Every FX knob and FX SEND fully down.
2. CH 1: LOW CUT out, HIGH, MID and LOW at their centre, COMP at 0, PAN at the centre.
3. USB/2-TR TO MAIN MIX **out** (pressed in, it mutes what the USB records). FX TO CTRL RM out.
   USB/2-TR TO PHONES as you like (it doesn't reach the recording).
4. MAIN MIX at its 0 mark. CH 1 LEVEL at its 0 mark.
5. **GAIN**: play `gain.wav` (it lasts 30 s; play it again if you need longer). Turn CH 1 GAIN up
   from the bottom of its LINE scale until the CLIP LED lights, then a little further, about the
   width of one of the knob's scale marks. From now on **don't touch GAIN**.
6. **Recording level**: turn CH 1 LEVEL down to about 9 o'clock. Record `levels.wav` once and look
   at the end of the recording (the loudest steps): it should peak between about -20 and -6 dBFS.
   If it hits the top, turn CH 1 LEVEL down a little; if it stays under -30 dBFS, up a little;
   record it again until it fits. Keep CH 1 LEVEL there for every take but `main`, `level` and
   `pan`. (Keep this recording as `comp0.wav` if it fits.)

## The takes

Save each recording as `<take>.wav` (WAV; 16-bit, 24-bit or 32-bit float) in one folder, for
example `q1202-takes`. After each take put the control you changed back where it was. Takes you
skip keep Sidecar's estimates; a take recorded again just replaces the file.

| Take | Play | Set |
|---|---|---|
| `flat` | `sweep.wav` | Nothing: EQ at the centre, LOW CUT out, COMP 0 |
| `low+15` | `sweep.wav` | LOW fully up |
| `low-15` | `sweep.wav` | LOW fully down |
| `mid+15` | `sweep.wav` | MID fully up |
| `mid-15` | `sweep.wav` | MID fully down |
| `high+15` | `sweep.wav` | HIGH fully up |
| `high-15` | `sweep.wav` | HIGH fully down |
| `lowcut` | `sweep.wav` | LOW CUT in |
| `comp0` | `levels.wav` | COMP at 0 |
| `comp2` ... `comp10` | `levels.wav` | COMP at 2, 4, 6, 8 and 10: five takes |
| `times10` | `jumps.wav` | COMP at 10 |
| `main` | `tone.wav` | See below |
| `level` | `tone.wav` | See below |
| `pan` | `tone.wav` | See below |

The last three turn one control through its marks while a steady tone plays. Hold each stop
for about three seconds (count them), move between stops quickly, and stop the recording after
the last one; `tone.wav` lasts 90 s, more than you need.

- `main`: CH 1 LEVEL at its 0 mark. MAIN MIX at +10, then 0, 10, 20, 30, 40 and 60 (the printed
  marks), then fully down.
- `level`: MAIN MIX at its 0 mark. CH 1 LEVEL at its 0 mark first; then fully up; then at each
  hour of a clock from 4 o'clock down to 8 o'clock (4, 3, 2, 1, 12, 11, 10, 9, 8: the knob turns
  from 7 o'clock to 5 o'clock); then fully down.
- `pan`: MAIN MIX and CH 1 LEVEL at their 0 marks. PAN hard left, then the centre, then hard right.
  Record both channels.

For `main` and `level`, the loudest stop must not reach the top of the recording: if the
analysis says a take clipped, lower CH 1 LEVEL (for `main`) or MAIN MIX (for `level`) a little,
note it, and record the take again. The analysis reads every stop against the take's own 0 mark.

## Turning the takes into a table

```powershell
cargo run --release -p livedaw-engine --example q1202_measure -- analyze q1202-takes --source "Measured on the owner's Q1202USB, 2026-12-10" --out measured.rs
```

It prints what it found in each take (each EQ band's frequency, width and gain with how well
the curve fits, the low cut's corner and slope, the compressor's threshold in dBu, ratio and
makeup at each mark, its attack and release, the soft clip's knee, the fader and LEVEL laws, the
pan law's depth), lists the values that were measured, and prints the table as Rust source.

To use it: paste the table into `xenyx1202.rs` next to `ESTIMATES` (it is named `MEASURED`) and
make `CAL` it: `pub const CAL: Calibration = MEASURED;`. Everything that sounds like the Q1202USB
reads `CAL`. Then run the Q1202's tests (`cargo test --release -p livedaw-dsp xenyx1202` and
`-p livedaw-engine --test xenyx1202`) and the C++ surface tests.

Sending the recordings instead: zip the takes folder with a note of anything unusual (a take
recorded twice, a control that was off its mark) and the mixer's serial or age if you like. The
WAV files don't go into the repository.

## Checking the kit

```powershell
cargo run --release -p livedaw-engine --example q1202_measure -- simulate sidecar-takes
cargo run --release -p livedaw-engine --example q1202_measure -- analyze sidecar-takes
```

`simulate` records Sidecar's own Q1202USB the way this procedure records the real one; analysed,
it gives back the table Sidecar runs on. The engine test
`the_measurement_kit_reads_sidecars_own_mixer_back` does the same on every test run.

## What the kit doesn't measure

- Absolute levels in dBu at the jacks (the USB codec's full scale, the meter's 0, where the CLIP
  LED lights): those need a voltmeter at MAIN OUT with a low tone. The table doesn't depend on
  them: its levels are placed against the mixer's ceiling.
- Attack times under about 2.5 ms: the times are read over 4 ms windows, so a faster attack shows
  as 2.5 ms. The table gets Sidecar's own settings for the times read (a little under them).
- The pan law's level at the centre against a channel without pan: the `pan` take reports how
  much louder each hard side is than the centre (3 dB for the constant-power law the guide gives).
- The stereo channels, the FX send and the 2-track return: the same EQ-free paths, with their
  own LEVEL knobs; measure them the same way with the `level` take on their knob if wanted.

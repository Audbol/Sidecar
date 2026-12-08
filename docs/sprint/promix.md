# ProMix 01 sprint (branch `claude/sprint-promix-204744`)

The ProMix 01 sprint's notes for the lead: what changed for users, the PLAN.md items finished or found,
the completion estimate, every change to shared files, and the questions only the owner's console can settle.

## Changelog lines

- ProMix 01: the Setup Memory bulk dump now carries LOCAL's sixteen fader levels, all of the MIDI SETUP page and
  MEMORY CONTROL CHANGE OUT; dumps from earlier Sidecar versions still load.
- ProMix 01: the Backup Memory bulk dump (MEMORY PROTECT, the memory shown, METER's PEAK HOLD and each strip's current
  EQ program): sent on request and with ALL, taken in when received, and kept between runs.
- ProMix 01: SEND1 and SEND2, their EFFECT EDIT pages, SEND3 and SEND4 (and SEND3-4 as a pair), the EQ library,
  PHASE and METER's second page drawn dot for dot as the User's Guide pictures them, with the photographed pages' keys,
  lists and meters; touching them hits what is drawn.
- ProMix 01: the rule along the bottom of the LCD's pages stops short of the RTN / SEND marks, and the marks' small
  crosses sit under the arrow's middle, as on the owner's console.

## PLAN.md items

- Finished: "ProMix 01, the audit's rest: LOCAL's fader levels in the setup dump; the Backup Memory dump."
- Under way: "ProMix 01: check the other LCD pages against the owner's console." The photographed pages (METER,
  PAN, COMP, EQ) were already matched; this sprint compares Sidecar's dots with the User's Guide's LCD pictures,
  which are dot-exact, page by page (a test writes Sidecar's dots for each pictured page when screenshots are on).
  Done so far: listed in the changelog line above. Still to do: see "What's left" below.

## Completion estimate

ProMix 01: about 85% (was about 82%). The audit's last items are done and the most used pages without a photo now
follow the guide's pictures; the CUE (CH VIEW), PAN's second page, GROUP, PAIR, the scene memory pages, the NAME pages
and the UTILITY and MIDI pages still use the earlier approximate layout, and nothing has been tried on the owner's
console over MIDI yet.

## Changes to shared files

- `rust/crates/livedaw-ffi/src/promix.rs`: two functions added, `ld_promix_backup` and `ld_promix_set_backup` (the
  Backup Memory's 72 bytes out and in). Nothing else changed.
- `rust/crates/livedaw-ffi/include/livedaw_engine.h`: the two declarations added after `ld_promix_set_cc_out_settings`.
- `tests/ScreenshotTests.cpp`: in the ProMix part, the MEMORY PROTECT lines call the display's `setProtected`, and a
  new `proMixGuidePages()` (run only with `LIVEDAW_SCREENSHOTS` set) writes Sidecar's LCD dots for each page the
  guide pictures, as text files, for comparing; one call added after `proMixSurface();`.
- `tests/MidiTests.cpp`: the ProMix test gained a Backup Memory block (request, receive, kept in the settings).

## Only the owner's console can settle

- Everything in PLAN.md's ProMix list: how a chosen item flashes (its text or its highlight), whether the current one
  stays highlighted meanwhile, the bracketed type's padding and what it shows for a user program, the CUE page of a
  send in MIX mode, the bulk status line while a dump goes out.
- The real Setup Memory and Backup Memory bytes: Sidecar packs the Setup Memory's switches as bits so all of the MIDI
  SETUP page and LOCAL's levels fit its 26 bytes, and fills the Backup Memory with protect, memory, PEAK HOLD and the
  EQ current programs. A dump from the owner's console (UTILITY BULK DUMP of SETUP and BACKUP into a MIDI monitor)
  would show the console's own layout; Sidecar would then follow it.
- A program list's window: the guide shows SEND1's list with program 1 in its top row but COMP's with program 1 in
  its middle row (the top row empty). Sidecar draws each as pictured; the console may do one or the other everywhere.

## Status when the session stopped (usage limit, 2026-12-07)

- The guide-matched pages (SEND1/2, EFFECT EDIT, SEND3/4, LIBRARY, PHASE, METER page 2, PAIR, GROUP,
  MEMORY STORE/RECALL, TITLE EDIT) and the guide-picture test in ScreenshotTests.cpp are committed but
  NOT YET BUILT: the server build started 18:29 was still compiling. Build the slot with
  `-Filter "Universal Mixer screenshots" -Env "LIVEDAW_SCREENSHOTS=shots" -RustArgs "-p livedaw-promix"`,
  fix compile errors, then compare `shots/promix-dots/*.txt` with the guide maps.
- Measured but not written: UTILITY and MIDI title bars. Hatch over x 56..232, rows 0..6, a dot where
  x + y is even; the title in the 5x7 font at pitch 6 starting at x = 145 - 3 x (letters), with 3 blank
  columns each side. MIDI MENU items: 5x7 at x 62, rows from y 16 at pitch 8, no numbers; the chosen
  item inverted over x 56..232, y 15..23.
- Still to match: the MIDI pages, UTILITY pages, CUE pages, PAN page 2, COMP EDIT, SEND3-4 PAN; then item 3
  (anything else the guide has that Sidecar lacks) and CONSOLE_RESEARCH.md section 3.

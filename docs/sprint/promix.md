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
- ProMix 01: the UTILITY and MIDI menus and pages carry their names over a hatched bar as on the console; the
  menus list their items without numbers; MIDI SETUP is laid out as the User's Guide shows it, and MODE
  (Channel or Register) is now on CONTROL CHANGE ASSIGN, where the guide puts it.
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
  Later: before that block asks for the dump it sets INTERVAL TIME to 0 and clears any waiting dump. With the
  console's 300 ms default, a request answered within 300 ms of the test's earlier Edit Buffer dump was held
  back, so the test failed on a fast or quiet machine and passed on a busy one (it failed twice on main).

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

## Status (2026-12-08)

- 857483e (the guide-matched pages) built and passed "Universal Mixer screenshots" on the slot. Its dot maps
  agree with the guide's pictures in layout; what still differs is state (which item the cursor is on, values,
  the EQ curve) and, by choice, the keys (the COMP photo's 12-dot keys with their shadow, not the guide's 11).
- Then: the UTILITY and MIDI menus and every UTILITY / MIDI page's title bar as the guide draws them (the
  hatch, the name centred in the 5 x 7, no item numbers in the menus); MIDI SETUP dot for dot (Tx Ch: and
  Rx Ch: in their boxes, the table with tabbed heads, EXIT); the small font gained K, U and X.
- MIDI SETUP lost BULK ECHO: the guide's picture and its Setup Memory list (p.99) have no ECHO for bulk, and
  the engine never used it. MODE (Channel or Register) moved from MIDI SETUP to CONTROL CHANGE ASSIGN, where
  the guide's picture and text (p.83) put it; that page now lists two parameters after the chosen one so MODE
  fits under them, until the page is drawn as its picture (previous, chosen, next; RESET along the bottom).
- 5a819f5 (menus, title bars, MIDI SETUP) passed "Universal Mixer screenshots" and the ProMix Rust tests; MIDI
  SETUP and the MIDI menu now differ from the guide only in state and in the keys' chosen style.
- The CUE pages are the biggest piece left: p.51's picture is a whole channel strip (ON, the knobs, PAN, the
  fader with its scale) beside the CUE settings, and pp.52-54 add six more pictures (ST IN, ST OUT, the sends).
- Still to match: the other MIDI pages (PROGRAM CHANGE, CONTROL CHANGE, BULK, LOCAL, MEMORY CC OUT), the
  UTILITY pages, the CUE pages, PAN page 2, COMP EDIT, SEND3-4 PAN (the guide's p.47 picture: the pans as
  knobs over a fader drawing); then item 3 (what the guide has that Sidecar lacks) and CONSOLE_RESEARCH.md
  section 3. Measuring tools (outside the repo): run-lengths of each guide picture's rows, and a compare
  of the test's `shots/promix-dots/*.txt` with the guide's maps.

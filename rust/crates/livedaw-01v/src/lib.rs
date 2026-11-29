//! The Yamaha 01V for Sidecar (`docs/UNIVERSAL_MIXER.md`): how the console is
//! addressed over MIDI, its memory and its own state. The mix itself is the
//! engine's.
//!
//! * [`params`]: its edit buffer as bytes (Sidecar's addresses, within the
//!   manual's 1014 bytes): what its parameter changes address and its scene
//!   dumps carry.
//! * [`midi`]: its MIDI (Owner's Manual chapter 17 and appendix C): program
//!   changes, control changes through the assign table, SysEx parameter
//!   changes, function calls, key remote, bulk dumps.
//! * [`library`]: the EQ and dynamics libraries' 40 presets each and the
//!   user programs (the effects' too): the console's memory.
//! * [`copy`]: CH COPY, a channel's settings onto another, or two swapped.
//! * [`remote`]: REMOTE's banks, MMC and USER DEFINE strings.
//! * [`console`]: its own state in the console text (shows and scenes): the
//!   OMNI OUT delays, monitor sources and STEREO CASCADE it sets on the engine.
//!
//! Clean-room: built from Yamaha's public 01V Owner's Manual; no Yamaha
//! firmware or software is used.

pub mod console;
pub mod copy;
pub mod library;
pub mod midi;
pub mod params;
pub mod remote;

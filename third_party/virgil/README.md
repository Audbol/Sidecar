# Virgil's client library

The part of Virgil (https://github.com/Audbol/Virgil-Virtual-Soundcard) that an audio
driver links to reach Virgil's service: the shared-memory soundcard (`shm`, `shm_layout`),
the client that reads and writes it at media-clock positions (`client`), clocks and
real-time scheduling (`platform`), and the adaptive resampler that carries audio between
two free-running clocks (`resampler`).

Sidecar uses it for its own Virgil device type (`src/engine/VirgilAudioDevice.cpp`):
Sidecar's mixer then runs on Virgil's network clock directly, with no ASIO driver in
between, on Windows, macOS and Linux.

- From Virgil commit `4c1d60f3cd20d5b9761b29578876c76330fef745` (2026-11-29), unchanged:
  `include/virgil/{client,platform,resampler,shm,shm_layout}.h` and
  `src/common/{client,platform,resampler,shm}.cpp` (here in `src/`).
- Licence: GPL version 3 (`LICENSE`), by the same author as Sidecar. GPLv3 code may be
  combined with Sidecar's AGPLv3 code (section 13 of each licence).
- The shared-memory layout has a version (`kShmVersion` in `shm_layout.h`): when Virgil
  changes it, copy these files again from the matching Virgil release, or Sidecar says
  that Virgil's service and its driver versions differ.

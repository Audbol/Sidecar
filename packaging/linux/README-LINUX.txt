Sidecar for Linux (x86_64, and arm64 for a Raspberry Pi)
========================================================

Running
-------
AppImage:  chmod +x Sidecar-*.AppImage && ./Sidecar-*.AppImage
Tarball:   tar xzf Sidecar-*-Linux-x86_64.tar.gz && ./Sidecar-*-Linux-x86_64/Sidecar
Pi:        tar xzf Sidecar-*-Linux-aarch64.tar.gz && ./Sidecar-*-Linux-aarch64/Sidecar

The x86_64 build is built on Ubuntu 24.04, so it needs glibc 2.38 or newer (Ubuntu 24.04+,
Debian 13+, Fedora 39+ and similar). The AppImage needs FUSE (fusermount3, package "fuse3"),
or run it with --appimage-extract-and-run.

The arm64 tarball (a Raspberry Pi 4 or 5) is built on Debian Bookworm: it runs on 64-bit
Raspberry Pi OS Bookworm and newer (Trixie), with the desktop.

Runtime libraries
-----------------
Sidecar uses the system's audio and font libraries; they are installed on almost every
desktop. If it doesn't start, install them (Debian/Ubuntu package names):

  sudo apt install libasound2t64 libfreetype6 libfontconfig1 libx11-6 libxext6 \
                   libxrandr2 libxinerama1 libxcursor1 libxrender1 libxcomposite1

  (libasound2 instead of libasound2t64 before Ubuntu 24.04 / Debian 13, and on
  Raspberry Pi OS Bookworm.)

Audio
-----
ALSA works out of the box. For JACK (or PipeWire's JACK layer, pipewire-jack), install
libjack-jackd2-0 or pipewire-jack; Sidecar loads libjack at run time when it's there.
Choose the driver and device in SETUP > AUDIO. For low latency, add yourself to the
"audio" group (or use a realtime-enabled PipeWire/JACK setup).

Menu entry (tarball)
--------------------
  mkdir -p ~/.local/bin ~/.local/share/applications ~/.local/share/icons/hicolor/256x256/apps
  cp Sidecar SidecarPluginHost ~/.local/bin/
  cp sidecar.desktop ~/.local/share/applications/
  cp sidecar.png ~/.local/share/icons/hicolor/256x256/apps/

(~/.local/bin must be on your PATH for the menu entry's "Exec=Sidecar". SidecarPluginHost,
the plugin sandbox helper, must stay next to Sidecar.)

Log
---
Sidecar's log, for a bug report (also in the app: SETUP > SIDECAR > LOG):

  ~/.config/Sidecar/event-log.txt            this run (each line is on disk as soon as it's written)
  ~/.config/Sidecar/event-log-previous.txt   the run before: the one to send after a freeze or crash

Watch it live with:  tail -f ~/.config/Sidecar/event-log.txt
A few low-level messages (such as the audio thread not getting realtime priority) go only
to the terminal: start Sidecar from a terminal to see those too.

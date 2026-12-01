# Sidecar on Android tablets (experimental)

Sidecar builds for Android tablets as a test: the whole app (the engine, every console's
surface and screens, the remote servers) runs on the tablet, with no plugins. It's not
released yet. Phones stay remotes (the web remote, WING-Q and the like): a console's
surface needs a tablet's screen.

## What's different from a computer

- **No plugins.** Android has no VST3 or LV2, and can't start the plugin sandbox's helper
  program. Plugin slots stay empty; every console's own processing works.
- **Full screen, landscape.** The window fills the screen with Android's bars hidden (a
  swipe from the edge shows them). The surfaces need 1280 x 640 in Android's
  density-independent pixels; a smaller screen draws everything smaller to fit.
- **Drawn by the GPU** (OpenGL ES 3): on the CPU alone a tablet manages only a few frames
  a second at full resolution.
- **Audio** goes through Android's own audio (AAudio, through Oboe). A class-compliant
  USB interface works where the tablet supports one; how many channels and how low the
  latency depends on the tablet. The first start asks for the microphone, which is how
  Android lets an app read audio inputs; without it Sidecar runs with outputs only.
  Sidecar's own USB audio driver is being built (`docs/ANDROID-USB-AUDIO.md`): for now
  USB INTERFACES in the audio settings describes the USB audio interfaces plugged in, and
  its TEST TONE plays a 1 kHz tone through one, past Android's audio.
- **Files** (settings, the autosave, shows, the event log) are in the app's own storage.
- **Touch** works as a mouse does: tap for a click, drag for a fader or knob. Controls
  that need a right-click, the mouse wheel or a hover don't work by touch yet.

## Not tried yet

The arm64 build (tablets and phones) runs on a real tablet: it starts, and USB INTERFACES
describes a stereo USB interface correctly. Under the emulator's arm translation it stops about
two seconds in, so try arm64 on a real device and the x86_64 build in the emulator. Speed,
latency and the consoles themselves haven't been tried on a tablet yet.

## Building

Windows only for now, with `packaging/android/build-android.ps1`. It needs:

- Visual Studio with C++ (JUCE builds its juceaide tool for the PC while configuring);
- Rust with the Android targets:
  `rustup target add aarch64-linux-android x86_64-linux-android`;
- the Android SDK (`ANDROID_HOME`) with an NDK, a platform and build-tools, for example
  `sdkmanager "ndk;29.0.14206865" "platforms;android-36" "build-tools;36.1.0"`;
- a JDK 17 or newer (`JAVA_HOME`).

```powershell
powershell -File packaging/android/build-android.ps1 -Version 0.3.2-test.3
```

That builds `build-android/arm64-v8a` (tablets) and `build-android/x86_64` (the emulator)
and writes `dist/Sidecar-<version>-Android.apk`. There's no Gradle: the SDK's own tools
(javac, d8, aapt2, zipalign, apksigner) package JUCE's Java classes, the library and the
manifest (`packaging/android/AndroidManifest.xml`). The APK is signed with the Android
debug key, for installing with `adb install`, not for a store. `-Abi x86_64` builds the
emulator's only; `-SkipNative` repackages what's built; `-Debuggable` lets `run-as` and
simpleperf reach the app.

## Trying it

On a tablet: turn on developer options and USB debugging, then
`adb install -r -g dist/Sidecar-<version>-Android.apk` (`-g` grants the microphone).

In the emulator: an Android 14 x86_64 image with a tablet device, for example
`avdmanager create avd -n sidecar-tablet -k "system-images;android-34;google_apis_playstore;x86_64" -d pixel_tablet`,
started with `emulator -avd sidecar-tablet -allow-host-audio`.

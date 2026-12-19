# Android (lane A1)

The Android app is the Linux build's sources on Android's C library (bionic), for arm64 phones and tablets running
Android 9 (API 28) or later. No game file is bundled: the app asks for the player's installed game the first time it
starts and imports it, as the iPhone and iPad app does.

## Building

On a Mac with Android Studio installed (its SDK, an NDK and its JDK), CMake, Ninja, Python 3 and Gradle 9:

    ./build.sh android          # both games: build/android-one/RA2YR.apk
    ./build.sh android --ra2    # Red Alert 2 alone: build/android/RA2.apk

`ANDROID_HOME`, `ANDROID_NDK_HOME`, `JAVA_HOME` and `RA2_GRADLE` override where the build looks for them (build.sh's
header). Gradle downloads the Android Gradle Plugin from Google's Maven repository the first time. A local build is
signed with the debug key. Builds for players are signed outside the repository.

Install with `adb install build/android-one/RA2YR.apk`.

## How it fits together

- CMake builds the game for `arm64-v8a` with the NDK's toolchain file. `RA2_LINUX` and `RA2_ANDROID` are both on, so
  the Linux build's dialect header, link closure and ELF link apply, plus bionic's libraries
  (`tools/link_closure.py --android`).
- Red Alert 2 alone is one library, `libmain.so`, with SDL linked in. SDL's own Java activity loads it and calls the
  game's `main` (renamed `SDL_main` by `SDL_main.h`).
- Both games: `libmain.so` is the thin host with the launcher (`yr/combined/one_game.cpp`). It loads the engines
  `libra2-engine.so` and `libyr-engine.so` from the app's native library folder, and all three share one `libSDL3.so`.
  Each game start loads a fresh copy of its engine from an anonymous memory file (`android_dlopen_ext`), as the Linux
  build does.
- `android/` is a Gradle project that only packages the libraries CMake built. SDL's Java classes are read from the SDL
  source, not copied into the repository. `RA2Activity` adds the folder picker.
- Platform services are in `platform/android/host_android.cpp`: the app's folders, the picker hand-off, crash
  addresses and the device report.

## Files on the device

| What | Where |
|---|---|
| Settings, imported game files | the app's internal files: `RA2Native/settings`, `RA2Native/GameData` |
| Saves, screenshots, RA2.INI | `Android/data/io.github.ra2native.RA2/files/Game` |
| Log | `Android/data/io.github.ra2native.RA2/files/Logs/ra2-native.log` |
| Mods | `Android/data/io.github.ra2native.RA2/files/Mods` |

The imported game files are left out of Android's backups (`android/app/src/main/res/xml`).

## Importing the game

Copy the installed game's folder to the device (for example into Download) or put it on a USB drive. Then choose it
with Import Game Files. Android's folder picker gives the app the folder's documents. The app copies the top-level
game files into a staging folder next to GameData, then the game's own import checks them and moves them in. The
staging folder is removed afterwards.

## Mods

Android 11 and later keep other apps, and a computer over USB, out of the app's `Android/data` folder. So mods come in
through the launcher: **Import Mods…** opens the system's file picker for one or more `.zip` or `.rar` files and copies
them into the app's Mods folder. At its next start the game unpacks each into a folder of its name
(`platform/sdl/mod_import.cpp`). Choose one in Options, Enhancements, Mod. As on iOS, the mod is used the next time the
app opens.

## Haptics

`hostos::haptic` (`host_os.hpp`) is Android's side of the touch haptics: a short vibration when a held finger becomes
a hold (a right click, or the pointer armed for one) and for a touch control's button. The calls that play it are the
shared touch code's (`host.cpp`, with iOS's own implementation), a separate change. Android plays it through the
activity's view, so it follows the system's touch feedback setting. `RA2_NATIVE_HAPTICS=0` turns it off for tests.

## Credits

The arm64 crash address, the bionic `backtrace` fallback (`port/include/ra2port/backtrace_port.hpp`) and the idea of a
JNI folder picker come from shietgrupe-cpu13's Android fork of this project. Its touch controls, launcher and Gradle
setup are not used here: this port uses the touch controls the other platforms share.

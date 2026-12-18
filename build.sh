#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# One command per platform (README.md "Building"):
#
#   ./build.sh mac                    Red Alert 2 for the Mac:                   build/mac/RA2.app
#   ./build.sh mac-one                Red Alert 2 + Yuri's Revenge for the Mac:  build/mac/RA2YR.app
#   ./build.sh ios [simulator|device] the iPhone/iPad app, both games:           build/ios-<platform>/RA2YR.app
#   ./build.sh ios [simulator|device] --ra2   Red Alert 2 alone:                 build/ios-<platform>/RA2.app
#   ./build.sh windows                Red Alert 2 for Windows (x86_64):          build/windows/RA2Native.exe
#   ./build.sh yr-windows             Yuri's Revenge for Windows (x86_64):       build/windows/YRNative.exe
#   ./build.sh windows-one            both games for Windows:                    build/windows-one/RA2/RA2.exe
#   ./build.sh linux                  Red Alert 2 for Linux (x86_64):            build/linux/ra2-native
#   ./build.sh linux-one              both games for Linux (x86_64):             build/linux-one/ra2yr-native
#   ./build.sh android                both games for Android (arm64):            build/android-one/RA2YR.apk
#   ./build.sh android --ra2          Red Alert 2 for Android (arm64):           build/android/RA2.apk
#   ./build.sh all                    mac, mac-one, ios simulator, windows, yr-windows and windows-one in turn
#
# Each configures its own build folder (Release), builds the game, packages it and prints the result's path.
# Rerunning only rebuilds what changed. Extra arguments after the platform go to CMake's configure step;
# RA2_BUILD_DIR picks another build folder. Nothing is downloaded or installed, and no game file is read or
# bundled: the apps ask for the player's installed game at run time.
#
# The Windows targets (windows, yr-windows, windows-one) also run on a Windows PC under Git Bash or MSYS2, with
# llvm-mingw's Windows release (llvm-mingw-20261020-ucrt-x86_64) and the SDL source named by RA2_LLVM_MINGW and
# RA2_SDL_SOURCE, and CMake, Ninja and Python 3 on PATH (README "Building on a Windows PC").
#
# Prerequisites: a Mac on Apple silicon; Xcode (the command line tools are enough for mac), CMake 3.24+, Ninja,
# Python 3 (brew install cmake ninja); for every build the
# llvm-mingw 20261020 macOS release extracted (its Win32 headers are read at build time, never copied):
# RA2_LLVM_MINGW=<folder>, or extracted under toolchains/; the SDL 3.4.2 source: RA2_SDL_SOURCE=<folder>,
# or toolchains/SDL3-3.4.2.tar.gz (SHA-256 checked) or an extracted toolchains/SDL3-3.4.2/ (the Mac builds: RA2_MAC_MIN,
# default 13.0, the minimum macOS; RA2_MAC_SDL=system for Homebrew's SDL3 instead, brew install sdl3).
#
# The Linux target (lane L1) builds on x86_64 Linux: clang, lld, CMake 3.24+, Ninja, Python 3 and the distribution's
# SDL3 (with its CMake package) installed, and llvm-mingw's Linux release (llvm-mingw-20261020-ucrt-ubuntu-22.04-x86_64)
# extracted as above for its Win32 headers.
#
# The Android target (lane A1; docs/ANDROID.md) builds on the Mac: the Android SDK (ANDROID_HOME, default
# ~/Library/Android/sdk) with an NDK (ANDROID_NDK_HOME, default the newest under the SDK's ndk/), a JDK 17 or later
# (JAVA_HOME, default Android Studio's) and Gradle 9 (RA2_GRADLE, default gradle on PATH or toolchains/gradle-*/);
# Gradle fetches the Android Gradle Plugin from Google's Maven repository on its first run.
set -euo pipefail
root=$(cd "$(dirname "$0")" && pwd)
cd "$root"
LLVM_MINGW_RELEASE=llvm-mingw-20261020-ucrt-macos-universal
SDL_VERSION=3.4.2
SDL_SHA256=ef39a2e3f9a8a78296c40da701967dd1b0d0d6e267e483863ce70f8a03b4050c

die() { echo "build.sh: $*" >&2; exit 1; }
need() { command -v "$1" >/dev/null 2>&1 || die "$1 not found: $2"; }

windows_host() { case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) return 0 ;; esac; return 1; }

# The Linux target's compiler and linker: the plain names where they exist (the clang and lld
# metapackages put them on PATH), else the versioned packages a distribution installs (Ubuntu 26.04
# carries clang-21 and lld-21, and /usr/bin/clang only with the metapackage). Clang's MS mode is what
# the units' VC6 dialect needs, so a gcc-only machine cannot build them whatever this picks.
pick_cc() { for c in clang++ clang++-21 clang++-20 clang++-19; do command -v "$c" >/dev/null 2>&1 && { echo "$c"; return; }; done; echo clang++; }
pick_cxx_as_c() { local c=${1/clang++/clang}; command -v "$c" >/dev/null 2>&1 && echo "$c" || echo clang; }
pick_ld() { for l in ld.lld ld.lld-21 ld.lld-20 ld.lld-19; do command -v "$l" >/dev/null 2>&1 && { echo "$l"; return; }; done; echo ld.lld; }

# A folder as the native tools read it: C:/... under Git Bash or MSYS2 (pwd -W), else as it is.
native_dir() { (cd "$1" && if windows_host; then pwd -W; else pwd; fi); }

common_checks() {   # [windows]: the Windows targets, which also build on a Windows host
  if [[ "${1:-}" == windows ]] && windows_host; then
    need cmake "install CMake 3.24 or later and put it on PATH"
    need ninja "install Ninja and put it on PATH"
    command -v python3 >/dev/null 2>&1 || command -v python >/dev/null 2>&1 || die "Python 3 not found: put it on PATH"
    return
  fi
  [[ "$(uname -s)" == Darwin ]] || die "the ports build on macOS (the Windows targets also under Git Bash or MSYS2 on Windows)"
  need cmake "install CMake (brew install cmake)"
  need ninja "install Ninja (brew install ninja)"
  need python3 "install Python 3"
  need clang "install Xcode or its command line tools (xcode-select --install)"
}

llvm_mingw() {
  local d="${RA2_LLVM_MINGW:-}" release="$LLVM_MINGW_RELEASE"
  windows_host && release=llvm-mingw-20261020-ucrt-x86_64
  [[ "$(uname -s)" == Linux ]] && release=llvm-mingw-20261020-ucrt-ubuntu-22.04-x86_64
  if [[ -z "$d" ]]; then
    d=$(ls -d toolchains/llvm-mingw-*/"$release" toolchains/"$release" 2>/dev/null | head -1 || true)
  fi
  [[ -n "$d" && -d "$d/generic-w64-mingw32/include" ]] || die "llvm-mingw not found: extract $release (github.com/mstorsjo/llvm-mingw, release 20261020) and set RA2_LLVM_MINGW to its folder"
  native_dir "$d"
}

sdl_source() {
  local d="${RA2_SDL_SOURCE:-toolchains/SDL3-$SDL_VERSION}"
  if [[ ! -f "$d/CMakeLists.txt" ]]; then
    local tarball="toolchains/SDL3-$SDL_VERSION.tar.gz"
    [[ -f "$tarball" ]] || die "no SDL $SDL_VERSION source: put SDL3-$SDL_VERSION.tar.gz (SHA-256 $SDL_SHA256, from libsdl.org) in toolchains/ or set RA2_SDL_SOURCE"
    [[ "$( { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$tarball"; else sha256sum "$tarball"; fi; } | awk '{print $1}')" == "$SDL_SHA256" ]] || die "$tarball is not SDL $SDL_VERSION (SHA-256 differs)"
    tar -xzf "$tarball" -C toolchains
  fi
  native_dir "$d"
}

# The Mac builds (lane P98): SDL 3.4.2 built from source as a dylib (bundled into the app) with the game's deployment
# target, RA2_MAC_MIN (default 13.0), so the app runs on macOS 13 and later rather than only on the macOS the build Mac
# runs (Homebrew's bottle and the compiler's default follow it). RA2_MAC_SDL=system keeps the installed SDL3 package
# (Homebrew's; the app then needs the build Mac's macOS or later).
mac_sdl_options() {
  if [[ "${RA2_MAC_SDL:-source}" == system ]]; then
    if ! { command -v brew >/dev/null 2>&1 && brew --prefix sdl3 >/dev/null 2>&1; }; then
      [[ -n "${SDL3_DIR:-}" ]] || die "SDL3 not found: brew install sdl3 (or set SDL3_DIR to an SDL3 CMake package)"
    fi
    sdl_opts=(-DRA2_SDL_SOURCE=)
  else
    local sdl; sdl=$(sdl_source)
    sdl_opts=(-DRA2_SDL_SOURCE="$sdl" -DCMAKE_OSX_DEPLOYMENT_TARGET="${RA2_MAC_MIN:-13.0}")
  fi
}

# The combined app's launcher assets (lane P106: fonts and stb_truetype.h) are vendored (vendor/launcher-assets);
# RA2_LAUNCHER_ASSETS may name another folder with the same pinned files (yr/combined.cmake checks them).
launcher_opts=()
if [[ -n "${RA2_LAUNCHER_ASSETS:-}" ]]; then launcher_opts=(-DRA2_LAUNCHER_ASSETS="$(native_dir "$RA2_LAUNCHER_ASSETS")"); fi

build_mac() {
  common_checks
  local sdl_opts; mac_sdl_options
  local mingw; mingw=$(llvm_mingw)
  local b="${RA2_BUILD_DIR:-build/mac}"
  RA2_LLVM_MINGW="$mingw" cmake -S . -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release "${sdl_opts[@]}" "$@"
  RA2_LLVM_MINGW="$mingw" cmake --build "$b" --target ra2-native
  RA2_APP_ID="${RA2_APP_ID:-io.github.ra2native.RA2Modern}" sh packaging/make_app.sh "$b/ra2-native" "$b"
  echo "Built: $b/RA2.app"
}

build_mac_one() {
  # Both games (yr/combined.cmake): the thin host ra2yr-native with the engine bundles ra2-engine.so (Red Alert 2 from
  # the rebuild) and yr-engine.so (Yuri's Revenge from vendor/ra2-decomp), packaged as RA2YR.app.
  common_checks
  local sdl_opts; mac_sdl_options
  local mingw; mingw=$(llvm_mingw)
  local b="${RA2_BUILD_DIR:-build/mac}"
  RA2_LLVM_MINGW="$mingw" cmake -S . -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DRA2_NATIVE_YR=ON \
        -DRA2_NATIVE_COMBINED=ON "${sdl_opts[@]}" ${launcher_opts[@]+"${launcher_opts[@]}"} "$@"
  RA2_LLVM_MINGW="$mingw" cmake --build "$b" --target ra2yr-native ra2-engine yr-engine
  sh packaging/make_app.sh --one-game "$b/ra2yr-native" "$b"
  echo "Built: $b/RA2YR.app"
}

build_ios() {
  common_checks
  local platform="${1:-simulator}"
  if [[ $# -gt 0 ]]; then shift; fi
  # The default: both games in one executable (yr/combined.cmake ra2yr-one, RA2YR.app); --ra2: Red Alert 2 alone.
  local one=1
  if [[ "${1:-}" == --ra2 ]]; then one=0; shift; fi
  if [[ "${1:-}" == --one ]]; then shift; fi
  local sdk
  case "$platform" in
    simulator) sdk=iphonesimulator ;;
    device) sdk=iphoneos ;;
    *) die "ios takes simulator or device" ;;
  esac
  export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
  local mingw; mingw=$(llvm_mingw)
  local sdl; sdl=$(sdl_source)
  local b="${RA2_BUILD_DIR:-build/ios-$platform}"
  local opt="${RA2_IOS_OPT--O2}"
  local game_opts=()
  [[ $one == 1 ]] && game_opts=(-DRA2_NATIVE_YR=ON -DRA2_NATIVE_COMBINED=ON -DRA2_NATIVE_ONE_EXECUTABLE=ON)
  RA2_LLVM_MINGW="$mingw" cmake -S . -B "$b" -G Ninja -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$sdk" \
        -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET="${RA2_IOS_MIN:-17.0}" -DRA2_SDL_SOURCE="$sdl" \
        -DCMAKE_C_FLAGS="$opt" -DCMAKE_CXX_FLAGS="$opt" -DCMAKE_OBJCXX_FLAGS="$opt" ${game_opts[@]+"${game_opts[@]}"} \
        ${launcher_opts[@]+"${launcher_opts[@]}"} "$@"
  local target=ra2-native exe=RA2 bundle_id=io.github.ra2native.RA2Single
  if [[ $one == 1 ]]; then
    target=ra2yr-one exe=RA2YR
    bundle_id=$(sed -n 's/^RA2_ONE_BUNDLE_ID:STRING=//p' "$b/CMakeCache.txt")
  fi
  RA2_LLVM_MINGW="$mingw" cmake --build "$b" --target "$target"
  local app="$b/$exe.app"
  if [[ "$platform" == simulator ]]; then
    codesign --force --sign - --timestamp=none "$app"
  elif [[ -n "${RA2_IOS_TEAM:-}" ]]; then
    # Your team id and a development profile Xcode has already made for the bundle id (the team wildcard profile
    # covers io.github.ra2native.RA2Single; RA2YR.app has the old app's id unless RA2_ONE_BUNDLE_ID names another);
    # the team id comes from the environment, never from Git.
    python3 -I packaging/ios_sign.py "$app" --team "$RA2_IOS_TEAM" ${RA2_IOS_PROFILE:+--profile "$RA2_IOS_PROFILE"}
  else
    echo "build.sh: device app left unsigned (set RA2_IOS_TEAM to sign it with your development profile)"
  fi
  python3 -I packaging/audit_ios_bundle.py "$app" --executable "$exe" --bundle-id "$bundle_id"
  echo "Built: $app"
}

# The Windows builds (cmake/llvm-mingw-x86_64.cmake): cross-compiled here with llvm-mingw, SDL3 built from source.
# windows and yr-windows share build/windows (SDL linked statically: each .exe is self-contained); windows-one has its
# own folder (one SDL3.dll shared by the thin host and the two engine DLLs).
windows_configure() {   # <build folder> <mingw> [CMake options]
  local b="$1" mingw="$2"; shift 2
  local sdl; sdl=$(sdl_source)
  if windows_host; then
    # The build's tools run llvm-mingw's clang++, llvm-nm and llvm-cxxfilt (tools/host_tools.py) from its bin.
    PATH="$(cd "$mingw/bin" && pwd):$PATH"; export PATH
  fi
  RA2_LLVM_MINGW="$mingw" cmake -S . -B "$b" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$(native_dir "$root/cmake")/llvm-mingw-x86_64.cmake" \
        -DRA2_LLVM_MINGW="$mingw" -DRA2_SDL_SOURCE="$sdl" ${launcher_opts[@]+"${launcher_opts[@]}"} "$@"
}

build_windows() {
  local b="${RA2_BUILD_DIR:-build/windows}"
  common_checks windows; local mingw; mingw=$(llvm_mingw)
  windows_configure "$b" "$mingw" "$@"
  RA2_LLVM_MINGW="$mingw" cmake --build "$b" --target RA2Native ra2-native   # ra2-native.exe: the console build
  echo "Built: $b/RA2Native.exe (self-contained: copy it to the Windows PC on its own)"
}

build_yr_windows() {
  local b="${RA2_BUILD_DIR:-build/windows}"
  common_checks windows; local mingw; mingw=$(llvm_mingw)
  windows_configure "$b" "$mingw" -DRA2_NATIVE_YR=ON "$@"
  RA2_LLVM_MINGW="$mingw" cmake --build "$b" --target YRNative yr-native
  echo "Built: $b/YRNative.exe (self-contained: copy it to the Windows PC on its own)"
}

build_windows_one() {
  # The thin host RA2.exe (target RA2YRNative) loads ra2-engine.dll or yr-engine.dll from its own folder; all three
  # share SDL3.dll. ra2yr-native.exe is the console host the Wine tests run. RA2/ holds only what a PC needs, with the
  # licence and source notices (packaging/notices.sh) in RA2/licenses.
  local b="${RA2_BUILD_DIR:-build/windows-one}"
  common_checks windows; local mingw; mingw=$(llvm_mingw)
  windows_configure "$b" "$mingw" -DRA2_NATIVE_YR=ON -DRA2_NATIVE_COMBINED=ON "$@"
  RA2_LLVM_MINGW="$mingw" cmake --build "$b" --target RA2YRNative ra2yr-native ra2-engine yr-engine
  local pkg="$b/RA2" f
  /bin/rm -rf "$pkg" "$b/RA2YRNative"; mkdir -p "$pkg"
  for f in RA2.exe ra2-engine.dll yr-engine.dll SDL3.dll; do
    [[ -f "$b/$f" ]] || die "$b/$f was not built"
    /bin/cp -f "$b/$f" "$pkg/$f"
  done
  sh packaging/notices.sh "$pkg/licenses" "$(sdl_source)/LICENSE.txt" --windows-runtime "$mingw/LICENSE.TXT"
  echo "Built: $pkg (RA2.exe, ra2-engine.dll, yr-engine.dll, SDL3.dll, licenses/: copy the folder to the Windows PC)"
}

# The x86_64 Linux build (lane L1; cmake/linux.cmake): clang with lld, the installed SDL3, the console executable
# ra2-native (no package yet).
build_linux() {
  [[ "$(uname -s)" == Linux ]] || die "the linux target builds on Linux"
  need cmake "install CMake 3.24 or later"
  need ninja "install Ninja and put it on PATH"
  need python3 "install Python 3"
  need "$(pick_cc)" "install clang with libc++ (sudo apt install clang libc++-dev libc++abi-dev)"
  need "$(pick_ld)" "install lld (sudo apt install lld)"
  local mingw; mingw=$(llvm_mingw)
  local b="${RA2_BUILD_DIR:-build/linux}"
  local cxx c; cxx=$(pick_cc); c=$(pick_cxx_as_c "$cxx")
  # -stdlib=libc++ belongs on the command line, not only in the top-level CMakeLists: CMake's own
  # compiler check runs inside project(), before that file's add_compile_options, so a machine with
  # libc++ but no libstdc++ headers (a clang-only install, which is what docs/PLAYING.md's Linux
  # instructions produce) fails at "cannot find -lstdc++" before the build starts.
  RA2_LLVM_MINGW="$mingw" cmake -S . -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DRA2_LLVM_MINGW="$mingw" \
        -DCMAKE_C_COMPILER="$c" -DCMAKE_CXX_COMPILER="$cxx" -DCMAKE_ASM_COMPILER="$c" \
        -DCMAKE_CXX_FLAGS="-stdlib=libc++" -DCMAKE_EXE_LINKER_FLAGS="-stdlib=libc++ -fuse-ld=lld" "$@"
  RA2_LLVM_MINGW="$mingw" cmake --build "$b" --target ra2-native
  echo "Built: $b/ra2-native"
}

# Both games for Linux (lane L8; yr/combined.cmake): the thin host ra2yr-native with the engines ra2-engine.so and
# yr-engine.so beside it (no package yet).
build_linux_one() {
  [[ "$(uname -s)" == Linux ]] || die "the linux-one target builds on Linux"
  need cmake "install CMake 3.24 or later"
  need ninja "install Ninja and put it on PATH"
  need python3 "install Python 3"
  need "$(pick_cc)" "install clang with libc++ (sudo apt install clang libc++-dev libc++abi-dev)"
  need "$(pick_ld)" "install lld (sudo apt install lld)"
  local mingw; mingw=$(llvm_mingw)
  local b="${RA2_BUILD_DIR:-build/linux-one}"
  local cxx c; cxx=$(pick_cc); c=$(pick_cxx_as_c "$cxx")
  # The same compilers and libc++ flags as build_linux (see there).
  RA2_LLVM_MINGW="$mingw" cmake -S . -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DRA2_LLVM_MINGW="$mingw" \
        -DCMAKE_C_COMPILER="$c" -DCMAKE_CXX_COMPILER="$cxx" -DCMAKE_ASM_COMPILER="$c" \
        -DCMAKE_CXX_FLAGS="-stdlib=libc++" -DCMAKE_EXE_LINKER_FLAGS="-stdlib=libc++ -fuse-ld=lld" \
        -DRA2_NATIVE_YR=ON -DRA2_NATIVE_COMBINED=ON "$@"
  RA2_LLVM_MINGW="$mingw" cmake --build "$b" --target ra2yr-native ra2-engine yr-engine
  echo "Built: $b/ra2yr-native (ra2-engine.so, yr-engine.so beside it)"
}

# Android (lane A1): the game built with CMake and the NDK as libmain.so (the Linux build's sources on bionic, arm64),
# then the app around it with Gradle (android/: SDL's Java activity, read from the SDL source).
build_android() {
  common_checks
  local one=1
  if [[ "${1:-}" == --ra2 ]]; then one=0; shift; fi
  local sdk="${ANDROID_HOME:-$HOME/Library/Android/sdk}"
  [[ -d "$sdk" ]] || die "no Android SDK at $sdk (install Android Studio, or set ANDROID_HOME)"
  local ndk="${ANDROID_NDK_HOME:-}"
  if [[ -z "$ndk" ]]; then ndk=$(ls -d "$sdk"/ndk/* 2>/dev/null | sort -V | tail -1 || true); fi
  [[ -f "$ndk/build/cmake/android.toolchain.cmake" ]] || die "no Android NDK (install one with Android Studio's SDK Manager, or set ANDROID_NDK_HOME)"
  local java="${JAVA_HOME:-}"
  for j in "$HOME/Applications/Android Studio.app/Contents/jbr/Contents/Home" "/Applications/Android Studio.app/Contents/jbr/Contents/Home"; do
    [[ -n "$java" || ! -x "$j/bin/java" ]] || java="$j"
  done
  [[ -n "$java" ]] || die "no JDK: set JAVA_HOME (Android Studio's own, Contents/jbr/Contents/Home, will do)"
  local gradle="${RA2_GRADLE:-}"
  if [[ -z "$gradle" ]]; then
    if command -v gradle >/dev/null 2>&1; then gradle=gradle
    else gradle=$(ls -d toolchains/gradle-9*/bin/gradle 2>/dev/null | sort -V | tail -1 || true); fi
  fi
  [[ -n "$gradle" ]] || die "no Gradle 9: put it on PATH, set RA2_GRADLE, or extract gradle-9.x-bin.zip (services.gradle.org) under toolchains/"
  local mingw; mingw=$(llvm_mingw)
  local sdl; sdl=$(sdl_source)
  local b api="${RA2_ANDROID_API:-28}" name target
  local -a game_args=()
  if [[ $one == 1 ]]; then
    # Both games (lane A1, as linux-one): the thin host libmain.so with the launcher, the engines libra2-engine.so and
    # libyr-engine.so it loads, and the one libSDL3.so the three share.
    b="${RA2_BUILD_DIR:-build/android-one}" name=RA2YR target=ra2yr-native
    game_args=(-DRA2_NATIVE_YR=ON -DRA2_NATIVE_COMBINED=ON)
  else
    b="${RA2_BUILD_DIR:-build/android}" name=RA2 target=ra2-native
  fi
  RA2_LLVM_MINGW="$mingw" cmake -S . -B "$b" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM="android-$api" -DANDROID_STL=c++_shared -DCMAKE_BUILD_TYPE=Release \
        -DRA2_SDL_SOURCE="$sdl" -DRA2_LLVM_MINGW="$mingw" ${game_args[@]+"${game_args[@]}"} "$@"
  RA2_LLVM_MINGW="$mingw" cmake --build "$b" --target "$target"
  # The app's libraries: the game (its debug information left out; its symbols kept, for crash reports) and the
  # NDK's libc++. The launcher icon from packaging/icon (no image in android/).
  local tc; tc=$(ls -d "$ndk"/toolchains/llvm/prebuilt/* | head -1)
  local libs="$b/apk-libs/arm64-v8a" res="$b/apk-res"
  rm -rf "$libs"
  mkdir -p "$libs"
  "$tc/bin/llvm-strip" --strip-debug -o "$libs/libmain.so" "$b/libmain.so"
  if [[ $one == 1 ]]; then
    "$tc/bin/llvm-strip" --strip-debug -o "$libs/libra2-engine.so" "$b/libra2-engine.so"
    "$tc/bin/llvm-strip" --strip-debug -o "$libs/libyr-engine.so" "$b/libyr-engine.so"
    "$tc/bin/llvm-strip" --strip-unneeded -o "$libs/libSDL3.so" "$b/sdl3/libSDL3.so"
  fi
  "$tc/bin/llvm-strip" --strip-unneeded -o "$libs/libc++_shared.so" "$tc/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so"
  local d
  for d in mdpi:48 hdpi:72 xhdpi:96 xxhdpi:144 xxxhdpi:192; do
    mkdir -p "$res/mipmap-${d%%:*}"
    sips -z "${d##*:}" "${d##*:}" packaging/icon/ra2-ios.png --out "$res/mipmap-${d%%:*}/ic_launcher.png" >/dev/null
  done
  local version; version=$(sed -n 's/^project(redalert2_modern VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
  (cd android && JAVA_HOME="$java" ANDROID_HOME="$sdk" "$gradle" --quiet assembleRelease \
      "-Pra2.nativeLibs=$root/$b/apk-libs" "-Pra2.res=$root/$b/apk-res" "-Pra2.sdlSource=$sdl" "-Pra2.versionName=$version")
  cp android/app/build/outputs/apk/release/app-release.apk "$b/$name.apk"
  echo "Built: $b/$name.apk"
}

what="${1:-}"
if [[ $# -gt 0 ]]; then shift; fi
case "$what" in
  mac) build_mac "$@" ;;
  mac-one) build_mac_one "$@" ;;
  windows) build_windows "$@" ;;
  yr-windows) build_yr_windows "$@" ;;
  windows-one) build_windows_one "$@" ;;
  linux) build_linux "$@" ;;
  linux-one) build_linux_one "$@" ;;
  android) build_android "$@" ;;
  all) build_mac; build_mac_one; build_ios simulator; build_windows; build_yr_windows; build_windows_one ;;
  ios) build_ios "$@" ;;
  *) sed -n '3,14p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 64 ;;
esac

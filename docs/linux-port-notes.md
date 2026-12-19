# Native x86_64 Linux build (lanes L1-L8)

<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

Status (2026-12-15, on 0.1.5): the Linux build is built and tested by contributors. The maintainer has not tested it.
`./build.sh linux` (Red Alert 2) and `./build.sh linux-one` (both games behind the one-game host) build and link on
x86_64 Linux, and both games reach their main menus with the Steam game files.

On a CachyOS desktop (a 1920x1080 display at 1x), every `ra2-quick` and `ra2-main` check passes or skips: 22 of 24
and 25 of 28 pass. The two routes that need the install's own saves skip (Steam's copy has none), and so do the three
touch-crossing routes. `ra2-main-lan-pair` passes with `RA2_LAN_PAIR_PORT` set to a port the firewall allows. The
branch has 163 checks. The last full run (2026-12-11, before the rebase) had 14 failures. Two of them pass now, and
the other 12 (the Yuri's Revenge and one-game rows) were run again on 0.1.5: 4 pass and 8 still fail (Known issues,
below).

Saves (with the 0.1.2 Mac and Windows builds): Red Alert 2 saves went both ways between Linux and Windows 11, Windows
under Wine, and the Mac. Yuri's Revenge saves went both ways between Linux and the Mac. Yuri's Revenge saves between
Linux and Windows have not been tried. Saves made by the original game (Steam's game.exe on Windows) load on Linux and
save again (`ra2-native-original`, `ra2-native-resave`, run with such a save in the game folder). The Mac and Windows
paths are meant to be unchanged: the link and data tools' Mac and Windows outputs were compared byte for byte before
and after, but the Mac and Windows targets have not been rebuilt with these changes.

## Building

Checked on CachyOS (Arch based) with clang 23.1.7, lld, CMake 4.5.1 and the system SDL3 (3.4.22). aquasock's port
built on Ubuntu 26.04 with its packages (their README, github.com/aquasock/redalert2-modern):

```
sudo pacman --sync clang lld libc++ cmake ninja python sdl3                  # Arch, CachyOS
sudo apt install cmake ninja-build python3 clang lld libc++-dev libc++abi-dev libunwind-dev libsdl3-dev   # Ubuntu
```

Ubuntu's clang has no unversioned `clang++` link without the metapackage: `build.sh linux` picks `clang++`, else
`clang++-21` down to `clang++-19` (and the matching `ld.lld`), and the save-layout tools look for `clang++-21` down to
`clang++-18` (`tools/original_layouts.py`).

- **libc++ is required**. The units are built in clang's MS mode with a 16-bit
  `wchar_t`, and libstdc++ cannot work with that: it specializes for `wchar_t` and `unsigned short`, which are one
  type here, and needs `char16_t`, which MS mode turns off. Everything (units, port, host, glue) compiles and links
  against libc++.
- The llvm-mingw 20261020 Linux release (`llvm-mingw-20261020-ucrt-ubuntu-22.04-x86_64`) at `RA2_LLVM_MINGW` or
  under `toolchains/`, for the Win32 and DirectX headers, as on the other platforms.
- Ninja, Python 3, and `llvm-nm`/`llvm-cxxfilt` (the GNU `c++filt` does not demangle the Mach-O spelling the tools
  use; `tools/host_tools.py` prefers the LLVM ones).
- A shell with no `XDG_RUNTIME_DIR` (SSH) needs `XDG_RUNTIME_DIR=/run/user/$(id -u)`, or SDL finds no display or
  audio.

```
./build.sh linux        # build/linux/ra2-native
./build.sh linux-one    # build/linux-one/ra2yr-native with ra2-engine.so and yr-engine.so
build/linux/ra2-native --data-dir <your game folder> --run-to=menu --run-seconds=60 --write-dir=<scratch>
```

Settings, saves and the log go to the XDG folders: `~/.config/RA2Native`, `~/.local/share/RA2Native`,
`~/.local/state/RA2Native`. The game folder is the one `docs/PLAYING.md` section 1 describes. Its `BINKW32.DLL` is
needed for the movies: without it the game runs and the movies stay black. Playing it is `docs/PLAYING.md` section 7.

**Automated runs** set `RA2_NATIVE_IGNORE_FOCUS=1` (every test harness does): the host then ignores the desktop's
focus reports. Without it, a window that never gets the focus (a script, SSH, a second game window on a busy desktop)
leaves the game inactive, and the start-up waits as a Windows program's does. `--run-to` runs also need
`SDL_AUDIO_DRIVER=dummy` where no sound server answers.

**The played checks and the Steam copy.** The routes' clicks are game pixels at 1024x768, the size in the RA2.INI of
the install they were written against. Steam's RA2.INI says 640x480, so on Linux the checks read
`build/linux/test-data` instead: links to `RB_DATA_DIR`'s files with RA2.INI and RA2MD.INI at `RB_TEST_SCREEN`
(default 1024x768), made at configure time by `ra2/tools/ra2_test_data.py` (lane L9). The install is never written.

## How Linux fits the existing build

- **Like the Mac for types, like Windows for names.** Linux x86_64 is LP64, so the units compile with the Mac's flags
  less `-arch arm64` (`ra2/tools/ra2_probe.py --target linux`, plus `-stdlib=libc++`, `-fno-strict-return` and the
  forced `platform/linux/dialect_linux.hpp`, below). ELF names have no leading
  underscore, as COFF has none, so the Windows paths that drop one underscore (`coff_asm_labels.py`, `yr_coff.py`,
  `ra2_windows_coff_sources`) apply as they are. C++ mangling is Itanium (LP64 `l`/`m`), so the Win64 spelling swap in
  `link_closure.py` now has its own switch and stays Windows-only.
- **Link closure** (`tools/link_closure.py --target linux`): system names from the ELF shared libraries' default
  version exports (glibc, libc++, libc++abi, libgcc_s, zlib, SDL3), the startup files, `libc_nonshared.a` and the
  sanitizer runtimes found through `--cxx`, and lld's own names (`__start_`/`__stop_` for any section). Aliases are
  written as `--defsym=alias=target` lines, passed with `-Wl,@alias_list.txt` (CMake's `LINKER:@` form lets clang
  read the file itself, and it rejects the lines). Linking uses lld with `--allow-multiple-definition` in place of
  `weaken_duplicates.py`, as the Windows build does. 63 traps for Red Alert 2 and 85 for Yuri's Revenge: online
  (WOL), assembler, test and editor names, as on the other platforms.
- **Data binding** (`ra2_data.py`, `ra2_aliases.py`, `yr_data.py`, `yr_aliases.py`): ELF names are read in the Mach-O
  spelling (one underscore added), so every downstream file is the same as the Mac's.
- **Deferred initialisers** (`yr/tools/defer_initializers.py`): each unit object's `.init_array` (and `.ctors`) is
  renamed to the section named by `--section` less its leading underscores (`rb_init_func`, `yr_init_func`,
  `ra2e_init`, `yre_init`), with type SHT_PROGBITS and SHF_GNU_RETAIN; the new name goes at the end of a copy of the
  name table (clang shares it with the symbol names, so it cannot be written in place; `llvm-objcopy
  --rename-section` keeps the INIT_ARRAY type). The glue walks `__start_<name>`..`__stop_<name>` in link order.
  Priority-ordered `.init_array.N` sections are left to the loader with a warning (no unit uses `init_priority`).
- **Save layouts** (`tools/original_layouts.py --target linux`): the host is the native side (`linux64`). No record
  holds a type whose size differs between arm64 macOS and x86_64 Linux (`long double`, `va_list`, `mbstate_t`,
  `FILE`, `jmp_buf`, pthread types), so the offsets are expected to equal the Mac's; this has not been checked against
  a Mac build.
- **Headers**: `platform/linux/dialect_linux.hpp` is force-included first, as `dialect_win.hpp` is on Windows (lane
  L10, aquasock's approach): `__GNUC_GNU_INLINE__` for glibc, and mingw's `_Interlocked*64` and `_bittest*64` marked
  defined (clang's builtins take a `long` int64_t on Linux). `prelude.hpp` accepts x86_64 Linux; `yr_prelude.h`
  leaves `off64_t`, `wint_t` and `mm_malloc.h` to glibc (`mm_malloc.h` must come after the prelude's `wchar_t`);
  `yr_sdk.py` still removes `_rotl64`/`_rotr64` from winnt.h and Winsock's `select`, which no macro can reach;
  `linux_char_traits.hpp` supplies the `char_traits<unsigned short>` libc++ removed, as the Windows build does. `yr_units.py` also writes each header under the exact spelling an
  `#include` asks for (Linux file names are case-sensitive; on the Mac and Windows this writes nothing).
- **OS seams**: `port/src/os_linux.cpp` (clocks, thread ids, `statfs` and `/proc/self/mounts`, `sysinfo`,
  `REG_RIP`/`REG_RBP`) and `platform/linux/host_linux.cpp` (`/proc/self/exe`, XDG folders, fork/exec for the crash
  report and relaunch, `xdg-open`). `original_save.cpp` finds the image with `dl_iterate_phdr`; `wsock32.cpp` sets
  no `sin_len`; `mod_import.cpp` unpacks mods with zlib as the Mac does; the window icon comes from game.exe as on
  Windows.
- **One-game host** (`yr/combined/one_game.cpp`): each engine `.so` is copied into an anonymous memory file
  (`memfd_create`) and opened with `dlopen("/proc/self/fd/<n>")`, so each start gets fresh data and nothing is written
  to disk. The descriptor stays open: glibc also matches a loaded object by its path text, and a reused descriptor
  number returned the ended engine. Without `memfd_create` (ENOSYS) the copy goes into a private `mkdtemp` folder with
  `O_EXCL | O_NOFOLLOW`. An engine's `DT_FINI_ARRAY`/`DT_FINI` run when it ends. The single-binary `ra2yr-one` is not
  offered on Linux (no ELF `ld -r` that hides names, and no `__cxa_finalize_ranges` in glibc). gdb cannot read an
  engine loaded from a memfd; force the fallback to debug.

## Touch screens (lane L13)

The iPad's touch controls (`platform/sdl/touch.cpp`'s gestures: tap, hold, two-finger tap and pan, pinch zoom,
the sidebar swipe; and the toolbar `host.cpp` draws itself, since the glass toolbar, Skip and Keys capsules are
UIKit) work on a Linux touch screen, a direct touch device in SDL's terms (`SDL_TOUCH_DEVICE_DIRECT`; a touchpad is
not one). They come on at the screen's first touch, not at start, as most Linux touch screens are a laptop's used
with a mouse as well: who never touches it keeps the desktop's window. A screen found at start is logged (`host:
touch screen <name>: the touch controls come on at its first touch`), the first touch too (`host: touch controls on:
a touch from the touch screen <name>`); one plugged in later is found by its first touch. Turned on this way the
mouse stays the pointer: the game's cursor is not hidden, the Keys controls are not shown (SDL has no on-screen
keyboard on a Linux desktop and text input stays on for the keyboard; a desktop's own on-screen keyboard follows its
own settings), and the Enhancements page keeps the desktop's Fullscreen row and wording. While a finger is down the
mouse's events are dropped as that finger's: X11 also sends a grabbed (full screen) window the pointer events it
emulates from a touch, without the flag SDL drops them by. On a Steam Deck (SDL's `SteamDeck` hint, set by Steam) or
a Wayland seat without a keyboard SDL has an on-screen keyboard, so the touch controls are on from the start, Keys
included, as on iOS. `RA2_NATIVE_TOUCH_UI=1` or `0` still decides alone. Checked by `ra2-main-touch-auto` and
`ra2-main-touch-auto-off` (scripted fingers stand in for a touch screen under Xvfb); not yet on touch hardware.

## Known issues

Six Yuri's Revenge checks listed here before (`yr-native-skirmish-smoke`, `yr-native-zoom-abort`,
`yr-native-skirmish-score`, `yr-native-controls`, `yr-native-map-zoom`, `yr-native-interface-size`) were not Linux
faults: their scripted clicks are at 800x600 positions, and they ran at whatever size the install's RA2MD.INI set (a
1024x768 install gave the same failures on Linux and on the Mac). Each now writes `ScreenWidth=800`,
`ScreenHeight=600` into its own write folder's RA2MD.INI, and they pass on Linux with a 1024x768 install (Ubuntu
26.04 in Docker, x86_64 under emulation, Xvfb). Under emulation `yr-native-zoom-abort` sometimes reached the main
menu only after 65 s of its 70 (every frame is dumped); with `--seconds 160` it passed (6 dialogs shown).

- `yr-native-lan-lobby`, `yr-native-lan-pair`: the second game never lists the host's game. The test machine's
  firewall (ufw) drops the default ports, and these scripts have neither the firewall skip nor the
  `RA2_LAN_PAIR_PORT` setting that `tests/lan_pair.py` has. Giving them both is a follow-up. (Under emulation in
  Docker the two games do hear each other, but the lobby never stays idle long enough for the scripts' `s2` clicks,
  so the emulated run tells nothing here.)

## Not done yet

- A full run of the 163 checks on 0.1.5 (the last was on 0.1.4), and the AddressSanitizer and UBSan builds.
- Yuri's Revenge saves between Linux and Windows, and LAN games between Linux and the Mac or Windows.
- Rebuilding the Mac, iOS and Windows targets with these changes.
- Packaging (no AppImage or Flatpak). aquasock has offered a Linux tarball as a follow-up pull request.

## Prior art

- aquasock/redalert2-modern (GPL-3.0-or-later): a parallel native Linux port of this tree, combined into this branch.
  Their commits on this branch: the desktop-sized window (bb264ec, later turned off: the game keeps its own modes and
  a picture that does not match the window is letterboxed), the save-layout tools on any distribution's
  clang (709c57a) and `build.sh linux` picking the machine's compiler and linker (4cc95f5). Taken from their port as
  well: the forced dialect header (lane L10), the `platform/linux/` layout and the Ubuntu build notes above. Left
  out: their `_aligned_malloc` (`yr_prelude.h` reads `mm_malloc.h` in its POSIX branch, which needs none) and their
  `char_traits` for `std::basic_string<WCHAR>` in `storage.cpp` (`linux_char_traits.hpp` already supplies
  `char_traits<unsigned short>`).
- sp00nznet/redalert2-recomp: native Linux Red Alert 2 and Yuri's Revenge by static recompilation of game.exe and
  gamemd.exe to C (32-bit, SDL2), with Win32 calls from pcrecomp's `runtime/win32hle` (MIT). A behaviour reference.
- Vanilla Conquer (Tiberian Dawn and Red Alert 1): a native 64-bit Linux build; `cmake/Compilers.cmake`,
  `common/paths_posix.cpp`.
- GeneralsX and fighter19's Zero Hour port: their own small `windows.h` instead of the mingw headers, a fallback if the
  mingw and glibc clashes come back.
- TheSuperHackers/GeneralsGameCode PR #3732: a 16-bit character type with its own `wcs*` functions, a fallback if
  libc++ with a 16-bit `wchar_t` stops working.
- OpenTS notes that 32-bit and 64-bit builds write saves and network packets at different pointer widths: the reason
  to check saves and LAN across platforms above.

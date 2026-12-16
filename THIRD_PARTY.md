# Source and dependency provenance

This repository is GPL-3.0-or-later (`LICENSE`). Retain `LICENSE`, `vendor/ra2-rebuild/LICENSE.md` and every
notice below. It makes no new grant of rights in the original game: no game file, executable, extracted table
or other original data is stored here, and the apps read the player's own installation at run time.

## Where this repository's own text comes from

The port code is an initial import from **redalert2-decomp** (the Red Alert 2 matching decompilation and its
native ports; same owner, GPL-3.0-or-later), with no history carried over:

- branch `ports-on-rebuild` at commit `7c03cb9ab2` (lane P11, 2026-11-24): `native/rb` (here `ra2/`), the
  platform layer `native/platform` (here `platform/`), the port library `native/port/src` and `include`
  (here `port/`), `native/packaging` (here `packaging/`), the native tools the build uses (`native/tools`, here
  `tools/`), the pieces of the Yuri's Revenge port the RA2 build shares (`native/yr/tools`, `sdk`,
  `glue/yr_crt.cpp`, `data/original_save_types.txt`, here `yr/`), the feature tests the checks run
  (`native/tests`, here `tests/`), and `manifests/imports.json` and `manifests/rtti_classes.json` (import names
  and RTTI class/vtable names; no bytes);
- changes on import: paths for the new layout, the build reads `vendor/ra2-rebuild` instead of `git archive` and
  `symbols.tsv` instead of the 57 MB catalog, the target's section layout from `ra2/data/target_sections.tsv`
  instead of the target executable, the toolchain and SDL by variable, an SPDX line on each own file that had
  none, and a top-level `CMakeLists.txt` that builds the port library and SDL host itself (the branch linked them
  from a separate build). `docs/ra2-port-notes.md` is the branch's `native/rb/README.md`, unchanged
  below a short preface: its paths name the decompilation repository's layout.

Some of that text (the glue files in `ra2/glue/`, parts of `port/`) was carried from the decompilation's own
recovered source, which adopted text from the projects below with attribution; each such file keeps its notice.

## Vendored rebuild tree: `vendor/ra2-rebuild`

`src`, `include`, `LICENSE.md` and `manifests/adopted.csv` of redalert2-decomp (its exact tree, at the repository
root since its 2026-11-25 layout move; `rebuild/` before) at the commit in `vendor/ra2-rebuild/PIN` (main
commit `9503879be2`, 2026-12-02, every code function exact; lane P91; hashes here are those after redalert2-decomp's history rewrite of 2026-12-03), copied unchanged by `tools/update_rebuild.sh`; `symbols.tsv` is derived from its catalog
`manifests/catalog` (names and addresses). `tools/check_tree.py` fails when a vendored file differs from its PIN digest.

Most of the rebuild's text is adopted whole-file from **mischa85/RedAlert2** (`github.com/mischa85/RedAlert2`;
commits per file in `adopted.csv`). That project builds on the **TibSun reconstruction** (OpenTS-Developers/TibSun,
Electronic Arts source code released under the GPL), **ra2-decomp** (gibbo101/ra2-decomp) and, for the Westwood
Online headers, **electronicarts/CnC_Renegade**. The licence is GPL-3.0-or-later; Electronic Arts' GPL section 7
additional terms apply to the files that carry an Electronic Arts copyright line.

- `adopted.csv` indexes every adopted file: origin, origin commit, origin path and the SHA-256 of the file as
  adopted. Each adopted file keeps its own SPDX and copyright lines.
- `LICENSE.md` is mischa85's LICENSE.md: the GPL text plus Electronic Arts' section 7 terms the adopted files
  refer to. Those terms include that no right is granted to use Electronic Arts' trademarks.

The projects the rebuild draws on, for reference:

- **mischa85/RedAlert2**: a matching decompilation of the same RA2 1.006 game.exe; GPL-3.0-or-later with Electronic
  Arts' section 7 terms on files carrying an EA copyright line; its files carry ra2-decomp and OpenTS copyright
  lines.
- **TibSun reconstruction** (`OpenTS-Developers/TibSun`): GPL-3.0-or-later with Electronic Arts' section 7 terms
  (its `LICENSE.md`).
- **ra2-decomp** (`gibbo101/ra2-decomp`): game source GPL-3.0-or-later, Copyright 2026 ra2-decomp contributors, with
  Electronic Arts' section 7 terms on files carrying an EA copyright line (`COPYING.md`); its `data/` and tooling
  text MIT.
- **electronicarts/CnC_Renegade**: the Westwood Online API headers (`include/wolapi.h`, `wolapi_i.c` in the rebuild):
  Electronic Arts' GPL release, notice kept, marked modified.

Not used by this tree: the Generals `GameText.cpp` adoption (redalert2-decomp, 2026-11-23) is later than the
vendored commit and not in it; OpenSSL and LZO, which the decompilation's earlier native work linked, are not
linked here.

## Vendored Yuri's Revenge tree: `vendor/ra2-decomp` and `vendor/tibsun`

The Yuri's Revenge port (`yr/`) builds from the tree the decompilation repository pinned for it (`yr/` of
redalert2-decomp, here copied from its commit `a753f4febd` (ports lane P91, 2026-12-02; earlier `a500da135f` by P90, `c768a31a42` by P64) by `tools/update_yr_vendor.sh`, unchanged; each folder's
`PIN` holds the upstream commit, the redalert2-decomp commit and the SHA-256 of every file, and `tools/check_tree.py`
fails when a file differs):

- `vendor/ra2-decomp`: **ra2-decomp** (gibbo101/ra2-decomp) at commit `e6d7bf2bf5739863a9d14d08c6d606805f0934fc` (2026-12-02, "Match ListBoxHandler, the last unmatched
  function": every function matched or reconstructed; earlier `5d9f1c00ea`, `cb43f59e09`, `ac45ee9ec1`, `8719494727`),
  copied whole (`src/` with its `src/ra2asm/` MASM text, `include/`, `data/`, `COPYING.md`, `LICENSE`, `README.md`). Game source GPL-3.0-or-later,
  Copyright 2026 ra2-decomp contributors, with Electronic Arts' section 7 terms on files that carry Electronic Arts or
  OpenTS material (`COPYING.md`); its `data/` (the function map, manifest and names the YR tools read) MIT (`LICENSE`).
- `vendor/tibsun`: the **TibSun reconstruction** (OpenTS-Developers/TibSun) at commit
  `dbfbfbfaac40364ce7e1cd8fad7bcade5c6fb0d4` (ra2-decomp's pinned `TIBSUN_COMMIT`), headers only (`code/**/*.h`,
  `*.hh`), which ra2-decomp's build falls back on, with `LICENSE.md` and `README.md`: GPL-3.0-or-later with
  Electronic Arts' section 7 terms.

The YR port's own text (`yr/yr.cmake`, `yr/combined.cmake`, `yr/combined/`, `yr/fixups.json`, `yr/glue/`, `yr/data/`,
`yr/tools/`, `yr/tests/`, `docs/yr-port-notes.md`) is imported from redalert2-decomp's `native/yr` at the same
commit (same owner, GPL-3.0-or-later), paths changed for this layout and an SPDX line added where none was. Several
glue files carry text written from the decompilation's Red Alert 2 native tree (their comments name its
`native/link` files) and from the YR tree's own functions; each keeps its notice. `yr/data/globals.tsv` and
`member_aliases.tsv` are names and addresses of gamemd.exe, no bytes; the port reads the user's own `gamemd.exe` at
run time as it reads `game.exe`.

## Vendored archive library: `vendor/libarchive`

- `vendor/libarchive`: **libarchive** 3.8.11 (libarchive/libarchive), the library's C sources (`libarchive/*.c`,
  `*.h`) and `COPYING` from the release `libarchive-3.8.11.tar.xz` (SHA-256 in `PIN`), unchanged; no tests,
  tools or docs. BSD-2-Clause (a few files also UC Regents 3-clause, public domain, or CC0/OpenSSL/Apache-2.0, as
  `COPYING` lists): GPL-compatible. Only the reading part is built, on the Mac, iOS, Linux and Windows into the app's host code
  (CMakeLists.txt `ra2_libarchive_sources`: the read core and the RAR, RAR5 and zip readers; no writer, disk
  writer or external-program filter) with the port's `platform/sdl/libarchive/config.h` (zlib only; Linux:
  `platform/sdl/libarchive/linux/config.h`, from libarchive's own configure on Linux with the same options; Windows:
  `platform/sdl/libarchive/windows/config.h`, from the same configure cross-compiling with llvm-mingw; Windows also
  builds its Win32 layer, random source and reader options); mod import
  reads `.rar` (RAR4 and RAR5) with it (`platform/sdl/mod_import.cpp`). `tools/update_libarchive_vendor.sh`
  re-vendors it and writes `PIN` from the release tarball. The release signature was not checked (its key was
  not at hand).

## Vendored compression library: `vendor/zlib`

- `vendor/zlib`: **zlib** 1.4 (madler/zlib), the library's C sources (the release's top-level `*.c`, `*.h`) and
  `LICENSE` from the release `zlib-1.4.tar.xz` (SHA-256 in `PIN`, which matched the digest GitHub lists for the
  release asset), unchanged; no tests, examples, contrib or docs. zlib licence: GPL-compatible. Built only on Windows,
  which has no system zlib (the Mac, iOS and Linux link the system's): only inflating (`adler32.c`, `crc32.c`,
  `inffast.c`, `inflate.c`, `inftrees.c`, `zutil.c`; CMakeLists.txt `ra2_zlib_sources`), for libarchive and mod
  import's own `.zip` reader (`platform/sdl/mod_import.cpp`). `tools/update_zlib_vendor.sh` re-vendors it and writes
  `PIN` from the release tarball. The release signature was not checked (its key was not at hand).

## Linked libraries

| Library | Version | Licence | Use |
| --- | --- | --- | --- |
| SDL3 | 3.4.2, built from source (iOS statically; Windows and the Mac as a library beside the app); Homebrew's on the Mac with `RA2_MAC_SDL=system` | zlib | window, input, audio, texture upload |
| zlib | the system's (`-lz`, Mac and iOS) | zlib | `.zip` unpacking for mod import (platform/sdl/mod_import.cpp) |
| llvm-mingw's runtime (Windows only) | 20261020 | libc++, libc++abi, libunwind and compiler-rt: Apache-2.0 with LLVM exception; mingw-w64 CRT start-up and winpthreads: ZPL, MIT and public domain | the C++ standard library, unwinder and C runtime start-up, linked statically into `RA2.exe` and the engine DLLs (`-static`) |

The Mac app bundles the SDL3 library with its licence (`packaging/make_app.sh`); the iOS app links SDL3
statically and carries its licence (`ra2/ra2.cmake`, `yr/combined.cmake`; `packaging/audit_ios_bundle.py` requires
it); the Windows folder carries `SDL3.dll` and its licence. The LLVM exception asks no notice for the runtime in
binary form; the release's Windows zip carries llvm-mingw's `LICENSE.TXT` anyway. Neither library is copied into Git.

## Vendored launcher assets: `vendor/launcher-assets` (lane P106)

The combined app's launcher (`platform/sdl/launcher.cpp`) draws its text with these, vendored unchanged in
`vendor/launcher-assets` (the user's decision: in Git, so a clone builds with no extra step). Its `PIN` lists each
file's upstream URL at a pinned commit and its SHA-256 (checked by `tools/check_tree.py` and `yr/combined.cmake`);
`tools/fetch_launcher_assets.sh` downloads them again to re-pin, or with `--verify` compares them with upstream.

| Asset | Upstream | Licence | Use |
| --- | --- | --- | --- |
| Oxanium Bold and SemiBold (`Oxanium-Bold.ttf`, `Oxanium-SemiBold.ttf`) | github.com/sevmeyer/oxanium, commit a8f39e0, `fonts/ttf` | SIL Open Font License 1.1 (`vendor/launcher-assets/Oxanium-OFL.txt`, upstream `OFL.txt`) | the launcher's display text |
| IBM Plex Sans Regular and IBM Plex Mono Regular | github.com/IBM/plex, commit ba3013d, `packages/plex-sans` and `packages/plex-mono` | SIL Open Font License 1.1, Reserved Font Name "Plex" (`vendor/launcher-assets/IBMPlex-OFL.txt`, upstream `LICENSE.txt`) | the launcher's other text and the game folder's path |
| stb_truetype.h 1.28 | github.com/nothings/stb, commit 2186693 | public domain (Unlicense), or MIT: its own end notice; used under the public-domain alternative | rasterising the fonts (compiled into `platform/sdl/launcher_text.cpp`) |

The four font files are built, unmodified (no subsetting or renaming), into the combined app's executable
(`platform/sdl/launcher_fonts.c`, C23 `#embed`); the OFL allows bundling them with software, and every app carries
both licence texts in its `licenses` folder (`packaging/notices.sh`; the iOS bundle's at build time,
`packaging/audit_ios_bundle.py` requires them for `RA2YR.app`). The fonts are not sold on their own.

The launcher's backdrop is the game's own shell picture (`MNSCRNL.SHP` with `SHELL.PAL`), read at run time from the
player's `ra2.mix` (`platform/sdl/launcher_art.cpp`, with the game's public MIX key from
`vendor/ra2-rebuild/src/_pk.cpp` and the port's Blowfish engine, `port/include/ra2port/blowfish_engine.hpp`): nothing
of it is in Git or in any app.

## Release artifacts

`packaging/make_release.sh` (lane P98) builds the binary release into `dist/`: the Mac app (zip), the Windows
folder (zip) and an unsigned iOS .ipa. Each carries, in a `licenses` folder (Mac: `RA2.app/Contents/Resources/
licenses`; iOS: `RA2YR.app/licenses`; Windows: `RA2/licenses`), written by `packaging/notices.sh`: this repository's
`LICENSE` (GPL-3.0), `vendor/ra2-rebuild/LICENSE.md`, `vendor/ra2-decomp/COPYING.md` and `LICENSE`,
`vendor/tibsun/LICENSE.md`, the launcher fonts' OFL texts, SDL3's licence, this file, a `SOURCE.txt` naming the exact commits (this repository's,
and the vendored trees' from their `PIN` files) and the release `README.txt` (packaging/release/README.txt).

## Build-time only

- **llvm-mingw** 20261020 (`github.com/mstorsjo/llvm-mingw`, the macOS universal release): its mingw-w64 Win32 and
  DirectX headers are read at build time and rewritten into the build folder by `yr/tools/yr_sdk.py` (mingw-w64
  headers: ZPL and public domain); nothing of it is copied into Git or linked into the Mac and iOS apps. The Windows
  build is compiled with it and links its runtime statically (the table above).
- CMake, Ninja, Python 3, Xcode.

## App icon

`packaging/icon/` (ra2-ios.png, ra2-mac.png and the ra2-ico-*.png sizes) holds the app icon, supplied by the
repository owner on 2026-11-24 and made with an image generator. It contains no artwork taken from the game or
from Electronic Arts. `packaging/make_icon.py` copies it into the Mac, iOS and Windows bundles; its drawn shapes
remain only for the Yuri's Revenge stand-alone app (`--yr`).

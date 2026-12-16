#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Re-vendor zlib (vendor/zlib) from an official release tarball:
#
#   tools/update_zlib_vendor.sh <version> [<zlib-<version>.tar.xz>]
#
# Without a tarball, downloads https://github.com/madler/zlib/releases/download/v<version>/zlib-<version>.tar.xz
# (HTTPS only); ZLIB_SHA256=<hex> refuses a tarball of another digest. Writes vendor/zlib: the tarball's LICENSE and
# its top folder's *.c, *.h, copied unchanged (no tests, examples, contrib or docs), with a PIN naming the release, the
# tarball's SHA-256 and every vendored file's SHA-256 (tools/check_tree.py checks it). Only the Windows build compiles
# it (cmake/windows.cmake: the Mac, iOS and Linux use the system's zlib); which files is ra2_zlib_sources there.
set -euo pipefail
[[ $# -ge 1 && $# -le 2 ]] || { sed -n '3,6p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 64; }
version=$1
[[ "$version" =~ ^[0-9]+\.[0-9]+(\.[0-9]+)?$ ]] || { echo "update_zlib_vendor: $version is not a release (1.4, say)" >&2; exit 64; }
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)
vendor="$root/vendor/zlib"
name="zlib-$version.tar.xz"
work=$(mktemp -d "${TMPDIR:-/tmp}/zlib-revendor.XXXXXX")
trap '/bin/rm -rf "$work"' EXIT
if [[ $# -ge 2 ]]; then
  tarball=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
  [[ -f "$tarball" ]] || { echo "update_zlib_vendor: no $2" >&2; exit 1; }
else
  url="https://github.com/madler/zlib/releases/download/v$version/$name"
  echo "update_zlib_vendor: downloading $url"
  curl -fL --proto '=https' --proto-redir '=https' -o "$work/$name" "$url"
  tarball="$work/$name"
fi
digest=$(shasum -a 256 "$tarball" | cut -c1-64)
if [[ -n "${ZLIB_SHA256:-}" && "$digest" != "$ZLIB_SHA256" ]]; then
  echo "update_zlib_vendor: $tarball has SHA-256 $digest, not $ZLIB_SHA256" >&2
  exit 1
fi
top="zlib-$version"
mkdir "$work/x"
tar -xJf "$tarball" -C "$work/x" "$top"
[[ -f "$work/x/$top/LICENSE" ]] || { echo "update_zlib_vendor: no $top/LICENSE in $tarball" >&2; exit 1; }
mkdir -p "$work/vendor"
/bin/cp "$work/x/$top/LICENSE" "$work/vendor/LICENSE"
find "$work/x/$top" -maxdepth 1 -type f \( -name '*.c' -o -name '*.h' \) -exec /bin/cp {} "$work/vendor/" \;
{
  echo "# vendor/zlib: zlib $version (madler/zlib), the library sources from the release"
  echo "# $name (sha256 $digest): LICENSE and the top folder's *.c,*.h,"
  echo "# copied unchanged by tools/update_zlib_vendor.sh; no tests, examples, contrib or docs. Never edit. Built only"
  echo "# on Windows (cmake/windows.cmake ra2_zlib_sources), for mod import's .zip and .rar (platform/sdl/mod_import.cpp)."
  echo "# Licence: zlib (LICENSE). tools/check_tree.py checks this list."
  echo "upstream v$version"
  (cd "$work/vendor" && find . -type f | sed 's#^\./##' | LC_ALL=C sort | while read -r f; do
     echo "sha256 $(shasum -a 256 "$f" | cut -c1-64) $f"
   done)
} > "$work/PIN"
/bin/mv "$work/PIN" "$work/vendor/PIN"
/bin/rm -rf "$vendor"
/bin/mv "$work/vendor" "$vendor"
echo "update_zlib_vendor: vendor/zlib at $version ($(grep -c '^sha256 ' "$vendor/PIN") files; tarball SHA-256 $digest)"

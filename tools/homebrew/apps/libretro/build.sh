#!/usr/bin/env bash
# Build the RCD330 libretro host (tools/homebrew/apps/libretro/rcd330_libretro.c) linked once
# per core into a static ARM homebrew app. The frontend is C; the cores are C++ (Gambatte) /
# C (FCEUmm), so the final link is zig c++ to pull in static libc++. Build the cores first with
# tools/homebrew/apps/libretro/fetch_cores.sh + build_cores.sh. Output: extracted/libretro/<name>
# (the app ELF). See docs/libretro-emulators.md.
#   tools/homebrew/apps/libretro/build.sh            # builds every core whose .a is present
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
OUT="$ROOT/extracted/libretro"
if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
ZIG="${ZIG:-zig}"
command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh or set \$ZIG" >&2; exit 1; }
TGT="-target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=soft -O2 -g0 -static -Wl,-s"

build_one() {   # name  core.a  include-dir
    local name="$1" core="$2" inc="$3" a
    [[ -f "$core" ]] || { echo "skip $name: core not built ($core)"; return 0; }
    # the libretro Makefile archives the static objects into a *.so name; the linker only
    # treats it as a static archive (not a shared lib) if it ends in .a, so give it a .a copy
    a="${core%.so}.a"; [[ "$a" == "$core" ]] || cp -f "$core" "$a"
    # shellcheck disable=SC2086
    "$ZIG" c++ $TGT -I"$inc" -x c "$HERE/rcd330_libretro.c" -x none "$a" -lm -o "$OUT/$name"
    file "$OUT/$name"
    echo "built: $OUT/$name"
}

GB="$OUT/gambatte-libretro"
build_one gb  "$GB/gambatte_libretro.so"      "$GB/libgambatte/libretro-common/include"

FC="$OUT/libretro-fceumm"
build_one nes "$FC/fceumm_libretro.so"         "$FC/src/drivers/libretro/libretro-common/include"

S9="$OUT/snes9x2005"
build_one snes "$S9/snes9x2005_libretro.so"    "$S9/libretro-common/include"

GP="$OUT/gpsp"
build_one gba "$GP/gpsp_libretro.so"           "$GP/libretro/libretro-common/include"

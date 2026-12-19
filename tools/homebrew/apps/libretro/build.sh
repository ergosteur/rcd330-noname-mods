#!/usr/bin/env bash
# Build the RCD330 libretro host (tools/homebrew/apps/libretro/rcd330_libretro.c) linked once
# per core into a static ARM homebrew app. The frontend is C; the cores are C++ (Gambatte) /
# C (FCEUmm), so the final link is zig c++ to pull in static libc++. Build the cores first with
# tools/homebrew/apps/libretro/fetch_cores.sh + build_cores.sh. Output: extracted/libretro/<name>
# (the app ELF), also staged to extracted/homebrew-apps/<name>/app. See README.md.
#
# Each core by itself is a player, not a complete drive-ready app: it always needs a
# user-supplied ROM. Pass a ROM (and optionally a display name) to also assemble one
# complete homebrew/apps/<game>/ directory (app, app.ini, the ROM) ready to copy to a drive:
#
#   tools/homebrew/apps/libretro/build.sh                              # builds every core only
#   tools/homebrew/apps/libretro/build.sh gb mario.gb                  # + stages "mario"
#   tools/homebrew/apps/libretro/build.sh snes kart.sfc "Mario Kart"   # + stages "kart", that label
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
OUT="$ROOT/extracted/libretro"
if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
ZIG="${ZIG:-zig}"
command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh or set \$ZIG" >&2; exit 1; }
TGT="-target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=soft -O2 -g0 -static -Wl,-s"

build_one() {   # name  core.a  include-dir
    local name="$1" core="$2" inc="$3" a stage
    [[ -f "$core" ]] || { echo "skip $name: core not built ($core)"; return 0; }
    # the libretro Makefile archives the static objects into a *.so name; the linker only
    # treats it as a static archive (not a shared lib) if it ends in .a, so give it a .a copy
    a="${core%.so}.a"; [[ "$a" == "$core" ]] || cp -f "$core" "$a"
    # shellcheck disable=SC2086
    "$ZIG" c++ $TGT -I"$inc" -x c "$HERE/rcd330_libretro.c" -x none "$a" -lm -o "$OUT/$name"
    file "$OUT/$name"
    echo "built: $OUT/$name"
    stage="$ROOT/extracted/homebrew-apps/$name"
    mkdir -p "$stage"
    cp -f "$OUT/$name" "$stage/app"
    echo "staged: $stage/app"
}

GB="$OUT/gambatte-libretro"
build_one gb  "$GB/gambatte_libretro.so"      "$GB/libgambatte/libretro-common/include"

FC="$OUT/libretro-fceumm"
build_one nes "$FC/fceumm_libretro.so"         "$FC/src/drivers/libretro/libretro-common/include"

S9="$OUT/snes9x2005"
build_one snes "$S9/snes9x2005_libretro.so"    "$S9/libretro-common/include"

GP="$OUT/gpsp"
build_one gba "$GP/gpsp_libretro.so"           "$GP/libretro/libretro-common/include"

# Optional: package one game. $1 = core, $2 = ROM path, $3 = optional display name.
[[ $# -eq 0 ]] && exit 0
CORE="$1"; ROM="${2:?usage: build.sh [<gb|nes|snes|gba> <rom file> [display name]]}"; LABEL="${3:-}"
case "$CORE" in
    gb)   EXTS="gb gbc" ;;
    nes)  EXTS="nes" ;;
    snes) EXTS="sfc smc" ;;
    gba)  EXTS="gba" ;;
    *) echo "unknown core '$CORE': use gb, nes, snes or gba" >&2; exit 1 ;;
esac
APP="$ROOT/extracted/homebrew-apps/$CORE/app"
[[ -f "$APP" ]] || { echo "core '$CORE' not built ($APP missing): fetch_cores.sh and build_cores.sh need to run first" >&2; exit 1; }
[[ -f "$ROM" ]] || { echo "no such ROM: $ROM" >&2; exit 1; }
ext="${ROM##*.}"; ext="${ext,,}"
ok=0; for e in $EXTS; do [[ "$ext" == "$e" ]] && ok=1; done
[[ "$ok" == 1 ]] || echo "warning: '$ROM' does not look like a $CORE ROM (expected: $EXTS)" >&2

romfile="$(basename "$ROM")"
name="${romfile%.*}"
[[ "$name" =~ [[:space:]] ]] && { echo "ROM filename has a space: rename it first (app.ini's args= is space-split)" >&2; exit 1; }
dest="$ROOT/extracted/homebrew-apps/$name"
mkdir -p "$dest"
cp -f "$APP" "$dest/app"
cp -f "$ROM" "$dest/$romfile"
{
    printf 'name=%s\n' "${LABEL:-$name}"
    printf 'args=%s\n' "$romfile"
    [[ "$CORE" == snes ]] && printf 'env=HB_RV_snes9x_2005_frameskip=auto\n'
} > "$dest/app.ini"
echo "staged: $dest/ (app, app.ini, $romfile) - copy to <drive>/homebrew/apps/$name/"

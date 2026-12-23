#!/usr/bin/env bash
# Build the RCD330 libretro host (tools/homebrew/apps/libretro/rcd330_libretro.c) linked once
# per core into a static ARM homebrew app. The frontend is C; the cores are C++ (Gambatte) /
# C (FCEUmm), so the final link is zig c++ to pull in static libc++. Build the cores first with
# tools/homebrew/apps/libretro/fetch_cores.sh + build_cores.sh. Output: extracted/libretro/<name>
# (the app ELF), also staged to extracted/homebrew-apps/<name>/app. See README.md.
#
# Each core by itself is a player, not a complete drive-ready app: it always needs a
# user-supplied ROM. Pass a ROM (and optionally a display name) to also assemble one
# complete homebrew/apps/<game>/ directory (app, app.ini, the ROM) ready to copy to a drive.
# The app.ini display name is always prefixed with a console slug (GB/GBC/NES/SNES/GBA,
# from the ROM's own extension - gb and gbc share a core but not a slug), whether or not
# a display name is given:
#
#   tools/homebrew/apps/libretro/build.sh                              # builds every core only
#   tools/homebrew/apps/libretro/build.sh gb mario.gb                  # + stages "mario", "GB: mario"
#   tools/homebrew/apps/libretro/build.sh snes kart.sfc "Mario Kart"   # + stages "kart", "SNES: Mario Kart"
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
OUT="$ROOT/extracted/libretro"
if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
ZIG="${ZIG:-zig}"
command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh or set \$ZIG" >&2; exit 1; }
TGT="-target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=softfp -O2 -g0 -static -Wl,-s"

# Settings a core needs on this unit, for every game it runs.
core_env() {
    case "$1" in
        snes)    echo "HB_RV_snes9x_2005_frameskip=auto" ;;
        # frameskip=auto made Sonic feel unplayable (dropped video frames read as stutter in a
        # fast platformer); HB_RETRO_AUDIO_DIV halves the audio pipeline's own load instead
        # (44100 -> 22050), leaving every video frame intact.
        genesis) echo "HB_RETRO_AUDIO_DIV=2" ;;
    esac
}

build_one() {   # name  core.a  include-dir  label  extensions
    local name="$1" core="$2" inc="$3" label="$4" exts="$5" a stage env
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
    # opens=: the launcher's Files page runs this app for a ROM with one of these extensions;
    # list=no: not in the Apps menu, since it does nothing without a ROM
    env="$(core_env "$name")"
    {
        printf 'name=%s\nopens=%s\nlist=no\n' "$label" "$exts"
        [[ -z "$env" ]] || printf 'env=%s\n' "$env"
    } > "$stage/app.ini"
    echo "staged: $stage/app"
}

GB="$OUT/gambatte-libretro"
build_one gb  "$GB/gambatte_libretro.so"      "$GB/libgambatte/libretro-common/include" "Game Boy" "gb gbc"

FC="$OUT/libretro-fceumm"
build_one nes "$FC/fceumm_libretro.so"         "$FC/src/drivers/libretro/libretro-common/include" "NES" "nes"

S9="$OUT/snes9x2005"
build_one snes "$S9/snes9x2005_libretro.so"    "$S9/libretro-common/include" "SNES" "sfc smc"

GP="$OUT/gpsp"
build_one gba "$GP/gpsp_libretro.so"           "$GP/libretro/libretro-common/include" "Game Boy Advance" "gba"

GG="$OUT/Genesis-Plus-GX"
build_one genesis "$GG/genesis_plus_gx_libretro.so" "$GG/libretro/libretro-common/include" "Genesis" "md gen smd bin"

# Optional: package one game. $1 = core, $2 = ROM path, $3 = optional display name.
[[ $# -eq 0 ]] && exit 0
CORE="$1"; ROM="${2:?usage: build.sh [<gb|nes|snes|gba|genesis> <rom file> [display name]]}"; LABEL="${3:-}"
case "$CORE" in
    gb)      EXTS="gb gbc" ;;
    nes)     EXTS="nes" ;;
    snes)    EXTS="sfc smc" ;;
    gba)     EXTS="gba" ;;
    genesis) EXTS="md bin gen smd" ;;
    *) echo "unknown core '$CORE': use gb, nes, snes, gba or genesis" >&2; exit 1 ;;
esac
APP="$ROOT/extracted/homebrew-apps/$CORE/app"
[[ -f "$APP" ]] || { echo "core '$CORE' not built ($APP missing): fetch_cores.sh and build_cores.sh need to run first" >&2; exit 1; }
[[ -f "$ROM" ]] || { echo "no such ROM: $ROM" >&2; exit 1; }
ext="${ROM##*.}"; ext="${ext,,}"
ok=0; for e in $EXTS; do [[ "$ext" == "$e" ]] && ok=1; done
[[ "$ok" == 1 ]] || echo "warning: '$ROM' does not look like a $CORE ROM (expected: $EXTS)" >&2
# the display label is prefixed with a console slug; gb/gbc share a core but not a slug,
# so this comes from the ROM's own extension, not $CORE.
case "$ext" in
    gb)      SLUG=GB ;;
    gbc)     SLUG=GBC ;;
    nes)     SLUG=NES ;;
    sfc|smc) SLUG=SNES ;;
    gba)     SLUG=GBA ;;
    *)       SLUG="${CORE^^}" ;;
esac

romfile="$(basename "$ROM")"
name="${romfile%.*}"
[[ "$name" =~ [[:space:]] ]] && { echo "ROM filename has a space: rename it first (app.ini's args= is space-split)" >&2; exit 1; }
dest="$ROOT/extracted/homebrew-apps/$name"
mkdir -p "$dest"
cp -f "$APP" "$dest/app"
cp -f "$ROM" "$dest/$romfile"
{
    printf 'name=%s: %s\n' "$SLUG" "${LABEL:-$name}"
    printf 'args=%s\n' "$romfile"
    env="$(core_env "$CORE")"
    [[ -z "$env" ]] || printf 'env=%s\n' "$env"
} > "$dest/app.ini"
echo "staged: $dest/ (app, app.ini, $romfile) - copy to <drive>/homebrew/apps/$name/"

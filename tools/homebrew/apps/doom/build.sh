#!/usr/bin/env bash
# Build DOOM (ozkl/doomgeneric + tools/homebrew/apps/doom/doomgeneric_rcd330.c) into
# extracted/doom/doom, a static ARMv7 musl binary for the unit, run as a homebrew
# app, and stage a complete, drive-ready app directory at extracted/homebrew-apps/doom/
# (app, app.ini, and the freely-distributable shareware IWAD, auto-fetched). See README.md.
#
#   tools/homebrew/apps/doom/fetch_doomgeneric.sh   # once, pins the engine
#   tools/homebrew/apps/doom/build.sh               # uses $ZIG, extracted/zig/zig, or `zig` on PATH
#   tools/homebrew/apps/doom/build.sh --no-wad      # stage without fetching the shareware IWAD
#
# The engine's exact source list is taken from doomgeneric's own Makefile (SRC_DOOM), with
# its one platform file (doomgeneric_xlib.c) replaced by ours. Sound is ON via -DFEATURE_SOUND
# and our own DG_sound_module (SFX mixed in software, played through aplay; music is a no-op)
# in i_sound_rcd330.c. Same toolchain as the other homebrew binaries: zig, static musl,
# cortex-a9, softfp.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../../.." && pwd)"
SRCDIR="$ROOT/extracted/doom/doomgeneric/doomgeneric"
PLAT="$ROOT/tools/homebrew/apps/doom/doomgeneric_rcd330.c"
SND="$ROOT/tools/homebrew/apps/doom/i_sound_rcd330.c"
USB="$ROOT/tools/homebrew/apps/doom/usb_input.c"
OUT="$ROOT/extracted/doom/doom"
[ -d "$SRCDIR" ] || { echo "no engine: run tools/homebrew/apps/doom/fetch_doomgeneric.sh first" >&2; exit 1; }

ZIG="${ZIG:-}"
[ -z "$ZIG" ] && [ -x "$ROOT/extracted/zig/zig" ] && ZIG="$ROOT/extracted/zig/zig"
ZIG="${ZIG:-zig}"
command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh, set \$ZIG, or install zig" >&2; exit 1; }

# SRC_DOOM from the engine Makefile: object list -> .c, drop the xlib platform file.
list="$(sed -n 's/^SRC_DOOM *= *//p' "$SRCDIR/Makefile")"
[ -n "$list" ] || { echo "could not read SRC_DOOM from $SRCDIR/Makefile" >&2; exit 1; }
srcs=()
for o in $list; do
    c="${o%.o}.c"
    [ "$c" = "doomgeneric_xlib.c" ] && continue      # replaced by our platform file
    [ -f "$SRCDIR/$c" ] && srcs+=("$SRCDIR/$c")
done
srcs+=("$PLAT" "$USB" "$SND")

# FEATURE_SOUND turns on the engine's sound-module system; our DG_sound_module (SFX via
# aplay) and no-op DG_music_module are in i_sound_rcd330.c.
FLAGS="-target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=softfp -O2 -g0 -static -Wl,-s -DNORMALUNIX -DLINUX -D_DEFAULT_SOURCE -DFEATURE_SOUND"
echo "compiling ${#srcs[@]} sources with $("$ZIG" version) -> $OUT"
# shellcheck disable=SC2086
"$ZIG" cc $FLAGS -fmacro-prefix-map="$ROOT/=" -I"$ROOT/tools/homebrew/apps/doom/compat" -I"$SRCDIR" -o "$OUT" "${srcs[@]}" -lm -lpthread
file "$OUT"
echo "built: $OUT"

# Stage a ready-to-copy app directory: extracted/homebrew-apps/doom/{app,app.ini,doom1.wad}.
# The shareware IWAD is freely distributable (see fetch_doom1wad.sh's header) and fetched
# automatically unless --no-wad is passed or an IWAD is already staged; a full/owned IWAD
# (doom.wad, doom2.wad, ...) can replace it in the staged directory before copying to a drive.
STAGE="$ROOT/extracted/homebrew-apps/doom"
mkdir -p "$STAGE"
cp -f "$OUT" "$STAGE/app"
printf 'name=DOOM\n' > "$STAGE/app.ini"
if ! ls "$STAGE"/*.[Ww][Aa][Dd] >/dev/null 2>&1; then
    if [[ "${1:-}" != "--no-wad" ]]; then
        "$ROOT/tools/homebrew/apps/doom/fetch_doom1wad.sh"
        cp -f "$ROOT/extracted/doom/doom1.wad" "$STAGE/doom1.wad"
    fi
fi
echo "staged: $STAGE/"

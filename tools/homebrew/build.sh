#!/usr/bin/env bash
# Build the homebrew launcher prototype into extracted/homebrew/:
#   libhb_tap.so   key tap for opt/hmi (glibc 2.13 target, like libmedia_fixes.so)
#   hb_launcher    static launcher (musl, no dependency on the unit's libraries)
#
#   tools/homebrew/build.sh                 # uses $ZIG, or `zig` on PATH
#   tools/homebrew/build.sh --ssh HOST      # build on HOST ($REMOTE_ZIG, default ~/.local/bin/zig)
#
# Needs no firmware: the UI font is read from the unit at run time. Run
# tools/homebrew/fetch_stb.sh once first; without stb_truetype.h the launcher uses its
# small built-in font, without stb_image.h the image viewer only reads BMP.
# Same toolchain rules as tools/build_shim.sh: zig only, and -Wl,-z,lazy for the .so.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
OUTDIR="$ROOT/extracted/homebrew"
TAPFLAGS="-target arm-linux-gnueabi.2.13 -mcpu=cortex_a9 -mfloat-abi=soft -O2 -g0 -Wl,-z,lazy -shared -fPIC -Wl,-soname,libhb_tap.so -Wl,-s"
LFLAGS="-target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=soft -O2 -g0 -static -Wl,-s"
mkdir -p "$OUTDIR"
rm -f "$OUTDIR/hb_font.h"          # left by an older build that baked the unit's font in

SRCS=("$HERE/hb_tap.c" "$HERE/hb_launcher.c" "$HERE/hb_ui.h" "$HERE/hb_probe.h" "$HERE/hb_mp4.h" "$HERE/hb_fallback_font.h")
if [[ -f "$HERE/stb_image.h" ]]; then LFLAGS="$LFLAGS -DHB_HAVE_STB"; SRCS+=("$HERE/stb_image.h"); else echo "note: no stb_image.h, the image viewer will only read BMP"; fi
if [[ -f "$HERE/stb_truetype.h" ]]; then LFLAGS="$LFLAGS -DHB_HAVE_STBTT"; SRCS+=("$HERE/stb_truetype.h"); else echo "note: no stb_truetype.h, text will use the built-in fallback font"; fi

if [[ "${1:-}" == "--ssh" ]]; then
    HOST="${2:?--ssh needs a host}"
    RZIG="${REMOTE_ZIG:-~/.local/bin/zig}"
    RDIR="$(ssh "$HOST" mktemp -d)"
    scp -q "${SRCS[@]}" "$HOST:$RDIR/"
    ssh "$HOST" "cd $RDIR && $RZIG cc $TAPFLAGS -o libhb_tap.so hb_tap.c -ldl && $RZIG cc $LFLAGS -o hb_launcher -lm hb_launcher.c"
    scp -q "$HOST:$RDIR/libhb_tap.so" "$HOST:$RDIR/hb_launcher" "$OUTDIR/"
    ssh "$HOST" "cd $RDIR && rm -f hb_tap.c hb_launcher.c hb_ui.h hb_probe.h hb_mp4.h hb_fallback_font.h stb_image.h stb_truetype.h libhb_tap.so hb_launcher && cd / && rmdir $RDIR"
else
    # a zig fetched by tools/fetch_zig.sh is used unless $ZIG says otherwise
    if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
    ZIG="${ZIG:-zig}"
    command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh, install it (ziglang.org), set \$ZIG, or use --ssh HOST" >&2; exit 1; }
    # shellcheck disable=SC2086
    "$ZIG" cc $TAPFLAGS -o "$OUTDIR/libhb_tap.so" "$HERE/hb_tap.c" -ldl
    # shellcheck disable=SC2086
    "$ZIG" cc $LFLAGS -I"$HERE" -o "$OUTDIR/hb_launcher" "$HERE/hb_launcher.c" -lm
fi
file "$OUTDIR/libhb_tap.so" "$OUTDIR/hb_launcher" 2>/dev/null || true
echo "built: $OUTDIR/libhb_tap.so $OUTDIR/hb_launcher"

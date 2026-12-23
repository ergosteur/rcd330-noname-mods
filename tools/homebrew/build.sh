#!/usr/bin/env bash
# Build the homebrew launcher prototype into extracted/homebrew/:
#   libhb_tap.so   key tap for opt/hmi (glibc 2.13 target, like libmedia_fixes.so)
#   hb_launcher    static launcher (musl, no dependency on the unit's libraries)
# Also stages hb_inputtest as a ready-to-copy app directory at
# extracted/homebrew-apps/inputtest/; see tools/homebrew/apps/inputtest/README.md.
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
TAPFLAGS="-target arm-linux-gnueabi.2.13 -mcpu=cortex_a9 -mfloat-abi=softfp -O2 -g0 -Wl,-z,lazy -shared -fPIC -Wl,-soname,libhb_tap.so -Wl,-s"
LFLAGS_BASE="-target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=softfp -O2 -g0 -static -Wl,-s"
LFLAGS="$LFLAGS_BASE"
mkdir -p "$OUTDIR"
rm -f "$OUTDIR/hb_font.h"          # left by an older build that baked the unit's font in

# hb_inputtest is a homebrew app (run by the launcher's app loader). It goes on a drive at
# homebrew/apps/inputtest/app, not into the firmware. See docs/running-homebrew-apps.md.
# It uses the unit's VW UI font (stb_truetype, loaded at run time from /opt/gresfiles like
# the launcher), falling back to the built-in font if that file is absent. IFLAGS is the
# launcher's static flags plus the font define, without the image library it does not use.
# hb_runsh is a second homebrew app: a tiny ELF shim that execs /bin/sh on a script in the
# app dir, so a shell tool (e.g. tools/net/hb_net.sh) can be run from a drive with no
# reflash. Plain static binary, no UI/font/image. See docs/running-homebrew-apps.md.
SRCS=("$HERE/hb_tap.c" "$HERE/hb_launcher.c" "$HERE/hb_inputtest.c" "$HERE/hb_runsh.c" "$HERE/hb_ui.h" "$HERE/hb_probe.h" "$HERE/hb_mp4.h" "$HERE/hb_fallback_font.h")
IFLAGS="$LFLAGS_BASE"
if [[ -f "$HERE/stb_image.h" ]]; then LFLAGS="$LFLAGS -DHB_HAVE_STB"; SRCS+=("$HERE/stb_image.h"); else echo "note: no stb_image.h, the image viewer will only read BMP"; fi
if [[ -f "$HERE/stb_truetype.h" ]]; then LFLAGS="$LFLAGS -DHB_HAVE_STBTT"; IFLAGS="$IFLAGS -DHB_HAVE_STBTT"; SRCS+=("$HERE/stb_truetype.h"); else echo "note: no stb_truetype.h, text will use the built-in fallback font"; fi
# libjpeg-turbo (optional): hardware-free JPEG with scale-on-decode, for fast big-photo
# viewing. Build it with tools/homebrew/build_libjpegturbo.sh (fetch + cross-build to a
# static ARM .a). Without it, JPEG falls back to stb_image (full-resolution decode).
JPEG_A="$ROOT/extracted/image/install/lib/libjpeg.a"
JPEG_INC="$ROOT/extracted/image/install/include"
HAVE_JPEG=0
if [[ -f "$JPEG_A" ]]; then LFLAGS="$LFLAGS -DHB_HAVE_JPEGTURBO"; HAVE_JPEG=1; else echo "note: no libjpeg-turbo (tools/homebrew/build_libjpegturbo.sh), JPEG via stb_image (slow for big photos)"; fi

if [[ "${1:-}" == "--ssh" ]]; then
    HOST="${2:?--ssh needs a host}"
    RZIG="${REMOTE_ZIG:-~/.local/bin/zig}"
    RDIR="$(ssh "$HOST" mktemp -d)"
    scp -q "${SRCS[@]}" "$HOST:$RDIR/"
    RJPEG=""
    if [[ "$HAVE_JPEG" == 1 ]]; then scp -q "$JPEG_A" "$JPEG_INC"/*.h "$HOST:$RDIR/"; RJPEG="-I$RDIR $RDIR/libjpeg.a"; fi
    ssh "$HOST" "cd $RDIR && $RZIG cc $TAPFLAGS -o libhb_tap.so hb_tap.c -ldl && $RZIG cc $LFLAGS -o hb_launcher hb_launcher.c $RJPEG -lm && $RZIG cc $IFLAGS -o hb_inputtest hb_inputtest.c && $RZIG cc $LFLAGS_BASE -o hb_runsh hb_runsh.c"
    scp -q "$HOST:$RDIR/libhb_tap.so" "$HOST:$RDIR/hb_launcher" "$HOST:$RDIR/hb_inputtest" "$HOST:$RDIR/hb_runsh" "$OUTDIR/"
    ssh "$HOST" "cd $RDIR && rm -f hb_tap.c hb_launcher.c hb_inputtest.c hb_runsh.c hb_ui.h hb_probe.h hb_mp4.h hb_fallback_font.h stb_image.h stb_truetype.h libjpeg.a jpeglib.h jerror.h jmorecfg.h jconfig.h libhb_tap.so hb_launcher hb_inputtest hb_runsh && cd / && rmdir $RDIR"
else
    # a zig fetched by tools/fetch_zig.sh is used unless $ZIG says otherwise
    if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
    ZIG="${ZIG:-zig}"
    command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh, install it (ziglang.org), set \$ZIG, or use --ssh HOST" >&2; exit 1; }
    # shellcheck disable=SC2086
    "$ZIG" cc $TAPFLAGS -o "$OUTDIR/libhb_tap.so" "$HERE/hb_tap.c" -ldl
    # shellcheck disable=SC2086
    JPEGOPT=(); [[ "$HAVE_JPEG" == 1 ]] && JPEGOPT=(-I"$JPEG_INC" "$JPEG_A")
    "$ZIG" cc $LFLAGS -I"$HERE" -o "$OUTDIR/hb_launcher" "$HERE/hb_launcher.c" "${JPEGOPT[@]}" -lm
    # shellcheck disable=SC2086
    "$ZIG" cc $IFLAGS -I"$HERE" -o "$OUTDIR/hb_inputtest" "$HERE/hb_inputtest.c"
    # shellcheck disable=SC2086
    "$ZIG" cc $LFLAGS_BASE -I"$HERE" -o "$OUTDIR/hb_runsh" "$HERE/hb_runsh.c"
fi
file "$OUTDIR/libhb_tap.so" "$OUTDIR/hb_launcher" "$OUTDIR/hb_inputtest" "$OUTDIR/hb_runsh" 2>/dev/null || true
echo "built: $OUTDIR/libhb_tap.so $OUTDIR/hb_launcher $OUTDIR/hb_inputtest $OUTDIR/hb_runsh"

# Stage hb_inputtest as a ready-to-copy app directory (it is a homebrew app, run from a
# drive; the others above are firmware-baked or build infrastructure, not drive apps).
# See tools/homebrew/apps/inputtest/README.md.
STAGE="$ROOT/extracted/homebrew-apps/inputtest"
mkdir -p "$STAGE"
cp -f "$OUTDIR/hb_inputtest" "$STAGE/app"
printf 'name=Input test\n' > "$STAGE/app.ini"
echo "staged: $STAGE/"

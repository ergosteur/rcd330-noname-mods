#!/usr/bin/env bash
# Build extracted/albumart/libalbumart.so (album art on the media page, re-notes/album-art.md).
#
#   tools/albumart/build.sh                 # uses $ZIG, or `zig` on PATH
#   tools/albumart/build.sh --ssh HOST      # build on HOST ($REMOTE_ZIG, default ~/.local/bin/zig)
#
# Needs stb_image.h: run tools/homebrew/fetch_stb.sh once (pinned commit + checksum).
# Same toolchain rules as tools/build_shim.sh: zig only, glibc 2.13 target, -Wl,-z,lazy.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
STB="$ROOT/tools/homebrew/stb_image.h"
OUTDIR="$ROOT/extracted/albumart"
FLAGS="-target arm-linux-gnueabi.2.13 -mcpu=cortex_a9 -mfloat-abi=soft -O2 -g0 -Wl,-z,lazy -shared -fPIC -Wl,-soname,libalbumart.so -Wl,-s"
[[ -f "$STB" ]] || { echo "missing $STB: run tools/homebrew/fetch_stb.sh" >&2; exit 1; }
mkdir -p "$OUTDIR"
if [[ "${1:-}" == "--ssh" ]]; then
    HOST="${2:?--ssh needs a host}"
    RZIG="${REMOTE_ZIG:-~/.local/bin/zig}"
    RDIR="$(ssh "$HOST" mktemp -d)"
    scp -q "$HERE/albumart.c" "$STB" "$HOST:$RDIR/"
    ssh "$HOST" "cd $RDIR && $RZIG cc $FLAGS -o libalbumart.so albumart.c -ldl -lpthread -lm"
    scp -q "$HOST:$RDIR/libalbumart.so" "$OUTDIR/"
    ssh "$HOST" "cd $RDIR && rm -f albumart.c stb_image.h libalbumart.so && cd / && rmdir $RDIR"
else
    # a zig fetched by tools/fetch_zig.sh is used unless $ZIG says otherwise
    if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
    ZIG="${ZIG:-zig}"
    command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh, install it (ziglang.org), set \$ZIG, or use --ssh HOST" >&2; exit 1; }
    # shellcheck disable=SC2086
    "$ZIG" cc $FLAGS -I"$ROOT/tools/homebrew" -o "$OUTDIR/libalbumart.so" "$HERE/albumart.c" -ldl -lpthread -lm
fi
file "$OUTDIR/libalbumart.so" 2>/dev/null || true
echo "built: $OUTDIR/libalbumart.so"

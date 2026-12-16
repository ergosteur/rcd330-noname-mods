#!/usr/bin/env bash
# Build extracted/media-fixes-shim/libmedia_fixes.so from tools/media_fixes_shim.c.
#
#   tools/build_shim.sh                 # uses $ZIG, or `zig` on PATH
#   tools/build_shim.sh --ssh HOST      # build on HOST (needs zig there; $REMOTE_ZIG,
#                                       # default ~/.local/bin/zig) and copy it back
#
# Must be zig (any host arch): the target is 32-bit soft-float ARM with glibc 2.13.
# A distro arm-linux-gnueabi-gcc links against a modern glibc and the result will not
# load on the unit. -Wl,-z,lazy is required too (BIND_NOW segfaults the old ld.so).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/tools/media_fixes_shim.c"
OUTDIR="$ROOT/extracted/media-fixes-shim"
OUT="$OUTDIR/libmedia_fixes.so"
FLAGS="-target arm-linux-gnueabi.2.13 -mcpu=cortex_a9 -mfloat-abi=soft -O2 -g0 -Wl,-z,lazy -shared -fPIC -Wl,-soname,libmedia_fixes.so -Wl,-s"
mkdir -p "$OUTDIR"

if [[ "${1:-}" == "--ssh" ]]; then
    HOST="${2:?--ssh needs a host}"
    RZIG="${REMOTE_ZIG:-~/.local/bin/zig}"
    RDIR="$(ssh "$HOST" mktemp -d)"
    scp -q "$SRC" "$HOST:$RDIR/media_fixes_shim.c"
    ssh "$HOST" "cd $RDIR && $RZIG cc $FLAGS -o libmedia_fixes.so media_fixes_shim.c"
    scp -q "$HOST:$RDIR/libmedia_fixes.so" "$OUT"
    ssh "$HOST" "rm -f $RDIR/media_fixes_shim.c $RDIR/libmedia_fixes.so && rmdir $RDIR"
else
    # a zig fetched by tools/fetch_zig.sh is used unless $ZIG says otherwise
    if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
    ZIG="${ZIG:-zig}"
    command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh, install it (ziglang.org), set \$ZIG, or use --ssh HOST" >&2; exit 1; }
    # shellcheck disable=SC2086
    "$ZIG" cc $FLAGS -o "$OUT" "$SRC"
fi
file "$OUT" 2>/dev/null || true
echo "built: $OUT"

#!/usr/bin/env bash
# Build vmfspy (see vmfspy.c): a homebrew app, run from the Apps menu like any other,
# that shows every VMF vehicle-data message the unit's own VMF broker will hand out, via
# opt/lib/libvmf_client.so's real client API. Unlike every other homebrew app in this
# project, this one cannot be static musl: libvmf_client.so is linked against the unit's
# own (old) glibc, so vmfspy has to be too (docs/running-homebrew-apps.md's "Building"
# section already documents this as a supported, if unusual, case). See
# re-notes/vmf-wire-protocol.md for the full writeup.
#
#   tools/vmfspy/build.sh path/to/stock_firmware.tar [group_id...]
#
# The firmware tar supplies opt/lib/libvmf_client.so to link against (the .so is not
# redistributed in this repo). $FW_TAR can name it instead of the first argument. Any
# further arguments become the app's app.ini args= list (group IDs to use instead of the
# default vehicle-data groups).
#
# Output staged at extracted/homebrew-apps/vmfspy/ (app + app.ini), same layout as every
# other homebrew app this project builds - copy that directory to
# <drive>/homebrew/apps/vmfspy/ and run it from the launcher's Apps menu.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
HBDIR="$ROOT/tools/homebrew"
OUT="$ROOT/extracted/vmfspy"
FW_TAR="${1:-${FW_TAR:?usage: build.sh path/to/stock_firmware.tar [group_id...]}}"
[[ $# -gt 0 ]] && shift   # remaining args, if any, are group IDs for app.ini's args=

if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
ZIG="${ZIG:-zig}"
command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh or set \$ZIG" >&2; exit 1; }
[[ -f "$FW_TAR" ]] || { echo "firmware tar not found: $FW_TAR (pass a path, or set \$FW_TAR)" >&2; exit 1; }

mkdir -p "$OUT"
LIBDIR="$OUT/lib-stage"
mkdir -p "$LIBDIR"
if [[ ! -f "$LIBDIR/libvmf_client.so" ]]; then
    tar -xf "$FW_TAR" -C "$LIBDIR" --strip-components=2 opt/lib/libvmf_client.so
fi

# -Wl,-z,lazy: this unit's old ARM dynamic linker segfaults on BIND_NOW (zig/lld's
# default); see the build-host toolchain notes this project already has.
# -I "$HBDIR": vmfspy.c includes hb_ui.h, which lives there, not alongside this script.
# With stb_truetype.h (tools/homebrew/fetch_stb.sh) the unit's own UI font is used, read
# from the unit at run time like in the launcher; without it, the small built-in font.
FONT=()
if [[ -f "$HBDIR/stb_truetype.h" ]]; then FONT=(-DHB_HAVE_STBTT); else echo "note: no stb_truetype.h, text will use the built-in fallback font"; fi
"$ZIG" cc -target arm-linux-gnueabi.2.13 -mcpu=cortex_a9 -mfloat-abi=soft -O2 -g0 \
    -Wl,-z,lazy -Wl,-s -I"$HBDIR" "${FONT[@]}" \
    "$HERE/vmfspy.c" -o "$OUT/vmfspy" -L"$LIBDIR" -lvmf_client -lpthread -lm

file "$OUT/vmfspy"

dest="$ROOT/extracted/homebrew-apps/vmfspy"
mkdir -p "$dest"
cp -f "$OUT/vmfspy" "$dest/app"
{
    printf 'name=VMF spy\npower=self\n'      # keeps logging while the unit is off; hides its own overlay
    [[ $# -gt 0 ]] && printf 'args=%s\n' "$*"
} > "$dest/app.ini"
echo "staged: $dest/ (app, app.ini) - copy to <drive>/homebrew/apps/vmfspy/"

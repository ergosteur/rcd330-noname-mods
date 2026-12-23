#!/usr/bin/env bash
# Cross-build the libretro cores into static ARM archives the host
# (tools/homebrew/apps/libretro/build.sh) links. Same toolchain as the launcher: zig cc/c++,
# static musl, armv7 softfp. Run tools/homebrew/apps/libretro/fetch_cores.sh first.
# See docs/libretro-emulators.md.
#
# Each core is built with STATIC_LINKING=1, which makes the libretro Makefile archive the
# objects into a *.so-named ar archive (the host renames it to .a at link time). But
# STATIC_LINKING=1 also OMITS the libretro-common helper objects (file_path, file_stream,
# stdstring, compat_strl, ...) that RetroArch would normally provide - so this script
# compiles exactly those and adds them to the archive, else the host link has undefined
# symbols (fill_pathname_*, filestream_*, string_*, strlcat_retro__, ...).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
DIR="$ROOT/extracted/libretro"
if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
ZIG="${ZIG:-zig}"
command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh or set \$ZIG" >&2; exit 1; }

TC="$DIR/tc"; mkdir -p "$TC"
# softfp: same calling convention as soft, but uses the CPU's floating-point unit
# The NEON macros are taken away because zig 0.17 crashes ("Do not know how to split this
# operator's operand") on the hand-written NEON code in libretro-common's image and video
# readers; the cores do not use those. The compiler still vectorizes by itself.
TGT="-target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=softfp -U__ARM_NEON -U__ARM_NEON__"
printf '#!/bin/sh\nexec "%s" cc %s "$@"\n'  "$ZIG" "$TGT" > "$TC/zigcc"
printf '#!/bin/sh\nexec "%s" c++ %s "$@"\n' "$ZIG" "$TGT" > "$TC/zigcxx"
printf '#!/bin/sh\nexec "%s" ar "$@"\n'     "$ZIG"        > "$TC/zigar"
chmod +x "$TC/zigcc" "$TC/zigcxx" "$TC/zigar"

# the libretro-common helpers that STATIC_LINKING drops. The exact set RetroArch would supply
# varies by core; missing files are skipped. STD covers Gambatte/FCEUmm; snes9x2005 and gpSP
# bundle their own under STATIC_LINKING, so they need none added.
STD="compat/compat_posix_string compat/compat_snprintf compat/compat_strcasestr compat/compat_strl \
 compat/fopen_utf8 encodings/encoding_utf file/file_path file/file_path_io streams/file_stream \
 streams/file_stream_transforms string/stdstring time/rtime vfs/vfs_implementation"

build_core() {   # name  srcdir  archive-name  libretro-common-reldir  helper-list  [extra-make-args]
    local name="$1" src="$DIR/$2" arch="$3" comm="$DIR/$2/$4" helpers="$5" extra="${6:-}"
    [[ -d "$src" ]] || { echo "skip $name: not fetched ($src) - run fetch_cores.sh"; return 0; }
    echo "=== building $name ==="
    # make does not notice changed compiler flags: start over when they differ from last time
    if [[ "$(cat "$src/.hb_flags" 2>/dev/null)" != "$TGT" ]]; then
        # shellcheck disable=SC2086
        make -C "$src" $extra platform=unix STATIC_LINKING=1 clean >/dev/null
        echo "$TGT" > "$src/.hb_flags"
    fi
    # shellcheck disable=SC2086
    make -C "$src" $extra platform=unix STATIC_LINKING=1 CC="$TC/zigcc" CXX="$TC/zigcxx" AR="$TC/zigar" -j"$(nproc)"
    local lrc="$src/_lrc" f o; rm -rf "$lrc"; mkdir -p "$lrc"
    for f in $helpers; do
        [[ -f "$comm/$f.c" ]] || continue
        o="$lrc/$(echo "$f" | tr / _).o"
        "$TC/zigcc" -O2 -DNDEBUG -D__LIBRETRO__ -DPATH_MAX=1024 -I"$comm/include" -c "$comm/$f.c" -o "$o"
    done
    [[ -n "$(ls -A "$lrc" 2>/dev/null)" ]] && "$TC/zigar" rcs "$src/$arch" "$lrc"/*.o
    echo "built: $src/$arch ($(ls -l "$src/$arch" | awk '{print $5}') bytes)"
}

build_core gb   gambatte-libretro gambatte_libretro.so   libgambatte/libretro-common          "$STD"
build_core nes  libretro-fceumm    fceumm_libretro.so     src/drivers/libretro/libretro-common "$STD"
build_core snes snes9x2005          snes9x2005_libretro.so libretro-common                      ""
# gpSP is cross-compiled (host x86-64), so force its 32-bit ARM dynarec instead of letting it
# auto-detect the build host; it bundles its own libretro-common helpers, so none to add.
build_core gba  gpsp               gpsp_libretro.so       libretro/libretro-common             "" "CPU_ARCH=arm HAVE_DYNAREC=1"
# Genesis/Mega Drive: an interpreter is fine here (same reasoning as SNES - the 68000/Z80
# pair is nowhere near the GBA's ARM7 dynarec-or-bust case), so this uses Genesis Plus GX
# (accuracy-focused) rather than a lighter/faster alternative like PicoDrive.
build_core genesis Genesis-Plus-GX genesis_plus_gx_libretro.so libretro/libretro-common "$STD" "-f Makefile.libretro"

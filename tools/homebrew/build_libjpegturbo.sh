#!/usr/bin/env bash
# Cross-build libjpeg-turbo into a static ARM library the launcher links for fast JPEG
# viewing (decode at 1/2..1/8 via the reduced IDCT, so a big camera photo is never decoded
# at full resolution). Same toolchain as the launcher: zig cc, static musl, armv7 soft-float
# (-target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=soft). SIMD is off on purpose: the
# win is scale-on-decode, not NEON, and NEON asm under a soft-float ABI is a portability
# headache. Output: extracted/image/install/{lib/libjpeg.a, include/*.h}. See
# re-notes/image-viewer-jpeg.md. Run tools/homebrew/fetch_libjpegturbo.sh first.
#   tools/homebrew/build_libjpegturbo.sh        # uses $ZIG, or extracted/zig/zig, or `zig`
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
VER=3.0.4
IMG="$ROOT/extracted/image"
SRC="$IMG/libjpeg-turbo-$VER"
TAR="$IMG/libjpeg-turbo-$VER.tar.gz"
[[ -f "$TAR" ]] || { echo "source not fetched: run tools/homebrew/fetch_libjpegturbo.sh" >&2; exit 1; }
if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
ZIG="${ZIG:-zig}"
command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh, install it, or set \$ZIG" >&2; exit 1; }
command -v cmake >/dev/null || { echo "cmake not found" >&2; exit 1; }

[[ -d "$SRC" ]] || tar xzf "$TAR" -C "$IMG"

# zig wrappers so cmake sees a single-word compiler/ar/ranlib with the target baked in
TC="$IMG/tc"; mkdir -p "$TC"
printf '#!/bin/sh\nexec "%s" cc -target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=soft "$@"\n' "$ZIG" > "$TC/zigcc"
printf '#!/bin/sh\nexec "%s" ar "$@"\n' "$ZIG" > "$TC/zigar"
printf '#!/bin/sh\nexec "%s" ranlib "$@"\n' "$ZIG" > "$TC/zigranlib"
chmod +x "$TC/zigcc" "$TC/zigar" "$TC/zigranlib"
cat > "$TC/toolchain.cmake" <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_C_COMPILER "$TC/zigcc")
set(CMAKE_AR "$TC/zigar" CACHE FILEPATH "ar")
set(CMAKE_RANLIB "$TC/zigranlib" CACHE FILEPATH "ranlib")
set(CMAKE_C_COMPILER_WORKS 1)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
EOF

rm -rf "$IMG/build"
cmake -S "$SRC" -B "$IMG/build" \
  -DCMAKE_TOOLCHAIN_FILE="$TC/toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_SIMD=OFF -DWITH_TURBOJPEG=OFF \
  -DCMAKE_INSTALL_PREFIX="$IMG/install"
cmake --build "$IMG/build" --target jpeg-static -j"$(nproc)"

mkdir -p "$IMG/install/lib" "$IMG/install/include"
cp "$IMG/build/libjpeg.a" "$IMG/install/lib/"
cp "$SRC/jpeglib.h" "$SRC/jerror.h" "$SRC/jmorecfg.h" "$IMG/build/jconfig.h" "$IMG/install/include/"
echo "built: $IMG/install/lib/libjpeg.a (+ headers in $IMG/install/include)"
file "$IMG/install/lib/libjpeg.a" 2>/dev/null || true

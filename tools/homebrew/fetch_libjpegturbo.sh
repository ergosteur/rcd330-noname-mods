#!/usr/bin/env bash
# Fetch the libjpeg-turbo source at a pinned release and verify it (BSD-style licence, see
# LICENSE.md in the archive). Kept out of git: extracted/image/. Build it with
# tools/homebrew/build_libjpegturbo.sh, which produces a static ARM libjpeg.a the launcher
# links for fast JPEG viewing (scale-on-decode). See re-notes/image-viewer-jpeg.md.
#   https://libjpeg-turbo.org/
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
VER=3.0.4
SHA=99130559e7d62e8d695f2c0eaeef912c5828d5b84a0537dcb24c9678c9d5b76b
OUT="$ROOT/extracted/image/libjpeg-turbo-$VER.tar.gz"
mkdir -p "$ROOT/extracted/image"
if [[ -f "$OUT" ]] && echo "$SHA  $OUT" | sha256sum -c --quiet 2>/dev/null; then echo "already present: $OUT"; exit 0; fi
t="$(mktemp)"
curl -fsSL -A curl -o "$t" "https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/$VER/libjpeg-turbo-$VER.tar.gz"
echo "$SHA  $t" | sha256sum -c --quiet || { echo "libjpeg-turbo-$VER.tar.gz: checksum mismatch" >&2; rm -f "$t"; exit 1; }
mv "$t" "$OUT"; echo "fetched: $OUT"

#!/usr/bin/env bash
# Fetch Thwaite (Damian Yerrick / pinobatch, GPL-3.0, https://github.com/pinobatch/thwaite-nes)
# into extracted/libretro-roms/thwaite.nes, as a free, open-source starter ROM for the nes
# app (so trying it out needs no user-supplied ROM). Checked against a pinned SHA-256.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../../../.." && pwd)"
OUT="$ROOT/extracted/libretro-roms/thwaite.nes"
[[ -f "$OUT" ]] && { echo "already present: $OUT"; exit 0; }
URL="https://github.com/pinobatch/thwaite-nes/releases/download/v0.04/thwaite.nes"
SUM=a2df24d9c9f72e56c2fdc4c703becc47a5700ad0158da8208247635ebeb3779c
sha() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
echo "fetching $URL"
curl -fL --progress-bar -o "$WORK/thwaite.nes" "$URL"
GOT="$(sha "$WORK/thwaite.nes")"
[[ "$GOT" == "$SUM" ]] || { echo "SHA-256 mismatch for thwaite.nes (got $GOT)" >&2; exit 1; }
mkdir -p "$ROOT/extracted/libretro-roms"
mv "$WORK/thwaite.nes" "$OUT"
echo "ok (fetched): $OUT"

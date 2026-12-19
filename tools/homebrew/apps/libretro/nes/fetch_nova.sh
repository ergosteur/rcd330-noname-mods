#!/usr/bin/env bash
# Fetch Nova the Squirrel (NovaSquirrel, code GPL-3.0; art/music CC BY-NC 4.0 per the
# project's own itch.io page; https://github.com/NovaSquirrel/NovaTheSquirrel) into
# extracted/libretro-roms/nova.nes, as a free starter ROM for the nes app (so trying it
# out needs no user-supplied ROM). Checked against a pinned SHA-256.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../../../.." && pwd)"
OUT="$ROOT/extracted/libretro-roms/nova.nes"
[[ -f "$OUT" ]] && { echo "already present: $OUT"; exit 0; }
URL="https://github.com/NovaSquirrel/NovaTheSquirrel/releases/download/v1.0.6a/nova.nes"
SUM=e4780e90b9d1587489bfb797d2ca395be21371ea9262fa9f87f99324ec6960ab
sha() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
echo "fetching $URL"
curl -fL --progress-bar -o "$WORK/nova.nes" "$URL"
GOT="$(sha "$WORK/nova.nes")"
[[ "$GOT" == "$SUM" ]] || { echo "SHA-256 mismatch for nova.nes (got $GOT)" >&2; exit 1; }
mkdir -p "$ROOT/extracted/libretro-roms"
mv "$WORK/nova.nes" "$OUT"
echo "ok (fetched): $OUT"

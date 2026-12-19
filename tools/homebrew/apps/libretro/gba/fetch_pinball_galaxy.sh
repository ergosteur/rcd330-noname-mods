#!/usr/bin/env bash
# Fetch Pinball Galaxy Demo Ver (Sarai Takemoto, https://saraitakemoto.itch.io/pinball-galaxy-demo-ver,
# a GBAJam26 entry) into extracted/libretro-roms/pinball_galaxy.gba, checked against a
# pinned SHA-256. No license is stated by the developer anywhere (the itch.io page, the
# gbdev.io Homebrew Hub listing). This fetches from the Homebrew Hub's own mirror
# (hh3.gbdev.io) rather than redistributing a separate copy: the developer submitted
# this file to the Hub themselves for that mirror to serve, the same file a visitor
# would get by clicking the Hub's own download link. It is not bundled into any release
# zip this project makes; running this script is equivalent to downloading it by hand.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../../../.." && pwd)"
OUT="$ROOT/extracted/libretro-roms/pinball_galaxy.gba"
[[ -f "$OUT" ]] && { echo "already present: $OUT"; exit 0; }
URL="https://hh3.gbdev.io/static/database-gba/entries/saraitakemoto_pinball-galaxy-demo-ver/files/pgdv260914_jam.gba"
SUM=531e467b475846f603ce6682ea7596202b27410b418e5f38e9ae59965976ef30
sha() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
echo "fetching $URL"
curl -fL --progress-bar -o "$WORK/pinball_galaxy.gba" "$URL"
GOT="$(sha "$WORK/pinball_galaxy.gba")"
[[ "$GOT" == "$SUM" ]] || { echo "SHA-256 mismatch for pinball_galaxy.gba (got $GOT)" >&2; exit 1; }
mkdir -p "$ROOT/extracted/libretro-roms"
mv "$WORK/pinball_galaxy.gba" "$OUT"
echo "ok (fetched): $OUT"

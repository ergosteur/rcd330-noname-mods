#!/usr/bin/env bash
# Fetch Noonlight Paradox (Pavlo Savchuk / zegalur; code MIT, assets CC-BY, per the
# project's own README; https://github.com/zegalur/noonlight-paradox-gba) into
# extracted/libretro-roms/noonlight_paradox.gba, as a free, open-source starter ROM for
# the gba app. Checked against a pinned SHA-256 of the GitHub release zip and of the
# extracted .gba itself.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../../../.." && pwd)"
OUT="$ROOT/extracted/libretro-roms/noonlight_paradox.gba"
[[ -f "$OUT" ]] && { echo "already present: $OUT"; exit 0; }
URL="https://github.com/zegalur/noonlight-paradox-gba/releases/download/v1.0.0/noonlight_paradox_gba.zip"
ZIPSUM=680cddf9f737cc9fc3dbafa607b67b787dea7cf9040b753ad71cf0373250477b
GBASUM=914ff04607f52a7d15d46fdb4ce6c7794515c96f5cd500f5f5f1a49cc84cf8d8
sha() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
echo "fetching $URL"
curl -fL --progress-bar -o "$WORK/gba.zip" "$URL"
GOT="$(sha "$WORK/gba.zip")"
[[ "$GOT" == "$ZIPSUM" ]] || { echo "SHA-256 mismatch for the release zip (got $GOT)" >&2; exit 1; }
unzip -q -o "$WORK/gba.zip" -d "$WORK" noonlight_paradox_jam.gba
GOT="$(sha "$WORK/noonlight_paradox_jam.gba")"
[[ "$GOT" == "$GBASUM" ]] || { echo "SHA-256 mismatch for noonlight_paradox_jam.gba (got $GOT)" >&2; exit 1; }
mkdir -p "$ROOT/extracted/libretro-roms"
mv "$WORK/noonlight_paradox_jam.gba" "$OUT"
echo "ok (fetched): $OUT"

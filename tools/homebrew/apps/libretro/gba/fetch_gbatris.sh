#!/usr/bin/env bash
# Fetch GBAtris (John Tsiombikas, GPL-3.0-or-later, https://github.com/jtsiomb/gbatris)
# into extracted/libretro-roms/gbatris.gba, as a free, open-source starter ROM for the gba
# app (so trying it out needs no user-supplied ROM). Checked against a pinned SHA-256 of
# the GitHub release tarball and of the extracted .gba itself.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../../../.." && pwd)"
OUT="$ROOT/extracted/libretro-roms/gbatris.gba"
[[ -f "$OUT" ]] && { echo "already present: $OUT"; exit 0; }
URL="https://github.com/jtsiomb/gbatris/releases/download/v1.0/gbatris-1.0.tar.gz"
TARSUM=da1af0975d22dd303397b0c0e43d04d12d16065a7874481eb7a50fd49b256622
GBASUM=607ba9f6ad2a3b7af9863bc8ee979fe77c77619119c22e8ab04cfa4729255c67
sha() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
echo "fetching $URL"
curl -fL --progress-bar -o "$WORK/gbatris.tar.gz" "$URL"
GOT="$(sha "$WORK/gbatris.tar.gz")"
[[ "$GOT" == "$TARSUM" ]] || { echo "SHA-256 mismatch for the release tarball (got $GOT)" >&2; exit 1; }
tar -xzf "$WORK/gbatris.tar.gz" -C "$WORK" gbatris-1.0/gbatris.gba gbatris-1.0/COPYING
GOT="$(sha "$WORK/gbatris-1.0/gbatris.gba")"
[[ "$GOT" == "$GBASUM" ]] || { echo "SHA-256 mismatch for gbatris.gba (got $GOT)" >&2; exit 1; }
mkdir -p "$ROOT/extracted/libretro-roms"
mv "$WORK/gbatris-1.0/gbatris.gba" "$OUT"
mv "$WORK/gbatris-1.0/COPYING" "$ROOT/extracted/libretro-roms/gbatris.COPYING"
echo "ok (fetched): $OUT"

#!/usr/bin/env bash
# Fetch the Doom shareware IWAD (doom1.wad, v1.9) into extracted/doom/doom1.wad, checked
# against a pinned SHA-256. The shareware episode is freely distributable: John Carmack's
# 1999 email to a Debian packager confirmed this ("The DOOM shareware wad is freely
# distributable. No Quake data is freely distributable."), quoted in full in Debian's
# doom-wad-shareware package copyright file. Source: the Debian non-free archive, which
# repackages the original shareware release unmodified (its own copyright file: "No
# modifications were performed on this file, other than decompressing it").
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../../.." && pwd)"
OUT="$ROOT/extracted/doom/doom1.wad"
[[ -f "$OUT" ]] && { echo "already present: $OUT"; exit 0; }
URL="http://deb.debian.org/debian/pool/non-free/d/doom-wad-shareware/doom-wad-shareware_1.9.fixed.orig.tar.gz"
TARSUM=e02c8b5e01be7373d4c53f82556118e2aaaf8f83fa2af5eee1efadf9c55c4eb1
WADSUM=1d7d43be501e67d927e415e0b8f3e29c3bf33075e859721816f652a526cac771
sha() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
echo "fetching $URL"
curl -fL --progress-bar -o "$WORK/orig.tar.gz" "$URL"
GOT="$(sha "$WORK/orig.tar.gz")"
[[ "$GOT" == "$TARSUM" ]] || { echo "SHA-256 mismatch for the Debian source tarball (got $GOT)" >&2; exit 1; }
tar -xzf "$WORK/orig.tar.gz" -C "$WORK"
WAD="$(find "$WORK" -maxdepth 2 -name doom1.wad)"
[[ -f "$WAD" ]] || { echo "doom1.wad not found inside the tarball" >&2; exit 1; }
GOT="$(sha "$WAD")"
[[ "$GOT" == "$WADSUM" ]] || { echo "SHA-256 mismatch for doom1.wad (got $GOT)" >&2; exit 1; }
mkdir -p "$ROOT/extracted/doom"
mv "$WAD" "$OUT"
echo "ok (fetched): $OUT"

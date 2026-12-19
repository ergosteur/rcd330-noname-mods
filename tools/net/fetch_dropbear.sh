#!/usr/bin/env bash
# Fetch the dropbear SSH server source at a pinned release and verify it (MIT-style
# licence, see LICENSE in the archive). Kept out of git: extracted/net/.
#   https://matt.ucc.asn.au/dropbear/dropbear.html
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
VER=2026.95
SHA=931b8ed5e8f5493951af656bf0e52164e7cc49a073f8942fabb580472680ad36
OUT="$ROOT/extracted/net/dropbear-$VER.tar.bz2"
mkdir -p "$ROOT/extracted/net"
if [[ -f "$OUT" ]] && echo "$SHA  $OUT" | sha256sum -c --quiet 2>/dev/null; then echo "already present: $OUT"; exit 0; fi
t="$(mktemp)"
curl -fsSL -A curl -o "$t" "https://matt.ucc.asn.au/dropbear/releases/dropbear-$VER.tar.bz2"
echo "$SHA  $t" | sha256sum -c --quiet || { echo "dropbear-$VER.tar.bz2: checksum mismatch" >&2; rm -f "$t"; exit 1; }
mv "$t" "$OUT"; echo "fetched: $OUT"

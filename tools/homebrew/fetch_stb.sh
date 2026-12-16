#!/usr/bin/env bash
# Fetch the two stb single-file libraries the launcher uses, at pinned commits, and
# verify them. Public domain / MIT (see the end of each file); kept out of git.
#   https://github.com/nothings/stb
#   stb_image.h    v2.34  JPEG/PNG decoder for the image viewer
#   stb_truetype.h v1.28  font rasteriser (the unit's font is loaded at run time)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
fetch() {  # file commit sha256
    local out="$HERE/$1" t
    if [[ -f "$out" ]] && echo "$3  $out" | sha256sum -c --quiet 2>/dev/null; then echo "already present: $out"; return; fi
    t="$(mktemp)"
    curl -fsSL -o "$t" "https://raw.githubusercontent.com/nothings/stb/$2/$1"
    echo "$3  $t" | sha256sum -c --quiet || { echo "$1: checksum mismatch" >&2; rm -f "$t"; exit 1; }
    mv "$t" "$out"; echo "fetched: $out"
}
fetch stb_image.h    1da9ade1e66195252114f5da497f244704a6c58d dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020
fetch stb_truetype.h 9f755b604db3492df2cbeb39bf84b81e3e3932e3 428cfe93520f2aed5e413a220b0db5bba5b17e2ebe5a64e4a8efa9eeeb67ec5f

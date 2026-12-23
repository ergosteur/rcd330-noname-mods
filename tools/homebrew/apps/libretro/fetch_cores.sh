#!/usr/bin/env bash
# Fetch the libretro cores, pinned to commits, into extracted/libretro/ (gitignored). The
# commit hashes are the integrity pin. Run once before tools/homebrew/apps/libretro/build_cores.sh.
#   Gambatte   (Game Boy / Game Boy Color) - https://github.com/libretro/gambatte-libretro
#   FCEUmm     (NES / Famicom)             - https://github.com/libretro/libretro-fceumm
#   snes9x2005 (SNES, lightweight)         - https://github.com/libretro/snes9x2005
#   gpSP       (GBA, ARM dynarec/JIT)       - https://github.com/libretro/gpsp
#   Genesis Plus GX (Genesis/Mega Drive)    - https://github.com/libretro/Genesis-Plus-GX
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../../.." && pwd)"
DIR="$ROOT/extracted/libretro"
mkdir -p "$DIR"

clone_pin() {   # url  dest  pin
    local url="$1" dest="$2" pin="$3"
    if [ -d "$dest/.git" ]; then git -C "$dest" fetch -q origin; else git clone -q "$url" "$dest"; fi
    git -C "$dest" checkout -q "$pin"
    echo "$(basename "$dest") pinned at $(git -C "$dest" rev-parse HEAD)"
}

clone_pin https://github.com/libretro/gambatte-libretro.git "$DIR/gambatte-libretro" c0d68b5558324305da54bd5d1a31af66c4b0bf5a
clone_pin https://github.com/libretro/libretro-fceumm.git    "$DIR/libretro-fceumm"    fb919fb6fa881aaa6279b765d480220579e5c606
clone_pin https://github.com/libretro/snes9x2005.git         "$DIR/snes9x2005"         a79dfe9047e7fec58808aefe48ad2bf499c7af11
clone_pin https://github.com/libretro/gpsp.git               "$DIR/gpsp"               6d362f608b1ea758062c8a0720f921946229ecf6
clone_pin https://github.com/libretro/Genesis-Plus-GX.git    "$DIR/Genesis-Plus-GX"    51348f65738b0c75f4b8b4488fbc67645e3769af

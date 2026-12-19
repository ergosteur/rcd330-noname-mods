#!/usr/bin/env bash
# Fetch ozkl/doomgeneric, pinned to a commit, into extracted/doom/ (gitignored).
# The commit hash is the integrity pin. Run once before tools/homebrew/apps/doom/build.sh.
set -euo pipefail
PIN=e257a09527062bfb986b6e5e0780839b6cbd5b71
ROOT="$(cd "$(dirname "$0")/../../../.." && pwd)"
DEST="$ROOT/extracted/doom/doomgeneric"
if [ -d "$DEST/.git" ]; then
    git -C "$DEST" fetch origin
else
    mkdir -p "$ROOT/extracted/doom"
    git clone https://github.com/ozkl/doomgeneric.git "$DEST"
fi
git -C "$DEST" checkout -q "$PIN"
echo "doomgeneric pinned at $(git -C "$DEST" rev-parse HEAD)"
echo "(engine sources in $DEST/doomgeneric)"

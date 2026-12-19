#!/usr/bin/env bash
# Fetch Guild Quest (Johnybot, https://johnybot.itch.io/guild-quest) into
# extracted/libretro-roms/guild_quest.nes, checked against a pinned SHA-256. No license
# is stated by the developer anywhere (the itch.io page, the nesdev-org Homebrew Hub
# listing). This fetches from the Homebrew Hub's own mirror (hh3.gbdev.io) rather than
# redistributing a separate copy: the developer submitted this file to the Hub
# themselves for that mirror to serve, the same file a visitor would get by clicking
# the Hub's own download link. It is not bundled into any release zip this project
# makes; running this script is equivalent to downloading it by hand.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../../../../.." && pwd)"
OUT="$ROOT/extracted/libretro-roms/guild_quest.nes"
[[ -f "$OUT" ]] && { echo "already present: $OUT"; exit 0; }
URL="https://hh3.gbdev.io/static/database-nes/entries/johnybot_guild-quest/files/guild_quest.nes"
SUM=ac31292c6436c7373a7e0a2600f7186a0ca2eb49730726e568c6ecce8829c87e
sha() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
echo "fetching $URL"
curl -fL --progress-bar -o "$WORK/guild_quest.nes" "$URL"
GOT="$(sha "$WORK/guild_quest.nes")"
[[ "$GOT" == "$SUM" ]] || { echo "SHA-256 mismatch for guild_quest.nes (got $GOT)" >&2; exit 1; }
mkdir -p "$ROOT/extracted/libretro-roms"
mv "$WORK/guild_quest.nes" "$OUT"
echo "ok (fetched): $OUT"

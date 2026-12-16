#!/usr/bin/env bash
# Build a FAT32 SD-card image for the emulator from files (audio, or anything else).
#
#   make_sd.sh <out.img> <file>[:<name-on-card>] ...
#   e.g. make_sd.sh test-media/sd/wma.img my.wma:track1.wma
#   <name-on-card> may contain folders (pic.bmp:homebrew/images/pic.bmp).
#
# The image size is the smallest power of two (>= 64 MiB) that fits the files with
# headroom: QEMU's SD model rejects any other size. Needs dosfstools + mtools.
set -euo pipefail
[[ $# -ge 2 ]] || { sed -n 2,8p "$0" >&2; exit 1; }
OUT="$1"; shift
total=0
for spec in "$@"; do
    f="${spec%%:*}"
    [[ -f "$f" ]] || { echo "no such file: $f" >&2; exit 1; }
    total=$(( total + $(stat -c %s "$f") ))
done
size_mb=64
while (( size_mb * 1024 * 1024 < total * 5 / 4 + 8 * 1024 * 1024 )); do size_mb=$(( size_mb * 2 )); done
mkdir -p "$(dirname "$OUT")"
rm -f "$OUT"
truncate -s "${size_mb}M" "$OUT"
mkfs.fat -F 32 -n RCDTEST "$OUT" >/dev/null
for spec in "$@"; do
    f="${spec%%:*}"
    name="$(basename "$f")"
    [[ "$spec" == *:* ]] && name="${spec#*:}"
    d=""; IFS=/ read -ra parts <<< "$name"       # create parent folders (homebrew/images/x.bmp)
    for (( i = 0; i < ${#parts[@]} - 1; i++ )); do d="$d/${parts[i]}"; mmd -i "$OUT" "::$d" 2>/dev/null || true; done
    mcopy -i "$OUT" "$f" "::/$name"
done
mdir -i "$OUT" :: | tail -n +4
echo "wrote $OUT (${size_mb} MiB)"

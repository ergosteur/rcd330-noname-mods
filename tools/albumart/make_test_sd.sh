#!/usr/bin/env bash
# Build test-media/sd/sd_albumart.img: generated tones with generated cover pictures, for
# the album art test (tools/emu/ui_albumart.sh). Needs ffmpeg, ImageMagick, dosfstools,
# mtools. Nothing copyrighted: sine tones and drawn covers.
#   01_mp3_embedded.mp3    ID3v2.3 APIC, 600x600 JPEG (red)
#   02_m4a_embedded.m4a    MP4 covr, 600x600 JPEG (green)
#   03_flac_embedded.flac  FLAC PICTURE, 1000x1000 PNG (blue)
#   04_mp3_wide.mp3        APIC, 900x500 JPEG (orange): not square, gets centre-cropped
#   side/05_sidecar.mp3    no embedded picture; side/cover.jpg next to it (purple)
#   none/06_none.mp3       no picture at all
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${1:-$ROOT/test-media/sd/sd_albumart.img}"
T="$(mktemp -d)"
cover() {  # file WxH colour text
    # colour to the edges (no drawn border), so the screenshots show how a real cover sits in the tile
    magick -size "$2" "gradient:$3-black" -gravity center -fill white -stroke black -strokewidth 2 \
        -pointsize $(( ${2#*x} / 7 )) -annotate 0 "$4" "$1"
}
cover "$T/c1.jpg" 600x600 red "MP3\nAPIC"
cover "$T/c2.jpg" 600x600 green "M4A\ncovr"
cover "$T/c3.png" 1000x1000 blue "FLAC\nPICTURE"
cover "$T/c4.jpg" 900x500 orange "WIDE 900x500"
cover "$T/c5.jpg" 500x500 purple "cover.jpg\nin folder"
tone() { ffmpeg -v error -y -f lavfi -i "sine=frequency=$1:duration=40" "${@:2}"; }
tone 440 -i "$T/c1.jpg" -map 0 -map 1 -c:a libmp3lame -b:a 128k -c:v copy -id3v2_version 3 \
    -metadata title="Embedded MP3" -metadata artist="Test" -metadata album="Album art test" \
    -metadata:s:v title="Album cover" -metadata:s:v comment="Cover (front)" "$T/01.mp3"
tone 550 -i "$T/c2.jpg" -map 0 -map 1 -c:a aac -b:a 128k -c:v copy -disposition:v attached_pic \
    -metadata title="Embedded M4A" -metadata artist="Test" -metadata album="Album art test" "$T/02.m4a"
tone 660 -i "$T/c3.png" -map 0 -map 1 -c:a flac -c:v copy -disposition:v attached_pic \
    -metadata title="Embedded FLAC" -metadata artist="Test" -metadata album="Album art test" "$T/03.flac"
tone 770 -i "$T/c4.jpg" -map 0 -map 1 -c:a libmp3lame -b:a 128k -c:v copy -id3v2_version 3 \
    -metadata title="Wide cover" -metadata artist="Test" -metadata album="Album art test" \
    -metadata:s:v title="Album cover" -metadata:s:v comment="Cover (front)" "$T/04.mp3"
tone 880 -c:a libmp3lame -b:a 128k -metadata title="Folder picture" -metadata artist="Test" "$T/05.mp3"
tone 990 -c:a libmp3lame -b:a 128k -metadata title="No picture" -metadata artist="Test" "$T/06.mp3"
"$ROOT/tools/emu/make_sd.sh" "$OUT" "$T/01.mp3:01_mp3_embedded.mp3" "$T/02.m4a:02_m4a_embedded.m4a" \
    "$T/03.flac:03_flac_embedded.flac" "$T/04.mp3:04_mp3_wide.mp3" \
    "$T/05.mp3:side/05_sidecar.mp3" "$T/c5.jpg:side/cover.jpg" "$T/06.mp3:none/06_none.mp3"
[ -n "${KEEP:-}" ] && { mkdir -p "$KEEP"; cp "$T"/0?.* "$T"/c?.* "$KEEP/"; }
rm -f "$T"/0?.* "$T"/c?.*; rmdir "$T"

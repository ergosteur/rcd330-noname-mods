#!/usr/bin/env bash
# Build test-media/sd/sd_homebrew.img: an SD image with generated pictures in
# homebrew/images/ for the image viewer test (tools/emu/ui_menu.sh). Needs ImageMagick,
# dosfstools, mtools, python3 with Pillow. The pictures are synthetic (no copyrighted content).
#   a_landscape 1600x1200   b_portrait 600x900   c_small 200x100 (upscaled)
#   d_wide 2400x600         e_broken.bmp (not a BMP: error page)   note.txt (ignored)
#   f_baseline.jpg 1920x1080   g_progressive.jpg 1280x960   h_alpha.png 640x640 (transparent corners)
#   i_exif_rot.jpg 1200x800 stored on its side with Exif orientation 6: upright (portrait) only
#     when the viewer applies the tag
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${1:-$ROOT/test-media/sd/sd_homebrew.img}"
T="$(mktemp -d)"
mk() {  # name WxH colour1 colour2
    magick -size "$2" "gradient:$3-$4" -gravity center -fill white -stroke black -strokewidth 2 \
        -pointsize $(( ${2#*x} / 6 )) -annotate 0 "$1\n$2" \
        -fill none -stroke yellow -strokewidth 6 -draw "rectangle 3,3 $(( ${2%x*} - 4 )),$(( ${2#*x} - 4 ))" \
        "BMP3:$T/$1.bmp"
}
mk a_landscape 1600x1200 navy orange
mk b_portrait 600x900 darkgreen pink
mk c_small 200x100 purple cyan
mk d_wide 2400x600 maroon gold
echo "this is not a bitmap" > "$T/e_broken.bmp"
magick -size 1920x1080 plasma:tomato-steelblue -gravity center -fill white -stroke black -strokewidth 2 \
    -pointsize 150 -annotate 0 "f_baseline\n1920x1080 JPEG" -interlace none -quality 88 "$T/f_baseline.jpg"
magick -size 1280x960 plasma:gold-darkviolet -gravity center -fill white -stroke black -strokewidth 2 \
    -pointsize 110 -annotate 0 "g_progressive\n1280x960 JPEG" -interlace JPEG -quality 88 "$T/g_progressive.jpg"
magick -size 640x640 xc:none -fill "#2a9d8f" -draw "roundrectangle 0,0 639,639 160,160" -gravity center \
    -fill white -pointsize 70 -annotate 0 "h_alpha\n640x640 PNG" "PNG32:$T/h_alpha.png"
magick -size 800x1200 gradient:teal-black -gravity center -fill white -stroke black -strokewidth 2 \
    -pointsize 120 -annotate 0 "i_exif_rot\nupright\nif rotated" -fill none -stroke yellow -strokewidth 6 \
    -draw "rectangle 3,3 796,1196" -rotate -90 "$T/i_side.png"
python3 - "$T/i_side.png" "$T/i_exif_rot.jpg" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB")
ex = Image.Exif(); ex[0x0112] = 6            # "rotate 90 clockwise to display"
im.save(sys.argv[2], quality=88, exif=ex)
PY
echo "ignored by the viewer" > "$T/note.txt"
args=()
for f in a_landscape b_portrait c_small d_wide e_broken; do args+=("$T/$f.bmp:homebrew/images/$f.bmp"); done
for f in f_baseline.jpg g_progressive.jpg h_alpha.png i_exif_rot.jpg note.txt; do args+=("$T/$f:homebrew/images/$f"); done
"$ROOT/tools/emu/make_sd.sh" "$OUT" "${args[@]}"
[ -n "${KEEP_PICS:-}" ] && { mkdir -p "$KEEP_PICS"; cp "$T"/*.bmp "$T"/*.jpg "$T/h_alpha.png" "$KEEP_PICS/"; }   # for the host preview
rm -f "$T"/*.bmp "$T"/*.jpg "$T"/*.png "$T/note.txt"; rmdir "$T"

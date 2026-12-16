#!/usr/bin/env bash
# Fetch the three prebuilt Debian wheezy ARMEL libraries the patcher's
# --ffmpeg-media option packages (extracted/debian-gst-plugins/). They are stock
# Debian binaries, kept out of git; this pins them by URL and SHA-256.
# Why these exact versions: docs/reproducing.md.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/extracted/debian-gst-plugins"
BASE="http://archive.debian.org/debian/pool/main"
# deb URL | file name inside data.tar (found by name: the directory differs between
# packages, usr/lib/gstreamer-0.10 or usr/lib/arm-linux-gnueabi/gstreamer-0.10) |
# output name | sha256 of the extracted file
ITEMS=(
"$BASE/g/gst-plugins-good0.10/gstreamer0.10-plugins-good_0.10.31-3+nmu1_armel.deb|libgstisomp4.so|libgstisomp4.so|e9005bcaa1b49c871f75bd929b49932f7ac35c71a11177d94224bb063c0231d0"
"$BASE/g/gst-plugins-base0.10/gstreamer0.10-plugins-base_0.10.30-1_armel.deb|libgstogg.so|libgstogg.so|0c637417c2ff47154f7c1c52aa64fe0efe4d4a8881e1586eb4a1a0ea7ff818c9"
"$BASE/libo/libogg/libogg0_1.3.0-4_armel.deb|libogg.so.0.*|libogg.so.0|c87bbdb0dcd9da8931c0661f78a44d2463c3fe148a68d9e444b206e4d496c006"
)
ok() { [[ -f "$1" ]] && [[ "$(sha256sum "$1" | cut -d' ' -f1)" == "$2" ]]; }
mkdir -p "$OUT"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
for item in "${ITEMS[@]}"; do
    IFS='|' read -r url member name sum <<<"$item"
    if ok "$OUT/$name" "$sum"; then echo "ok (present): $name"; continue; fi
    d="$WORK/$name.d"; mkdir -p "$d"
    echo "fetching $url"
    curl -fsSL -o "$d/pkg.deb" "$url"
    (cd "$d" && ar x pkg.deb && tar xf data.tar.*)
    # -type f: for libogg the real file is libogg.so.0.x.y (libogg.so.0 is a symlink to it)
    src="$(find "$d" -type f -name "$member" | head -1)"
    [[ -n "$src" && -f "$src" ]] || { echo "member not found in $url" >&2; exit 1; }
    ok "$src" "$sum" || { echo "SHA-256 mismatch for $name (got $(sha256sum "$src" | cut -d' ' -f1))" >&2; exit 1; }
    install -m 644 "$src" "$OUT/$name"
    echo "ok (fetched): $name"
done

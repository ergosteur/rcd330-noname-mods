#!/usr/bin/env bash
# Fetch the three prebuilt Debian wheezy ARMEL libraries the patcher's
# --ffmpeg-media option packages (extracted/debian-gst-plugins/). They are stock
# Debian binaries, kept out of git; this pins them by SHA-256.
# Why these exact versions: docs/reproducing.md.
#
# Each package is tried from three places, in order, and whichever answers is
# checked against the same hashes:
#   1. archive.debian.org    Debian's archive of old releases
#   2. snapshot.debian.org   Debian's by-hash store of every file ever published
#   3. this project's mirror on GitHub (release "third-party-debian-1", which also
#      holds the matching source packages)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/extracted/debian-gst-plugins"
ARCHIVE="http://archive.debian.org/debian/pool/main"
SNAPSHOT="https://snapshot.debian.org/file"
MIRROR="https://github.com/ergosteur/rcd330-noname-mods/releases/download/third-party-debian-1"
# pool dir | .deb name | sha1 of the .deb (snapshot key) | sha256 of the .deb |
# file name inside data.tar (found by name: the directory differs between packages,
# usr/lib/gstreamer-0.10 or usr/lib/arm-linux-gnueabi/gstreamer-0.10) |
# output name | sha256 of the extracted file
ITEMS=(
"g/gst-plugins-good0.10|gstreamer0.10-plugins-good_0.10.31-3+nmu1_armel.deb|74b061e8943ad16622c878c44bd46eab2ae884a7|c9b61d899296d897e3be6360d4d479ca09ecf4a386776a00f2935b73b49c56e1|libgstisomp4.so|libgstisomp4.so|e9005bcaa1b49c871f75bd929b49932f7ac35c71a11177d94224bb063c0231d0"
"g/gst-plugins-base0.10|gstreamer0.10-plugins-base_0.10.30-1_armel.deb|9e6e865975faa36593463633201f9a05b059e398|e731825eed025023fb463263cc8e43d428ce1be5584c46245259d681d2bd9644|libgstogg.so|libgstogg.so|0c637417c2ff47154f7c1c52aa64fe0efe4d4a8881e1586eb4a1a0ea7ff818c9"
"libo/libogg|libogg0_1.3.0-4_armel.deb|6b5d1c2dc672db5d275fac0dfaf0e43833c25bfa|2c6991fc530d34da0ae1ca4fcaedac0e3559ef1657ec68cee5626ea71c1df45d|libogg.so.0.*|libogg.so.0|c87bbdb0dcd9da8931c0661f78a44d2463c3fe148a68d9e444b206e4d496c006"
)
ok() { [[ -f "$1" ]] && [[ "$(sha256sum "$1" | cut -d' ' -f1)" == "$2" ]]; }
mkdir -p "$OUT"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
for item in "${ITEMS[@]}"; do
    IFS='|' read -r dir deb sha1 debsum member name sum <<<"$item"
    if ok "$OUT/$name" "$sum"; then echo "ok (present): $name"; continue; fi
    d="$WORK/$name.d"; mkdir -p "$d"
    got=""
    # ${FETCH_ONLY:-} (archive|snapshot|mirror) limits this to one source, for testing
    for src in archive snapshot mirror; do
        [[ -z "${FETCH_ONLY:-}" || "${FETCH_ONLY}" == "$src" ]] || continue
        case "$src" in
            archive)  url="$ARCHIVE/$dir/$deb" ;;
            snapshot) url="$SNAPSHOT/$sha1" ;;
            mirror)   url="$MIRROR/${deb//+/%2B}" ;;
        esac
        echo "fetching $url"
        if curl -fsSL -o "$d/pkg.deb" "$url" && ok "$d/pkg.deb" "$debsum"; then got="$src"; break; fi
        echo "  not usable from $src, trying the next source" >&2
        rm -f "$d/pkg.deb"
    done
    [[ -n "$got" ]] || { echo "could not fetch $deb from any source" >&2; exit 1; }
    (cd "$d" && ar x pkg.deb && tar xf data.tar.*)
    # -type f: for libogg the real file is libogg.so.0.x.y (libogg.so.0 is a symlink to it)
    src="$(find "$d" -type f -name "$member" | head -1)"
    [[ -n "$src" && -f "$src" ]] || { echo "$member not found in $deb" >&2; exit 1; }
    ok "$src" "$sum" || { echo "SHA-256 mismatch for $name (got $(sha256sum "$src" | cut -d' ' -f1))" >&2; exit 1; }
    install -m 644 "$src" "$OUT/$name"
    echo "ok (fetched from $got): $name"
done

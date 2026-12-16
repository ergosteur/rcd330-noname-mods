#!/usr/bin/env bash
# Fetch the zig compiler the add-ons are built with (0.17.1, the version used for every
# build so far) into extracted/zig/, checked against the SHA-256 that ziglang.org
# publishes in https://ziglang.org/download/index.json. About 55 MB to download,
# about 350 MB unpacked. Nothing is installed system-wide: the build scripts
# (tools/build_shim.sh, tools/homebrew/build.sh, tools/albumart/build.sh) use
# extracted/zig/zig when it exists and $ZIG is not set.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/extracted/zig"
VER=0.17.1
case "$(uname -s)-$(uname -m)" in
    Linux-x86_64)               T=x86_64-linux;  SUM=3581863e3cbcfd0fce0efc682ce7e9e93da96668a977791d356a26d2a7e9b17a ;;
    Linux-aarch64|Linux-arm64)  T=aarch64-linux; SUM=a1546d5646eb184437918d6635ca6b762a0e889eac09cef720ee7a1ed3fe7795 ;;
    Darwin-x86_64)              T=x86_64-macos;  SUM=9af07b20319fbd0c92ee46ad23e81d6a782b1aaea2cfb8dcbff35f1d2c7ddbb7 ;;
    Darwin-arm64)               T=aarch64-macos; SUM=75f1bc7a1e9852f17ec9a0c1895f767c4ec56d46bc8a834920eece1d0359dd8d ;;
    *) echo "no pinned zig for $(uname -s) $(uname -m): get one from https://ziglang.org/download/ and set \$ZIG" >&2; exit 1 ;;
esac
if [[ -x "$OUT/zig" ]] && [[ "$("$OUT/zig" version 2>/dev/null)" == "$VER" ]]; then
    echo "already present: $OUT/zig ($VER)"; exit 0
fi
sha() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
URL="https://ziglang.org/download/$VER/zig-$T-$VER.tar.xz"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
echo "fetching $URL"
curl -fL --progress-bar -o "$WORK/zig.tar.xz" "$URL"
GOT="$(sha "$WORK/zig.tar.xz")"
[[ "$GOT" == "$SUM" ]] || { echo "SHA-256 mismatch for zig (got $GOT)" >&2; exit 1; }
mkdir -p "$WORK/x"
tar -xJf "$WORK/zig.tar.xz" -C "$WORK/x" --strip-components=1
[[ "$("$WORK/x/zig" version)" == "$VER" ]] || { echo "unpacked zig does not run" >&2; exit 1; }
mkdir -p "$ROOT/extracted"
if [[ -e "$OUT" ]]; then mv "$OUT" "$WORK/old"; fi
mv "$WORK/x" "$OUT"
echo "ok (fetched): $OUT/zig ($VER)"

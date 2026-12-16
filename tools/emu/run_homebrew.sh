#!/bin/bash
# Boot the emulator with the homebrew launcher prototype added and run a scenario
# (default ui_menu.sh; HB_UI=<file> picks another).
#
#   run_homebrew.sh <sd.img> <tag> [capture.sh options...]
#
# For trying launcher changes on a build made WITHOUT the patcher's --homebrew option
# (a build made with it needs no harness help: boot it with capture.sh and --ui
# ui_menu.sh). It adds to the rootfs
#   opt/hmi              English-default hmi (hmi_default_en.py) + DT_NEEDED libhb_tap.so
#   opt/lib/libhb_tap.so the key tap
#   opt/hb_launcher      the launcher        opt/hb_envdump.sh  the environment dump
#   opt/launch.sh        the build's launch.sh (any homebrew lines removed) + lines that
#                        start the dump and the launcher, both with HB_ENV_ANY=1 so the
#                        dump accepts the SD card (the emulator has no USB drive)
#                        (HB_ARGS="--idle 20" adds launcher options)
# Build the two binaries first: tools/homebrew/build.sh [--ssh HOST].
# patchelf: local, or over ssh on $PATCHELF_HOST (default build-host).
set -eu
[ $# -ge 2 ] || { sed -n 2,14p "$0" >&2; exit 1; }
SD=$1; TAG=$2; shift 2
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../.." && pwd)
EMU=${RCD330_FW:-$HOME/github/rcd330-fw}
HB=$ROOT/extracted/homebrew
[ -f "$HB/libhb_tap.so" ] && [ -f "$HB/hb_launcher" ] || { echo "run tools/homebrew/build.sh first" >&2; exit 1; }
FW=${EMU_FW:-$(ls -t "$ROOT"/builds/*.tar | grep -v "_min\.tar$" | head -1)}
FWDIR=$(cd "$(dirname "$FW")" && pwd -P); FWBASE=$(basename "$FW" .tar)
STAGE=$EMU/build/cache/${FWBASE}_$(printf '%s' "$FWDIR/$FWBASE.tar" | cksum | awk '{print $1}')/stage
[ -f "$STAGE/opt/hmi" ] || { echo "no staged firmware at $STAGE: boot it once with capture.sh --fw $FW" >&2; exit 1; }
W=$(mktemp -d)
python3 "$HERE/hmi_default_en.py" "$STAGE/opt/hmi" "$W/hmi"
if grep -q libhb_tap.so "$W/hmi"; then :
elif command -v patchelf >/dev/null; then
  patchelf --add-needed libhb_tap.so "$W/hmi"
else
  PH=${PATCHELF_HOST:-build-host}
  R=$(ssh "$PH" mktemp)
  scp -q "$W/hmi" "$PH:$R"; ssh "$PH" patchelf --add-needed libhb_tap.so "$R"
  scp -q "$PH:$R" "$W/hmi"; ssh "$PH" rm -f "$R"
fi
grep -v '^/opt/hb_\|^# homebrew launcher' "$STAGE/opt/launch.sh" > "$W/launch.sh"
printf '\n# homebrew launcher (emulator harness)\nHB_ENV_ANY=1 /opt/hb_envdump.sh &\nHB_ENV_ANY=1 /opt/hb_launcher %s &\n' "${HB_ARGS:-}" >> "$W/launch.sh"
"$HERE/capture.sh" --fw "$FW" --add "$W/hmi:opt/hmi" --add "$HB/libhb_tap.so:opt/lib/libhb_tap.so" \
  --add "$HB/hb_launcher:opt/hb_launcher" --add "$ROOT/tools/homebrew/hb_envdump.sh:opt/hb_envdump.sh" \
  --add "$W/launch.sh:opt/launch.sh" \
  --ui "${HB_UI:-$HERE/ui_menu.sh}" "$@" "$SD" "$TAG"
rm -f "$W/hmi" "$W/launch.sh"; rmdir "$W"

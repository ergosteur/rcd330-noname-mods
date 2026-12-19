#!/bin/bash
# Boot the RCD330 emulator with an SD image, attach a scripted host gdb (auto-continuing
# breakpoints, never interactive), drive the UI to Source -> SD card, collect logs.
#
#   capture.sh [options] <sd.img> <tag> [gdb-command-file]
#     --fakesink        swap the audio sink for fakesink so tracks really decode
#     --gst-logs        put every per-track GStreamer log on the serial console
#     --add SRC:DEST    replace/add a rootfs file (e.g. a patched opt/media); repeatable
#     --fw TAR          firmware .tar to test (staged into rcd330-fw's cache on first use).
#                       Default: the newest builds/*.tar (not *_min.tar) in this repo.
#     --fw-cache DIR    use an already-staged dir (zImage + rootfs.cpio.gz) instead
#     --wait N          seconds to wait for boot before touching the UI (default 150)
#     --post N          seconds to keep running after selecting SD (default 25)
#     --ui FILE         bash snippet to source after boot instead of the default
#                       Source -> SD sequence; it can call shot/tap/vip (see ui_tuner.sh)
# Results land in $EMU_OUT/run_<tag>/ (serial.log, gdb.log, s*.png, marks).
set -u
EMU=${RCD330_FW:-$HOME/github/rcd330-fw}
C=""; FW=""
WAIT=150; POST=25; OVARGS=(); UI=""
while [ $# -gt 0 ]; do
  case "$1" in
    --fakesink|--gst-logs) OVARGS+=("$1"); shift ;;
    --add) OVARGS+=(--add "$2"); shift 2 ;;
    --fw) FW=$2; shift 2 ;;
    --fw-cache) C=$2; shift 2 ;;
    --wait) WAIT=$2; shift 2 ;;
    --post) POST=$2; shift 2 ;;
    --ui) UI=$2; shift 2 ;;
    -*) echo "unknown option: $1" >&2; exit 1 ;;
    *) break ;;
  esac
done
[ $# -ge 2 ] || { sed -n 2,15p "$0" >&2; exit 1; }
SD=$1; TAG=$2
HERE=$(cd "$(dirname "$0")" && pwd)
if [ -z "$C" ]; then
  [ -n "$FW" ] || FW=$(ls -t "$HERE"/../../builds/*.tar 2>/dev/null | grep -v "_min\.tar$" | head -1)
  [ -f "$FW" ] || { echo "no firmware: pass --fw <tar> (or --fw-cache <dir>)" >&2; exit 1; }
  # same cache key as rcd330-fw's run_rcd330.sh / build_rootfs.sh
  FWDIR=$(cd "$(dirname "$FW")" && pwd -P); FWBASE=$(basename "$FW" .tar)
  C=$EMU/build/cache/${FWBASE}_$(printf '%s' "$FWDIR/$FWBASE.tar" | cksum | awk '{print $1}')
  # ...which drops the hash for tars inside rcd330-fw's own original-fw/ directory
  [ "$FWDIR" = "$(cd "$EMU" && pwd -P)/original-fw" ] && C=$EMU/build/cache/$FWBASE
  # The coding file pre-seeds /pss1,/pss2 in the rootfs. coding_en.json sets language en_US:
  # without a saved setup block the HMI's language is a boot race that often ends in zh_CN
  # (rcd330-fw docs/hmi-internals.md, "Language"). EMU_CODING overrides the file.
  CODING=${EMU_CODING:-$HERE/coding_en.json}
  CSUM=$(sha256sum < "$CODING" | cut -c1-16)
  if [ ! -f "$C/zImage" ] || [ ! -f "$C/rootfs.cpio.gz" ] || [ "$FW" -nt "$C/rootfs.cpio.gz" ] \
     || [ "$(cat "$C/.coding" 2>/dev/null)" != "$CSUM" ]; then
    "$EMU/tools/build_rootfs.sh" --fw "$FWDIR/$FWBASE.tar" --coding-file "$CODING" --force >&2 || exit 1
    echo "$CSUM" > "$C/.coding"
  fi
  echo "firmware: $FWBASE"
fi
GDBCMDS=${3:-$HERE/gdb_none.cmds}
OUT=${EMU_OUT:-/tmp/rcd330-emu}/run_$TAG
Q=$EMU/qemu
mkdir -p "$OUT"; rm -f "$OUT"/*
INITRD=$C/rootfs.cpio.gz
# Emulator-only: make the HMI's built-in default language English (hmi_default_en.py),
# so the boot-time language race cannot leave the UI in zh_CN. EMU_STOCK_LANG=1 skips it.
# It goes first, so an explicit --add ...:opt/hmi replaces it.
if [ -z "${EMU_STOCK_LANG:-}" ]; then
  [ -f "$C/stage/opt/hmi" ] || { echo "no $C/stage/opt/hmi to patch (set EMU_STOCK_LANG=1 to skip)" >&2; exit 1; }
  python3 "$HERE/hmi_default_en.py" "$C/stage/opt/hmi" "$OUT/hmi_en" || exit 1
  chmod 755 "$OUT/hmi_en"
  OVARGS=(--add "$OUT/hmi_en:opt/hmi" "${OVARGS[@]}")
fi
# Real-VIP mode: run pss without rcd330-fw's HAL shim, or it crashes at start and the VIP
# then goes silent 10 s later (pss_noshim.sh). EMU_STOCK_PSS=1 skips this.
if [ "${EMU_VIP:-real}" = real ] && [ -z "${EMU_STOCK_PSS:-}" ]; then
  [ -f "$C/stage/opt/pss" ] || { echo "no $C/stage/opt/pss (set EMU_STOCK_PSS=1 to skip)" >&2; exit 1; }
  OVARGS=(--add "$C/stage/opt/pss:opt/pss.real" --add "$HERE/pss_noshim.sh:opt/pss" "${OVARGS[@]}")
fi
if [ ${#OVARGS[@]} -gt 0 ]; then
  "$EMU/tools/emu_overlay.sh" --base "$C/rootfs.cpio.gz" --out "$OUT/initrd.cpio.gz" "${OVARGS[@]}" || exit 1
  INITRD=$OUT/initrd.cpio.gz
fi
PIDS=${EMU_OUT:-/tmp/rcd330-emu}/.pids
[ -f "$PIDS" ] && kill $(cat "$PIDS") 2>/dev/null; sleep 1
# rcd330-fw now runs the real vipImage.bin in a second QEMU (RH850) bridged to the
# main one over a unix socket; without it the unit never gets past VIP start-up.
# VIP_IMAGE overrides which vipImage.bin runs (default: the one in the firmware tar).
# Coding = rcd330-fw's PQ/VW default (tools/rcd330_coding.py): the VIP image is PQ-only,
# and with MQB coding the real VIP never brings the tuner up. VIP_CODING_HEX overrides.
# EMU_VIP selects the radio controller (VIP) model:
#   real (default) the merged QEMU running the real vipImage.bin in a second (RH850)
#        process. Media playback and the tuner both work (docs/reproducing.md).
#   sim  rcd330-fw's pre-merge QEMU (submodule commit 8246f768) with its simulated VIP;
#        needs the archived binary. Kept as a reference; older media results ran on it.
EMU_VIP=${EMU_VIP:-real}
SIMQ=${EMU_SIM_QEMU:-$EMU/build/qemu-system-arm.pre-merge-8246f768}
if [ "$EMU_VIP" = sim ]; then
  [ -x "$SIMQ" ] || { echo "EMU_VIP=sim needs $SIMQ: build rcd330-fw's qemu submodule at 8246f768 (docs/reproducing.md), or use EMU_VIP=real" >&2; exit 1; }
  SD_TAP="150 304"     # source popup rows: SD card, USB
else
  SD_TAP="150 182"     # source popup rows: SD card, USB, BT audio, AUX
fi
VIPIMG=${VIP_IMAGE:-$C/vipImage.bin}
[ "$EMU_VIP" = sim ] || [ -f "$VIPIMG" ] || { echo "no vipImage.bin at $VIPIMG (restage with --fw, or set VIP_IMAGE)" >&2; exit 1; }
# The VIP's data flash (its EEPROM) is a file, as in rcd330-fw's run_rcd330.sh. Default: a
# fresh one per run in $OUT (QEMU creates it); VIP_DFLASH=<file> keeps one across runs.
VIPSOCK=/tmp/rcd330_cap_$$.sock
if [ "${VIP_PLATFORM:-pq}" = mqb ]; then
  VIPG=(-global rcd330-vip.platform=2 -global rcd330-vip.brand=2 -global rcd330-vip.vehicle=56
        -global rcd330-vip.can-speed=1 -global rcd330-vip.speakers=4 -global rcd330-vip.eng-mode=0
        -global "rcd330-vip.part-num=5GD035280B "
        -global rcd330-vip.coding-hex=${VIP_CODING_HEX:-027300000000000000000000000000002F0018100000000000})
else
  VIPG=(-global rcd330-vip.platform=1 -global rcd330-vip.brand=2 -global rcd330-vip.vehicle=19
        -global rcd330-vip.can-speed=1 -global rcd330-vip.speakers=4 -global rcd330-vip.eng-mode=0
        -global "rcd330-vip.part-num=6RD035187B "
        -global rcd330-vip.coding-hex=${VIP_CODING_HEX:-0E000440040013})
fi
shot() { python3 $HERE/qmp_client.py screendump $OUT/$1.ppm >/dev/null 2>&1; }
tap()  { python3 $HERE/qmp_client.py tap $1 $2 >/dev/null 2>&1; }
drag() { python3 $HERE/qmp_client.py drag $1 $2 $3 $4 ${5:-12} >/dev/null 2>&1; }   # press at x0 y0, move to x1 y1, release
vip()  { printf '%s\n' "$1" | timeout 2 nc 127.0.0.1 4444 >/dev/null 2>&1; }
# gx CMD: run a shell command in the guest (EMU_VIP=real only), output to stdout
gx()   { python3 $HERE/guest_exec.py $OUT/cmd.sock "$1" ${2:-30}; }
stop_unit() { kill $QPID $GPID $VPID 2>/dev/null; sleep 1; rm -f "$VIPSOCK"; }
# Real mode: only start the ARM side paused under gdb when a gdb command file was given;
# otherwise it runs free, as under rcd330-fw's own launcher.
GDBFLAGS=""; [ "$GDBCMDS" != "$HERE/gdb_none.cmds" ] && GDBFLAGS="-s -S"
boot_unit() {
  if [ "$EMU_VIP" = sim ]; then
    setsid $SIMQ -L $Q/pc-bios -M rcd330 -smp 1 \
      -kernel "$C/zImage" -initrd "$INITRD" \
      -drive "if=sd,file=$SD,format=raw" \
      -append "console=ttymxc0,115200 lpj=1000000 rdinit=/sbin/init${EMU_APPEND:+ $EMU_APPEND}" \
      -display none -qmp tcp:127.0.0.1:4445,server=on,wait=off \
      -serial file:$OUT/serial.log \
      -chardev socket,id=vipctl,host=127.0.0.1,port=4444,server=on,wait=off \
      -global rcd330-vip.chardev=vipctl -global rcd330-vip.platform=2 -global rcd330-vip.brand=2 \
      -global rcd330-vip.vehicle=56 -global rcd330-vip.can-speed=1 -global rcd330-vip.speakers=4 \
      -global rcd330-vip.eng-mode=0 -global "rcd330-vip.part-num=5GD035280B " \
      -global rcd330-vip.coding-hex=027300000000000000000000000000002F0018100000000000 \
      -s -S > $OUT/qemu.log 2>&1 &
    QPID=$!; VPID=
    sleep 2
    kill -0 $QPID 2>/dev/null || { echo "QEMU exited at startup:" >&2; cat $OUT/qemu.log >&2; return 2; }
  else
    setsid $Q/build/qemu-system-arm -L $Q/pc-bios -M rcd330 -smp 1 \
      -kernel "$C/zImage" -initrd "$INITRD" \
      -drive "if=sd,index=0,file=$SD,format=raw" \
      -append "console=ttymxc0,115200 lpj=1000000 rdinit=/sbin/init${EMU_APPEND:+ $EMU_APPEND}" \
      -display none -qmp tcp:127.0.0.1:4445,server=on,wait=off \
      -serial file:$OUT/serial.log \
      -serial "unix:$OUT/cmd.sock,server=on,wait=off" \
      -chardev socket,id=vipctl,host=127.0.0.1,port=4444,server=on,wait=off \
      -chardev "socket,id=vipbr,path=$VIPSOCK,server=on,wait=off" -global rcd330-vip.bridge-chr=vipbr \
      -global rcd330-vip.chardev=vipctl "${VIPG[@]}" \
      $GDBFLAGS > $OUT/qemu.log 2>&1 &
    QPID=$!
    sleep 2
    kill -0 $QPID 2>/dev/null || { echo "QEMU exited at startup:" >&2; cat $OUT/qemu.log >&2; return 2; }
    setsid $Q/build/qemu-system-rh850 -M "rh850-f1l,dflash-file=${VIP_DFLASH:-$OUT/vip_dflash.bin}" -display none -serial none -monitor none \
      -chardev "socket,id=vipbr,path=$VIPSOCK,reconnect-ms=100" \
      -global rh850-f1l-csih-dmac.chardev=vipbr -kernel "$VIPIMG" ${VIP_QEMU_ARGS:-} > $OUT/qemu_vip.log 2>&1 &
    VPID=$!
    sleep 1
    kill -0 $VPID 2>/dev/null || { echo "qemu-system-rh850 exited at startup:" >&2; cat $OUT/qemu_vip.log >&2; kill $QPID; return 2; }
  fi
  cp "$GDBCMDS" $OUT/gdbcmds
  GPID=
  if [ "$EMU_VIP" = sim ] || [ -n "$GDBFLAGS" ]; then
    setsid gdb -q -nx -batch -x $OUT/gdbcmds > $OUT/gdb.log 2>&1 &
    GPID=$!
  else
    : > $OUT/gdb.log
  fi
  echo "$QPID $GPID $VPID" > "$PIDS"
  sleep $WAIT
  shot s0_boot
  tap 745 40; sleep 3; shot s1_dismiss
}
# The HMI's language is decided by a boot-time race and often ends in zh_CN, whatever is
# seeded (re-notes/emulator-harness.md, "Language race"). The scenarios tap fixed coordinates and
# read English labels, so reboot until the radio page shows the English "Empty" preset
# label (ink width 62 px; the zh_CN label is ~18 px). EMU_LANG_TRIES=1 disables the retry.
TRIES=${EMU_LANG_TRIES:-5}; n=1
# sim mode boots to the camera page, not the radio page, so the label check does not apply.
[ "$EMU_VIP" = sim ] && TRIES=1
while :; do
  boot_unit || exit 1
  W=$(magick $OUT/s1_dismiss.ppm -crop 130x30+35+288 +repage -threshold 50% -trim -format %w info: 2>/dev/null)
  if [ "${W:-0}" -ge 50 ] || [ $n -ge $TRIES ]; then break; fi
  echo "boot $n came up non-English (label width ${W:-?}); rebooting" >&2
  stop_unit; n=$((n+1))
done
[ "$EMU_VIP" = sim ] || echo "language: $([ "${W:-0}" -ge 50 ] && echo English || echo NOT-English) after $n boot(s)" | tee -a $OUT/marks
if [ -n "$UI" ]; then
  . "$UI"
else
echo "=== MARK media-key $(date +%s)" >> $OUT/marks
vip "BTN MEDIA 1"; sleep 0.3; vip "BTN MEDIA 0"; sleep 6; shot s2_media
tap 65 440; sleep 4; shot s3_source
echo "=== MARK sd-tap gdblines=$(wc -l < $OUT/gdb.log) seriallines=$(wc -l < $OUT/serial.log)" >> $OUT/marks
tap $SD_TAP; sleep $POST; shot s4_sd
echo "=== MARK end gdblines=$(wc -l < $OUT/gdb.log) seriallines=$(wc -l < $OUT/serial.log)" >> $OUT/marks
fi
for f in $OUT/*.ppm; do magick "$f" "${f%.ppm}.png" 2>/dev/null && rm -f "$f"; done
kill $QPID $GPID $VPID 2>/dev/null; rm -f "$PIDS" "$VIPSOCK"
rm -f $OUT/initrd.cpio.gz $OUT/hmi_en
sed 's/\x1b\[[0-9;]*m//g' $OUT/serial.log > $OUT/serial.clean
echo "results: $OUT"

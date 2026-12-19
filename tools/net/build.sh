#!/usr/bin/env bash
# Build dropbear (SSH server, key tool, scp, client) as one static multi-call binary for
# the unit: extracted/net/dropbearmulti. musl, no dependency on the unit's libraries,
# same toolchain as tools/homebrew/build.sh.
#
#   tools/net/fetch_dropbear.sh             # once: the source archive, pinned
#   tools/net/build.sh                      # uses $ZIG, extracted/zig/zig, or `zig`
#   tools/net/build.sh --ssh HOST           # build on HOST ($REMOTE_ZIG, default ~/.local/bin/zig)
#
# The unit's kernel has no Unix98 terminals (CONFIG_UNIX98_PTYS not set, LEGACY_PTYS=y),
# so configure is told there is no openpty() and no /dev/ptmx: dropbear then uses its
# code for the old /dev/ptyXX pairs. See docs/usb-ethernet-remote-shell.md.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
VER=2026.95
SRC="$ROOT/extracted/net/dropbear-$VER.tar.bz2"
OUT="$ROOT/extracted/net/dropbearmulti"
[[ -f "$SRC" ]] || { echo "missing $SRC: run tools/net/fetch_dropbear.sh" >&2; exit 1; }
STEPS='set -e
tar -xjf dropbear-'$VER'.tar.bz2
cd dropbear-'$VER'
cp ../localoptions.h localoptions.h
printf "#!/bin/sh\nexec %s cc -target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=soft \"\$@\"\n" "$ZIGBIN" > ../cc.sh; chmod +x ../cc.sh
printf "#!/bin/sh\nexec %s ar \"\$@\"\n" "$ZIGBIN" > ../ar.sh; chmod +x ../ar.sh
printf "#!/bin/sh\nexec %s ranlib \"\$@\"\n" "$ZIGBIN" > ../ranlib.sh; chmod +x ../ranlib.sh
CC="$PWD/../cc.sh" AR="$PWD/../ar.sh" RANLIB="$PWD/../ranlib.sh" CFLAGS="-Os -g0" LDFLAGS="-static -Wl,-s" \
  ac_cv_func_openpty=no ac_cv_search_openpty=no ac_cv_lib_util_openpty=no ac_cv_file___dev_ptmx=no ac_cv_file___dev_ptc=no \
  ./configure --host=arm-linux-musleabi --enable-static --disable-zlib --disable-pam --disable-syslog \
  --disable-lastlog --disable-utmp --disable-utmpx --disable-wtmp --disable-wtmpx --disable-pututline --disable-pututxline \
  --disable-shadow --enable-bundled-libtom >configure.log 2>&1 || { tail -30 configure.log; exit 1; }
grep -n "PTMX\|OPENPTY" config.h || true
make -j4 PROGRAMS="dropbear dropbearkey scp dbclient" MULTI=1 >make.log 2>&1 || { tail -40 make.log; exit 1; }
cp dropbearmulti ../dropbearmulti'
mkdir -p "$ROOT/extracted/net"
if [[ "${1:-}" == "--ssh" ]]; then
    HOST="${2:?--ssh needs a host}"
    RDIR="$(ssh "$HOST" mktemp -d)"
    scp -q "$SRC" "$HERE/localoptions.h" "$HOST:$RDIR/"
    ssh "$HOST" "cd $RDIR && ZIGBIN=\$(readlink -f ${REMOTE_ZIG:-~/.local/bin/zig}) && export ZIGBIN && sh -c '$STEPS'"
    scp -q "$HOST:$RDIR/dropbearmulti" "$OUT"
    ssh "$HOST" "rm -rf -- $RDIR/dropbear-$VER && rm -f -- $RDIR/dropbear-$VER.tar.bz2 $RDIR/localoptions.h $RDIR/cc.sh $RDIR/ar.sh $RDIR/ranlib.sh $RDIR/dropbearmulti && rmdir $RDIR"
else
    if [[ -z "${ZIG:-}" && -x "$ROOT/extracted/zig/zig" ]]; then ZIG="$ROOT/extracted/zig/zig"; fi
    ZIG="${ZIG:-zig}"
    command -v "$ZIG" >/dev/null || { echo "zig not found: run tools/fetch_zig.sh, set \$ZIG, or use --ssh HOST" >&2; exit 1; }
    W="$(mktemp -d)"
    cp "$SRC" "$HERE/localoptions.h" "$W/"
    ( cd "$W" && ZIGBIN="$(readlink -f "$(command -v "$ZIG")")" && export ZIGBIN && sh -c "$STEPS" )
    cp "$W/dropbearmulti" "$OUT"
    echo "work directory left at $W"
fi
chmod +x "$OUT"
file "$OUT"; ls -l "$OUT"

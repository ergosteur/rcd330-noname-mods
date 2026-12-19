#!/bin/sh
# netshell app wrapper.
#
# The launcher's app loader records only a one-line run summary for an app (unlike the
# Network *menu* entry, which saves the full network_NNN.txt), so hb_net.sh's output would
# be lost when it is run as the netshell homebrew app. This wrapper captures the full output
# plus a little post-run state to run.log on the drive, where it can be read afterwards.
#
# Staged as homebrew/apps/netshell/run.sh with app.ini "args=run.sh". The loader chdir's to
# the app dir and sets HB_APPDIR, so cwd holds hb_net.sh and run.log is written here. Leaves
# hb_net.sh itself untouched (the baked Network menu entry still logs via the launcher).
LOG=run.log
{
    echo "=== netshell run: $(date 2>/dev/null) ==="
    echo "cwd=$(pwd) HB_APPDIR=$HB_APPDIR"
    echo
    sh hb_net.sh start
    rc=$?
    echo
    echo "=== hb_net.sh exit $rc ==="
    echo "=== ifconfig -a ==="; ifconfig -a 2>&1
    echo "=== /proc/modules (usbnet/asix) ==="; grep -E "usbnet|asix" /proc/modules 2>&1
    echo "=== /sys/class/net ==="; ls /sys/class/net 2>&1
    echo "=== id ==="; id 2>&1
    echo "=== authorized_keys dir(s) and perms ==="
    for d in /run/hbnet /dev/hbnet /dev/shm/hbnet /tmp/hbnet; do
        [ -e "$d/authorized_keys" ] && ls -ld "$d" "$d/authorized_keys" 2>&1
    done
    echo "=== dropbear.log (auth reasons; this build logs to stderr) ==="; cat /dev/shm/hbnet/dropbear.log /tmp/hbnet/dropbear.log 2>/dev/null
    echo "=== dmesg tail ==="; dmesg 2>/dev/null | tail -n 40
} > "$LOG" 2>&1
sync 2>/dev/null
echo "netshell: wrote $LOG on the drive"

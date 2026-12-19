# capture.sh --ui scenario for the network script (docs/usb-ethernet-remote-shell.md).
# SD image: homebrew/net/authorized_keys with any OpenSSH public key line, e.g.
#   tools/emu/make_sd.sh test-media/sd/sd_net.img ~/.ssh/id_ed25519.pub:homebrew/net/authorized_keys
# Run on a --homebrew --net-shell build, or on an older build with
#   --add extracted/homebrew/hb_launcher:opt/hb_launcher --add extracted/net/dropbearmulti:opt/dropbearmulti \
#   --add tools/net/hb_net.sh:opt/hb_net.sh
#
# The emulator runs the unit's own kernel, so loading the firmware's modules is a real
# check; it has no USB Ethernet adapter, so the server is tried on the loopback
# interface, with dropbear's own client (dbclient) as the other end.
#   net_modules.txt   insmod usbnet.ko and asix.ko: do they load on this kernel
#   n1                launcher: Network entry (second page of the menu), no adapter
#   net_lo.txt        HB_NET_IF=lo hb_net.sh start, then logins from the guest itself:
#                     a command without a terminal, one with a terminal, scp
viphold() { ( for st in "$@"; do printf '%s\n' "${st%%|*}"; sleep "${st##*|}"; done ) | timeout 30 nc 127.0.0.1 4444 >/dev/null 2>&1 & }
chord() { viphold "BTN SETUP 1|0.2" "BTN PHONE 1|$1" "BTN PHONE 0|0.1" "BTN SETUP 0|0.5"; }
BACK="749 31"; ROW1="300 99"; DOWN="749 443"
gx 'cat /proc/modules; for m in /mirrorlink/usbnet.ko /opt/asix.ko; do echo "== insmod $m"; insmod $m; echo "exit code $?"; done; cat /proc/modules; dmesg | tail -n 8; rmmod asix; rmmod usbnet; echo "after rmmod:"; cat /proc/modules' 60 > $OUT/net_modules.txt
chord 3; sleep 5
tap $DOWN; sleep 2; shot n0_menu_page2
tap $ROW1; sleep 45; shot n1_network
tap $DOWN; sleep 2; shot n2_network_more
tap $BACK; sleep 2; tap $BACK; sleep 3
gx 'HB_NET_IF=lo sh /opt/hb_net.sh start 2>&1; S=/tmp/hbnet; [ -d /dev/shm ] && S=/dev/shm/hbnet; PATH=$PATH:$S/bin; echo "##### client key"; dropbearkey -t ed25519 -f $S/ck 2>&1 | grep "^ssh-" >> $S/authorized_keys; echo "##### command without a terminal"; dbclient -y -i $S/ck -p 22 root@127.0.0.1 "id; uname -a; echo PATH=\$PATH; echo plain-ok" 2>&1; echo "exit $?"; echo "##### command with a terminal"; dbclient -y -t -i $S/ck -p 22 root@127.0.0.1 "tty; echo tty-ok" 2>&1 </dev/null; echo "exit $?"; echo "##### scp"; echo hello > $S/src.txt; scp -S $S/bin/dbclient -i $S/ck -P 22 $S/src.txt root@127.0.0.1:$S/dst.txt 2>&1; cat $S/dst.txt; echo "##### wrong key"; dropbearkey -t ed25519 -f $S/bad >/dev/null 2>&1; dbclient -y -i $S/bad -p 22 root@127.0.0.1 "echo SHOULD-NOT-RUN" 2>&1 </dev/null; echo "exit $?"; echo "##### server log"; cat $S/dropbear.log; sh /opt/hb_net.sh status; ls -la /dev/ptyp0 /dev/ttyp0 /dev/ptmx 2>&1' 120 > $OUT/net_lo.txt
gx 'cat /dev/shm/hb.log /tmp/hb.log 2>/dev/null | tail -n 30; ls -la /tmp/race/mount/base/*/homebrew/net /tmp/race/mount/base/*/homebrew/reports' 30 > $OUT/hb.txt

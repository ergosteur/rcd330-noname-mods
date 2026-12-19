#!/bin/sh
# hb_net.sh: bring up a USB Ethernet adapter and an SSH server on the unit, for test
# sessions. Installed as /opt/hb_net.sh by the patcher's --net-shell option, with
# /opt/dropbearmulti (tools/net/build.sh). docs/usb-ethernet-remote-shell.md.
#
#   hb_net.sh start     (the launcher's "Network" entry) do everything below, print each step
#   hb_net.sh status    addresses, modules, whether the server runs
#   hb_net.sh stop      stop the server, take the interface down
#   hb_net.sh deconfig|bound|renew|...   called back by udhcpc (-s), sets the address
#
# Nothing is started unless a drive carries a folder homebrew/net with a file
# authorized_keys (OpenSSH public keys, one per line). Only those keys can log in; there
# are no passwords. Optional file homebrew/net/config, lines "name=value":
#   ip=192.168.77.2        address used when no DHCP server answers (or dhcp=no)
#   netmask=255.255.255.0
#   dhcp=yes               yes: ask for an address first, about 10 s
#   port=22
# The host key is kept in homebrew/net/hostkey on the drive (made on first start), so
# that the unit keeps one identity. Nothing is written to the unit's flash: scratch
# files are in /dev/shm/hbnet (tmpfs; /tmp/hbnet where there is no /dev/shm).
#
# Adapter: the only driver in the firmware is /opt/asix.ko (ASIX AX88772 family, e.g.
# Apple A1277). HB_NET_IF=<interface> skips the module and DHCP steps and uses that
# interface as it is (for the emulator: HB_NET_IF=lo).
#
# Apple-VID gotcha (seen on the unit 2026-12-18): an Apple USB Ethernet Adapter enumerates
# as 05ac:1402, and the firmware's iAP/CarPlay handler (process "media", media_player, which
# matches vendor 0x05ac) grabs it through usbfs before asix can bind, so no interface
# appears (kernel log: "process NNN (media) did not claim interface 0 before use"; asix ends
# with 0 devices). asix.ko *does* list 05ac:1402, so the driver is capable; the problem is
# the race/claim. If the first wait finds no interface, force_bind_asix() sets the device's
# configuration (re-triggers driver match) and binds the interface to asix by hand. The
# clean fix is a NON-Apple ASIX dongle (e.g. 0b95:7720/772a), which the iAP handler ignores.

case "$1" in
    deconfig) ifconfig "$interface" 0.0.0.0 up; exit 0;;
    bound|renew)
        ifconfig "$interface" "$ip" ${subnet:+netmask "$subnet"} up
        for r in $router; do route add default gw "$r" dev "$interface" 2>/dev/null; break; done
        exit 0;;
    leasefail|nak) exit 0;;
esac

if [ -d /dev/shm ]; then S=/dev/shm/hbnet; else S=/tmp/hbnet; fi
MULTI=/opt/dropbearmulti
[ -n "$HB_NET_MULTI" ] && MULTI=$HB_NET_MULTI
SELF=$0
case "$SELF" in /*) ;; *) SELF=/opt/hb_net.sh;; esac

say() { echo "$*"; }
step() { echo; echo "== $*"; }

find_netdir() {
    while read -r dev mnt fs rest; do
        case "$fs" in vfat|msdos) ;; *) continue;; esac
        [ -d "$mnt/homebrew/net" ] && { echo "$mnt/homebrew/net"; return; }
    done < /proc/mounts
}

iface_now() {
    [ -n "$HB_NET_IF" ] && { echo "$HB_NET_IF"; return; }
    for d in /sys/class/net/eth*; do [ -e "$d" ] && { echo "${d##*/}"; return; }; done
}

addr_of() { ifconfig "$1" 2>/dev/null | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p'; }

running() { [ -f "$S/dropbear.pid" ] && kill -0 "$(cat "$S/dropbear.pid")" 2>/dev/null; }

# ASIX-family vendor IDs from asix.ko's device table. Apple (05ac) is restricted to the
# A1277 adapter's product id so a real iPhone/iPod (also 05ac) is never touched here.
asix_vid_wanted() {
    case "$1" in
        05ac) [ "$2" = 1402 ];;
        0b95|0db0|14ea|050d|04bb|1737|2001|07d1|1557|13b1|0789|04f1|1631|1189|07aa|0df6|6189|0411|0557|08dd|07b8|0846|077b) return 0;;
        *) return 1;;
    esac
}

dump_usb() {
    say "-- USB devices and interface drivers:"
    for dev in /sys/bus/usb/devices/*; do
        [ -f "$dev/idVendor" ] || continue
        vid=$(cat "$dev/idVendor" 2>/dev/null); pid=$(cat "$dev/idProduct" 2>/dev/null)
        cfg=$(cat "$dev/bConfigurationValue" 2>/dev/null); prod=$(cat "$dev/product" 2>/dev/null)
        say "  $vid:$pid ${dev##*/} cfg=${cfg:-?} ${prod:+($prod)}"
        for intf in "$dev":*; do
            [ -d "$intf" ] || continue
            drv=none; [ -L "$intf/driver" ] && { drv=$(readlink "$intf/driver"); drv=${drv##*/}; }
            say "      intf ${intf##*/} class=$(cat "$intf/bInterfaceClass" 2>/dev/null) driver=$drv"
        done
    done
}

# The iAP/CarPlay handler ("media") opens any Apple-VID device through usbfs, which can
# leave the adapter unconfigured or its interface unbound, so asix never attaches when it
# is insmod'd after the device is already present. Recover: set a configuration (this
# re-triggers driver matching) and, failing that, bind the interface to asix by hand.
force_bind_asix() {
    for dev in /sys/bus/usb/devices/*; do
        [ -f "$dev/idVendor" ] || continue
        vid=$(cat "$dev/idVendor" 2>/dev/null); pid=$(cat "$dev/idProduct" 2>/dev/null)
        asix_vid_wanted "$vid" "$pid" || continue
        say "trying to attach asix to $vid:$pid at ${dev##*/}"
        cfg="$dev/bConfigurationValue"; cur=$(cat "$cfg" 2>/dev/null)
        if [ -f "$cfg" ] && { [ "$cur" = 0 ] || [ -z "$cur" ]; }; then
            say "  unconfigured (cfg=${cur:-empty}); setting configuration 1"; echo 1 > "$cfg" 2>&1; sleep 2
        fi
        for intf in "$dev":*; do
            [ -d "$intf" ] || continue
            drv=; [ -L "$intf/driver" ] && { drv=$(readlink "$intf/driver"); drv=${drv##*/}; }
            [ "$drv" = asix ] && { say "  ${intf##*/} already on asix"; continue; }
            [ -n "$drv" ] && { say "  unbinding ${intf##*/} from $drv"; echo "${intf##*/}" > "/sys/bus/usb/drivers/$drv/unbind" 2>&1; }
            say "  binding ${intf##*/} to asix"; echo "${intf##*/}" > /sys/bus/usb/drivers/asix/bind 2>&1
        done
    done
}

status() {
    IF=$(iface_now)
    step "status"
    say "interface: ${IF:-none}"
    [ -n "$IF" ] && ifconfig "$IF" 2>&1
    say "modules: $(grep -c . /proc/modules 2>/dev/null) loaded"; grep "usbnet\|asix" /proc/modules 2>/dev/null
    if running; then say "SSH server: running, pid $(cat "$S/dropbear.pid")"; else say "SSH server: not running"; fi
}

if [ "$1" = status ]; then status; exit 0; fi

if [ "$1" = stop ]; then
    step "stop"
    if running; then kill "$(cat "$S/dropbear.pid")"; say "server stopped"; else say "server was not running"; fi
    IF=$(iface_now)
    [ -n "$IF" ] && [ -z "$HB_NET_IF" ] && ifconfig "$IF" down && say "$IF down"
    exit 0
fi

[ "$1" = start ] || { sed -n 2,9p "$0"; exit 1; }

say "Network: USB Ethernet and SSH server"
date 2>/dev/null

step "configuration on the drive"
NETDIR=$(find_netdir)
if [ -z "$NETDIR" ]; then
    say "No folder homebrew/net on a drive. Nothing was started."
    say "Create homebrew/net/authorized_keys (OpenSSH public key lines) on the drive."
    exit 0
fi
say "folder: $NETDIR"
if [ ! -s "$NETDIR/authorized_keys" ]; then
    say "No file authorized_keys in it (or it is empty). Nothing was started:"
    say "without a key nobody could log in."
    exit 0
fi
IP=192.168.77.2; MASK=255.255.255.0; DHCP=yes; PORT=22
if [ -f "$NETDIR/config" ]; then
    while IFS='=' read -r k v; do
        v=$(printf '%s' "$v" | sed 's/[^0-9A-Za-z.]*$//')        # no tr here: the emulator has none
        case "$v" in *[!0-9A-Za-z.]*|"") continue;; esac
        case "$k" in ip) IP=$v;; netmask) MASK=$v;; dhcp) DHCP=$v;; port) PORT=$v;; esac
    done < "$NETDIR/config"
fi
say "fallback address $IP netmask $MASK, DHCP first: $DHCP, port $PORT"

mkdir -p "$S/bin" && chmod 700 "$S"
[ -x "$MULTI" ] || { say "$MULTI is missing: this build has no SSH server."; exit 0; }
for n in dropbear dropbearkey scp dbclient; do ln -sf "$MULTI" "$S/bin/$n"; done

step "network interface"
IF=$(iface_now)
if [ -n "$HB_NET_IF" ]; then
    say "using $IF as it is (HB_NET_IF)"
elif [ -n "$IF" ]; then
    say "$IF is already there"
else
    say "modules before:"; cat /proc/modules
    if ! grep -q "^usbnet " /proc/modules; then
        for m in /mirrorlink/usbnet.ko /opt/usbnet.ko; do
            [ -f "$m" ] || continue
            say "insmod $m"; insmod "$m" 2>&1 && break
        done
    fi
    if ! grep -q "^asix " /proc/modules; then say "insmod /opt/asix.ko"; insmod /opt/asix.ko 2>&1; say "exit code $?"; fi
    grep "usbnet\|asix" /proc/modules
    n=0
    while [ $n -lt 10 ]; do IF=$(iface_now); [ -n "$IF" ] && break; sleep 1; n=$((n + 1)); done
    if [ -z "$IF" ]; then
        say "no interface after ${n}s; the iAP/CarPlay handler may hold an Apple-VID adapter. Forcing asix."
        dump_usb
        force_bind_asix
        n=0
        while [ $n -lt 8 ]; do IF=$(iface_now); [ -n "$IF" ] && break; sleep 1; n=$((n + 1)); done
    fi
    if [ -z "$IF" ]; then
        say "No Ethernet interface appeared, even after forcing asix."
        dump_usb
        say "-- kernel log, last 30 lines:"; dmesg 2>/dev/null | tail -n 30
        exit 0
    fi
    say "$IF appeared after $n s"
fi

step "address"
if [ -z "$HB_NET_IF" ]; then
    ifconfig "$IF" up 2>&1
    A=""
    if [ "$DHCP" = yes ]; then
        say "asking for an address (DHCP)..."
        udhcpc -i "$IF" -n -q -t 5 -T 2 -s "$SELF" 2>&1
        A=$(addr_of "$IF")
    fi
    if [ -z "$A" ]; then
        say "no DHCP address: setting $IP"
        ifconfig "$IF" "$IP" netmask "$MASK" up 2>&1
    fi
fi
A=$(addr_of "$IF")
ifconfig "$IF" 2>&1
[ -f "/sys/class/net/$IF/carrier" ] && say "link (carrier): $(cat "/sys/class/net/$IF/carrier" 2>/dev/null)"

step "terminals"
# the kernel has the old terminal pairs only (no /dev/ptmx); make the nodes if mdev did not
if [ -e /dev/ptmx ]; then say "/dev/ptmx exists"; fi
if [ -e /dev/ptyp0 ] && [ -e /dev/ttyp0 ]; then say "/dev/ptyp0 and /dev/ttyp0 exist"
else
    i=0
    for c in 0 1 2 3 4 5 6 7; do
        [ -e /dev/ptyp$c ] || mknod /dev/ptyp$c c 2 $i 2>/dev/null
        [ -e /dev/ttyp$c ] || mknod /dev/ttyp$c c 3 $i 2>/dev/null
        i=$((i + 1))
    done
    if [ -e /dev/ptyp0 ]; then say "made /dev/ptyp0-7 and /dev/ttyp0-7"; else say "could not make terminal nodes: only commands without a terminal will work"; fi
fi

step "SSH server"
# dropbear walks every parent directory of authorized_keys and refuses the key if any
# component is writable by group or others (src/svr-authpubkey.c checkpubkeyperms). /dev/shm
# and /tmp are 1777, so a key staged there is always rejected. Stage it instead under a base
# that is root-owned and not group/other-writable all the way up: /dev or /run (755 root,
# RAM-backed, so no flash wear). The read-only rootfs (/root, its natural home) is not an
# option. The key dir and file are made by root (this runs as root), 700/600.
AKDIR=
for b in /run /dev /var; do
    [ -d "$b" ] || continue
    set -- $(ls -ld "$b" 2>/dev/null); m=$1                   # perms string, e.g. drwxr-xr-x
    case "$m" in ?????w????|????????w?) continue;; esac       # skip if group- or other-writable
    mkdir -p "$b/hbnet" 2>/dev/null || continue
    chmod 700 "$b/hbnet" 2>/dev/null
    AKDIR="$b/hbnet"; break
done
[ -z "$AKDIR" ] && { AKDIR="$S"; say "warning: no clean-perm base found; using $S (dropbear may reject the keys)"; }
say "authorized_keys dir: $AKDIR"
sed 's/\r$//' "$NETDIR/authorized_keys" > "$AKDIR/authorized_keys"
chmod 600 "$AKDIR/authorized_keys"
say "$(grep -c '^ssh-\|^ecdsa-\|^sk-' "$AKDIR/authorized_keys") key line(s) in authorized_keys"
if [ -s "$NETDIR/hostkey" ]; then
    cat "$NETDIR/hostkey" > "$S/hostkey"; say "host key from the drive"
else
    rm -f "$S/hostkey"
    "$S/bin/dropbearkey" -t ed25519 -f "$S/hostkey" 2>&1 | grep -i "fingerprint\|error"
    cat "$S/hostkey" > "$NETDIR/hostkey" 2>/dev/null && say "new host key, saved to the drive" || say "new host key (could not be saved to the drive)"
fi
chmod 600 "$S/hostkey"
if running; then
    say "already running, pid $(cat "$S/dropbear.pid")"
else
    # Detach dropbear's std fds from the caller: it daemonises but would otherwise inherit
    # our stdout, and when the launcher's Network entry reads this script through a pipe,
    # that open fd keeps the pipe from ever reaching EOF -> the launcher hangs on the
    # "Starting..." screen. Redirect stdin/out/err to the log so the pipe closes when we exit.
    "$S/bin/dropbear" -r "$S/hostkey" -D "$AKDIR" -p "$PORT" -P "$S/dropbear.pid" </dev/null >>"$S/dropbear.log" 2>&1
    sleep 1
    if running; then say "started, pid $(cat "$S/dropbear.pid")"; else say "did not start:"; tail -n 5 "$S/dropbear.log" 2>/dev/null; fi
fi

echo
if running && [ -n "$A" ]; then
    echo "READY: ssh -p $PORT root@$A"
else
    echo "NOT READY (address: ${A:-none})"
fi

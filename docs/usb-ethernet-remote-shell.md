# USB Ethernet and a remote shell on the unit

Status (2026-12-19): implemented as patcher option `--net-shell` (build 5.9.9.49),
checked in the emulator (see "Implementation" and "Emulator results"), and **confirmed
on the unit (2026-12-19): a key-only root shell over USB Ethernet works**, reached with
no reflash via the `netshell` homebrew app (see "On the unit: root shell confirmed"). The
first part of this document is the static analysis the implementation is based on.
Question: can a USB Ethernet adapter behind a hub give network access to the unit, for a
remote shell during tests.

> Superseded (2026-12-19): the earlier status said "Nothing here has been tried on the
> unit." It has now been confirmed on the unit; see "On the unit: root shell confirmed".

## Setting it up (end user)

The remote shell is key-only; there are no passwords, and nothing listens unless a drive
asks for it. On a build made with `--homebrew --net-shell`:

1. Make an SSH key if you do not have one: `ssh-keygen -t ed25519`.
2. On the USB stick or SD card, create a folder `homebrew/net/` and inside it a file
   `authorized_keys`. Paste your **public** key into it (the contents of
   `~/.ssh/id_ed25519.pub`), one key per line. Only these keys can log in.
3. Plug an ASIX AX88772-family USB 10/100 Ethernet adapter into the unit's phone-port USB
   (through a hub, so the drive stays connected too; see "Hardware" / the adapter IDs in
   "What a first trial would consist of"), and connect it to your computer with an Ethernet
   cable. Give your computer's wired interface a static address such as `192.168.77.1/24`.
4. In the launcher, open the **Network** entry. It loads the driver and starts the SSH
   server; the screen shows `READY: ssh -p 22 root@<address>` (the unit falls back to
   `192.168.77.2` if it gets no DHCP lease), or a reason if it could not start.
5. From your computer: `ssh root@192.168.77.2`. You get a root shell.

Optional `homebrew/net/config` (lines `name=value`): `ip=`, `netmask=`, `dhcp=yes|no`,
`port=`. The host key is kept at `homebrew/net/hostkey` (created on first start). **This
gives a root shell to anyone holding a listed key — only enable it when you want it.**

## Summary

| Part | Finding | Status |
|---|---|---|
| Kernel network stack | `CONFIG_INET=y`, `CONFIG_PACKET=y`, `CONFIG_MII=y` | confirmed (kernel configuration) |
| USB network framework | `CONFIG_USB_USBNET=m`; `usbnet.ko` is shipped and loads on the unit (`lsmod` of the first launcher run: `usbnet`, `cdc_ncm`) | confirmed |
| Adapter driver | `opt/asix.ko` (ASIX AX8817x/AX88772/AX88178) is shipped; no other adapter driver is | confirmed (package) |
| `asix.ko` loads on this kernel | all symbol versions that can be compared match; `insmod` succeeds on the same kernel image in the emulator | confirmed in the emulator and on the unit (2026-12-19) |
| Adapter attaches and `eth0` appears | an Apple `05ac:1402` adapter is first grabbed by the iAP handler via usbfs; `force_bind_asix()` unbinds it from usbfs and binds it to `asix` | confirmed on the unit (2026-12-19) |
| Hub on the phone port | hub driver is part of the USB core; behaviour of the stock software with a hub is unknown | not checked (the unit trial used a direct cable, no hub) |
| Interactive login (`telnetd`) | BusyBox has `telnetd`, but the kernel has no `/dev/ptmx` (`CONFIG_UNIX98_PTYS` not set; no such node in the emulator either) | expected not to work, not tried |
| SSH server | dropbear, statically linked, added by `--net-shell` | confirmed on the unit (2026-12-19): key login reaches a root shell; emulator also verified commands and `scp` over loopback |

## Kernel configuration

Read from the kernel image of the package (`kernelImage`, u-boot image
`Linux-3.0.35-5.1.10-g3847f9f`): the gzip payload at offset 18600 contains the
`IKCFG_ST` block (the same text as `/proc/config.gz` on the unit).

| Option | Value |
|---|---|
| `CONFIG_USB_USBNET` | m |
| `CONFIG_USB_NET_AX8817X` | m (module shipped: `opt/asix.ko`) |
| `CONFIG_USB_NET_CDCETHER`, `CDC_EEM`, `CDC_SUBSET`, `NET1080`, `ZAURUS` | m, modules not shipped |
| `CONFIG_USB_NET_CDC_NCM` | m (module shipped: `opt/cdc_ncm.ko`, `mirrorlink/cdc_ncm.ko`) |
| `CONFIG_USB_NET_RNDIS_HOST`, `SMSC75XX`, `SMSC95XX`, `DM9601`, `MCS7830`, `CONFIG_USB_RTL8150` | not set |
| `CONFIG_UNIX98_PTYS` | not set |
| `CONFIG_LEGACY_PTYS` | y |
| `CONFIG_USB_OTG`, `CONFIG_USB_EHCI_ARC_OTG`, `CONFIG_USB_SUSPEND` | y |

Realtek RTL8152/8153 and ASIX AX88179 adapters (most adapters sold today) have no
driver in a 3.0 kernel at all. A driver for them would have to be built against the
matching Freescale 3.0.35 tree with matching symbol versions (see
`android-auto-carplay.md`, "Modules shipped"): not attempted.

## `opt/asix.ko`

25,916 bytes, "ASIX AX8817X based USB 2.0 Ethernet Devices", depends on `usbnet`,
version string `3.0.35-00009-gafa8214 SMP preempt mod_unload modversions ARMv7 p2v8`
(not the running kernel's release; the same holds for the modules that do load). 31
device ids, among them `0B95:7720` (AX88772), `0B95:772A` (AX88772A), `0B95:772B`
(AX88772B), `0B95:7E2B`, `0B95:1780` (AX88178), `0B95:1720` (AX88172), `05AC:1402`
(Apple USB Ethernet), `2001:3C05`/`07D1:3C05` (D-Link DUB-E100 B1), `13B1:0018`
(Linksys USB200M v2), `0411:006E`, `0411:003D` (Buffalo), `0846:1040` (Netgear FA120),
`050D:5055` (Belkin).

Symbol versions (`modprobe --dump-modversions`): the module imports 59 symbols.

- 45 of them are also imported by modules known to load on the unit (`cdc_ncm.ko`,
  `g_iap_ncm_audio.ko`, `mirrorlink/usbnet.ko`): all 45 have the same version.
- Its `usbnet_*` imports that were compared (`usbnet_probe`, `_disconnect`, `_open`,
  `_stop`, `_start_xmit`, `_skb_return`, `_get_endpoints`, `_suspend`, `_resume`) equal
  the versions exported by both shipped `usbnet.ko` files.
- Not comparable this way (no loading module imports them): `bitrev32`,
  `generic_mii_ioctl`, `mii_check_media`, `kmemdup`, `memmove`, `msleep`, and
  `usbnet_change_mtu`, `_defer_kevent`, `_get_drvinfo`, `_tx_timeout`,
  `_unlink_rx_urbs` (the last group was not looked up in `usbnet.ko`).

Nothing in the stock software loads `asix.ko` (not checked exhaustively: `launch.sh`
loads `usbnet.ko` and `cdc_ncm.ko` only, per `android-auto-carplay.md`).

## Shell access

- BusyBox on the unit (1.20.2, applet list from the environment dump of 5.9.9.36) has
  `ifconfig`, `udhcpc`, `udhcpd`, `telnetd`, `ftpd`, `tftp`, `nc`, `tcpsvd`, `httpd`,
  `inetd`. The package has init scripts for `dropbear` and `sshd` but no such binary.
- `telnetd`: the BusyBox binary of the emulator root file system (not compared with
  the unit's) contains `/dev/ptmx` and "ptsname error (is /dev/pts mounted?)", i.e. it
  is built for Unix98 terminals, which this kernel does not have. **Hypothesis:** an
  interactive telnet login fails with "can't find free pty".
- A command channel needs no terminal: an SSH server that runs commands without a
  terminal (`ssh host command`, `scp`) would do. A statically linked dropbear (musl,
  same toolchain as `hb_launcher`) added to the package is the candidate. Not built.

## What a first trial would consist of

1. An adapter with an AX88772-family chip (10/100, USB 2.0) and a hub on the phone port.
   A plain non-Apple ASIX adapter (USB ID `0b95:77xx`) avoids the iAP/CarPlay grab (finding 1
   below). A known-good off-the-shelf example is the TRENDnet TU2-ET100 (AX88772A), which per
   TRENDnet's driver reports `0b95:7720` — in `asix.ko`'s table; verify with `lsusb`, as
   hardware revisions can instead report `0b95:772a`/`772b`, which are also supported.
2. A script started from the launcher or from a marker file on the drive (so that
   nothing listens unless the drive asks for it): `insmod /opt/usbnet.ko` (if not
   loaded), `insmod /opt/asix.ko`, wait for `eth0`, `ifconfig eth0 <fixed address>`
   or `udhcpc`, start the server. Output of each step to a report file on the drive.
3. No writes to the unit's flash; host keys and `authorized_keys` on the drive or in
   `/dev/shm`.

Open: whether the stock software disturbs or is disturbed by a hub, whether the port
supplies enough current for hub, drive and adapter, and the 14 symbols above.

Alternative not analysed: the unit as the USB device (`opt/g_ether.ko`, "RNDIS/Ethernet
Gadget", is shipped) on a cable straight to a computer. It needs the port switched to
device role (`driver/usbroleswitch`, used for CarPlay) and takes the port away from the
USB drive.

## Implementation (`--net-shell`, build 5.9.9.49)

| Part | File | Notes |
|---|---|---|
| SSH server | `/opt/dropbearmulti` (664,900 bytes) | dropbear 2026.95, one static musl binary acting as `dropbear`, `dropbearkey`, `scp`, `dbclient`. Source fetched by `tools/net/fetch_dropbear.sh` (pinned SHA-256), built by `tools/net/build.sh` with the options in `tools/net/localoptions.h`: no password logins, no forwarding of agent or X11, no sftp. Licence text added as `/opt/licenses/dropbear-LICENSE.txt` |
| Start script | `/opt/hb_net.sh` (`tools/net/hb_net.sh`) | `start`, `status`, `stop`; also the callback of `udhcpc` |
| Launcher | seventh main menu entry "Network (USB Ethernet, SSH)", on the second page | runs `hb_net.sh start`, shows its output and saves it as report `network_NNN.txt` |

The same `hb_net.sh` can also be run from a drive as a homebrew app (`netshell`) through
the launcher's Apps menu, with no reflash — the net infrastructure (`/opt/dropbearmulti`,
`/opt/asix.ko`) is already baked into 5.9.9.50 and apps run as root. This is how an updated
script (e.g. the force-`asix`-bind change for the Apple adapter noted in the trial section
below, documented in the `tools/net/hb_net.sh` header) is iterated without rebuilding the
firmware; see [`running-homebrew-apps.md`](running-homebrew-apps.md) ("Worked example: the
`netshell` app").

Nothing starts at boot. The script does nothing unless a drive has
`homebrew/net/authorized_keys` (OpenSSH public key lines); only those keys can log in,
as root (see the account-state note below). Steps of `start`, each printed:

1. Read `homebrew/net/config` if present (`ip=`, `netmask=`, `dhcp=yes|no`, `port=`;
   defaults `192.168.77.2`, `255.255.255.0`, `yes`, `22`).
2. `insmod /mirrorlink/usbnet.ko` (or `/opt/usbnet.ko`) unless loaded, `insmod
   /opt/asix.ko`, wait up to 15 s for an `eth*` interface. If none appears: USB device
   list and the last 30 kernel log lines, then stop.
3. Address: `udhcpc -n -q -t 5 -T 2` (about 10 s); if that gives none, the fixed
   address.
4. Terminal nodes `/dev/ptyp0-7`, `/dev/ttyp0-7` made if missing.
5. Host key: `homebrew/net/hostkey` from the drive, or a new Ed25519 key that is then
   saved there (a private key on the drive: accepted for a test set-up, so that the
   unit keeps one identity).
6. `dropbear -r hostkey -D <authorized_keys dir> -p <port>`; last line `READY: ssh -p 22
   root@<address>` or `NOT READY`. The `authorized_keys` dir is **not** the scratch dir:
   dropbear rejects a key whose parent path is group/other-writable, so it is staged in a
   clean-perms root-owned directory (e.g. `/dev/hbnet`); see "On the unit: root shell
   confirmed", finding 2.

Scratch files (host key, pid, log) are in `/dev/shm/hbnet`; `authorized_keys` is staged
separately as above. Nothing is written to the unit's flash.

Terminals: the build tells dropbear's `configure` that there is no `openpty()` and no
`/dev/ptmx` (`ac_cv_func_openpty=no`, `ac_cv_file___dev_ptmx=no`), which selects its
code for the old `/dev/ptyXX` pairs, the only kind this kernel has
(`CONFIG_LEGACY_PTYS=y`). musl's own `openpty()` uses `/dev/ptmx` only.

## Account state on the unit, and why the server is key-only (confirmed)

Read from `etc/passwd` and `etc/shadow` in the stock firmware tar (the package is the
rootfs overlay), build 5.9.9.49:

- **`root` has no password.** Its `/etc/shadow` field is empty — not a hash, not a lock,
  simply blank. Every service and system account (`bin`, `daemon`, `sshd`, ...) is
  locked (`*`, `!!`, `!`). One ordinary account, `user` (shell `/bin/sh`), carries a
  real MD5 (`$1$`) password that we do not have; it is not root. Hash values are not
  recorded here.
- A blank root password means any local login path that honours it (serial console,
  `getty`, a working `telnetd`) would grant root with no credential. This is only
  theoretical for `telnetd` here, since the kernel has no Unix98 ptys (see the table
  above), but it is the reason the network shell must stay key-gated: there is no
  password backstop to fall back on.

**Password auth would not help, for a non-obvious reason.** Enabling
`DROPBEAR_SVR_PASSWORD_AUTH` is pointless on this unit: dropbear hardcodes a refusal of
blank-password accounts in `src/svr-authpasswd.c` (2026.95, line 93:
`if (passwdcrypt[0] == '\0') { ... "has blank password, rejected" }`), not behind any
build option. So an SSH password login as root is rejected *because* the password is
blank, and the only account with a usable password (`user`) is not root. We therefore
build with `DROPBEAR_SVR_PASSWORD_AUTH 0` and rely on public keys.

**Public-key auth reaches a real root shell with no password (confirmed in the emulator,
and on the unit 2026-12-19 — see "On the unit: root shell confirmed").** Pubkey auth is a
separate code path (`src/svr-authpubkey.c`) that never consults the shadow field; it
matches the client key against `root`'s `homebrew/net/authorized_keys` and opens a session
as root. dropbear runs as root (the
launcher is root), so the session is root (euid 0), no `su` and no prompt. Run `net2`
logged "Pubkey auth succeeded for 'root'" and ran commands with the configured root
`PATH`; an unlisted key was refused. If interactive password login were ever wanted, the
route would be a runtime overlay/bind-mount on `/etc/shadow` to set a known root
password before launching dropbear (the rootfs is read-only) — strictly more fragile
than the key, and not done.

## Emulator results (runs `net1`, `net2`; `tools/emu/ui_net.sh`)

New files on the 5.9.9.48 package; the emulator boots the package's own kernel image.

- **`insmod /opt/asix.ko`: exit code 0**, `usbcore: registered new interface driver
  asix`, `asix` listed with `usbnet` as its dependency (`usbnet` and `cdc_ncm` were
  already loaded by the stock start-up). So the 14 symbol versions that could not be
  compared statically match as well. No adapter can be attached there, so nothing
  beyond loading is checked.
- `/dev/ptyp0` (2,0) and `/dev/ttyp0` (3,0) exist, `/dev/ptmx` does not.
- Launcher: the Network entry runs the script, which loads the module, finds no
  interface and reports that; report saved.
- Server on the loopback interface (`HB_NET_IF=lo`), client = dropbear's `dbclient` in
  the guest: login with a key from `authorized_keys` succeeds and runs a command
  (`uname -a`, `PATH` as configured), `scp` copies a file, a key that is not listed is
  refused ("No auth methods could be used").
- Faults found by `net1` and fixed: the emulator has no `tr` (the script no longer uses
  it), `-E` is not an option when syslog support is compiled out, and
  `DROPBEAR_SVR_MULTIUSER 0` makes server and client refuse to run on a kernel with
  user accounts.

Not checked anywhere: a login with a terminal (the test client had no terminal of its
own, so the request was never sent), the adapter itself, DHCP, a hub on the phone
port, and everything on the unit.

Build `…+NoPM+Art+HB+Net_5.9.9.49.tar` (the 5.9.9.48 options plus `--net-shell`):
differs from 5.9.9.48 in `opt/hb_launcher`, `opt/stdplus.ini` and the three added
files; sha256 `0d747dff…`, `dropbearmulti` `629ac9d9…`, launcher `edf4493b…`.

## First trial on the unit (wiring)

Adapter: Apple USB Ethernet Adapter A1277, `05ac:1402`, an AX88772 (identified on the
workstation, 2026-12-18); the id is in `asix.ko`'s list. Direct cable to a laptop whose
wired port has `192.168.77.1/24`; no crossover cable needed if either end does
Auto-MDIX. The unit's `udhcpc` gets no lease (no DHCP server on the laptop), so the unit
takes its fallback `192.168.77.2` after the attempt times out; the laptop then reaches it
at `ssh root@192.168.77.2`. `authorized_keys` is placed on the drive at
`homebrew/net/authorized_keys`. (This describes the test harness, not a property of the
firmware.)

## On the unit: root shell confirmed (2026-12-19)

The script was run from a drive as the `netshell` homebrew app (not the baked Network menu
entry — see "running it with no reflash" below), and a root shell was obtained over the
Apple adapter from the laptop's listed ed25519 key. Three findings came out of getting
there, each now confirmed on the unit; they are also recorded in the `tools/net/hb_net.sh`
header.

### 1. The iAP/CarPlay handler grabs the Apple-VID adapter; force a bind to `asix` (confirmed)

The Apple adapter enumerates as `05ac:1402`. The firmware's iAP/CarPlay handler
(`media_player`, process "media"), which matches the Apple vendor `0x05ac` for *any*
product, claims the device through usbfs before `asix` can bind, so no `eth0` appears:
`asix` ends with 0 users and the interface shows `driver=usbfs`. This is not a driver
gap — `asix.ko` *does* list `05ac:1402` (see "`opt/asix.ko`" above), so the driver is
capable; it simply lost the race to usbfs.

Fix: `force_bind_asix()` in `tools/net/hb_net.sh`. When the first wait finds no interface,
it sets `bConfigurationValue` first if the device is unconfigured (re-triggers driver
matching), then unbinds the interface from usbfs and binds it to `asix` by hand. The unit
log showed exactly this: `unbinding 1-1:1.0 from usbfs` → `binding 1-1:1.0 to asix` →
`eth0 appeared after 0 s`. A non-Apple ASIX dongle (`0b95:77xx`) would avoid the iAP grab
entirely and is the cleaner adapter choice.

### 2. dropbear's `authorized_keys` parent-directory permission walk (confirmed root cause + fix)

dropbear's `checkpubkeyperms()` (`src/svr-authpubkey.c`) walks **every** parent directory
of the `authorized_keys` file — up to root's home dir, or `/` — and refuses the key if any
component is group- or other-writable (`checkfileperm`: the owner must be root or the auth
user, and the path must not be group/other-writable). The script originally staged
`authorized_keys` under `$S = /dev/shm/hbnet`, and `/dev/shm` is mode `1777`
(world-writable), so **every** key was rejected regardless of type — both the ed25519 and
the rsa key were refused even though present in `authorized_keys`.

The natural home `/root` (where the walk would stop, since dropbear stops at root's home
dir) is on the read-only rootfs and cannot be written — and remounting it read-write would
wear flash, so it is not an option.

Fix (`tools/net/hb_net.sh`, "SSH server" step): stage `authorized_keys` under a base that
is root-owned and not group/other-writable all the way up. The script tries `/run`, then
`/dev`, then `/var`, picks the first whose directory is not group- or other-writable, makes
a `700` subdirectory (e.g. `/dev/hbnet`), writes `authorized_keys` there `600`, and points
`dropbear -D` at it. `/dev` is devtmpfs (`755`, root-owned, RAM-backed, so no flash wear).
Confirmed: with the keys in `/dev/hbnet` the unit accepted the laptop's ed25519 key and
opened a root shell.

### 3. This `dropbearmulti` has no syslog and no `-E` option (confirmed)

The `dropbearmulti` built here is compiled **without** syslog support: it logs to stderr
and prints "Syslog support not compiled in, using stderr". Its server applet therefore has
**no `-E` option**; passing `-E` makes dropbear exit on an unknown option, so nothing
listens and `ssh` gets "connection refused". `-E` was dropped (commit `e935911`); stderr
logging already reaches `dropbear.log` through the redirect, so the `-D "$AKDIR"`
invocation carries no `-E`. (That redirect was originally `2>>"$S/dropbear.log"`; it was
widened to `</dev/null >>"$S/dropbear.log" 2>&1` in 5.9.9.52 — see finding 4.)

### 4. The launcher's built-in Network entry hung on "Starting..." until dropbear's std fds were detached (confirmed on 5.9.9.51, fixed in 5.9.9.52)

Confirmed on the unit (5.9.9.51): the launcher's built-in "Network" menu entry hung forever
on the "Starting..." screen. Root cause (confirmed): the launcher runs `hb_net.sh` and reads
its output through a pipe until EOF, then shows the result page; `dropbear` daemonises but
inherited the script's stdout (the launcher's pipe), so the pipe never reached EOF and the
launcher's read never returned. The network itself came up fine — `eth0` up, dropbear
running, SSH worked — only the launcher's return was wedged. The `netshell` drive-app path
(see "Running it with no reflash") was **not** affected: its `run.sh` wrapper
(`tools/net/netshell_run.sh`) redirects `hb_net.sh` output to `run.log`, a file rather than
the launcher's pipe.

Fix (`tools/net/hb_net.sh`, "SSH server" step, commit `761b376`): the `dropbear` invocation
now redirects stdin/stdout/stderr to the log — `</dev/null >>"$S/dropbear.log" 2>&1` in
place of the earlier `2>>"$S/dropbear.log"` — so dropbear no longer holds the caller's pipe
open and the launcher unblocks once the script exits. Baked into 5.9.9.52 (= 5.9.9.51 with
only this change).

### Running it with no reflash (confirmed)

`hb_net.sh` was run from the drive as the `netshell` homebrew app — the `hb_runsh` shim as
`app`, a `run.sh` wrapper (`tools/net/netshell_run.sh`) that saves the full output to
`run.log` on the drive, and `hb_net.sh` plus `app.ini` with `args=run.sh`. The net
infrastructure (`/opt/dropbearmulti`, `/opt/asix.ko`, `/opt/hb_net.sh`) is baked into
firmware 5.9.9.50, and apps run as root, so `insmod` and the sysfs binds work. The baked
Network menu entry still runs the **old** `/opt/hb_net.sh` until a reflash; the `netshell`
app runs the updated script. See
[`running-homebrew-apps.md`](running-homebrew-apps.md) ("Worked example: the `netshell`
app").

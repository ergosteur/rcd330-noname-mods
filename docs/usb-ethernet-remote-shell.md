# USB Ethernet remote shell

An optional root shell over USB Ethernet, added by the patcher option `--net-shell`
(which requires `--homebrew`). The unit runs a dropbear SSH server that accepts
public-key logins only: there are no passwords, and nothing listens unless a USB drive or
SD card carries an `authorized_keys` file. Reverse-engineering and implementation notes
are in [`../re-notes/usb-ethernet-remote-shell.md`](../re-notes/usb-ethernet-remote-shell.md).

## Setting it up

On a build made with `--homebrew --net-shell`:

1. Create an SSH key if none exists: `ssh-keygen -t ed25519`.
2. On the drive, create the folder `homebrew/net/` and place the **public** key (the
   contents of `~/.ssh/id_ed25519.pub`) in `homebrew/net/authorized_keys`, one key per
   line. Only these keys can log in.
3. Connect a supported USB Ethernet adapter (see Requirements) to the unit and join it to
   a computer with an Ethernet cable. Set the computer's wired interface to a static
   address on the unit's subnet, such as `192.168.77.1/24`.
4. Open the launcher's **Network** entry. It loads the driver, brings up the interface,
   and starts the SSH server. The screen shows `READY: ssh -p 22 root@<address>`, or the
   reason it could not start.
5. Connect from the computer:

   ```sh
   ssh root@192.168.77.2
   ```

The session is root. Access is granted to any key listed in `authorized_keys`; removing
that file disables access.

## Requirements

| Requirement | Detail |
|---|---|
| Firmware | built with `--homebrew --net-shell` |
| Adapter | a USB 10/100 Ethernet adapter whose chip the firmware's `asix.ko` driver supports: ASIX AX8817x, AX88772, or AX88178. Gigabit and most current adapters (Realtek RTL8152/8153, ASIX AX88179) have no driver on this kernel and do not work. |
| Drive access | a USB hub on the phone-port USB, so the adapter and the drive holding `authorized_keys` are attached at once. A powered hub avoids the current question below. |
| Computer | a wired Ethernet port set to a static address on the unit's subnet (default `192.168.77.0/24`). |

### Supported adapters

The driver binds by USB vendor:product id, not by chip name. Supported ids include:

| USB id | Adapter |
|---|---|
| `0b95:7720` / `772a` / `772b` / `7e2b` | ASIX AX88772 family |
| `0b95:1780` / `1720` | ASIX AX88178 / AX88172 |
| `2001:3c05`, `07d1:3c05` | D-Link DUB-E100 (B1) |
| `13b1:0018` | Linksys USB200M v2 |
| `0411:006e`, `0411:003d` | Buffalo |
| `0846:1040` | Netgear FA120 |
| `050d:5055` | Belkin |
| `05ac:1402` | Apple USB Ethernet (A1277) |

A plain non-Apple ASIX adapter (`0b95:77xx`) is the simplest choice; it avoids the Apple
caveat below. A known example is the TRENDnet TU2-ET100 (AX88772A), which reports
`0b95:7720`. Confirm an adapter's id with `lsusb`, since hardware revisions can report a
different id in the same family.

## Configuration

An optional `homebrew/net/config` on the drive overrides the defaults, one `name=value`
per line:

| Key | Default | Effect |
|---|---|---|
| `ip` | `192.168.77.2` | fixed address, used when DHCP returns none |
| `netmask` | `255.255.255.0` | |
| `dhcp` | `yes` | `yes` asks a DHCP server first (about 10 s) before falling back to the fixed address |
| `port` | `22` | SSH port |

The SSH host key is stored at `homebrew/net/hostkey`, created on first start so the unit
keeps one identity across sessions. Nothing is written to the unit's internal flash: key
material and scratch files live on the drive and in RAM.

## Limitations

- **Root, key-only.** A successful login is root, with no password step. Anyone holding a
  listed private key gets a root shell.
- **Apple adapter.** An Apple adapter (`05ac:1402`) works, but the unit's CarPlay handler
  claims it first; the start script detects this and rebinds it to the driver, which adds
  a few seconds. A non-Apple ASIX adapter avoids this entirely.
- **Hub power.** Whether the phone-port USB supplies enough current for a hub, a drive,
  and an adapter together is untested. A powered hub is the safe choice.

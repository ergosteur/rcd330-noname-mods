# Homebrew app loader — design rationale and evidence

Implementation record for the app loader (the launcher's "Apps" menu entry and `--app`
mode). User-facing instructions for building and running an app are in
[`../docs/running-homebrew-apps.md`](../docs/running-homebrew-apps.md); this file is the
design rationale, the PortMaster comparison it was modelled on, and the evidence for what
is confirmed versus still open.

Implemented in build 5.9.9.50 and confirmed on the unit. In the emulator the loader found
apps, copied one to tmpfs, ran it with the screen and touchscreen handed over, took the
screen back on exit and saved a report (scenario `tools/emu/ui_apps.sh`). On the unit
(fourth media-test run, 2026-12-18, see `../docs/homebrew-launcher.md`): `hb_inputtest` ran
four times and a drive copy of the launcher ran once via `--app`, all from USB, all exit 0,
each returning the session cleanly — so the unit copies the app to tmpfs, execs it (the
unit's `/dev/shm` exec works), and recovers the launcher afterwards. The captured
`inputtest-log.txt` was analysed afterward: the keypad codes (1..6) and the touch
calibration are confirmed on the unit (see the key-code table in
`../docs/homebrew-launcher.md`); only the `/dev/tuner_knob` record format remains unread,
because `hb_inputtest` could not open the device (fd -1, 0 dial events) — the knob rotation
(TUNE/VOLUME turn) there is the one unresolved input. (The VOLUME knob press is the unit's
sleep/wake power button, a separate path, not the keypad or `/dev/tuner_knob`.)

## The two obstacles, and why both are solved by a tmpfs copy

### 1. No execute bit available on the program file

The root filesystem is read-only in normal operation, so `chmod` in place is not
available, and the drives are vfat. A program file on a drive therefore cannot be relied
on to carry a usable execute bit.

Two ways around this, both already established for the firmware's own binaries:

- **Through the dynamic loader.** A dynamically linked ELF can be started by invoking its
  interpreter directly and passing the program as an argument, which needs only *read*
  permission on the file. The launcher already does this for `gst-launch-0.10` (shipped
  mode 0644): `/lib/ld-linux.so.3 /usr/bin/gst-launch-0.10 …` (`hb_launcher.c`, macro
  `MEDIA_ENV_`; `../docs/homebrew-launcher.md` "gst-launch without the execute bit";
  `private/unit-dump-2026-12-16.md` §2.1). This path requires the matching interpreter and
  all `DT_NEEDED` libraries to exist on the unit.
- **A copy on tmpfs.** `/dev/shm` is tmpfs (216 MB, writable, present on the unit; absent
  in the emulator — `../docs/homebrew-launcher.md` device table). A file copied there can
  be made executable and run normally. The unit dump names this explicitly as an option
  (`private/unit-dump-2026-12-16.md` §2.1: "or from an executable copy in `/dev/shm`").

### 2. A possible `noexec` mount flag

A `noexec` mount would block execution (and `mmap(PROT_EXEC)`) of files on the drive even
when the execute bit is set, and would also block the loader path above, because the
loader maps the program's segments executable.

- **Observed:** both drives mount **`vfat, rw,sync`** — USB `/dev/sda1`, SD
  `/dev/mmcblk0p1` (`../docs/homebrew-launcher.md` unit device table, derived from an
  on-unit environment dump). No `noexec` was recorded.
- **Not yet raw-verified:** the exact `/proc/mounts` line is not in the committed record
  (it is in the gitignored environment dump captured on a drive). So "no `noexec`" is
  strong but not independently re-checked here.

**Resolution for both obstacles:** copy the program to `/dev/shm`, set it executable
there, and run it from tmpfs. tmpfs is exec-capable regardless of how the drive is
mounted, which removes the execute-bit question and the `noexec` question at once.

## What a drive-resident app can and cannot change without a reflash

| Lives on the drive (no reflash) | Baked into the firmware (needs a reflash) |
|---|---|
| an app directory `homebrew/apps/<name>/` (binary and data) | the launcher itself (`opt/hb_launcher`) |
| | patcher-installed `/opt` files (e.g. dropbear, `hb_net.sh`) |
| | the `opt/hmi` key hook (`hb_tap`) and `stdplus.ini` |

So the launcher must gain the app-loader entry *once* (one reflash); after that, apps are
drive-only.

## Worked example: the `netshell` app

The first real use of the `hb_runsh` shim packages the USB-Ethernet/SSH bring-up script
(`tools/net/hb_net.sh`, see [`../docs/usb-ethernet-remote-shell.md`](../docs/usb-ethernet-remote-shell.md))
as a drive app:

```
<drive>/homebrew/apps/netshell/
    app          hb_runsh (the shim ELF)
    app.ini      name=Network shell (SSH)
                 args=run.sh
    run.sh       wrapper, copied from tools/net/netshell_run.sh
    hb_net.sh    copied from tools/net/hb_net.sh
```

Selecting it from the Apps menu runs `/bin/sh run.sh` with the app dir as cwd. The wrapper
runs `hb_net.sh start` and captures its full output — plus `ifconfig -a`, the usbnet/asix
module state and a `dmesg` tail — to `run.log` on the drive. This is necessary because the
app loader records only a one-line run summary for an app (`ran for N s, exited C`), unlike
the Network *menu* entry which saves the script's full output as `network_NNN.txt`; without
the wrapper the diagnostics are lost.

The payoff: the `--net-shell` infrastructure — `/opt/dropbearmulti` and `/opt/asix.ko` —
is already baked into firmware 5.9.9.50, and apps run with the launcher's privileges
(root), so `insmod` and sysfs writes work. That means an **updated** `hb_net.sh` can be
iterated and run from a drive through the Apps menu **with no reflash**, where previously a
change to the network bring-up meant rebuilding and reflashing the firmware's
`/opt/hb_net.sh`. The current drive copy carries the version that force-binds `asix` when
the firmware's iAP/CarPlay handler grabs an Apple-VID adapter (`05ac:1402`) before `asix`
can bind — the detail is in
[`usb-ethernet-remote-shell.md`](usb-ethernet-remote-shell.md), not duplicated here.

**Confirmed on the unit (2026-12-19): the `netshell` app obtained a root shell with no
reflash.** Run through the Apps menu, the `hb_runsh` shim exec'd `run.sh`, which ran
`hb_net.sh start` and wrote the full output to `run.log` on the drive; `hb_net.sh`
force-bound the Apple adapter to `asix`, brought up `eth0`, started dropbear, and a
listed ed25519 key logged in as root. This also confirms the previously hypothetical
`hb_runsh`-execs-a-shell-tool path on the unit. The one detail that made the key login
work — staging `authorized_keys` in a clean-perms, root-owned directory so dropbear's
parent-directory permission walk accepts it — is handled inside `hb_net.sh`, not here; see
[`usb-ethernet-remote-shell.md`](usb-ethernet-remote-shell.md) ("On the unit: root shell
confirmed", finding 2) for that and the force-`asix`-bind detail rather than duplicating
them.

The app-loader path itself (running a supplied binary from a drive and recovering the
session) was already confirmed on the unit from `hb_inputtest` and a drive launcher copy;
see "Facts this relies on" below. `hb_runsh` is committed source built into 5.9.9.50; the
`netshell` app directory is a staged build artifact (gitignored `extracted/`).

## Why run-as-child rather than replace-in-place, for a drive-resident launcher copy

An alternative to running a dev build of the launcher as an app-loader child is a "reload
launcher from drive" entry that `exec`s the drive copy over the running process (a fuller
takeover that would also inherit the key socket). It is rejected for development because
it has no clean return path and a faulty drive binary disables the launcher until a
reboot. Running the dev copy as a child keeps the baked launcher intact and in control: a
crash in the dev build drops back to it. The cost is one extra menu hop.

## Prior art: PortMaster

[PortMaster](https://github.com/PortsMaster/PortMaster-New) is a mature homebrew
game/port manager for Linux gaming handhelds. The unit is **not** compatible with it (see
"The compatibility wall" below), but its architecture is a ready-made map for the drive-app
scheme, so the design here follows PortMaster's structure deliberately rather than
inventing one.

### How PortMaster is built

A port is a directory with a `<Name>.sh` launch script, a data directory, and a
`port.json` manifest:

- **`port.json`** — `version`, `name` (the zip), `items` (files to install), and an
  `attr` block: `title`, `desc`, `inst` (instructions), `genres`, `porter`, `image`,
  **`rtr`** (ready-to-run, i.e. no external game files needed), **`runtime`** (which
  shared runtime it needs, or null), `reqs`, and **`arch`** (`aarch64` / `armhf` /
  `x86_64`).
- **`<Name>.sh`** — the universal entry point. It locates the PortMaster install
  (`controlfolder`), `source`s `control.txt`, calls `get_controls`, runs the game with a
  per-architecture binary, and calls `pm_finish` to clean up.
- **`control.txt`** — a per-device abstraction layer that exports everything
  device-specific (`$GPTOKEYB`, `$DEVICE_ARCH`, `$directory`, SDL environment, screen and
  control set-up). One abstraction point is why one port runs on dozens of devices.
- **gptokeyb** — a tool that translates the gamepad into keyboard/mouse events (through
  `uinput`) for games that do not speak controller natively.
- **runtimes** — shared dependency bundles (Godot/`frt`, .NET, AGS, Love, …) shipped as
  per-arch squashfs images and mounted at run time, so ports do not each carry their
  dependencies.

### Patterns adopted here

- **Manifest fields.** `app.ini` borrows PortMaster's useful attributes: `title`/`name`,
  `desc`, `rtr`, `arch`, and the idea of a per-app `runtime` tag. (The format stays the
  launcher's simple `key=value` ini rather than JSON, parsed by `ini_value()`.)
- **The control-layer seam.** PortMaster's `control.txt` + launch script is, for the
  unit, the launcher itself: it provides the screen, the environment and the process
  handoff, and the app stays device-agnostic. `pm_finish` corresponds to the
  restore-screen / re-grab-input step.
- **A uinput controls shim (the gptokeyb equivalent), not yet built.** The unit exposes
  `/dev/uinput` (device table in `../docs/homebrew-launcher.md`). A small shim could read
  the unit's real inputs — the six keypad buttons (`/dev/event0`), the touchscreen
  (`/dev/event1`) and the tuner dial (`/dev/tuner_knob`) — and synthesise standard
  keyboard/gamepad events through `uinput`, decoupling the unit's unusual controls from
  what an application expects, exactly as gptokeyb does. Not planned yet; recorded as a
  direction.
- **A shared runtime, eventually.** The closest thing to "a PortMaster for the RCD330"
  would be building one SDL 1.2 + ALSA + uinput runtime for this target, once, so that
  open-source SDL games port fairly uniformly. Not planned yet; recorded as the direction.

### The compatibility wall

No PortMaster port or runtime runs on the unit as-is. Three independent reasons:

- **ABI.** PortMaster ships `aarch64` / `armhf` / `x86_64`; there is no `armel`. The unit
  is **armel, soft-float, glibc 2.13**. Soft-float vs hard-float (`armhf`) is a
  calling-convention/instruction mismatch, not a flag, and glibc 2.13 is far older than
  their stacks assume.
- **Graphics.** Ports lean on SDL2 and often GLES2. The unit has a Vivante GPU
  (`/dev/galcore`) but no SDL2/GLES stack built for it, and hmi owns the GPU; the
  realistic path is the framebuffer (SDL 1.2 fbcon, or raw framebuffer as doomgeneric
  does).
- **Controls.** Their devices have full gamepads; the unit has six buttons, a dial and a
  touchscreen. Even with a uinput shim, many games need more input than that maps to.

So PortMaster is a reference architecture, not a compatibility target. The unit's "ports"
are programs cross-compiled from source for armel / soft-float / framebuffer (doomgeneric,
SDL 1.2 games, simple C games), not upstream port zips.

## Facts this relies on

Confirmed on the unit (see `../docs/homebrew-launcher.md`):

- `/dev/fb0` (`DISP3 BG`), 800×480, 32 bpp, pixel layout `r 8@16 g 8@8 b 8@0 a 8@24`
  (little-endian `0xAARRGGBB`); drawing to it is visible. `/dev/fb1` (`DISP3 FG`) is a
  hardware overlay plane the launcher can make the opaque top plane.
- Input devices: `/dev/event0` matrix keypad (codes 1–6), `/dev/event1` touchscreen
  (grabbable with `EVIOCGRAB`), `/dev/tuner_knob` for the rotary dial.
- `/dev/shm` tmpfs, 216 MB, writable.
- Drives mount `vfat, rw,sync`.
- `gst-launch-0.10` runs through `/lib/ld-linux.so.3` despite lacking the execute bit.

Built and tested in the emulator (build 5.9.9.50, scenarios `ui_apps.sh`,
`ui_apps_dev.sh`):

- The app loader (`apps_scan` / `launch_app`) and the `homebrew/apps/<name>/` scheme
  (`app` + optional `app.ini`, drive tag, copy-to-tmpfs, `chdir` to the drive dir, screen
  and touchscreen handoff, report on exit). In the emulator the executable copy ran from
  `/dev/shm`.
- The launcher `--app` mode and running a drive copy of the launcher as a child (keys from
  `/dev/event0`, touch-grab release/re-grab).
- `hb_inputtest`, the first app (touch coordinates shown; keypad and dial display are
  unit-only, see below).

Confirmed on the unit (fourth media-test run, 2026-12-18):

- Running a supplied executable from the unit's own `/dev/shm`: `hb_inputtest` and a
  drive copy of the launcher were copied to tmpfs, exec'd and run to a clean exit four
  and one times respectively (all from USB, all exit 0). So the unit's `/dev/shm` is
  exec-capable and the copy-to-tmpfs path works on hardware.
- The screen/touchscreen handoff and recovery hold on the real panel (the launcher
  session returned each time).

Hypothesis / not yet tried on the unit:

- Absence of `noexec` on the drive mounts, at the raw `/proc/mounts` level (the apps were
  run via the tmpfs copy, which does not test exec directly off the drive).
- The `/dev/tuner_knob` record format. The keypad readout of `hb_inputtest` is now
  confirmed on the unit (`/dev/event0` matrix keypad, codes 1..6; see the key-code table
  in `../docs/homebrew-launcher.md`), and the touch calibration is confirmed (`pointercal`
  corrects the raw axes). But `hb_inputtest` **could not open `/dev/tuner_knob`** (every
  session: `dial=0(fd -1)`, `0 dial events`), so the knob-rotation record format stays
  unknown. The volume-knob press turned out to be the unit's sleep/wake power button, a
  separate input path to investigate on its own (not the keypad, not `/dev/tuner_knob`).
- `/dev/uinput` usability (the node is listed in the unit device table but has not been
  opened): needed for the PortMaster-style controls shim described above.

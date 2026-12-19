# Running homebrew executables from a drive

Status (2026-12-19): **implemented in build 5.9.9.50 and confirmed on the unit.** The
launcher has an "Apps" menu entry (the app loader) and an `--app` mode, and a first app
`hb_inputtest` (an input/display diagnostic). In the emulator the loader found the apps,
copied one to tmpfs, ran it with the screen and touchscreen handed over, took the screen
back on exit and saved a report (scenario `tools/emu/ui_apps.sh`). On the unit (fourth
media-test run, 2026-12-18, see `homebrew-launcher.md`): `hb_inputtest` ran four times
and a drive copy of the launcher ran once via `--app`, all from USB, all exit 0, each
returning the session cleanly — so the unit copies the app to tmpfs, execs it (the
unit's `/dev/shm` exec works), and recovers the launcher afterwards. The reflash-free
dev loop is validated. The captured `inputtest-log.txt` has now been analysed
(2026-12-18/19): the keypad codes (1..6) and the touch calibration are confirmed on the
unit (see the key-code table in `homebrew-launcher.md`); only the `/dev/tuner_knob`
record format remains unread, because `hb_inputtest` could not open the device
(fd -1, 0 dial events) — the knob rotation (TUNE/VOLUME turn) there is the one
unresolved input. (The VOLUME knob press is the unit's sleep/wake power button, a
separate path, not the keypad or `/dev/tuner_knob`.)

Related: [`homebrew-launcher.md`](homebrew-launcher.md) (the launcher, framebuffer and
input facts), [`usb-ethernet-remote-shell.md`](usb-ethernet-remote-shell.md) (the other
`/opt`-installed homebrew component), [`reproducing.md`](reproducing.md) (cross-build
toolchain), and `private/unit-dump-2026-12-16.md` (rootfs and loader facts).

## Goal

Run an ordinary Linux program (a game, a tool) on the unit without reflashing the
firmware for every change. The firmware image would carry only a small launcher entry;
the program itself, and its data, would live on a removable drive and be iterated by
copying a file.

## The two obstacles, and why both are solved

### 1. No execute bit available on the program file

The root filesystem is read-only in normal operation, so `chmod` in place is not
available, and the drives are vfat. A program file on a drive therefore cannot be relied
on to carry a usable execute bit.

Two ways around this, both already established for the firmware's own binaries:

- **Through the dynamic loader.** A dynamically linked ELF can be started by invoking its
  interpreter directly and passing the program as an argument, which needs only *read*
  permission on the file. The launcher already does this for `gst-launch-0.10` (shipped
  mode 0644): `/lib/ld-linux.so.3 /usr/bin/gst-launch-0.10 …` (`hb_launcher.c`, macro
  `MEDIA_ENV_`; `homebrew-launcher.md` "gst-launch without the execute bit";
  `unit-dump-2026-12-16.md` §2.1). This path requires the matching interpreter and all
  `DT_NEEDED` libraries to exist on the unit.
- **A copy on tmpfs.** `/dev/shm` is tmpfs (216 MB, writable, present on the unit; absent
  in the emulator — `homebrew-launcher.md` device table). A file copied there can be made
  executable and run normally. The unit dump names this explicitly as an option
  (`unit-dump-2026-12-16.md` §2.1: "or from an executable copy in `/dev/shm`").

### 2. A possible `noexec` mount flag

A `noexec` mount would block execution (and `mmap(PROT_EXEC)`) of files on the drive even
when the execute bit is set, and would also block the loader path above, because the
loader maps the program's segments executable.

- **Observed:** both drives mount **`vfat, rw,sync`** — USB `/dev/sda1`, SD
  `/dev/mmcblk0p1` (`homebrew-launcher.md` unit device table, derived from an on-unit
  environment dump). No `noexec` was recorded.
- **Not yet raw-verified:** the exact `/proc/mounts` line is not in the committed record
  (it is in the gitignored environment dump captured on a drive). So "no `noexec`" is
  strong but not independently re-checked here.

**Resolution for both obstacles:** copy the program to `/dev/shm`, set it executable
there, and run it from tmpfs. tmpfs is exec-capable regardless of how the drive is
mounted, which removes the execute-bit question and the `noexec` question at once. A
216 MB tmpfs is ample for a single application binary (a static game is a few MB). Data
files (a WAD, assets) stay on the drive and are read as ordinary data — no execute
permission needed for those.

## Binary compatibility

The unit is ARMv7 (Cortex-A9) but the firmware is built **soft-float EABI against
glibc 2.13**. Two ways to produce a compatible program:

| Approach | Dependency on the unit's libraries | Notes |
|---|---|---|
| **Static** (recommended) | none | Build with the zig cross-toolchain already used for dropbear and the LD_PRELOAD shims: `-target arm-linux-gnueabi.2.13 -mcpu=cortex_a9 -mfloat-abi=soft -Wl,-z,lazy` (see `reproducing.md`, global agent-host notes). A static musl binary runs regardless of the system libc, so the glibc-2.13/soft-float ABI is not a concern at run time. |
| Dynamic | the program's `DT_NEEDED` libraries must exist on the unit | Workable for a program that links only against libraries the firmware ships, started through the loader as above. More fragile; no advantage for new code. |

## Proposed "app loader" launcher entry (not built)

A menu entry that generalises the handoff the launcher already performs for
`gst-launch`.

### Drive layout: a directory per app

Apps live under `homebrew/apps/` on a drive, one directory each, following the launcher's
existing `homebrew/` convention (`homebrew/images/`, `homebrew/reports/`,
`homebrew/net/`, …). A directory rather than a bare executable because an app carries its
own data (a game's assets, a WAD) next to the binary:

```
<drive>/homebrew/apps/
    doom/
        app                 the executable (static ARM; see "Binary compatibility")
        app.ini             optional manifest
        DOOM1.WAD           data, read by the app
    launcher-dev/
        app                 an hb_launcher build
        app.ini             name=Launcher (dev), args=--app
```

The executable is always named `app`. An optional `app.ini` is a few `key=value` lines,
parsed by the launcher's existing `ini_value()` helper (the same format as
`homebrew/audio_device` and `homebrew/net/config`):

```
name=DOOM              menu label (default: the directory name)
args=-iwad DOOM1.WAD   arguments passed to the executable (optional)
env=                   extra environment, KEY=VALUE per entry (optional)
```

No manifest is valid: the label is then the directory name and the app runs with no
arguments.

### Launch sequence

1. Scan each mounted drive's `homebrew/apps/*/` (via `drives_scan()`, USB before SD) for
   directories containing an `app` file; list each as a menu entry labelled with its
   `name=` (or directory name) plus a drive tag, e.g. `Input test  (USB)`, so the same app
   on two drives is distinguishable.
2. Check `app` is an ARM ELF (`e_machine == EM_ARM` in the header), so a wrong-architecture
   binary gives a clean message instead of an exec failure.
3. Copy `app` to `/dev/shm/hbapp/<name>` and set it executable — on tmpfs, so this works
   regardless of the drive's mount flags (see "The two obstacles"). The data files are
   **not** copied.
4. `chdir` to the app's directory on the drive, then exec the `/dev/shm` copy with the
   manifest's `args`/`env`. Running from tmpfs with the working directory on the drive
   lets the app find its data by plain relative path, while only the small binary is
   copied off the drive.
5. Hand off the screen and input: the launcher already releases the framebuffer/overlay
   and the touch grab around an external program in `media_run` (`overlay_pause` before,
   `overlay_resume` after; `hb_launcher.c`). An app that draws to the framebuffer itself
   takes `/dev/fb0` or the `fb1` overlay plane during this window.
6. Run it as its own process group; end it the way video runs end (SIGINT to the group on
   the back control / a close key / idle), restore the saved screen, and save the outcome
   as a report under `homebrew/reports/` like the other sessions.

With this in place, iterating on a homebrew app is: copy one directory to the drive. No
reflash. (A dev build of the launcher itself is just the `launcher-dev` app above — see
"Iterating on the launcher itself".)

### What a drive-resident app can and cannot change without a reflash

| Lives on the drive (no reflash) | Baked into the firmware (needs a reflash) |
|---|---|
| an app directory `homebrew/apps/<name>/` (binary and data) | the launcher itself (`opt/hb_launcher`) |
| | patcher-installed `/opt` files (e.g. dropbear, `hb_net.sh`) |
| | the `opt/hmi` key hook (`hb_tap`) and `stdplus.ini` |

So the launcher must gain the app-loader entry *once* (one reflash); after that, apps are
drive-only.

## Two kinds of app, and running shell tools as apps

An app is one of two kinds, and both use the same `homebrew/apps/<name>/` directory
scheme above:

- **Native UI app** — a C program that draws with `hb_ui.h` (framebuffer, touch, text,
  widgets) and is itself the ARM ELF named `app`. `hb_inputtest` is this kind.
- **Shell-tool app** — a shell script, run through the `hb_runsh` shim (below). The shim
  is the ELF `app`; the script ships beside it in the app dir. No C to write.

### Returning to the launcher: the PHONE+SETUP home chord

An Apps-menu app returns to the launcher on the **PHONE+SETUP home chord** (key codes 3+5
held together, the same chord that opens the menu), and only on that chord — not on a
single hardware key. This frees the individual faceplate keys for the app's own use; only
the deliberate chord exits. How the chord is detected depends on whether the app grabs the
keypad:

- **Non-grabbing app.** The launcher keeps reading `/dev/event0` while the app runs and
  sends the app's process group SIGINT when it sees the chord. The app needs nothing of
  its own beyond honouring SIGINT/SIGTERM (the `hb_ui.h` exit contract).
- **Grabbing app** (`EVIOCGRAB` on `/dev/event0`, e.g. DOOM). The grab blocks the
  launcher's read, so the launcher cannot see the chord. Such an app must watch for
  PHONE+SETUP (codes 3+5) held together itself and exit cleanly, ungrabbing on the way out.

This convention is part of the app template (`tools/homebrew/app-template/README.md`); the
launcher side is in `homebrew-launcher.md` ("Build 5.9.9.50"). (Superseded: the app-run
loop previously returned on any single close key — codes 1, 2, 3, 4, 5, 10 — or the chord;
it now returns only on the chord.)

**DOOM, the first grabbing app, renders on the `fb1` overlay plane.** It previously drew to
`/dev/fb0` (hmi's own plane), so hmi could surface over it (the volume popup, for one); it
now renders on `fb1` (`DISP3 FG`), set to 800×480 32 bpp and made the opaque top plane with
the MXCFB global-alpha ioctl (`{enable 1, alpha 255}` + `FBIOBLANK FB_BLANK_UNBLANK`),
exactly as the launcher's own overlay does (`overlay_open`/`overlay_present` in
`tools/homebrew/hb_ui.h`). Its signal and `atexit` handlers blank `fb1` and restore hmi's
local alpha on `fb0`, so a crash cannot leave the overlay stuck opaque over the screen. Its
exit chord is the PHONE+SETUP home chord (was RADIO+MEDIA).

### The `hb_runsh` shim: a shell script as an app

The app loader only ever execs an ELF binary — it checks `e_machine == EM_ARM` in the
header (see "Launch sequence" step 2) and rejects anything else, a shell script included.
So a shell tool cannot be an app's `app` file directly.

`tools/homebrew/hb_runsh.c` is a tiny static ARM ELF that bridges this: it *is* the `app`,
and it execs `/bin/sh` on a script that lives beside it in the app dir. Because the loader
`chdir`s to the drive app dir, sets `HB_APPDIR` to it, and space-splits the manifest's
`args=` line into `argv` before exec (see "Launch sequence" steps 3–4 and the `app.ini`
format above), the shim's behaviour is:

- `argv[1]` is the script (relative to the app dir, or absolute); `argv[2..]` are passed
  through as the script's arguments. With no argument it defaults to `run.sh`.
- It runs `/bin/sh <script> <args…>` with the app dir as the working directory, so the
  script finds files shipped next to it by plain relative path.
- Its stdout/stderr are captured into the app's run report under `homebrew/reports/`, like
  any other app session.

So `app.ini` with `args=hb_net.sh start` makes the shim run `/bin/sh hb_net.sh start`.
This turns any homebrew shell tool into a drive-resident app with no C and no new launcher
code. `hb_runsh` is built by `tools/homebrew/build.sh` alongside `hb_launcher` and
`hb_inputtest` (static musl, ARMv7 soft-float).

### Template for new apps

`tools/homebrew/app-template/` is the starting point for a new app of either kind:

- `hello.c` — a minimal native-UI skeleton on `hb_ui.h` (compile-checked), including the
  `SIGINT`/`SIGTERM` + `touch_close()`/`fb_close()` exit contract the launcher expects.
- `app.ini` — a commented example manifest (every key documented, all optional).
- `README.md` — the two app kinds, the drive directory layout, how to build and stage, and
  the privilege and exclusive-device notes (apps run with the launcher's privileges — root
  on the unit; `/dev/event0`/`/dev/event1` can be grabbed from hmi, `/dev/tuner_knob`
  cannot).

### Worked example: the `netshell` app

The first real use of the shim packages the USB-Ethernet/SSH bring-up script
(`tools/net/hb_net.sh`, see [`usb-ethernet-remote-shell.md`](usb-ethernet-remote-shell.md))
as a drive app. On the drive:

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
the wrapper the diagnostics are lost. After a run, read `homebrew/apps/netshell/run.log`.

The payoff: the `--net-shell` infrastructure — `/opt/dropbearmulti` and `/opt/asix.ko` —
is already baked into firmware 5.9.9.50, and apps run with the launcher's privileges
(root), so `insmod` and sysfs writes work. That means an **updated** `hb_net.sh` can be
iterated and run from a drive through the Apps menu **with no reflash**, where previously a
change to the network bring-up meant rebuilding and reflashing the firmware's
`/opt/hb_net.sh`. The current drive copy carries the version that force-binds `asix` when
the firmware's iAP/CarPlay handler grabs an Apple-VID adapter (`05ac:1402`) before `asix`
can bind — the detail, and the first-trial plan, are in
[`usb-ethernet-remote-shell.md`](usb-ethernet-remote-shell.md); not duplicated here.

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
see "Facts this relies on". `hb_runsh` is committed source built into 5.9.9.50; the
`netshell` app directory is a staged build artifact (gitignored `extracted/`).

## Iterating on the launcher itself from a drive (not built)

The video player, file browser and play modes are features *inside* the single
`hb_launcher` binary, not separate programs. Testing a change to them from a drive
therefore means running a **drive-resident copy of the launcher**, which is just another
executable the app loader can run. The dev build of the launcher runs as a **child of the
firmware-baked launcher**, via the same app-loader mechanism:

```
baked launcher → app loader → "launcher-dev" → dev session (browser, video, …) → back → baked launcher
```

### An "app mode" so one binary serves both roles

The launcher's normal start-up waits for the chord keys over `/tmp/hb_keys.sock` (fed by
`hb_tap` in `opt/hmi`) before opening a session. A drive copy started by the app loader
is already "open", so it needs a mode — a flag such as `--app`, or `HB_APP=1` — that
skips the chord/socket wait and runs the session loop immediately, returning to the
caller on the session's back/close instead of idling for the next chord.

The same binary started the normal way by `launch.sh` keeps the chord-to-open behaviour.
So the drive-resident dev copy and the firmware-baked `/opt/hb_launcher` are
**byte-identical**; only the launch path differs (app loader with `--app` versus
`launch.sh` with the chord). There is no separate dev build of the source, and therefore
no "works from the drive but not when baked in" risk — promotion to firmware changes only
how the binary is started.

### Input handoff for a child launcher

Normal start-up: keys arrive via the socket; touch is grabbed on `/dev/event1`. For the
child `--app` copy:

- The parent releases its touch grab (`EVIOCGRAB 0`) for the duration of the child.
- The child grabs `/dev/event1` for touch, and reads `/dev/event0` **directly and
  un-grabbed** for keys (so `opt/hmi` / `hb_tap` still receive the keypad). The child does
  not use the chord socket at all.
- On return the parent re-grabs touch and resumes reading the socket. While the child
  runs, the parent is blocked in `waitpid` and does not touch the framebuffer, so there is
  no contention over `/dev/fb0` or the `fb1` overlay; the child does its own
  `overlay_pause`/`overlay_resume` around any `gst-launch` it starts.

### Why run-as-child rather than replace-in-place

An alternative is a "reload launcher from drive" entry that `exec`s the drive copy over
the running process (a fuller takeover that would also inherit the key socket). It is
rejected for development because it has no clean return path and a faulty drive binary
disables the launcher until a reboot. Running the dev copy as a child keeps the baked
launcher intact and in control: a crash in the dev build drops back to it. The cost is one
extra menu hop.

### Cost and payoff

One reflash to put the app-loader entry and the `--app` mode into the baked launcher.
After that, iterating on any launcher feature is: cross-build `hb_launcher`, copy it to
`homebrew/apps/launcher-dev/app` on the drive, run it from the loader — no reflash. A final, proven build
is installed to `/opt/hb_launcher` by the patcher as before.

## Prior art: PortMaster

[PortMaster](https://github.com/PortsMaster/PortMaster-New) is a mature homebrew
game/port manager for Linux gaming handhelds. The unit is **not** compatible with it (see
"The compatibility wall" below), but its architecture is a ready-made map for the scheme
above, so the design here follows PortMaster's structure deliberately rather than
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
- **A uinput controls shim (the gptokeyb equivalent).** The unit exposes `/dev/uinput`
  (device table in `homebrew-launcher.md`). A small shim can read the unit's real inputs
  — the six keypad buttons (`/dev/event0`), the touchscreen (`/dev/event1`) and the tuner
  dial (`/dev/tuner_knob`) — and synthesise standard keyboard/gamepad events through
  `uinput`. That decouples the unit's unusual controls from what an application expects,
  exactly as gptokeyb does, and keeps the input mapping in one place instead of hardcoded
  into each app.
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

Confirmed on the unit (see `homebrew-launcher.md`):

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
  in `homebrew-launcher.md`), and the touch calibration is confirmed (`pointercal`
  corrects the raw axes). But `hb_inputtest` **could not open `/dev/tuner_knob`** (every
  session: `dial=0(fd -1)`, `0 dial events`), so the knob-rotation record format stays
  unknown. The volume-knob press turned out to be the unit's sleep/wake power button, a
  separate input path to investigate on its own (not the keypad, not `/dev/tuner_knob`).
- `/dev/uinput` usability (the node is listed in the unit device table but has not been
  opened): needed for the PortMaster-style controls shim that would map the keypad, dial
  and touch to standard keyboard/gamepad events.

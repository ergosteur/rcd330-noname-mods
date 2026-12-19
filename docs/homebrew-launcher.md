# Homebrew launcher (prototype)

Status (2026-12-16): **runs on the unit.** Build 5.9.9.36, second car test (photos and
a video from the owner): menu, image viewer, system info, "Homebrew logs", environment
dump to USB and test card all shown on the real screen, but hmi's own redraws still show
through about once a second; 5.9.9.37 moves the picture to the overlay plane (untested
on the unit). See "Second run on the unit". Everything else
below is from the emulator unless it says otherwise.
Key
chord, touch menu in the stock look, image viewer (previous / next, rotate, zoom, pan),
system info reports, environment dump to USB. It is a patcher option now
(`rcd330_patcher.py --homebrew`, with `--full`); the first build carrying it is 5.9.9.30
(the baseline patch set of `docs/reproducing.md` plus `HB`).

Goal: a "homebrew launcher" in the style of a jailbroken console. A key chord on the
faceplate opens a separate menu, which runs the project's tools and later programs from the SD
card, without touching CarPlay / Android Auto and without adding a health-monitored
process.

## Design

Sources in `tools/homebrew/`:

| piece | where it runs | what it does |
|---|---|---|
| `libhb_tap.so` (`hb_tap.c`) | inside `opt/hmi`, via a `DT_NEEDED` entry (`patchelf --add-needed`, like `libmedia_fixes.so`) | interposes `read()`; copies the key records hmi reads to the unix datagram socket `/tmp/hb_keys.sock`. Changes nothing hmi sees. |
| `hb_launcher` (`hb_launcher.c`) | its own process, static (musl), started from `opt/launch.sh` | listens on the socket, times the chord, runs the menu |
| `hb_ui.h` | header used by the launcher, meant for other homebrew programs too | framebuffer, touch (tap, move, drag), text in the unit's font, stock-look widgets |
| `hb_probe.h` | `hb_launcher --probe` | prints what the framebuffers and input devices report (read only) |
| `hb_envdump.sh` | `/opt/hb_envdump.sh`, started from `opt/launch.sh` and from the menu | writes one hardware / software report to a USB drive |

Why this split:

- **`start_carplay.sh` / `launch_aa.sh` stay stock.** Wrapping one of them was the first
  idea and was dropped: both are health-monitored clients of `pwr_agent` (entries 15 and
  19, see `docs/reproducing.md`), and a bug there would land on CarPlay / Android Auto.
- **The launcher is not registered with `pwr_agent`**, so it is not monitored. A crash in
  it cannot cause the status-3 keepalive that silences the VIP.
- **The tap has to live inside hmi.** hmi's `VKeyDriver` (`readKeyDriver`, hmi `0xaa77c`
  in rcd330-fw's 5624 decompilation) opens `/dev/event0` and reads 16-byte
  `struct input_event` records, `EV_KEY`, codes 1..10. In the emulator that node is
  replaced by a pipe created inside the hmi process by rcd330-fw's HAL shim, so a second
  process cannot read the keys. Whether a second reader would work on the unit is **not
  verified**. A tap on hmi's own `read()` works in both.
- **No send when nobody listens.** A datagram socket with `MSG_NOSIGNAL | MSG_DONTWAIT`:
  without a launcher the send fails and is ignored. A FIFO would raise `SIGPIPE` in hmi.

The tap follows the rules learned from the HAL shim crash: small stack frames, no
constructor, lazy `dlsym(RTLD_NEXT, "read")` on first use. It identifies the key fd by a
record that looks like a key event (type 1, code 1..10) and then a `readlink` of
`/proc/self/fd/N` (`/dev/event0`, `/dev/input/event0`, or a pipe); the confirmed fd is
remembered.

**As a firmware patch:** `rcd330_patcher.py --homebrew` (needs `--full`, tag `HB` in the
file name). It adds `opt/hb_launcher`, `opt/lib/libhb_tap.so`, `opt/hb_envdump.sh` and
notice files in `opt/licenses/` (musl, stb, the fallback font; sources in
`tools/licenses/homebrew/`), puts a `DT_NEEDED` entry for `libhb_tap.so` on `opt/hmi`
(after the `--rds-below` byte patch and, in a debug build, after the `libmedia_fixes.so`
entry), and appends two lines to `opt/launch.sh`:

```
/opt/hb_envdump.sh &
/opt/hb_launcher &
```

None of that is a byte patch at a fixed address, so it does not depend on the firmware
version the way the media / RDS / band plan patches do. Like every other option it is
applied to the stock tar together with the baseline options, never to an already patched
build (`docs/reproducing.md`, "Baseline"). Only tested on the 5532 base.

## Key codes and the chord

**Confirmed on the unit (2026-12-18, `hb_inputtest` build 5.9.9.50; see "Input test
(hb_inputtest) on the unit" below).** The faceplate keypad is on `/dev/event0`. Each
button press emits the standard evdev triple: `EV_MSC`/`MSC_SCAN` (type 4, code 4,
value = the scancode), then `EV_KEY` (type 1, code = the keycode, value 1 down / 0 up),
then `EV_SYN` (type 0). There are exactly six keys — the five faceplate buttons plus the
tuning-knob push — with `EV_KEY` codes 1..6. The app's guided MAP screen printed the
mapping directly (e.g. "MAP RADIO = key code 1"). The `EV_KEY` code and the `MSC_SCAN`
scancode are swizzled (not equal), so both are recorded:

| Button | `EV_KEY` code | raw `MSC_SCAN` value |
|---|---|---|
| RADIO | 1 | 2 |
| MEDIA | 2 | 1 |
| PHONE | 3 | 0 |
| APP | 4 | 6 |
| SETUP | 5 | 5 |
| TUNE knob PRESS | 6 | 4 |

So the unit uses the PQ assignment (codes 1..6), matching the emulated VIP. Note this
differs from the earlier guess for APP and SETUP: on the keypad APP is `EV_KEY` code 4
and SETUP is code 5 (the table below listed APP=4, SETUP=5 for PQ, which is correct;
the MQB column does not apply to this unit). The rotary-knob *rotation* and the volume
knob do **not** appear on `/dev/event0` at all — see the input-test section below.

Prior reasoning (kept; the PQ column is now confirmed on hardware, the MQB column is
untested on this unit). Codes are platform-dependent. From rcd330-fw's VIP model
(`vip_button_code`, `qemu/hw/misc/rcd330_vip.c`):

| key | PQ | MQB |
|---|---|---|
| RADIO | 1 | 1 |
| MEDIA | 2 | 2 |
| PHONE | 3 | 5 |
| VOICE | 3 | 3 |
| APP | 4 | 10 |
| SETUP | 5 | 4 |
| TUNE press | 6 | 6 |

rcd330-fw's `AGENTS.md` lists the codes hmi's `VKeyDriver` handles as `1=RADIO`,
`2=MEDIA`, `3=VOICE/MUTE`, `4=SETUP`, `5=PHONE`, `6=TUNE_OK`, `7=TUNE_UP`,
`8=TUNE_DOWN`, `9=EJECT`, `10=APP` (that is the MQB assignment of 4 / 5 / 10). So **a
turn of the tuning dial arrives on the same path as key codes 7 and 8**; see the
emulator results below for what the emulated VIP sends.

Value 1 is press, 0 is release (emulator). Default chord: codes **3 + 5** (PHONE + SETUP on
PQ) held together for **2000 ms**. Options: `hb_launcher --keys A,B --hold MS --idle S`;
`--close-keys LIST|none` (function keys that close a session, below), `--ctl-hide MS`
(viewer controls, default 3000), `--once` draws the test card for 6 s; `--probe` prints
the framebuffer and input device report; `--dump DIR` renders the pages to PPM files with
no framebuffer (layout preview on the build machine, compile natively and point `HB_FONT`
at a font file; pictures are read from `/tmp/race/mount/base/0_0/homebrew/images`).

hmi still receives both keys. In the emulator (order SETUP, then PHONE): SETUP opens
System settings when it is released; PHONE pressed while SETUP is held does nothing
visible. So the chord leaves the stock UI on System settings. Open: a chord with no side
effect, or withholding the keys from hmi.

## Session: screen and touch

A session opens when the chord fires and ends on the menu's back button, on the chord
again, on a function key, or after `--idle` seconds without a touch. **Since 5.9.9.51 the
default is `0`, meaning never** (the idle check is guarded by `idle_s > 0`), so the menu
stays up until Back or a close key; a positive `--idle S` still times out as before,
counted from when the current page finished drawing and **not while a picture is shown**
in the viewer, since looking at a picture is not idling. (Before 5.9.9.51 the default was
60 s. The firmware starts `/opt/hb_launcher` with no arguments, so the new default governs
on the unit.)

- **Function keys close the session** (owner's decision, 2026-12-16): codes 1, 2, 3, 4,
  5 and 10 (RADIO, MEDIA, PHONE, VOICE, APP, SETUP on both platforms; `--close-keys`
  changes the list). The launcher only receives a copy of each key, so hmi handles the
  same press itself and shows its page; the launcher closes when the key is *released*
  and restores hmi's current picture. Only a key that went down while the session was
  open counts, so letting go of the chord keys after opening does not close it, and
  holding both chord keys again still exits by chord (it fires before either is
  released).
- **The tuning dial and the volume knob never close it** and are not withheld from hmi:
  codes 6 (dial press), 7 and 8 (dial turns) are ignored by the launcher, and volume does
  not come through this path. hmi therefore still acts on the dial underneath (retunes,
  moves through tracks) while a session is open. Taking the dial for the launcher would
  mean hiding events from hmi, which makes the tap an active part of hmi's input instead
  of a listener; not done.

- **Screen.** The visible screen is saved, pages are drawn into an RGB canvas and copied
  to `/dev/fb0` in the format the driver reports, repeated every 250 ms.
- **Restoring the stock screen.** hmi keeps drawing while a session is open: releasing
  the chord keys changes its page, and it repaints whole frames (384,000 pixels = 800x480
  per repaint in the log). Restoring the snapshot from session start then showed a page
  hmi was no longer on (seen in run `menu4`: picture of the media page, taps landing on
  System settings). Fix: in 32-bit formats with an alpha field the launcher writes its
  own pixels with alpha 254; hmi writes 255 (checked at session start, the marker is the
  highest value below 255 not in use). Before each repaint, any pixel whose alpha is not
  the marker was written by hmi and is copied into the saved screen. Confirmed in run
  `menu5`. Without an alpha field the plain snapshot is restored and can be stale.
- **Touch.** `EVIOCGRAB` on `/dev/event1` gives the launcher the touchscreen exclusively;
  hmi sees no touches during a session, and the kernel drops the grab if the launcher
  dies. Coordinates go through the unit's tslib calibration (`/etc/pointercal`: raw axes
  are swapped and inverted).
- **Touch protocol** (emulator, stock kernel, `atmel_mxt_ts`): multi-touch protocol A
  without tracking ids or `BTN_TOUCH`. Press / move is `ABS_MT_POSITION_X`,
  `ABS_MT_POSITION_Y`, `SYN_MT_REPORT`, `SYN_REPORT`; release is `SYN_MT_REPORT`,
  `SYN_REPORT` alone. The input core drops a position equal to the previous one, so a
  press at exactly the last position is also an empty frame. The launcher treats a frame
  with a position as "down" and lets an empty frame toggle; a "down" with no frame for
  1.5 s is dropped. Protocol B and `BTN_TOUCH` devices are handled too.

## Stock look

Measured on a stock "System settings" screenshot (800x480), against the unit's font:

| element | value |
|---|---|
| font | `opt/gresfiles/VWThesis MQB Regular.ttf` |
| page title | 36 px, x 25, capitals top at y 20, white |
| title rule | 1 px, (216,128,0), y 62 |
| back button | 51x51 box at (724,6), 1 px outline (132,132,132) |
| list rows | x 26..702, first at y 69, 60 px tall, pitch 68, 6 per page |
| row fill | outline (136), inner outline (170), vertical gradient 137 to 169 |
| row text | 31 px, x 48, capitals top 18 px below the row top, near black |
| scroll column | boxes at x 724..774, y 72..466 |

The font is **loaded at run time** from `/opt/gresfiles/` with `stb_truetype.h`
(`FZHT_GB18030.ttf` as second font for characters the first lacks; `HB_FONT` /
`HB_FONT2` override). Nothing of the unit's fonts is compiled in or in git, and the build
needs no firmware. Strings are UTF-8. If no font file loads, a built-in free font is
scaled instead (`hb_fallback_font.h`, IBM Plex Mono Regular, SIL OFL 1.1, generated by
`gen_font.py`).

Icons (back arrow, scroll arrows, scroll thumb) are drawn by code, close to the stock
ones but not identical. The stock bitmaps (`opt/gresfiles/*_ovg.bin`) have no header;
their sizes are in a table inside hmi (rcd330-fw `docs/assets-and-localization.md`).

## Menu

- **Drives.** The `homebrew/` folder can be on a USB drive, on the SD card, or on both.
  The launcher takes every mounted file system whose device is `/dev/sd*` (USB, listed
  first, label `USB`) or `/dev/mmcblk*` (SD, label `SD`) from `/proc/mounts`, and
  `/tmp/race/mount/base/0_0` if that list missed it. Where the unit mounts a USB drive
  is not known from the firmware files, hence the mount table. USB reading is **not
  tested**: the emulator has no USB drive.

The menu order, top to bottom, is **Files, Apps, Network, Media test, System info,
Environment dump to USB, Display test card** (`main_items[]` in `hb_launcher.c`, 7 entries;
`handle_tap()` dispatches on the row index). Six rows fit a page, so Display test card is
on the menu's second page. Changed in 5.9.9.51: the standalone **Image viewer** entry was
removed (pictures are opened from Files, which drives the same viewer), **Test card** was
renamed **Display test card**, and **Environment dump to USB** moved to second-last. The
viewer, Files→viewer path and all the other entries are unchanged.

- **Files.** Browse the drives and the system; opens text files on a paged text page and
  pictures in the image viewer (below). First menu entry; see "build 5.9.9.38" below for
  what it lists and how it navigates.
- **Apps.** Runs an executable from a drive under `homebrew/apps/<name>/` (the app loader).
  Added in 5.9.9.50; see "Build 5.9.9.50: the app loader" below and
  `running-homebrew-apps.md`.
- **Network (USB Ethernet, SSH).** Starts the USB-Ethernet driver and the SSH server from
  a drive's key file; see `usb-ethernet-remote-shell.md`.
- **Media test.** A diagnostic for a video player and for sound; see "Media test" below.
- **Image viewer** (opened from Files; the standalone menu entry was removed in 5.9.9.51).
  Files in `homebrew/images/` on every drive, USB first, sorted by
  name on each; the label shows which drive a picture is from. BMP built in, JPEG and
  PNG through `stb_image.h`. Scaled to fit, aspect kept.
  - *Controls.* Stock-style 51x51 boxes drawn over the picture: back (top right),
    previous / next (side edges, vertically centred), rotate, zoom out, zoom in (bottom
    centre), and a label with position, file name and zoom (top left). They show when a
    picture comes up and after a tap, and hide after 3 s without a touch
    (`--ctl-hide`). With the controls hidden a tap only shows them; with them shown a
    tap on the picture hides them. On an error page back and previous / next stay.
  - *Rotation.* The Exif orientation tag of a JPEG is applied (values 6, 3, 8; the
    mirrored values are ignored). The rotate button turns 90 degrees clockwise per tap
    and overrides the tag; the choice is remembered per picture until the folder is
    read again, and is not written to the file.
  - *Zoom and pan.* Levels 1 (fit), 1.5, 2, 3, 4, 6. Zoomed in, a one-finger drag pans;
    at fit size a sideways drag of more than 80 px goes to the next / previous picture.
    No pinch yet. The real panel does report two fingers (owner, 2026-12-16: pinch zoom
    works in CarPlay on the unit, and the device declares two slots, see `--probe`
    below), so pinch is possible; the launcher's touch code follows slot 0 only so far,
    and the emulator can only send one contact, so pinch could not be tested there.
  - *Kept copy.* The decoder child leaves a copy of at most 3,456,000 pixels (2400x1440,
    10.4 MB) in memory shared with the launcher; rotating, zooming and panning draw
    from it, so a file is decoded once. Shrinking averages source blocks, enlarging
    blends the four nearest pixels, and while a finger is dragging the nearest pixel is
    taken (redrawn properly when the finger lifts). The copy is released when the
    session closes.
  - *Memory.* `stb_image` decodes the whole picture: about 4.5 bytes per pixel at peak
    for a JPEG (Y/Cb/Cr planes plus the RGB result), so 108 MB for 24 MP. A picture is
    refused up front when its estimate plus the kept copy exceeds half of `MemFree`
    (`Cached` is not counted), or above 40 MP; `--no-memcheck` skips that check.
  - *Decode in a child process.* Each picture is decoded and scaled by a forked child
    into the shared copy; the child sets its `oom_score_adj` to 1000. If memory runs
    out, the kernel kills that child and the viewer shows an error page. Before this
    (run `photos4`), a 24 MP JPEG passed a looser check with 148 MB free and the OOM
    killer killed the launcher itself at 116 MB resident. hmi and the other stock
    programs were not touched, and the touchscreen grab was released by the kernel.
- **System info.** Nine reports: "Homebrew logs" first (the launcher's and the album art
  library's logs, `df`, and what is in `/tmp` and `/dev/shm`; added in 5.9.9.36 because
  the environment dump failed in the first car test and its message was repainted away
  before it could be read), then overview, memory and CPU, processes, storage, devices,
  network, kernel log, interrupts and I/O. Each runs shell commands, shows the output
  on a paged text page and saves it to `homebrew/reports/<name>_NNN.txt` on the first
  drive that already has a `homebrew/` folder (USB before SD), else on the first drive.
- **Environment dump to USB.** Runs `/opt/hb_envdump.sh --now` and shows what it
  printed (the file name, or "No USB drive found"); since 5.9.9.36 that message is also
  saved as `homebrew/reports/envdump_result_NNN.txt`. See the next section.
- **Display test card.** Colour bars (pixel format), a one-pixel border and corner marks
  (visible size), gradients (depth), and the geometry the driver reports. Last menu entry,
  on the menu's second page. (Named "Test card" before 5.9.9.51.)

## Environment dump (`hb_envdump.sh`)

Purpose: get facts about the real unit without a serial console. Asked for by the owner
on 2026-12-16; part of the `--homebrew` option for now.

- **When.** Once per boot: 45 s after `launch.sh` starts it, it waits up to an hour for
  a USB drive and writes one file. Also from the menu ("Environment dump to USB"), which
  is the one to use after a session, because it then includes the launcher's own log
  with the key codes and touch records seen so far.
- **Where.** `<USB drive>/rcd330_env/env_NNN.txt`, first unused number, at most 30 files
  (then nothing is written until some are deleted). One file per dump, built in `/tmp`
  and copied in one go.
- **USB only** (`/dev/sd*`, FAT), never the SD slot: files written to the SD card by
  earlier debug builds made it unreadable for the unit once
  (`re-notes/media-decode-debugging.md`). `HB_ENV_ANY=1` also accepts the SD card; that is
  for the emulator, which has no USB drive.
- **What.** Firmware ini, kernel version and command line, CPU, memory (`free`,
  `meminfo`, `vmstat`, `zoneinfo`, `slabinfo`), mounts, `df`, `du` of the top-level
  directories and of `/opt/*` and `/usr/*`, partitions, MTD, modules, interrupts, I/O
  memory, System V IPC, sound cards, network interfaces and sockets, kernel and VM
  settings, the C library's version banner, U-Boot environment (`fw_printenv`, if
  present), RTC, environment, CPU frequency, thermal, framebuffer and backlight sysfs
  attributes, galcore parameters, USB / block / platform / I2C / SPI / MMC devices,
  regulators, the members of every sysfs class, GPIO (debugfs, if mounted), every
  process with memory and command line, for `hmi`, `media` and `pwr_agent` their
  status, environment, open files and memory maps, the busybox applet list,
  calibration and init files, the launcher log, the kernel log, the output of
  `hb_launcher --probe`, and at the end a recursive listing of every file on the
  system file systems (not of the storage drives).
- **No `awk`.** The emulator's root file system has no `awk` and no `free` (the stock
  `clear-cache.sh` fails there with "awk: not found"), so the script relies only on
  shell built-ins and `cat` / `ls` / `tr` / `head` / `wc` / `cp`; everything else is
  run if present. Whether the unit has them is one of the things the dump will show
  (the debug builds' USB log loop uses `awk` and did copy logs on the unit).
- **`--probe`** (`hb_probe.h`) is aimed at the open questions below. For each
  framebuffer: the var/fix screen info, and two samples 500 ms apart of every buffer in
  the virtual area: how many pixels are not black, which alpha values occur, how many
  pixels changed, and the pan offset at each sample. That shows which buffer hmi draws
  to, whether it page-flips, and which alpha values it writes. For each input device:
  name, ids, event types, key codes, relative axes, absolute axes with ranges.
- Everything only reads: nothing is written to a device, no events are read from an
  input device, nothing is grabbed. Nothing personal is collected on purpose (no phone
  book, no paired-device list); the process list, kernel log and mount table are
  included as they are.

## First run on the unit (build 5.9.9.32, 2026-12-16)

Source: ten system info reports the owner saved from the launcher's menu (kept outside
git in `test-media/unit-reports/2026-12-16_5.9.9.32/`), and what he saw. No environment
dump file has been looked at yet.

Confirmed by the fact that those reports exist:

- The chord (codes 3 + 5, PHONE + SETUP) opens the launcher, so the PQ key codes of the
  emulated VIP are the unit's.
- Drawing to `/dev/fb0` is visible, the touchscreen grab and the calibration work (the
  owner navigated to System info and opened eight different reports).
- Reports are saved to a real drive.

Reported problems:

- **"The launcher still times out quickly, not sure if it is hmi taking the screen
  back."** Not diagnosed from data (the launcher's log was in `/tmp`, see below, and was
  not in the upload). Two candidate causes, both addressed in 5.9.9.35 without proof
  that either is the one:
  1. *hmi page-flips on the unit* (`FB_MULTI_BUFFER=2`, framebuffer two screens high;
     the emulator's GL shim never flips). The launcher painted into the half that was
     visible when the session opened and repainted every 250 ms; after hmi's next frame
     the other half is on screen and the menu is gone while the session (and the touch
     grab) is still open. Fix: `fb_track()` follows the pan offset and `fb_overdrawn()`
     samples for pixels without the alpha marker, both every 40 ms, with an immediate
     repaint. An hmi frame can then show for up to about 40 ms (a flicker when hmi
     repaints, about 1.6 times a second on the media page while playing).
  2. *Contact bounce closing the session.* A function key pressed during a session
     closes it on release. If the keypad bounces when the chord keys are let go
     (release, press, release), that looks like a press during the session. Fix: a press
     shorter than 120 ms is ignored.
  If neither is it, the next step is the hardware overlay plane (`/dev/fb1`,
  `DISP3 FG`), which hmi's drawing cannot touch.
- **Album art only for the first track**: `/tmp` full, see `re-notes/album-art.md`.

Emulator check of 5.9.9.35 (run `hb35`, full `ui_menu.sh`, with a `/dev/shm` created at
boot so the unit's file locations are used): every row of the 5.9.9.30 table below still
passes; the log and the dump's scratch file are in `/dev/shm`; "repaints because hmi drew
over the picture" counted 7, 3 and 1 in three sessions (the 40 ms check fires), 0
framebuffer pans (the emulator does not flip, so that path is untested), no key press was
ignored as bounce, no segfault. Album art on the same build: run `art35`.

Owner, later the same day: the environment dump from the menu **failed** on 5.9.9.32,
and "the screen refreshed" before he could photograph the message. The failure fits the
full `/tmp` (the dump was built there); the lost message is hmi drawing over the launcher
again. 5.9.9.36 (run `hb36`: the logs report and the saved dump result both checked in
the emulator) keeps both on the drive.

Facts about the unit from the reports:

| item | value |
|---|---|
| board | `Visteon (Freescale i.MX 6Quad/DualLite/Solo) eagle Board`, revision 61013; one CPU listed (ARMv7 rev 10, Cortex-A9, NEON), 1581 BogoMIPS |
| kernel | `3.0.35-5.1.10-g3847f9f`, built 2017-03-14, `console=ttymxc3,115200 ubi.mtd=2 root=ubi0:rootfs rootfstype=ubifs ro` |
| memory | 432,800 kB total; 238 MB free 5 minutes after start with SD playback running (222 MB two minutes later); no swap |
| root file system | UBIFS, **read-only**, 183 MB, 80 % used |
| `/tmp` | tmpfs, **5 MB, 100 % full** at the time of the report. What fills it is not known yet (the emulator's `/tmp` holds 0.4 MB) |
| `/dev/shm` | tmpfs, 216 MB, 8 kB used. Not present in the emulator |
| `/var`, `/mnt/rwfs` | tmpfs, 512 kB |
| `/pss1`, `/pss2` | UBIFS, read-write, about 5.8 MB each |
| MTD | bootloader 4 MB, kernel 12 MB, rootfs 208 MB, pss1 10 MB, pss2 10 MB, logo 12 MB |
| SD card mount | `/tmp/race/mount/base/0_0_0x<id>_<volume id>` (`/dev/mmcblk0p1`, vfat, `rw,sync`): **not** `.../0_0` as in the emulator |
| USB drive mount | `/tmp/race/mount/base/<vid>_<pid>_<serial>_<volume id>` (`/dev/sda1`, vfat, `rw,sync`): vendor, product, serial, volume id |
| key device | `matrix-keypad`, `/dev/event0`, key bitmap `0x7e`: codes 1 to 6, as in the emulator. The kernel logs `+++matrix_keypad_interrupt+++` per key edge |
| touch device | `atmel_mxt_ts T100 touchscreen` on I2C 3, address 0x4b, `/dev/event1` |
| other device nodes | `/dev/tuner_knob` (the tuning dial has its own device, so its turns do not come through the keypad), `/dev/v850srq` (link to the VIP), `/dev/uinput`, `/dev/mxc_vpu`, `/dev/mxc_ipu`, `/dev/galcore`, `/dev/video0`, `1`, `16`, `17`, `/dev/spidev0.0`, `/dev/fb0` (`DISP3 BG`), `/dev/fb1` (`DISP3 FG`) |
| player process | `/usr/bin/media_player 1 118359203 135136419 151913635 hw:0,2` (the track is not on the command line) |
| modules loaded | `g_iap_ncm_audio`, `cdc_ncm`, `usbnet` |
| launcher | pid alive since start, 18 s CPU after 5 minutes |

Consequences already acted on: the SD card path is not fixed (the launcher has read
`/proc/mounts` since 5.9.9.30, which is why it found the drives); nothing of ours is
written to `/tmp` any more (launcher log `/dev/shm/hb.log`, environment dump scratch
file, album art files), with `/tmp` as the fallback where there is no `/dev/shm`. With
238 MB free, the viewer's "half of free memory" rule allows a picture of up to about
24 megapixels as a JPEG.

## Second run on the unit (build 5.9.9.36, 2026-12-16)

Source: eight photos of the unit from the owner (not kept in the repo). No log file from
this run has been read yet; what follows is what the photos show.

| seen on the unit | what it confirms |
|---|---|
| launcher menu, four entries, stock look, the unit's font | font loading from `/opt/gresfiles/`, layout |
| test card: `fb: 800x480 (virtual 800x960) 32 bpp, line 3200, yoffset 480`, `r 8@16 g 8@8 b 8@0 a 8@24` | same pixel format as the emulator; **the visible buffer was the second one (offset 480), so hmi does page-flip on the unit** (the emulator always shows offset 0). Colour bars in the right order, border and corner marks at the screen edges |
| test card: `USB: homebrew/ contains images, reports, reports.zip`, `SD: mounted, no homebrew/ folder` | drive detection from `/proc/mounts`, USB before SD |
| "Homebrew logs": log read from `/dev/shm/hb.log`; `Saved rcd330_env/env_003.txt (733293 bytes) on the drive mounted at /tmp/race/mount/base/<vid>_<pid>_<serial>_<volume id>`; report saved to `USB: homebrew/reports/logs_001.txt`, page 1/17 | the `/dev/shm` move, the boot-time environment dump working on the unit (733 KB), reports to USB |
| key lines in that log: `code=2` (MEDIA) and `code=1` (RADIO), values 1 and 0, press lengths 21 to 133 ms | key codes and values as in the emulator. The 21 ms presses were the owner deliberately testing very short ones; he reports that key presses behave fine, so the 120 ms bounce filter of 5.9.9.35 stays as it is |
| image viewer showing a portrait photo from the USB drive, controls hidden | JPEG decode and display on the unit, pictures from USB |
| Overview: `AP_VER=5.9.9.36`, `CUSTM_PQ=5533NA` | the build that was flashed |

Owner afterwards, with a 29 s video (not kept in the repo): the launcher "mostly stays on
screen now but hmi can still refresh through it and kill it or make it flicker". Sampled
at 2 frames per second with a USB track playing, hmi's media page is on screen in
roughly a quarter to a third of the frames, one frame shows the two pictures mixed, and
at the end of the clip the two alternate about once a second. So following the pan
offset and repainting within 40 ms is not enough: sharing `/dev/fb0` with hmi cannot be
made clean. Key presses behave fine; the short ones in the log were deliberate.

### Overlay plane (5.9.9.37, not yet tried on the unit)

What the firmware does with the two display planes (confirmed in the binaries):

- `/dev/fb0` is `DISP3 BG`, `/dev/fb1` is `DISP3 FG` (i.MX6 IPU display processor).
- hmi opens `/dev/fb0` at start (`0x5f978`) and issues `MXCFB_SET_LOC_ALPHA`
  (`0xc0104626`) with `{enable 1, alpha_in_pixel 1}` through `0x5f504`. That makes fb0
  the plane on top with its own per-pixel alpha. hmi's pixels carry alpha 255 (opaque);
  where it draws transparent pixels, fb1 shows through.
- `carplay_App`, `carlife_daemon` and `libCarPlayPlatformScreen.so` open `/dev/fb1`:
  phone projection video is drawn there, behind hmi's UI. `opt/screenshot` reads both.
- hmi also has `MXCFB_SET_GBL_ALPHA` (`0x40084621`, `0x5f554`, reached from `0x4cf58`)
  and `MXCFB_SET_CLR_KEY` (`0x40084622`); when it uses them was not traced.

What the launcher does now (`hb_ui.h`, "overlay plane"): at session open it sets fb1 to
800x480, 32 bpp, position 0,0, paints its picture there, issues `MXCFB_SET_GBL_ALPHA
{enable 1, alpha 255}` **on fb1** and unblanks it. The plane an alpha ioctl is issued on
becomes the top one, so fb1 covers hmi completely and hmi keeps drawing fb0 unseen. At
close it restores fb0's picture, blanks fb1, issues hmi's `MXCFB_SET_LOC_ALPHA {1, 1}`
on fb0 again, clears fb1 and puts its previous mode back. Signal handlers do the
"blank fb1, give fb0 back" part if the launcher is killed or crashes.

Safeguards: fb0 is still painted as before, so if fb1 cannot be set up or does not show,
the session behaves as in 5.9.9.36; fb1 is left alone when it is not blanked (in use by
phone projection); a file `homebrew/no_overlay` on a drive, or `--no-overlay`, switches
the overlay off.

Hypothesis, not verified: that issuing the alpha ioctl on fb1 puts it on top (this is how
the mainline-era `mxc_ipuv3_fb` driver behaves; the unit's kernel source was not read),
and that hmi does not re-issue its own alpha setting during a session.

Emulator (runs `ovl1`, `hb37`, stock kernel): every step is accepted (`overlay: fb1
"DISP3 FG" 800x480 32 bpp ... ready`, `overlay: on (global alpha ok, unblank ok)`,
`overlay: off, fb0 on top again`), fb1 is back at its old mode afterwards (240x320,
16 bpp), sessions open and close as before, no segfault. Whether the plane is visible
cannot be seen there: the emulator's screen shows fb0.

## Emulator results, build 5.9.9.30 (`--homebrew`, `EMU_VIP=real`)

Run `hb30a`: the package as the patcher wrote it, booted with
`capture.sh --fw ... --ui tools/emu/ui_menu.sh` and the launcher's default options. Run
`hb30b`: the same staged firmware with the launcher and dump script as they are now laid
over it by `run_homebrew.sh` (drive handling and the wider dump were added after
`hb30a`); same results for every row below. Runs `hbdbg` / `hbdbg2`: the dump alone. The
5.9.9.30 package was then rebuilt from the stock tar with those final files (its
`hb_launcher`, `libhb_tap.so` and `hb_envdump.sh` are byte-identical to the ones run in
`hb30b` / `hbdbg2`); that rebuilt package itself has not been booted.

![launcher screens in the emulator](img/homebrew-launcher.jpg)

Screenshots and logs of both runs are kept outside git in `test-media/screenshots/`;
the pictures used are in `test-media/homebrew-card/` (copy its `homebrew/` folder to a
drive).

| check | result |
|---|---|
| boot | English UI, launcher listening 7 s after start, no segfault in the serial log |
| one key alone / chord held 1 s | no menu |
| chord held 3 s | menu |
| viewer, nine files | BMP x4 shown, broken file gives the error page with previous / next, baseline and progressive JPEG, PNG with transparency |
| Exif orientation 6 | shown upright (log: `rotation 1`) |
| rotate button | turned a further 90 degrees (`rotation 2`) |
| previous / next buttons | step through the list both ways |
| controls | shown with a new picture, gone 4 s later |
| zoom in x2, drag, zoom out x2 | 1.5x, 2x, view moved by the drag (`panned to 1259,683`), back to fit |
| sideways drag at fit size | next picture |
| MEDIA pressed and released in a session | closed (`function key 2`), hmi on its media page, restored picture matches |
| tuning dial pressed | session stays open (code 6 seen, ignored) |
| tuning dial turned (`ENC TUNE 1` / `-1` to the emulated VIP) | session stays open; **no key record at all reached hmi's key reader** in the emulator, so codes 7 / 8 are not confirmed there |
| PHONE alone pressed and released | closed (`function key 3`), hmi on its phone page |
| idle timeout in the menu | closed after 60 s (this run used the pre-5.9.9.51 default of 60 s; since 5.9.9.51 the default is 0 = never) |
| viewer left alone for 66 s | still showing the picture |
| chord again | closed |
| "Environment dump to USB" with no USB drive | message "No USB drive found" |
| decode + scale + draw time | 1600x1200 BMP 2.2 to 3.6 s, 1920x1080 JPEG 2.8 s, 1280x960 progressive JPEG 1.7 s, 640x640 PNG 0.5 s (slower than the first version: the kept copy is written at full size up to 3.5 MP, then the view is scaled from it) |

Key codes seen by the tap in that run: 2 (MEDIA), 3 (PHONE), 5 (SETUP), 6 (TUNE_OK),
values 1 and 0 only.

Environment dump in the emulator (`HB_ENV_ANY=1`, SD card standing in for USB):

| check | result |
|---|---|
| first version | found no drive: it used `awk`, which the emulator's system lacks |
| second version (`hbdbg`) | "Could not write": `cp` in the emulator's root file system resolves to a multi-call binary that prints `lsusb`'s usage text and copies nothing. The script now writes the file with `cat` and a redirection |
| current version (`hbdbg2`) | boot mode wrote `rcd330_env/env_001.txt` (555 KB, 93 sections) 45 s after start; `--now` wrote `env_002.txt` |
| not in the emulator's system | `free`, `du`, `ipcs`, `uptime`, `fw_printenv`, `hwclock`, `netstat`, `awk` (reported as "not found" in the file; the unit may have them) |
| the menu entry with a drive present | not screenshotted after the `cat` fix (it runs the same script) |

What `--probe` reported in the emulator (stock kernel, emulated hardware):

- `/dev/fb0`: id `DISP3 BG`, 800x480, virtual 800x960, 32 bpp, r 8@16 g 8@8 b 8@0
  a 8@24, line length 3200, 16 MiB. Buffer 0 (rows 0..479) holds the picture with alpha
  255 on every pixel; buffer 1 (rows 480..959) is all zero and unused; pan offset 0 at
  both samples. So in the emulator hmi draws to one buffer and does not flip.
- `/dev/fb1`: id `DISP3 FG`, 240x320, virtual 240x640, 16 bpp RGB565, all black: the
  IPU's overlay plane, not in use.
- `/dev/event0` (also `/dev/input/event0`): `matrix-keypad`, key codes 1 to 6 only. So
  as far as this device goes there are no codes 7 to 10 in the emulator (PQ model), and
  dial turns cannot arrive through it there.
- `/dev/event1`: `atmel_mxt_ts T100 touchscreen`, `BTN_TOUCH` declared, `ABS_X` /
  `ABS_Y` 0..799 / 0..479, `ABS_MT_SLOT` 0..1 (two contacts declared),
  `ABS_MT_POSITION_X/Y`, `ABS_MT_TRACKING_ID`, `ABS_MT_TOUCH_MAJOR`,
  `ABS_MT_TOOL_TYPE`. The device declares protocol B with two slots, although the
  events the emulator delivers are protocol A style (see "Touch protocol" above); what
  the real panel sends is open.

## Emulator results, first version (build 5.9.9.29, `EMU_VIP=real`)

`tools/homebrew/make_test_sd.sh`, then
`HB_ARGS="--idle 20" tools/emu/run_homebrew.sh test-media/sd/sd_homebrew.img <tag>`
(scenario `tools/emu/ui_menu.sh`). One boot per run; run `menu5` is the current code.

| check | result |
|---|---|
| one key alone / chord held 1 s | no menu |
| chord held 3.2 s | menu 2.0 s after the second key |
| taps | land on the intended control; none reached hmi while the menu was open; first tap after exit reaches hmi |
| viewer | 4 BMP sizes, baseline JPEG, progressive JPEG, PNG with transparency shown; a broken file gives an error page |
| decode + draw time | 1600x1200 BMP 1.8 s, 1920x1080 JPEG 0.7 s, 1280x960 progressive JPEG 0.6 s |
| reports | shown; files on the card (card is mounted `rw,sync`) |
| font | loaded from `/opt/gresfiles/` at run time (both fonts) |
| exits | back button, idle timeout, chord again |
| restored screen | matches the page hmi is on (run `menu5`; wrong in `menu4` before the fix) |
| processes | no segfault in the serial log |

Real photos (`tools/emu/ui_photos.sh`, three JPEGs from a personal collection, card image
not in git; run `photos5` with `--no-memcheck`):

| picture | result |
|---|---|
| 1440x1800 progressive JPEG | shown, 0.8 s |
| 3840x2160 JPEG | shown, 1.3 s |
| 6000x4000 JPEG (24 MP) | decoder child killed by the OOM killer (score 1000, 117 MB resident); error page "not enough free memory"; launcher alive, session closed normally afterwards |

The same ARM binary under qemu-user (host memory) decodes the 24 MP file in 1.6 s, so
the limit is memory, not the decoder. The emulator keeps the root filesystem in RAM
(`Cached` 235 MB of 432 MB), which the unit does not; free memory on the unit is not
measured.

Framebuffer as reported in the emulator (first version's log): 800x480, virtual 800x960, 32 bpp, line length
3200, yoffset 0, r 8@16, g 8@8, b 8@0, a 8@24. Memory in the emulator: 432 MB total,
about 135 MB free plus 235 MB cached.

Harness traps:

- The emulated VIP releases every held key when its control connection (TCP 4444)
  closes. `capture.sh`'s `vip` helper opens one connection per command, so it can only
  tap. The scenarios use `viphold`, which sends a timed sequence over one connection.
- A scenario that waits too long between taps lets the idle timeout close the session;
  later taps then go to hmi.
- Stopping a run by killing only the emulator leaves `capture.sh` and its scenario
  alive; they then send their keys and taps to the next emulator started (ports 4444 /
  4445 are fixed). Make sure no `capture.sh` is left before starting another run.

## Media test (diagnostic for a video player; build 5.9.9.43)

Purpose: find out on the unit whether a program of ours can show video through the
hardware decoder and play sound, before a player is built. Nothing here is a player with
controls. Source: the "media test" section of `tools/homebrew/hb_launcher.c`.

**What the firmware provides (confirmed from the stock package and the unit dump of
2026-12-16):** GStreamer 0.10 with `vpudec` (Freescale VPU hardware decoder; its caps
list H.264, MPEG-4, Xvid, MPEG-1/2, VC-1/WMV3, VP8, MJPEG), `mfw_v4lsink` (video output
through `/dev/video16` = "DISP3 BG" or `/dev/video17` = "DISP3 FG"), `ffdec_h264`,
`ffdec_aac`, `avidemux`, `asfdemux`, `alsasink`, `wavparse`, and with the media patch
`qtdemux` in `/opt/gstplugins`. Absent: matroska, mpegts, flv, videoscale, videorate. The
kernel log of the unit shows `VPU initialized` and both video devices. The stock
`usr/bin/media_player` itself contains a video path (strings `decvd`, `vdsink`).

**Two obstacles found before the first car test:**

- `/usr/bin/gst-launch-0.10` and `gst-inspect-0.10` are shipped with mode 0644 (not
  executable) on a read-only root file system, in the package and on the unit. Starting
  them answers "Permission denied". They are started through the dynamic loader instead:
  `/lib/ld-linux.so.3 /usr/bin/gst-launch-0.10 ...`, which only needs to read the file.
  `aplay` is 0755; `amixer`, `arecord`, `alsactl` are absent.
- The ALSA `default` device is not the media output. `/etc/asound.conf`: `default` ->
  `asymed` -> `dmix_44100` -> `hw:1,1` (`mlink_ssi`, the MirrorLink stream on card
  `alps-a2dp`). The stock player is started as `/usr/bin/media_player 1 ... hw:0,2` (seen
  in the environment dumps) and opens `plughw:0,2` (`ESAI_ASRC` on card
  `Eagle2-platform`, one playback substream, no dmix in front of it). The media test
  therefore uses `plughw:0,2`; the first line of a file `homebrew/audio_device` on a
  drive replaces it. Hypothesis, not verified: while the stock player holds `hw:0,2` a
  second open is refused as busy, and whether that stream reaches the amplifier depends
  on the source the VIP/DSP has selected.

**Menu "Media test":**

| Entry | What runs |
|---|---|
| Audio and video info | report: sound cards, PCM streams and their state, video devices, both planes, presence of each pipeline element, `gst-inspect` of `vpudec`, `mfw_v4lsink`, `alsasink` |
| Tone, media output, GStreamer | `filesrc ! wavparse ! audioconvert ! audioresample ! alsasink device=plughw:0,2` |
| Tone, media output, aplay | `aplay -D plughw:0,2` (until 5.9.9.47; from 5.9.9.48 this row is "Play mode", see "Build 5.9.9.48: play modes") |
| Tone, default output, aplay | `aplay` (until 5.9.9.45; from 5.9.9.46 this row is "Sound output") |
| Tone on each output in turn | `aplay -D plughw:C,D` for 0,0 0,1 0,2 0,3 0,4 1,1 1,2, three seconds each, current one shown |
| Test variants for the last video | the list below |

The tone is a generated WAV (440 Hz, 3 s, 44.1 kHz stereo) in `/dev/shm`.

**Video files.** Tapping an `.mp4`, `.m4v` or `.mov` in the file browser runs the first
variant at once. If the pipeline ends with exit code 0 the file list returns; otherwise
its output is shown and the back button leads to the variants. There are no playback
controls; a touch stops the run. From 5.9.9.48 what happens after the file ends follows
the play mode ("Build 5.9.9.48: play modes").

| Variant | Pipeline (after `filesrc ! qtdemux name=d`) |
|---|---|
| Video and sound, overlay plane | `d.video_00 ! queue ! vpudec ! mfw_v4lsink device=/dev/video17` and `d.audio_00 ! queue ! ffdec_aac ! audioconvert ! audioresample ! alsasink` |
| Video only, overlay plane | the video branch alone |
| Sound only | the audio branch alone |
| Decode speed, hardware, no picture | `vpudec ! fakesink sync=false` |
| Decode speed, software, no picture | `ffdec_h264 ! fakesink sync=false` |
| Video and sound, main plane | as the first, with `/dev/video16` |

Each run saves a report `homebrew/reports/media_<variant>_NNN.txt`: file, pipeline,
sound device, how it ended (by itself, touch, key, killed), exit code, running time and
the output of `gst-launch -v` with `GST_DEBUG=2`. The plugin registry is a separate file
(`/dev/shm/hb_gst_registry.bin`), prepared before the timed run.

**Planes.** For the overlay variants the session stops drawing, unmaps fb1 and leaves it
the opaque top plane (`overlay_pause(0)`), so the sink's picture is on top; afterwards
`overlay_resume()` sets fb1 back to 800x480 32 bpp and the next frame re-issues the
global alpha and unblank. For the main plane variant fb1 is blanked and fb0's local alpha
restored first. The stock rear-camera program `/opt/camera` uses the same pair
(`/dev/fb1`, `/dev/video17`): engaging reverse during a session or a video is untested.

**Emulator (2026-12-16, `tools/emu/ui_media.sh`, runs `med1` to `med4`).** The emulator
has the two sound cards by name but no audio output, no VPU and no V4L2 output device,
so playback cannot be judged there. Found and fixed with it: the non-executable
`gst-launch` (above); the info report printed nothing because its script was longer than
`run_text()`'s 1024-byte command buffer (now sized to the script); the info report hung
for ever on `read < /proc/asound/card0/pcm0c/sub0/status`, a read that never returns in
the emulator (each such file is now read by a background `cat` that is killed after two
seconds; whether the unit blocks the same way is not known). Confirmed there: the tone
and the "Sound only" pipelines run to the end with exit code 0, software decoding of a
34 s 854x480 clip into `fakesink` completes (24.8 s under emulation, which says nothing
about the unit's CPU), the video variants stop at
`vpudec_core_init: Func VPU_DecGetVersionInfo failed` as expected without a VPU, the
overlay is paused and resumed around them, a run is stopped by touch, reports are saved,
and the session closes with the screen restored. Not verified anywhere yet: a picture,
sound, and the plane handover on real hardware.

Fourth emulator pass (`med4`, with the sound device change): tone through GStreamer on
`plughw:0,2` exit code 0; the each-output tone names the current output on screen and
stops by touch (in the emulator `aplay` reports `write error: Input/output error` on the
outputs, its sound devices being stand-ins); all video variants, the overlay handover for
both planes and the session close as before.

Build: 5.9.9.43 = 5.9.9.41 with this launcher. Compared file by file, the two packages
differ only in `opt/hb_launcher` and `opt/stdplus.ini`. sha256 of the package
`dcd7f7b2…745d45`, of the launcher `6ce83b3f…`. Not yet on the unit.

### First run of the media test on the unit (build 5.9.9.43, 2026-12-16)

Reports: `test-media/unit-reports/2026-12-16_5.9.9.43/` (outside git). This was also the
first run of the stripped `libmedia_fixes.so` and `libhb_tap.so` on hardware: the build
booted, the chord opened the launcher, and media played.

**Sound: confirmed working.**

- "Sound only" on a 60 s MP4 (`qtdemux ! ffdec_aac ! ... ! alsasink device=plughw:0,2`):
  ran 60.5 s, exit code 0, audible. `gst-launch` started through `/lib/ld-linux.so.3`
  works on the unit.
- Which stream is audible depends on the source selected on the unit (reported by the
  owner): with the radio selected nothing of ours is heard; with **Media selected and no
  source available** (so that `media_player` is not running) the tone is heard on
  several outputs, each sounding different. Mapped in the fourth unit run (5.9.9.50):
  `0,0`/`0,2` main music, `0,3`/`0,4` dead, `0,1`/`1,1`/`1,2` fixed-rate aux (phone/nav).
- "Tone on each output in turn" (`aplay -D plughw:C,D`): accepted (exit code 0) on 0,0
  0,1 0,2 0,4 1,1 1,2; refused on 0,3 (`SSI_ASRC`) with `pcm_write: Input/output error`.
  Accepted does not mean routed to the amplifier.
- At the end of the 60 s run `alsasink` logged `SNDRV_PCM_IOCTL_PREPARE failed (-16):
  Device or resource busy` during reset; it did not affect playback.

**Video: fails in the hardware decoder, before any display is involved.**

> **Superseded (2026-12-18).** This is the raw-MP4 route of 5.9.9.43/44, where `vpudec`
> was handed H.264 in the MP4 AVC layout (length-prefixed NALs + out-of-band `codec_data`)
> and failed within ~1 s. Hypothesis (a) below — the decoder does not take that layout —
> was correct. From 5.9.9.46 the launcher repackages H.264-from-MP4 to Annex-B in an AVI
> container before the decoder, and the 5.9.9.50 unit run plays H.264 (and MPEG-4 and
> MJPEG) to EOS at full frame rate, 360p through 1080p/12M. See "Fourth run of the media
> test on the unit (build 5.9.9.50)". The analysis below is kept as the record of the
> original failure.

- `vpudec` starts: `plugin 3.0.11`, `wrapper 1.0.35 (Aug 4 2015)`, `vpulib 5.4.23`,
  `firmware 2.1.9.36350`, product `i.MX6Q/D/S`; it accepts the caps from `qtdemux`
  (`video/x-h264, stream-format=avc, alignment=au, profile=main, codec_data=...`) and
  prints `bitstreamMode 1, chromaInterleave 1, mapType 0, tiled2LinearEnable 0`.
- About 1.0 s later: `vpudec.c:1521 gst_vpudec_chain: Func VPU_DecDecodeBuf failed!! with
  ret 1`, then `unknown error detect`, `pipeline doesn't want to preroll`, and on shutdown
  `VPU_DecFlushAll failed!! with ret 1`. Same in "Decode speed, hardware" (no sink at
  all) and in "Video only, overlay plane", with `test_360p.mp4` (Main profile).
- With sound in the pipeline (`hi_480p_2M.mp4`, High profile, and `test_360p.mp4`) no
  error was printed within 5 to 10 s; the pipeline stayed in preroll until stopped by
  touch. Not explained.
- `/proc/interrupts` in two "Interrupts and I/O" reports of that session shows
  `VPU_CODEC_IRQ` at 0. Whether those reports were taken after a decode attempt is not
  known (5.9.9.44 records the counters around every run).
- The display handover (`overlay_pause` / `overlay_resume`) was exercised and the session
  recovered each time; whether a sink can draw is still untested because no frame was
  ever decoded.

Hypotheses, neither verified: (a) the decoder library does not handle H.264 in the MP4
layout (length-prefixed NAL units with `codec_data`), which the stock software never
gives it (CarPlay feeds a byte stream through `libvpu` directly, and the stock MP4 demuxer
is the unusable one); (b) the VPU never signals completion (interrupt counter 0) and the
1 s is a timeout.

"Decode speed, software" was stopped by touch after 24 s and that build could not say how
far it had got.

### Build 5.9.9.44: more routes into the decoder, and numbers

- `.avi` through the stock `avidemux` (H.264 as a byte stream; sound `ffdec_mp3`) and raw
  `.h264` / `.264` files (`filesrc ! "video/x-h264,width=854,height=480,framerate=25/1" !
  ...`; a bare `video/x-h264` filter is refused with "Filter caps do not completely
  specify the output format", `typefind=true` and a `typefind` element decode nothing;
  tried in the emulator, run `med6`). The values in the filter are nominal.
- Variant "Software decode, video and sound": `ffdec_h264 ! mfw_v4lsink` on the overlay
  plane, i.e. the display path without the VPU.
- Every report: `VPU`/`IPU` lines of `/proc/interrupts` before and after, the last 25
  kernel log lines, and for the decode-speed entries the frames decoded, the media time
  reached and the ratio to real time (counted from `fakesink`'s per-buffer lines).
- Emulator (`med5`): software decode of the 34 s clip from MP4 and from AVI, 1016 frames
  each, counted correctly; the VPU variants fail as before; "Software decode, video and
  sound" runs until stopped. Package differs from 5.9.9.43 only in `opt/hb_launcher` and
  `opt/stdplus.ini`; sha256 `73256128…`, launcher `a4b530a9…`. Not yet on the unit.
- Diagnostic files for 5.9.9.43 and later (no new build needed): `diag_mpeg4_480p.mp4`
  (MPEG-4 Simple Profile) and `diag_mjpeg_360p.mov`: a picture from either means the VPU
  works and hypothesis (a) holds.

Test files (outside git, `test-media/video/`): byte-stream repackagings
`*_annexb.avi` and `*.h264` of three of the MP4 files (same video data), and H.264 + AAC in MP4, 360p to 1080p,
130 kbit/s to 12 Mbit/s, Baseline, Main and High profile, 23.976, 25 and 30 fps.

### Second run of the media test on the unit (build 5.9.9.44, 2026-12-16)

Source: seven new reports `media_av_overlay_005` to `011` (outside git,
`test-media/unit-reports/2026-12-16_5.9.9.44/`). All are "Video and sound, overlay
plane" started by tapping the file; every run ended by itself with exit code 0.

| File | Route | Decoder input | Frames rendered | Rate | IRQ counted |
|---|---|---|---|---|---|
| `diag_mjpeg_360p.mov` | `qtdemux` | `image/jpeg` 640x360 | 999 | 24.97 fps | `VPU_JPG_IRQ` +1000 |
| `diag_mpeg4_480p.mp4` | `qtdemux` | `video/mpeg` v4 with `codec_data` | 1000 | 24.99 fps | `VPU_CODEC_IRQ` +1003 |
| `hi_480p_2M.h264` (High, 744x480) | raw file | byte stream | 1436 | 24.97 fps | +1666 |
| `hi_480p_2M_annexb.avi` | `avidemux` | byte stream, `codec_data` with start codes | 1439 | 23.97 fps | +1445 |
| `short_Jhj_480p.h264` (Main, 854x480), twice | raw file | byte stream | 1015 | 25.00 fps | +1020 |
| `short_Jhj_480p_annexb.avi` | `avidemux` | byte stream | 147 | 4.3 fps | +1020 |

Confirmed by these logs:

- **The hardware decoder works**: H.264 Main and High profile, MPEG-4 and MJPEG, at the
  file's frame rate, with `mfw_v4lsink` on `/dev/video17` reporting every frame rendered
  ("Total rendered", "render fps") and the IPU interrupt (`imx-ipuv3`, line 38) counting
  about two per frame. Sound and picture run in one pipeline on the sound sink's clock
  (`New clock: GstAudioSinkClock`). Decoder output is NV12 (I420 for MJPEG), width padded
  to a multiple of 16 with `crop-right`.
- **The failure of build 5.9.9.43 is the H.264 layout, not the decoder** (hypothesis (a)
  of the first run). The same streams that fail from `qtdemux`
  (`stream-format=avc`, `codec_data=014d40…`, i.e. length-prefixed NAL units and an
  `avcC` record) decode from a raw file and from AVI (start codes). `VPU_CODEC_IRQ` was
  0 before the first working run: the earlier failures never got as far as a decode.
- MPEG-4 from the same `qtdemux` works, so the demuxer and the queue are not at fault.
- `short_Jhj_480p_annexb.avi` decoded completely (interrupts +1020) but showed 147
  frames: from 7.7 s on `basesink` dropped the rest as late ("A lot of buffers are being
  dropped"). Known about the file: it was written with a rate of 600 per second (the AVI
  holds 20320 index entries for 1016 frames, one frame followed by 19 empty entries;
  `avidemux` reports `framerate=600/1`). Hypothesis, not tested: `vpudec` recomputes
  timestamps for reordered frames with the caps frame rate as its step, which goes
  wrong at 1/600 s. Against it: `hi_480p_2M_annexb.avi` has the same rate (36011 entries
  for 1439 frames) and B-frames and played at 23.97 fps. The fault lies between decoder
  output and display (decoded 1020, shown 147), not in the decoder. The AVI files would
  need remaking with the real frame rate to separate file from player.
- Harmless in every run: `mfw_gst_v4l2_display_init: Wrong display width/height
  information`, `alsa-reset: pcm prepare error: Device or resource busy` at the end,
  `ERROR: v4l2 capture: slave not found!` in the kernel log (the camera driver),
  one `ffdec_mp3 … Header missing` at the start of an AVI.

Not established by the logs: what was visible on the screen (position, scaling, whether
the picture was complete), and how the sound was. No H.264 MP4 was run on this build,
and neither the software-decode variant nor the decode-speed entries.

### Build 5.9.9.45: H.264 from MP4 converted by the launcher

The unit has nothing that converts the MP4 layout to a byte stream: no `h264parse`
(`/usr/lib/gstreamer-0.10` and `/opt/gstplugins` listed from the unit dump), and
Freescale's own MP4 demuxer `aiurdemux` does not work in this firmware
(`re-notes/m4a-aac-ogg-decode-fix.md`). The launcher therefore converts
(`tools/homebrew/hb_mp4.h`):

- `mp4_probe()` reads `moov` and takes the first video track whose sample description
  is `avc1` or `avc3`: size, time scale and the most common sample duration (frame
  rate as a fraction), `avcC` (NAL length size, SPS, PPS), `stsz`, `stsc`,
  `stco`/`co64`; and the format of the first sound track.
- `mp4_feed()` writes SPS and PPS with start codes, then every sample in file (decode)
  order with each length prefix replaced by a start code.
- `hb_launcher --annexb FILE` writes that stream to stdout. The media test runs
  `"$HB_SELF" --annexb "$HB_F" | gst-launch -v fdsrc ! "video/x-h264,width=W,height=H,framerate=(fraction)N/D" ! vpudec ! mfw_v4lsink device=/dev/video17  filesrc location="$HB_F" ! qtdemux name=d d.audio_00 ! queue ! ffdec_aac ! audioconvert ! audioresample ! alsasink device=$HB_ADEV`:
  the video and the sound are two branches of one pipeline, `qtdemux`'s video pad stays
  unlinked (as in "Sound only", which works on the unit).
- Used for MP4/MOV with an H.264 track in the hardware variants (overlay plane, video
  only, main plane, decode speed hardware). Other codecs in MP4/MOV keep the `qtdemux`
  route (it works for MPEG-4 and MJPEG), the software variants keep `qtdemux !
  ffdec_h264`. A sound track that is not `mp4a` is left out. The report says which route
  was taken and why.
- Limits: the byte stream carries no timestamps, so the picture is paced by the frame
  rate in the caps and lip sync relies on a constant frame rate (edit lists and
  variable frame rates are ignored); no seeking; fragmented MP4 (no sample tables in
  `moov`) is refused and falls back to `qtdemux`.
- After a run the launcher waits until the whole process group has ended (the shell,
  the converter and `gst-launch`) before it takes the overlay plane back.

Host check (`cc` build of `hb_mp4.h` against `ffmpeg`): for `short_Jhj_480p.mp4`,
`test_480p.mp4`, `hi_480p_2M.mp4` and `hi_1080p_8M.mp4` the converted stream decodes to
exactly the frames of the MP4 (MD5 of the raw decoded video equal, frame for frame);
`diag_mpeg4_480p.mp4` and `diag_mjpeg_360p.mov` are refused with the codec named.

Emulator (`tools/emu/ui_media_feed.sh`, run `feed2`, new launcher on the 5.9.9.44
package; no hardware decoder there, so the stream goes into `ffdec_h264`):

- `hb_launcher --annexb short.mp4 | gst-launch fdsrc ! "video/x-h264,…,framerate=30/1" !
  ffdec_h264 ! fakesink`: 1016 of 1016 samples written, 1015 frames out, EOS, exit 0.
  The last frame is not delivered: a byte stream has no end marker for the final
  picture, and nothing follows it.
- The same with `filesrc ! qtdemux name=d d.audio_00 ! queue ! ffdec_aac ! audioconvert !
  fakesink` as a second branch: both branches deliver (video 1018 and sound 1379
  `fakesink` lines), EOS, exit 0. The unlinked video pad of `qtdemux` does no harm.
- A tapped file in the launcher: the report shows the conversion line and the pipeline
  above, fails at `VPU_DecGetVersionInfo` as every hardware route does in the emulator,
  no `gst-launch` or converter process is left, the overlay plane and the session are
  restored.

Build `…+Art+HB_5.9.9.45.tar`: differs from 5.9.9.44 only in `opt/hb_launcher` and
`opt/stdplus.ini`; sha256 `72b32427…`, launcher `52f70fce…`. Run on the unit: see the
next section (the stream is accepted; 720p and 1080p drop frames; lip sync not
established).

### Third run of the media test on the unit (build 5.9.9.45, 2026-12-17)

> **Superseded (2026-12-18) for the drop-frames finding.** The "720p and 1080p drop
> frames" result below was the 5.9.9.45 `--annexb` feed (a formless byte stream through
> `fdsrc` in 4 KB pieces). The test this section proposed — "the same video as AVI (whole
> frames) at 720p and 1080p: if that plays at full rate, the feed is the cause" — was run
> on 5.9.9.50 and the feed **was** the cause: with the 5.9.9.46 frame-aligned AVI feed,
> 720p plays at 23.98 fps and 1080p at 23.8 fps (8M and 12M), interrupt-per-picture back
> to ~1.0 (was 3.2–5.4 here). See "Fourth run of the media test on the unit (build
> 5.9.9.50)". The sound-routing observations further down are refined there too. Kept as
> the record that pinned the cause to the feed.

Source: nineteen reports (outside git, `test-media/unit-reports-2026-12-17-run3/`),
twelve "Video and sound, overlay plane", six tone tests and one memory/CPU report, from
two power cycles (the interrupt counters restart between report 005 and 006). Only the
logs are evaluated here; what was visible and audible is not recorded in them.

| File | Route | Ended | Frames rendered of | Rate | `VPU_CODEC_IRQ` (`VPU_JPG_IRQ`) |
|---|---|---|---|---|---|
| `diag_mjpeg_360p.mov` | `qtdemux` | by itself, 40.0 s | 1000 of 1000 | 24.99 fps | (+1000) |
| `diag_mpeg4_480p.mp4` | `qtdemux` | by itself, 40.0 s | 1000 of 1000 | 24.99 fps | +1003 |
| `hi_480p_2M_annexb.avi` | `avidemux` | by itself, 60.0 s | 1439 of 1439 | 23.97 fps | +1445 |
| `hi_1080p_8M.mp4` (1676x1080) | converted, `fdsrc` | by itself, 60.0 s | 122 of 1439 | 2.0 fps | +4638 |
| `hi_1080p_12M.mp4` (1676x1080) | converted, `fdsrc` | by itself, 101.0 s | 70 of 1439 | 0.7 fps | +7767 |
| `hi_720p_8M.mp4` (1116x720) | converted, `fdsrc` | stopped by a key after 8.0 s | 116 | 14.5 fps | +696 |

Confirmed by these logs:

- **`vpudec` takes the converted stream from `fdsrc`** (the open point of 5.9.9.45): the
  caps are accepted, the decoder starts, decoded pictures reach `mfw_v4lsink`, the
  pipeline runs to EOS with exit code 0, and the sound branch from the second
  `filesrc ! qtdemux` runs beside it (`ffdec_aac`, 48 kHz, clock `GstAudioSinkClock`).
- **At 720p and 1080p the converted route does not keep up.** `basesink` drops nearly
  every picture as late ("A lot of buffers are being dropped … this computer is too
  slow", 50 to 56 warnings per run). The 12 Mbit/s file took 101 s for 60 s of video,
  so there the decode ran below real time; the 8 Mbit/s file ended on time but with
  122 pictures shown. The first picture took 1.7 s (pipeline `PREROLLED` at 2.3 s).
- The three routes that hand the decoder whole frames (`qtdemux` for MPEG-4 and MJPEG,
  `avidemux` for H.264) again played every frame at the file's rate.
- The decoder interrupt count per picture differs sharply: about 1.0 for the whole-frame
  routes, 3.2 (1080p 8M), 5.4 (1080p 12M) and about 3.6 (720p 8M) for the converted
  route; in the second run a raw 480p file through `filesrc` had 1.16.
- Memory and CPU report: `MemTotal` 432,800 kB, 209,752 kB free, one processor listed in
  `/proc/cpuinfo` (ARMv7 rev 10, Cortex-A9), load average 2.3 with the unit idle in the
  launcher.

Not established, and why:

- **No H.264 MP4 at 480p was run**, and no AVI or raw file above 480p, so this run does
  not separate "the converted feed is slow" from "720p and 1080p are too much for this
  unit". Hypothesis, not tested: the feed. `fdsrc` delivers the stream in 4,096-byte
  pieces with no frame boundaries; a 1080p picture at 8 Mbit/s is about 40 kB, so the
  decoder is started about ten times on an incomplete picture before it has one
  (`bitstreamMode 1` in the log), which would explain both the interrupt count rising
  with the bit rate and the lateness. At 480p and 2 Mbit/s a picture is about 12 kB and
  the cost is small. The test for it is the same video as AVI (whole frames) at 720p and
  1080p: if that plays at full rate, the feed is the cause.
- `hi_720p_4M.mp4` did not start (reports 009 to 011): the sound device was busy, see
  below.

Sound device busy after a stop by key (reports 009 to 011, three tone tests):
`plughw:0,2` could not be opened ("Device or resource busy") from the moment report 008
was stopped with a hard key until two minutes later. The kernel log shows a playback
stream being opened on the media device 7 s after that key press, not by the launcher.
Hypothesis: the key also reached the unit's own software, which started its player and
held the device. Stops by touch (reports 001, 005, 012) left the device free. The video
did not start either in that state, because one failing sink stops the whole pipeline.

Owner's observation (2026-12-17, not from the logs): the dependable set-up for the media
test is the unit's source set to **AUX input** before the launcher is opened. Once a
USB drive or SD card has been selected as the source there is no way back to "no
media source" short of a restart, and the unit's own player then stands between the
launcher and the sound device. This fits the busy device above. The owner's impression
is also that with AUX as the source the audible output is `plughw:0,1`, not the default
`plughw:0,2` (stated as a belief, to be checked with the sound output row of 5.9.9.46;
in the tone tests `0,1` opened and played to the end in both passes), and that
`plughw:1,1` (the stream ALSA's `default` leads to) was audible too; and that
`plughw:0,2` does reach the speakers when the unit is on the media screen with no
media selected (the set-up of the earlier runs). Reading, not verified: each playback
stream belongs to a source of the unit's audio routing (`0,2` to media), so what is
audible follows the selected source. Not established:
which stream is routed to the speakers for which source, and why.

Tone tests: "Tone on each output in turn" opened and played to the end on `plughw:0,1`,
`0,3`, `0,4`, `1,1` and `1,2` in the first pass (`0,0` "Invalid argument", `0,2` busy)
and on all but `0,3` (write error, Input/output error) in the second. Which of them were
audible is not in the logs.

Harmless, as before: `alsa-reset: pcm prepare error: Device or resource busy` at the end
of each run, `Wrong display width/height information`, `ERROR: v4l2 capture: slave not
found!`; new with the converted route: `Unsupport newsegment format 2` (`fdsrc` sends a
byte-based segment) and "Received buffer without a new-segment. Assuming timestamps
start from 0", and `VPU iram is less than needed` at 1080p.

### Build 5.9.9.46: frame-aligned feed, sound output choice, build in the title

Not yet on the unit. Changes to the launcher only (`tools/homebrew/hb_launcher.c`,
`hb_mp4.h`):

- **H.264 from MP4 goes through the pipe as an AVI stream.** `hb_launcher --avi FILE`
  (`mp4_feed(..., avi = 1)`) writes a video-only AVI: `RIFF/AVI`, `hdrl` with `avih`
  and one `strl` (`vids`/`H264`, rate/scale = the track's frame rate), then `movi` with
  one `00dc` chunk per sample (start codes as before, SPS and PPS in front of the first
  sample), no index. The media test runs
  `"$HB_SELF" --avi "$HB_F" | gst-launch -v fdsrc ! avidemux name=v v.video_00 ! queue ! vpudec ! mfw_v4lsink …`
  with the sound branch unchanged. Reason: the hypothesis of the third run (the decoder
  starved by 4,096-byte pieces); `avidemux` is the route that played every frame on the
  unit, and it stamps each frame from the frame rate. `--annexb` remains as an option
  but is no longer used by the menu. Sizes are exact when the length prefix is 3 or 4
  bytes; the lists are declared as 2 GiB otherwise, and capped at 2 GiB (a longer video
  track would end there: not handled).
- **Sound output row in the Media test menu** (fourth row, in place of "Tone, default
  output, aplay"): each tap takes the next of automatic, `plughw:1,1`, `0,1`, `0,2`,
  `0,0`, `0,3`, `0,4`, `1,2`, `default`. "automatic" is the first line of
  `homebrew/audio_device` on a drive, else the default, which is **`plughw:1,1` from
  this build on** (was `plughw:0,2`; the owner's request after the third run: `0,2` is
  only audible on the media screen with no media selected, `1,1` and `0,1` with AUX as
  the source). The choice applies to the
  tone rows and to every video variant, lasts until the launcher process ends, is
  written nowhere, and is marked in the report ("chosen in the menu").
- **Menu title** shows the firmware label and build: `CUSTM_PQ` and the last number of
  `AP_VER` from `stdplus.ini` ("Homebrew  5533NA.46"; a label that already contains a
  dot is shown as it is).

Checks:

- Host: for `short_Jhj_480p`, `test_480p`, `hi_480p_2M`, `hi_720p_8M` and
  `hi_1080p_12M` the AVI output decodes (`ffmpeg`) to exactly the frames of the MP4
  (MD5 of the decoded video equal), frame count and rate as in the track, RIFF size
  equal to the file size. The ARM binary under `qemu-arm` writes the same bytes as the
  host build.
- Emulator (`tools/emu/ui_media_feed.sh`, runs `feed3` and `feed4`, new launcher on the
  5.9.9.45 package). `feed3` found a fault: the option test looked at the wrong
  character and `--avi` wrote the byte stream, which the stock `avidemux` refused ("The
  stream is of a different type than handled by this element"). Fixed; `feed4`:
  `hb_launcher --avi short.mp4 | gst-launch fdsrc ! avidemux ! fakesink` delivers 1016
  buffers for 1016 samples, each with a time stamp and duration (0, 33.3 ms, 66.7 ms …
  33.83 s) and caps `video/x-h264, variant=itu, framerate=30/1, width=854, height=480`,
  EOS, exit 0: the stock `avidemux` reads the stream from a pipe and hands on whole
  frames. With `ffdec_h264` and the sound branch beside it both branches deliver and
  the pipeline ends with EOS (the frame count from the `-v` output of two sinks is not
  exact, lines of the two interleave: 1007 counted).
- Emulator (`tools/emu/ui_media.sh`, run `media46b`, build 5.9.9.46): two taps on the
  sound output row change its text to `plughw:0,2` and `plughw:0,0`; the next tone
  report says `Sound device ($HB_ADEV): plughw:0,0 (chosen in the menu)`.

Build `…+Art+HB_5.9.9.46.tar` (baseline options plus `--sw-build`): differs from
5.9.9.45 only in `opt/hb_launcher` and `opt/stdplus.ini`; sha256 `50f59785…`, launcher
`323abcb1…`. Emulator run `ver46` (an earlier package of the same build, before the
default sound output changed): System information shows `Software:5533NA.46`, the
launcher's title `Homebrew  5533NA.46`. The last change, the default `plughw:1,1`, is
checked only by the string in the binary.

Not established: whether the frame-aligned feed removes the dropped pictures at 720p
and 1080p on the unit (no hardware decoder in the emulator), and lip sync. For the unit
test the card also carries `hi_720p_4M_annexb.avi`, `hi_720p_8M_annexb.avi` and
`hi_1080p_8M_annexb.avi` (made on the host with `ffmpeg`, same video data as the MP4s,
MP3 sound): they go through `avidemux` from the file, independent of the launcher's
converter, and separate "feed" from "resolution".

Full-length files for the unit (2026-12-18, on the test drive as `video/full_*`): the
five test videos at 480p, complete (27 s to 3 min 33 s, 0.3 to 2.4 Mbit/s), as AVI
with MP3 sound, and three of them also as the original MP4. The AVI files are the
route with the best record on the unit (H.264 with start codes through the stock
`avidemux`). They were made from the launcher's own converter output
(`hb_mp4.h` built on the host, `--avi`) with the sound added by `ffmpeg -c:v copy`, so
the header carries the real frame rate (24000/1001, 25/1, 30/1) and one entry per
frame: the earlier `*_annexb.avi` files written by `ffmpeg` from a raw stream declare
600 per second with empty entries between frames, and one of the two dropped most
pictures on the unit. The decoded video of each file is identical to its MP4 (MD5).
Not yet played on the unit.

### Build 5.9.9.48: play modes

Requested by the owner (2026-12-18): play modes only, no transport controls, and the
picture stays full screen. Source: `video_play_from()` in
`tools/homebrew/hb_launcher.c`.

**Play mode row in the Media test menu** (third row, in place of "Tone, media output,
aplay"; the tone through `aplay` is still part of "Tone on each output in turn"). Each
tap takes the next mode; the choice lasts until the launcher process ends and is
written nowhere.

| Mode | After a file ends |
|---|---|
| one file | back to the file list (as before) |
| repeat one file | the same file again |
| folder | the next video file of the folder, in the file list's order, from the opened file to the last one; then the file list |
| repeat folder | as "folder", starting over at the first file after the last |
| shuffle folder | the opened file first, then the other files in a random order; a new random order for each further round, never the same file twice in a row |

"Folder" is the folder of the opened file, its video files only (`.mp4`, `.m4v`,
`.mov`, `.avi`, `.h264`, `.264`), no subfolders.

**How it runs.** Each file is one run of the existing first variant (video and sound,
overlay plane), so nothing about the picture changes. Between two files the launcher's
own screen shows for the time the pipeline needs to end and start, with the line "Play
mode: …, file N of M." (the same line is in the report). There is no next/previous: a
touch (or the key chord, or the 20-minute limit of a run) stops the file and ends the
whole sequence, and the file list returns.

**Files that do not play.** `gst-launch` 0.10 ends with exit code 0 after a pipeline
error as well (emulator, a file of random bytes: `ERROR: from element …GstQTDemux:d:
This file is invalid and cannot be played`, `ERROR: pipeline doesn't want to preroll`,
status 0). The outcome of a run is therefore read from its output: a line starting
`ERROR: ` marks a failure, the line `Got EOS from element` a file played to its end.
This also changes the single-file case: a run with an error line now shows its output
instead of returning to the file list. In a sequence a file with an error, or without
the end-of-stream line, is skipped. The sequence ends after three such files in a row
or after a round without one good file, and "repeat one file" ends at its first
failure, so an unplayable file never loops. If the last run of a sequence failed its
output is shown, as for a single file.

**Reports.** One per file as before, but only for the first 40 files of a sequence, so
that a repeat mode left running does not fill the drive.

**Test hook.** The first line of `homebrew/play_variant` on a drive, a digit 0 to 6,
replaces the variant used for files opened from the file browser (the order of the
"Test variants" list; 5 = software decode without picture, the one that runs in the
emulator).

Emulator (`tools/emu/ui_playmodes.sh`, runs `pm1` to `pm4`, new launcher on the
5.9.9.47 package; card: `video/` with three 4-second clips `a`, `b`, `c` and `bad.mp4`
of random bytes, `homebrew/play_variant` = 5; each clip decodes in under a second
there). Order of the runs from the launcher's log, final run `pm4`:

- folder, `a` opened: `a b bad c`, `bad` logged as "did not play (… error)", then the
  file list.
- repeat folder, `b` opened: `b bad c a b bad c a …`, 42 runs in 40 s, ended by a
  touch, file list.
- shuffle folder, `a` opened: `a c b bad | c a b bad | c a bad b | c bad a b | …`, ten
  rounds of four, every file once per round, no file twice in a row, ended by a touch.
- repeat one file on `bad`: one run, output shown. On `a`: 28 runs, ended by a touch.
- 113 reports on the card = 4 + 40 + 40 + 1 + 28: the limit of 40 per sequence holds.

Faults found by the earlier runs and fixed: `pm1`: the exit code does not show a
failure (above), and a first version that counted runs under 1.5 s as failures
rejected the short clips. `pm2`: a touch in the first moments of a run ends
`gst-launch` by the signal itself ("ended by signal 2"), which led to the output page;
a stop that was asked for now always returns to the file list. `pm3`: three taps in a
row were read in the same turn in which the program had already ended (the launcher
gets little CPU time while a file decodes in the emulator) and were dropped, so the
sequence went on; such a tap now ends the sequence.

Build `…+NoPM+Art+HB_5.9.9.48.tar` (the 5.9.9.47 options): differs from 5.9.9.47 only
in `opt/hb_launcher` and `opt/stdplus.ini`; sha256 `7e05d079…`, launcher `2edd031f…`,
the binary of run `pm4`.

Not established: everything on the unit. In particular the length of the gap between
two files with the hardware decoder and the sound device (the emulator has neither),
whether the sound device is free again in time for the next file (a stop by key left
it busy in the third unit run), and whether the hardware pipeline prints the same
end-of-stream line when a file ends (the unit reports of the third run do contain
`Got EOS from element "pipeline0"` for runs that ended by themselves).

## Fourth run of the media test on the unit (build 5.9.9.50, 2026-12-18)

First unit run of the frame-aligned AVI feed (the 5.9.9.46 change), and the run that
settles the video player. Source: 76 reports (outside git) — 72 "Video and sound,
overlay plane", 4 "Tone on each output in turn" — plus 4 app-loader run reports, across
both drives (SD `<SD volume id>`, USB `<USB volume id>`), in the launcher's folder play mode.
The authoritative frame rate here is `gst-launch`'s own `render fps` / `Total rendered`
line, not an interrupt-count estimate.

**Video: confirmed working, full frame rate, 360p through 1080p/12M.** No `vpudec`
decode error (`VPU_DecDecodeBuf failed`, `doesn't want to preroll`, `DecFlushAll failed`)
in any of the 72 runs. Representative full-playthrough runs (ended by themselves,
exit 0):

| File | Stored size | Route | `render fps` | Rendered of samples |
|---|---|---|---|---|
| `diag_mjpeg_360p.mov` (MJPEG) | 640×360 | `qtdemux ! vpudec` (JPEG) | 24.98 | 1000 / 1000 |
| `diag_mpeg4_480p.mp4` (MPEG-4 Part 2, `mp4v`) | 480p | `qtdemux ! vpudec` | 24.98 | 1000 / 1000 |
| `full_short1_480p.mp4` (H.264, 30 fps) | 854×480 | MP4→AVI on the fly | 29.92 | 1016 / 1016 |
| `full_hi_480p.mp4` (H.264) | 744×480 | MP4→AVI on the fly | 23.98 | 4412 / 4412 |
| `hi_720p_4M.mp4` (H.264) | 1116×720 | MP4→AVI on the fly | 23.98 | 1439 / 1439 |
| `hi_1080p_8M.mp4` (H.264) | 1676×1080 | MP4→AVI on the fly | 23.87 | 1432 / 1439 |
| `hi_1080p_12M.mp4` (H.264, 12 Mbit/s) | 1676×1080 | MP4→AVI on the fly | 23.82 | 1429 / 1439 |

(The few missing frames at 1080p are the pipeline-shutdown tail, not drops: `avi: 1439
of 1439 samples written`, then EOS.) Raw H.264 elementary streams (`.h264`) also feed
`vpudec` directly through a caps filter and play.

**This confirms the 5.9.9.45 hypothesis: the feed, not the resolution, was the problem.**
On 5.9.9.45 the `--annexb` byte stream dropped to 2.0 fps (1080p/8M) and 0.7 fps
(1080p/12M), with the decoder interrupting 3.2–5.4 times per picture (started repeatedly
on incomplete pictures, `fdsrc` delivering 4 KB pieces with no frame boundaries). With
the 5.9.9.46 `--avi` feed (`avidemux` hands `vpudec` exactly one frame per AVI chunk) the
same files play at full rate and **interrupt-per-picture is back to ~1.0** (1.009 at
1080p/8M, 1.011 at 1080p/12M). The i.MX6Q VPU decodes 1676×1080 (aligned to 1680×1088
NV12, then cropped) and the IPU downscales to the 800×480 panel in real time; the only
note it raises is `[WARN] VPU iram is less than needed, some parts don't use iram` at
1080p, which does not cost the frame rate.

**On-the-fly conversion beats a pre-made AVI** — the opposite of the intuitive
expectation, and an argument against shipping converted files:

- The launcher's live `hi_1080p_8M.mp4 → --avi` run carries the correct `24000/1001`
  frame rate and working 48 kHz AAC audio (from the original MP4 via the second
  `filesrc ! qtdemux` branch). The externally made `hi_1080p_8M_annexb.avi` instead
  declared a bogus `framerate=600/1` and muxed its audio as MP3, which `ffdec_mp3`
  rejected (`Header missing`, decoding error). So the converter's output is *cleaner*
  than the offline AVI.
- Plain (non-Annex-B-framed) H.264-in-AVI files decoded far below real time:
  `full_hi_480p.avi` 1.16 fps, `full_t2_480p.avi` 1.20 fps, `full_short1_480p.avi`
  4.38 fps — while the identical content as MP4 through the on-the-fly path ran at full
  rate (23.96, 23.96, 29.92 fps). All used the same `avidemux ! vpudec` hardware path, so
  it is not a software-decode fallback. Hypothesis, not pinned: general H.264-in-AVI
  muxing (B-frame reordering / timestamps, or the real frame rate in the header) feeds
  the decoder differently from the launcher's one-I-frame-per-chunk framing; our own
  `_annexb.avi` with the bogus `600/1` rate played at full rate (720p, 23.97 fps). Either
  way the supported path is MP4 through `--avi`, not an externally prepared AVI.

**Audio outputs, mapped (owner's listening test, refines the 5.9.9.45 observations).**
Card 0 = `Eagle2-platform`, card 1 = `alps-a2dp`. See memory `reference_rcd330_audio_outputs`.

| Sink | Behaviour on the unit | Role |
|---|---|---|
| `plughw:0,0` | plays, normal, audible (`Eagle_esai`, direct ESAI) | main music output (confirmed) |
| `plughw:0,2` | plays, normal; the one the stock `media_player` opens (`ESAI_ASRC` = same ESAI via HW ASRC) | main music output (confirmed); homebrew default |
| `plughw:0,3` | no audio out, "clock too fast"; refuses the raw 44.1 kHz tone (`SSI_ASRC`, I/O error) | dead / unusable |
| `plughw:0,4` | no audio out, clock normal | dead / silent |
| `plughw:0,1`, `1,1`, `1,2` | different EQ, **volume knob has no effect**, "clock too fast" on 44.1 kHz content (all AVI + both rickroll clips) but correct on 48 kHz `hi_480p.mp4` | phone ring/call or navigation (owner's reading): fixed-rate 48 kHz aux inputs |

The "clock too fast" pattern is a sample-rate mismatch: the kernel log shows
`target rate is: 48000` and `input_sample_rate: 44100, output_sample_rate: 48000`, so the
aux (phone/nav) links appear hard-wired to 48 kHz with no resampling — 44.1 kHz plays
~8.8 % fast and pitched up there. Volume-independence fits aux routing (ring/nav bypass
the media volume). To target those sinks our player would resample to 48 kHz first.

**DAI identities and `0,0` vs `0,2` (from `/proc/asound/pcm` + `/etc/asound.conf`, SSH
2026-12-19).** card0 playback DAIs: `0,0` = `Eagle_esai` (ESAI, direct), `0,1` =
`Eagle_ssi` (SSI, direct), `0,2` = `ESAI_ASRC` (the **same ESAI** but through the i.MX6
**hardware ASRC**), `0,3` = `SSI_ASRC`, `0,4` = `CARPLAT_I2S`; card1 `1,1` = `mlink_ssi`
(MirrorLink), `1,2` = `carplay_alt_ssi`. So **`0,0` and `0,2` are the same physical
output** (ESAI → amp → speakers, same VIP-managed volume) — the only difference is that
`0,2` hardware-resamples any input rate via the ASRC, while `0,0` is the fixed-rate ESAI
(off-rate audio is software-resampled by `plughw`'s `linear` converter, per
`asound.conf`'s `rate_converter`). Secondary: `0,2`'s HW ASRC resamples better than the
linear path and adds a little latency; `0,2` is also the device the stock `media_player`
grabs, and since both are feeds into the one ESAI they are used one-at-a-time (not mixed) —
so `0,0` is the way to dodge the stock player. It is **not** a different speaker/zone/EQ
path (the aux/nav "mixing" is on other DAIs, not between `0,0` and `0,2`). `asound.conf`
routing: CarPlay/CarLife media → `hw:0,2`; `dmix_48000..8000` → `hw:0,0` but `dmix_44100`
→ `hw:1,1`; ALSA `default` → `hw:1,1`. **Homebrew default: `plughw:0,2`** (DOOM and, from
the build after 5.9.9.52, the video player) — the stock media path with free HW rate
conversion.

**No ALSA mixer controls (SSH 2026-12-19).** Both `controlC0` and `controlC1` open and
report `PVERSION 2.0.6`, but `SNDRV_CTL_IOCTL_ELEM_LIST` returns `count=0` on each — the
cards expose zero control elements, so volume/routing/EQ is done by the VIP/DSP, not ALSA
(hence no `amixer` ships; an ALSA-mixer homebrew app would have nothing to show on this unit,
which is why none is included).

**Two exit-255 video runs were not a fault.** `hi_480p_2M.mp4` on `plughw:0,2` and `0,0`
failed at `snd_pcm_open` with `-EBUSY (-16)` ("Device is being used by another
application") — the stock player held the PCM for paused SD/USB music, so GStreamer
never left PAUSED and no frame was decoded (VPU interrupt counters unchanged
before/after). Expected contention, not a code bug. A future player should detect
`-EBUSY` and fall back / warn rather than exit with a raw GStreamer dump.

**App loader confirmed on hardware.** The four app-run reports: `hb_inputtest` ran four
times (76 s, 23 s, 22 s and once more) and the drive copy of the launcher ran once via
`--app` (60 s), all exit 0, all from USB, each returning the session cleanly. The
reflash-free dev loop (swap the app binary on the drive, not the firmware) works on the
unit. Details in `docs/running-homebrew-apps.md`.

### Input test (hb_inputtest) on the unit (build 5.9.9.50, 2026-12-18/19)

`hb_inputtest` ran on the unit and wrote a persistent log `inputtest-log.txt` to the
drive. Analysed 2026-12-18/19; confirmed facts:

1. **Keypad on `/dev/event0`, six keys, codes 1..6.** The six faceplate/knob buttons
   and their codes are in the table under "Key codes and the chord" above (both the
   `EV_KEY` code and the raw `MSC_SCAN` value; they are swizzled). Each press is the
   evdev triple `EV_MSC`/`MSC_SCAN` → `EV_KEY` (value 1/0) → `EV_SYN`. The mapping was
   read off the app's guided MAP screen, which named each button as it was pressed.
2. **The knob rotations are not on `/dev/event0`.** On the MAP screen the operator
   armed the targets "TUNE Left", "TUNE Right", "VOL Left", "VOL Press", "VOL Right" and
   **none produced any event**. Only the tune-knob *press* registered (code 6). So the
   knob *rotation* — both the TUNE turn and the VOLUME turn — is on the separate
   `/dev/tuner_knob` char device (major 265), not the matrix keypad. The **VOLUME knob
   PRESS is the unit's sleep/wake (power) button**: it is almost certainly on a separate
   power-management input path (gpio-keys / a power button), *not* `/dev/tuner_knob` and
   *not* the matrix keypad — a distinct input to investigate on its own. (Hypothesis,
   not established by this log, which only shows that VOL-press produced no `/dev/event0`
   event.)
3. **`/dev/tuner_knob` could not be opened (fd -1) — now explained by static RE of
   hmi; see "Tuning knob (`/dev/tuner_knob`) decoded from hmi" below.** Every session
   logged `grab: touch=1 keypad=1(fd 6) dial=0(fd -1)` and ended with `0 dial events`:
   the app never opened the device. hmi itself owns `/dev/tuner_knob` and holds it open
   for the life of the process, and the device is single-open, so a second `open()` from
   `hb_inputtest` returns EBUSY (fd -1). The record format is no longer unknown: it is a
   4-byte int per detent, decoded from hmi's `readKnobDriver()` (below).
4. **Touch works and is calibrated.** Taps were logged as `touch tap screen=X,Y
   raw=X,Y` with `pointercal used`; the touch grab (`EVIOCGRAB`) succeeded (`touch=1`).
   The framebuffer reported `800x480 32 bpp r8@16 g8@8 b8@0 a8@24`. The raw touch axes
   are rotated/scaled relative to the screen (raw X roughly 120..445 maps toward screen
   Y; raw Y roughly 50..740), and the firmware's `pointercal` already corrects this, so
   apps receive usable calibrated screen coordinates.

### Tuning knob (`/dev/tuner_knob`) decoded from hmi (static RE, 2026-12-19)

The record format and the `fd -1` failure above are both explained by static RE of the
stock `/opt/hmi` binary (ARM, stripped) with Ghidra. Confirmed facts unless marked a
hypothesis:

1. **There is no separate tuner daemon.** `/opt/hmi` is the only binary in the rootfs
   that references the string `/dev/tuner_knob`; hmi itself reads the dial.
2. **hmi opens the device once, read-only and blocking, and holds it for life.** It
   calls `open("/dev/tuner_knob", 0)` (flags = 0, i.e. `O_RDONLY` and *blocking* — not
   `O_NONBLOCK`), stores the fd in an object member, and on success schedules
   `QTimer::singleShot(200 ms, this, SLOT(readKnobDriver()))`. The fd stays open for the
   whole life of the hmi process. From the binary's embedded log strings, the source is
   `control_logic/input/vknobdriver.cpp`, function `readKnobDriver()` (around source line
   224).
3. **`readKnobDriver()` is a blocking `select()` + `read(fd, buf, 4)` poll.** It
   `select()`s on the fd with no timeout to wait for readable, then reads exactly 4 bytes
   per event. A read that does not return 4 logs `==== HMI ==== INFO: Error in reading
   knob value, returnValue = %d`. On a 4-byte read it compares the 4-byte integer value:
   `0x32` (50) is one rotation direction, `0x33` (51) the other. Internally these
   dispatch as input codes 7 and 8 (the knob turns extend the matrix keypad's codes
   1..6). It then re-arms to poll again.
4. **Record format (supersedes the earlier "format unknown"/"not known" statements):**
   `/dev/tuner_knob` is a custom **character device, major 265 — not an evdev input
   device**. Each read returns a single 4-byte int per detent; value `0x32` = one turn
   direction, `0x33` = the other.
5. **Why `hb_inputtest` got fd -1 (strong hypothesis).** hmi holds the device open for
   life and the driver is single-open, so a second `open()` returns EBUSY. This was not
   confirmed by reading the driver source, but it is the consistent explanation: hmi is
   the sole opener and never releases the fd.
6. **Architectural constraint for homebrew.** The launcher and its apps run while hmi is
   still alive (overlay-plane approach; hmi does not exit). Because hmi owns
   `/dev/tuner_knob` exclusively, a grabbing homebrew app **cannot read the tuning-knob
   rotation**. It can grab `/dev/event0` (keypad, including the knob PRESS = code 6) and
   `/dev/event1` (touch) away from hmi, but not the knob turn. So the usable homebrew
   input budget is **touch + 5 buttons + knob-press**; no rotary/analog, and (separately)
   no volume knob. Untested options if the knob turn is ever needed (noted as options,
   not recommendations): observe hmi's reactions indirectly without grabbing; stop hmi;
   or test whether the driver permits a second opener.
7. **Volume-knob rotation path not found.** `readKnobDriver()` handles only `0x32`/`0x33`
   for the tuning knob, so the VOLUME *turn* is read elsewhere; where is not established.
   (The volume-knob *press* = sleep/wake power button is on a separate path, below.)

## Not verified / open

- Everything on the unit: key values and codes, whether `/dev/fb0` writes are visible
  (hmi renders with GLES2 through Vivante fb EGL; `launch.sh` sets `FB_MULTI_BUFFER=2`,
  so hmi may flip between two buffers there), the live pixel format, hmi's alpha value,
  real touch behaviour, free memory. The test card and the reports are the tools to
  answer these on the unit.
- `/dev/fb1`: used since 5.9.9.37, see "Overlay plane" above. Confirmed on the unit
  ("Third run on the unit").
- The tap's effect on hmi over a long session is not measured.
- A phone connecting, or the reverse camera, while a session is open is not handled.
- Running programs from the card: started in 5.9.9.50 (the "Apps" menu entry and
  `--app` mode, `docs/running-homebrew-apps.md`), confirmed on the unit in the fourth
  run. Unattended SD autorun is still not done and must be opt-in when it comes (root for
  anyone with a card).
- USB drives: the emulator has no USB drive. On the unit the environment dump to USB
  (5.9.9.36) and the file browser on USB ("Third run on the unit") work; pictures in the
  image viewer's own `homebrew/images` folder on USB are not separately reported.
- The tuning dial has its own device on the unit (`/dev/tuner_knob`, major 265), so its
  turns do not arrive as key codes through the keypad. **Record format RESOLVED**
  (2026-12-19, static RE of hmi — see "Tuning knob (`/dev/tuner_knob`) decoded from hmi"
  above): it is a 4-byte int per detent, `0x32`/`0x33` for the two turn directions, read
  by hmi's `readKnobDriver()`. The `fd -1`/`0 dial events` that `hb_inputtest` logged is
  because hmi holds the single-open device open for life. **Confirmed on the unit
  (2026-12-19, root shell over SSH):** a second `open("/dev/tuner_knob")` returns
  `EBUSY` ("Device or resource busy"), and a `/proc/*/fd` scan shows **pid 832 (`hmi`)**
  holds it. So the driver does NOT permit a second opener — a grabbing homebrew app cannot
  read the knob *rotation* while hmi runs (budget = touch + 5 buttons + knob-press). Also
  confirmed there: `/proc/bus/input/devices` lists only `matrix-keypad` (event0) and the
  `atmel_mxt_ts` touchscreen (event1) — no `gpio-keys`/power device. **Still open:** where
  the VOLUME knob *rotation* is read (not in `readKnobDriver()`, which only handles the
  tuning knob's `0x32`/`0x33`).
- The **VOLUME knob PRESS is the unit's sleep/wake (power) button**, a separate input to
  investigate: it produced no `/dev/event0` event in `hb_inputtest`, so it is not on the
  matrix keypad, and it is not the tune-knob press (code 6). Hypothesis, not confirmed:
  it is on a power-management input path (gpio-keys / power button), not
  `/dev/tuner_knob`.
- Video player: no longer open — confirmed working on the unit in the fourth run
  (5.9.9.50), H.264/MPEG-4/MJPEG, 360p through 1080p/12M at full frame rate. The
  firmware ships `libmfw_vpu.so`, `libmfw_gst_v4lsink.so`, `gst-launch`; the launcher
  repackages H.264-from-MP4 to Annex-B/AVI (`hb_mp4.h`) before `vpudec`.
- Other ideas discussed, not started: a libretro frontend, USB gamepad (kernel has
  `usbhid`, no `xpad`, no `joydev`; no Bluetooth stack in the kernel). Album art:
  `re-notes/album-art-feasibility.md`.

## Environment dump from the unit (build 5.9.9.36) and build 5.9.9.38

Source: `rcd330_env/env_004.txt` and `homebrew/reports/` from the owner's USB drive
(kept outside git in `test-media/unit-reports/2026-12-16_5.9.9.36/`). Not yet worked
through completely; findings so far:

- **What fills `/tmp`: the media shim's debug logs.** `/tmp/gst_logs/` held 4.8 MB of
  `gst_NNNN.log` after seven tracks. `/opt/lib/media_fixes.debug` (empty, dated with the
  build timestamp) is still on the unit from an early debug build: a firmware update
  overlays files and does not remove ones missing from the package, so every later
  release build kept logging. Fixed in 5.9.9.38: `libmedia_fixes.so` only logs when the
  marker's first line equals the installed `AP_VER` (`/opt/stdplus.ini`), and debug
  builds now ship the marker with that content (`tools/media_fixes_shim.c`,
  `debug_enabled()`). Emulator run `art38`: with an empty marker present, no
  `/tmp/gst_logs` appears and album art still works.
- `--probe` on the unit: fb0 as in the emulator (800x480, virtual 800x960, 32 bpp,
  r 8@16 g 8@8 b 8@0 a 8@24); during a session one buffer holds the launcher's pixels
  (alpha 254) and the other hmi's (alpha 255). fb1 `DISP3 FG` 240x320, 16 bpp, all
  black. Touchscreen: `ABS_MT_SLOT` 0..15, events in protocol A style (`ABS_MT_TOUCH_MAJOR`,
  position, `SYN_MT_REPORT`), raw y values above 479 (calibration needed, as applied).
- Launcher log: up to 72 framebuffer pans in one session (hmi page-flips), key presses
  of 0 to 2 ms ignored by the bounce filter, sessions closed by function keys.

5.9.9.38 also adds **Files** to the launcher's menu (second entry): top level lists the
drives (USB first, then SD) and "System files" (`/`); folders first, then files with
their size; a picture opens in the viewer over that folder's pictures, any other regular
file opens as text (first 256 KB, UTF-8 kept, opened non-blocking); back goes up one
folder. Nothing is written. Emulator run `hb38` (full `tools/emu/ui_menu.sh`, screenshots
in `test-media/screenshots/hb38/`): top level (SD card, System files), SD root, 
`homebrew/images/` with sizes, a picture opened from there (viewer on that folder's nine
pictures, starting at the second), back to the folder, `note.txt` as text, back up to
the menu; all other rows of the 5.9.9.30 table still pass; no segfault. USB in the
browser is untested (no USB drive in the emulator). The overlay plane of 5.9.9.37 is
included and still untested on the unit. (Superseded: see "Third run on the unit" below.)

## Third run on the unit (build 5.9.9.38, reported 2026-12-16)

Reported by the owner. The build was first recorded here as "5.9.9.39 or 5.9.9.40"; a
full dump of the unit taken the same day shows 5.9.9.38 installed (version file and every
file hash). `hb_launcher` is byte-identical in 5.9.9.38, 39 and 40, so the results below
hold for all three:

- **Overlay plane: confirmed.** "overlay works great". The launcher stays on screen and
  the flicker and the overdraw by hmi seen on 5.9.9.36 are gone. This confirms on
  hardware that `/dev/fb1` ("DISP3 FG") is usable as an opaque top plane with
  `MXCFB_SET_GBL_ALPHA {1,255}`, and that the release sequence gives the screen back to
  hmi.
- **File browser: confirmed, on SD and on USB.** USB could not be tested in the emulator.

Not reported in this run: details of the release path (the reissued `MXCFB_SET_LOC_ALPHA`
on fb0) beyond the screen returning to hmi, and the launcher log. Builds 5.9.9.41 and
5.9.9.42 (release v0.1.0, stripped `libhb_tap.so` and `libmedia_fixes.so`) have not been
on the unit yet.

More from the same dump:

- One CPU (`online: 0`, `possible: 0`), 792 MHz (`cpufreq` driver `imx`, governor
  `userspace`, 396 / 792 MHz), so an i.MX6 Solo-class part.
- fb0 `fsl_disp_property: 2-layer-fb-bg`, `fsl_disp_dev_property: lcd`; fb1
  `2-layer-fb-fg`, `overlay`, modes `240x320p-60`, not active. That is the arrangement
  the overlay code of 5.9.9.37 assumes.
- Tools: the unit has `awk`, `du`, `free`, `uptime`, `hwclock`, `netstat`, `cp` (all
  missing or broken in the emulator); only `fw_printenv` and `ipcs` are absent. **It has
  no `pidof`**, so the dump's sections for `hmi`, `media` and `pwr_agent` (status,
  environment, open files, maps) were silently missing. 5.9.9.39 looks the process up in
  `/proc/*/comm` instead and adds `media_player` (emulator run `hb39`: sections present).
- `/dev/tuner_knob`: character device, major 265, with a GPIO interrupt of the same name
  (12 interrupts at dump time). ~~What it delivers when read is not known.~~
  **Superseded (2026-12-19):** what it delivers is now decoded — a 4-byte int per detent,
  `0x32`/`0x33` for the two turn directions. See "Tuning knob (`/dev/tuner_knob`) decoded
  from hmi" above.
- Disk use: `/opt` 134 MB, `/usr` 104 MB, `/lib` 5.8 MB; root file system 80 % full.

## Build 5.9.9.50: the app loader, `--app` mode, and the input-test app

A new menu entry **Apps** (second page) runs a program from a drive without a reflash, and
an `--app` mode lets a drive copy of the launcher run itself the same way. Full design in
`running-homebrew-apps.md`; the launcher side:

- **`apps_scan()`** lists `homebrew/apps/<name>/` directories (each with an `app`
  executable) across every mounted drive, USB before SD. The row label is `app.ini`'s
  `name=` (or the directory name) plus a drive tag, e.g. `Input test  (USB)`, so the same
  app on two drives is distinguishable.
- **`launch_app()`** checks `app` is an ARM ELF (`e_machine` 40), copies it to
  `media_tmp()/hbapp` (tmpfs: `/dev/shm` on the unit, `/tmp` in the emulator), makes it
  executable, releases the touchscreen grab and pauses the fb1 overlay, then runs it as
  its own process group with the working directory set to the app's folder on the drive
  (so its data is found by relative path while only the binary is copied). The
  **PHONE+SETUP home chord** (key codes 3+5, the same chord that opens the menu) stops it
  (SIGINT to the group), and only that chord does; on exit the session takes the screen
  back (`overlay_resume`, re-grab) and shows the outcome, saved as
  `homebrew/reports/app_run_NNN.txt`. The "Starting <app>…" screen's hint reads "Hold
  PHONE+SETUP together to return here (the home chord)." (**Superseded behavior:** before
  the home-chord convention the app-run loop returned on any single close key — codes 1,
  2, 3, 4, 5, 10, as the menu session still does — *or* the chord; it now returns only on
  the deliberate PHONE+SETUP chord, which frees the individual hardware keys for the app's
  own use. The media-test playback stop path is unchanged — a touch or any key still stops
  a running pipeline.)
- **Returning from an app: two cases, by whether the app grabs input.** The launcher keeps
  reading `/dev/event0` while an app runs and sends the process group SIGINT when it sees
  the chord; this works for an app that does **not** `EVIOCGRAB` the keypad. An app that
  **does** grab `/dev/event0` (e.g. DOOM) blocks the launcher's read, so the launcher
  cannot see the chord: such an app must detect PHONE+SETUP (codes 3+5) held together
  itself and exit cleanly, ungrabbing on the way out. This is the documented homebrew-app
  convention; see `running-homebrew-apps.md` and `tools/homebrew/app-template/README.md`.
- **`--app`** (hb_launcher): run the session straight away, no chord wait, with keys read
  from `/dev/event0` directly (there is no `hb_tap` socket feeder when run as a child).
  Keys and the socket use the same 16-byte `input_event` record, so one `keys_read()`
  reads either (`g_key_src`). A drive app `launcher-dev` with `app.ini` `args=--app` is
  therefore a full launcher that another launcher runs as a child — launcher changes can
  be tried from the drive, and only this one build needs flashing to gain the loader.

**`hb_inputtest`** (`tools/homebrew/hb_inputtest.c`) is the first app and a diagnostic: a
static armel program on `hb_ui.h`. It **grabs every input device** (`EVIOCGRAB` on the
touchscreen and `/dev/event0`, and attempts it on `/dev/tuner_knob`) so hmi does not also
act on the events and input can be tested in isolation; the kernel releases the grabs when
the process exits, so hmi always regains control. It shows the framebuffer format, the
grab status of each device, the keypad (boxes for event codes 1–6 that light while held,
plus a line with the last code and all codes currently down — the mapping to the
RADIO/MEDIA/PHONE/APP/SETUP buttons is what it reveals, and some units use higher codes),
the tuning dial (`/dev/tuner_knob` — its record format is now decoded from hmi, a 4-byte
int per detent with `0x32`/`0x33` for the two directions, and this app showed hmi holds
the device open so a second opener gets `fd -1`; see "Tuning knob (`/dev/tuner_knob`)
decoded from hmi" above), and the touchscreen (a crosshair and trail with the raw and
calibrated coordinates). Because the keypad is grabbed, the loader's hardware-key stop is
inactive for this app, so it exits on its **back button** or a **1.5 s hold** of any
keypad button (single presses register for discovery). It lives on a drive at
`homebrew/apps/inputtest/`, not in the firmware.

### Emulator results (`tools/emu/ui_apps.sh`, `ui_apps_dev.sh`)

On the staged HB firmware with the 5.9.9.50 launcher and an SD image carrying
`homebrew/apps/inputtest/` and `homebrew/apps/launcherdev/`:

- The Apps page listed both apps with their drive tags (`Input test  (SD)`,
  `Launcher (dev)  (SD)`).
- `Input test` was copied to `/dev/shm/hbapp/app` and run; it opened its own touch and
  keypad fds, drew the diagnostic, received the scenario's touches (coordinates shown with
  the crosshair), and exited 0 on its back button. The loader restored the session and
  saved `app_run_001.txt`.
- `Launcher (dev)` ran via `--app`: its own Homebrew menu appeared as a child, navigated
  to Media test and back, and exited cleanly on its back button, returning to the parent.
- Not exercised in the emulator: the keypad and dial display (the emulator's `/dev/event0`
  is a pipe inside hmi; the unit has the real devices) and `/dev/shm` exec on the unit (it
  worked in this emulator image, but the unit's `/dev/shm` mount flags are still to be
  confirmed).

## Build 5.9.9.51: menu reorder, no idle timeout, baked-in network fixes

Built 2026-12-19 with the same baseline options as 5.9.9.50 (`--tuner --media
--ffmpeg-media --rds-below --font <Korea_font_patch> --album-art --homebrew --net-shell
--full --no-debug-logs --no-pause-mute --sw-ver 5533NA --sw-build`), carrying an updated
`hb_launcher` and the fixed `tools/net/hb_net.sh`.

- **Menu reorder** (`main_items[]` and `handle_tap()` in `hb_launcher.c`). Top to bottom:
  Files, Apps, Network (USB Ethernet, SSH), Media test, System info, Environment dump to
  USB, Display test card — 7 entries (was 8). The standalone **Image viewer** entry was
  removed (pictures are opened from Files, which already drives the viewer; the viewer code
  and the Files→viewer path are unchanged), **Test card** was renamed **Display test card**,
  and **Environment dump to USB** moved to second-last (just above Display test card). See
  the "Menu" section above.
- **No idle timeout.** The session idle-timeout default changed from 60 s to `0` (never;
  the idle check is guarded by `idle_s > 0`), so the menu stays up until Back or a close
  key. The firmware injects `/opt/hb_launcher &` with no arguments, so the new default
  governs on the unit; `--idle S` with a positive value still times out. See "Session:
  screen and touch" above.
- **Baked-in network fixes.** 5.9.9.51 makes the `hb_net.sh` fixes permanent so the
  launcher's built-in Network entry works without the netshell drive app: the Apple-VID iAP
  `force_bind_asix` grab, the `/dev/hbnet` clean-perms `authorized_keys` staging, and the
  dropbear-`-D` / no-`-E` invocation — all already documented in
  `usb-ethernet-remote-shell.md`. The packaged `opt/hb_net.sh`, `opt/hb_launcher` and
  `opt/dropbearmulti` were verified to match the fixed sources / freshly built binary.

Package: 221,470,720 bytes, label `5533NA.51`,
sha256 `b213f43782bd1826d58fce18e31b4aedbecfc16d50d7ca67af784c0718450216`.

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

Codes are platform-dependent. From rcd330-fw's VIP model (`vip_button_code`,
`qemu/hw/misc/rcd330_vip.c`), **not confirmed on hardware**:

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
again, on a function key, or after `--idle` seconds without a touch (default 60, counted
from when the current page finished drawing; **not while a picture is shown** in the
viewer, since looking at a picture is not idling).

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
- **Image viewer.** Files in `homebrew/images/` on every drive, USB first, sorted by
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
- **Test card.** Colour bars (pixel format), a one-pixel border and corner marks
  (visible size), gradients (depth), and the geometry the driver reports.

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
  (`docs/media-decode-debugging.md`). `HB_ENV_ANY=1` also accepts the SD card; that is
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
- **Album art only for the first track**: `/tmp` full, see `docs/album-art.md`.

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
| idle timeout in the menu | closed after 60 s |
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
| Tone, media output, aplay | `aplay -D plughw:0,2` |
| Tone, default output, aplay | `aplay` |
| Tone on each output in turn | `aplay -D plughw:C,D` for 0,0 0,1 0,2 0,3 0,4 1,1 1,2, three seconds each, current one shown |
| Test variants for the last video | the list below |

The tone is a generated WAV (440 Hz, 3 s, 44.1 kHz stereo) in `/dev/shm`.

**Video files.** Tapping an `.mp4`, `.m4v` or `.mov` in the file browser runs the first
variant at once. If the pipeline ends with exit code 0 the file list returns; otherwise
its output is shown and the back button leads to the variants. There are no playback
controls; a touch stops the run.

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
  several outputs, each sounding different. Which outputs, and how, is not yet recorded.
- "Tone on each output in turn" (`aplay -D plughw:C,D`): accepted (exit code 0) on 0,0
  0,1 0,2 0,4 1,1 1,2; refused on 0,3 (`SSI_ASRC`) with `pcm_write: Input/output error`.
  Accepted does not mean routed to the amplifier.
- At the end of the 60 s run `alsasink` logged `SNDRV_PCM_IOCTL_PREPARE failed (-16):
  Device or resource busy` during reset; it did not affect playback.

**Video: fails in the hardware decoder, before any display is involved.**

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
(`docs/m4a-aac-ogg-decode-fix.md`). The launcher therefore converts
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
`opt/stdplus.ini`; sha256 `72b32427…`, launcher `52f70fce…`. **Not yet on the unit**:
whether `vpudec` takes the stream from `fdsrc` as it does from `filesrc`, and whether
picture and sound stay in step, are open.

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
- Running programs or scripts from the card is not started. An SD autorun must be
  opt-in when it comes (root for anyone with a card).
- USB drives: the emulator has no USB drive. On the unit the environment dump to USB
  (5.9.9.36) and the file browser on USB ("Third run on the unit") work; pictures in the
  image viewer's own `homebrew/images` folder on USB are not separately reported.
- The tuning dial has its own device on the unit (`/dev/tuner_knob`), so its turns do
  not arrive as key codes through the keypad; what that device delivers is not looked at.
- Other ideas discussed, not started: video player (the firmware ships
  `libmfw_vpu.so`, `libmfw_gst_v4lsink.so`, `gst-launch`; CarPlay uses `libvpu`
  directly), a libretro frontend, USB gamepad (kernel has `usbhid`, no `xpad`, no
  `joydev`; no Bluetooth stack in the kernel). Album art: `docs/album-art-feasibility.md`.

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
  (12 interrupts at dump time). What it delivers when read is not known.
- Disk use: `/opt` 134 MB, `/usr` 104 MB, `/lib` 5.8 MB; root file system 80 % full.

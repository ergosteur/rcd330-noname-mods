# Reproducibility: verification history and build-by-build log

Evidence that the build in [`../docs/reproducing.md`](../docs/reproducing.md) is actually
reproducible — cross-host checks of the wizard and release zip, the per-release record of
what changed, and the emulator/unit verification behind each firmware build. This file is
a historical record, not instructions; it is appended to as new checks are run, with
superseded findings marked rather than deleted.

## Wizard cross-host verification

Checked in a fresh export of the public tree on the workstation: with every patch chosen
it fetched the stb headers, built the three libraries and the launcher over SSH, and the
package it wrote had the same 3505 files as build 5.9.9.39, byte-identical except
`opt/stdplus.ini` (the version stamp).

Checked the same day on a clean Kubuntu 26.04 VM (libvirt `kubuntu`, snapshot
`clean-k2604-kde`; it had `curl`, `tar`, `xz`, `sha256sum` but no `patchelf`, `ar` or
`zig`). The wizard named the two missing packages (`sudo apt install binutils patchelf`),
and after installing them one run downloaded the Debian libraries, zig 0.17.1 and the stb
headers, built everything locally and wrote the package. Two things came out of it:

- `tools/fetch_gst_dropins.sh` had never worked from an empty directory: it looked for
  `libgstisomp4.so` under `usr/lib/gstreamer-0.10/`, but that package keeps it in
  `usr/lib/arm-linux-gnueabi/gstreamer-0.10/`. It now finds each library by name (the
  SHA-256 check is what pins the content). Earlier runs only ever hit the "already
  present" path.
- The VM's package matched 5.9.9.39 except the version stamp and two libraries,
  `libmedia_fixes.so` and `libhb_tap.so`. Their loaded sections were identical; the
  difference was debug information that zig's bundled runtime carries regardless of
  `-g0`, which embeds the path of the zig installation (so a build made on an x86-64
  host differed from one made on the ARM build host, and the path of whoever built it
  ended up in the firmware). Both are now linked with `-Wl,-s` like `libalbumart.so`
  and `hb_launcher` already were. After that the x86-64 VM and the ARM build host
  produce the same bytes (`libmedia_fixes.so` 11124 bytes, sha256 `9d3d8f0b…`;
  `libhb_tap.so` 4028 bytes, sha256 `e1344042…`), and against the unstripped car-tested
  files every loaded section and the LOAD/DYNAMIC program headers are unchanged. The
  stripped files have not been on the unit yet; builds up to 5.9.9.40 carry the
  unstripped ones (about 770 KB each).

## Release zip and the package mirror

Two things are published as releases of the public repo `ergosteur/rcd330-noname-mods`:

- **`third-party-debian-1`** (marked pre-release, outside the version numbers): the
  three Debian wheezy armel `.deb` files the media patch takes its libraries from, and
  their source packages (`.dsc`, `.orig.tar.*`, Debian diff), nine source files in all,
  checked against the SHA-256 lists in their own signed `.dsc` files. Two of the
  libraries are LGPL 2 or later (`gst-plugins-good0.10`, `gst-plugins-base0.10`) and one
  is BSD 3-clause (`libogg`); mirroring the source next to the binaries is what the LGPL
  asks of whoever redistributes them. `tools/fetch_gst_dropins.sh` tries
  `archive.debian.org`, then `snapshot.debian.org/file/<sha1>`, then this mirror, and
  checks the `.deb` and the extracted library against pinned SHA-256 values whichever
  one answered (`FETCH_ONLY=archive|snapshot|mirror` limits it to one, for testing).
- **`vX.Y.Z`** normal releases with `rcd330-noname-mods-vX.Y.Z.zip`, made by
  `python3 tools/make_release_zip.py vX.Y.Z <out dir>` in a tree where everything is
  fetched and built. It holds `README.md`, `LICENSE`, `QUICKSTART.txt`, `tools/`
  without `tools/emu`, and `extracted/` with the three Debian libraries, the four built
  files and `prebuilt.json`. That file records the SHA-256 of each built file and of the
  sources it was built from; `tools/wizard.py` treats a built file as current when those
  hashes match, because file dates do not survive every unzip tool. With the zip a build
  needs only Python 3 and `patchelf`. The zip is repeatable (sorted entries, one fixed
  date): two runs gave the same SHA-256.

Checked on the clean Kubuntu VM: zip unpacked with Python's `zipfile` (which does not
restore dates), only `patchelf` installed (no `ar`, no `zig`), every patch chosen. The
wizard did no download and no build, and the package differed from 5.9.9.39 only in the
version stamp, the two stripped libraries and `opt/licenses/NOTICE.txt` (which now names
the mirror).

## Release v0.1.0 builds, macOS, and the patchelf version

Two firmware packages were built by the patcher from the published
`rcd330-noname-mods-v0.1.0.zip` (downloaded back from the release, SHA-256
`58df2e9e…`), with `patchelf` 0.18.0:

| Build | Options | SHA-256 |
|---|---|---|
| 5.9.9.41, label `5533NA` | all patches | `2e4541bdc586868b…` |
| 5.9.9.42, label `5533` | all patches except `--tuner` | `a7ee73b02cafdbb3…` |

Copies with the zip and `SHA256SUMS` are in `builds/v0.1.0/` (outside git). These are the
first builds with the stripped `libmedia_fixes.so` and `libhb_tap.so`. Emulator
(`EMU_VIP=real`), each build: `ui_menu.sh` (45 of 46 screenshots equal to the 5.9.9.38
reference; the one that differs is the logs page, which shows timestamps), `ui_albumart.sh`
(15 of 15 equal to the 5.9.9.34 reference, 5 tiles written), and the FM and AM tuning
laps (`vip-tuner-bandplan.md`, section 8). No crash in any run. Screenshots and logs:
`test-media/screenshots/v0.1.0/`. Not on the unit at the time.

**macOS.** The same zip on macOS 27.2.1 (Apple silicon, Homebrew Python 3.15.2): the
wizard reported only `patchelf` missing (`brew install patchelf`), then built both
variants with no download and no compile step. Over SSH `/opt/homebrew/bin` has to be put
on `PATH` by hand; a Terminal window has it.

**patchelf version.** Homebrew installs `patchelf` 0.19.3; the build host and the Kubuntu
VM have 0.18.0. The packages built with 0.19.3 differ from the 0.18.0 ones in exactly two
files, `opt/hmi` and `usr/bin/media_player` (each 8192 bytes smaller). The `DT_NEEDED`
entries, the number of `LOAD` segments and the `.text`, `.rodata`, `.data`,
`.init_array`, `.ARM.exidx`, `.plt` and `.got` contents are the same; the two versions
place the rewritten dynamic section and string table differently. The 0.19.3 build of
5.9.9.41 was booted in the emulator: album art 15 of 15 screenshots equal, launcher 43 of
46 equal with no crash and all five sessions opened and closed as in the 0.18.0 run. The
three that differ are the logs page and two viewer shots taken while the picture was
still loading (a timing difference of that run; the launcher binary is identical in both
builds). The 0.19.3 layout had not been on the unit at the time. `rcd330_patcher.py`
prints the `patchelf` version it used and a note when it is not 0.18.0
(`PATCHELF_TESTED`).

**Release zip on further hosts (v0.1.1 downloaded from GitHub, all patches, AP 5.9.9.41).**
Each on a clean system with only `patchelf` added:

| Host | `patchelf` | Package SHA-256 |
|---|---|---|
| Debian 13 x86-64 (VM `debian-kde`, snapshot `clean-d13-kde`) | 0.18.0 | `2e4541bd…` (equal to the reference build) |
| Debian 13 ARM64 (build host) | 0.18.0 | `2e4541bd…` |
| Fedora 45 x86-64 (VM `fedora`, snapshot `clean-f45-kde`) | 0.19.3 | `2f3680ab…` |
| macOS 27 Apple silicon (v0.1.0 zip) | 0.19.3 | `2f3680ab…` |

So the package is a function of the `patchelf` version only: both 0.18.0 hosts match the
reference, and the two 0.19.3 hosts match each other across Linux and macOS.

**v0.1.1** carries the changes made after v0.1.0 was cut: the `patchelf` version note in
the patcher, the corrected `QUICKSTART.txt`, the README changes. The built add-ons are
unchanged (`extracted/prebuilt.json` is identical in both zips), and 5.9.9.41 rebuilt
from the v0.1.1 zip has the same SHA-256 as the one built from v0.1.0, so the two
firmware builds above stand for both releases. Zip SHA-256 `6e1e2a5a…`. The release notes
of both versions are written in the impersonal style of the README.

**v0.1.2**: wizard text after the car result (overlay and file browser confirmed),
reference-hash report in the wizard, README and documentation changes. Add-ons unchanged
(`prebuilt.json` identical to v0.1.1); 5.9.9.41 rebuilt from this zip with `patchelf`
0.18.0 again has SHA-256 `2e4541bd…`. Zip SHA-256 `5365c4b1…`.

**Native Windows** (Windows 11 IoT Enterprise LTSC 2024, build 26100, in a VM; Python
3.13.9 embeddable package from python.org, release zip v0.1.2, no other tools):
`python tools\rcd330_patcher.py <stock.tar> --tuner --media --rds-below --font
<font.tar> --full --no-debug-logs --sw-ver 5533NA --ap-ver 5.9.9.90` gives a package with
sha256 `eee40d92…c39706`, identical to the same command on Linux. The options that need
`patchelf` (`--ffmpeg-media`, `--album-art`, `--homebrew`) stop with a message there,
since patchelf has no Windows build. The wizard and the fetch/build scripts are not
usable on native Windows (bash). WSL: not tested.

## Build-by-build log, 5.9.9.43 through 5.9.9.53

**5.9.9.43**: 5.9.9.41 plus the launcher's media test (`../docs/homebrew-launcher.md`,
"Media test"); emulator scenario `tools/emu/ui_media.sh` with a card made by
`tools/emu/make_sd.sh <img> <video.mp4>:video/short.mp4`.

**5.9.9.44** adds AVI and raw H.264 routes, a software-decode variant and counters to
that test (first unit run of 5.9.9.43: sound works, the hardware decoder fails on H.264
from MP4). The stripped libraries were confirmed on the unit with 5.9.9.43. Unit run of
5.9.9.44: the hardware decoder plays H.264 from raw files and AVI and MPEG-4/MJPEG from
MP4/MOV.

**5.9.9.45** converts H.264 from MP4 to a byte stream in the launcher
(`tools/homebrew/hb_mp4.h`, a new source file of the launcher, built by
`tools/homebrew/build.sh`; emulator scenario `tools/emu/ui_media_feed.sh` with the same
SD image). Unit run of 5.9.9.45: the converted stream is accepted, 720p and 1080p drop
frames.

**5.9.9.46** (built with `--sw-build` in addition to the baseline options) sends the
video through the pipe as an AVI stream (`hb_launcher --avi`), adds a sound output row to
the Media test menu (default `plughw:1,1`) and shows label and build in the launcher's
title.

**5.9.9.47** = 5.9.9.46 plus `--no-pause-mute`.

**5.9.9.48** = the 5.9.9.47 options with play modes in the launcher (one file, repeat one
file, folder, repeat folder, shuffle folder; emulator scenario `tools/emu/ui_playmodes.sh`,
whose header gives the SD image to make with `tools/emu/make_sd.sh`).

**5.9.9.49** = the 5.9.9.48 options plus `--net-shell` (SSH server and USB Ethernet
script, [`usb-ethernet-remote-shell.md`](usb-ethernet-remote-shell.md)): run
`tools/net/fetch_dropbear.sh` (dropbear 2026.95 source, pinned SHA-256, to
`extracted/net/`) and `tools/net/build.sh [--ssh HOST]` (zig, static musl, output
`extracted/net/dropbearmulti`) first; emulator scenario `tools/emu/ui_net.sh`.

**5.9.9.50** = the 5.9.9.49 options plus the launcher's app loader (an "Apps" menu entry
that runs an executable from a drive at `homebrew/apps/<name>/`, see
[`running-homebrew-apps.md`](running-homebrew-apps.md)) and `--app` mode; a first app
`hb_inputtest` (a touch/keypad/dial diagnostic, `tools/homebrew/hb_inputtest.c`, built by
`tools/homebrew/build.sh` and placed on a drive, not in the firmware). Emulator scenarios
`tools/emu/ui_apps.sh` (loader + inputtest) and `tools/emu/ui_apps_dev.sh` (a drive copy
of the launcher run via `--app`); both use an SD image built with `tools/emu/make_sd.sh`
carrying `homebrew/apps/inputtest/` and `homebrew/apps/launcherdev/` (see each scenario's
header). Unit run of 5.9.9.50 (2026-12-18, the first unit run of the `--avi` feed): video
plays at full frame rate 360p through 1080p/12M (H.264 via on-the-fly MP4→AVI, MPEG-4 and
MJPEG straight from `qtdemux`) — the 5.9.9.45 720p/1080p frame drops were the `--annexb`
feed, now fixed; the app loader and `--app` ran on the unit (apps copied to `/dev/shm`
and exec'd, clean exit); audio outputs mapped (`0,0`/`0,2` main music, `0,3`/`0,4` dead,
`0,1`/`1,1`/`1,2` fixed-rate aux). See `homebrew-launcher.md` "Fourth run of the
media test on the unit".

**5.9.9.51** = the 5.9.9.50 options with the launcher menu reordered (Files, Apps,
Network, Media test, System info, Environment dump to USB, Display test card; the
standalone Image viewer entry removed, since pictures are opened from Files; "Test card"
renamed "Display test card"; Environment dump moved to second-last) and the idle timeout
removed (default now `0` = never, so the menu stays up until Back or a close key; `--idle
S` with a positive value still times out) — both in `tools/homebrew/hb_launcher.c`; plus
the fixed `tools/net/hb_net.sh` baked in (Apple-VID iAP `force_bind_asix` grab,
`authorized_keys` staged in `/dev/hbnet`, dropbear `-D`/no-`-E`), so the launcher's
built-in Network entry works without the netshell drive app — see
[`usb-ethernet-remote-shell.md`](usb-ethernet-remote-shell.md) and
`homebrew-launcher.md` "Build 5.9.9.51". Package 221,470,720 bytes, label
`5533NA.51`, sha256 `b213f43782bd1826d58fce18e31b4aedbecfc16d50d7ca67af784c0718450216`.

**5.9.9.52** = 5.9.9.51 with the `tools/net/hb_net.sh` dropbear std-fd-detach fix (commit
`761b376`: the `dropbear` invocation now uses `</dev/null >>"$S/dropbear.log" 2>&1` in
place of `2>>"$S/dropbear.log"`) so the launcher's built-in Network entry no longer hangs
on "Starting..." — everything else (launcher/menu, idle, options) identical to 5.9.9.51;
see [`usb-ethernet-remote-shell.md`](usb-ethernet-remote-shell.md) ("On the unit", finding
4). Package 221,470,720 bytes, label `5533NA.52`, sha256
`a1489ce60bec6869b82a507420fd0bd84a6afdb27d873ba036a98f5504f43240`.

**5.9.9.53** = 5.9.9.52 with the launcher improvements made after .52 rolled in: the
image viewer decodes JPEG via libjpeg-turbo (scale-on-decode,
[`image-viewer-jpeg.md`](image-viewer-jpeg.md); needs `tools/homebrew/fetch_libjpegturbo.sh`
+ `build_libjpegturbo.sh` built first), the video/media sound default changed
`plughw:1,1` → `plughw:0,2` (ESAI via the i.MX6 hardware ASRC, the stock media path), and
the PHONE+SETUP "home" chord (the launcher returns to its menu only on that chord,
freeing the individual keys for apps). Package 221,685,760 bytes, label `5533NA.53`,
sha256 `8e48227a2856d52a11ab57a9f124e33bf050795519ea7ab20b0af28fab90d83d`. Released
publicly as v0.1.53 (pre-release, pending car confirmation). Next AP version: 5.9.9.54.

## Baseline: car-confirmation status

The four baseline patches (`--media --ffmpeg-media --tuner --font --rds-below`) were
confirmed in the car on 5.9.9.20 and 5.9.9.21. 5.9.9.28 (new label, shorter filename) was
not separately recorded as tested in the car — it carries the same four patches with no
functional change versus .20/.21.

**One-off rest-of-world build** (owner's request): 5.9.9.40,
`std_plus_pss-6.5inch_5533_VW_PQ_ROW_ffmpeg+KRfont+RDSline+Art+HB_5.9.9.40.tar`, the
same as 5.9.9.39 without `--tuner` (VIP image identical to stock, label `5533`). Its
added files are byte-identical to 5.9.9.39's; it was not booted separately. This was a
single request: from here on only the one build with all patches is made as work
progresses, unless a variant is asked for again.

## Unit state dump, 2026-12-16

**Full dump with upstream's dumper package.** The unit ran 5.9.9.38, not 5.9.9.39/40 as
some records above assumed; all files of that build matched by hash. The file system
also held two plugin files left by the earliest media builds, in the system plugin
directory (`/usr/lib/gstreamer-0.10/libgstisomp4.so` and an older `libgstogg.so`), and
the empty `/opt/lib/media_fixes.debug`. A firmware update never deletes files, so a unit
flashed only with current builds would not have them; results obtained on this unit may
depend on them (a pipeline without `GST_PLUGIN_PATH` still finds `qtdemux` here). The dump
is kept outside git; the analysis is in `private/`.

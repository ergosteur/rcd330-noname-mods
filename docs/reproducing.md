# Reproducing the build and the emulator tests from a fresh clone

Everything needed to continue this work on another machine. Nothing proprietary
or copyrighted is in git (firmware, vendor binaries, music), so a clone needs a
few inputs fetched or supplied; each is listed here with how to get it.

## Content of the repository and inputs to be supplied

| Thing | In git? | How to get it |
|---|---|---|
| Patcher, shim source, harness, docs | yes | this repo |
| Stock firmware `.tar` (e.g. `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar`) and the Korea font patch tar | no | supplied by the user; any path. Reference files: `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar`, 223361024 bytes, sha256 `2f1c0b325b488f6ba2679c69138df8113700b343f84483469b68de915ee7a2d6`; `std_plus_pss-6.5inch_Korea_font_patch.tar`, 8612864 bytes, sha256 `9d8c8b2888ab0726dfef971a9a4cdb859524ed43bb8653da0acc9547f3ff8a02` (three fonts: `FZHT_GB18030.ttf`, `VWThesis MQB Light.ttf`, `VWThesis MQB Regular.ttf`). `tools/wizard.py` reports whether a file matches; the patcher checks component bytes, not these hashes |
| `extracted/debian-gst-plugins/*.so` (3 Debian wheezy ARMEL libraries) | no | `tools/fetch_gst_dropins.sh` (pinned URL + SHA-256) |
| `extracted/media-fixes-shim/libmedia_fixes.so` | no (built) | `tools/build_shim.sh` (needs zig) |
| `extracted/zig/` (zig 0.17.1 compiler) | no | `tools/fetch_zig.sh` (pinned URL + SHA-256), or an installed zig |
| Built firmware (`builds/*.tar`) | no | run the patcher (below) |
| Emulator | separate repo | `ergosteur/rcd330-fw` fork, see below |
| Test audio, SD images (`test-media/`) | no | any audio files + `tools/emu/make_sd.sh` |

## 0. The wizard (all of the below in one command)

```sh
python3 tools/wizard.py <stock.tar> [--out-dir DIR] [--ssh HOST] [--yes]
```

`tools/wizard.py` is a question-and-answer wrapper for people who do not want to read
the rest of this page. It adds nothing of its own: it checks the tools (`patchelf`,
`curl`, `ar`, `tar`, `sha256sum`, `zig`), inspects the input (the same byte checks the
patcher makes, done up front so a patched or foreign file is explained instead of
failing half way), asks about each patch, runs the fetch and build scripts below for
whatever the chosen patches still need (a build is redone when its source is newer than
its output; when no `zig` is found it offers `tools/fetch_zig.sh`), then runs `rcd330_patcher.py --full` and prints the command it used. An
option whose tools are missing, or whose target file is not stock, is shown as not
available with the reason. `--ssh HOST` is passed to the three build scripts; `--yes`
takes every default (music formats and album art on, band plan and launcher off).

Checked 2026-12-16 in a fresh export of the public tree on the workstation: with every
patch chosen it fetched the stb headers, built the three libraries and the launcher over
SSH, and the package it wrote had the same 3505 files as build 5.9.9.39, byte-identical
except `opt/stdplus.ini` (the version stamp).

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

### Release zip and the package mirror (2026-12-16)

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

### Release v0.1.0 builds, macOS, and the patchelf version (2026-12-16)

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
laps (`re-notes/vip-tuner-bandplan.md`, section 8). No crash in any run. Screenshots and logs:
`test-media/screenshots/v0.1.0/`. Not yet on the unit.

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
builds). The 0.19.3 layout has not been on the unit. `rcd330_patcher.py` prints the
`patchelf` version it used and a note when it is not 0.18.0 (`PATCHELF_TESTED`).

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

**v0.1.1** (same day) carries the changes made after v0.1.0 was cut: the `patchelf`
version note in the patcher, the corrected `QUICKSTART.txt`, the README changes. The
built add-ons are unchanged (`extracted/prebuilt.json` is identical in both zips), and
5.9.9.41 rebuilt from the v0.1.1 zip has the same SHA-256 as the one built from v0.1.0,
so the two firmware builds above stand for both releases. Zip SHA-256 `6e1e2a5a…`. The
release notes of both versions are written in the impersonal style of the README.

**v0.1.2** (same day): wizard text after the car result (overlay and file browser
confirmed), reference-hash report in the wizard, README and documentation changes. Add-ons
unchanged (`prebuilt.json` identical to v0.1.1); 5.9.9.41 rebuilt from this zip with
`patchelf` 0.18.0 again has SHA-256 `2e4541bd…`. Zip SHA-256 `5365c4b1…`.

**5.9.9.43** (2026-12-16): 5.9.9.41 plus the launcher's media test
(`docs/homebrew-launcher.md`, "Media test"); emulator scenario
`tools/emu/ui_media.sh` with a card made by
`tools/emu/make_sd.sh <img> <video.mp4>:video/short.mp4`. 5.9.9.44 adds AVI and raw H.264 routes, a software-decode variant and counters to that test (first unit run of 5.9.9.43: sound works, the hardware decoder fails on H.264 from MP4). The stripped libraries are confirmed on the unit with 5.9.9.43. Unit run of 5.9.9.44: the hardware decoder plays H.264 from raw files and AVI and MPEG-4/MJPEG from MP4/MOV. 5.9.9.45 converts H.264 from MP4 to a byte stream in the launcher (`tools/homebrew/hb_mp4.h`, a new source file of the launcher, built by `tools/homebrew/build.sh`; emulator scenario `tools/emu/ui_media_feed.sh` with the same SD image). Unit run of 5.9.9.45: the converted stream is accepted, 720p and 1080p drop frames. 5.9.9.46 (built with `--sw-build` in addition to the baseline options) sends the video through the pipe as an AVI stream (`hb_launcher --avi`), adds a sound output row to the Media test menu (default `plughw:1,1`) and shows label and build in the launcher's title. 5.9.9.47 = 5.9.9.46 plus `--no-pause-mute`. 5.9.9.48 = the 5.9.9.47 options with play modes in the launcher (one file, repeat one file, folder, repeat folder, shuffle folder; emulator scenario `tools/emu/ui_playmodes.sh`, whose header gives the SD image to make with `tools/emu/make_sd.sh`). 5.9.9.49 = the 5.9.9.48 options plus `--net-shell` (SSH server and USB Ethernet script, `docs/usb-ethernet-remote-shell.md`): run `tools/net/fetch_dropbear.sh` (dropbear 2026.95 source, pinned SHA-256, to `extracted/net/`) and `tools/net/build.sh [--ssh HOST]` (zig, static musl, output `extracted/net/dropbearmulti`) first; emulator scenario `tools/emu/ui_net.sh`. 5.9.9.50 = the 5.9.9.49 options plus the launcher's app loader (an "Apps" menu entry that runs an executable from a drive at `homebrew/apps/<name>/`, see `docs/running-homebrew-apps.md`) and `--app` mode; a first app `hb_inputtest` (a touch/keypad/dial diagnostic, `tools/homebrew/hb_inputtest.c`, built by `tools/homebrew/build.sh` and placed on a drive, not in the firmware). Emulator scenarios `tools/emu/ui_apps.sh` (loader + inputtest) and `tools/emu/ui_apps_dev.sh` (a drive copy of the launcher run via `--app`); both use an SD image built with `tools/emu/make_sd.sh` carrying `homebrew/apps/inputtest/` and `homebrew/apps/launcherdev/` (see each scenario's header). Unit run of 5.9.9.50 (2026-12-18, the first unit run of the `--avi` feed): video plays at full frame rate 360p through 1080p/12M (H.264 via on-the-fly MP4→AVI, MPEG-4 and MJPEG straight from `qtdemux`) — the 5.9.9.45 720p/1080p frame drops were the `--annexb` feed, now fixed; the app loader and `--app` ran on the unit (apps copied to `/dev/shm` and exec'd, clean exit); audio outputs mapped (`0,0`/`0,2` main music, `0,3`/`0,4` dead, `0,1`/`1,1`/`1,2` fixed-rate aux). See `docs/homebrew-launcher.md` "Fourth run of the media test on the unit". 5.9.9.51 = the 5.9.9.50 options with the launcher menu reordered (Files, Apps, Network, Media test, System info, Environment dump to USB, Display test card; the standalone Image viewer entry removed, since pictures are opened from Files; "Test card" renamed "Display test card"; Environment dump moved to second-last) and the idle timeout removed (default now `0` = never, so the menu stays up until Back or a close key; `--idle S` with a positive value still times out) — both in `tools/homebrew/hb_launcher.c`; plus the fixed `tools/net/hb_net.sh` baked in (Apple-VID iAP `force_bind_asix` grab, `authorized_keys` staged in `/dev/hbnet`, dropbear `-D`/no-`-E`), so the launcher's built-in Network entry works without the netshell drive app — see `docs/usb-ethernet-remote-shell.md` and `docs/homebrew-launcher.md` "Build 5.9.9.51". Package 221,470,720 bytes, label `5533NA.51`, sha256 `b213f43782bd1826d58fce18e31b4aedbecfc16d50d7ca67af784c0718450216`. 5.9.9.52 = 5.9.9.51 with the `tools/net/hb_net.sh` dropbear std-fd-detach fix (commit `761b376`: the `dropbear` invocation now uses `</dev/null >>"$S/dropbear.log" 2>&1` in place of `2>>"$S/dropbear.log"`) so the launcher's built-in Network entry no longer hangs on "Starting..." — everything else (launcher/menu, idle, options) identical to 5.9.9.51; see `docs/usb-ethernet-remote-shell.md` ("On the unit", finding 4). Package 221,470,720 bytes, label `5533NA.52`, sha256 `a1489ce60bec6869b82a507420fd0bd84a6afdb27d873ba036a98f5504f43240`. 5.9.9.53 = 5.9.9.52 with the launcher improvements made after .52 rolled in: the image viewer decodes JPEG via libjpeg-turbo (scale-on-decode, `re-notes/image-viewer-jpeg.md`; needs `tools/homebrew/fetch_libjpegturbo.sh` + `build_libjpegturbo.sh` built first), the video/media sound default changed `plughw:1,1` -> `plughw:0,2` (ESAI via the i.MX6 hardware ASRC, the stock media path), and the PHONE+SETUP "home" chord (the launcher returns to its menu only on that chord, freeing the individual keys for apps). Package 221,685,760 bytes, label `5533NA.53`, sha256 `8e48227a2856d52a11ab57a9f124e33bf050795519ea7ab20b0af28fab90d83d`. Intended as the v0.2.0 release candidate, pending car confirmation. Next AP version: 5.9.9.54.

**Unit state on 2026-12-16 (full dump with upstream's dumper package).** The unit runs
5.9.9.38, not 5.9.9.39/40 as assumed above; all files of that build match by hash. The
file system also holds two plugin files left by the earliest media builds, in the system
plugin directory (`/usr/lib/gstreamer-0.10/libgstisomp4.so` and an older
`libgstogg.so`), and the empty `/opt/lib/media_fixes.debug`. A firmware update never
deletes files, so a unit flashed only with current builds would not have them; results
obtained on this unit may depend on them (a pipeline without `GST_PLUGIN_PATH` still finds
`qtdemux` here). The dump is kept outside git; the analysis is in `docs/private/`.

A general reference of the unit's live runtime environment (kernel, board, flash
layout, framebuffers, input devices, `/opt` inventory, running processes, interrupts,
and the dev/RE tools present on the unit) is in `re-notes/unit-runtime-reference.md`.

## 1. Build inputs for `--ffmpeg-media`

```sh
tools/fetch_gst_dropins.sh           # -> extracted/debian-gst-plugins/
tools/fetch_zig.sh                   # optional: zig 0.17.1 -> extracted/zig/ (pinned SHA-256)
tools/build_shim.sh                  # local zig, or: tools/build_shim.sh --ssh <host>
```

`tools/fetch_zig.sh` downloads the official zig 0.17.1 build for the host (x86-64 or
ARM64, Linux or macOS; about 55 MB, 412 MB unpacked) and checks it against the SHA-256
from `https://ziglang.org/download/index.json`. The three build scripts use
`extracted/zig/zig` when it exists and `$ZIG` is not set.

**Shim toolchain.** `zig cc -target arm-linux-gnueabi.2.13 -mcpu=cortex_a9
-mfloat-abi=soft -O2 -g0 -Wl,-z,lazy -shared -fPIC -Wl,-s`. zig 0.17.1 was used; the
output is byte-reproducible, also across build hosts since it is stripped (see section 0). It must be zig
or an equivalent old-glibc toolchain: a distro `arm-linux-gnueabi-gcc` links
against a modern glibc and the result will not load on the unit's glibc 2.13.
`-Wl,-z,lazy` is required because the default `BIND_NOW` segfaults the unit's
old dynamic linker. What the shim does, piece by piece, is in the header comment
of `tools/media_fixes_shim.c`. It is attached with `patchelf --add-needed` to
`media_player`, `opt/hmi` and `opt/media` individually — never as a global
`LD_PRELOAD` (that hung boot once).

**Why these Debian versions** (all from `archive.debian.org`, wheezy, armel —
soft-float EABI, max symbol GLIBC_2.7, GStreamer 0.10 ABI as on the unit):

| File | Package | Note |
|---|---|---|
| `libgstisomp4.so` (`qtdemux`) | `gstreamer0.10-plugins-good_0.10.31-3+nmu1_armel.deb` | |
| `libgstogg.so` (`oggdemux`) | `gstreamer0.10-plugins-base_0.10.30-1_armel.deb` | **not** 0.10.36-2: that build needs `g_type_class_adjust_private_offset` (GLib ≥ 2.38); the unit has GLib 2.36 |
| `libogg.so.0` | `libogg0_1.3.0-4_armel.deb` | runtime dependency of `libgstogg.so` |

They install to `/opt/gstplugins/` (`/usr` is not writable by update packages)
with `GST_PLUGIN_PATH` and `GST_REGISTRY_FORK=no` set in `/opt/launch.sh`; the
patcher does all of that.

## 2. Build the firmware

```sh
python3 tools/rcd330_patcher.py <STOCK.tar> --tuner --media --ffmpeg-media \
    --font <Korea_font_patch.tar> --full --ap-ver 5.9.9.NN
mv *_5.9.9.NN.tar builds/
```

### Baseline: every build includes these patches, and always starts from stock

Decided by the owner on 2026-12-16. The baseline is build 5.9.9.28,
`std_plus_pss-6.5inch_5533NA_VW_PQ_ROW_ffmpeg+NAfreq+KRfont+RDSline_5.9.9.28.tar`.
Any future build (including one that adds something new, such as the homebrew launcher)
must contain the same set unless the owner asks for a variant:

| Option | Tag | Content |
|---|---|---|
| `--media --ffmpeg-media` | `ffmpeg` | enumeration gate, WAV fix, replacement demuxers, FFmpeg decode path (M4A/AAC, OGG, FLAC, ALAC) |
| `--tuner` | `NAfreq` | North American band plan in the VIP image (left out only for a rest-of-world variant) |
| `--font <Korea_font_patch.tar>` | `KRfont` | Korea/CJK glyph fonts |
| `--rds-below` | `RDSline` | RDS station name on the line below the frequency |
| `--sw-ver 5533NA` | `5533NA` in the name | "Software" label (`5533NA-D` for the debug build, `5533` for rest-of-world) |
| `--sw-build` | (none) | appends `.NN` from `AP_VER` to the "Software" label (`5533NA.46`), at most 10 characters |
| `--no-pause-mute` | `NoPM` | pause does not mute, volume 0 does not pause (`opt/hmi`, `opt/bt`; `re-notes/mute-and-pause.md`) |
| `--full` | | full reflash package |
| `--no-debug-logs` | | end-user build; leave it out for the debug build (`DBG-` in the name) |

```sh
python3 tools/rcd330_patcher.py std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar \
    --tuner --media --ffmpeg-media --rds-below --font <Korea_font_patch.tar> \
    --full --no-debug-logs --sw-ver 5533NA --ap-ver 5.9.9.NN
```

**Always patch the stock tar in one run. Do not feed a patched build back into the
patcher.** The patcher checks the exact stock bytes before each byte patch and refuses an
input that is "not a supported stock build (or is already patched)", and its text edits
(`opt/launch.sh`, `etc/race_mp_config.xml`) expect to find each stock anchor exactly once.
A new feature is therefore added as a new patcher option that is combined with the
options above, not as a second pass over an old build. This also keeps every build
reproducible from one stock file and one command line.

One-off rest-of-world build (owner's request, 2026-12-16): 5.9.9.40,
`std_plus_pss-6.5inch_5533_VW_PQ_ROW_ffmpeg+KRfont+RDSline+Art+HB_5.9.9.40.tar`, the
same as 5.9.9.39 without `--tuner` (VIP image identical to stock, label `5533`). Its
added files are byte-identical to 5.9.9.39's; it was not booted separately. This was a
single request: from here on only the one build with all patches is made as work
progresses, unless a variant is asked for again.

Car status of the baseline: the same four patches were confirmed in the car on 5.9.9.20
and 5.9.9.21; 5.9.9.28 itself (new label, shorter filename) is not yet recorded as
tested in the car.

Output names are `<input name>_<tags>_<AP_VER>.tar` (`_min` appended for a non-`--full`
package), with short tags: `ffmpeg` (`--ffmpeg-media`), `NAfreq`
(`--tuner`), `KRfont` (`--font`), `RDSline` (`--rds-below`), `Art` (`--album-art`), `HB` (`--homebrew`), `media` (`--media` alone); a debug-logging
build gets `DBG-` in front of the tag list, e.g. `..._ROW_DBG-ffmpeg+NAfreq+KRfont+RDSline_5.9.9.29.tar`.
With `--sw-ver`, the `5532` in the input name is replaced by the new label.
Keep the name at 100 characters or fewer: the unit refused 102 and 111.


`--ffmpeg-media` needs **`patchelf`** on the PATH (`dnf install patchelf` /
`apt install patchelf`; it edits ARM ELF files fine from any host arch). Without it
the patch stops with a message. A patchelf on another machine can be used by setting
`RCD330_PATCHELF_SSH=<ssh host>` (the file is copied there and back with `scp`); the
original workstation uses its ARM build host that way. Until 2026-12-17 the patcher
tried that host's alias by itself when no local patchelf was found, which in the public
copy meant an `scp` to a host called `build-host`; that implicit fallback is removed. The plain
`--tuner` / `--media` options need only Python 3.

**Native Windows** (tested 2026-12-17, Windows 11 IoT Enterprise LTSC 2024, build
26100, in a VM; Python 3.13.9 embeddable package from python.org, release zip v0.1.2,
no other tools): `python tools\rcd330_patcher.py <stock.tar> --tuner --media --rds-below
--font <font.tar> --full --no-debug-logs --sw-ver 5533NA --ap-ver 5.9.9.90` gives a
package with sha256 `eee40d92…c39706`, identical to the same command on Linux. The
options that need `patchelf` (`--ffmpeg-media`, `--album-art`, `--homebrew`) stop with a
message there, since patchelf has no Windows build. The wizard and the fetch/build
scripts are not usable on native Windows (bash). WSL: still not tested.

`--ap-ver` must differ from what is installed on the unit. The last version
used so far is 5.9.9.40 (5.9.9.22 = end-user build without `--tuner`, i.e. stock ROW radio bands;
5.9.9.30 = baseline plus `--homebrew`; 5.9.9.31 = baseline plus `--album-art`; 5.9.9.32 to 39 = both; 5.9.9.40 = one-off rest-of-world variant of 39).
`--sw-ver 5533` (up to 8 letters/digits/`-`; keep the package filename at 100 characters or fewer, the unit's updater refused longer names) changes the "Software" number on the unit's System information
screen (stock 5532; see `re-notes/firmware-packages.md`). 5.9.9.23 = NA end-user build with it.

**Debug vs end-user builds.** By default `--ffmpeg-media` produces a *debug* build
(`…ffmpeg-dbglog…`): GStreamer and stdout/stderr logs for `media_player`, `opt/hmi`
and `opt/media` are written to `/tmp/gst_logs` and copied to any inserted USB
stick (never the SD slot, see `re-notes/media-decode-debugging.md`) — the build to use when something fails in the car. Add `--no-debug-logs` for an
*end-user* build (`…ffmpeg…`): same playback fixes, no logging, no log-copy loop,
and `opt/hmi` stays byte-identical to stock unless `--rds-below` is given (`opt/media` gets only its byte
patches). The switch inside the shim is the marker file
`/opt/lib/media_fixes.debug`. Give the two builds different `--ap-ver` values,
since the unit refuses to install the version it already has.

Add `--rds-below` to show the RDS station name under the frequency on the radio
page instead of replacing it (`re-notes/rds-pipeline.md`).

In the emulator, an end-user build prints no GStreamer logs, so judge it by the
HMI lines (`ERROR_TYPE_RET`, `PLAYTIME`) and screenshots; to see the pipeline add
`--gst-logs --add <empty-file>:opt/lib/media_fixes.debug` (an empty marker file
re-enables `media_player` logging). Options are described in `tools/README.md`.

## 3. Emulator

```sh
git clone --recurse-submodules https://github.com/ergosteur/rcd330-fw ~/github/rcd330-fw
cd ~/github/rcd330-fw && ./tools/build_qemu.sh --arm-only
```

- It has to be the fork, not upstream `dmaniaa/rcd330-fw`: `tools/emu/capture.sh` calls the
  fork's `tools/emu_overlay.sh` on every run, and the fork carries the `hal_gpio_shim` fix
  for the `opt/pss` crash (upstream pull request 3, closed unmerged on 2026-12-17: upstream
  fixed the crash itself in `cc82dfa`, see "Upstream's own fix" below; the fork has not been
  merged with that commit yet). The fork is not
  vendored or added as a submodule here (decided 2026-12-16: this page is the reference).
  All emulator results up to release v0.1.1 were produced on fork commit `27eb163`
  (`git checkout 27eb163` to reproduce them exactly); `RCD330_FW` points the scripts at a
  checkout elsewhere.
- Prerequisites for the QEMU build are in that repo's README ("Prerequisites").
- Only `qemu-system-arm` is needed by the harness here; the RH850 co-emulator
  and the Qt GUI (used by that repo's own `run_rcd330.sh`) are not.
- The `qemu` submodule must be at `dmaniaa/qemu-rcd330` commit `8246f768dd` or
  later (branch `rcd330`): the harness passes `rcd330-vip.coding-hex` and
  related startup properties that were added in that commit.
- If the clone is somewhere else, set `RCD330_FW=/path/to/rcd330-fw`.
- Host tools: `gdb` with ARM support (Fedora's stock `gdb`, or `gdb-multiarch`),
  `nc`, ImageMagick (`magick`), `python3`, `cpio`, `mtools`, `dosfstools`.

## 4. Run a test

```sh
tools/emu/make_sd.sh test-media/sd/all.img a.mp3 b.m4a c.flac     # any audio files
tools/emu/capture.sh --fakesink --gst-logs --post 240 test-media/sd/all.img mytag
```

- `--ui FILE` replaces the default Source → SD sequence with a bash snippet that
  can call `shot`, `tap` and `vip`. `tools/emu/ui_tuner.sh` opens the radio page and
  tunes simulated RDS stations (used for `--rds-below`, see `re-notes/rds-pipeline.md`).
- With no `--fw`, `capture.sh` tests the newest `builds/*.tar` (minimal `*_min.tar` packages excluded); pass
  `--fw <tar>` for a specific one. The tar is staged into the emulator's cache
  on first use (`rcd330-fw/tools/build_rootfs.sh`), so what runs is exactly what
  would be flashed.
- `--fakesink` is needed for anything about decoding: the emulator has no ALSA
  device, so with the real sink every track dies at sink-open. It is applied as
  an overlay at launch and does not modify the tar.
- `--add SRC:DEST` overlays a single file (a patched binary, a rebuilt shim, an
  experimental config) without rebuilding the firmware. Typical loop: edit
  `tools/media_fixes_shim.c`, `tools/build_shim.sh`, then
  `capture.sh --fakesink --gst-logs --add extracted/media-fixes-shim/libmedia_fixes.so:opt/lib/libmedia_fixes.so …`.
- Results: `/tmp/rcd330-emu/run_<tag>/` (`EMU_OUT` to change) — `serial.clean`
  (console incl. all GStreamer logs), `s0…s4` screenshots, `gdb.log`, `marks`.
- For live breakpoints pass a gdb command file as the third argument
  (`tools/emu/gdb_mediatype.cmds` is an example). Batch mode only; see
  `re-notes/enumeration-gate.md` for why.

**Reading a run.** One `media_player` process per track; its pid is the second
column of the GStreamer lines. Useful greps on `serial.clean`:
`ERROR_TYPE_RET` (the HMI was told playback failed), `creating element`
(which demuxer/decoder was chosen), `element link error`, `Got an error`
(pre-scan failure), `Buffer created` (ffmpeg decoder producing audio).

**Known emulator limits.** No audio device (hence `--fakesink`, which is not
clock-paced: a track "plays" in a few seconds, so this proves the decode chain,
not real-time behaviour). The vendor decoder `beepdec` has no pads because
`/usr/share/beep_registry.arm12.cf` is not in the firmware tar
(`re-notes/wma-opensource-fix.md`). SD images must be a power-of-two size
(`make_sd.sh` handles it). The emulated kernel occasionally oopses in
`disp_work_func`; rerun.

## Test media used so far

Not redistributable, so described rather than shipped: ~60 s clips of one
track transcoded with ffmpeg to MP3, AAC-in-M4A, ALAC-in-M4A, Ogg Vorbis, WMA
v2 (`-vn`: without it ffmpeg turns cover art into a video stream, which the
player's audio-only path rejects), FLAC and WAV, 16-bit 44.1 kHz stereo.

## Emulator harness status after merging upstream rcd330-fw (2026-12-15) - WORKING in real-VIP mode (media + tuner); history of the breakage below

The local `~/github/rcd330-fw` fork was merged with upstream `main` (local merge commit
`a59d171`, not pushed; pre-merge state kept as branch `pre-merge-backup`, pre-merge
`qemu-system-arm` kept as `build/qemu-system-arm.pre-merge-8246f768`). Upstream replaced
the simulated VIP with the real `vipImage.bin` running in a second QEMU
(`qemu-system-rh850`) bridged over a unix socket. `tools/emu/capture.sh` was adapted to
start that second process (`VIP_IMAGE` selects the image, `VIP_CODING_HEX` the coding) and
the unit boots to the UI, but the scenarios are **not** back to working:

- ~~With upstream's default PQ coding the UI comes up in Chinese ... the SD playback check
  does not run.~~ Superseded by "Language race" below: the language is not decided by the
  coding. The SD tap missed because SD card is now the first row of the source popup
  (`tap 150 182`; it was `150 244`, which is now the greyed-out USB row).
  With the tap fixed the SD source is selected but the page stays on "Loading..." for the
  40 s of waiting and no track plays (last HMI step logged:
  `AUDIO_CM_BUILD_SOURCE_CONNECT_REQUEST`). Cause not found; the SD playback check still
  does not pass.
- `TUNER <freq> <PS>`, the tune arrows, the band button and `ENC TUNE` had no visible
  effect on the radio page (stuck at 88.3 MHz) and `TUNER_TRACE 1` produced no `EVT TUNER`
  lines, with either the stock or the NA `vipImage.bin`. Cause not found. So the band-plan
  comparison in the emulator (`ui_bandplan.sh`, `vip_tune_sweep.py`) has **not** produced a
  result yet, and `ui_tuner.sh` (RDS name test) no longer works.
- Upstream's own launcher (`run_rcd330.sh --headless`) gave a black screen with this project's build.

Everything above this section describes the harness as it worked before the merge.

### Two VIP modes: `EMU_VIP=sim` and `EMU_VIP=real`

> Superseded in part: since the pss fix ("Cause of the real-VIP mode stall" below) `EMU_VIP=real`
> is the default and plays media; the description of real mode's stall here is history.

`capture.sh` now has two modes, because the real-VIP emulation does not yet do what the
media scenarios need:

- **`EMU_VIP=sim`: media playback works.** Runs the pre-merge QEMU with its
  simulated VIP, i.e. the setup every media result in this repo was produced on. Checked
  2026-12-15 with 5.9.9.28 and 5.9.9.29: Source -> SD card plays, tags shown,
  `MSG_MEDIA_APP_PLAYTIME_RET` ticking. It needs the pre-merge `qemu-system-arm`, by
  default `~/github/rcd330-fw/build/qemu-system-arm.pre-merge-8246f768` (`EMU_SIM_QEMU`
  overrides). To rebuild it: check out rcd330-fw's `qemu` submodule at commit `8246f768`
  in a separate worktree, build it the way `tools/build_qemu.sh` does, and copy
  `build/qemu-system-arm` to that name. Source popup rows here: SD card (150,304), USB.
- **`EMU_VIP=real`: boots, English, SD source can be selected, but nothing plays.** Needed
  for anything about the real `vipImage.bin` (band plan). `ui_bandplan.sh` needs this
  mode. Source popup rows: SD card (150,182), USB, BT audio, AUX.

What is known about the stall in real mode (5.9.9.28, `run_df1` vs the sim reference):
both runs are identical up to the SD tap (card mounted, `MSG_MEDIA_APP_DEVICE_MOUNT_MODE_RET`).
After the tap the HMI sends `AUDIO_CM_BUILD_SOURCE_CONNECT_REQUEST`; in sim mode
`AUDIO_CM_BUILD_SOURCE_CONNECT_RESULT 0` follows and `media_player` starts, in real mode
the result never arrives and the page stays on "Loading...". The connect at boot (radio
source) does get its result in real mode. Per rcd330-fw `docs/ipc-and-vgw.md`,
`audio_proc` forwards a source connect to the VIP (IPCL `(0x03,0x00)` command `0x00`) and
waits for its ACK, so the hypothesis (not verified, no trace on that link) is that the
real VIP does not acknowledge the switch to a media source. Ruled out: missing VIP data
flash (`capture.sh` now passes `dflash-file=`, default a fresh file per run, `VIP_DFLASH`
to keep one; no change), language, the power-state cycle (`WS_RUNNING` and
`wangqin cur main` both logged before the tap).

### Language race (2026-12-15)

> Superseded: there is no race in the HMI. The language block went unread because `pss`
> had crashed ("Cause of the real-VIP mode stall" below); with the shim fixed, 21 of 21 boots read
> it and came up in English without the hmi patch. The run table and patch description
> below are kept as history.

Under the merged emulator the unit usually boots in zh_CN (tofu glyphs, as most of the
builds carry no Chinese font). Upstream documents the mechanism for the 5624 `hmi` in
rcd330-fw `docs/hmi-internals.md` ("Language"): the HMI starts at language index 1
(zh_CN) and picks the real one once, early in boot, from the reply to a read of the
`HMI_SYSTEM_SETUP_PSS_NEWBLK` settings block; the outcome depends on boot timing. Not
re-derived in the 5532 PQ `hmi`; what follows is what was observed.

Confirmed by runs (each row is one boot, radio page screenshot):

| Build | VIP coding | Seeded setup block | Result |
|---|---|---|---|
| 5.9.9.28 | MQB (`VIP_PLATFORM=mqb`) | none | English, then zh_CN on a repeat |
| 5.9.9.28 | PQ | none | zh_CN |
| 5.9.9.28 | PQ | `language: en_US` | zh_CN, then English on a repeat, then 4x zh_CN + 1x English |
| 5.9.9.29 (debug) | PQ | `language: en_US` | zh_CN |
| 5.9.9.29 (debug) | PQ | all-zero payload | zh_CN |
| 5.9.9.29 (debug) | MQB | `en_US` / none | zh_CN / zh_CN |

So identical configurations give both results: it is a race, and neither the coding nor
upstream's `"language": "en_US"` pre-seed (`tools/emu/coding_en.json`, passed to
`build_rootfs.sh --coding-file`) settles it for this firmware. Also without effect after
boot: `LANG 1 <1|2|3>` on the VIP control port, and `IGN 0` / `IGN 1` (no second
`OnSendPSSReadSystemSetupStatusRequest` in the serial log). The seeded block has the size
the 5532 `opt/pss` expects (block table entry: 0x1c bytes total, 2 copies), so a wrong block
size is ruled out. Hypothesis, not verified: the read is answered "not ready" (pss status
10, which the stock HMI ignores per upstream) more often now that a real VIP image boots
alongside.

**Cause, confirmed from the serial logs.** The HMI sends its one read of block 0x4b
(`VPSSProxy::OnSendPSSReadSystemSetupStatusRequest`). On English boots the reply arrives
(`VPSSProxy::RecieveVmfMsg ... Data[1]=75`, status 0, language taken from `pData[0xb]` via
`FUN_000509b0` in `VPSSProxy::RecieveVmfMsg` `0x1c5a90`); on zh_CN boots **no reply for
block 75 is ever logged**, so nothing overrides the built-in default, index 1 = zh_CN. In
the reply-less boots the request is sent later in boot (after the other PSS replies have
started) and sits next to `VMF sendto: Connection refused` lines; why the reply is lost
was not traced. The 5532 PQ `hmi` has this code at the same addresses upstream documents
for 5624 (`0x1c5a90`, `0x509b0`, `0x50abc`, `0x531a8`, `0x60e3c`). This supersedes the
"not ready / status 10" hypothesis above: there is no reply at all, not a status-10 one.

**Fix (emulator only, deterministic): `tools/emu/hmi_default_en.py`.** `capture.sh` now
overlays a copy of `opt/hmi` whose built-in default is en_US, so a lost reply leaves the
UI in English, and a delivered reply reads the seeded `en_US`. Three instructions
(addresses for the plain hmi; the script matches byte patterns because debug builds carry
an hmi shifted by 0x2000 by patchelf):

| Address | Function | Change |
|---|---|---|
| `0x53208` | `VDisplayProxy::Init` | `str r4,[sl,#0x48]` -> `str r5,[sl,#0x48]` (language 1 -> 0) |
| `0x5320c` | `VDisplayProxy::Init` | `str r4,[sl,#0x44]` -> `str r5,[sl,#0x44]` (region 1 -> 0) |
| `0x60ef4` | `hmi_wrapper_igdt_init` | `mov r0,#1` -> `mov r0,#0` before `bl 0x31d210` |

Checked: 5.9.9.28 one boot English; 5.9.9.29 (debug, previously zh_CN in every run) two
boots English with `EMU_LANG_TRIES=1`, one of them a boot with no block-75 reply.
`EMU_STOCK_LANG=1` skips the patch; an explicit `--add ...:opt/hmi` replaces it. The patch
is never applied to firmware builds. Not covered: a boot where the read *fails* (status in
0x3ec) with no seeded block, which sets region 1 explicitly; the seeded block avoids it.

Guard kept in `capture.sh` (it now passes on the first boot): after each boot it measures the ink width of the first preset
label on the radio page (English "Empty" = 62 px, zh_CN = 18 px) and reboots until it is
English, up to `EMU_LANG_TRIES` (default 5) boots of `--wait` seconds each. The result is
written to `marks` ("language: English after N boot(s)"). The check assumes the unit
boots to the radio page with empty presets. Other knobs added: `EMU_CODING` (coding JSON,
default `tools/emu/coding_en.json`; the rootfs cache is rebuilt when its hash changes) and
`VIP_PLATFORM=pq|mqb` (VIP coding globals; default pq).

### Cause of the real-VIP mode stall: `pss` crashed in rcd330-fw's HAL shim (root cause, fixed 2026-12-15)

Everything listed above as broken in real-VIP mode (language race, SD "Loading...", dead
tuner) had one cause. This supersedes the hypotheses in the sections above ("VIP does not
acknowledge the switch", "why the reply is lost was not traced").

Confirmed chain, each step observed:

1. **`opt/pss` dies with SIGSEGV about 1 s after start** (exit status 139 from a wrapper
   script; it stays as a zombie, shown as `[pss]` by `ps`). Core dump, thread LWP 714:
   `strncmp` <- `libhal_gpio_shim.so` <- `open()` <- pss `0xa608`, opening
   `/pss1/HMI_SYSTEM_SAFECODE_REMAINING_ATTEMPT_PSS_BLK.pss`. The faulting instruction is
   `push {r4, r5}` with `sp = 0x2ab39b58`, inside the thread's guard page (`0x2ab39000`,
   no access) just below its 12 KB stack (`0x2ab3a000`-`0x2ab3d000`): a **stack overflow**.
   `libhal_gpio_shim.so` is rcd330-fw's emulator shim, preloaded into every process via
   `LD_PRELOAD` (`tools/arm_hal_shim/hal_gpio_shim.c`). Not a firmware bug: without the
   shim pss runs. **Exact cause (from the same core, 2026-12-15):** pss calls `open()` with
   `sp = 0x2ab3ac98`, i.e. 3224 bytes of stack left; inside the shim the next frame has
   `sp = 0x2ab39b58`, 4384 bytes lower. The source shows only a 128-byte buffer in
   `shim_open_impl()`, but the compiler inlined `open_virtual_mtd5()` ->
   `mtd5_fill_ff()` into it, and that function has `uint8_t ff_buf[4096]`, so *every*
   `open()` in every process reserved 4.4 KB. Introduced by upstream commit `622bba0`
   ("virtual /dev/mtd5 & /dev/mtd0", 2026-12-13), one of the six commits merged; the
   pre-merge shim did not have it. (The earlier wording here, "128-byte buffer ... those
   extra frames do not fit", was a guess from the source and is superseded by this.)
2. With pss dead, the HMI's later settings reads get no reply (the "Language race": early
   reads are answered, the `HMI_SYSTEM_SETUP_PSS_NEWBLK` read is answered only when it
   happens to be sent before the crash).
3. `pwr_agent`'s health monitor (`pa_app_health_monitor_periodic_handler`, `FUN_0000cdcc`
   at `0xcdcc`) pings every registered client (VMF event `0xd9`) and counts misses in a
   3-byte-per-client table at `0x1bbfe`; client table at `0x1b630`, 0x18 bytes each, first
   byte the VMF group, index 2 = `./pss` (group `0x8c`). After 10 misses it sets the
   third byte of the VIP watchdog keepalive (IPCL `01:03`, `[0x02, seq, status, vipEnabled]`)
   to **3** in place of 1, once every 10 s. Observed: first status-3 keepalive about 10 s
   after `START_COMPLETE`.
4. **The real VIP stops talking the moment it gets the status-3 keepalive**: its last
   message is 50-100 ms after it in every traced run, then nothing for the rest of the
   run, while the bridge keeps cycling and the RH850 CPU keeps running (timer interrupts,
   idle loop at `0x1c3da`). What the VIP firmware does internally on status 3 was not
   reversed (on hardware it presumably resets the SoC). The pre-merge simulated VIP
   ignored the byte, which is why sim mode never showed any of this.
5. A silent VIP answers neither `audio_proc`'s source connect (IPCL `03:00` cmd `0x00`,
   retried 6 times) nor tuner commands: hence "Loading..." and the dead tuner.

**Fix (emulator only): `tools/emu/pss_noshim.sh`.** In real mode `capture.sh` overlays the
real binary as `/opt/pss.real` and a two-line script as `/opt/pss` that unsets
`LD_PRELOAD` and execs it (pss uses nothing the shim provides). `EMU_STOCK_PSS=1` skips
it. Result, checked on 5.9.9.28 and 5.9.9.29: no status-3 keepalives, VIP alive for the
whole run, Source -> SD card plays with tags, tune knob works. `EMU_VIP=real` is now the
default; `EMU_VIP=sim` remains as a reference and still needs the archived binary. The
proper fix is in rcd330-fw's shim: done, see the next paragraph. Not checked: whether pss
also crashes in sim mode (same shim, so presumably yes, with the simulated VIP ignoring it).

**Proper fix in the shim (2026-12-15), fork branch `fix/hal-shim-open-stack`, commit
`380f939` on top of upstream `ae7adf5`; kept here as
`tools/emu/rcd330-fw-hal-shim-stack.patch` (source only; rebuild the `.so` as below).**
`mtd5_fill_ff()` uses a static buffer (its callers hold `g_mtd5_init_lock`), the cold
`open_*()` helpers and `shim_open_impl()` are `noinline`, and `open()`/`open64()` send any
path outside `/dev/` and `/sys/` straight to libc, so the wrapper costs about 32 bytes.
Largest frame in the library: 308 bytes (was 4384). Merged into the fork's local `main`
(`27eb163`), not pushed, not yet sent upstream.

Results with the fixed shim, stock pss startup (`EMU_STOCK_PSS=1`) and **no** HMI language
patch (`EMU_STOCK_LANG=1`), 5.9.9.29:

| Check | Result |
|---|---|
| pss survives (core-dump wrapper, 8 short boots) | 8 of 8 |
| Language from the PSS block, no hmi patch (21 boots) | English 21 of 21 |
| Full run, Source -> SD card | plays, 162 playtime ticks, VIP alive to 227 s, no status-3 |
| Unhealthy (status-3) keepalives | 1 of 21 boots, see below |

**Stock 5624 is affected too (2026-12-15).** Upstream's bundled
`original-fw/std_plus_pss-6.5inch_5624_VW_PQ_ROW.tar`, unpatched, one boot each, pss under
the core-dump wrapper, `--fakesink` only (`--gst-logs` needs `libmedia_fixes.so` and
makes `emu_overlay.sh` stop on stock firmware):

| Shim | pss | Status-3 keepalives | VIP | SD playback |
|---|---|---|---|---|
| upstream `ae7adf5` prebuilt (md5 `ae40e7f4...`) | exit 139 (SIGSEGV) | 21, first at 25.9 s | silent from 25.8 s | none |
| fixed (md5 `4767dd85...`) | alive | 0 | alive to 227 s | plays (312 playtime lines) |

**Upstream's own fix (rcd330-fw `cc82dfa`, 2026-12-16), checked 2026-12-17.** Upstream fixed
the same crash differently: the 4 KiB buffer became `static const` (pre-filled), the build
fails on any frame over 1024 bytes (`-Werror=frame-larger-than`), and SIGIO now goes only
to the SRQ worker thread. No fast path for ordinary opens and no forced out-of-line
helpers. Tested without merging, by overlaying upstream's new prebuilt (md5 `6554eef1...`,
20564 bytes) as `opt/lib/libhal_gpio_shim.so` with `EMU_STOCK_PSS=1` (pss under the shim),
`--fakesink`, the existing QEMU build (submodule `c8dc51c` plus the local change):

| Firmware | SD image | pss at 71 s / 127 s / 187 s | SD playback |
|---|---|---|---|
| stock 5624 | `sd_media.img` | alive / alive / alive | "Error: Device" (same with our shim: the image, not the shim) |
| 5.9.9.45 | `sd_media.img` | alive / alive / alive | "Error: Device" (same cause) |
| 5.9.9.45 | `sd_all7.img` | alive / alive / alive | plays (336 playtime lines, no error lines) |
| stock 5624 | `sd_all7.img` | alive / alive / alive (same PID throughout; checks at 71 / 135 / 198 s) | plays `a_mp3.mp3` (499 playtime lines, no error lines; run `upshim5624mp3`) |

Confirmed: pss no longer crashes under upstream's shim and SD playback works, on stock
5624 (MP3) and on 5.9.9.45. Seen on the stock run and not looked into: `media_player` was
started 8 times, alternating between the MP3 (played to its end) and a second item dropped
after 2 playtime lines with no error line (probably the next file, a format stock firmware
cannot play; not determined). Not
measured: the keepalive status byte, upstream's SIGIO change in isolation, and the rare
second status-3 trigger below (3 boots are too few). `sd_media.img` now gives
"Error: Device" on the Media page with either shim (control run `ourshim1`); it holds the
`homebrew/` and `video/` test folders, cause not looked into.

`capture.sh --fw` now finds the cache for tars inside rcd330-fw's `original-fw/` (the
builder names that cache directory without the path hash).

So the language was never a race in the HMI: with pss alive the saved setup block is
always read, and `hmi_default_en.py` is no longer needed (still applied by default,
harmless). `capture.sh` keeps the `pss_noshim.sh` overlay by default because it works with
any rcd330-fw checkout; with the fixed shim both `EMU_STOCK_PSS=1` and `EMU_STOCK_LANG=1`
can be set.

**Open: a second, rare status-3 trigger.** In 1 of 21 boots with the fixed shim the
keepalive still went to status 3 at 26.3 s (VIP silent from 26.36 s) although pss was
alive (no exit from the wrapper, language English). Which client missed its checks was
not caught: 12 further boots with `tools/emu/ui_health.sh` (dumps the tables above from
the live guest) were all healthy. One boot with the first, partial version of the fix
(static buffer + noinline only, no fast path) showed the same picture. Hypothesis, not
verified: a service that starts slowly under emulation and misses 10 one-second checks.
Client table as decoded by `tools/emu/health_decode.py` (index, VMF group, command):
1 `0x8e ./vgw`, 2 `0x8c ./pss`, 4 `0x2e`, 5 `0x4d ./audio_proc`, 6 `0x21 ./bt`, 7 `0x6e`,
11 `0xa7 ./diag_eol`, 13 `0xa8 ./diag`, 14 `0xa9 ./screenshot`, 15 `0xd7 ./start_carplay.sh`,
16 `0xd6 ./connect_mgr`, 18 `0xd4 ./exlap`, 19 `0xd8 ./launch_aa.sh`; entries with group 0
(media, hmi, wifi, scripts) are not monitored.

Building the shim (two traps, both hit):

- Use zig, as upstream's shipped prebuilt was (`zig cc -target arm-linux-gnueabi.2.13
  -mcpu=cortex_a9 -O2 -g0 -shared -fPIC -Wl,-s hal_gpio_shim.c -ldl -lpthread`, zig 0.17.1
  on `build-host`). The `arm-linux-gnueabi-gcc` branch of rcd330-fw's
  `tools/build_shims.sh` compiles against the build host's modern glibc headers, which
  emit a reference to `fstat` (old glibc only exports `__fxstat`): every preloading
  process then dies with `symbol lookup error: ... undefined symbol: fstat`.
- No `__attribute__((constructor))` in the shim: the firmware's glibc 2.13 loader jumps to
  address 0 when it runs `.init_array` of a zig/lld-built library (seen with
  `/usr/bin/cp`, which is a libusb tool, not coreutils, and `qemu-arm -L <stage>`
  reproduces it in a second). The real `open` is therefore looked up on first use.
- Quick load test without booting: `qemu-arm -L <stage> -E LD_PRELOAD=<new.so>
  <stage>/usr/bin/cp` must print usage, not crash.

Tools added while tracing this (all emulator-side):

- `RCD330_IPCL_TRACE=1`: logs every IPCL message crossing the RH850 bridge and the bridge
  state to `qemu.log` (`IPCL > grp:sub (len) hex [ms]` host->VIP, `IPCL <` VIP->host,
  `BR ...`). This is a local patch to rcd330-fw's `qemu/hw/misc/rcd330_vip.c`, not
  committed there; kept here as `tools/emu/qemu-ipcl-trace.patch` (apply in the `qemu`
  submodule, rebuild with `ninja qemu-system-arm`).
- `gx '<cmd>'` in `--ui` scripts / `tools/emu/guest_exec.py <run>/cmd.sock '<cmd>'`: run a
  shell command in the guest over rcd330-fw's UART2 shell (real mode). The guest has no
  `od`/`hexdump`, and its `cp` is not coreutils: use `cat a > b`, and
  `--add tools/emu/guest_hx.sh:usr/bin/hx` for hex dumps (`dd ... | hx 16`).
- `EMU_APPEND` (extra kernel command line), `VIP_QEMU_ARGS` (extra `qemu-system-rh850`
  arguments, e.g. `-d int,cpu_reset -D file`), `VIP_DFLASH`.
- Getting a file out of the guest: write it to the SD mount
  (`/tmp/race/mount/base/0_0/`, rw) on a scratch copy of the image, then `mcopy -i`.

## Homebrew launcher (`--homebrew`; emulator-tested only)

See `docs/homebrew-launcher.md`; the image viewer's JPEG decode path is in
`re-notes/image-viewer-jpeg.md`.

```sh
tools/homebrew/fetch_stb.sh                           # stb_image.h + stb_truetype.h, pinned + checksummed
tools/homebrew/fetch_libjpegturbo.sh                  # libjpeg-turbo 3.0.4 source, pinned + checksummed
tools/homebrew/build_libjpegturbo.sh                  # cmake + zig cc -> extracted/image/install (static libjpeg.a)
tools/homebrew/build.sh --ssh build-host      # or locally with zig on PATH
# firmware: the baseline command (section 2) plus --homebrew
python3 tools/rcd330_patcher.py std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar \
    --tuner --media --ffmpeg-media --rds-below --font <Korea_font_patch.tar> \
    --full --no-debug-logs --homebrew --sw-ver 5533NA --ap-ver 5.9.9.NN
# emulator
tools/homebrew/make_test_sd.sh                        # test-media/sd/sd_homebrew.img (synthetic pictures)
tools/emu/capture.sh --fw builds/<...+HB_5.9.9.NN>.tar --ui tools/emu/ui_menu.sh \
    test-media/sd/sd_homebrew.img <tag>
```

- `fetch_stb.sh` downloads two single-file libraries from `nothings/stb` at pinned commits
  (JPEG/PNG decoder, font rasteriser). They are gitignored. Without them the build still
  works: BMP only, built-in fallback font.
- The launcher's JPEG viewer needs **libjpeg-turbo** built first (a new external build
  input): `tools/homebrew/fetch_libjpegturbo.sh` (pinned 3.0.4 source) then
  `tools/homebrew/build_libjpegturbo.sh` (cmake + zig cc, static `extracted/image/install/lib/libjpeg.a`),
  both gitignored. `build.sh` links it and defines `HB_HAVE_JPEGTURBO` when present;
  without it JPEG falls back to `stb_image` (full-resolution decode, slow). See
  `re-notes/image-viewer-jpeg.md`.
- `build.sh` writes `extracted/homebrew/libhb_tap.so` (glibc 2.13 target, same flags as
  `tools/build_shim.sh`) and `extracted/homebrew/hb_launcher` (static, `arm-linux-musleabi`).
  It needs no firmware: the UI font is read from the unit at run time.
- `--homebrew` (needs `--full`) takes those two files and `tools/homebrew/hb_envdump.sh`,
  adds them plus the notices in `tools/licenses/homebrew/` to the package, adds the
  `DT_NEEDED` entry to `opt/hmi` and two lines to `opt/launch.sh`. Tag in the file name:
  `HB`. First build: 5.9.9.30 (`..._5533NA_VW_PQ_ROW_ffmpeg+NAfreq+KRfont+RDSline+HB_5.9.9.30.tar`,
  82 characters).
- `make_test_sd.sh` needs ImageMagick, dosfstools, mtools and python3 with Pillow (one
  picture carries an Exif orientation tag). `KEEP_PICS=<dir>` also copies the pictures
  there, for the layout preview.
- `tools/emu/ui_menu.sh` is the scenario for a `--homebrew` build with the launcher's
  default options. `capture.sh` scenarios can now use `drag x0 y0 x1 y1 [steps]` next to
  `tap` (`qmp_client.py drag`).
- `tools/emu/run_homebrew.sh <sd.img> <tag>` is for trying launcher changes without
  rebuilding firmware: it adds the freshly built binaries and `hb_envdump.sh` to the
  rootfs of the newest `builds/*.tar` (`EMU_FW` overrides; the firmware must already be
  staged), adds the `DT_NEEDED` entry to `opt/hmi` if it is not there (`patchelf` local,
  or over ssh on `$PATCHELF_HOST`), replaces the launcher lines in `opt/launch.sh`
  (`HB_ARGS` = launcher options; both programs get `HB_ENV_ANY=1` so the environment
  dump accepts the SD card, the emulator having no USB drive), and runs
  `tools/emu/ui_menu.sh` (`HB_UI` picks another scenario; `HB_IDLE` tells the scenario
  the idle time if `HB_ARGS` changes it). Results: screenshots and `hb.txt` (launcher
  log) in the run directory.
- `tools/emu/ui_photos.sh` steps the image viewer through every picture on the card
  (`HB_UI=tools/emu/ui_photos.sh HB_ARGS="--idle 120"`), for cards made with
  `tools/emu/make_sd.sh out.img file:homebrew/images/name ...`.
- Layout preview without the emulator: compile `hb_launcher.c` natively
  (`gcc -DHB_HAVE_STB -DHB_HAVE_STBTT -Itools/homebrew ... -lm`), put pictures in
  `/tmp/race/mount/base/0_0/homebrew/images/` and run `HB_FONT=<ttf> ./hb_host --dump <dir>`
  (menu, reports, text, test card, and the viewer plain / zoomed / rotated).
- `tools/homebrew/gen_font.py` regenerates `hb_fallback_font.h` (needs Pillow; default
  IBM Plex Mono Regular via fontconfig).
- The NES / Game Boy emulator apps (`gb`, `nes`) are built with
  `tools/homebrew/apps/libretro/fetch_cores.sh` + `build_cores.sh` + `build.sh` (cores gitignored, ROMs
  user-supplied), run from a drive through the Apps menu; see
  `docs/libretro-emulators.md`.

## Album art (`--album-art`; emulator-tested only)

See `re-notes/album-art.md`. Independent of `--homebrew`; both can be given.

```sh
tools/homebrew/fetch_stb.sh                           # stb_image.h (shared with the launcher), pinned + checksummed
tools/albumart/build.sh --ssh build-host      # extracted/albumart/libalbumart.so (or locally with zig)
python3 tools/rcd330_patcher.py std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar \
    --tuner --media --ffmpeg-media --rds-below --font <Korea_font_patch.tar> \
    --full --no-debug-logs --album-art [--homebrew] --sw-ver 5533NA --ap-ver 5.9.9.NN
# emulator
tools/albumart/make_test_sd.sh                        # test-media/sd/sd_albumart.img (generated tones + covers)
tools/emu/capture.sh --fw builds/<...+Art..._5.9.9.NN>.tar --ui tools/emu/ui_albumart.sh \
    test-media/sd/sd_albumart.img <tag>
```

- `--album-art` (needs `--full`) adds `opt/lib/libalbumart.so`, a notice in
  `opt/licenses/`, and a `DT_NEEDED` entry for the library on `usr/bin/media_player` and
  `opt/hmi`. Tag in the file name: `Art` (before `HB`). Builds: 5.9.9.31 (`Art`),
  5.9.9.32 to 5.9.9.39 (`Art+HB`, 86 characters).
- `make_test_sd.sh` needs ffmpeg, ImageMagick, dosfstools, mtools. `KEEP=<dir>` also
  copies the generated tracks and covers there.
- To try a rebuilt library without rebuilding firmware:
  `capture.sh --fw <an Art build> --add extracted/albumart/libalbumart.so:opt/lib/libalbumart.so ...`.
  `ART_DEBUG=1` makes the scenario switch the library's extra logging on
  (a file `debug` in the library's directory); the log ends up in `art.txt` in the run directory.
  The emulator has no `/dev/shm`; to exercise the unit's file locations, `--add` a
  `launch.sh` with `mkdir -p /dev/shm` as its first command.
- `tools/albumart/dump_screen.py <stock opt/hmi> 0x52` prints the media page's scene
  tree with texture files (how the tile was located). It uses rcd330-fw's table loader
  (`RCD330_FW`, default `~/github/rcd330-fw`) and works on the stock 5532 / 5624 hmi.


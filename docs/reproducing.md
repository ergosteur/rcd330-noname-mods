# Reproducing the build and the emulator tests from a fresh clone

Nothing proprietary or copyrighted is in git (firmware, vendor binaries, music), so a
clone needs a few inputs fetched or supplied; each is listed here with how to get it.
Verification history (cross-host checks, the per-release build log) is in
[`../re-notes/reproducing.md`](../re-notes/reproducing.md); the emulator's own internals
are in [`../re-notes/emulator-harness.md`](../re-notes/emulator-harness.md).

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
its output; when no `zig` is found it offers `tools/fetch_zig.sh`), then runs
`rcd330_patcher.py --full` and prints the command it used. An option whose tools are
missing, or whose target file is not stock, is shown as not available with the reason.
`--ssh HOST` is passed to the three build scripts; `--yes` takes every default (music
formats and album art on, band plan and launcher off).

### Release zip

For end users who do not want a git clone, `python3 tools/make_release_zip.py vX.Y.Z
<out dir>` packages `README.md`, `LICENSE`, `QUICKSTART.txt`, `tools/` (without
`tools/emu`), and `extracted/` with the three Debian libraries, the prebuilt files and
`prebuilt.json` (SHA-256 of each built file and of the sources it was built from, so
`wizard.py` can tell a current build from a stale one without relying on file dates).
With the zip, building needs only Python 3 and `patchelf`. Published as a GitHub release
of `ergosteur/rcd330-noname-mods`; the three Debian source packages that LGPL compliance
requires are mirrored in the separate `third-party-debian-1` release.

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
-mfloat-abi=soft -O2 -g0 -Wl,-z,lazy -shared -fPIC -Wl,-s`. The output is
byte-reproducible, also across build hosts since it is stripped. It must be zig or an
equivalent old-glibc toolchain: a distro `arm-linux-gnueabi-gcc` links against a modern
glibc and the result will not load on the unit's glibc 2.13. `-Wl,-z,lazy` is required
because the default `BIND_NOW` segfaults the unit's old dynamic linker. What the shim
does, piece by piece, is in the header comment of `tools/media_fixes_shim.c`. It is
attached with `patchelf --add-needed` to `media_player`, `opt/hmi` and `opt/media`
individually — never as a global `LD_PRELOAD` (that hung boot once).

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

| Option | Tag | Content |
|---|---|---|
| `--media --ffmpeg-media` | `ffmpeg` | enumeration gate, WAV fix, replacement demuxers, FFmpeg decode path (M4A/AAC, OGG, FLAC, ALAC) |
| `--tuner` | `NAfreq` | North American band plan in the VIP image (left out only for a rest-of-world variant) |
| `--font <Korea_font_patch.tar>` | `KRfont` | Korea/CJK glyph fonts |
| `--rds-below` | `RDSline` | RDS station name on the line below the frequency |
| `--sw-ver 5533NA` | `5533NA` in the name | "Software" label (`5533NA-D` for the debug build, `5533` for rest-of-world) |
| `--sw-build` | (none) | appends `.NN` from `AP_VER` to the "Software" label (`5533NA.46`), at most 10 characters |
| `--no-pause-mute` | `NoPM` | pause does not mute, volume 0 does not pause (`opt/hmi`, `opt/bt`; `../re-notes/mute-and-pause.md`) |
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

Output names are `<input name>_<tags>_<AP_VER>.tar` (`_min` appended for a non-`--full`
package), with short tags: `ffmpeg` (`--ffmpeg-media`), `NAfreq`
(`--tuner`), `KRfont` (`--font`), `RDSline` (`--rds-below`), `Art` (`--album-art`), `HB` (`--homebrew`), `media` (`--media` alone); a debug-logging
build gets `DBG-` in front of the tag list, e.g. `..._ROW_DBG-ffmpeg+NAfreq+KRfont+RDSline_5.9.9.29.tar`.
With `--sw-ver`, the `5532` in the input name is replaced by the new label.
Keep the name at 100 characters or fewer: the unit refused 102 and 111.

`--ffmpeg-media` needs **`patchelf`** on the PATH (`dnf install patchelf` /
`apt install patchelf`; it edits ARM ELF files fine from any host arch). Without it
the patch stops with a message. A patchelf on another machine can be used by setting
`RCD330_PATCHELF_SSH=<ssh host>` (the file is copied there and back with `scp`). The plain
`--tuner` / `--media` options need only Python 3.

The options that need `patchelf` (`--ffmpeg-media`, `--album-art`, `--homebrew`) are not
usable on native Windows, which has no `patchelf` build; the plain options build there
with only Python 3 needed. The wizard and the fetch/build scripts need bash, so they are
not usable on native Windows either (WSL: not tested).

`--ap-ver` must differ from what is installed on the unit. `--sw-ver` (up to 8
letters/digits/`-`; keep the package filename at 100 characters or fewer, the unit's
updater refused longer names) changes the "Software" number on the unit's System
information screen (stock `5532`; see `../re-notes/firmware-packages.md`).

**Debug vs end-user builds.** By default `--ffmpeg-media` produces a *debug* build
(`…ffmpeg-dbglog…`): GStreamer and stdout/stderr logs for `media_player`, `opt/hmi`
and `opt/media` are written to `/tmp/gst_logs` and copied to any inserted USB
stick (never the SD slot, see `../re-notes/media-decode-debugging.md`) — the build to use when something fails in the car. Add `--no-debug-logs` for an
*end-user* build (`…ffmpeg…`): same playback fixes, no logging, no log-copy loop,
and `opt/hmi` stays byte-identical to stock unless `--rds-below` is given (`opt/media` gets only its byte
patches). The switch inside the shim is the marker file
`/opt/lib/media_fixes.debug`. Give the two builds different `--ap-ver` values,
since the unit refuses to install the version it already has.

Add `--rds-below` to show the RDS station name under the frequency on the radio
page instead of replacing it (`../re-notes/rds-pipeline.md`).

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
  for the `opt/pss` crash (see [`../re-notes/emulator-harness.md`](../re-notes/emulator-harness.md);
  upstream fixed the crash itself differently in `cc82dfa`, but the fork has not been
  merged with that commit). The fork is not vendored or added as a submodule here: this
  page is the reference. All emulator results up to release v0.1.1 were produced on fork
  commit `27eb163` (`git checkout 27eb163` to reproduce them exactly); `RCD330_FW` points
  the scripts at a checkout elsewhere.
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
  tunes simulated RDS stations (used for `--rds-below`, see `../re-notes/rds-pipeline.md`).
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
  `../re-notes/enumeration-gate.md` for why.

**Reading a run.** One `media_player` process per track; its pid is the second
column of the GStreamer lines. Useful greps on `serial.clean`:
`ERROR_TYPE_RET` (the HMI was told playback failed), `creating element`
(which demuxer/decoder was chosen), `element link error`, `Got an error`
(pre-scan failure), `Buffer created` (ffmpeg decoder producing audio).

**Known emulator limits.** No audio device (hence `--fakesink`, which is not
clock-paced: a track "plays" in a few seconds, so this proves the decode chain,
not real-time behaviour). The vendor decoder `beepdec` has no pads because
`/usr/share/beep_registry.arm12.cf` is not in the firmware tar
(`../re-notes/wma-opensource-fix.md`). SD images must be a power-of-two size
(`make_sd.sh` handles it). The emulated kernel occasionally oopses in
`disp_work_func`; rerun.

## Test media used so far

Not redistributable, so described rather than shipped: ~60 s clips of one
track transcoded with ffmpeg to MP3, AAC-in-M4A, ALAC-in-M4A, Ogg Vorbis, WMA
v2 (`-vn`: without it ffmpeg turns cover art into a video stream, which the
player's audio-only path rejects), FLAC and WAV, 16-bit 44.1 kHz stereo.

A general reference of the unit's live runtime environment (kernel, board, flash
layout, framebuffers, input devices, `/opt` inventory, running processes, interrupts,
and the dev/RE tools present on the unit) is in
[`../re-notes/unit-runtime-reference.md`](../re-notes/unit-runtime-reference.md).

## Homebrew launcher (`--homebrew`; emulator-tested only)

See [`homebrew-launcher.md`](homebrew-launcher.md); the image viewer's JPEG decode path
is in [`../re-notes/image-viewer-jpeg.md`](../re-notes/image-viewer-jpeg.md).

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
  `../re-notes/image-viewer-jpeg.md`.
- `build.sh` writes `extracted/homebrew/libhb_tap.so` (glibc 2.13 target, same flags as
  `tools/build_shim.sh`) and `extracted/homebrew/hb_launcher` (static, `arm-linux-musleabi`).
  It needs no firmware: the UI font is read from the unit at run time.
- `--homebrew` (needs `--full`) takes those two files and `tools/homebrew/hb_envdump.sh`,
  adds them plus the notices in `tools/licenses/homebrew/` to the package, adds the
  `DT_NEEDED` entry to `opt/hmi` and two lines to `opt/launch.sh`. Tag in the file name:
  `HB`.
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
  [`libretro-emulators.md`](libretro-emulators.md).

## Album art (`--album-art`; emulator-tested only)

See [`../re-notes/album-art.md`](../re-notes/album-art.md). Independent of `--homebrew`;
both can be given.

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
  `opt/hmi`. Tag in the file name: `Art` (before `HB`).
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

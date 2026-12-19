# rcd330-noname-mods

Patches and add-ons for the VW RCD330 "Noname" head unit (Visteon design, i.MX6, 6.5 inch).

The repository contains a patcher script and the source of the components it adds. It contains no VW firmware. The patcher reads a stock update file supplied by the user and writes a new update file; the stock file is not modified.

## Patches

| Option | Effect |
|---|---|
| `--media --ffmpeg-media` | FLAC, ALAC, M4A/AAC, OGG and WAV playback from SD and USB |
| `--tuner` | North American radio band plan: FM 87.7-107.9 MHz in 0.2 MHz steps, AM 530-1710 kHz in 10 kHz steps (details below) |
| `--font` | Korean and other CJK text in track tags (requires the Korea font patch package) |
| `--rds-below` | RDS station name on a separate line below the frequency |
| `--album-art` | Cover art on the media page, from the file or from a `folder.jpg` / `cover.jpg` next to it |
| `--homebrew` | Launcher opened with a key chord: image viewer, file browser, system information |
| `--sw-ver` | Software number shown on the unit: a label, or `+` for the input's number plus one with an optional suffix (`+NA`: 5532 becomes 5533NA, 5624 becomes 5625NA) |
| `--sw-build` | Appends the last number of `AP_VER` to the software number shown on the unit (`5533NA.46`). At most 10 characters in all. Emulator only so far. |
| `--no-pause-mute` | Pause no longer mutes and volume 0 no longer pauses (on-screen pause, Bluetooth phone reporting "paused"). Emulator only so far, for the on-screen pause; see `re-notes/mute-and-pause.md`. |

![album art](docs/img/album-art.jpg)

![launcher](docs/img/homebrew-launcher.jpg)

### North American band plan (`--tuner`)

The band plan is a table inside the radio controller image (`vipImage.bin`), selected by a region index. The patch forces the index to the North American entry and recomputes the two checksums of the image. No other part of the image is changed. Without `--tuner` the image is left byte-identical to stock.

| | Stock | With `--tuner` |
|---|---|---|
| FM range | 87.0 - 108.0 MHz | 87.7 - 107.9 MHz |
| FM step | 0.1 MHz | 0.2 MHz (odd tenths: 87.7, 87.9, ... 107.9) |
| FM channels | 211 | 102 |
| AM range | 531 - 1602 kHz | 530 - 1710 kHz |
| AM step | 9 kHz | 10 kHz |
| AM channels | 120 | 119 |

The values were measured in the emulator, which runs the real controller image, by turning the tuning knob one full lap round each band and logging every frequency reported. Both builds of release v0.1.0 were measured this way: 5.9.9.41 (with `--tuner`) and 5.9.9.42 (without). The North American plan was also confirmed on the unit with earlier builds. Details are in [re-notes/vip-tuner-bandplan.md](re-notes/vip-tuner-bandplan.md).

The patch is intended for a vehicle used in North America. In other regions the stock plan is the correct one and `--tuner` is to be omitted.

## Status

Developed against stock 5532 (VW PQ ROW) and tested on one unit. The patcher verifies the exact bytes it is about to change and stops if the firmware is a different build.

Confirmed on the unit: the media formats, the band plan, the font, the RDS line, album art, and the launcher with its menu, image viewer, file browser (SD and USB) and reports. The launcher is drawn on the display's overlay plane, which removed the flicker seen in earlier builds when the stock UI redrew beneath it. WMA plays on the unit. A WMA file whose cover art is stored as a video stream (as ffmpeg writes it) is skipped; details are in `re-notes/wma-opensource-fix.md`.

The two libraries that are stripped of debug data since release v0.1.0 are confirmed on the unit as well (build 5.9.9.43).

In development, not part of a release: a media test in the launcher, as groundwork for a video player. On the unit (build 5.9.9.44) the hardware decoder plays H.264 (Main and High profile, 480p) from raw byte-stream files and AVI, and MPEG-4 and MJPEG from MP4/MOV, at the full frame rate with sound, according to the pipeline logs; what the screen showed is not yet recorded. H.264 inside MP4 is refused by the decoder in its MP4 layout, so the launcher converts it to a byte stream itself (`tools/homebrew/hb_mp4.h`); that route is checked on a PC and in the emulator, not yet on the unit (`docs/homebrew-launcher.md`, "Media test").

Each document in `docs/` states what was confirmed on hardware, what ran only in the emulator, and what remains a hypothesis.

## Warning

Flashing firmware can brick the unit. The band plan patch changes the image of the radio controller, which also handles power and CAN. The stock update file must be kept so that it can be flashed back, and flashing on a weak battery is to be avoided. The project is not affiliated with or endorsed by Volkswagen or Visteon. Use is at the user's own risk.

## Requirements

### Build host

| Item | Requirement |
|---|---|
| Operating system | Linux (x86-64 or ARM64) or macOS. The fetch and build scripts are bash scripts. |
| Python | 3.8 or later, standard library only |
| Disk space | About 450 MB for the stock file and the output, plus about 420 MB if zig is fetched |
| Network | Required only when building from a clone (downloads listed below) |

### Tested hosts

| Host | Full build from a clone | Build from the release zip | `patchelf` |
|---|---|---|---|
| Kubuntu 26.04, x86-64 | tested | tested | 0.18.0 |
| Debian 13, x86-64 | not tested | tested | 0.18.0 |
| Debian 13, ARM64 | add-on compilation only | tested | 0.18.0 |
| Fedora 45, x86-64 | not tested | tested | 0.19.3 |
| macOS 27, Apple silicon (Homebrew) | not tested | tested | 0.19.3 |

A full build fetches the inputs, compiles the add-ons and runs the patcher. A build from the release zip runs the patcher on the add-ons shipped in the zip.

Native Windows: `tools/rcd330_patcher.py` alone, with Python 3 and no other tools, was tested on Windows 11 (Python 3.13, release zip v0.1.2) for `--tuner`, `--media`, `--font` and `--rds-below`; the package is identical to the one built on Linux. The patches that need `patchelf` (`--ffmpeg-media`, `--album-art`, `--homebrew`), the wizard and the build scripts are not available on native Windows. WSL is expected to work for those and has not been tested.

### Tools

| Tool | Release zip | Clone | Used for |
|---|---|---|---|
| `python3` | required | required | patcher and wizard |
| `patchelf` | required | required | `--ffmpeg-media`, `--album-art`, `--homebrew` |
| `bash`, `curl`, `tar`, `xz`, `sha256sum` | not needed | required | fetch and build scripts |
| `ar` (binutils) | not needed | required | unpacking the Debian packages |
| `zig` 0.17.1 | not needed | required | building the add-ons; fetched by `tools/fetch_zig.sh` or the wizard if absent |

Package names: `patchelf` and `binutils` on Debian, Ubuntu and Fedora; `patchelf` in Homebrew.

The output depends on the `patchelf` version. With 0.18.0, all hosts produce byte-identical packages, and these are the builds tested on the unit. With 0.19.3, all hosts also agree with each other, but `opt/hmi` and `usr/bin/media_player` have a different file layout (same code and data) than with 0.18.0. A 0.19.3 build was booted in the emulator without problems and has not run on a unit. The patcher prints the version it used. The wizard reports missing tools and the install command for the detected package manager.

### Inputs

| Input | Source |
|---|---|
| Stock update file, e.g. `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar` (about 220 MB) | supplied by the user |
| Korea font patch package `std_plus_pss-6.5inch_Korea_font_patch.tar` (about 8.6 MB), for `--font` only | supplied by the user |
| Three Debian wheezy armel libraries (about 3 MB), for `--ffmpeg-media` | included in the release zip. From a clone: downloaded by the wizard, or manually with `tools/fetch_gst_dropins.sh` |
| `stb_image.h`, `stb_truetype.h`, for building the album art library and the launcher | not needed with the release zip (the add-ons are already built). From a clone: downloaded by the wizard when `--album-art` or `--homebrew` is selected, or manually with `tools/homebrew/fetch_stb.sh` |

Reference files, as used for development and all tests:

| File | Size (bytes) | SHA-256 | MD5 |
|---|---|---|---|
| `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar` | 223361024 | `2f1c0b325b488f6ba2679c69138df8113700b343f84483469b68de915ee7a2d6` | `9abf91b22d47f34d7b6d22740a21c57e` |
| `std_plus_pss-6.5inch_Korea_font_patch.tar` | 8612864 | `9d8c8b2888ab0726dfef971a9a4cdb859524ed43bb8653da0acc9547f3ff8a02` | `c15cc34fa27e528a1d0adb003060f761` |

The font package contains three fonts, `FZHT_GB18030.ttf`, `VWThesis MQB Light.ttf` and `VWThesis MQB Regular.ttf`; `--font` installs all `.ttf` files found in the package given.

The hashes are for reference. The patcher does not require them: it verifies the bytes of the components it changes (`vipImage.bin`, `opt/media`, `opt/hmi`), so a stock package of the same build with a different archive hash is accepted. The wizard reports whether a file matches the reference.

The wizard lists every download it is about to make and asks for confirmation once. No fetch script has to be run by hand when the wizard is used. All downloads are pinned by SHA-256. The Debian packages are fetched from archive.debian.org, then snapshot.debian.org, then the `third-party-debian-1` release of this repository, which also holds the matching source packages.

### Prebuilt binaries

The release zip ships a few already-built ARM binaries so a build needs only Python 3 and `patchelf`: the media/album-art/key-tap libraries and the launcher and SSH server built from source here, plus three third-party Debian gstreamer libraries. No firmware and no vendor file is ever shipped, and game ROMs/WADs are always user-supplied. Exactly what is shipped, how it was built, and the third-party provenance are listed in [docs/shipped-binaries.md](docs/shipped-binaries.md).

## Building

### From the release zip

The zip on the [releases page](https://github.com/ergosteur/rcd330-noname-mods/releases) contains the scripts and the add-ons already built. After unpacking:

```sh
python3 tools/wizard.py std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar
```

The wizard checks the tools, verifies the stock file, asks which patches to apply and writes the update file to the current directory.

### From a clone

The same command applies. The wizard additionally fetches and builds whatever the selected patches require.

### Manually

Full steps are in [docs/reproducing.md](docs/reproducing.md).

```sh
# media libraries and add-ons (needed only for the options that use them)
tools/fetch_gst_dropins.sh      # three Debian wheezy libraries
tools/fetch_zig.sh              # zig 0.17.1, if zig is not installed
tools/build_shim.sh
tools/homebrew/fetch_stb.sh
tools/homebrew/build.sh
tools/albumart/build.sh

# build an update package from the stock file
python3 tools/rcd330_patcher.py std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar \
    --tuner --media --ffmpeg-media --rds-below --font <Korea_font_patch.tar> \
    --album-art --homebrew --full --no-debug-logs --sw-ver 5533NA --ap-ver 5.9.9.40
```

### Installing

The output file is copied to a FAT32 USB stick with its name unchanged and installed with the unit's software update function.

- The version given with `--ap-ver` must differ from the version installed on the unit.
- The file name must not exceed 100 characters.
- The stock file must be patched in a single run. The patcher rejects a file that has already been patched.

## Layout

| Path | Content |
|---|---|
| `tools/rcd330_patcher.py` | patcher |
| `tools/wizard.py` | interactive wrapper around the patcher and the fetch and build scripts |
| `tools/media_fixes_shim.c` | library loaded into the unit's media player for the format fixes |
| `tools/albumart/` | album art library |
| `tools/homebrew/` | launcher, key tap, environment dump |
| `tools/emu/` | scripts for testing in the rcd330-fw emulator (fork, see Credits) |
| `docs/` | description of each mechanism, with addresses and test results |
| `docs/firmware-reports/` | one report per firmware release: contents, differences from neighbouring releases, published claims checked. Index: [docs/firmware-reports/README.md](docs/firmware-reports/README.md) |

## Credits

The emulator, and much of what is known about this unit, come from [dmaniaa/rcd330-fw](https://github.com/dmaniaa/rcd330-fw).

The emulator scripts in `tools/emu/` expect a checkout of the fork [ergosteur/rcd330-fw](https://github.com/ergosteur/rcd330-fw), by default at `~/github/rcd330-fw` (`RCD330_FW` overrides the path). The fork is upstream plus two things the scripts depend on and upstream does not have:

- `tools/emu_overlay.sh`, which replaces or adds files in the emulator root filesystem. `tools/emu/capture.sh` calls it on every run.
- A fix in `hal_gpio_shim` for a crash of `opt/pss` at boot, submitted upstream as [pull request 3](https://github.com/dmaniaa/rcd330-fw/pull/3). Upstream fixed the crash separately in commit `cc82dfa` (2026-12-16) and the pull request was closed; the fork still carries its own fix.

The patcher, the wizard and the build scripts do not use the emulator.

The add-ons use [stb](https://github.com/nothings/stb) (`stb_image.h`, `stb_truetype.h`), musl libc, and glyphs from IBM Plex Mono as a fallback font. Notices are in `tools/licenses/`.

## Licence

The code in this repository is under the MIT licence, see [LICENSE](LICENSE). The documents describe VW and Visteon software for interoperability. That software belongs to its owners and is not included.

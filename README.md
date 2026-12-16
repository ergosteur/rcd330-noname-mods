# rcd330-noname-mods

Patches and add-ons for the VW RCD330 "Noname" head unit (Visteon design, i.MX6, 6.5 inch).

The repository contains a patcher script and the source of the components it adds. It contains no VW firmware. The patcher reads a stock update file supplied by the user and writes a new update file; the stock file is not modified.

## Patches

| Option | Effect |
|---|---|
| `--media --ffmpeg-media` | FLAC, ALAC, M4A/AAC, OGG and WAV playback from SD and USB |
| `--tuner` | North American radio bands (AM 530-1710 kHz in 10 kHz steps, FM 87.7-107.9 MHz) |
| `--font` | Korean and other CJK text in track tags (requires the Korea font patch package) |
| `--rds-below` | RDS station name on a separate line below the frequency |
| `--album-art` | Cover art on the media page, from the file or from a `folder.jpg` / `cover.jpg` next to it |
| `--homebrew` | Launcher opened with a key chord: image viewer, file browser, system information |
| `--sw-ver` | Software number shown on the unit |

![album art](docs/img/album-art.jpg)

![launcher](docs/img/homebrew-launcher.jpg)

## Status

Developed against stock 5532 (VW PQ ROW) and tested on one unit. The patcher verifies the exact bytes it is about to change and stops if the firmware is a different build.

Confirmed on the unit: the media formats, the band plan, the font, the RDS line, album art, and the launcher menu, viewer and reports. WMA does not play on hardware. The launcher flickers when the stock UI redraws beneath it; the overlay fix for this has run only in the emulator.

Each document in `docs/` states what was confirmed on hardware, what ran only in the emulator, and what remains a hypothesis.

## Warning

Flashing firmware can brick the unit. The band plan patch changes the image of the radio controller, which also handles power and CAN. The stock update file must be kept so that it can be flashed back, and flashing on a weak battery is to be avoided. The project is not affiliated with or endorsed by Volkswagen or Visteon. Use is at the user's own risk.

## Requirements

### Build host

| Item | Requirement |
|---|---|
| Operating system | Linux, x86-64 or ARM64. The fetch and build scripts are bash scripts. |
| Python | 3.8 or later, standard library only |
| Disk space | About 450 MB for the stock file and the output, plus about 420 MB if zig is fetched |
| Network | Required only when building from a clone (downloads listed below) |

Tested: the complete procedure, from the release zip and from a clone, on Kubuntu 26.04 (x86-64); the fetch scripts and the patcher on Fedora 45 (x86-64); the add-on builds on Debian 13 (ARM64). macOS and WSL are expected to work and have pinned zig downloads, but have not been tested. Native Windows is not supported by the wizard or the build scripts. `tools/rcd330_patcher.py` alone uses only the Python standard library and runs on any platform for `--tuner`, `--media`, `--font` and `--rds-below`.

### Tools

| Tool | Release zip | Clone | Used for |
|---|---|---|---|
| `python3` | required | required | patcher and wizard |
| `patchelf` | required | required | `--ffmpeg-media`, `--album-art`, `--homebrew` |
| `bash`, `curl`, `tar`, `xz`, `sha256sum` | not needed | required | fetch and build scripts |
| `ar` (binutils) | not needed | required | unpacking the Debian packages |
| `zig` 0.17.1 | not needed | required | building the add-ons; fetched by `tools/fetch_zig.sh` or the wizard if absent |

Package names: `patchelf` and `binutils` on Debian, Ubuntu and Fedora. The wizard reports missing tools and the install command for the detected package manager.

### Inputs

| Input | Source |
|---|---|
| Stock update file, e.g. `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar` (about 220 MB) | supplied by the user |
| Korea font patch package, for `--font` only | supplied by the user |
| Three Debian wheezy armel libraries (about 3 MB) | in the release zip, or `tools/fetch_gst_dropins.sh` |
| `stb_image.h`, `stb_truetype.h` | `tools/homebrew/fetch_stb.sh`; needed only to build the add-ons |

All downloads are pinned by SHA-256. The Debian packages are fetched from archive.debian.org, then snapshot.debian.org, then the `third-party-debian-1` release of this repository, which also holds the matching source packages.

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
| `tools/emu/` | scripts for testing in the rcd330-fw emulator |
| `docs/` | description of each mechanism, with addresses and test results |

## Credits

The emulator, and much of what is known about this unit, come from [dmaniaa/rcd330-fw](https://github.com/dmaniaa/rcd330-fw). The emulator scripts in `tools/emu/` expect a checkout of that project.

The add-ons use [stb](https://github.com/nothings/stb) (`stb_image.h`, `stb_truetype.h`), musl libc, and glyphs from IBM Plex Mono as a fallback font. Notices are in `tools/licenses/`.

## Licence

The code in this repository is under the MIT licence, see [LICENSE](LICENSE). The documents describe VW and Visteon software for interoperability. That software belongs to its owners and is not included.

# rcd330-noname-mods

Patches and add-ons for the VW RCD330 "Noname" head unit (the Visteon one, i.MX6, 6.5 inch).

This repo has a patcher script and the source for the things it adds. It does not contain any VW firmware. You bring your own stock update file and the patcher writes a new one.

## What it can do

| Option | What you get |
|---|---|
| `--media --ffmpeg-media` | FLAC, ALAC, M4A/AAC, OGG and WAV playback from SD and USB |
| `--tuner` | North American radio bands (AM 530-1710 kHz in 10 kHz steps, FM 87.7-107.9 MHz) |
| `--font` | Korean and other CJK text in track tags (needs the Korea font patch package) |
| `--rds-below` | RDS station name on its own line under the frequency |
| `--album-art` | Cover art on the media page, from the file or from a folder.jpg / cover.jpg next to it |
| `--homebrew` | A small launcher opened with a key chord: image viewer, file browser, system info |
| `--sw-ver` | Changes the software number shown on the unit |

![album art](docs/img/album-art.jpg)

![launcher](docs/img/homebrew-launcher.jpg)

## Status

This was developed against stock 5532 (VW PQ ROW) and tested on one unit. The patcher checks the exact bytes it is about to change and stops if the firmware is a different build.

Working on the unit: the media formats, the band plan, the font, the RDS line, album art, and the launcher's menu, viewer and reports. WMA is broken on hardware. The launcher still flickers when the stock UI redraws under it, and the overlay fix for that has only run in the emulator so far.

Each doc says what was confirmed on hardware, what only ran in the emulator, and what is still a guess.

## Warning

Flashing firmware can brick the unit. The band plan patch changes the image of the radio controller, which also handles power and CAN. Keep your stock update file so you can flash it back, and do not flash on a weak battery. This is not affiliated with or endorsed by Volkswagen or Visteon, and you use it at your own risk.

## Quick start

You need Python 3, `patchelf`, `curl` and `ar` (binutils). Linux, macOS or WSL. The add-ons are built with `zig`, which the wizard or `tools/fetch_zig.sh` can download into the project folder.

The easiest way is the zip from the [releases page](https://github.com/ergosteur/rcd330-noname-mods/releases). It has the add-ons already built, so you only need Python 3 and `patchelf`. Unzip it and run the wizard as below.

From a clone, the wizard does the same and builds the add-ons first. It checks your tools, looks at your stock file, asks which patches you want, fetches and builds what they need, and writes the update file:

```sh
python3 tools/wizard.py std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar
```

The same thing by hand, with full steps in [docs/reproducing.md](docs/reproducing.md):

```sh
# media libraries and add-ons (only needed for the options that use them)
tools/fetch_gst_dropins.sh      # three Debian wheezy libraries, checked by SHA-256
tools/fetch_zig.sh              # zig 0.17.1, if you do not have zig
tools/build_shim.sh
tools/homebrew/fetch_stb.sh
tools/homebrew/build.sh
tools/albumart/build.sh

# build an update package from your stock file
python3 tools/rcd330_patcher.py std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar \
    --tuner --media --ffmpeg-media --rds-below --font <Korea_font_patch.tar> \
    --album-art --homebrew --full --no-debug-logs --sw-ver 5533NA --ap-ver 5.9.9.40
```

Copy the output file to a USB stick and install it with the unit's normal software update. The version given with `--ap-ver` has to differ from what is on the unit, and the file name has to stay at 100 characters or fewer.

Always patch the stock file in one run. The patcher refuses a file that was already patched.

## Layout

| Path | What |
|---|---|
| `tools/rcd330_patcher.py` | the patcher |
| `tools/media_fixes_shim.c` | library loaded into the unit's media player for the format fixes |
| `tools/albumart/` | album art library |
| `tools/homebrew/` | launcher, key tap, environment dump |
| `tools/emu/` | scripts for testing in the emulator from rcd330-fw |
| `docs/` | how each thing works, with addresses and test results |

## Credits

The emulator, and a lot of what is known about this unit, come from [dmaniaa/rcd330-fw](https://github.com/dmaniaa/rcd330-fw). The emulator scripts here expect a checkout of that project.

The add-ons use [stb](https://github.com/nothings/stb) (`stb_image.h`, `stb_truetype.h`), musl libc, and glyphs from IBM Plex Mono as a fallback font. Notices are in `tools/licenses/`.

## Licence

MIT for the code in this repo, see [LICENSE](LICENSE). The docs describe VW and Visteon software for interoperability. That software belongs to its owners and is not included here.

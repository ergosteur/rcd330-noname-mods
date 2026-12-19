# RCD330 firmware patcher

`rcd330_patcher.py` reads a stock RCD330 "Noname" `std_plus_pss` firmware update `.tar`
and writes a new, flashable update package with the selected patches applied. The stock
file is supplied by the user and is not modified. No Volkswagen firmware is included in
the repository: the patcher contains only byte offsets and values, the packaging logic
and the source of the added components.

`wizard.py` is an interactive wrapper that checks the tools, verifies the stock file,
asks which patches to apply, fetches and builds what they require and runs the patcher:

```sh
python3 tools/wizard.py STOCK.tar
```

Setting up a build host, the build inputs and the emulator tests are described in
[`docs/reproducing.md`](../docs/reproducing.md).

## Options

| Option | Effect | Package | Additional tools |
|---|---|---|---|
| `--tuner` | North American band plan in the radio controller image (table below) | minimal or full | none |
| `--media` | audio-format mask and M4A enumeration fix in `opt/media` | minimal or full | none |
| `--font TAR` | Korean/CJK glyph fonts from the font patch package | minimal or full | none |
| `--ffmpeg-media` | M4A (AAC, ALAC), OGG, FLAC and WAV playback through the FFmpeg decode path; used together with `--media` | full | `patchelf`, built inputs |
| `--no-debug-logs` | with `--ffmpeg-media`: end-user build without playback logging to USB | full | |
| `--rds-below` | RDS station name on the line below the frequency | full | none |
| `--album-art` | cover art on the media page | full | `patchelf`, built inputs |
| `--homebrew` | launcher opened with a key chord | full | `patchelf`, built inputs |
| `--full` | package the whole input with the patched components replaced; without it only the patched components are packaged (`_min` in the file name) | | |
| `--sw-ver LABEL` | software number shown on the System information screen (the input's own number: 5532, 5624, ...); up to 8 letters, digits or `-`. `+` stands for the input's number plus one, with an optional suffix: `+NA` gives 5533NA on 5532 and 5625NA on 5624 | | |
| `--sw-build` | appends `.NN`, the last number of `AP_VER`, to that label (`5533NA` with `AP_VER 5.9.9.46` shows as `5533NA.46`), so the build can be read on the unit; at most 10 characters in all (what the screen shows); the file name keeps the plain label |
| `--no-pause-mute` | with `--full`: pause no longer mutes (on-screen pause; a Bluetooth phone reporting "paused", which otherwise silences the phone's other apps) and volume 0 no longer pauses; edits `opt/hmi` and `opt/bt` (`re-notes/mute-and-pause.md`); tag `NoPM` |
| `--net-shell` | with `--homebrew`: adds an SSH server (dropbear, keys only) and a script that loads the firmware's USB Ethernet driver (`opt/asix.ko`, AX88772 adapters), started from the launcher's Network entry and only when a drive has `homebrew/net/authorized_keys`; gives root access to holders of such a key, meant for test sessions (`docs/usb-ethernet-remote-shell.md`); build inputs from `tools/net/`; tag `Net`; not tried on a unit |
| `--ap-ver X.X.X.X` | version stamped into the package; default is the stock version plus one | | |
| `-o FILE` | output path; default is a name derived from the input and the options | | |
| `--force` | patch despite a byte or size mismatch; unsupported | | |

"Built inputs" are the libraries produced by the fetch and build scripts
(`fetch_gst_dropins.sh`, `build_shim.sh`, `homebrew/build.sh`, `albumart/build.sh`) or
contained in the release zip.

## Band plan with and without `--tuner`

| | Stock | With `--tuner` |
|---|---|---|
| FM range | 87.0 - 108.0 MHz | 87.7 - 107.9 MHz |
| FM step | 0.1 MHz | 0.2 MHz (odd tenths: 87.7, 87.9, ... 107.9) |
| FM channels | 211 | 102 |
| AM range | 531 - 1602 kHz | 530 - 1710 kHz |
| AM step | 9 kHz | 10 kHz |
| AM channels | 120 | 119 |

The patch forces the region index of the radio controller (Renesas RH850, "VIP") to the
North American entry and recomputes the two image checksums that the firmware and the
updater verify. The values were measured in the emulator on the real controller image,
one full lap of the tuning knob per band (`re-notes/vip-tuner-bandplan.md`, section 8). The
North American plan was also confirmed on the unit. Without `--tuner` the controller
image is byte-identical to stock.

## Requirements

`--tuner`, `--media`, `--font` and `--rds-below` need Python 3 with the standard library
only and run on Linux, macOS and Windows.

`--ffmpeg-media`, `--album-art` and `--homebrew` additionally call `patchelf` and need
the built inputs. The fetch and build scripts are bash scripts (Linux, macOS, WSL). The
complete list is in the repository README.

The builds tested on the unit were made with `patchelf` 0.18.0. Other versions produce
the same code and data in a different file layout; the patcher prints the version used.

## Examples

```sh
# band plan only, minimal package (only the radio controller is flashed)
python3 rcd330_patcher.py STOCK.tar --tuner

# media format mask only, minimal package (only opt/media is flashed)
python3 rcd330_patcher.py STOCK.tar --media

# all patches, full package, end-user build
python3 rcd330_patcher.py STOCK.tar --tuner --media --ffmpeg-media --rds-below \
    --font Korea_font_patch.tar --album-art --homebrew --full --no-debug-logs \
    --sw-ver 5533NA --ap-ver 5.9.9.41
```

## Package comparison

`tools/compare_packages.py A.tar B.tar [--diff NAME] [--list-meta]` compares two update
packages member by member: regular files by the SHA-256 of their contents, symbolic links
by target, and metadata (permissions, owner, modification time) separately. It needs only
Python 3. The firmware version reports in `docs/firmware-reports/` are based on it.

## Compatibility

The patches target the radio controller image with md5 `6ab4e48a9f6d` (firmware builds
5516, 5518, 5532, auto210, 5624) and `opt/media` with md5 `e6c64a5bc21e` (5532, 5624).
The patcher verifies the exact bytes it is about to change and stops on any mismatch
(different build, or a file that has already been patched) unless `--force` is given.
The stock file must be patched in a single run. The build of a unit is shown on its
System information screen.

## Safety and recovery

- Flashing firmware can brick the unit. The stock `.tar` must be kept so that it can be
  flashed back.
- The `--tuner` patch reflashes the radio controller, which also handles power, CAN and
  the watchdog. Its flash loader rewrites only the application region, not itself or the
  boot manager, and runs from RAM, so a rejected flash can be repeated. The risk is that
  of a normal controller update. Flashing requires stable power.
- The other patches change only software on the application processor.
- The updater requires the package version to differ from the installed version
  (`--ap-ver`).
- The package file name must not exceed 100 characters.

## Flashing

The generated `.tar` is copied to a FAT32 USB stick with its name unchanged and installed
with the unit's software update function. The unit validates the package (`PACK_TYPE`,
`AP_VER` and the controller image checksum), reboots into update mode, flashes and
reboots.

## Licence and disclaimer

The code is under the MIT licence (`LICENSE` in the repository root). The work is reverse
engineering for interoperability on hardware owned by the user. It is outside the
vendor's terms and comes with no warranty. The derivation of each patch is documented in
`docs/`.

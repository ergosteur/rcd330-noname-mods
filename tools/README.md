# RCD330 firmware patcher

`rcd330_patcher.py` turns a **stock** RCD330 "Noname" `std_plus_pss` firmware
update `.tar` (which **you supply**) into a flashable package with either or both
of these mods:

- **`--tuner`** — North America AM/FM band plan: **AM 530–1710 kHz / 10 kHz steps**,
  **FM 87.7–107.9 MHz**, instead of the EU/ROW plan. (Patches the Renesas RH850 VIP
  firmware to force its region index to North America, and recomputes the image
  checksums the firmware and the updater verify.)
- **`--media`** — enable **FLAC, WAV, M4A, MP4** (plus APE/WavPack) playback in
  addition to the stock MP3/AAC/OGG/WMA. (Patches `opt/media`'s audio-format mask.)

> **No Volkswagen firmware is included in this repository.** The patcher contains
> only the patch *facts* (byte offsets/values) and the packaging logic. You must
> provide your own stock image, e.g. `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar`.

> Setting up on a new machine (fetching the build inputs for `--ffmpeg-media`, building
> the shim, running the emulator tests): see [`docs/reproducing.md`](../docs/reproducing.md).

## Requirements

**Python 3, standard library only — no dependencies, nothing to compile.** Runs
unchanged on **Windows, macOS, and Linux** (uses only `tarfile`/`struct`/`hashlib`/
`argparse`; no shell-outs, no OS-specific calls; output files are written with Unix
line endings regardless of host). On Windows: `py rcd330_patcher.py …`.

### Why a Python script and not an IPS/BPS/bsdiff patch?

Those tools apply a byte-diff to a **single file**. The thing you flash here is not
a patched file — it's an assembled **update package**: a `.tar` containing
`config.txt`, `opt/stdplus.ini` (with a bumped `AP_VER`), update scripts, the right
update flags, *and* the VIP image's two checksums recomputed from the patched
bytes. A generic patcher does none of that assembly, so you'd still need a script on
top of it. This one portable script does the whole job.

## Usage

If you would rather answer questions than read options, run the wizard. It checks
your tools, inspects the stock file, asks which patches to add, fetches and builds what
they need and runs the patcher for you (Linux, macOS or WSL):

```sh
python3 wizard.py STOCK.tar
```

The patcher itself:

```sh
# NA band plan only, minimal package (flashes just the VIP):
python3 rcd330_patcher.py STOCK.tar --tuner

# Media formats only, minimal package (flashes just opt/media — lowest risk):
python3 rcd330_patcher.py STOCK.tar --media

# Both, surgical (VIP + opt/media, nothing else):
python3 rcd330_patcher.py STOCK.tar --tuner --media

# Both, as a FULL reflash package (also rewrites kernel/u-boot/HMI/BT):
python3 rcd330_patcher.py STOCK.tar --tuner --media --full -o out.tar

# Pick the stamped version (must differ from what's installed on your unit):
python3 rcd330_patcher.py STOCK.tar --media --ap-ver 5.9.9.8
```

- **`--ffmpeg-media`** (needs `--full`): M4A (AAC and ALAC), OGG, WAV and WMA
  playback fixes; see `docs/`. Produces a debug build that logs to a USB stick;
  add **`--no-debug-logs`** for an end-user build with the same fixes and no logging.
  **`--rds-below`** keeps the frequency on the radio page and puts the RDS station
- `--sw-ver NNNN`: set the 4-digit software number shown on System information (stock 5532). Keep package filenames at 100 characters or fewer.
  name under it.
- **Default = minimal**: the output flashes only the patched component(s).
- **`--full`**: rewraps your whole input package with the patched component(s)
  swapped in.
- Output is auto-named unless you pass `-o`.

## Compatibility

The patches target VIP image md5 `6ab4e48a9f6d` (firmware builds
**5516 / 5518 / 5532 / auto210 / 5624**) and `opt/media` md5 `e6c64a5bc21e`
(**5532 / 5624**). The tool verifies the exact bytes it is about to change and
**refuses on any mismatch** (wrong build, or already patched) unless you pass
`--force`. Check your unit's build in its System Information screen.

## Safety / recovery

- The `--media` patch is userspace-only (software) and low risk.
- The `--tuner` patch reflashes the **VIP** (the power/CAN/watchdog MCU). The VIP
  flash loader only rewrites the application region (never itself or the boot
  manager) and runs from RAM, so a bad/rejected flash is re-flashable — the same
  risk profile as a normal factory VIP update. Still: **flash on stable power**,
  and **keep your stock `.tar`** to reflash if anything looks wrong.
- Flash via the unit's normal USB update procedure. `sysupdate` requires the
  package `AP_VER` to differ from what's installed (the tool bumps it; override
  with `--ap-ver`).

## How to flash

Put the generated `.tar` on a FAT32 USB stick the way the unit expects its update
packages, insert it, and start the update from the unit. It validates the package
(`PACK_TYPE`, `AP_VER`, and the VIP image checksum), reboots into update mode,
flashes, and reboots.

## License / disclaimer

The patcher code is MIT-licensed (see the SPDX header in `rcd330_patcher.py`); add
a `LICENSE` file when you publish. This is reverse engineering for interoperability
and personal use on hardware you own; it is outside the vendor's terms and comes
with **no warranty**. Full reverse-engineering write-up (how the patches were
derived) is in the project `docs/`.

# Libretro emulator host (NES, Game Boy, SNES, GBA)

Status (2026-12-19): **a minimal libretro frontend runs on the unit as a homebrew app.**
Game Boy / Game Boy Color via the Gambatte core, NES / Famicom via the FCEUmm core,
SNES / Super Famicom via the snes9x2005 core, and Game Boy Advance via the gpSP core.
One host source, `tools/homebrew/apps/libretro/rcd330_libretro.c`, is core-agnostic and is linked once
per core into a separate static ARM homebrew app (`gb`, `nes`, `snes`, `gba`), each run
from a drive through the launcher's Apps menu with no reflash. The approach reuses DOOM's
platform work: the `fb1` overlay plane,
`aplay` audio, keypad + touch input, and the PHONE+SETUP home chord to exit. No RetroArch
frontend is involved. Super Mario Land was confirmed booting and running at full speed on
the unit (first run).

Related: [`homebrew-launcher.md`](homebrew-launcher.md) (the overlay plane, audio-output
map, keypad codes and the chord), [`running-homebrew-apps.md`](running-homebrew-apps.md)
(the app loader, the drive directory layout and the home chord), and
`tools/homebrew/apps/doom/doomgeneric_rcd330.c` (the shared framebuffer/audio/input platform approach,
see `homebrew-launcher.md` "Build 5.9.9.50" and the DOOM overlay notes).

## Summary

A libretro frontend ("host") is the program that loads a libretro core (the emulator,
shipped as a library), feeds it a ROM, drives it one frame at a time, and presents the
core's video, audio and input. This project ships its own tiny host rather than RetroArch.
The host is codec-agnostic libretro glue; the emulation is entirely in the core. Four cores
are built: **Gambatte** (Game Boy / Game Boy Color), **FCEUmm** (NES / Famicom),
**snes9x2005** (SNES / Super Famicom — the lightweight SNES core, with DSP-1 included for
Super Mario Kart) and **gpSP** (Game Boy Advance — an ARM-dynarec core). The one host source is statically
linked against each core in turn, producing four standalone apps named `gb`, `nes`, `snes`
and `gba`.

## Host architecture (`tools/homebrew/apps/libretro/rcd330_libretro.c`)

Confirmed from the committed source (commit 7723527, with the SNES/GBA cores and the
touch action buttons added in commit 8a63168).

- **libretro callback layer.** The host implements the libretro callbacks the cores
  require:
  - `environ_cb` handles `RETRO_ENVIRONMENT_SET_PIXEL_FORMAT`, `GET_CAN_DUPE`,
    `GET_SYSTEM_DIRECTORY` / `GET_SAVE_DIRECTORY` (both resolved to `HB_APPDIR`),
    `GET_LOG_INTERFACE`, and accepts the core-options / variables / geometry environment
    calls; it returns false for every other call.
  - `video_refresh_cb`, `audio_sample_cb` / `audio_sample_batch_cb`, `input_poll_cb` and
    `input_state_cb` are the per-frame video, audio and input hooks.
  - `retro_load_game` takes the ROM already loaded into memory; the main loop calls
    `retro_run()` once per frame.
- **Video: the `fb1` overlay plane.** The host draws to the `fb1` OVERLAY plane (`DISP3
  FG`, 800x480 32 bpp), made the opaque top plane with the same MXCFB global-alpha
  machinery the launcher and DOOM use (`tools/homebrew/apps/doom/doomgeneric_rcd330.c`,
  `homebrew-launcher.md` "Overlay plane"). Each core frame is integer-scaled (nearest
  neighbour, the largest integer factor that fits 800x480) and centred, converting the
  core's pixel format to the plane. The supported core formats are XRGB8888, RGB565 and
  0RGB1555 (the host's default is `RETRO_PIXEL_FORMAT_0RGB1555` until the core sets one).
  Native core resolutions: Game Boy / Game Boy Color 160x144, NES 256x240, SNES 256x224,
  Game Boy Advance 240x160.
- **Audio: piped to `aplay`.** The host pipes S16 stereo at the core's
  `av_info.timing.sample_rate` to `aplay`. Blocking writes through a small pipe and buffer
  pace the emulator to real time (a frame-time cap is the backup pacing). The output
  device defaults to `plughw:0,2` (the stock media path; see `homebrew-launcher.md` audio
  map) and is overridable with `$HB_RETRO_ADEV`.
- **Input.** Both event devices are grabbed exclusively (`EVIOCGRAB` on the touchscreen
  and `/dev/event0`), so hmi does not also act on the events; the kernel drops the grabs
  when the process exits. SNES has more buttons (B/Y/A/X/L/R/Start/Select) than the six
  keypad keys can hold, so the control scheme spreads across the keypad and touch buttons
  in the screen's right margin (the emulated frame does not fill 800x480). The map is:
  - **Touch, lower-left:** a D-pad drawn on screen.
  - **Keypad:** APP = A, PHONE = B, TUNE = Y, MEDIA = Start, RADIO = Select. SETUP is
    reserved for the exit chord.
  - **Touch, right margin:** colour-coded buttons (no font) — X = purple, Y = green,
    L = blue, R = orange, top to bottom — dim when up and full colour when pressed. These
    cover the extra SNES buttons and GBA's L/R. The touchscreen is single-touch, so a
    right-margin button cannot be held at the same time as the touch D-pad; the
    hold-while-moving buttons (A/B/Y) are therefore on the physical keypad.

  `input_state_cb` returns the joypad button bitmask.
- **Exit.** PHONE+SETUP held together for about 0.7 s (the universal home chord; see
  `running-homebrew-apps.md`).
- **Battery saves.** `RETRO_MEMORY_SAVE_RAM` is read from `<rom>.srm` beside the ROM at
  start and written back on exit and in the crash / exit handlers, so SRAM titles (Pokemon
  and other battery-backed games) keep progress.

## Building

Confirmed. The cores are not in git (`extracted/libretro/` is gitignored; ROMs and saves
are never in git). A fresh clone reproduces the apps with three scripts under
`tools/homebrew/apps/libretro/`:

1. **`fetch_cores.sh`** — clones the four cores pinned to commits (the commit hash is the
   integrity pin): Gambatte at `c0d68b5558324305da54bd5d1a31af66c4b0bf5a`, FCEUmm at
   `fb919fb6fa881aaa6279b765d480220579e5c606`, snes9x2005 at
   `a79dfe9047e7fec58808aefe48ad2bf499c7af11`, and gpSP at
   `6d362f608b1ea758062c8a0720f921946229ecf6`.
2. **`build_cores.sh`** — cross-builds each core into a static ARM archive with the same
   toolchain as the launcher: `zig cc` / `zig c++`, `-target arm-linux-musleabi
   -mcpu=cortex_a9 -mfloat-abi=soft`, `make ... STATIC_LINKING=1`. gpSP is built with the
   extra make vars `platform=unix CPU_ARCH=arm HAVE_DYNAREC=1` to force the 32-bit ARM
   dynarec: the build host is x86-64, and gpSP otherwise auto-detects the build host's
   architecture and selects the wrong dynarec.
3. **`build.sh`** — links the host against each core archive with `zig c++` (the cores are
   C++ (Gambatte) / C (the others), so the final link uses `zig c++` to pull in static
   libc++). Output: `extracted/libretro/gb`, `.../nes`, `.../snes` and `.../gba` (the app
   ELFs, static `arm-linux-musleabi`, soft-float).

### `STATIC_LINKING=1` archives into a `.so` name and omits the libretro-common helpers

Confirmed, and load-bearing for the build. `STATIC_LINKING=1` makes the libretro Makefile
archive the core's objects into an `ar` archive that is **named `*.so`**. The linker only
treats such a file as a static archive under `-static` when it ends in `.a`, so `build.sh`
copies it to a `.a` name before the link.

More importantly, `STATIC_LINKING=1` also **omits the libretro-common helper objects** that
a full RetroArch build would supply. The missing objects are:

```
file/file_path            file/file_path_io
streams/file_stream       streams/file_stream_transforms
string/stdstring          compat/compat_strl
compat/compat_snprintf    compat/compat_posix_string
compat/compat_strcasestr  compat/fopen_utf8
encodings/encoding_utf    time/rtime
vfs/vfs_implementation
```

Without them the host link fails with undefined symbols (`fill_pathname_*`, `filestream_*`,
`string_*`, `strlcat_retro__`, ...). `build_cores.sh` therefore compiles exactly those
sources from each core's own `libretro-common` directory and adds the resulting objects to
the core archive, so the host link resolves cleanly.

The exact helper set differs per core:

- **Gambatte** and **FCEUmm** use the same STD list shown above.
- **snes9x2005** bundles its own helpers and needs none added.
- **gpSP** likewise bundles its own helpers (and a built-in BIOS), so none are added — the
  same as snes9x2005.

## Running

Confirmed. The apps run from a drive with no reflash, via the launcher's Apps menu (see
[`running-homebrew-apps.md`](running-homebrew-apps.md) for the app loader and the home
chord). Each app is a directory under `homebrew/apps/<game>/` on a drive holding:

- `app` — the `gb` or `nes` binary,
- the ROM file,
- `app.ini` with `name=` and `args=rom.<ext>`.

`app.ini`'s `args=` line is space-split into `argv`, so the ROM is renamed without spaces.
One `gb` binary plays both `.gb` and `.gbc`; `nes` plays `.nes`; `snes` plays `.sfc` /
`.smc`; `gba` plays `.gba`. Because the loader sets the working directory and `HB_APPDIR`
to the app directory, saves (`<rom>.srm`) land next to the ROM on the drive.

**Confirmed on the unit (2026-12-19):** Super Mario Land booted and ran at full speed on
the first run.

**Performance.** SNES and GBA are much heavier on the unit's 792 MHz Cortex-A9 than NES and
Game Boy. GBA now reaches full speed because gpSP has an **ARM dynarec (JIT)**: it compiles
the GBA's ARM7 code to native host-ARM code at runtime instead of interpreting it, and CPU
emulation — not rendering — is the bottleneck on this core, so an interpreter such as vba-next
could not reach full speed even with frameskip. gpSP running full speed on Pokemon Emerald is
confirmed on the unit, so the GBA apps use no frameskip. gpSP trades some emulation accuracy
for speed, so a few games can glitch; vba-next remains a known higher-accuracy (but slower)
alternative if a specific game misbehaves (Pokemon Gen 3, Fire Emblem and Kirby are in gpSP's
well-supported set). SNES (snes9x2005) audio still stutters under heavy on-screen action, and
is handled with the core's own frameskip, driven through the host's core-option mechanism:

- The host backs core options with env vars: a core option `<key>` is overridden by the env
  var `HB_RV_<key>` (set per game in `app.ini` `env=`). `GET_VARIABLE` returns that value, or
  NULL (the core's default) when unset.
- SNES uses snes9x2005's **auto** frameskip, which needs the frontend to report audio-buffer
  occupancy. The host implements `RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK` and,
  each frame, estimates occupancy as frames written minus frames real time has consumed
  (`elapsed x sample_rate`) over the pipe+aplay capacity, calling the core's callback with
  that percentage and an underrun-likely flag (< 25%). The SNES apps ship with
  `env=HB_RV_snes9x_2005_frameskip=auto`. Super Mario Kart (Mode 7 + DSP-1) is the stress case.

## Planned (not yet built)

A Files-browser ROM launcher. The launcher's file browser would learn a filename-extension
-> core-app association (`.gb` / `.gbc` -> `gb`, `.nes` -> `nes`, `.sfc` / `.smc` -> `snes`,
`.gba` -> `gba`) and pass the selected ROM path as the app argument — the host already takes
the ROM as `argv[1]`. With that, a single app per core would serve any ROM with no per-game
app directory. Not yet built.

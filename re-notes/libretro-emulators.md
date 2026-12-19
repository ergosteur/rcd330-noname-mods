# Libretro host — architecture and build notes

Implementation record for the libretro frontend built in `tools/homebrew/apps/libretro/`.
User-facing setup, controls and build/run instructions are in
[`../docs/libretro-emulators.md`](../docs/libretro-emulators.md); this file is the durable
record of how the host is built and why, for anyone changing it.

Confirmed on the unit (2026-12-19): Super Mario Land booted and ran at full speed on the
first run, over `gb`.

## Host architecture (`tools/homebrew/apps/libretro/rcd330_libretro.c`)

Confirmed from the committed source (commit `7723527`, with the SNES/GBA cores and the
touch action buttons added in commit `8a63168`).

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
  `homebrew-launcher.md` "Overlay plane"). Each core frame is integer-scaled
  (nearest neighbour, the largest integer factor that fits 800x480) and centred, converting
  the core's pixel format to the plane. The supported core formats are XRGB8888, RGB565 and
  0RGB1555 (the host's default is `RETRO_PIXEL_FORMAT_0RGB1555` until the core sets one).
  Native core resolutions: Game Boy / Game Boy Color 160x144, NES 256x240, SNES 256x224,
  Game Boy Advance 240x160.
- **Audio: piped to `aplay`.** The host pipes S16 stereo at the core's
  `av_info.timing.sample_rate` to `aplay`. Blocking writes through a small pipe and buffer
  pace the emulator to real time (a frame-time cap is the backup pacing). The output
  device defaults to `plughw:0,2` (the stock media path; see `../docs/homebrew-launcher.md`
  audio map) and is overridable with `$HB_RETRO_ADEV`.
- **Input.** Both event devices are grabbed exclusively (`EVIOCGRAB` on the touchscreen
  and `/dev/event0`), so hmi does not also act on the events; the kernel drops the grabs
  when the process exits. `input_state_cb` returns the joypad button bitmask.
- **Exit.** PHONE+SETUP held together for about 0.7 s (the universal home chord; see
  `../docs/running-homebrew-apps.md`).
- **Battery saves.** `RETRO_MEMORY_SAVE_RAM` is read from `<rom>.srm` beside the ROM at
  start and written back on exit and in the crash / exit handlers, so SRAM titles (Pokemon
  and other battery-backed games) keep progress.

## `STATIC_LINKING=1` archives into a `.so` name and omits the libretro-common helpers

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

- **Gambatte** and **FCEUmm** use the same list shown above.
- **snes9x2005** bundles its own helpers and needs none added.
- **gpSP** likewise bundles its own helpers (and a built-in BIOS), so none are added — the
  same as snes9x2005.

gpSP's extra build flags (`platform=unix CPU_ARCH=arm HAVE_DYNAREC=1` in
`build_cores.sh`) are needed because the build host is x86-64: without them gpSP
auto-detects the build host's architecture and selects the wrong dynarec backend.

## Core-option mechanism

The host backs core options with env vars: a core option `<key>` is overridden by the env
var `HB_RV_<key>` (set per game in `app.ini` `env=`). `GET_VARIABLE` returns that value, or
NULL (the core's default) when unset.

SNES uses snes9x2005's **auto** frameskip, which needs the frontend to report audio-buffer
occupancy. The host implements `RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK` and,
each frame, estimates occupancy as frames written minus frames real time has consumed
(`elapsed x sample_rate`) over the pipe+aplay capacity, calling the core's callback with
that percentage and an underrun-likely flag (< 25%). The SNES apps ship with
`env=HB_RV_snes9x_2005_frameskip=auto`. Super Mario Kart (Mode 7 + DSP-1) is the stress
case for this path.

## Why gpSP (dynarec) instead of an interpreter for GBA

CPU emulation — not rendering — is the GBA core's bottleneck on this unit's 792 MHz
Cortex-A9. An interpreter (e.g. vba-next) could not reach full speed even with frameskip;
gpSP compiles the GBA's ARM7 code to native host-ARM code at runtime (an ARM dynarec/JIT)
instead of interpreting it, and reaches full speed. Confirmed on the unit running Pokemon
Emerald. gpSP trades some emulation accuracy for speed, so a few games can glitch; vba-next
remains a known higher-accuracy (but slower) alternative if a specific game misbehaves.

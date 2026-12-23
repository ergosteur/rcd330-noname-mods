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

## softfp, and a compiler crash on NEON code (2026-12-23)

Host and cores are built with `-mfloat-abi=softfp`: the calling convention of soft float, with
the unit's floating point unit in use. With NEON enabled that way, zig 0.17 crashes in
libretro-common's `rvp8.c` ("Do not know how to split this operator's operand"), a video reader
FCEUmm compiles but does not use. `build_cores.sh` therefore undefines `__ARM_NEON` and
`__ARM_NEON__`, which selects the plain C code. The speed gain has not been measured, and these
builds have not been run on a unit yet.

## Core-option mechanism

The host backs core options with env vars: a core option `<key>` is overridden by the env
var `HB_RV_<key>` (set per game in `app.ini` `env=`). `GET_VARIABLE` returns that value, or
NULL (the core's default) when unset. **Updated 2026-12-21**: the callback itself now
returns `false` (not `true`) when the value is NULL — see "NES crash: `GET_VARIABLE`
returning true with a NULL value" below; the stored/looked-up behavior above is otherwise
unchanged.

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

## USB gamepad input (2026-12-21)

The host auto-detects a connected USB HID gamepad at startup: `detect_gamepad()` scans
`/dev/event2` through `/dev/event15`, opens each, and checks via `EVIOCGBIT(EV_KEY, ...)`
whether its button bitmap includes `BTN_SOUTH` — any gamepad, not a specific model (see
[`usb-gamepad-8bitdo.md`](usb-gamepad-8bitdo.md) for the confirmed event codes this reads,
captured from an 8BitDo Pro 2 but following the kernel's generic gamepad convention). When
found, it is `EVIOCGRAB`'d exclusively and drives every joypad input directly — face
buttons, shoulders, digital triggers, L3/R3, select/start, and the d-pad via the hat axis
(`ABS_HAT0X`/`ABS_HAT0Y`) — replacing the touch D-pad and the keypad's A/B/Start/Select/Y
mapping entirely; the on-screen touch controls stop drawing too. With no gamepad detected,
behavior is unchanged from before (touch D-pad + keypad). The keypad's PHONE+SETUP exit
chord is read and checked unconditionally either way, since it is independent of which
device drives the game. Confirmed on real hardware with the GB core (Gambatte): the
controller drove the game correctly and the on-screen controls disappeared, as designed.

## NES crash: `GET_VARIABLE` returning true with a NULL value

**Confirmed and fixed 2026-12-21.** Every NES ROM crashed immediately (`signal 11`, `ran
for 0 s`) on real hardware — not just a freshly built binary, but an untouched, months-old
one already staged on the drive (`nes-kirby`, `nes-thwaite`, `nes-nova`; confirmed by
`md5sum`, a different file from the one just rebuilt), ruling out anything specific to that
session's own changes. GB (Gambatte) and SNES (snes9x2005) ran fine on the same build.

Root cause, confirmed via the kernel's own fault dump (`print-fatal-signals`) plus Ghidra
disassembly of the crashing function: the fault PC (`0x15ad48`) is inside musl's `strcmp()`
(`ldrb r3, [r12,#0x0]`, reading the first byte of its first argument), called with a NULL
first argument — `r12` (a copy of the original first argument, per the function's own
entry sequence) pointed nowhere mapped. The kernel's dump labels the current `lr` register
value as a return address ("LR is at 0x64"), which is misleading here: this `strcmp()`
reuses `lr` as a scratch register for its second argument's first byte once the original
return address is safely on the stack, so `0x64` is actually `'d'`, the first character of
the string being compared against — not a corrupted return address.

The actual bug: `environ_cb`'s `RETRO_ENVIRONMENT_GET_VARIABLE` case always returned `1`
(true), even when the looked-up env var was unset and `v->value` was left NULL. Per the
libretro environ contract, a frontend returning true is supposed to mean a real value is
present; a well-behaved core can rely on that and `strcmp()` the result without a NULL
check. FCEUmm (the NES core) does exactly that for some core option read very early during
`retro_load_game()`/`retro_init()`, and segfaults on the NULL. Gambatte and snes9x2005
either never make this particular unchecked call this early, or query options this host
never saw hit the same code path — not confirmed exhaustively, only that they did not
crash. Fix: return `v->value != NULL` instead of unconditional `1`. Rebuilt and confirmed
directly on the unit (outside the launcher, backgrounded with a few seconds' `sleep` since
this busybox build has no `timeout`): the same NES ROM that previously crashed at 0 s now
stayed running past that point without a fault.

## Genesis/Mega Drive core (2026-12-22)

Added as a fifth core, same build pattern as the others: Genesis Plus GX (accuracy-focused,
like the SNES choice of snes9x2005 over a lighter/faster alternative - the 68000/Z80 pair is
nowhere near the GBA's ARM7 dynarec-or-bust case, so an interpreter-class core is fine here
too). Pinned in `fetch_cores.sh` at commit `51348f6`.

**Build-script bug found and fixed while adding it**: `build_cores.sh`'s `build_core()`
assumed every core's `STATIC_LINKING=1` Makefile output is named `<name>_libretro.so`
(true for Gambatte/FCEUmm/snes9x2005/gpSP) and compiles the libretro-common helper objects
into a *separate* temp directory, then runs a second `ar rcs` pointed at that same `.so`
path to merge the helpers in. Genesis Plus GX's `Makefile.libretro` has no plain `Makefile`
at all (only `Makefile.libretro`/`.gc`/`.wii`), needing an explicit `-f Makefile.libretro` -
and, based on reading its `platform`/`STATIC_LINKING` conditionals, its *static* output
looked like it should be named `genesis_plus_gx_libretro_unix.a`, not `.so` like the others.
That assumption was wrong (confirmed from the actual `make` invocation's own echoed command:
the real target is `genesis_plus_gx_libretro.so`, same convention as every other core,
regardless of what the conditionals in the Makefile source read like) - built against the
wrong, never-existing filename, the second `ar rcs` call happily *created a brand-new
archive from scratch* at that path (nothing to append to, so no merge/overwrite question
even arose), containing only the 11 compiled helper objects and silently missing the entire
real core, including `retro_init`/`retro_run`/etc. The host link's `undefined symbol`
errors for those exact functions were the only visible symptom - the file existed, had a
plausible non-zero size, and `file`/`ls` gave no hint anything was wrong; only `ar t`
(member count) revealed it. Fixed by using the correct `.so` filename, matching the other
four cores; no change needed to the merge-helpers-into-the-same-archive approach itself,
since it was never actually exercised incorrectly - the bug was purely in which file it
pointed at.

## Opening ROMs from Files, and a debug switch (2026-12-22)

Each core's directory has an `app.ini` with `opens` and `list=no`, so the launcher starts it
for a selected ROM ([`homebrew-launcher.md`](homebrew-launcher.md), "Builds 5.9.9.55 to
5.9.9.57"). Settings a core always needs (`HB_RETRO_AUDIO_DIV=2` for Genesis, automatic frame
skip for SNES) are in `core_env()` in `build.sh`, shared by these and per-game directories.

`HB_RETRO_DEBUG=1` (through `env=`) prints every keypad event and the exit chord to stderr.

**Lock-on ROMs.** A 3.25 MB Sonic & Knuckles + Sonic 2 image (S&K, Sonic 2 and the 256 KB
patch in one file) runs in the Genesis Plus GX core as built here, without the separate
`sk2chip.bin`: it reached gameplay in a small `qemu-arm` test program linked against the
core. Speed on the unit was not measured.

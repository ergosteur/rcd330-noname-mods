# Homebrew app template

A starting point for a new RCD330 homebrew app. An "app" is a static ARM ELF named `app`
in `homebrew/apps/<name>/` on a USB drive or SD card; the launcher's **Apps** menu copies
it to tmpfs and runs it with the framebuffer and touchscreen handed over, then restores
the session on exit and saves a run report. Nothing goes into the firmware, so iterating
on an app needs no reflash. Full mechanism: [`../../../docs/running-homebrew-apps.md`](../../../docs/running-homebrew-apps.md).

## Two kinds of app

**Native UI app** — a C program drawing with `hb_ui.h` (framebuffer, touch, text,
widgets). Start from [`hello.c`](hello.c). This is what `hb_inputtest` is.

**Shell-tool app** — a shell script run through the `hb_runsh` shim
([`../hb_runsh.c`](../hb_runsh.c)). The loader only execs ELF binaries, so the script
cannot be `app` itself; `hb_runsh` is the ELF `app`, and it execs `/bin/sh` on a script
shipped beside it. This is how `tools/net/hb_net.sh` (USB-Ethernet + SSH) is run from a
drive. No C to write.

## Directory layout on the drive

```
homebrew/apps/<name>/
    app            the executable (your built ELF, or hb_runsh for a script app)
    app.ini        optional manifest (see app.ini here)
    <data...>      anything else your app reads; cwd is this dir, and HB_APPDIR points here
```

The loader `chdir`s to this directory and sets `HB_APPDIR` to it before running `app`, so
relative paths and `$HB_APPDIR` both reach your data. Only `app` is copied to tmpfs; data
stays on the drive and is read from there.

## Make a native app

1. `cp hello.c ../<name>.c` and edit. Keep the exit contract: handle `SIGINT`/`SIGTERM`
   (the launcher sends them on the home chord, below) and return, so `touch_close()`
   + `fb_close(1)` restore the screen for hmi.
2. Add it to [`../build.sh`](../build.sh) next to `hb_inputtest` (use `IFLAGS` to get the
   VW UI font via stb_truetype, or `LFLAGS_BASE` for the small built-in fallback font).
3. Build: `tools/homebrew/build.sh --ssh build-host` (output in
   `extracted/homebrew/<name>`).
4. Stage: copy that binary to `homebrew/apps/<name>/app` on the drive, add an `app.ini`.

## Make a shell-tool app

1. Build the shim once (it is already in `build.sh`): `extracted/homebrew/hb_runsh`.
2. On the drive: `homebrew/apps/<name>/app` = `hb_runsh`; put your script beside it; set
   `app.ini` `args=<script> <args...>` (e.g. `args=hb_net.sh start`). `hb_runsh` runs
   `/bin/sh <script> <args...>` with the app dir as cwd; its output lands in the run report.

## Returning to the launcher (the home chord)

**PHONE+SETUP held together (~0.7 s) is the universal "home" chord** that returns to the
launcher from any app. There are two cases:

- **Passive app** (reads input through `hb_ui.h`, does not `EVIOCGRAB` the keypad): nothing
  to do. The launcher keeps reading `/dev/event0` while the app runs and sends the process
  group `SIGINT` on the chord, so the app just needs the `SIGINT`/`SIGTERM` exit contract
  above. Individual keys are the app's to use; only the chord returns home.
- **Input-grabbing app** (calls `EVIOCGRAB` on `/dev/event0`, e.g. DOOM): the grab blocks
  the launcher's read, so the app must detect PHONE+SETUP (key codes 3 and 5) held together
  itself and exit cleanly. See `tools/homebrew/apps/doom/doomgeneric_rcd330.c` (`input_poll`) for the
  pattern (track both-down time, exit after ~700 ms, ungrab on the way out).

## Notes

- **Target/ABI:** static, musl, ARMv7 (`-target arm-linux-musleabi
  -mcpu=cortex_a9 -mfloat-abi=softfp -static`; `softfp` uses the floating point unit), built with zig. Static so it does not depend
  on the unit's old glibc.
- **Privilege:** apps run with the launcher's privileges (root on the unit — the Network
  entry does `insmod`), so a shell-tool app can touch `/sys`, load modules, etc.
- **Exclusive devices:** the launcher runs while hmi is still alive, so hmi keeps devices
  it holds open. `/dev/event0` (keypad) and `/dev/event1` (touch) can be `EVIOCGRAB`bed
  away from it; `/dev/tuner_knob` (the tuning dial) cannot — hmi opens it for life.
- Keep the ELF static and small; the loader checks `e_machine == EM_ARM` and rejects
  anything else (including scripts — hence the shim).

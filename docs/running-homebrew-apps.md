# Running homebrew apps from a drive

An "app" is an ordinary ARM program, with its data, placed in a directory on a USB drive
or SD card and run from the launcher's **Apps** menu — no reflash, no firmware change.
Design rationale and the evidence for how this works are in
[`../re-notes/running-homebrew-apps.md`](../re-notes/running-homebrew-apps.md).

## Drive layout

```
<drive>/homebrew/apps/
    doom/
        app                 the executable (static ARM; see Building)
        app.ini             optional manifest
        DOOM1.WAD           data, read by the app
    netshell/
        app                 hb_runsh (a shell-tool app; see below)
        app.ini
        run.sh
```

The executable is always named `app`. An optional `app.ini` is a few `key=value` lines:

| Key | Effect |
|---|---|
| `name` | menu label (default: the directory name) |
| `args` | arguments passed to the executable, space-split into `argv` (optional) |
| `env` | extra environment, `KEY=VALUE` per entry (optional) |

No manifest is valid: the label is then the directory name and the app runs with no
arguments. The launcher scans each mounted drive's `homebrew/apps/*/` (USB before SD) and
lists each directory containing an `app` file as a menu entry, tagged with its drive
(e.g. `Input test  (USB)`) so the same app on two drives is distinguishable.

At launch the app's binary is copied to tmpfs and made executable there — this works
regardless of the drive's mount flags — then the launcher `chdir`s to the app's directory
on the drive and execs the tmpfs copy, so the app finds its data by plain relative path
(or via `$HB_APPDIR`, set to the same directory) while only the small binary leaves the
drive. The screen and touch input are handed to the app for the run, and returned
afterward along with a saved report under `homebrew/reports/`.

## Two kinds of app

Both use the same `homebrew/apps/<name>/` layout above.

- **Native UI app** — a C program that draws with `hb_ui.h` (framebuffer, touch, text,
  widgets) and is itself the ARM ELF named `app`. `hb_inputtest` is this kind.
- **Shell-tool app** — a shell script, run through the `hb_runsh` shim
  (`tools/homebrew/hb_runsh.c`). The shim is the ELF `app`; the script ships beside it.
  `hb_runsh` execs `/bin/sh <script> <args…>` with the app directory as the working
  directory, where `<script>` and `<args…>` come from `app.ini`'s `args=` (default
  script: `run.sh`). Its stdout/stderr land in the run report. No C to write.

## Returning to the launcher: the PHONE+SETUP home chord

An app returns to the launcher on **PHONE+SETUP held together for about 0.7 s** — the
same chord that opens the menu — and only on that chord, not on any single hardware key,
so the individual faceplate keys are free for the app's own use.

- **Non-grabbing app.** The launcher keeps reading `/dev/event0` while the app runs and
  sends the app's process group `SIGINT` when it sees the chord. The app needs nothing of
  its own beyond honouring `SIGINT`/`SIGTERM` (the `hb_ui.h` exit contract).
- **Grabbing app** (`EVIOCGRAB` on `/dev/event0`, e.g. DOOM). The grab blocks the
  launcher's read, so the app itself must watch for the chord and exit cleanly,
  ungrabbing on the way out.

## Building

| Requirement | Detail |
|---|---|
| ABI | static, ARMv7 soft-float, musl (`-target arm-linux-musleabi -mcpu=cortex_a9 -mfloat-abi=soft -static`) |
| Toolchain | zig (the same cross-toolchain used elsewhere in this repo) |
| Template | `tools/homebrew/app-template/` — a native-UI skeleton (`hello.c`) with the `SIGINT`/`SIGTERM` + `touch_close()`/`fb_close()` exit contract, a commented `app.ini`, and build/stage instructions |

Static musl has no dependency on the unit's glibc 2.13, so it runs regardless of that
ABI. A dynamically linked program is also possible if it links only libraries the unit
already ships, started through `/lib/ld-linux.so.3` the way `gst-launch-0.10` is — more
fragile, with no advantage for new code.

## Iterating on the launcher itself

The launcher's own features (video player, file browser, play modes) live inside the
single `hb_launcher` binary. Testing a change to them from a drive means running a
drive-resident copy of the launcher through the same app loader, using its `--app` flag:
started this way, the copy skips the normal chord-wait and opens its session immediately,
reading keys directly from `/dev/event0` instead of through the socket `hb_tap` normally
feeds, and returns to the caller (the baked launcher) on the session's back/close instead
of idling for the next chord. The flag changes only how the binary starts — a drive copy
built this way is otherwise byte-identical to the firmware-baked `/opt/hb_launcher`, so
there is no "works from the drive but not when baked in" risk.

```
baked launcher → Apps menu → "launcher-dev" (--app) → dev session → back → baked launcher
```

One reflash puts the app-loader entry and `--app` mode into the baked launcher. After
that, iterating on any launcher feature is: build `hb_launcher`, copy it to
`homebrew/apps/launcher-dev/app` on the drive, and run it from the Apps menu — no reflash.

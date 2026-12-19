# Input test

A diagnostic app (`tools/homebrew/hb_inputtest.c`) that grabs every input device and
shows what each one reports, for checking a build's framebuffer format and input
mapping on real hardware. Source stays with the core launcher pieces in `tools/homebrew/` (it shares their
headers); this directory holds only the app's README, per
[`../../../../docs/running-homebrew-apps.md`](../../../../docs/running-homebrew-apps.md)'s
convention.

## Building and installing

```sh
tools/homebrew/build.sh
```

Output: `extracted/homebrew-apps/inputtest/` — `app` and `app.ini`. Copy it to
`<drive>/homebrew/apps/inputtest/`.

## What it shows

- The framebuffer format (resolution, bits per pixel, pixel layout).
- Grab status of each input device.
- The keypad: a box per event code 1–6 that lights while held, plus the last code and
  every code currently down (reveals the code-to-button mapping on units that differ).
- The tuning dial, and the touchscreen (a crosshair and trail with raw and calibrated
  coordinates).

## Controls

Because it grabs the keypad, the loader's usual hardware-key stop does not apply to
this app.

| Input | Action |
|---|---|
| Back button | exit to the launcher |
| Any keypad button, held ~1.5s | exit to the launcher |
| Any keypad button, tapped | shown on screen (not an exit) |

## Requirements

Static ARM app, no dependency on the unit's glibc. No special firmware feature beyond
the app loader (`--homebrew`).

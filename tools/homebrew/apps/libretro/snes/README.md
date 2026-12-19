# SNES / Super Famicom (`snes`)

The snes9x2005 core (a lightweight SNES core, with DSP-1 support — needed by Super
Mario Kart), run through the shared RCD330 libretro host ([`../README.md`](../README.md)
covers the host and build pipeline all four systems share). No reflash needed; see
[`../../../../../docs/running-homebrew-apps.md`](../../../../../docs/running-homebrew-apps.md)
for how the app loader works in general.

## Building and installing

```sh
tools/homebrew/apps/libretro/fetch_cores.sh    # once
tools/homebrew/apps/libretro/build_cores.sh    # once
tools/homebrew/apps/libretro/build.sh snes mygame.sfc "My Game"
```

Copy the resulting `extracted/homebrew-apps/<name>/` directory to
`<drive>/homebrew/apps/<name>/`. The staged `app.ini` enables the core's auto
frameskip by default (`env=HB_RV_snes9x_2005_frameskip=auto`); see "Performance"
below.

## ROM

`.sfc` and `.smc`. User-supplied; not fetched or shipped.

## Controls

SNES has more buttons than the keypad can hold (B/Y/A/X/L/R/Start/Select), so the
extra ones are touch buttons in the screen's right margin.

| Input | Action |
|---|---|
| Touch, lower-left | D-pad |
| Keypad: RADIO | Select |
| Keypad: MEDIA | Start |
| Keypad: PHONE | B |
| Keypad: APP | A |
| Keypad: TUNE | Y |
| Touch, right margin (top to bottom): purple / green / blue / orange | X / Y / L / R |
| Keypad: PHONE + SETUP, held ~0.7s | exit to the launcher |

## Performance

SNES is heavier on the unit's 792 MHz Cortex-A9 than NES/Game Boy; audio can stutter
under heavy on-screen action. Auto-frameskip (enabled by default in the staged
`app.ini`) compensates by dropping frames when the audio buffer is about to
underrun. Super Mario Kart (Mode 7 + DSP-1) is the stress case.

## Saves

Battery saves (`<rom>.srm`) are written beside the ROM on exit.

## Requirements

Static ARM app, no dependency on the unit's glibc. No special firmware feature beyond
the app loader (`--homebrew`).

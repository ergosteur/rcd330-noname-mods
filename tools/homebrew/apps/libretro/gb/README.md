# Game Boy / Game Boy Color (`gb`)

The Gambatte core, run through the shared RCD330 libretro host
([`../README.md`](../README.md) covers the host and build pipeline all four systems
share). No reflash needed; see
[`../../../../../docs/running-homebrew-apps.md`](../../../../../docs/running-homebrew-apps.md)
for how the app loader works in general.

## Building and installing

```sh
tools/homebrew/apps/libretro/fetch_cores.sh    # once
tools/homebrew/apps/libretro/build_cores.sh    # once
tools/homebrew/apps/libretro/build.sh gb mygame.gb "My Game"
```

Copy the resulting `extracted/homebrew-apps/<name>/` directory to
`<drive>/homebrew/apps/<name>/`.

## ROM

`.gb` and `.gbc` both play through this one app. User-supplied; not fetched or shipped.

## Controls

| Input | Action |
|---|---|
| Touch, lower-left | D-pad |
| Keypad: RADIO | Select |
| Keypad: MEDIA | Start |
| Keypad: PHONE | B |
| Keypad: APP | A |
| Keypad: PHONE + SETUP, held ~0.7s | exit to the launcher |

## Saves

Battery saves (`<rom>.srm`) are written beside the ROM on exit.

## Requirements

Static ARM app, no dependency on the unit's glibc. No special firmware feature beyond
the app loader (`--homebrew`).

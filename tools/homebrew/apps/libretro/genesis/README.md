# Mega Drive / Genesis (`genesis`)

The Genesis Plus GX core, run through the shared RCD330 libretro host
([`../README.md`](../README.md) covers the host and build pipeline all five systems
share). No reflash needed; see
[`../../../../../docs/running-homebrew-apps.md`](../../../../../docs/running-homebrew-apps.md)
for how the app loader works in general.

## Building and installing

```sh
tools/homebrew/apps/libretro/fetch_cores.sh    # once
tools/homebrew/apps/libretro/build_cores.sh    # once
tools/homebrew/apps/libretro/build.sh          # stages extracted/homebrew-apps/genesis/
```

Copy `extracted/homebrew-apps/genesis/` to `<drive>/homebrew/apps/genesis/`, then open a ROM
from the launcher's Files page. A single game can be put in the Apps menu instead with
`build.sh genesis mygame.md "My Game"`.

## ROM

`.md`, `.gen`, `.bin`, `.smd`. User-supplied; not fetched or shipped. From Files, `.md`,
`.gen` and `.bin` open as a game only when the file has a `SEGA` header; `.smd` files are
passed on without that check.

## Controls

| Input | Action |
|---|---|
| Touch, lower-left | D-pad |
| Touch, right margin | X (purple) = Y, Y (green) = A, L (blue) = X, R (orange) = Z |
| Keypad: RADIO | Mode |
| Keypad: MEDIA | Start |
| Keypad: PHONE | B |
| Keypad: APP | C |
| Keypad: TUNE | A |
| Keypad: PHONE + SETUP, held ~0.7s | exit to the launcher |
| USB controller | lower face button = C, right = B, left = A, upper = Y, L = X, R = Z, Select = Mode, Start = Start |

## Sound

`build.sh` sets `HB_RETRO_AUDIO_DIV=2`, which halves the sample rate sent to the sound
device. At the full rate the sound broke up on the unit. The result with the setting has not
been confirmed on the unit.

## Saves

Battery saves (`<rom>.srm`) are written beside the ROM on exit.

## Requirements

Static ARM app, no dependency on the unit's glibc. No special firmware feature beyond
the app loader (`--homebrew`).

# Game Boy Advance (`gba`)

The gpSP core (an ARM dynarec/JIT, needed to reach full speed on this hardware), run
through the shared RCD330 libretro host ([`../README.md`](../README.md) covers the host
and build pipeline all four systems share). No reflash needed; see
[`../../../../../docs/running-homebrew-apps.md`](../../../../../docs/running-homebrew-apps.md)
for how the app loader works in general.

## Building and installing

```sh
tools/homebrew/apps/libretro/fetch_cores.sh    # once
tools/homebrew/apps/libretro/build_cores.sh    # once
tools/homebrew/apps/libretro/build.sh gba mygame.gba "My Game"
```

Copy the resulting `extracted/homebrew-apps/<name>/` directory to
`<drive>/homebrew/apps/<name>/`.

## ROM

`.gba`. User-supplied; not fetched or shipped by default.

**Free, open-source starter ROMs are available:**

| Game | Author | License | Fetch |
|---|---|---|---|
| [GBAtris](https://github.com/jtsiomb/gbatris) | John Tsiombikas | GPL-3.0-or-later | `tools/homebrew/apps/libretro/gba/fetch_gbatris.sh` |
| [Noonlight Paradox](https://github.com/zegalur/noonlight-paradox-gba) | Pavlo Savchuk | code MIT; assets CC-BY | `tools/homebrew/apps/libretro/gba/fetch_noonlight.sh` |

```sh
tools/homebrew/apps/libretro/gba/fetch_gbatris.sh                             # pinned SHA-256
tools/homebrew/apps/libretro/build.sh gba extracted/libretro-roms/gbatris.gba "GBAtris"
```

**Other GBA homebrew with no stated license** (the developer has not declared terms
anywhere — the itch.io page or the gbdev.io Homebrew Hub listing): fetching these is
not this project redistributing a copy, since the script points at the Homebrew Hub's
own mirror, which the developer submitted the file to themselves for exactly this —
the same file a visitor gets from the Hub's own download link — but with no license
granted, the fetched file is not bundled into any release this project makes.

| Game | Author | Fetch |
|---|---|---|
| [Pinball Galaxy Demo Ver](https://saraitakemoto.itch.io/pinball-galaxy-demo-ver) | Sarai Takemoto | `tools/homebrew/apps/libretro/gba/fetch_pinball_galaxy.sh` |

## Controls

GBA has more buttons than the keypad can hold (B/A/L/R/Start/Select), so the extra
ones are touch buttons in the screen's right margin.

| Input | Action |
|---|---|
| Touch, lower-left | D-pad |
| Keypad: RADIO | Select |
| Keypad: MEDIA | Start |
| Keypad: PHONE | B |
| Keypad: APP | A |
| Touch, right margin (top to bottom): purple / green / blue / orange | X (unused on GBA) / Y (unused on GBA) / L / R |
| Keypad: PHONE + SETUP, held ~0.7s | exit to the launcher |

## Performance

Full speed, confirmed with Pokemon Emerald: gpSP compiles GBA code to native ARM at
runtime instead of interpreting it, which an interpreter core could not do fast enough
on this unit's CPU. Trades some decode accuracy for that speed, so a small number of
games can glitch.

## Saves

Battery saves (`<rom>.srm`) are written beside the ROM on exit.

## Requirements

Static ARM app, no dependency on the unit's glibc. No special firmware feature beyond
the app loader (`--homebrew`).

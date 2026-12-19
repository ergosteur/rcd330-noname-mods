# NES / Famicom (`nes`)

The FCEUmm core, run through the shared RCD330 libretro host
([`../README.md`](../README.md) covers the host and build pipeline all four systems
share). No reflash needed; see
[`../../../../../docs/running-homebrew-apps.md`](../../../../../docs/running-homebrew-apps.md)
for how the app loader works in general.

## Building and installing

```sh
tools/homebrew/apps/libretro/fetch_cores.sh    # once
tools/homebrew/apps/libretro/build_cores.sh    # once
tools/homebrew/apps/libretro/build.sh nes mygame.nes "My Game"
```

Copy the resulting `extracted/homebrew-apps/<name>/` directory to
`<drive>/homebrew/apps/<name>/`.

## ROM

`.nes`. User-supplied; not fetched or shipped by default.

**Free, open-source starter ROMs are available:**

| Game | Author | License | Fetch |
|---|---|---|---|
| [Thwaite](https://github.com/pinobatch/thwaite-nes) | Damian Yerrick | GPL-3.0 | `tools/homebrew/apps/libretro/nes/fetch_thwaite.sh` |
| [Nova the Squirrel](https://github.com/NovaSquirrel/NovaTheSquirrel) | NovaSquirrel | code GPL-3.0; art/music CC BY-NC 4.0 | `tools/homebrew/apps/libretro/nes/fetch_nova.sh` |

```sh
tools/homebrew/apps/libretro/nes/fetch_thwaite.sh                          # pinned SHA-256
tools/homebrew/apps/libretro/build.sh nes extracted/libretro-roms/thwaite.nes "Thwaite"
```

**Other NES homebrew with no stated license** (the developer has not declared terms
anywhere — the itch.io page or the gbdev.io Homebrew Hub listing): fetching this is
not this project redistributing a copy, since the script points at the Homebrew Hub's
own mirror, which the developer submitted the file to themselves for exactly this —
the same file a visitor gets from the Hub's own download link — but with no license
granted, the fetched file is not bundled into any release this project makes.

| Game | Author | Fetch |
|---|---|---|
| [Guild Quest](https://johnybot.itch.io/guild-quest) | Johnybot | `tools/homebrew/apps/libretro/nes/fetch_guild_quest.sh` |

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

# Libretro emulator apps (NES, Game Boy, SNES, GBA)

A minimal libretro frontend runs as a set of homebrew drive apps: Game Boy / Game Boy
Color via the Gambatte core, NES / Famicom via the FCEUmm core, SNES / Super Famicom via
the snes9x2005 core, and Game Boy Advance via the gpSP core (an ARM dynarec, reaching full
speed on this unit). One host source
(`tools/homebrew/apps/libretro/rcd330_libretro.c`) is core-agnostic and linked once per
core into four separate static ARM apps: `gb`, `nes`, `snes`, `gba`. No RetroArch is
involved, and none of this is shipped in the release zip — building the apps is a
separate step, covered below. Implementation details (host internals, build-quirk root
causes) are in [`../re-notes/libretro-emulators.md`](../re-notes/libretro-emulators.md).

## Supported cores

| App | Core | Systems | ROM extensions | Notes |
|---|---|---|---|---|
| `gb` | Gambatte | Game Boy, Game Boy Color | `.gb`, `.gbc` | |
| `nes` | FCEUmm | NES, Famicom | `.nes` | |
| `snes` | snes9x2005 | SNES, Super Famicom | `.sfc`, `.smc` | lightweight core; includes DSP-1 (needed for Super Mario Kart) |
| `gba` | gpSP | Game Boy Advance | `.gba` | ARM dynarec (JIT); reaches full speed where an interpreter does not |

## Controls

Native core resolutions (Game Boy/GBC 160x144, NES 256x240, SNES 256x224, GBA 240x160)
do not fill the 800x480 screen, so unused margin on the right carries touch buttons for
systems with more buttons than the keypad holds.

| Input | Maps to |
|---|---|
| Touch, lower-left | D-pad |
| Keypad: RADIO | Select |
| Keypad: MEDIA | Start |
| Keypad: PHONE | B |
| Keypad: APP | A |
| Keypad: TUNE | Y |
| Touch, right margin (top to bottom): purple / green / blue / orange | X / Y / L / R |
| Keypad: PHONE + SETUP, held ~0.7s | exit to the launcher |

The touchscreen is single-touch, so a right-margin button cannot be held at the same time
as the touch D-pad; A/B/Y, which are sometimes held while moving, are on the keypad for
that reason.

Battery saves (`<rom>.srm`) are written beside the ROM on exit, so save-RAM titles (e.g.
Pokemon) keep progress between runs.

## Building

The cores are not committed to the repository (ROMs, saves, and the cores' own source are
never in git). From a fresh clone, three scripts under `tools/homebrew/apps/libretro/`
reproduce the four apps:

```sh
tools/homebrew/apps/libretro/fetch_cores.sh   # clone cores, pinned to commits, into extracted/libretro/
tools/homebrew/apps/libretro/build_cores.sh   # cross-build each core to a static ARM archive
tools/homebrew/apps/libretro/build.sh         # link the host against each core -> extracted/libretro/{gb,nes,snes,gba}
```

`fetch_cores.sh` pins: Gambatte `c0d68b55`, FCEUmm `fb919fb6`, snes9x2005 `a79dfe90`,
gpSP `6d362f60` (full hashes in the script; the commit is the integrity pin). All four
apps are static `arm-linux-musleabi`, soft-float, built with the same zig toolchain as
the homebrew launcher.

## Running

Each app runs from a drive through the launcher's Apps menu, with no reflash (see
[`running-homebrew-apps.md`](running-homebrew-apps.md) for the app loader and the home
chord). A drive directory `homebrew/apps/<game>/` holds:

| File | Content |
|---|---|
| `app` | the `gb`, `nes`, `snes`, or `gba` binary |
| `<rom>` | the ROM file (user-supplied) |
| `app.ini` | `name=` and `args=<rom>` |

`app.ini`'s `args=` value is space-split into `argv`, so a ROM filename with spaces must
be renamed first. The app directory is also the app's working directory, so a save file
lands next to the ROM on the drive.

## Performance

SNES and GBA are heavier on the unit's 792 MHz Cortex-A9 than NES and Game Boy. GBA
reaches full speed (confirmed with Pokemon Emerald) because gpSP's dynarec compiles GBA
code to native ARM at runtime rather than interpreting it; gpSP trades some accuracy for
that speed, so a small number of games can glitch. SNES audio can stutter under heavy
on-screen action; the `snes` app ships with the core's own auto-frameskip enabled
(`env=HB_RV_snes9x_2005_frameskip=auto` in `app.ini`) to compensate.

## Planned

A Files-browser ROM launcher: the file browser would associate a ROM extension with its
core app and pass the selected file as the app's argument, so one app per core serves any
ROM without a per-game app directory. Not built.

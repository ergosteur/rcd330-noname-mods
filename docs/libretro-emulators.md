# Libretro emulator apps (NES, Game Boy, SNES, GBA, Genesis)

A minimal libretro frontend runs as five homebrew drive apps, one per system. The READMEs
cover building, installing, controls, and ROM requirements:

| System | Core | README |
|---|---|---|
| Game Boy / Game Boy Color | Gambatte | [`tools/homebrew/apps/libretro/gb/README.md`](../tools/homebrew/apps/libretro/gb/README.md) |
| NES / Famicom | FCEUmm | [`tools/homebrew/apps/libretro/nes/README.md`](../tools/homebrew/apps/libretro/nes/README.md) |
| SNES / Super Famicom | snes9x2005 | [`tools/homebrew/apps/libretro/snes/README.md`](../tools/homebrew/apps/libretro/snes/README.md) |
| Game Boy Advance | gpSP (ARM dynarec) | [`tools/homebrew/apps/libretro/gba/README.md`](../tools/homebrew/apps/libretro/gba/README.md) |
| Mega Drive / Genesis | Genesis Plus GX | [`tools/homebrew/apps/libretro/genesis/README.md`](../tools/homebrew/apps/libretro/genesis/README.md) |

One core-agnostic host source is linked once per system into five separate static ARM
apps; see [`tools/homebrew/apps/libretro/README.md`](../tools/homebrew/apps/libretro/README.md)
for the shared build pipeline. No RetroArch is involved, and none of this is shipped in
the release zip — building the apps is a separate step. Implementation details (host
internals, build-quirk root causes) are in
[`../re-notes/libretro-emulators.md`](../re-notes/libretro-emulators.md).

## Opening ROMs from Files

One directory per system on the drive runs any ROM of that system; no per-game directory
is needed.
This needs a launcher newer than release v0.1.53, which can only run per-game directories.

1. Copy the staged directories (`extracted/homebrew-apps/gb`, `nes`, `snes`, `gba`,
   `genesis`, each with `app` and `app.ini`) to `<drive>/homebrew/apps/`.
2. Put ROM files anywhere on a drive.
3. Select a ROM in the launcher's Files page.

| App | Extensions |
|---|---|
| `gb` | `gb`, `gbc` |
| `nes` | `nes` |
| `snes` | `sfc`, `smc` |
| `gba` | `gba` |
| `genesis` | `smd`; `md`, `gen` and `bin` when the file has a `SEGA` header |

Battery saves are written next to the ROM as `<rom>.srm`. The five apps are not listed in
the Apps menu. Compressed ROMs (`.zip`) are not supported. Per-game directories made with
`build.sh <system> <rom>` still work.

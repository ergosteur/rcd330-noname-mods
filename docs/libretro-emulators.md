# Libretro emulator apps (NES, Game Boy, SNES, GBA)

A minimal libretro frontend runs as four homebrew drive apps, one per system, each with
its own README covering building, installing, controls, and ROM requirements:

| System | Core | README |
|---|---|---|
| Game Boy / Game Boy Color | Gambatte | [`tools/homebrew/apps/libretro/gb/README.md`](../tools/homebrew/apps/libretro/gb/README.md) |
| NES / Famicom | FCEUmm | [`tools/homebrew/apps/libretro/nes/README.md`](../tools/homebrew/apps/libretro/nes/README.md) |
| SNES / Super Famicom | snes9x2005 | [`tools/homebrew/apps/libretro/snes/README.md`](../tools/homebrew/apps/libretro/snes/README.md) |
| Game Boy Advance | gpSP (ARM dynarec) | [`tools/homebrew/apps/libretro/gba/README.md`](../tools/homebrew/apps/libretro/gba/README.md) |

One core-agnostic host source is linked once per system into four separate static ARM
apps; see [`tools/homebrew/apps/libretro/README.md`](../tools/homebrew/apps/libretro/README.md)
for the shared build pipeline. No RetroArch is involved, and none of this is shipped in
the release zip — building the apps is a separate step. Implementation details (host
internals, build-quirk root causes) are in
[`../re-notes/libretro-emulators.md`](../re-notes/libretro-emulators.md).

## Planned

A Files-browser ROM launcher: the file browser would associate a ROM extension with its
core app and pass the selected file as the app's argument, so one app per core serves any
ROM without a per-game app directory. Not built.

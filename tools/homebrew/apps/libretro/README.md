# Libretro host

A minimal libretro frontend for the unit, shared by five homebrew apps — one per
system, each with its own README covering that system's controls and ROM
requirements: [`gb/`](gb/README.md) (Game Boy / Game Boy Color), [`nes/`](nes/README.md)
(NES / Famicom), [`snes/`](snes/README.md) (SNES / Super Famicom),
[`gba/`](gba/README.md) (Game Boy Advance). This page covers the one host source and
build pipeline all five share. Design and reverse-engineering notes:
[`../../../../re-notes/libretro-emulators.md`](../../../../re-notes/libretro-emulators.md).

The host (`rcd330_libretro.c`) is core-agnostic libretro glue, statically linked against
a different emulator core per system; no RetroArch is involved.

## Building

```sh
tools/homebrew/apps/libretro/fetch_cores.sh   # clone the five cores, pinned to commits
tools/homebrew/apps/libretro/build_cores.sh   # cross-build each to a static ARM archive
tools/homebrew/apps/libretro/build.sh         # link the host against each -> extracted/homebrew-apps/{gb,nes,snes,gba,genesis}/
```

`build.sh` with no arguments stages one directory per system (`app` and `app.ini`). Copied
to a drive, it runs any ROM of that system selected in the launcher's Files page; see
[`docs/libretro-emulators.md`](../../../../docs/libretro-emulators.md). With a ROM (and
optionally a display name) it also assembles an `extracted/homebrew-apps/<game>/`
directory that puts that game in the Apps menu:

```sh
tools/homebrew/apps/libretro/build.sh gb mario.gb "Super Mario Land"
```

See each system's README for its exact ROM extensions and controls.

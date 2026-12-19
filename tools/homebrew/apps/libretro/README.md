# Libretro host

A minimal libretro frontend for the unit, shared by four homebrew apps — one per
system, each with its own README covering that system's controls and ROM
requirements: [`gb/`](gb/README.md) (Game Boy / Game Boy Color), [`nes/`](nes/README.md)
(NES / Famicom), [`snes/`](snes/README.md) (SNES / Super Famicom),
[`gba/`](gba/README.md) (Game Boy Advance). This page covers the one host source and
build pipeline all four share. Design and reverse-engineering notes:
[`../../../../re-notes/libretro-emulators.md`](../../../../re-notes/libretro-emulators.md).

The host (`rcd330_libretro.c`) is core-agnostic libretro glue, statically linked against
a different emulator core per system; no RetroArch is involved.

## Building

```sh
tools/homebrew/apps/libretro/fetch_cores.sh   # clone the four cores, pinned to commits
tools/homebrew/apps/libretro/build_cores.sh   # cross-build each to a static ARM archive
tools/homebrew/apps/libretro/build.sh         # link the host against each -> extracted/homebrew-apps/{gb,nes,snes,gba}/app
```

`build.sh` with no arguments stages a bare `app` per system — not itself a complete
drive-ready directory, since every game needs its own `app.ini` naming its ROM. Pass a
ROM (and optionally a display name) to also assemble one complete
`extracted/homebrew-apps/<game>/` directory ready to copy to a drive:

```sh
tools/homebrew/apps/libretro/build.sh gb mario.gb "Super Mario Land"
```

See each system's README for its exact ROM extensions and controls.

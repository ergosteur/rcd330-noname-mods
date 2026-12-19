# DOOM

A homebrew port of [doomgeneric](https://github.com/ozkl/doomgeneric) for the unit,
run from a drive through the launcher's Apps menu. No reflash needed; see
[`../../../../docs/running-homebrew-apps.md`](../../../../docs/running-homebrew-apps.md)
for how the app loader works in general.

## Building

```sh
tools/homebrew/apps/doom/fetch_doomgeneric.sh   # once, pins the engine source
tools/homebrew/apps/doom/build.sh               # compiles and stages a ready app
```

Output: `extracted/homebrew-apps/doom/` — `app`, `app.ini`, and `doom1.wad` (the
shareware episode, fetched automatically; see "IWAD" below). `--no-wad` skips the
fetch and leaves the IWAD out of the staged directory.

## Installing

Copy `extracted/homebrew-apps/doom/` to `<drive>/homebrew/apps/doom/`. Launch it from
the launcher's **Apps** menu.

## IWAD

DOOM needs an IWAD (the game data file) in the same directory as `app`. `build.sh`
stages the freely distributable shareware episode (`doom1.wad`) by default — id
Software's own 1999 confirmation of that is quoted in `fetch_doom1wad.sh`'s header. To
play the full game instead, replace `doom1.wad` in the staged directory with an owned
`doom.wad` or `doom2.wad` before copying to a drive (any IWAD filename doomgeneric
recognizes works, found by a plain directory search — no renaming or flag needed).

## Controls

| Input | Action |
|---|---|
| Touch, lower-left | 8-way D-pad |
| Touch, right margin | Enter / Escape / Use / Fire (backup, mainly for menus) |
| Keypad: RADIO, TUNE | Enter / confirm |
| Keypad: MEDIA | Strafe right |
| Keypad: PHONE | Fire |
| Keypad: APP | Use / open |
| Keypad: PHONE + SETUP, held ~0.7s | exit to the launcher (the home chord) |

## Audio

Sound effects are mixed in software and played through `aplay`; music is a no-op (not
implemented).

## Requirements

Static ARMv7 soft-float musl binary; no dependency on the unit's glibc. Runs on any
build with `--homebrew` (the app loader itself needs no particular firmware feature
beyond that).

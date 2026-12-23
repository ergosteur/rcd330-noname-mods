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

### USB controller and keyboard

Both are detected while the game runs, and may be plugged in or removed at any time. The
touch controls are hidden and inactive while one is connected; the keypad, including the
home chord, keeps working.

| Action | Controller | Keyboard |
|---|---|---|
| Forward, back, turn | D-pad or left stick | arrow keys; W forward, S back |
| Strafe | L / R | A / D |
| Fire | A or right trigger | Ctrl |
| Use / open | B | Space |
| Run | X or left trigger | Shift |
| Next / previous weapon | Y / Select | 1 to 7 choose directly |
| Map | right stick click | Tab |
| Menu | Start | Esc |
| In menus: select / back | A / B | Enter / Backspace |
| In menus: yes / no | A / B | Y / N |

Function keys, save names and cheats work from the keyboard (US layout). A save slot
confirmed with an empty name from a controller, the keypad or touch gets the name `SAVE`
and its number. The stick is read as a direction, not as an analog speed. Button names are
those of an Xbox-style layout (A is the lower face button).

Tested in the project emulator with virtual devices (`tools/emu/ui_doom.sh`), not with a
physical controller or keyboard. Strafing and running from the controller were not part of
that test.

## Audio

Sound effects are mixed in software and played through `aplay`; music is a no-op (not
implemented).

## Requirements

Static ARMv7 musl binary; no dependency on the unit's glibc. Runs on any
build with `--homebrew` (the app loader itself needs no particular firmware feature
beyond that).

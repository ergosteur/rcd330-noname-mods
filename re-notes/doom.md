# DOOM port: input notes

The port itself (building, controls, IWAD) is described in
[`tools/homebrew/apps/doom/README.md`](../tools/homebrew/apps/doom/README.md).

## The wrong Enter key (fixed 2026-12-22)

`linux/input.h` and doomgeneric's `doomkeys.h` both define `KEY_ENTER`, `KEY_TAB`,
`KEY_BACKSPACE`, `KEY_F1` and others, with different values. In `doomgeneric_rcd330.c` the
kernel header came second, so `KEY_ENTER` was 28 instead of 13.

- **Symptom seen first:** menus could be navigated but nothing could be selected. It was
  attributed to the engine leaving `key_menu_forward` at a wrong value, and worked around by
  setting it to `KEY_ENTER` (28) in every frame.
- **Symptom not noticed:** the save-name editor compares with the constant 13, so a save never
  completed.

Key values now come from `usb_input.c`, which copies the kernel's codes under other names
before switching to DOOM's.

## Input design

- Every source (controller, keypad, touch) goes through `usb_action()`, which chooses the
  DOOM key from the game's state: fire becomes Enter in menus and `y` on a question. The keys
  sent on a press are stored and exactly those are released, since the state may change in
  between.
- **Cheats restrict the bindings.** The cheat matcher sees every key event, so an extra event
  between the letters of `iddqd` resets it. A, D and S are therefore bound to strafing and
  backward as plain letters, and other sources send those letters too. W may send an extra
  event because no cheat contains it.
- A save needs a non-empty name. Confirming an empty one from a source that cannot type sends
  `save` and the slot number first.
- The keypad's pending events are dropped at start.

Tested in the emulator with virtual devices (`tools/emu/ui_doom.sh`): menus, new game, fire,
movement, weapon change, map, saving, cheats, loading, quitting, unplugging. Not tested:
strafing and running from a controller, and any physical device.

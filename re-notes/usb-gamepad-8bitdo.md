# USB gamepad input: 8BitDo Pro 2, confirmed event codes

Confirmed on real hardware 2026-12-21, firmware build 5.9.9.54, via `tools/evdump/`
(see [`homebrew-launcher.md`](homebrew-launcher.md) for the dev-loop conventions this
reuses). Context and the original open question: `private/re-notes/wip.md`'s "USB hub
+ USB game controller support for homebrew" entry.

## Enumeration

Connected through the same USB hub already used for net-shell (USB-Ethernet adapter +
drive + controller together, one hub on the unit's single USB port). `lsusb` (confirmed
to be BusyBox's built-in applet, not the real `usbutils` one — see below) showed it as:

```
Bus 001 Device 005: ID 2dc8:6006
```

`2dc8` is 8BitDo's registered USB-IF vendor ID (confirmed against a local `usb.ids`
copy); `6006` is not listed in that particular copy (closest neighbors are `6000` "SF30
Pro gamepad" and `6001` "SN30/SF30 Pro gamepad" — a stale/incomplete local snapshot, not
a sign the device is unrecognized). `/proc/bus/input/devices` resolves the exact model
directly from the device's own HID descriptor:

```
I: Bus=0003 Vendor=2dc8 Product=6006 Version=0111
N: Name="8BitDo 8BitDo Pro 2"
H: Handlers=event2
```

It enumerated as `/dev/event2`, alongside the existing `/dev/event0` (keypad) and
`/dev/event1` (touch) — no collision, confirming `private/re-notes/wip.md`'s assumption
that a new input device gets its own number was correct.

This enumeration happens entirely through the kernel's generic USB/HID stack
(`CONFIG_USB_HID`/`CONFIG_HID`, already confirmed built into this kernel) and is
independent of the stock HMI's own `connect_mgr` device classification — the limitation
documented in `usb-hub-device-detection.md` (not published yet) (one device
classified per the unit's single USB port, from the stock HMI's point of view) does not
apply here at all, since a homebrew program reading `/dev/eventN` directly never goes
through `connect_mgr`.

## Button and axis codes

Captured with `evdump /dev/event2` while pressing every button and moving both sticks,
both triggers, and the d-pad. All of this came through plain generic HID input mapping
(`hid-input`) — no `xpad` driver, no `CONFIG_INPUT_JOYSTICK`, matching the kernel config
already confirmed in `wip.md` and suggesting the 8BitDo's current mode presents an
Xbox-360-style HID report descriptor that the kernel's generic HID layer already knows
how to decode, rather than requiring the vendor-specific `xpad` driver.

| Control | `EV_KEY`/`EV_ABS` code | Notes |
|---|---|---|
| A (south face button) | `KEY 0x130` (`BTN_SOUTH`/`BTN_A`) | |
| B (east face button) | `KEY 0x131` (`BTN_EAST`/`BTN_B`) | |
| X (north face button) | `KEY 0x133` (`BTN_NORTH`/`BTN_X`) | |
| Y (west face button) | `KEY 0x134` (`BTN_WEST`/`BTN_Y`) | |
| Extra button (back paddle) | `KEY 0x132` (`BTN_C`) | Fires independently of A/B/X/Y; most likely one of the Pro 2's rear paddle buttons |
| Extra button (back paddle) | `KEY 0x135` (`BTN_Z`) | Same as above, the other rear paddle |
| Left shoulder (L1) | `KEY 0x136` (`BTN_TL`) | Digital only |
| Right shoulder (R1) | `KEY 0x137` (`BTN_TR`) | Digital only |
| Left trigger (L2), digital | `KEY 0x138` (`BTN_TL2`) | Fires once near full pull, alongside the analog axis below |
| Right trigger (R2), digital | `KEY 0x139` (`BTN_TR2`) | Same, alongside its analog axis |
| Select/Back | `KEY 0x13a` (`BTN_SELECT`) | |
| Start | `KEY 0x13b` (`BTN_START`) | |
| Mode/Home (8BitDo logo button) | `KEY 0x13c` (`BTN_MODE`) | |
| Left stick click (L3) | `KEY 0x13d` (`BTN_THUMBL`) | |
| Right stick click (R3) | `KEY 0x13e` (`BTN_THUMBR`) | |
| Left stick X | `ABS 0x0` (`ABS_X`) | `0`-`255`, center `127` |
| Left stick Y | `ABS 0x1` (`ABS_Y`) | `0`-`255`, center `127` |
| Right stick X | `ABS 0x2` (`ABS_Z`) | `0`-`255`, center `127` — the kernel's standard joystick-axis naming calls the right stick `Z`/`RZ`, not a second `X`/`Y` pair |
| Right stick Y | `ABS 0x5` (`ABS_RZ`) | `0`-`255`, center `127` |
| Right trigger (R2), analog | `ABS 0x9` (`ABS_GAS`) | `0` released, `255` fully pulled |
| Left trigger (L2), analog | `ABS 0xa` (`ABS_BRAKE`) | `0` released, `255` fully pulled |
| D-pad X | `ABS 0x10` (`ABS_HAT0X`) | `-1`/`0`/`1`, no intermediate values (digital hat switch, not a second analog stick) |
| D-pad Y | `ABS 0x11` (`ABS_HAT0Y`) | `-1`/`0`/`1` |

One single, isolated `ABS 0x28` (`ABS_MISC`) event with value `100` appeared at the very
start of the capture, before any button was pressed — most likely device-announce or
calibration noise sent once at connection time, not a control to read for gameplay.

## Open

- Which physical mode switch position on the Pro 2 produced this report (8BitDo's own
  "X-Input"/"D-Input"/"Switch" modes) was not recorded during the test. The event codes
  above are what this specific session's physical switch position produced; a different
  switch position may produce a different code set (this is exactly why `wip.md`
  originally wanted real hardware data rather than assuming one mode).
- A generic USB SNES-pad clone (also owned, originally planned as the "no mode switch to
  get wrong" first test) was not tested this session — the 8BitDo was tested directly
  instead and worked on the first attempt, so the simpler device was never needed.
- `tools/homebrew/apps/libretro/rcd330_libretro.c`'s gamepad-reading code against this
  table is now done (2026-12-22) and confirmed working on real hardware — see
  [`libretro-emulators.md`](libretro-emulators.md)'s "USB gamepad input" section.

## Programs that read USB input

| Program | Controller | Keyboard | Tested with real devices |
|---|---|---|---|
| Libretro emulators | yes, found at start only | no | 8BitDo Pro 2 |
| Launcher menus (`hb_input.h`) | yes | yes | no |
| Terminal | no | yes | no |
| DOOM (`usb_input.c`) | yes | yes | no |
| Stock software | no | no | |

The launcher, Terminal and DOOM recognise devices by capability and accept them at any time.

## USB keyboards: kernel support (2026-12-22)

A related but separate question (not this gamepad, a different device class):
plugging in an ordinary USB keyboard is expected to enumerate correctly, the same
way the 8BitDo did above, and for the same reason — `CONFIG_USB_HID`/`CONFIG_HID`
are built into this kernel, and keyboards additionally have their own dedicated
`CONFIG_INPUT_KEYBOARD=y`, also confirmed built in. Not tested on real hardware
this pass (no keyboard was plugged in), but the mechanism is the same generic
HID/evdev path already proven for the gamepad, so a keyboard producing its own
`/dev/eventN` with normal `EV_KEY` codes is expected with high confidence.

The stock software does not read one: a string search of `opt/hmi` for keyboard-related text
found only the internal keypad's `/dev/input/event0` and two MirrorLink events for an
on-screen speller. Homebrew programs have to open the device themselves, see the table
above.

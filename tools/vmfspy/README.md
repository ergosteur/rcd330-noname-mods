# VMF spy

Homebrew app that shows the values the car sends to the head unit, live, and logs the
messages behind them. It listens to the unit's internal message bus (VMF) and sends nothing.

## Requirements

| Item | Needed for |
|---|---|
| Firmware with the homebrew launcher (`--homebrew`), 5.9.9.53 or later | starting the app |
| USB drive or SD card | the app and its log |

Nothing from the unit's firmware is included: `libvmf_client.so` and the font are used from
the unit at run time.

## Installation

Copy the `vmfspy` directory to `<drive>/homebrew/apps/vmfspy/` and start **VMF spy** from the
launcher's Apps menu.

## Use

- The first page lists decoded values. A touch switches between it and the raw messages.
- The back button in the corner or the home chord (PHONE + SETUP) ends the app.
- Changed messages are written to `vmfspy.log` in the app's directory. The file is started
  anew each time. **It contains the odometer reading and the time of day.**
- `args=` in `app.ini` replaces the default message groups with a list of group numbers.
  Groups and formats are described in [`vmf-wire-protocol.md`](../../re-notes/vmf-wire-protocol.md)
  and [`vehicle-data-bap-vgw.md`](../../re-notes/vehicle-data-bap-vgw.md).

## Values

Checked in one PQ car with left-hand drive:

| Value | Result |
|---|---|
| Speed, reverse gear, night mode, doors, trunk | follow the car |
| Engine speed, battery voltage, outside temperature, odometer, time | plausible values |
| Handbrake | stays `off` with a manual handbrake |
| Date | not sent by this car (`2000-00-00`) |
| Hood, wheel buttons, parking sensors | not checked |

A value the car does not send is shown as `-`. Other platforms (MQB) are not tested, and the
door names in particular may be wrong there.

## Build

`tools/vmfspy/build.sh <stock firmware tar>` builds the app and stages it at
`extracted/homebrew-apps/vmfspy/`. The tar is needed for linking against `libvmf_client.so`.
See [`reproducing.md`](../../docs/reproducing.md) for the toolchain.

## License

MIT, like the rest of this project. `stb_truetype.h` is public domain.

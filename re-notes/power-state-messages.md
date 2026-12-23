# Power state, ignition and clock messages

Status: **message layout confirmed from both ends** (sender and receiver code) in firmware
5532-based build 5.9.9.55, and against the independent notes in the `rcd330-fw` emulator
repository (`docs/ipc-and-vgw.md`). The reaction built on it (launcher
suspend and exit, `vmfspy`) is tested in the project emulator with the car-side processor's
own firmware, **not on a real unit**.

These travel on the VMF bus described in
[`vmf-wire-protocol.md`](vmf-wire-protocol.md). Any client can subscribe to them.

## Path

The controller on the car side (the VIP) sends messages over SPI to `opt/vgw`. `vgw`
renames group and event through a fixed table and puts them on the bus. `opt/pwr_agent`
subscribes to groups 11, 16, 17 and 162, acts on the raw power messages in group 16, and
broadcasts its result in group 12, where `opt/hmi` (`VPowerProxy`) picks it up.

## Messages

| Group, event | Direction | Payload |
|---|---|---|
| 16, `0x01` | car to `pwr_agent` | byte 0 selects: `1` gateway ready, `2` emergency off, `3` state change (`mode`, `reason`, `acc` follow), `4` system off request, `5` handled without a log line |
| 12, `0x01` | `pwr_agent` to all | `mode`, `reason`, `acc`; sent only when `mode` changes |
| 16, `0x03` | car to `pwr_agent` | byte 0 selects: `2` wake-up reason, `4` battery, `5` device status (4 bytes follow), `7` flash write count, `8` one byte passed on as 12, `0x0c`, `9` VIP version |
| 12, `0x04` | `pwr_agent` to all | the 4 device-status bytes. Byte 0: bits 0-1 accessory state (`m_ucACCStatus`), bits 2-3 ignition (`m_ucIgnitionStatus`) |
| 12, `0x02` | `pwr_agent` to all | wake-up reason, host wake-up type |
| 16, `0x06` | car to `pwr_agent` | clock: year (20xx), month, day, hour, minute, second, and a seventh byte stored but not decoded here |
| 110, `0x03` / `0x04` | `pwr_agent` to `hmi` | minute changed / clock was set |
| 143, `0x27` | `hmi` to car | sent by `onSendClockDisplayState`, among others |

`mode` values, from `pwr_agent`'s name table at `0x1ba1c`:

| Value | Name | Value | Name |
|---|---|---|---|
| 0 | `NONE` | 6 | `TEMP_ON` |
| 1 | `OFF` | 7 | `OFF_USER` |
| 2 | `STANDBY` | 8 | `PARTIALRUN` |
| 3 | `RUN` | 9 | `TRANSPORT` |
| 4 | `SLEEP` | 10 | `DEV_ACTIVE` |
| 5 | `ABNORMAL` | 11 | `ONE_MINUTE` |

`hmi` also accepts 12, which is not in that table. Its `PA_OUT_MODE_CHG` handler tests the
mode against the bit mask `0x1048` (modes 3, 6 and 12); a homebrew program can treat those
three as "the unit is on" and the rest as "leave the screen to the stock software".

`TEMP_ON` is the time after the ignition is switched off during which the unit stays on for a
few minutes (reported by the owner of a unit, 2026-12-23). The launcher treats it as "on", so
apps keep running; they are ended and the drives flushed when the mode changes to an off
state afterwards.

## Clock source

This settles the question left open in
[`vehicle-data-bap-vgw.md`](vehicle-data-bap-vgw.md): the car sends the time as group 16,
event `0x06`. `pwr_agent_vmf_rcv_network_rtc` checks the ranges, converts it with `mktime`,
and calls `settimeofday` when it differs by more than one second from the **previous time the
car sent** (kept at `0x1bb08 + 0xf0`), not from the system time.

Date and time are checked separately (`0xb370`-`0xb398`). When month or day is out of range,
the log says `Wrong date` and the current system date is kept while hour and minute are still
set. A PQ car was seen sending `2000-00-00 11:05` (2026-12-22): such a unit runs with a
date of 1970-01-01 and the correct time of day. A program must not take a small `time()` for
a clock that was never set.

Consequences for a program that sets the system clock itself:

- `pwr_agent` does not notice the change, so nothing is undone at once.
- The next car message more than one second away from the one before it sets the clock back.
- If the car sent the time exactly once a second, the difference would stay at one second and
  the clock would not be set again. How often a real car sends it is not known.
- A car that sends no valid time leaves a manually set clock alone.

## Evidence

Addresses are virtual addresses in `opt/pwr_agent` unless noted.

| What | Where |
|---|---|
| Subscribed groups `{11, 16, 162, 17}` | `0x12d84`, used at `0xedf8` |
| Dispatch by group | `0xef94`; group 16 enters `0xafe4`, jump table `0xb004` |
| State change, log line `Receive mode: %s, reason %d, acc state %d.` | `0xb6f8`; broadcast at `0xb80c` |
| Device status, broadcast as 12, `0x04` | `0xbac0` to `0xbae4` |
| Clock, `settimeofday` | `0xb2ac`, `0xb5e8` |
| `hmi` unpacking ignition and accessory bits | `opt/hmi` `0x5c750` to `0x5c760`, log line names both fields |
| `hmi` mode handler | `opt/hmi` `0x5c024`, mask at `0x5c0f4` |

## Gateway table

Resolved from `opt/vgw`, which is not stripped: `nw_gw_table_BIF2_towards_vmf_basic`
(`0x1321c`, 36 entries) and `nw_gw_table_BIF1_towards_ipcl_r013_78k0` (`0x132e0`, 44
entries). Each entry is 5 bytes: source group, source event, interface, new group, new
event. Nothing outside the first table reaches Linux from the car side by this route.

Car to Linux, as `car group:event -> bus group:event`:

`0:0 -> 188:0`, `1:1 -> 16:1`, `1:2 -> 16:2`, `1:3 -> 16:3`, `1:4 -> 110:1`,
`3:2 -> 80:2`, `3:3 -> 80:3`, `3:4 -> 16:8`, `5:0 -> 111:0`, `5:3 -> 81:0`,
`6:0 -> 162:0`, `6:1 -> 162:1`, `6:3 -> 162:2`, `6:4 -> 162:3`, `6:5 -> 162:4`,
`6:6 -> 162:5`, `6:7 -> 16:6`, `6:8 -> 162:6`, `6:10 -> 162:7`, `6:11 -> 162:8`,
`6:12 -> 162:9`, `7:1 -> 165:2`, `8:1 -> 116:0`, `8:2 -> 116:1`, `8:5 -> 16:7`,
`9:1 -> 16:4`, `10:0 -> 151:0`, `10:1 -> 151:1`, `10:2 -> 151:2`, `11:1 -> 153:0`,
`12:2 -> 112:1`, `12:4 -> 52:1`, `12:6 -> 30:1`, `12:8 -> 198:0`, `13:1 -> 144:0`,
`14:2 -> 16:5`

Vehicle data therefore arrives in groups 112, 162, 52 (climate) and 198 (telemetry for
`opt/exlap`, according to the `rcd330-fw` notes).

## Homebrew use

`tools/homebrew/hb_power.c` (`/opt/hb_power` in `--homebrew` builds) relays the mode to the
launcher, which suspends or ends the running app; behaviour in
[`../docs/running-homebrew-apps.md`](../docs/running-homebrew-apps.md), "Switching the unit
off". It is a separate dynamic program because the launcher is static.
`libvmf_client.so` uses `clock_gettime` without listing `librt` as a dependency, so a program
that loads it with `dlopen` has to link `librt` and `libpthread` itself.

Emulator results (`tools/emu/ui_power.sh`, `ui_power_spy.sh`):

| Input | Messages | Effect |
|---|---|---|
| Power button | mode 7, `acc` 1, ignition still 1 | launcher or app suspended, stock clock on screen |
| Power button again | mode 3 | resumed |
| Ignition on to accessory only | mode 6, ignition 0, `acc` 1 | none: the unit keeps playing |
| Ignition off | mode 2, `acc` 0, then `16, 0x01` system off request | app ended, drives flushed, launcher closed, in about 1 s |

After ignition off the emulated unit did not come back when the ignition was switched on
again within 30 s, so waking was not tested. How long a real unit stays powered after
ignition off is not known.

The emulator does not display the overlay plane (fb1): with fb0 painted black, a running
app that draws on both disappears from its screenshots. Hiding the overlay on suspend and
showing it on resume are therefore confirmed only from the driver's answers and the content
of fb1, not by picture.

The overlay plane's state is read with `MXCFB_GET_FB_BLANK`, `_IOR('F', 0x2B, uint32_t)`.
Earlier launcher code used `0x2A`, which returns the pixel format, so its check for an
overlay already in use never triggered.

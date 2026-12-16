# RDS pipeline: tuner chip → VIP → HMI (recon, 2026-12-08)

How RDS data actually reaches the screen, traced end to end. This **supersedes the
"RDS display (HMI) — why it is clunky" section of
[`rds-and-media.md`](rds-and-media.md)**, several of whose claims were wrong (see
[Corrections](#corrections-to-the-earlier-notes)).

Sources: `vipImage.bin` 5624 (RH850; Ghidra export in
`extracted/vip-decompiled-5624/`, the VIP image the builds flash) and stock
`opt/hmi` from the 5532 package (sha256 `44ccad42…30a6f2`; Ghidra). Addresses are
for those two binaries. Apart from the `--rds-below` section, which was run in the emulator, this is
static analysis; nothing has been checked on the car.

## Summary

- **There is no RadioText anywhere in this unit.** The VIP only decodes RDS group
  type 0 (station name, PS). Group 2 (RadioText) is dropped at the VIP, and there
  is no message that could carry it to the HMI.
- **The VIP already debounces the PS**: a name is sent to the HMI only when all 8
  characters have been received identically twice in a row, and only when it
  differs from the last name sent.
- Tuner status frames are **event-driven, not periodic**, so the HMI is not
  redrawing on a timer.
- The HMI widget called `m_pRadioText` shows the **8-character PS**, not RadioText.
- Which field shows what depends on the HMI **region mode** (0 China, 1 EU/ROW,
  2 NA), a persisted value read from PSS at boot.

## VIP side (`vipImage.bin` 5624)

### RDS block dispatcher — `0x30bb6`

Called from the tuner task `0x32c10` on event bit `0x08` with one RDS block
(`0x3075e` dequeues it). Low 3 bits of the first argument select the block:
`0` = A (PI) → `fedeb3ce`, `1` = B → `fedeb3d0`, `2`/`3` = C/C' → `fedeb3d2`,
`4` = D → `fedeb3d4`. Gated on `fedeb3c9 & 1` (RDS enabled, toggled by `0x30b40`,
reached from the HMI command handler `0x335c0` case 4).

The only consumer of blocks B and D is:

```c
if ((fedeb3ca & 2) && (fedeb3d0 & 0xf000) == 0 && (fedeb3ca & 8) &&
    !(fedeb3cb & 2) && !(fedeb3cb & 8))
    FUN_00030e18(fedeb3d0, fedeb3d4);      /* block B, block D */
```

`(blockB & 0xf000) == 0` is **group type 0 only** (0A/0B: PS, plus TA/AF). Every
other group, including 2A/2B RadioText, is ignored. Block A goes to `0x30da2`
(PI tracking, same-PI-twice filter).

### PS assembly and debounce — `0x30e18`

`param_1` = block B (low 2 bits = segment address 0..3), `param_2` = block D (the
two characters). Three 8-byte buffers:

| Buffer | Role |
|---|---|
| `fedeb3de` | current reception |
| `fedeb3e6` | previous reception |
| `fedeb3d6` | last PS sent to the HMI |

Per segment: previous ← current, current ← new characters (`0x00` becomes space).
If a segment differs from its non-zero previous value, the whole previous buffer is
zeroed. A PS is accepted only when **all 8 characters are non-zero and equal to the
previous reception**. Then:

- `0x30d42`: every character must be in `0x20..0x7f`. **A PS containing any other
  byte is never sent** (so a name with a non-ASCII character never appears).
- `0x30d74`: if equal to the last PS sent, nothing happens.
- Otherwise it becomes the last-sent PS and `0x3536c` runs (or, when `fee008c6` is
  set — autostore/list scan, hypothesis — `0x331d8`/`0x331fc` instead).

Consequence for "dynamic PS" stations (name field used as a scrolling ticker,
common in North America): each 8-character frame is shown only if the station
repeats it at least twice, and it replaces the previous frame in one step. Frames
sent once are skipped. That is inherent in showing PS and is not a bug.

### PS publish and expiry

- `0x3536c(ps)`: copies PS to `fee008ba`, updates station-list names (`0x324d8`),
  sends the status frame (`0x3185e`), and loads the expiry timer
  `fee008a4 = fee0089c * 0xe5`.
- `fee0089c` is the engineering-menu parameter **"Non RDS detect (sec)"**, default
  `0x78` = 120 (set in `0x3767a`). Identification: the neighbouring defaults
  `fee0089e = 500`, `fee008a0 = 6`, `fee008a1 = 10`, `fee008a2 = 10` match the next
  entries on the HMI "AM/FM Timer" engineering page in order ("Timer speed tune
  trigger (msec)", "n speed tune trigger", "…multipier FM", "…multipier AM";
  strings at `opt/hmi` file offset `0x426938` onward). Confirmed by that ordering,
  not by tracing the parameter message.
- The timer is decremented in the tuned-state handler `0x34adc` (state 1) **only
  while `fedeb3ac == 0`**. `fedeb3ac` is set by `0x30830` when the tuner status
  bits and level (`0x3861c() >= 0x2e`) look good, and cleared after 6 bad polls. So
  it counts accumulated *bad-reception* time. On expiry `0x353c2` zeroes the PS
  buffers and sends a status frame with an empty PS.
- The timer is reloaded only when a *new* PS is published. For a station with a
  fixed name, bad-reception time accumulates for as long as the station stays tuned; once it
  totals the timeout the name is dropped, and it returns after two clean
  receptions (hypothesis from the code: a few seconds; tick length not measured).

### Status frame — `0x3185e`

Builds IPCL `05 00 3d` + 14 bytes: `[freq_lo, freq_hi, ps[8], band, active_preset,
state, 0]`. Suppressed while state `fee00868 == 9` (autostore). 16 call sites, all
event-driven (tune, seek state, band, preset, PS change/expiry) plus a retry flag
(`fee00878 & 1`) serviced by `0x363ac`. **Not periodic.**

## HMI side (`opt/hmi` 5532)

### `VTunerMainPage::ReceiveMsg` — `0x121ad8`

Handles VMF group `0x6f` by item code (`param_2[10]`):

- `0x3d` — status: copies the 14 bytes into the page impl (`+0x54` freq, `+0x56`
  PS[8], `+0x5e` band, `+0x60` state) and calls `UpdateStationInfo`.
- `0x3e` — band changed.
- `0x3f` — **preset table** (72 bytes = 36 × `uint16`, `VTunerData` `0x199278`),
  then redraws presets (`0x1232e4`) and calls `UpdateStationInfo`. Not RadioText.

### `VTunerMainPage::UpdateStationInfo` — `0x12226c`

Two text widgets: `m_pStationName` (impl `+0x13c`) and `m_pRadioText` (`+0x140`).
`FUN_00347498` = `VAppConnectProxy::GetRegionMode()` (`return this->+0x24`).

| Region mode | `m_pStationName` (large) | `m_pRadioText` (small) |
|---|---|---|
| ≠ 2 (China, EU/ROW), FM | always the frequency, `"%.1f MHz"` | the 8-char PS, or empty |
| ≠ 2, AM (`band >= 3`) | frequency, `"%1 kHz"` | empty |
| 2 (NA) | the PS when present, otherwise the frequency | always empty |

There is no change detection, but since frames only arrive on real events that
costs nothing visible. In region mode 2 the large field switches between name and
frequency whenever the VIP publishes or expires a PS.

### Region mode — `VAppConnectProxy +0x24`

- Constructor `0x3482f8` sets it to `1` (EU/ROW).
- `VAppConnectProxy::RecieveVmfMsg` `0x34ac5c`: on group `0x72` or `0x8d`, event 4,
  with `pData[2] == 0`: `+0x24 = pData[3]`, `+0x28 = pData[5]`. That is the reply
  to the PSS read issued by `0x3476a8`.
- So it is a persisted coding value. Which diagnostic coding byte feeds that PSS
  record has **not** been traced (it is written by `opt/diag`). It is used in ~400
  places in the HMI (layout, accent colour, vehicle list), so changing it globally
  is not a tuner-only change.

**Unknown: which mode the car is in.** With mode 1 the name sits in the small line
under the frequency; with mode 2 it replaces the frequency.

## Station name below the frequency — `--rds-below` (2026-12-08)

The car runs region mode 2 (confirmed by the owner: the name replaces the
frequency), and so does the emulator with stock firmware. The owner wants the
frequency kept and the name underneath.

Patch, `opt/hmi` (stock md5 `85eebc48bcb6…`), in `UpdateStationInfo`:

```
0x122298  bl   0x347498        ; GetRegionMode()
0x12229c  cmp  r0, #2
0x1222a0  beq  0x122628        ; e0 00 00 0a  ->  00 00 a0 e1 (nop)   file offset 0x11a2a0
```

With the branch gone every region takes the mode-0/1 path: frequency in
`m_pStationName`, PS in `m_pRadioText`. Nothing else that reads the region mode is
touched. Applied by `tools/rcd330_patcher.py --rds-below` (needs `--full`).

**Emulator result** (`tools/emu/capture.sh --ui tools/emu/ui_tuner.sh`, stock left,
patched right): the name moves to the small line and the frequency stays. The small
widget exists and is positioned sensibly in the mode-2 page layout.

![stock vs patched tuner page](img/rds-below-compare.png)

Not covered by that run: AM (the stub ignored the AM tune command, so the last
frame repeats the FM one), a station with no PS (the stub always supplies a name),
and the real car. The preset tiles show nonsense frequencies because the stub
sends text in the preset frame; that is the stub, not the patch.

## Possible improvements and their cost

| Change | Where | Size / risk |
|---|---|---|
| Raise "Non RDS detect (sec)" so names survive poor reception longer | Engineering menu → AM/FM Timer; no patch | None. Whether the value persists across power cycles is untested. |
| Show the PS in the large field (or the reverse) regardless of region mode | `opt/hmi`: the `GetRegionMode() == 2` test inside `0x12226c` | Small byte patch, tuner page only. Testable in the emulator. |
| Hold the last PS instead of falling back to the frequency (mode 2 layout) | `opt/hmi` hook around `0x12226c`, or VIP expiry constant | Small to medium. |
| Accept PS with non-ASCII characters | VIP `0x30d42` (range check) plus HMI charset handling | VIP code patch; needs a VIP flash. |
| Real RadioText | VIP: new group-2 decoder, 64-char buffer, new IPCL item. `opt/vgw`: confirm it forwards an unknown item. HMI: new handler and a scrolling widget | Large. New RH850 code in the VIP image, flashed to the car; the emulator's VIP stub cannot validate the decoder. |

## Corrections to the earlier notes

- "VIP emits PS and RadioText in the `0x3d`/`0x3f` frames" — wrong. `0x3f` is the
  preset table; RadioText is never decoded. (The emulator's simple VIP stub,
  `qemu/hw/misc/rcd330_vip.c`, does put text in a `0x3f` frame; that is a stub
  inaccuracy, not firmware behaviour.)
- "No change detection → flicker on every RDS frame" — the HMI indeed does not
  compare, but frames are event-driven and the VIP sends a PS only on change.
- "No PS debounce" — the VIP debounces (twice-identical rule).
- "Name field flaps between frequency and PS" — only in region mode 2, and only
  when the VIP publishes or expires a PS.
- "`Non RDS detect` consumer not traced" — it is the VIP PS expiry timer above.

## Open items

1. ~~Which region mode the car runs~~ — mode 2 (owner, 2026-12-08).
2. Car test of `--rds-below`; AM and no-PS cases.
3. Tick length of the expiry timer, and whether the engineering-menu value is
   persisted.
4. Which coding byte sets the region mode (`opt/diag` → PSS).

## Builds carrying `--rds-below`

`5.9.9.20` (debug) and `5.9.9.21` (end-user), same options as 5.9.9.18/19 plus
`--rds-below`; patched `opt/hmi` md5 `f1d9860d24c6…` before the debug build's
add-needed. Both booted in the emulator and showed the name under the frequency in
the tuner scenario (2026-12-08). Media playback was not re-run on these two; the
only difference from 5.9.9.18/19 is the one instruction in `opt/hmi`. Not yet
tested in the car.

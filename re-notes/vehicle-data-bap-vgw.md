# Vehicle data: the BAP channel, VGW gateway, and homebrew-listener feasibility

What this unit receives from the rest of the car beyond the already-known time/outside
temperature/reverse gear, where it comes from, and whether a homebrew app could read
it independently — the owner's own reference point being MQB-generation VW units'
"Car" section (fuel economy, driving data). Checked 2026-12-21 from firmware build
5.9.9.53's extracted package (same extraction used by
`usb-hub-device-detection.md` (not published yet) and
`private/re-notes/retroarch-frontend-feasibility.md`, not published).
Nothing here was tested on a unit or in the emulator — static analysis only.

## Two separate IPC mechanisms exist in this firmware — don't conflate them

`opt/connect_mgr`'s own `race_msg_queue_*`-based messaging (already fully traced in
`usb-hub-device-detection.md` for its unrelated USB-device-notify purpose) is a
**different mechanism** from the one vehicle data travels over. Vehicle data uses
**VMF** (`libvmf_client.so`, functions prefixed `nw_vmf_*`), a UDP-socket-based
publish/register IPC bus (`nw_vmf_ipc_send`/`nw_vmf_ipc_receive`, socket names like
`/tmp/127.0.0.1...`, per-client registration keyed by a `vmf_client_id`). Both
`opt/hmi` and `opt/vgw` link `libvmf_client.so`. So does `connect_mgr`, for other traffic
(an earlier version of this document said it did not).

## `opt/vgw`: the CAN/vehicle-bus ↔ VMF translator

Confirmed from its own symbol table (unstripped — real function names, unlike most
binaries in this firmware):

- Talks to a vehicle-gateway microcontroller over SPI via `libHAL.so.1`'s
  `spi_ipcl_init`/`_read`/`_write`/`_close`, using a named protocol
  `ipcl_r013_78k0` — "78K0" is a Renesas/NEC 8-bit MCU family, suggesting a
  **separate, simpler gateway chip** from the RH850/V850 VIP that
  [`vip-tuner-bandplan.md`](vip-tuner-bandplan.md) already reverse-engineered for
  radio band-plan purposes — same general "real-time microcontroller handles
  vehicle I/O, relays to Linux" architecture, but not necessarily the same chip.
- Bidirectional translation tables between that protocol and VMF
  (`nw_gw_table_ipcl_r013_78k0_to_vmf_basic_{find,sort,transfer}` and the reverse
  pair): a binary-search lookup (`nw_gw_table_ipcl_r013_78k0_to_vmf_basic_find`,
  confirmed via pseudocode) over 5-byte-stride records keyed by a 2-byte composite
  ID. The table contents (36 entries from the car, 44 toward it) are listed in
  [`power-state-messages.md`](power-state-messages.md), "Gateway table".
- Registers for exactly **3** VMF "basic" message groups
  (`nw_vgw_vmf_basic_get_message_list` returns a pointer to
  `vgw_vmf_bif_message_group_list` and the count `3`) — the group IDs are
  143, 141 and 124.
- Has its own dedicated power-handling thread
  (`nw_gw_pwr_create_thread`/`nw_gw_pwr_thread`/`nw_gw_pwr_send_pwr_msg`) — noted for
  whoever is tracing the ignition/power-state signals (a parallel, separate
  investigation at the time this was written), not pursued further here.

## Payload formats on a PQ car

Measured 2026-12-22 in the project emulator, which runs the car-side processor's own
firmware (`vipImage.bin`) with PQ coding. `tools/emu/ui_cardata.sh` changed one simulated
CAN input at a time while `tools/vmfspy/` logged the bus. CAN contents come from the
emulator, so an entry shows how the unit's firmware converts a value, not that a given car
sends it. Multi-byte values are big-endian; `d0` is the first payload byte.

| Group, event | Content | Input that changed it |
|---|---|---|
| 162, 0 | `d0-1` speed in 0.01 km/h; `d2-3` engine speed in 0.25 rpm | 50 km/h gave `13 88`; 2500 rpm gave `27 10` |
| 162, 2 | `d0` handbrake | handbrake on/off |
| 162, 3 | `d0` accessory (S), `d1` ignition (15), `d2` lights (58) | lights on/off |
| 162, 5 | `d0` light sensor, `d1` outside temperature (`d1 / 2 - 50` C), `d2` unit flag, `d3` temperature not valid, `d5` night (follows the lights) | light sensor, temperature, lights |
| 162, 6 | `d5` trunk, `d6` reverse gear, then software version strings | reverse gear (`d6`) |
| 162, 9 | `d0` = 4: doors rear left, rear right, front passenger, driver, then two bytes that are `ff` (not available) on PQ | the emulator's door 1 (`d1`); order from a PQ car and the firmware, see below |
| 112, 1 | `d0` = 1 and 3: four parking distances each | parking sensors |
| 12, 5 | `d1-2` battery voltage in 0.01 V | 11.8 V and 12.6 V |
| 16, 6 | clock | date and time |
| 16, 3 | `d0` = 6: speed again, in 0.01 km/h | speed |
| 198, 0 | telemetry for `opt/exlap`: `d0` = 1 (value), `d2` signal, `d3-6` value; `d0` = 2 is a status message | see below |

Signals in group 198 that followed an input: `bd` outside temperature (raw, as above),
`c0` engine speed (0.25 rpm), `ae` reverse gear, `e4` display dimming in percent, `e8`,
`e9`, `ea` hour, minute, second, `fd` date and time. Also present, but unchanged by any
input tried: `ac`, `ad`, `bf`, `c1`, `c3`, `de`, `e0`, `e2`.

**Correction (2026-12-23): door order.** On PQ the bytes are `d1` rear left, `d2` rear right,
`d3` front passenger, `d4` driver; `d5` and `d6` are always `ff`, and the trunk comes with
162, 6 (`d5`). Two independent sources agree:

- a left-hand-drive car, where each door was opened in turn;
- the car-side processor: `0x2d7ba` fills the message from CAN `0x470` byte 1 in the order
  bit 2, 3, 1, 0 (`0x2e73c`, `0x2e74c`, `0x2e75c`, `0x2e76c`), and the CAN database calls
  bits 0 to 3 `Fahrertuer`, `Beifahrertuer`, `Tuer_hinten_links`, `Tuer_hinten_rechts`.

The front doors are therefore driver and passenger, not left and right: in a right-hand-drive
car they are expected the other way round (not tested). Other platforms get their doors from
other CAN messages and were not checked. The earlier order (front left, front right, rear
left, rear right) came from the `rcd330-fw` notes; the emulator could not show the error,
since its PQ door inputs carry names from the same project.

### Checked in a car (PQ, manual handbrake, 2026-12-22)

| Value | Result |
|---|---|
| speed, reverse gear, night mode, doors, trunk | follow the car |
| engine speed, battery, outside temperature, odometer | plausible values on screen (888 rpm at idle, 13.47 V, 6.5 C) |
| handbrake (162, 2) | stays off with a manual handbrake. Hypothesis: only sent for an electronic one, or on a message this car does not have |
| clock (16, 6) | year 2000, **month 0, day 0**, correct hour and minute |
| light sensor | 0 at night |
| steering-wheel keys, parking sensors | not fitted in this car, so not checked |

The outside temperature on PQ is therefore the older path (162, 5). The `0x55` signal in
group 112 did not appear.

The `rcd330-fw` notes describe three of these differently: `162, 2` as parking-aid status,
`162, 3` `d2` as the starter clamp (50), and engine speed without a scale. The table above
is what was observed. Fields it lists without a matching input (trunk, the other doors,
the unit and not-valid flags) come from those notes. The simulated trip values and climate
inputs produced no bus message.

## `opt/hmi`'s `VBAPProxy`: the actual vehicle-data catalog

**BAP** is a real, named VW platform protocol (confirmed from the class name
`VBAPProxy`, its source path `control_logic/subsystem/bap/vbapproxy.cpp`, and log
lines like "BAP lib version:"/"BAP SSW version:" — this is standing VW-platform
terminology, not something invented for this unit). A direct string search of
`opt/hmi` for `On(Set|Get|Req|Send)BAP*` found **81 distinct message handlers** —
far beyond time/temperature/reverse-gear. Relevant to the owner's "Car section"
question:

These are **senders**, from the head unit to the car: each one builds a message and calls
`VBaseProxy::SendVmfMsg`. The names show which settings and values the software knows
about. Incoming data is handled elsewhere; see "Incoming signals" below.

| Handler | Likely meaning |
|---|---|
| `OnSetBAPDigitalSpeed` | real-time vehicle speed |
| `OnSetBAPAveSpeed` | average speed (trip computer) |
| `OnSetBAPAveConsume`, `OnSetBAPCurConsume`, `OnSetBAPConvenConsume` | average/current/"convenience" fuel consumption |
| `OnSetBAPDistanceTravel`, `OnSetBAPTravelTime` | trip distance/time |
| `OnSetBAPRefuelAmount` | fuel added on refueling |
| `OnSetBAPOilTemp` | oil temperature |
| `OnSetBAPEcoTips` | eco-driving tips |
| `OnSetBAPSpeedWarn` | speed-warning threshold |
| `OnSetBAPResetDriveData`, `OnSetBAPResetDrivingAssistance` | trip-computer reset |
| `OnSetBAPUnits{Consumption,DistanceAndSpeed,Pressure,Temperature,Volume}` | unit preference (metric/imperial) per category |

**Clock source (2026-12-22)**: the car sends the time as group 16, event `0x06`, and
`opt/pwr_agent` sets the system clock from it; see
[`power-state-messages.md`](power-state-messages.md). `VBAPProxy::OnSetDateCmd` and
`OnSetTimeCmd` go the other way: they send a date (`0x500248f`) and a time (`0x400248f`,
both group 143, event `0x24`) toward the gateway. Earlier versions of this document first
described those two as the source, and then the source as unknown.

No equivalent `OnSetBAP*Temp`-style handler for the dashboard's outside/ambient
temperature reading was found under `VBAPProxy` by name — only `OnSetBAPOilTemp`
(engine oil) and `OnSetBAPClimateRearTemperature` (climate-control setpoint), neither
of which is an ambient-air reading. A separate class, `VPowerProxy`, has a
`PA_OUT_VIP_TEMPERATURE` message (`eTempState`/`tmode`/`disp`/`mech` parameters), and
those parameter names read as the head unit's own internal thermal-protection state,
not a vehicle sensor reading.

**The outside-temperature source, confirmed (2026-12-22)**: the top-right corner
widget is drawn by `VBasePage::UpdateHeadlineDisplay` (confirmed from its own
error-log call naming `display/page/base/basepage.cpp`/`UpdateHeadlineDisplay`) — a
*base*-page method, which is why it can refresh a persistent corner widget on every
screen rather than being tied to one page. It calls a lazy-singleton accessor at
`0xafb84` (classic `if (cached) return cached; operator_new(...); construct; cache`
shape) that sits immediately next to `VBAPProxy::OnSetDateCmd` (`0xafd80`) and
`OnSetTimeCmd` (`0xafe28`) in the same compilation unit — this singleton **is the
`VBAPProxy` instance**, the object that also
holds the other BAP data. The getter it then calls
(`FUN_000b6cc8`) reads a signed 16-bit field at `this+0x59e`, gated by a validity
byte at `this+0x5a1`, returning sentinel `-1000` when that byte is clear ("no data
yet"); the caller then divides by 10.0 (storage is tenths of a degree) and branches
on a unit-preference flag to format °C vs °F — consistent with the
`OnSetBAPUnitsTemperature` preference handler already catalogued above. This
conclusively overturns the `VPowerProxy` hypothesis: the displayed outside
temperature comes from **`VBAPProxy`**,
not from internal thermal-protection state.

## Incoming signals

`VBAPProxy::RecieveVmfMsg` (`FUN_000b9970`) decodes incoming data. Most of it is **group
112, event 1**, where payload byte 0 selects the signal. The jump table at `0xb9a74` has
186 entries, 159 of them handled.

| Signal | Payload after the selector |
|---|---|
| `0x01`-`0x04` | parking distance front, right, rear, left (four values each) |
| `0x05`-`0x08` | parking sensor defects front, right, rear, left |
| `0x09` | trailer connected |
| `0x11`-`0x14` | dimming; lighting front, doors, foot space |
| `0x55` | **outside temperature**: signed 16-bit big-endian tenths of a degree, unit flag (non-zero is °F), valid flag |

Names other than `0x55` come from the handler's log strings. Later signals reuse the same
few strings, so those strings do not identify them.

There is a second outside-temperature path, **group 162, event 5**: payload byte 1 is the
temperature as `value * 0.5 - 50` °C and byte 2 is the unit flag. The title bar uses the
group 112 value when a platform mode (`FUN_0005a0a0`) equals 2, and the group 162 value
otherwise. Which mode this unit runs in was not determined.

**Full handler list, confirmed (2026-12-22)**: a regex string search
(`^On(Set|Get|Req|Send)BAP\w+$`, case-insensitive) against the same build found 85
string matches (two names — `OnSetBAPWindowHeaterOnOff` and
`OnSetBAPSteelWheelHeaterOnOff` — each appear at two separate addresses, not
re-verified as distinct overloads vs. duplicate string literals), grouped here by
what they actually control:

- **Trip computer / driving data**: `OnSetBAPResetDriveData`, `OnSetBAPCurConsume`,
  `OnSetBAPAveConsume`, `OnSetBAPRefuelAmount`, `OnSetBAPConvenConsume`,
  `OnSetBAPEcoTips`, `OnSetBAPTravelTime`, `OnSetBAPDistanceTravel`,
  `OnSetBAPAveSpeed`, `OnSetBAPDigitalSpeed`, `OnSetBAPSpeedWarn`,
  `OnSetBAPOilTemp`, `OnSetBAPResetDrivingAssistance`
- **Climate control** (the largest group — AC, seat/wheel/window/park heaters,
  rear-zone sync): `OnSetBAPClimateAutoWinHeater`, `OnSetBAPClimateSWHeater`,
  `OnSetBAPWindowHeaterOnOff`, `OnSetBAPSteelWheelHeaterOnOff`,
  `OnSetBAPSteelWheelHeaterAutoOnOff`, `OnSetBAPClimateACSetup`,
  `OnSetBAPClimateAutoAirCirculation`, `OnSetBAPClimateAutoAuxiliaryHeater`,
  `OnSetBAPClimateSeatWheelHeater`, `OnSetBAPClimateWindowHeater`,
  `OnSetBAPClimateSteeringWheelHeater`, `OnSetBAPClimateParkheaterStatus`,
  `OnSetBAPClimateParkheaterMode`, `OnSetBAPClimateCMD`,
  `OnSetBAPClimateTimerDuration`, `OnSetBAPClimateTimerAdjust`,
  `OnSetBAPClimateParkheaterTimerSelect`, `OnSetBAPClimateSeatHeaterLevel`,
  `OnSetBAPClimateOFF`, `OnSetBAPClimateSYNC`, `OnSetBAPClimateRearLock`,
  `OnSetBAPClimateRearTemperature`, `OnSetBAPAirClean`
- **Parking sensors / assist / tires**: `OnSetBAPTiresConfirm`,
  `OnSetBAPPdcAvctive`, `OnSetBAPPdcFrontVolume`, `OnSetBAPPdcFrontFreq`,
  `OnSetBAPPdcRearVolume`, `OnSetBAPPdcRearFreq`,
  `OnSetBAPResetParkAssistantsSetting`, `OnSetBAPFpaPopUp`, `OnSetBAPOPSPopUp`,
  `OnSetBAPReadFPALength`, `OnSetBAPReadFPAConfig`, `OnSetBAPChangeFPAConfig`
- **Doors / windows / locks / mirrors / wipers**: `OnSetBAPWdwAutoClose`,
  `OnSetBAPDoorOpen`, `OnSetBAPAutoLock`, `OnSetBAPAutoUnlock`,
  `OnSetBAPAlarmSystem`, `OnSetBAPIntMonitorSystem`, `OnSetBAPSyncMirrorAdj`,
  `OnSetBAPLowerMirrorReverse`, `OnSetBAPFolderInPark`, `OnSetBAPAutoWiper`,
  `OnSetBAPAutoWiperReverse`
- **Reset / personalization**: `OnSetBAPResetLightSetting`,
  `OnSetBAPResetSightSetting`, `OnSetBAPResetOpenCloseSetting`,
  `OnSetBAPResetMFASetting`, `OnSetBAPResetClimateSetting`,
  `OnSetBAPResetAmbiance`, `OnSetBAPResetSeats`, `OnSetBAPResetPersonalization`,
  `OnSetBAPUserProfileAction`
- **Units / locale / system**: `OnSetBAPUnitsDistanceAndSpeed`,
  `OnSetBAPUnitsTemperature`, `OnSetBAPUnitsVolume`, `OnSetBAPUnitsConsumption`,
  `OnSetBAPUnitsPressure`, `OnSetBAPSetLanguage`, `OnSetBAPSummerTime`,
  `OnsetBapSelectProfile`, `OnSetBAPAccountActive`, `OnSetBAPInfo`,
  `OnGetBapVersionInfo`, `OnSetBAPEolResponse`, `OnSetBAPHMIStartUp`
- **Connectivity / signal**: `OnSendBapConnectStatus`, `OnSendBapBtStatus`,
  `OnSendBapPhoneSupport`, `OnSendBapSignal`, `OnsetBapEscStatus`

Two names break the otherwise consistent `OnSetBAP*` casing (`OnsetBapEscStatus`,
`OnsetBapSelectProfile` — lowercase `s`/`Bap`), suggesting a different origin
(later addition, different author, or ported from another platform module) from
the other handlers, which otherwise look machine-generated from one template.

This confirms a far broader vehicle-data and vehicle-control channel (climate
control, parking sensors, doors/windows, personalization/user profiles, tire
configuration, light/ambiance/MFA reset commands) than this project had
previously looked at.

**Matching UI page classes exist in the same binary**: `VCarMfaPage` (MFA =
Multi-Function display, VW's own term for the trip-computer/driving-data screen),
`VCarSetupPage`, `VCarPdcSetupPage`, `VCarServiceIntervalPage`,
`VCarIndividualProfileSetupPage`, `VCarOpenClosePage`, `VCarSightPage`, three tire
pages, and an `HMI_CAR` log category. The literal string **`"Driving data"`** is
present — the same terminology the owner described from MQB units. This confirms the
**code for a "Car" section exists in this firmware**, not just the data channel
underneath it.

**Not confirmed**: whether this Car/MFA section is actually reachable from the menu
on this specific unit's build/region configuration, or hidden/disabled the way the
NA tuner region preset was found to be present-but-unselected in
`vip-tuner-bandplan.md`. Worth checking directly on the real unit.

## Feasibility for a homebrew app to read this independently

The client API, message envelope and broker behaviour are documented in
[`vmf-wire-protocol.md`](vmf-wire-protocol.md). `tools/vmfspy/` is a homebrew app built on
them. It has not run on a unit yet.

## No direct CAN bus access from Linux (confirmed 2026-12-22)

Checked directly on real hardware over the net-shell SSH link: `CONFIG_CAN is not set` in
the running kernel's own `.config` (extracted via the `IKCFG_ST` marker, same technique as
`usb-ethernet-remote-shell.md` and `android-auto-carplay.md`) — not merely unloaded, never
compiled in. Consistent with that: no `can0` (or any) CAN network interface, no CAN kernel
modules in `lsmod`, no `/dev/can*` node, and no CAN entry anywhere under
`/proc/device-tree`. This rules out SocketCAN or any other direct-from-Linux CAN access on
this unit as currently built, confirming rather than just assuming the premise this whole
doc's VMF/BAP investigation is built on: raw CAN frames are not exposed to Linux at all.

What is present: `/dev/spidev0.0`, with SPI masters `spi0` and `spi1` live under
`/sys/class/spi_master`. This matches `opt/vgw`'s own `spi_ipcl_init`/`ipcl_r013_78k0`
calls into `libHAL.so.1` for its link to the separate "78K0" gateway microcontroller (see
"`opt/vgw`: the CAN/vehicle-bus ↔ VMF translator" above) — that gateway, not the i.MX6
Linux side, is the one actually wired to the vehicle's CAN bus, forwarding only whatever
pre-decoded BAP messages it chooses to send over this SPI link.

## Open

- VGW's translation table contents (the actual message/signal IDs it carries) were
  not decoded — the lookup function is understood, its backing data was not located.
- The 3 VMF message group IDs `vgw` registers for were not resolved to names.
- The reverse-gear signal specifically was not traced to its exact message ID this
  pass. No existing doc in this project covers it (checked
  `android-auto-carplay.md`, which turned out not to mention reverse gear or RVC at
  all, despite seeming like the likely place) — a plain string search of `opt/hmi`
  for `reverse`/`gear` found only a diagnostic log line ("Last restart: Reverse
  gear"), not a message-ID constant.
- No `OnSetBAPRpm`-style handler (or anything else naming engine RPM) was found among
  the 81 — RPM may not be exposed via BAP at all on this platform, or may be named
  differently; not confirmed either way.
- Whether the Car/MFA UI section is reachable in the menu on this specific unit is
  unconfirmed — worth checking directly.
- **Tooling note for future sessions**: mid-investigation, this session's REA/Ghidra
  binary session was silently reassigned to a different target binary by a
  concurrently-running parallel investigation sharing the same bridge process,
  requiring an explicit re-`open_binary` to recover. If running parallel RE forks
  against REA tools, re-confirming the bound target before trusting a result is worth
  doing, especially after a gap — the tool gives no visible warning when another
  agent's call has changed the active binary.

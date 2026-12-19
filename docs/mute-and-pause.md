# Mute and pause coupling on media sources

**Status: static analysis only, patch proposal, nothing built.** Derived from Ghidra
decompilation and disassembly of the stock 5532 package
(`std_plus_pss-6.5inch_5532_VW_PQ_ROW`). No firmware was built, no byte was patched, the
emulator was not used (a run by another task held the fixed ports), and **nothing here
was tried on a real unit**. Every statement below is marked as confirmed by decompilation
or as a hypothesis.

> **Update (second pass).** The unit this work is for has no mute key: muting is done by
> turning the volume to 0, and the main complaint is Bluetooth audio going silent when
> the phone's player pauses. The mute-key path below (key codes `0x5d` / `0x9d`) is
> therefore background, not the target. The sections
> "[Bluetooth audio: phone pause mutes the unit](#bluetooth-audio-phone-pause-mutes-the-unit)",
> "[Volume 0 pauses playback](#volume-0-pauses-playback)" and
> "[Recommended minimal patch set](#recommended-minimal-patch-set)" were added for these
> cases; the last one supersedes "Patch options" as the recommendation. Statements
> overtaken by the second pass are marked "superseded" in place.

Binaries examined:

| File | SHA-256 (first 12) | Load base | File offset of a code address |
|---|---|---|---|
| `opt/hmi` | `44ccad4211fc` | `0x8000` | `vaddr - 0x8000` |
| `opt/audio_proc` | `8d94e46c4380` | `0x8000` | `vaddr - 0x8000` |
| `opt/media` | `6ac7213b4f27` | `0x8000` | `vaddr - 0x8000` |
| `opt/bt` (second pass) | `f1fdf228ed28` | `0x8000` | `vaddr - 0x8000` |

`opt/hmi` is byte-identical in the 5532 and 5624 packages
([firmware-5532-vs-5624.md](firmware-5532-vs-5624.md)), so the `opt/hmi` addresses
below hold for both. Function names are taken from the log strings each function passes
to `printlog` (file name, function name, line), which the binary keeps.

## Result

Both directions of the coupling are implemented in **`opt/hmi`**, in ordinary
straight-line code, with no setting behind them:

- **Pause sets the mute state**: `VMediaProxy::ControlHMIPlayMode` (`0xd7a08`) takes a
  flag as its third argument; when it is 1 the function ends by sending the mute request
  to the audio manager (pause) or the unmute request (play). The on-screen pause button
  passes 1. Confirmed by decompilation.
- **Mute pauses playback**: the handler of the mute key, `VPowerProxy::VIPKeyControl`
  (`0x576b0`, key codes `0x5d` / `0x9d`), calls `ControlHMIPlayMode(0, 0, 0)` before
  sending the mute request when the active source is a media source, and
  `ControlHMIPlayMode(1, 0, 0)` on unmute. In addition, the receiver of the audio
  manager's mute status, `VAudioProxy::RecieveVmfMsg` (`0x49f24`), pauses the media
  source again when the status arrives. Confirmed by decompilation.

`opt/audio_proc` (the audio manager) only executes the request and reports the state
back; it does not pause anything and no other process was found to ask it for this mute.
`opt/media` does not receive the mute at all: its only mute message is a request it
sends itself. The VIP is not involved in the decision; it delivers the key code and
executes the DSP mute.

## Processes and messages

```
VIP --- key code (sub-id 0x83) ---> opt/hmi  VPowerProxy::RecieveVmfMsg 0x5bab4
                                              -> VIPKeyControl 0x576b0

opt/hmi  VAudioProxy::onSetMuteCmd 0x48f28 / onSetUnMuteCmd 0x49000
   | VMF group 0x3e, payload 04 3f 01 00 (mute) / 04 3f 00 00 (unmute)
   v
opt/audio_proc  am_evaluate_vmf_msg_general_service 0x1aa34, id 4 "[AM<==HMI]req hmi_mute=%d"
   | 0x11f78 -> audio_asink_set_hmi_mute 0x16b88 -> DSP mute request (to the VIP)
   | status report: 0x116f8(channel, 4, 0x15b90(sink), 4)
   v
opt/hmi  VAudioProxy::RecieveVmfMsg 0x49f24, group 0x3f, id 4 "AUDIO_AM_HMI_MUTE_STATUS"

opt/hmi  VMediaProxy::OnPauseOpera 0xd5cf0 --- VMF group 0x29, command 4 ---> opt/media
```

### Mute request (`opt/hmi`), confirmed

`VAudioProxy::onSetMuteCmd` (`0x48f28`) and `onSetUnMuteCmd` (`0x49000`) differ in one
byte. Both build an 8-byte packet and pass it to `VBaseProxy::SendVmfMsg` (`0x5ff4c`):

```c
local_2c = 0x400003e;   /* 3e 00 00 04 : group 0x3e, length 4 */
local_28 = 0x13f04;     /* 04 3f 01 00 : id 4, 0x3f, mute = 1   (unmute: 0x3f04) */
FUN_0005ff4c(param_1, &local_2c, 8);
```

### Audio manager (`opt/audio_proc`), confirmed

`am_evaluate_vmf_msg_general_service` (`0x1aa34`) dispatches on the first payload byte;
id 4 logs `[AM<==HMI]req hmi_mute=%d` and calls `0x11f78(0, value)`. That function calls
`audio_asink_set_hmi_mute` (`0x16b88`), which stores the two "hmi" bits of the sink
record and sends the DSP mute request (`0x1c5d8`), then runs the mute state machine
`0x11b10` and reports the state.

The status report is built by `0x15b90` and sent with id 4 and length 4. Its bytes, as
`opt/hmi` indexes them:

| Byte | Content | Stored by `opt/hmi` at |
|---|---|---|
| `p[0]` | `4` (`AUDIO_AM_HMI_MUTE_STATUS`) | — |
| `p[1]` | hmi mute of the sink that owns the primary channel | `VAudioProxy + 0x32` |
| `p[2]` | hmi mute of sink 1 | `VAudioProxy + 0x33` |
| `p[3]` | hmi mute of sink 2 | `VAudioProxy + 0x34` |
| `p[4]` | hmi mute of sink 3 | `VAudioProxy + 0x35` |

Hypothesis, from the order of the log strings `ent_mute`, `phone_mute`, `siri_mute`,
`ring_mute`: sink 1 is entertainment, sink 2 phone, sink 3 Siri. With an entertainment
source playing, `p[1]` and `p[2]` are then the same flag.

`0x11f78` has two callers: the id 4 handler above (`0x1b1b0`) and `0x12380` in function
`0x12284` (the handler of request id `0x49`, not examined). The function named
`am_vmf_msg_am2hmi_hmi_mute` (`0x1cafc`) has no direct caller. So the mute state that
`opt/hmi` displays is, as far as examined, only ever set by `opt/hmi` itself.

On unmute, when the stored state changed, `0x11f78` also calls `0x11ed0(channel, 0)`
before the status report. Hypothesis (not decompiled): this is a volume status report;
see "Volume status" below for why that matters.

### `opt/media`, confirmed

The string `AUDIO_SOURCE_AUDIO_MUTE_SET_REQUEST` belongs to
`media_app_task_send_vmf_request_build` (`0x2d174`): request id `0x40` is a packet that
`opt/media` **sends** (its counterpart in `opt/audio_proc` logs
`[AM<==SRC]source:%d req mute=%d`). It is a source mute, a different flag from the hmi
mute, and it is not reported to `opt/hmi` in the status above. When `opt/media` sends it,
and what `set unmute time 600ms` (referenced from `0x50a54`) controls, was not examined.

## Direction 1: pause sets the mute state

### `VMediaProxy::ControlHMIPlayMode` (`0xd7a08`), confirmed

`ControlHMIPlayMode(this, play, mute_flag, ipod_flag)`; `mode` is the current audio mode
(`VAudioProxy + 7`, getter `0x46fb8`):

```c
if (play == 0) {
    if (mode == 3 || mode == 5 || mode == 7 || mode == 6)
        OnPauseOpera(this);                 /* 0xd5cf0: pause command to opt/media */
    else if (mode == 8) { FUN_000bf734(); FUN_000c04fc(); FUN_000d7660(this, 0); }
    else                  FUN_000d7660(this, 0);
    if (mute_flag != 1) return;
    VAudioProxy::onSetMuteCmd();            /* 0x48f28 */
    return;
}
...                                          /* play: OnPlayOpera 0xd5b3c etc. */
FUN_000d7660(this, 1);
if (mute_flag != 1) return;
VAudioProxy::onSetUnMuteCmd();              /* 0x49000 */
```

All pause paths join at `0xd7a9c`:

```
0x000d7a9c  cmp   r8, 1
0x000d7aa0  beq   0xd7c10          ; -> bl 0x46b38 ; epilogue ; b 0x48f28 (onSetMuteCmd)
0x000d7aa4  add   sp, sp, 0x14
0x000d7aa8  pop   {r4-fp, pc}
```

and the play paths at `0xd7ae4` (`cmp r8, 1 ; bne 0xd7aa4 ; ... ; b 0x49000`).

`0xd7660` only stores the play mode at `VMediaProxy + 0x11`, sends
`HMIPlayModeStatusNotifyCmd` (`0xd75c0`, VMF group `0x71`, one byte) when it changed and
notifies the pages; it does not send a pause command.

### Callers that pass `mute_flag = 1` with `play = 0`, confirmed

| Call site | Function | Arguments |
|---|---|---|
| `0x6c760` | `OnPauseClicked` (`0x6c65c`, `display/page/media/vmedia_main_overview.cpp`) | `(0, 1, 0)` |
| `0x6c6f0` | same, the play half of the button | `(1, 1, 0)` |
| `0x73f78` / `0x73f3c` | function at `0x72b88`, same source file | `(0, 1, 0)` / `(1, 1, 0)` |
| `0x25d7cc` / `0x25d7fc` | function at `0x25d77c` (`display/page/car/vcar_entry_main.cpp` range) | `(r6, 1, r6)` / `(1, 1, r5)` |
| `0x262bf4` | `ReceiveMsg` (`0x262070`, `vcar_entry_main.cpp`) | `(0, 1, 0)` |
| `0x1132c0` | `OnUsbSdListItemClicked` (`0x112f3c`, `vmediabrwpage.cpp`) | `(0, 1, 0)` |
| `0x112d3c` | function at `0x112b58`, `vmediabrwpage.cpp` range | `(r6, r7, r6)` |

`OnPauseClicked` decides on its own latch at `this + 0x6e`:

```c
if (*(char *)(this + 0x6e) != 0) {                       /* playing -> pause */
    if (mode6 && (state == 0x60 || state == 0x70)) {     /* VMediaProxy + 0x10 */
        FUN_000d7660(media, 0); FUN_000d6034(media, 2);
        VAudioProxy::onSetMuteCmd();                     /* call at 0x6c7e4 */
    } else
        ControlHMIPlayMode(media, 0, 1, 0);              /* call at 0x6c760 */
    *(char *)(this + 0x6e) = 0;
    return;
}
...
ControlHMIPlayMode(media, 1, 1, 0);                      /* play + unmute */
```

A second, separate copy of the same idea is `VMediaProxy::SetPlayModeFromBrowers`
(`0xd8844`, the function that logs `setPAUSE Mute` / `setPLAY unMute`): for mode 0 it
calls `0xd7660(this, 0)` and tail-calls `onSetMuteCmd` (`b 0x48f28` at `0xd8970`); for
mode 1 it calls `0xd7660(this, 1)` and tail-calls `onSetUnMuteCmd` (`0xd89c8`). Its only
direct caller is the tail call at `0x10d224`, in the browser page code.

### Consequences of the mute request after a pause

Confirmed: the request sets the hmi mute in the audio manager, which sends the DSP mute
request and the status; `VAudioProxy::RecieveVmfMsg` stores `p[1]` at `+0x32` and passes
it to `0x502b0`. Hypothesis: `0x502b0` drives the mute icon in the status line
(`img_main_page_status_line_mute_ovg.bin`); not decompiled.

Hypothesis: the mute around pause exists so that the stock firmware has a single
"silent" state (pause, mute key and volume 0 all end in "muted and paused", and any of
them leaves it). No evidence was found that it hides a pop: the pause command to
`opt/media` is sent before the mute request, and `opt/media` has its own source mute
(request `0x40`).

## Direction 2: mute pauses playback

### Mute key: `VPowerProxy::VIPKeyControl` (`0x576b0`), confirmed

`VPowerProxy::RecieveVmfMsg` (`0x5bab4`) handles sub-id `0x83` of the VIP message by
calling `VIPKeyControl(this, p[1])` (call at `0x5dbec`). Cases `0x5d` and `0x9d` are the
mute toggle:

```c
case 0x5d:
case 0x9d:
    ...
    if (mode != 0xe && mode != 0x11 && mode != 9) {
        FUN_00053b98(FUN_00052174(), 0x88);
        if (VAudioProxy + 0x32 == 0) {                        /* not muted -> mute */
            if (FUN_0005159c() != 0) {
                if (mode == 3 || mode == 7 || mode == 5 || mode == 6 || mode == 8)
                    ControlHMIPlayMode(media, 0, 0, 0);       /* call at 0x58d94 */
                VAudioProxy::onSetMuteCmd();                  /* call at 0x58310 */
                FUN_0032ee48(FUN_0032cd7c(), 0);
            }
            if (FUN_00347498() != 0) { ...; FUN_0036c744(carlife, 0x15, 0); }
        } else {                                              /* muted -> unmute */
            if (FUN_0005159c() != 0) {
                if (mode == 3 || mode == 7 || mode == 5 || mode == 6 || mode == 8)
                    ControlHMIPlayMode(media, 1, 0, 0);       /* call at 0x58e10 */
                VAudioProxy::onSetUnMuteCmd();                /* call at 0x589c4 */
                FUN_0032ee48(FUN_0032cd7c(), 1);
            }
            ...
        }
    }
```

So the key handler itself sends the pause, then the mute. The mute flag argument is 0
here because the handler sends the mute request itself.

Which physical control makes the VIP send `0x5d` or `0x9d` was **not traced** in the VIP
firmware. Hypothesis: the steering-wheel mute key and/or the short press of the volume
knob, one code each. The faceplate keys that Linux reads directly
(`VKeyDriver` -> `VControlTask::KeySubsystemNotifyMsg`, `0x322bc`, codes 1 to 10 through
the table at `0x3ecb38`) contain no mute handling in that function.

A second copy of the same toggle is in the `VAudioCmdFilter` handler `0x3e68c` (last slot
of the vtable at `0x3edf50`), for the internal command with bytes `0x0e, 0x0d`: mute
request plus `ControlHMIPlayMode(media, 0, 0, 0)` at `0x405bc`, unmute plus
`ControlHMIPlayMode(media, 1, 0, 0)` at `0x405a4`. What issues that command was not
found.

### Mute status: `VAudioProxy::RecieveVmfMsg` (`0x49f24`), confirmed

Case 4 (`AUDIO_AM_HMI_MUTE_STATUS`) reacts to the two flags separately. `mode` is
`VAudioProxy + 7`, `state` is `VMediaProxy + 0x10`:

```c
if (p[1] == 0) {
    if (*(this + 0x32) != 0) {                            /* was muted */
        if (!(mode is 9/0xe/0x11 && secondary == 8))
            FUN_000d7660(media, 1);                       /* call at 0x4a51c */
        ...
    } else if (mode is 9/0xe/0x11 && secondary == 8) { ... p[2] mirrored into 0xd7660 ... }
} else if (p[1] == 1 && *(this + 0x32) != 1) {            /* becomes muted */
    if (!(mode is 9/0xe/0x11 && secondary == 8))
        FUN_000d7660(media, 0);                           /* call at 0x4a93c */
    ...
}
...
if (*(this + 0x33) != p[2]) {
    *(this + 0x33) = p[2];
    if (p[2] == 1) {
        if (*(short *)(this + 0x16) != 0) {               /* volume not 0 */
            if (mode == 5 || mode == 7 || mode == 8 || (mode == 6 && state == 0x50))
                if (*(this + 0x45) == 0)
                    ControlHMIPlayMode(media, 0, 0, 0);   /* call at 0x4ac9c */
        }
        *(this + 0x4a) = 1; *(this + 0x49) = 0;
    } else
        *(this + 0x4a) = 0;
}
*(this + 0x34) = p[3]; *(this + 0x35) = p[4]; *(this + 0x32) = p[1];
FUN_000502b0(FUN_00052174(), *(this + 0x32));
```

This is why a mute that starts anywhere ends in a pause: the status that follows any
mute request sets the play mode to 0 (`0x4a93c`, play/pause display state and the
`0x71` notification) and sends the pause command (`0x4ac9c`). It also means that after
the on-screen pause the pause command is sent a second time. The writers of the latch
at `+0x45` were not examined.

### Volume status, confirmed logic, hypothesis on its role

*Superseded by "[Volume 0 pauses playback](#volume-0-pauses-playback)", which quotes the
branch in full and gives the patch; the summary below is kept as first written.*

Case 0 of the same function (`AUDIO_AM_PRIMARY_VOLUME_STATUS`) couples volume 0 to
pause for audio modes 1 to 8 and 10 to 12: a status with volume 0 and latch `+0x4a`
clear calls `ControlHMIPlayMode(media, 0, 0, 0)` (call at `0x4a7d4`); a status with a
volume above 0 and latch `+0x49` clear calls `ControlHMIPlayMode(media, 1, 0, 0)` (call
at `0x4a99c`), unless the entertainment mute flag `+0x33` is still 1 and neither `+0x45`
nor `VMediaProxy + 0x2763` is set. Hypothesis: this is the path that resumes playback
when the volume knob is turned after a pause or mute (the audio manager calls `0x11ed0`
on unmute, see above); the order of the volume and mute reports was not established.

## Other sources

Confirmed by the same decompilation, with the mode numbers as `opt/hmi` uses them. The
names of the modes are inferred from the calls made for each and are a hypothesis except
where stated.

| Audio mode | Reading | Mute key (`0x5d`/`0x9d`) | Mute status |
|---|---|---|---|
| 1, 2 | tuner (hypothesis) | mute request only, no play-mode call | play mode state toggled (`0xd7660`), no pause command |
| 3, 5, 7 | media devices (SD / USB; which is which not established) | pause, then mute | pause command for 5 and 7; 3 is not in the status list |
| 6 | iPod (hypothesis; has device states `0x50`/`0x60`/`0x70`) | pause, then mute | pause command only in state `0x50` |
| 8 | Bluetooth audio (`ControlHMIPlayMode` calls into the BT proxy for it) | pause, then mute | pause command |
| 9, `0xe`, `0x11` | phone / projection sources (hypothesis) | key ignored after `0x65864` | separate branch, `p[2]` mirrored into the play mode only with secondary channel 8 |
| `0xc` | handled by the object at `0x32cd7c` (not identified) | `FUN_0032ee48(obj, 0/1)` in addition to the mute | — |
| `0xd` | handled by the object at `0xdc6d4` (not identified) | `FUN_000dcfc4(obj, 0x30000407 / 0x30000408)` when `0x347498()` is non-zero | `FUN_000dd334(obj, p[2] != 0)` |

The tuner therefore shows the contrast expected: the mute key mutes and nothing else
happens, because `ControlHMIPlayMode` is only called for modes 3, 5, 6, 7 and 8.
CarLife gets its own notification (`FUN_0036c744(carlife, 0x15 / 0x14, 0)`,
`vcarlifeproxy.cpp`). CarPlay and Android Auto were not followed further.

## Patch options

*Superseded as a recommendation by
"[Recommended minimal patch set](#recommended-minimal-patch-set)". The tables remain
valid as a catalogue of sites; "Direction 2" (M1 to M6) addresses a mute key that the
unit in question does not have, and the statement below that the volume-0 sites "are
left out of the table" no longer holds (they are V1/V2 in the new section). P1 does not
cover the Bluetooth play-status case (B1/B2 in the new section).*

All sites are in `opt/hmi` (stock MD5 `85eebc48bcb6099ba4c22038841e3907`). File offset
is `vaddr - 0x8000`. `00 00 a0 e1` is the ARM no-op `mov r0, r0`. The "stock bytes"
column was read from the stock file and should be checked before any write. None of
these was applied or run.

### Direction 1: pause without mute

| ID | vaddr | File offset | Stock bytes | New bytes | Effect |
|---|---|---|---|---|---|
| P1 | `0xd7aa0` | `0xcfaa0` | `5a 00 00 0a` (`beq 0xd7c10`) | `00 00 a0 e1` | `ControlHMIPlayMode` never sends the mute request after a pause; covers every caller in the table above |
| P2 | `0xd8970` | `0xd0970` | `6c c1 fd ea` (`b 0x48f28`) | `1e ff 2f e1` (`bx lr`) | `SetPlayModeFromBrowers` pause half: no mute request (the epilogue has already run at this point) |
| P3 | `0x6c7e4` | `0x647e4` | `cf 71 ff eb` (`bl 0x48f28`) | `00 00 a0 e1` | `OnPauseClicked`, mode 6 in state `0x60`/`0x70`: no mute request |
| P4 (optional) | `0xd7ae8` | `0xcfae8` | `ed ff ff 1a` (`bne 0xd7aa4`) | `ed ff ff ea` (`b 0xd7aa4`) | `ControlHMIPlayMode` never sends the unmute request on play |
| P5 (optional) | `0xd89c8` | `0xd09c8` | `8c c1 fd ea` (`b 0x49000`) | `1e ff 2f e1` | `SetPlayModeFromBrowers` play half: no unmute request |

P1 is the smallest patch for the reported behaviour (pause button puts the unit into
the mute state): one instruction. P2 and P3 close the two remaining pause paths that
send the request directly.

Expected side effects:

- With P1 to P3 and without P4/P5, play still sends an unmute request. That is harmless
  when the unit is not muted, and it means that pressing play while muted by the key
  also unmutes. P4/P5 remove that, so that only the mute key (and whatever else unmutes
  in stock: phone, source change, volume, not all examined) clears a mute.
- Hypothesis: a click at the pause point if the stock mute was hiding one. Not
  expected from what was read (see "Consequences"), not verified.
- In stock, turning the volume knob after a pause resumes playback (hypothesis, via
  the unmute and the volume status path). Without the mute there is nothing to unmute,
  so the knob would no longer resume.
- The mute key pressed while paused: in stock the unit is already muted, so the key
  takes the unmute branch and resumes. With P1 the unit is not muted, so the key takes
  the mute branch; unless direction 2 is patched too it sends another pause command.
- Phone-call, navigation and parking-sensor mutes use other requests and other flags
  (`phone_mute`, sink mute, source mute) and other call sites of `onSetMuteCmd`
  (list under "Not examined"); none of the patches touches `onSetMuteCmd` itself.

### Direction 2: mute without pause

| ID | vaddr | File offset | Stock bytes | New bytes | Effect |
|---|---|---|---|---|---|
| M1 | `0x58d94` | `0x50d94` | `1b fb 01 eb` (`bl 0xd7a08`) | `00 00 a0 e1` | mute key: no pause before the mute request |
| M2 | `0x58e10` | `0x50e10` | `fc fa 01 eb` (`bl 0xd7a08`) | `00 00 a0 e1` | mute key: no play command on unmute |
| M3 | `0x4ac9c` | `0x42c9c` | `59 33 02 eb` (`bl 0xd7a08`) | `00 00 a0 e1` | mute status: no pause command |
| M4 | `0x4a93c` | `0x4293c` | `47 33 02 eb` (`bl 0xd7660`) | `00 00 a0 e1` | mute status: play mode state stays "playing" |
| M5 | `0x4a51c` | `0x4251c` | `4f 34 02 eb` (`bl 0xd7660`) | `00 00 a0 e1` | unmute status: play mode state not forced to "playing" |
| M6 (optional) | `0x405bc`, `0x405a4` | `0x385bc`, `0x385a4` | `11 5d 02 eb`, `17 5d 02 eb` | `00 00 a0 e1` each | same as M1/M2 for the `VAudioCmdFilter` copy of the toggle |

M1 and M3 are both needed: M1 alone leaves the pause that follows the status. M4 is
needed for the display: without it the play mode at `VMediaProxy + 0x11` goes to 0 on
mute and, by hypothesis, the page shows the paused state while the audio keeps running.
M2 and M5 keep an unmute from starting a track that was paused by hand.

Expected side effects and open points:

- **Volume status path, not resolved.** If the audio manager reports a volume status
  on unmute and the latches allow it, `ControlHMIPlayMode(media, 1, 0, 0)` at `0x4a99c`
  still runs on unmute. With playback never paused this sends a play command to a
  playing source; the effect in `opt/media` was not examined (hypothesis: none). The
  volume-0 pause at `0x4a7d4` and this resume belong together and should be patched
  both or neither (`8b 34 02 eb` at file `0x427d4`, `19 34 02 eb` at file `0x4299c`);
  they are left out of the table because the volume-0 behaviour was not part of the
  request.
- With M4 the `0x71` play-mode notification is no longer sent on mute. Its receiver
  was not identified.
- M4 and M5 also apply to the tuner modes (the calls are not mode-specific); there the
  play mode has no audible meaning, but the effect on the tuner page was not examined.
- Bluetooth audio (mode 8) is covered by the same sites and would also keep playing
  while muted. CarLife keeps its own notification. Modes 9, `0xe`, `0x11` are not
  affected by M1/M2 (the key is ignored there) and take a different branch in the
  status handler.
- The mute key is gated by `FUN_0005159c()`; when it returns 0 the key does nothing in
  stock either. Not examined.

### Order of work suggested

P1 alone, then M1 + M3 + M4, each checked in the emulator through the log lines
`VAudioProxy::SetMuteCmd`, `VMediaProxy::ControlHMIPlayMode :%d %d`,
`[Media Proxy] &&&&&&&&OnPauseOpera` and `AUDIO_AM_HMI_MUTE_STATUS %d %d %d %d`, before
the optional sites and before a build for the unit. Whether the emulated VIP can send
key code `0x5d` was not checked.

## Bluetooth audio: phone pause mutes the unit

Second pass, static analysis of `opt/hmi` and `opt/bt`; not run in the emulator, not
tried on a unit. The silence has **two independent causes, both driven by the player
status the Bluetooth module reports**, one in each program. Neither is
`ControlHMIPlayMode`, so patch P1 does not cover this case.

```
phone player pauses
   -> BT module reports player status to opt/bt
opt/bt  BtAudioStatusNotifyPlayerStatusInd 0x18228
   |-- (a) BtAudioMuteUnmuteReq(1) 0x150c4 : source-mute request, id 0x40, source 8
   |        (when the previous status was already "paused")
   |-- (b) BtAudioSyncPlayStateNotifyToHmi 0x16458 : play state to opt/hmi
   v
opt/hmi  VControlTask::BTsubsystemNotifyMsg 0x31250, group 0x1f/0x20, event 0x5e
   "TM_BT_AUD_SYNC_STREAM_STATUS_NOTIFY_MSGID": state 2 -> play mode 0 + onSetMuteCmd
```

### `opt/hmi`: `VControlTask::BTsubsystemNotifyMsg` (`0x31250`), confirmed

```c
else if (param_3 == 0x5e) {                 /* TM_BT_AUD_SYNC_STREAM_STATUS_NOTIFY_MSGID */
    ...
    if (FUN_0005b8a0() == 1) return;
    mode = VAudioProxy + 7;
    if (*(char *)(VAudioProxy + 4) != 0 && mode == 8) {
        if (FUN_0002b8b8(FUN_0002b398(), 0xb9) == 0) {
            if (*param_4 == 1) {                              /* playing */
                if (VMediaProxy + 0x11 != 1) {
                    FUN_000d7660(media, 1);
                    VAudioProxy::onSetUnMuteCmd();            /* call at 0x316c4 */
                }
            } else if (*param_4 == 2) {                       /* paused */
                if (VMediaProxy + 0x11 != 0) {
                    FUN_000d7660(media, 0);
                    VAudioProxy::onSetMuteCmd();              /* call at 0x315dc */
                }
            }
        }
    }
}
```

So with Bluetooth audio as the active source, a "paused" report sets the play mode to
0 (pause shown on the page) and sends the same hmi mute request as the on-screen pause.
The mute status that follows then runs the status handler described above
(`0x49f24`, case 4), which for mode 8 also calls `ControlHMIPlayMode(media, 0, 0, 0)`
and so sends `VBTProxy::OnBTAudioPauseCmd` (`0xc04fc`) to the phone. A "playing" report
undoes it: play mode 1 and the unmute request, with no delay in `opt/hmi`.

`VBTProxy::RecieveVmfMsg` (`0xcb140`) was searched for the same thing: the decompiled text
holds one `onSetMuteCmd` and one `onSetUnMuteCmd` call, both in the call-status
handling (chosen by the flag at `VAudioProxy + 0x33` when the reported call count is
0), and its
`TM_BT_AUD_STREAM_STATUS_R_NOTIFY_MSGID` case (`0x74`) only stores a flag at `+0x1db9`.
The function was read by searching the decompiled text for the mute, play-mode and
status calls, not line by line.

### `opt/bt`: `BtAudioStatusNotifyPlayerStatusInd` (`0x18228`), confirmed

`opt/bt` keeps the last reported state in `ucModulePlayMode` (`0xb5f78`: 1 playing,
2 paused) and the state the unit asked for in `ucApplPlayMode` (`0xb5f79`: 1 when the
unit has Bluetooth audio playing). At the top of the handler:

```c
if (ucApplPlayMode == 1) {
    if (status == 1 || status == 3 || status == 4)      /* playing, seeking */
        BtAudioUnmuteWaitTimerStart();                  /* 0x16ca8 */
    else if (ucModulePlayMode == 2)
        BtAudioMuteUnmuteReq(1);                        /* call at 0x185a0, r0 = ucApplPlayMode */
}
```

`BtAudioMuteUnmuteReq` (`0x150c4`) logs `Mute unmute:%02x` and posts internal message
`0x11` with the bytes `0x40, value, 8`. `BtAudioUnmute` (`0x15188`) calls it with 0, so
a non-zero value is "mute". `BtAudioUnmuteWaitTimerStart` arms a **2000 ms** timer
(`FUN_00051360(2000, 0x15218)`) when the stream status is 1 or 2, and the timer handler
(`0x15218`) calls `BtAudioUnmute`. So the way back in `opt/bt` is: status "playing",
then about two seconds, then unmute.

Because the test is on the *previous* state, the first "paused" report after playing
does not send this mute (the state is set to 2 afterwards); a repeated "paused" or a
"stopped" report does. Hypothesis: message `0x11` becomes the audio manager's
source-mute request (`[AM<==SRC]source:%d req mute=%d`, the same id `0x40` that
`opt/media` uses, with 8 as the Bluetooth source); the forwarding code in `opt/bt` was
not read. Hypothesis: the module repeats the paused status (for example with position
updates), so that this mute does occur in practice; not established.

The other callers of `BtAudioMuteUnmuteReq` with a mute value are the disconnect
handlers (`tm_fun_audio_disconnect_req_start_handler` `0x1ab80`,
`tm_fun_audio_disconnect_handler` `0x21308`) and one site at `0x1f81c` in the large
function at `0x1d234` (not examined).

The play state sent to `opt/hmi` is `ucModulePlayMode`, from
`BtAudioSyncPlayStateNotifyToHmi` (`0x16458`, internal message `0x4e`), either directly
from the handler or through a 1200 ms timer (`FUN_00051478(0x4b0, 0x16458)`).

### What was checked and not found

No evidence was found that `opt/bt` stops or closes an audio stream on a paused status:
its strings contain no ALSA or PCM calls, and the mute it does issue is the message
above. Whether the Bluetooth module itself stops delivering audio when the phone
suspends the A2DP stream cannot be seen from these programs; if the phone suspends the
stream the module has nothing to deliver, but in the case reported the phone keeps
streaming another application's sound, so the two mutes above are sufficient to explain
the silence. Which of the two is the audible one on the unit is a hypothesis until a
log is taken: the hmi mute is certain to be requested on the first "paused" report with
the Bluetooth page as active source; the source mute depends on a repeated report.

## Volume 0 pauses playback

`VAudioProxy::RecieveVmfMsg` (`0x49f24`), case 0 (`AUDIO_AM_PRIMARY_VOLUME_STATUS`),
confirmed by decompilation. `p[1]` is the volume, `mode` is `VAudioProxy + 7`, `state`
is `VMediaProxy + 0x10`. After bookkeeping at `+0x46` / `+0x47` the branch is entered
for modes 3, 5, 6, 7 and 1, 2, 4, 8, 10, 11, 12:

```c
if (p[1] == 0) {
    if (*(this + 0x4a) == 0) {
        if (mode == 6 && (state == 0x60 || state == 0x70))
            FUN_000d6034(media, 2);
        else
            ControlHMIPlayMode(media, 0, 0, 0);            /* call at 0x4a7d4 */
        if (FUN_00347498() == 1) FUN_0036c744(carlife, 0x15, 0);
        if (mode == 0xc)        FUN_0032ee48(obj, 0);
        ...                                                /* mode 10 only */
    }
    *(this + 0x4a) = 1; *(this + 0x49) = 0;
} else {
    if (*(this + 0x49) == 0 && (mode == 8 || (state != 0x60 && state != 0x70))) {
        if (*(this + 0x33) != 0) {                         /* entertainment mute flag */
            if (*(this + 0x33) != 1) goto skip;
            if (*(this + 0x45) == 0 && *(media + 0x2763) == 0) goto skip;
        }
        ControlHMIPlayMode(media, 1, 0, 0);                /* call at 0x4a99c */
        if (FUN_00347498() == 1) FUN_0036c744(carlife, 0x14, 0);
        if (mode == 0xc)        FUN_0032ee48(obj, 1);
        ...
    }
skip:
    *(this + 0x4a) = 0; *(this + 0x49) = 1;
}
```

What `ControlHMIPlayMode(media, 0, 0, 0)` sends depends on the mode (see the function
above): for 3, 5, 6, 7 the pause command to `opt/media` (`OnPauseOpera`); for 8 the
Bluetooth pause command (`OnBTAudioPauseCmd`, `0xc04fc`, so the phone is told to pause)
and play mode 0; for the others (tuner and the rest) only play mode 0. No mute request
is sent in either direction (flag 0), and this branch does not touch the mute flags
`+0x32` / `+0x33` or call `0x502b0`, so it does not set the mute icon. The reverse call
sends the play command (`OnPlayOpera` / `OnBTAudioPlayCmd` `0xc0470`) and play mode 1.

Two things depend on the pair of latches `+0x49` / `+0x4a`:

- The resume call runs on **every first volume report above 0 after `+0x49` was 0**,
  not only after a volume-0 pause. `+0x49` is also cleared by the mute status with the
  entertainment flag set. Hypothesis: both latches start at 0, in which case the first
  volume report after start also sends a play command; whether start-up playback relies
  on that was not established.
- The latches themselves are written regardless of the two calls, so removing the
  calls leaves the bookkeeping intact.

## Recommended minimal patch set

For exactly three behaviours: Bluetooth audio stays audible when the phone's player
pauses; volume 0 does not pause any source; the on-screen pause does not mute. Stock
5532 files; `00 00 a0 e1` is the ARM no-op. None applied, none run, none tried on a
unit. The stock bytes were read from the stock files and should be compared before any
write.

| ID | File | vaddr | File offset | Stock bytes | New bytes | Effect |
|---|---|---|---|---|---|---|
| B1 | `opt/hmi` | `0x315dc` | `0x295dc` | `51 5e 00 eb` (`bl 0x48f28`) | `00 00 a0 e1` | phone "paused" report: no hmi mute request |
| B2 | `opt/bt` | `0x185a0` | `0x105a0` | `c7 f2 ff eb` (`bl 0x150c4`) | `00 00 a0 e1` | phone "paused" / "stopped" report: no source-mute request |
| V1 | `opt/hmi` | `0x4a7d4` | `0x427d4` | `8b 34 02 eb` (`bl 0xd7a08`) | `00 00 a0 e1` | volume 0: no pause command, play mode unchanged |
| V2 | `opt/hmi` | `0x4a99c` | `0x4299c` | `19 34 02 eb` (`bl 0xd7a08`) | `00 00 a0 e1` | volume above 0: no play command |
| P1 | `opt/hmi` | `0xd7aa0` | `0xcfaa0` | `5a 00 00 0a` (`beq 0xd7c10`) | `00 00 a0 e1` | on-screen pause: no hmi mute request |
| P2 | `opt/hmi` | `0xd8970` | `0xd0970` | `6c c1 fd ea` (`b 0x48f28`) | `1e ff 2f e1` (`bx lr`) | browser pause path: no hmi mute request |
| P3 | `opt/hmi` | `0x6c7e4` | `0x647e4` | `cf 71 ff eb` (`bl 0x48f28`) | `00 00 a0 e1` | on-screen pause, mode 6 in state `0x60`/`0x70`: no hmi mute request |

`opt/hmi` stock MD5 `85eebc48bcb6099ba4c22038841e3907`, `opt/bt` stock MD5
`adf9a2876ead951e00e2a17deb46e5b4`. `opt/bt` was only examined in the 5532 package;
whether the 5624 file is the same was not checked here.

What each group needs:

- **Bluetooth**: B1 and B2. B1 removes the mute that is certain to be requested; B2
  removes the second one, whose occurrence depends on the module repeating the status.
  P1 is not a substitute for either. With B1 the page still switches to the paused
  state (`0xd7660(media, 0)` is kept) and no pause command is sent to the phone,
  because the status handler's pause for mode 8 only runs after an hmi mute.
- **Volume 0**: V1 and V2 together. V1 alone is the smallest change that stops the
  pause; V2 keeps a later volume change from sending a play command to a source that
  was never paused by the volume, which for Bluetooth would start the phone's player
  and for the other sources would restart a track paused by hand.
- **On-screen pause**: P1, with P2 and P3 for the two paths that bypass it.

Side effects, stated plainly:

- B1/B2: with the phone paused the Bluetooth input stays open, so whatever the phone
  or the link produces while idle (noise, notification sounds) is audible. The unmute
  on "playing" (`0x316c4`, and the 2000 ms timer in `opt/bt`) is left in place and
  becomes a no-op when nothing was muted.
- B2 does not touch the disconnect mutes. The site at `0x1f81c` was not examined and is
  left alone; if it is another status-driven mute, silence could remain in some case.
- B1 is specific to audio mode 8. Hypothesis: nothing else relies on the unit being in
  the hmi-mute state while the phone is paused; in stock, that state is what makes the
  status line show the mute icon during a phone-side pause.
- V1/V2: volume 0 then only silences through the volume itself. Hypothesis: the output
  is fully silent at volume step 0; the audio manager's volume handling was not read.
  CarLife and mode `0xc` keep their own notifications, since only the
  `ControlHMIPlayMode` calls are removed.
- V2, open risk: if the first volume report after start is what starts playback (see
  the latch note above), V2 would leave a source paused after start-up or after an
  unmute by the stock paths. If that is observed, V2 should be dropped and V1 kept.
- V1/V2 also remove the "volume knob resumes after pause" behaviour for all sources,
  including after the on-screen pause.
- P1 to P3: as listed under "Direction 1" above. With P1 the unit is no longer in the
  hmi-mute state while paused, so nothing depends on V2 to get out of it.
- All sites are single instructions and independent; each can be tried alone.

Suggested check before a build for the unit: emulator log lines
`TM_BT_AUD_SYNC_STREAM_STATUS_NOTIFY_MSGID pData[0]=%d`, `VAudioProxy::SetMuteCmd`,
`AUDIO_AM_PRIMARY_VOLUME_STATUS %d %d %d`, `VMediaProxy::ControlHMIPlayMode :%d %d`,
and in `opt/bt` `Mute unmute:%02x` and `flag%d, status:%d`. Whether the emulator can
produce a Bluetooth player status was not checked; on the unit the same lines in the
log would show which of B1 and B2 is the audible mute.

## Patcher option `--no-pause-mute` and emulator check (build 5.9.9.47, 2026-12-17)

`tools/rcd330_patcher.py --no-pause-mute` (with `--full`, file name tag `NoPM`) applies
six of the patches of the recommended set, each checked against the stock bytes:

| ID | File | Applied |
|---|---|---|
| P1, P2, P3 | `opt/hmi` | yes: no mute request after a pause |
| B1 | `opt/hmi` | yes: no mute request when a Bluetooth phone reports "paused" |
| B2 | `opt/bt` | yes: no source mute on a repeated paused/stopped report |
| V1 | `opt/hmi` | yes: volume 0 sends no pause |
| V2 | `opt/hmi` | **no**: the play command on the first volume report above 0 stays, because playback after start-up may depend on it (not established). Consequence: raising the volume from 0 can still resume a source, as in the stock software |

Build `…+RDSline+NoPM+Art+HB_5.9.9.47.tar` (the options of 5.9.9.46 plus this one)
differs from 5.9.9.46 in `opt/hmi`, `opt/bt` and `opt/stdplus.ini` only; sha256
`289a753d…`.

Emulator, SD playback (`sd_all7.img`), the same sequence on 5.9.9.46 and 5.9.9.47: play,
tap the on-screen pause button, wait 12 s, tap it again. Lines of `opt/hmi` on the
serial console, in order:

| Step | 5.9.9.46 (stock behaviour) | 5.9.9.47 |
|---|---|---|
| pause tap | `OnPauseOpera`, `SetMuteCmd!62,0,4,63,1`, then `ControlHMIPlayMode :0 0` and a second `OnPauseOpera` | `OnPauseOpera` once; no `SetMuteCmd`, no second pause |
| media answer | `MSG_MEDIA_APP_PLAYMODE_RET … 64` | the same |
| play tap | `OnPlayOpera`, `SetUnMuteCmd!62,0,4,63,0` | the same |
| media answer | `… 80` | the same |

This confirms, for SD in the emulator: the mute request after the on-screen pause is
gone (P1), and with it the pause that the returning mute status triggered; pause and
resume still work; the default boot-and-play scenario (run `nopm1`) is unchanged.

Not checked anywhere: B1 and B2 (no Bluetooth phone in the emulator), V1 (the volume
was not changed in the run), iPod (P3), the browser path (P2), and everything on a
unit, including whether the other app on the phone becomes audible and whether a pop
is heard on pause.

## Not examined

- Second pass: how `opt/bt` forwards internal messages `0x11` and `0x4e` to VMF; the
  site `0x1f81c` in `opt/bt`; the behaviour of the Bluetooth module on A2DP suspend;
  the initial values of the latches `VAudioProxy + 0x49` / `+0x4a`; the audio
  manager's volume handling at step 0; `FUN_0005b8a0` and the page test
  `FUN_0002b8b8(…, 0xb9)` that gate the Bluetooth status handler.
- The VIP side: which control produces key codes `0x5d` and `0x9d`, and whether the
  volume-knob press is one of them.
- The origin of the `VAudioCmdFilter` command `0x0e, 0x0d` (`0x3e68c`).
- The other direct callers of `onSetMuteCmd` (`0x315dc`, `0x3ff68`, `0x4057c`,
  `0x4a8cc`, `0x54138`, `0x7e520`, `0x7e684`, `0xd2cc8`, `0xdb810`, `0xdb890`,
  `0xdba30`, `0x112f30`, `0x36c7d8`, `0x383bcc`) and of `onSetUnMuteCmd`, apart from
  the ones quoted. They include the phone page, the Bluetooth and media proxies'
  message handlers, CarLife and MirrorLink; they were not classified.
- The remaining `ControlHMIPlayMode` callers with `mute_flag = 0`
  (`0x5416c`, `0x53b08`, `0xdaedc`, `0xdc244` to `0xdc40c`, `0x62c1c` and others).
- `0x502b0` (assumed status-line icon), `0x5159c`, `0x11ed0` in `opt/audio_proc`, the
  writers of `VAudioProxy + 0x45`, `+0x49`, `+0x4a` beyond the function quoted, and
  `VMediaProxy + 0x2763`.
- `opt/media`: when it sends source-mute request `0x40`, the `600ms` unmute delay, and
  its reaction to a play command while playing.
- The receiver of VMF group `0x71` (`HMIPlayModeStatusNotifyCmd`).
- `MSG_VIPHMI_APHMI_HMI_MUTE_IN_VALUE` (VIP sub-id `0x90` in `VPowerProxy::RecieveVmfMsg`)
  is the external mute input and only acts when `0x347498()` returns 2; it closes
  popups and was not followed further. The strings `User mute active`, `Soft mute` and
  `Mute Pin active` were not traced.
- `usr/bin/media_player`, `opt/pss`, `opt/md_adapter`: no mute or pause logic was
  looked for beyond a string search (`opt/pss` and `opt/md_adapter` contain no mute
  strings; `media_player` has GStreamer mute helpers).
- The `opt/hmi` that this project's patcher produces: it carries other edits (the list
  is in [firmware-5532-vs-5624.md](firmware-5532-vs-5624.md), among them `DT_NEEDED`
  additions). Whether those move code relative to the stock file was not checked, so
  the offsets above are stated for the stock file only and the stock bytes should be
  compared on the file actually being patched.

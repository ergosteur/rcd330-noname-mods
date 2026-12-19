# The "no playable files" enumeration gate — RE findings

**Status: FIXED — CONFIRMED ON REAL HARDWARE (2026-12-08).** Root cause pinned,
fix validated in the emulator, shipped in the patcher (`--media`), and an
M4A-only card now detects and plays in the car (AP_VER 5.9.9.14 build). The fix is a
one-byte patch in `opt/media` (see "RESOLVED" at the bottom). Everything between
here and that section is the investigation history, including several theories
that were later disproven — kept for the addresses and the reasoning, but the
final section is the answer.

## The bug

Confirmed on real hardware and reproduced in the QEMU emulator (see
[[reference-rcd330-emulator]] for how the emulator itself got fixed to make this
possible): a USB/SD drive containing **only M4A files** shows **"No playable
files"** in the UI. Adding a single MP3 (or, per one real-hardware test, a WMA)
alongside the same M4A files makes *everything* show up correctly, M4A included.

This is **not** the same thing as the already-solved, already-shipped
`0x7ff` audio-format capability mask documented in `re-notes/rds-and-media.md`
("The exact enablement patch (PINNED & verified)") — that patch is global/static
and already confirmed live in every build this project ships. This bug is
**per-drive, content-dependent**, and it took three RE passes through three
different binaries to even characterize.

## Confirmed chain

```
opt/hmi (UI)
   ^
   | VMF message: MSG_MEDIA_APP_ERROR_TYPE_RET(device, code=3)
   |
opt/media
   | media_spt_analyze_media_type (FUN_0001a3a4)
   | receives an incoming message (dispatch group=4, sub-id=1)
   | reads a "media type found" bitmask (bVar1) + param_1[4]&3
   | if ALL relevant bits clear -> FUN_00015ac0(device, 3, 1) -> sends ERROR_TYPE_RET
   |
   | eDevMgrGetEntries call, via libdevmgr_interface.so (confirmed: thin IPC
   | client only, no classification logic -- just eMqSendMessage/eMqReceiveMessage)
   v
usr/bin/devicemanager
   | SQLite DB: AUDIO / VIDEO / IMAGE / PLAYLIST tables, each row has
   | Content_Type + Object_Format integer columns
   | batch_insert_record -- INSERTs an ALREADY-COMPUTED Object_Format/Content_Type
   | pair (just copies it, doesn't compute it)
   | dbm_compare_and_copy_metadata -- reads Object_Format back out, masks it:
   |     FUN_0004dd70(path, 1, uVar24 & 0x7ff, result)
   | (same 0x7ff bit-numbering space as the already-known capability mask)
   |
   ??? <- NOT YET LOCATED: the actual per-file classification step that decides
          "is this file audio, and which Object_Format bit does it get" from a
          raw filename/extension during the directory scan. This is the real
          fix target. Candidate location: devicemanager's own IPC-server-side
          scan-request handler (the mirror image of opt/media's
          eDevMgrGetEntries call) -- not yet located as of this writing.
```

### Step 1 — opt/hmi: the UI-side display (dead end, but ruled out cleanly)

`opt/hmi` contains the literal strings `"No playable files"`, `"No playable
files."`, `"%1: No playable files."`, `"No playable files available."`,
`DispNoPlayableOnPlayModeBtn`, `DispNoPlayableFile`.

`FUN_0023edb8` (vaddr `0x23edb8`) is a pure status-code -> QString formatter: it
reads a 5-byte status code via `FUN_000d8708(singleton, &local_84)` (a 1-line
memcpy getter pulling from `singleton+0x2074`), then switches on bytes of that
code to pick one of ~10 canned error strings. `"No playable files"` (string at
`0x44393c`) fires when byte 4 of the code (`local_80`) equals `1`.

This function is **just a renderer** — tracing who actually *sets*
`singleton+0x2074` hit a wall: the singleton accessor (`FUN_000d82e0`, a
lazy-init allocating a 0x2764-byte object) has **190+ call sites** across the
whole binary (it is a large generic app-state object, not scoped to
USB/media), and `FUN_0023edb8` itself has 0 resolved callers (2 unresolved
indirect refs, consistent with Qt signal/slot dispatch). **Abandoned this
path** in favor of tracing the actual VMF message instead (see below) — much
more tractable.

Also ruled out as a red herring: `opt/hmi` has its own separate
`LOG_PREF`/`ALLGO_MLC -l1` logging-verbosity env var — traced fully, it is the
**MirrorLink** subsystem's own log level (`mlc_set_log_preference`,
`QMetaType::registerType`/`QObject::connect` wiring for `MLC_CallbackEvent`
etc.), completely unrelated to USB/media enumeration. Do not waste time on it.

### Step 2 — opt/media: the VMF message and the "found nothing" check

Reproduced live in the emulator with a working serial console (see below): the
actual UI-visible chain is `opt/media` sending VMF `MSG_MEDIA_APP_ERROR_TYPE_RET`
with params `(2, 3)`, received by `opt/hmi`'s `VMediaProxy::HandleMediaError`,
which calls `SwitchToNoMediaMode` — that is what flips the UI into "no playable
files" mode. Serial log excerpt (M4A-only SD card):

```
VMediaProxy::MSG_MEDIA_APP_PLAYMODE_RET pData[1] = 48, iscurrentmode = 1,devid = 2
VMediaProxy::MSG_MEDIA_APP_DEVICE_STATE_RET pData[1]=4
VMediaProxy::MSG_MEDIA_APP_ERROR_TYPE_RET 2 3
VMediaProxy::HandleMediaError:.para[2]=2 3
VMediaProxy::SwitchToNoMediaMode audio_channel = 7,cur_channel = 7,...
```
followed by a flood of `ERROR: The pointer: m_Cursor == NULL !! (SetSelected
-: 410)` / `m_Scrollbar == NULL !! (ListBase -: 80)` / `eb == NULL !!
(UpdateList -: 928)` from the file-list widget choking on an empty result set.

On the sending side, `opt/media`'s `media_app_spt_send_msg_build`
(`FUN_00016248`, case `0x1a`) builds that `ERROR_TYPE_RET` message from a
per-device 4-byte field `DAT_000720e8[device]`, set by a small setter
`FUN_00015ac0(device, code, notify)` at `0x15ac0`. Its only caller that sets
`code=3` is `media_spt_analyze_media_type` (`FUN_0001a3a4`, name confirmed via
its own embedded debug string), which is itself a handler for an incoming
message (dispatch group=4, sub-id=1).

Assembly-verified decisive logic, `0x1a408`-`0x1a428`:
```c
bVar1 = param_1[2];              // a "media type found" bitmask from the incoming message
if ((bVar1 & 0x3e) == 0 && (param_1[4] & 3) == 0) {   // no other category bits set
    if ((bVar1 & 1) == 0) {      // AND bit 0 ("has audio"?) also clear
        FUN_00015ac0(device, 3, 1);   // -> "no playable files"
    }
}
```
If **every** bit in `bVar1` is clear, the device is declared to have no
playable media, regardless of how many files are actually on it — i.e. this
function does not compute anything about the drive itself, it just relays a
verdict it was handed in the group=4/sub=1 message.

**Patch attempts, both tested live in the emulator (NOT applied to the real
patcher/builds — emulator-only prototypes):**

1. First attempt: made the branch at `0x1a428` unconditional. **Worse** — it
   also skipped a `MOUNT_MODE_RET` notification the HMI's state machine needs,
   leaving the UI stuck on "Loading…" forever. Reverted. **Do not repeat this
   approach.**
2. Second attempt: NOP'd just the `bl FUN_00015ac0` call at vaddr `0x1a524`
   (file offset `0x14524` in that session's stock `opt/media`). Result:
   `ERROR_TYPE_RET` now reports `0` instead of `3`, `SwitchToNoMediaMode` no
   longer fires — the misleading popup/mode-switch is gone. **But the actual
   track list is STILL empty** (`TRACK_NUMBER_RET filename len = 0`, Selection
   screen still blank). This proves `bVar1` and the real track-list population
   share the same upstream source — suppressing the error signal alone does
   **not** make the files appear. This confirmed the real fix has to be found
   further upstream, not here.

### Step 3 — devicemanager: the real classification server

`opt/media`'s `eDevMgrGetEntries` call goes through `libdevmgr_interface.so`
(confirmed: thin IPC client only — `eMqSendMessage`/`eMqReceiveMessage`, no
classification logic). `race_daemon` was also checked and ruled out (19KB,
links the same interface lib, but far too small and has no extension strings
at all — just a mount-event forwarder for `mdev`).

The real server is **`usr/bin/devicemanager`** (405KB, links `libsqlite3` +
ICU). It maintains a SQLite database with `AUDIO`/`VIDEO`/`IMAGE`/`PLAYLIST`
tables, each row carrying `Content_Type` and `Object_Format` integer columns.

**Important reassurance: M4A tag parsing is NOT missing or broken anywhere in
this chain.** `devicemanager` has real, wired-up parsers —
`race_m4a_tag_parser`/`TPM_M4A_PARSER`, plus `TPM_MP4_PARSER`,
`TPM_FLAC_PARSER`, `TPM_ASF_PARSER` (WMA), `TPM_ID3_PARSER` (MP3),
`TPM_VORBIS_PARSER` (OGG) — all dispatched from one function
(`race_tpm_get_taginfo`, fully decompiled) keyed by a numeric format code. So
this bug is specifically that whatever **classifies** a file as
audio-and-which-format-bit in the first place is out of sync with the parser
roster and the already-patched capability mask — not a missing codec or
parser anywhere in this path.

The `0x7ff` mask pattern reappears here too: `dbm_compare_and_copy_metadata`
(fully decompiled, ~9.4KB) reads a stored `Object_Format` value back from the
`AUDIO` table and masks it — `FUN_0004dd70(path, 1, uVar24 & 0x7ff, result)` —
same bit-numbering space as `race_bfw_init`'s mask from `re-notes/rds-and-media.md`.

**Where the trail went cold:** traced the `INSERT INTO AUDIO(...Content_Type,
Object_Format...)` statement to `batch_insert_record` (fully decompiled) — but
that function only *copies* an already-computed `Object_Format`/`Content_Type`
pair from an entry struct built *before* it is called. The actual per-file
classification (filename/extension -> format bit, during the directory scan)
happens further upstream, in a function **not yet located** — most likely
`devicemanager`'s own IPC-server-side scan-request handler (the mirror image
of where tracing started, `opt/media`'s `eDevMgrGetEntries` caller).

## Working hypothesis for the fix

`bVar1`'s bit layout (bit 0 + mask `0x3e` for "other" categories) smells like
a coarse media-category classifier, computed by whatever handles the scan
request. If it is a cheap pre-GStreamer extension or magic-byte sniff with its
own small **static table of recognized extensions** — separate from both the
`0x7ff` capability mask and the PLAY-time `pfw_validate_playscope_parameters`
validator (see "Call chain for the enumeration gate" context in project
memory) — there is a real chance the fix is simply **adding `.m4a` (and maybe
`.flac`/`.wav`) to that table**: a config/data patch, not another code-logic
patch. This fits the overall pattern across this whole project: FLAC/WAV/M4A
were added to the engine's capability mask and the tag-parser roster at some
point, but a separate, older, cheaper classification step was apparently never
updated to match.

## Root cause pinned + fix validated (2026-12-08)

The static-table hypothesis above was **confirmed**. `devicemanager`'s
directory-scan function, **`dbm_fs_update_device`** (fully decompiled, 12.7KB),
matches each filename's extension via `strncasecmp` against a static table at
**vaddr `0x710b4`** (entries start at `0x710c4`, 16 bytes each:
`[ext_string_ptr, format_bit, content_type, ext_length]`). Reading the whole
table: `m4a` **is present**, with `content_type=1` (audio — correct), but
**`format_bit=0x10`**, while `mp3`→`0x01`, `wma`→`0x02`, `wav`→`0x04`.

So `.m4a` was never missing from the classification table at all — it has its
own distinct format bit. The actual bug is that bit `0x10` specifically gets
excluded somewhere in the aggregate check `opt/media`'s
`media_spt_analyze_media_type` does (the `bVar1`/`param_1[4]&3` logic in Step 2
above) — the exact mechanism of *why* bit `0x10` fails that check was **not**
fully resolved (a static re-reading of that logic suggested bit 4 should pass,
which does not match the empirical result — something about how the aggregate
bitmask gets built does not match the model yet).

**The fix that was tested and validated end-to-end:** changed the `m4a`
entry's format-bit field — **vaddr `0x71198`, file offset `0x61198`
(397720 decimal) in the stock `usr/bin/devicemanager`** this session's test
extracted directly from the firmware tar — from `10 00 00 00` to `01 00 00 00`
(i.e. reassigned `m4a`'s format bit to be identical to `mp3`'s). A clean 4-byte
data patch, same style as the already-shipped `--media` `0x7ff` mask patch,
just a different file/offset.

Validated in the emulator with an M4A-only SD image (nothing else on the
drive): the boot-time auto-scan no longer sends `MSG_MEDIA_APP_ERROR_TYPE_RET`
at all (previously `(2, 3)` every time); `Source -> SD card` shows
**`track1.m4a`** selected with a working Pause control; the log shows
`filename len = 12` (nonzero, was `0`), `MSG_MEDIA_APP_PLAY_EVENT_RET 0`, and
repeating `PLAYTIME_RET == normall source` — the same success signature as the
earlier "add an MP3" test. Screenshot-confirmed. **This is the real fix, not
error-suppression** — the earlier `opt/media` NOP patch (Step 2 above) only
silenced the error popup while leaving the track list empty; this one actually
populates the track list.

### Open caveat before porting this to the real patcher

This patch makes `.m4a`'s stored format-bit **collide with `.mp3`'s**. That
same format-bit value is *also* what `race_tpm_get_taginfo`'s tag-parser
dispatcher (`FUN_0004dd70`, same `devicemanager` binary) uses to pick which
metadata parser runs: format code `1` -> the ID3/MP3 tag parser, format code
`0x10` -> the real M4A tag parser (`race_m4a_tag_parser`/`TPM_M4A_PARSER`,
confirmed to exist and work correctly in Step 3 above). **With this patch,
M4A files will get tag-parsed with the MP3/ID3 parser instead of the correct
M4A parser** — likely wrong or missing title/artist/album metadata in the UI,
even though the file now enumerates and plays correctly.

Two ways forward, not yet decided:
1. **Ship this patch as a validated stopgap** if playback/enumeration working
   matters more than correct M4A tag display right now. Playback itself is
   unaffected (that is `media_player`'s own fix, documented in
   `re-notes/m4a-aac-ogg-decode-fix.md`, and is independent of this table).
2. **Do one more RE pass**: keep `m4a` at its correct format bit `0x10`, and
   instead find (and widen/fix) whatever specifically excludes bit `0x10` in
   `opt/media`'s aggregate check — the cleaner fix, but the exact mechanism
   was not pinned in this pass.

Not yet applied to `tools/rcd330_patcher.py` or any real build — validated
only inside the disposable emulator rootfs
(`/tmp/claude-fork-m4a-sdtest/devmgr_patch/`, ephemeral).

### Correction (2026-12-08): the format-bit-collision patch above is unnecessary — do not ship it

The owner caught the key flaw empirically: **when an MP3 is present alongside M4A,
the M4A files get tag-parsed with the CORRECT M4A parser**, not the MP3/ID3
one. That is only possible if `devicemanager`'s per-file classification
(`m4a` -> `format_bit 0x10`) is correct in BOTH the working and broken case —
so the bug was never in that extension table at all, and the `0x10`->`0x01`
patch above, while it does work, causes unnecessary metadata collateral
damage that a correct fix would not have. **Do not port that patch.**

### `bVar1` is NOT a stored per-device aggregate — live-debugging finding (2026-12-08)

Attached GDB to the running QEMU instance via its gdbstub (`-s`, `target
remote :1234`), breakpointed `media_spt_analyze_media_type` at `0x1a3a4`
(confirmed non-PIE: link vaddr == runtime vaddr), and captured real parameter
values across both an M4A-only boot and an M4A+MP3 boot. This **overturned
the aggregate-bitmask theory** from the section above:

- M4A-only boot: 1 breakpoint hit, `param_1[2]` (`bVar1`) = **`0x40`**.
- M4A+MP3 boot: 3 hits in sequence — first two also `bVar1 = 0x40` (identical
  to the M4A-only boot-time value — this looks like a generic,
  content-independent boot-time probe, not the real check), then a **third,
  later hit** with `bVar1 = 0x02` — clearly a *different* VMF message,
  triggered by the actual Source -> SD-card selection action in the UI, not
  the boot-time auto-scan. `0x02` is inside the `0x3e` mask the function
  checks, so this is the call that actually clears the "nothing recognized"
  condition and lets the drive enumerate.

So `bVar1` is delivered **fresh per-request**, not accumulated/stored as a
running per-device summary — the entire "where does devicemanager's
per-file data get OR'd into an aggregate" line of investigation from the
section above was based on a wrong model. The real question is: what sends
this VMF message (`media_spt_analyze_media_type`'s caller, frame #1 at
`0x27458` in `opt/media`'s dispatcher) with payload byte `[2] = 0x02`
specifically on a Source-selection action when MP3 is present, and what
would it send for the SAME selection action when the drive is M4A-only
(not yet captured — the debugging session died, see below, before this
comparison could be completed).

**GDB tooling failure, not a dead end on the actual bug:** right after
capturing that third hit, REA's `gdb_console` session got permanently wedged
(`cleanup_incomplete`, citing a GDB `continue` that hit a 120-second deadline
against the remote target) — confirmed NOT fixable by killing the orphaned
local `gdb` process and retrying; the server kept returning the identical
cached error for every subsequent session, including brand-new ones. This
looks like a real tool bug in REA's gdb-session cleanup path, reported
separately. **Next step, once a fresh GDB session is viable again:** repeat
the exact same breakpoint+capture on an M4A-only drive's Source-selection
action (not just its boot-time probe) to see what `bVar1` value (if any)
gets sent there, then trace `0x27458`'s own caller to find what actually
*decides* that payload value — that is the real fix target. If live
debugging stays unavailable, fall back to statically tracing "what sends a
VMF message to `media_spt_analyze_media_type` with `[2]=0x02`" instead of
the old, now-disproven aggregate-bitmask search.

### Further static tracing (2026-12-08): the transform is confirmed non-existent, and every VMF path but one is mapped

With live debugging unavailable (REA's gdb-session tooling got permanently
wedged — a real tool bug, not fixable by killing the underlying processes;
reported separately), continued with `rizin` directly against the extracted
`opt/media` binary.

**Confirmed: `bVar1` is a raw, untransformed byte, not computed from any
table.** Full disassembly of the dispatcher (`FUN_0002721c`,
`0x2721c`-ish) and `media_spt_analyze_media_type` traced the exact data
flow: `dispose_handler` calls `FUN_0002721c(r0=&payload[1], r1=payload[0])`.
Inside it, `payload[1]`/`payload[2]` are the group/sub-id lookup selector
(confirming the "dispatch group=4, sub-id=1" framing from the live-debug
section above), which resolves a handler and calls
`media_spt_analyze_media_type` with `r0 = payload+3`. Inside that function:
`payload[3]` indexes a per-device-slot state table at `0x71ed0` (gates on
two *pre-existing* persisted fields — a mount-state guard, unrelated to this
bug), `payload[4]` must be 0, and **`payload[5]` is `bVar1` itself, read
directly with zero transformation** — the bitmask logic (`tst r3,0x3e` etc.)
operates on this raw byte. **This retroactively re-confirms ruling out the
`devicemanager` format-bit table was correct** — there was never a hidden
mapping in this part of the chain for it to have been the fix for.

**This re-focused the hunt onto "who sends the type-0x88 message" (the outer
dispatch value that routes into this chain at all) — now exhaustively mapped
and NOT found.** `opt/media` has exactly 9 external-VMF-group handler
functions (named via their own log strings:
`media_vmf_send_message_to_media_app_from_{CM,exlab,diag,PSS,hmi,general,bt,
audio,power}`), plus a separately-named iPod/IAP2 cluster. All 9 (+3) were
fully decompiled. **Every one sets its internal type byte via an explicit
literal `mov`, never a passthrough of the external VMF group/event id** — so
the "maybe it is a wire-protocol passthrough, chase `opt/hmi`" hypothesis
from above is **disconfirmed**. Full mapping of every value in the
`0x85`-`0x9a` range:

| Sender | Type byte(s) | External VMF group |
|---|---|---|
| CM (Connect Manager) | `0x95`, `0x99`, `0x9a` | `200`/`0xc8`, by event_id |
| hmi | `0x8a`, `0x8c` | `0x29`, `0x71` |
| general | `0x87` | `0x28` |
| bt | `0x92` | `0x37` |
| audio | `0x8b`, `0x8d` | `0x42`, `0x48` |
| diag | `0x90`, `0x97`, `0x98` | `0xa1`, `0xa2`, `0x10` |
| exlab | `0x94` | `0x31` |
| PSS (media) | `0x8e`, `0x8f`, `0x96` | `0x2f`, by event_id |
| power | `0x91` | `0x2e`, `0xc` |
| iPod/IAP2 cluster | `0x93`, `0x86`, `0x85` | (separate naming convention) |

**`0x88` does not appear as an output of any of them.** Every named
external-VMF path in `opt/media` is accounted for with zero ambiguity. Since
`opt/hmi`'s only channel into `opt/media` is VMF, and VMF provably never
produces `0x88` per this exhaustive mapping, **the working hypothesis is now
that type `0x88` is self-generated inside `opt/media`** — a timer callback,
an mplayer sub-process completion event, or similar — not something
triggered by an incoming VMF message from `opt/hmi` or any other process at
all. Not yet confirmed.

**Open methodological flag, not yet resolved:** the "type `0x88`" framing
was derived during this static-tracing phase (from `dispose_handler`'s
literal `cmp r3, 0x88; beq` branch landing on the same log string /
`media_spt_analyze_media_type` call this doc's live-debug section
describes) — the *original* live-debug capture itself only recorded
"dispatch group=4, sub-id=1" and never independently confirmed an outer
`0x88` dispatch value via register/backtrace inspection. The chain connecting
the two is well-reasoned (dispose_handler's `0x88` case is the only static
path that reaches group=4/sub=1) but not cross-verified against the original
breakpoint hit's actual PC/backtrace. **Next step once live debugging is
available again: re-attach and confirm the outer dispatch value directly**
before chasing self-generated-event theories further.

### Live-debug session (2026-12-08, continued): `0x88` re-confirmed live again; found the real reason the "parallel dispatch" fix does not work

Rebooted fresh (new QEMU instance, `-s -S` + `-qmp` + VIP control socket all
together), re-attached GDB, set a hardware breakpoint at `media_spt_analyze_
media_type` (`0x1a3a4`). **Re-verified the exact same boot-probe pattern as
every prior run**: 4 fast, genuine hits (prologue byte-confirmed each time:
`push {r4,r5,r6,r7,r8,lr}`), all reading `bVar1=0x40` at `r0+2` (raw bytes
`03 00 40 00 00 48 00 00`) — this is now confirmed consistent across at least
3 independent boots this session, strengthening confidence it is a fixed,
content-independent startup probe, not noise.

**New finding before the real event: a one-time "Look! Safe to move?" driving
disclaimer overlay blocks the UI on a truly fresh boot**, with a dismiss "X"
button at approximately screen pixel `(745, 40)` (800x480). This was not hit
in the earlier non-GDB navigation-verification pass, likely because that run
happened to wait long enough before interacting that the overlay had already
cleared on its own. **Next attempt should dismiss this (or wait it out)
before the Source/SD-card taps**, or the taps land on nothing.

**The "parallel tool-call dispatch" fix from the previous round turned out to
be based on a wrong mechanism, even though the underlying diagnosis (continue
needs a concurrently-running trigger) was correct.** Sending a `Bash` call and
the `gdb_console continue` call as two tool_use blocks in one message does
**not** achieve real concurrency in this harness — empirically, the full
multi-step QMP trigger script (disclaimer dismiss, MEDIA press, Source tap, SD
card tap, ~6 seconds of sleeps total) ran to completion and every single QMP
call inside it failed with `"VM not running"`, meaning the GDB `continue` had
not actually resumed the target at any point during that entire window. Two
same-message tool_use blocks are evidently still dispatched/executed
sequentially by the harness, not concurrently — so the Bash script finished
(or at least started and got its early calls rejected) before `continue`'s
MI command ever reached the point of actually resuming the CPU. REA wedged
again immediately after, same signature as every previous time
(`cleanup_incomplete`, citing the `continue` that then had nothing to
correlate against).

**Corrected approach for next attempt:** use `Bash` with `run_in_background:
true` for the trigger script, confirm (via the task notification or a
separate check) that it has actually *started* and is sleeping/polling
independently, **then** issue the `gdb_console continue` call separately.
This gives a genuinely independent OS-level process that keeps running and
injecting input regardless of what the blocking `continue` tool call is
doing, rather than relying on same-message tool parallelism that this
harness does not appear to provide for a long-blocking MCP call alongside a
synchronous Bash call. Not yet tested — REA wedged again before this could be
tried; needs another session restart first.

QEMU instance from this attempt was left running (paused, not killed) in
case a fresh GDB session can reattach to it without a full reboot — same
approach that worked once earlier this session.

## RESOLVED (2026-12-08): the format-bit translator in `opt/media` drops M4A

### Meaning of type `0x88`

Not VMF at all, and not from another process. `media_app_message_dispose_handler`'s
own log strings label it: `"media vmf  media maplayer message incoming"` /
`MEDIA_MP_COMMUNICATION` / `media_drv_analyze_data`. `opt/media` runs an
in-process **"mplayer" thread** (`mplayer_receive_message_queue`, receive call at
`0x216c4` via `race_msg_queue_receivemessage`) that wraps the RACE engine
(`race_*` imports from `librace_iface.so`). It receives RACE events, builds reply
buffers, and posts them to the app task through `FUN_00025348(buf, len)`
(`0x25348` — appends a checksum, then enqueues as type `0x88`). That is why the
exhaustive VMF-sender map above found no sender.

### The function that computes `bVar1`

Captured live (scripted host gdb, see tooling notes): the `09 04 01 <dev> 00
<bVar1> ...` buffer is sent from `0x25444` inside a small wrapper at `0x25408`,
called from the mplayer thread's device-event handling (`0x21a18`, `0x2205c`),
right after a RACE device event (`r6 = [r5+8]`, the event struct). The wrapper
calls **`FUN_00024b14` (`0x24b14`)**, which builds the message:

```c
buf[0]=9; buf[1]=4; buf[2]=1; buf[3]=dev; buf[4]=status;
if (*(int*)(evt+0x3c) != 0)        buf[5] |= 0x01;
fmt = *(uint*)(evt+0x28);          // RACE "audio formats present on device"
if (fmt & 0x001) buf[5] |= 0x02;   // mp3
if (fmt & 0x002) buf[5] |= 0x04;   // wma
if (fmt & 0x008) buf[5] |= 0x08;   // aac   <-- patched, see below
if (fmt & 0x004) buf[5] |= 0x10;   // wav
if (fmt & 0x040) buf[5] |= 0x20;   // ogg/oga
if (fmt & 0x080) buf[7] |= 0x01;   // flac
if (fmt & 0x400) buf[7] |= 0x02;   // ape
if (buf[5]==0 && buf[7]==0) buf[5] = 0x40;   // "nothing playable"
```

`fmt` uses the same bit numbering as `devicemanager`'s extension table (and the
`0x7ff` capability mask): mp3 `0x01`, wma `0x02`, wav `0x04`, aac `0x08`,
**m4a `0x10`**, m4b `0x20`, ogg `0x40`, flac `0x80`, ac3 `0x100`, ape `0x400`.
**Bits `0x10` (m4a), `0x20` (m4b) and `0x100` (ac3) have no case at all.** A
drive whose only audio is `.m4a` therefore produces `buf[5]==0`, hits the
explicit `0x40` fallback, and `media_spt_analyze_media_type` declares "no
playable files". Any one mapped format on the drive sets a bit, the device is
accepted, and the browse/tag path (which never consults this byte) then shows
everything, M4A included, with the correct tag parser. This explains every
observation: `0x40` on M4A-only, `0x02` with an MP3 added, WMA also unblocking it.

Note the `0x40` hits are **not** a content-independent boot probe as assumed
earlier — they are this fallback firing on the M4A-only card (and, on a mixed
card, on events that arrive before the sync has registered the MP3). Also, the
verdict is delivered at mount/sync time; selecting SD as source sends no new
media-type message on an M4A-only card (gdb log line count unchanged across the
tap), the UI just displays the state already latched.

### The fix (one byte, `opt/media`)

`0x24b90`: `tst r3, #8` (`08 00 13 e3`) -> `tst r3, #0x38` (`38 00 13 e3`), so
aac|m4a|m4b all report as media-type bit `0x08`. `media_spt_analyze_media_type`
only tests that byte against masks (`0x3e`, bit 0, `0x40`), so which mapped bit
gets set is irrelevant downstream. File offset **`0x1cb90`** in stock-layout
`opt/media` (`0x1eb90` after the `--ffmpeg-media` patchelf pass shifts things;
the patcher applies it before patchelf). `devicemanager` is untouched, so M4A
keeps format bit `0x10` and its correct tag parser — none of the metadata
collateral of the abandoned format-bit-collision patch.

In `tools/rcd330_patcher.py` this is the third entry of `MEDIA_PATCHES`, applied
by `--media`.

### Validation (emulator, 2026-12-08)

| Run | Card | Build | media-type msg | Result |
|---|---|---|---|---|
| `run_m4aonly` | M4A only | unpatched | `0x40` x3 | `ERROR_TYPE_RET 2 3`, "Error: Device", no tracks |
| `run_m4aonly_fix` | M4A only | patched | `0x08` x3 | `filename len = 12`, `PLAY_EVENT_RET 0`, `PLAYTIME_RET` |
| `run_control_mix` | M4A+MP3 | unpatched | `0x40` x2, then `0x02` | same as the patched row |

Both of the last two rows end with `ERROR_TYPE_RET 2 1` after cycling through the
tracks (each starts, runs a few seconds, skips). Since the unpatched M4A+MP3 row
is the configuration known to play correctly in the car, that trailing code-`1`
error is the emulator's lack of a working audio sink, not something this patch
introduces. The patched M4A-only card is behaviourally identical to the
known-good configuration.

First real-hardware build with the fix:
`builds/std_plus_pss-6.5inch_5532_VW_PQ_ROW_NAtuner+media+ffmpeg-dbglog+font_apver5.9.9.14_full.tar`.
**Confirmed on real hardware (2026-12-08):** with this build an M4A-only card is
detected and plays normally in the car.

### Not covered

`ac3` (`0x100`) is still unmapped — an AC3-only drive would hit the same gate.
Left alone: nothing in this project has made AC3 decode work, so letting it
enumerate would only trade one error for another.

## Tooling notes specific to this investigation

- Reproduced via a FAT32 SD image (QEMU's `-drive if=sd,...`) — USB itself is not
  emulatable (no USB host controller model), but SD and USB go through the same
  `race_daemon`/`mdev` mount path on real hardware, so SD-in-emulator is a valid
  stand-in.
- The emulator's serial console only became useful for this because of a
  separate fix (console-mirror for `libmedia_fixes.so`-redirected stdio) — see
  [[reference-rcd330-emulator]] in project memory, and commit `cf99530` in
  `ergosteur/rcd330-fw` (the project's fork of `dmaniaa/rcd330-fw`).
- Real test-media files (not synthesized tones) live in `test-media/`
  (gitignored — real copyrighted audio from the owner's library, kept out of git).
- **Live capture without an interactive debugger:** `tools/emu/capture.sh
  [--fakesink] [--gst-logs] [--add SRC:DEST]... [--wait N] [--post N] <sd.img>
  <tag> [gdb-cmds]` boots QEMU (`-s -S`), attaches the host `gdb` in `-batch`
  mode with breakpoint `commands ... continue ... end` blocks (e.g.
  `tools/emu/gdb_mediatype.cmds`; default `gdb_none.cmds` just continues), waits
  for boot, drives the UI (disclaimer dismiss, MEDIA key, Source, SD card) over
  the VIP socket/QMP, and saves gdb log, serial log (`serial.clean` has the
  colour codes stripped) and screenshots under `$EMU_OUT/run_<tag>/` (default
  `/tmp/rcd330-emu`). Because gdb never waits on anything, this avoids the REA
  `gdb_console` wedge described above entirely. gdbstub breakpoints are
  system-wide by virtual address, so each `commands` block checks the prologue
  word at `$pc` to ignore other processes.
- **Emulator-only rootfs tweaks** are done by `tools/emu_overlay.sh` in the
  emulator fork (`ergosteur/rcd330-fw`), which appends a small cpio to the staged
  rootfs; `capture.sh` passes its flags through and `run_rcd330.sh` has the same
  ones (`--fakesink`, `--gst-logs`, `--overlay-add SRC:DEST`). `--fakesink`
  swaps the audio sink so tracks really decode (QEMU has no ALSA device);
  `--gst-logs` mirrors every per-track GStreamer log to serial; `--add` drops in
  a patched binary. Userspace `cpio` stops at the first archive's trailer, so
  the combined image cannot be verified by reading it back on the host — boot it.
  Example, all formats with full logs:
  `tools/emu/capture.sh --fakesink --gst-logs --post 150 sd_all.img allfmt`.
- **Harness gotchas (2026-12-08):** QEMU's SD model only accepts power-of-two image
  sizes (64M, 128M…); `capture.sh` now aborts with QEMU's own message if QEMU exits
  at startup. The emulated kernel occasionally oopses in `disp_work_func` (display
  driver) mid-run — unrelated to media, just rerun. Reusable inputs live in the
  gitignored `test-media/emu-cfg/` (fakesink config matching the shipped one, patched
  `opt/media`) and `test-media/sd/` (per-format and 7-format SD images).

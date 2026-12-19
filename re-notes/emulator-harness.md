# Emulator harness: the real-VIP merge breakage and its root cause

Reverse-engineering record of a self-inflicted breakage in the `rcd330-fw` emulator
harness after merging upstream's real-VIP support, and its root cause and fix. This is
about the emulator, not the firmware: nothing here is shipped or patched into the unit.
Build/run instructions for the emulator are in
[`../docs/reproducing.md`](../docs/reproducing.md) ("Emulator", "Run a test").

## Status

Working, in real-VIP mode (media + tuner), after the shim fix below. The sections below
are kept as the investigation history; later entries supersede earlier hypotheses rather
than deleting them.

## The merge and what it broke

The local `~/github/rcd330-fw` fork was merged with upstream `main` (local merge commit
`a59d171`, not pushed; pre-merge state kept as branch `pre-merge-backup`, pre-merge
`qemu-system-arm` kept as `build/qemu-system-arm.pre-merge-8246f768`). Upstream replaced
the simulated VIP with the real `vipImage.bin` running in a second QEMU
(`qemu-system-rh850`) bridged over a unix socket. `tools/emu/capture.sh` was adapted to
start that second process (`VIP_IMAGE` selects the image, `VIP_CODING_HEX` the coding) and
the unit boots to the UI, but the scenarios were **not** back to working:

- With upstream's default PQ coding the UI came up in Chinese and the SD playback check
  did not run (see "Language race" below — later superseded: the language was not decided
  by the coding). The SD tap had also moved (SD card is the first row of the source popup,
  `tap 150 182`; it was `150 244`, now the greyed-out USB row). With the tap fixed the SD
  source was selected but the page stayed on "Loading..." for the 40 s wait and no track
  played (last HMI step logged: `AUDIO_CM_BUILD_SOURCE_CONNECT_REQUEST`).
- `TUNER <freq> <PS>`, the tune arrows, the band button and `ENC TUNE` had no visible
  effect on the radio page (stuck at 88.3 MHz) and `TUNER_TRACE 1` produced no `EVT TUNER`
  lines, with either the stock or the NA `vipImage.bin`.
- Upstream's own launcher (`run_rcd330.sh --headless`) gave a black screen with this
  project's build.

Everything below "Two VIP modes" describes the harness as it worked before the merge, or
the investigation that followed.

## Two VIP modes: `EMU_VIP=sim` and `EMU_VIP=real`

> Superseded in part: since the pss fix ("Cause of the real-VIP mode stall" below)
> `EMU_VIP=real` is the default and plays media; the description of real mode's stall
> here is history.

`capture.sh` has two modes, because the real-VIP emulation did not do what the media
scenarios needed:

- **`EMU_VIP=sim`: media playback works.** Runs the pre-merge QEMU with its simulated
  VIP, i.e. the setup every pre-merge media result was produced on. Checked with
  5.9.9.28 and 5.9.9.29: Source → SD card plays, tags shown, `MSG_MEDIA_APP_PLAYTIME_RET`
  ticking. It needs the pre-merge `qemu-system-arm`, by default
  `~/github/rcd330-fw/build/qemu-system-arm.pre-merge-8246f768` (`EMU_SIM_QEMU`
  overrides). To rebuild it: check out rcd330-fw's `qemu` submodule at commit `8246f768`
  in a separate worktree, build it the way `tools/build_qemu.sh` does, and copy
  `build/qemu-system-arm` to that name. Source popup rows here: SD card (150,304), USB.
- **`EMU_VIP=real`: boots, English, SD source can be selected, but (before the fix below)
  nothing plays.** Needed for anything about the real `vipImage.bin` (band plan).
  `ui_bandplan.sh` needs this mode. Source popup rows: SD card (150,182), USB, BT audio,
  AUX.

What was known about the stall in real mode (5.9.9.28, `run_df1` vs the sim reference)
before the root cause was found: both runs were identical up to the SD tap (card
mounted, `MSG_MEDIA_APP_DEVICE_MOUNT_MODE_RET`). After the tap the HMI sent
`AUDIO_CM_BUILD_SOURCE_CONNECT_REQUEST`; in sim mode
`AUDIO_CM_BUILD_SOURCE_CONNECT_RESULT 0` followed and `media_player` started, in real
mode the result never arrived and the page stayed on "Loading...". The connect at boot
(radio source) did get its result in real mode. Per rcd330-fw `docs/ipc-and-vgw.md`,
`audio_proc` forwards a source connect to the VIP (IPCL `(0x03,0x00)` command `0x00`) and
waits for its ACK, so the hypothesis at the time (not verified, no trace on that link)
was that the real VIP did not acknowledge the switch to a media source. Ruled out:
missing VIP data flash (`capture.sh` passes `dflash-file=`, default a fresh file per run,
`VIP_DFLASH` to keep one; no change), language, the power-state cycle (`WS_RUNNING` and
`wangqin cur main` both logged before the tap).

## Language race

> Superseded: there is no race in the HMI. The language block went unread because `pss`
> had crashed ("Cause of the real-VIP mode stall" below); with the shim fixed, 21 of 21
> boots read it and came up in English without any HMI patch. The run table and patch
> below are kept as history.

Under the merged emulator the unit usually booted in zh_CN (tofu glyphs, as most builds
carry no Chinese font). Upstream documents the mechanism for the 5624 `hmi` in
rcd330-fw `docs/hmi-internals.md` ("Language"): the HMI starts at language index 1
(zh_CN) and picks the real one once, early in boot, from the reply to a read of the
`HMI_SYSTEM_SETUP_PSS_NEWBLK` settings block; the outcome depends on boot timing. Not
re-derived in the 5532 PQ `hmi`; what follows is what was observed.

Confirmed by runs (each row is one boot, radio page screenshot):

| Build | VIP coding | Seeded setup block | Result |
|---|---|---|---|
| 5.9.9.28 | MQB (`VIP_PLATFORM=mqb`) | none | English, then zh_CN on a repeat |
| 5.9.9.28 | PQ | none | zh_CN |
| 5.9.9.28 | PQ | `language: en_US` | zh_CN, then English on a repeat, then 4x zh_CN + 1x English |
| 5.9.9.29 (debug) | PQ | `language: en_US` | zh_CN |
| 5.9.9.29 (debug) | PQ | all-zero payload | zh_CN |
| 5.9.9.29 (debug) | MQB | `en_US` / none | zh_CN / zh_CN |

So identical configurations gave both results: it was a race, and neither the coding nor
upstream's `"language": "en_US"` pre-seed (`tools/emu/coding_en.json`, passed to
`build_rootfs.sh --coding-file`) settled it for this firmware. Also without effect after
boot: `LANG 1 <1|2|3>` on the VIP control port, and `IGN 0` / `IGN 1` (no second
`OnSendPSSReadSystemSetupStatusRequest` in the serial log). The seeded block had the size
the 5532 `opt/pss` expects (block table entry: 0x1c bytes total, 2 copies), so a wrong
block size was ruled out.

**Cause, confirmed from the serial logs.** The HMI sends its one read of block 0x4b
(`VPSSProxy::OnSendPSSReadSystemSetupStatusRequest`). On English boots the reply arrives
(`VPSSProxy::RecieveVmfMsg ... Data[1]=75`, status 0, language taken from `pData[0xb]` via
`FUN_000509b0` in `VPSSProxy::RecieveVmfMsg` `0x1c5a90`); on zh_CN boots **no reply for
block 75 is ever logged**, so nothing overrides the built-in default, index 1 = zh_CN. In
the reply-less boots the request is sent later in boot (after the other PSS replies have
started) and sits next to `VMF sendto: Connection refused` lines; why the reply is lost
was not traced before the pss crash was found. The 5532 PQ `hmi` has this code at the
same addresses upstream documents for 5624 (`0x1c5a90`, `0x509b0`, `0x50abc`, `0x531a8`,
`0x60e3c`).

**Fix used while the race was unexplained (emulator only, deterministic):
`tools/emu/hmi_default_en.py`.** `capture.sh` overlays a copy of `opt/hmi` whose built-in
default is en_US, so a lost reply leaves the UI in English, and a delivered reply reads
the seeded `en_US`. Three instructions (addresses for the plain hmi; the script matches
byte patterns because debug builds carry an hmi shifted by 0x2000 by patchelf):

| Address | Function | Change |
|---|---|---|
| `0x53208` | `VDisplayProxy::Init` | `str r4,[sl,#0x48]` -> `str r5,[sl,#0x48]` (language 1 -> 0) |
| `0x5320c` | `VDisplayProxy::Init` | `str r4,[sl,#0x44]` -> `str r5,[sl,#0x44]` (region 1 -> 0) |
| `0x60ef4` | `hmi_wrapper_igdt_init` | `mov r0,#1` -> `mov r0,#0` before `bl 0x31d210` |

Checked: 5.9.9.28 one boot English; 5.9.9.29 (debug, previously zh_CN in every run) two
boots English with `EMU_LANG_TRIES=1`, one of them a boot with no block-75 reply.
`EMU_STOCK_LANG=1` skips the patch; an explicit `--add ...:opt/hmi` replaces it. The patch
is never applied to firmware builds. Not covered: a boot where the read *fails* (status in
0x3ec) with no seeded block, which sets region 1 explicitly; the seeded block avoids it.

This patch is superseded (see "Cause of the real-VIP mode stall" below) but
`capture.sh` keeps the guard that applies it: after each boot it measures the ink width
of the first preset label on the radio page (English "Empty" = 62 px, zh_CN = 18 px) and
reboots until it is English, up to `EMU_LANG_TRIES` (default 5) boots of `--wait`
seconds each. The result is written to `marks` ("language: English after N boot(s)").
The check assumes the unit boots to the radio page with empty presets. Other knobs:
`EMU_CODING` (coding JSON, default `tools/emu/coding_en.json`; the rootfs cache is
rebuilt when its hash changes) and `VIP_PLATFORM=pq|mqb` (VIP coding globals; default
pq).

## Cause of the real-VIP mode stall: `pss` crashed in rcd330-fw's HAL shim (root cause, fixed)

Everything listed above as broken in real-VIP mode (language race, SD "Loading...", dead
tuner) had one cause. This supersedes the hypotheses in the sections above ("VIP does not
acknowledge the switch", "why the reply is lost was not traced").

Confirmed chain, each step observed:

1. **`opt/pss` dies with SIGSEGV about 1 s after start** (exit status 139 from a wrapper
   script; it stays as a zombie, shown as `[pss]` by `ps`). Core dump, thread LWP 714:
   `strncmp` ← `libhal_gpio_shim.so` ← `open()` ← pss `0xa608`, opening
   `/pss1/HMI_SYSTEM_SAFECODE_REMAINING_ATTEMPT_PSS_BLK.pss`. The faulting instruction is
   `push {r4, r5}` with `sp = 0x2ab39b58`, inside the thread's guard page (`0x2ab39000`,
   no access) just below its 12 KB stack (`0x2ab3a000`-`0x2ab3d000`): a **stack overflow**.
   `libhal_gpio_shim.so` is rcd330-fw's emulator shim, preloaded into every process via
   `LD_PRELOAD` (`tools/arm_hal_shim/hal_gpio_shim.c`). Not a firmware bug: without the
   shim pss runs. **Exact cause (from the same core):** pss calls `open()` with
   `sp = 0x2ab3ac98`, i.e. 3224 bytes of stack left; inside the shim the next frame has
   `sp = 0x2ab39b58`, 4384 bytes lower. The source shows only a 128-byte buffer in
   `shim_open_impl()`, but the compiler inlined `open_virtual_mtd5()` →
   `mtd5_fill_ff()` into it, and that function has `uint8_t ff_buf[4096]`, so *every*
   `open()` in every process reserved 4.4 KB. Introduced by upstream commit `622bba0`
   ("virtual /dev/mtd5 & /dev/mtd0"), one of the six commits merged; the pre-merge shim
   did not have it.
2. With pss dead, the HMI's later settings reads get no reply (the "Language race": early
   reads are answered, the `HMI_SYSTEM_SETUP_PSS_NEWBLK` read is answered only when it
   happens to be sent before the crash).
3. `pwr_agent`'s health monitor (`pa_app_health_monitor_periodic_handler`, `FUN_0000cdcc`
   at `0xcdcc`) pings every registered client (VMF event `0xd9`) and counts misses in a
   3-byte-per-client table at `0x1bbfe`; client table at `0x1b630`, 0x18 bytes each, first
   byte the VMF group, index 2 = `./pss` (group `0x8c`). After 10 misses it sets the
   third byte of the VIP watchdog keepalive (IPCL `01:03`, `[0x02, seq, status, vipEnabled]`)
   to **3** in place of 1, once every 10 s. Observed: first status-3 keepalive about 10 s
   after `START_COMPLETE`.
4. **The real VIP stops talking the moment it gets the status-3 keepalive**: its last
   message is 50-100 ms after it in every traced run, then nothing for the rest of the
   run, while the bridge keeps cycling and the RH850 CPU keeps running (timer interrupts,
   idle loop at `0x1c3da`). What the VIP firmware does internally on status 3 was not
   reversed (on hardware it presumably resets the SoC). The pre-merge simulated VIP
   ignored the byte, which is why sim mode never showed any of this.
5. A silent VIP answers neither `audio_proc`'s source connect (IPCL `03:00` cmd `0x00`,
   retried 6 times) nor tuner commands: hence "Loading..." and the dead tuner.

**Fix (emulator only): `tools/emu/pss_noshim.sh`.** In real mode `capture.sh` overlays the
real binary as `/opt/pss.real` and a two-line script as `/opt/pss` that unsets
`LD_PRELOAD` and execs it (pss uses nothing the shim provides). `EMU_STOCK_PSS=1` skips
it. Result, checked on 5.9.9.28 and 5.9.9.29: no status-3 keepalives, VIP alive for the
whole run, Source → SD card plays with tags, tune knob works. `EMU_VIP=real` is now the
default; `EMU_VIP=sim` remains as a reference and still needs the archived binary. The
proper fix is in rcd330-fw's shim (next). Not checked: whether pss also crashes in sim
mode (same shim, so presumably yes, with the simulated VIP ignoring it).

**Proper fix in the shim, fork branch `fix/hal-shim-open-stack`, commit `380f939` on top
of upstream `ae7adf5`; kept here as `tools/emu/rcd330-fw-hal-shim-stack.patch` (source
only; rebuild the `.so` as below).** `mtd5_fill_ff()` uses a static buffer (its callers
hold `g_mtd5_init_lock`), the cold `open_*()` helpers and `shim_open_impl()` are
`noinline`, and `open()`/`open64()` send any path outside `/dev/` and `/sys/` straight to
libc, so the wrapper costs about 32 bytes. Largest frame in the library: 308 bytes (was
4384). Merged into the fork's local `main` (`27eb163`), not pushed, not yet sent
upstream.

Results with the fixed shim, stock pss startup (`EMU_STOCK_PSS=1`) and **no** HMI language
patch (`EMU_STOCK_LANG=1`), 5.9.9.29:

| Check | Result |
|---|---|
| pss survives (core-dump wrapper, 8 short boots) | 8 of 8 |
| Language from the PSS block, no hmi patch (21 boots) | English 21 of 21 |
| Full run, Source → SD card | plays, 162 playtime ticks, VIP alive to 227 s, no status-3 |
| Unhealthy (status-3) keepalives | 1 of 21 boots, see "Open" below |

**Stock 5624 is affected too.** Upstream's bundled
`original-fw/std_plus_pss-6.5inch_5624_VW_PQ_ROW.tar`, unpatched, one boot each, pss under
the core-dump wrapper, `--fakesink` only (`--gst-logs` needs `libmedia_fixes.so` and
makes `emu_overlay.sh` stop on stock firmware):

| Shim | pss | Status-3 keepalives | VIP | SD playback |
|---|---|---|---|---|
| upstream `ae7adf5` prebuilt (md5 `ae40e7f4...`) | exit 139 (SIGSEGV) | 21, first at 25.9 s | silent from 25.8 s | none |
| fixed (md5 `4767dd85...`) | alive | 0 | alive to 227 s | plays (312 playtime lines) |

## Upstream's own fix (rcd330-fw `cc82dfa`)

Upstream fixed the same crash differently: the 4 KiB buffer became `static const`
(pre-filled), the build fails on any frame over 1024 bytes
(`-Werror=frame-larger-than`), and SIGIO now goes only to the SRQ worker thread. No fast
path for ordinary opens and no forced out-of-line helpers. Tested without merging, by
overlaying upstream's new prebuilt (md5 `6554eef1...`, 20564 bytes) as
`opt/lib/libhal_gpio_shim.so` with `EMU_STOCK_PSS=1` (pss under the shim), `--fakesink`,
the existing QEMU build (submodule `c8dc51c` plus the local change):

| Firmware | SD image | pss at 71 s / 127 s / 187 s | SD playback |
|---|---|---|---|
| stock 5624 | `sd_media.img` | alive / alive / alive | "Error: Device" (same with the fork's shim: the image, not the shim, is the cause) |
| 5.9.9.45 | `sd_media.img` | alive / alive / alive | "Error: Device" (same cause) |
| 5.9.9.45 | `sd_all7.img` | alive / alive / alive | plays (336 playtime lines, no error lines) |
| stock 5624 | `sd_all7.img` | alive / alive / alive (same PID throughout; checks at 71 / 135 / 198 s) | plays `a_mp3.mp3` (499 playtime lines, no error lines; run `upshim5624mp3`) |

Confirmed: pss no longer crashes under upstream's shim and SD playback works, on stock
5624 (MP3) and on 5.9.9.45. Seen on the stock run and not looked into: `media_player` was
started 8 times, alternating between the MP3 (played to its end) and a second item dropped
after 2 playtime lines with no error line (probably the next file, a format stock firmware
cannot play; not determined). Not measured: the keepalive status byte, upstream's SIGIO
change in isolation, and the rare second status-3 trigger below (3 boots are too few).
`sd_media.img` now gives "Error: Device" on the Media page with either shim (control run
`ourshim1`); it holds the `homebrew/` and `video/` test folders, cause not looked into.

`capture.sh --fw` now finds the cache for tars inside rcd330-fw's `original-fw/` (the
builder names that cache directory without the path hash).

So the language was never a race in the HMI: with pss alive the saved setup block is
always read, and `hmi_default_en.py` is no longer needed (still applied by default,
harmless). `capture.sh` keeps the `pss_noshim.sh` overlay by default because it works with
any rcd330-fw checkout; with the fixed shim both `EMU_STOCK_PSS=1` and `EMU_STOCK_LANG=1`
can be set.

## Open: a second, rare status-3 trigger

In 1 of 21 boots with the fixed shim the keepalive still went to status 3 at 26.3 s (VIP
silent from 26.36 s) although pss was alive (no exit from the wrapper, language English).
Which client missed its checks was not caught: 12 further boots with
`tools/emu/ui_health.sh` (dumps the tables above from the live guest) were all healthy.
One boot with the first, partial version of the fix (static buffer + noinline only, no
fast path) showed the same picture. Hypothesis, not verified: a service that starts
slowly under emulation and misses 10 one-second checks. Client table as decoded by
`tools/emu/health_decode.py` (index, VMF group, command):
1 `0x8e ./vgw`, 2 `0x8c ./pss`, 4 `0x2e`, 5 `0x4d ./audio_proc`, 6 `0x21 ./bt`, 7 `0x6e`,
11 `0xa7 ./diag_eol`, 13 `0xa8 ./diag`, 14 `0xa9 ./screenshot`, 15 `0xd7 ./start_carplay.sh`,
16 `0xd6 ./connect_mgr`, 18 `0xd4 ./exlap`, 19 `0xd8 ./launch_aa.sh`; entries with group 0
(media, hmi, wifi, scripts) are not monitored.

## Building the shim (two traps, both hit)

- Use zig, as upstream's shipped prebuilt was (`zig cc -target arm-linux-gnueabi.2.13
  -mcpu=cortex_a9 -O2 -g0 -shared -fPIC -Wl,-s hal_gpio_shim.c -ldl -lpthread`, zig 0.17.1
  on `build-host`). The `arm-linux-gnueabi-gcc` branch of rcd330-fw's
  `tools/build_shims.sh` compiles against the build host's modern glibc headers, which
  emit a reference to `fstat` (old glibc only exports `__fxstat`): every preloading
  process then dies with `symbol lookup error: ... undefined symbol: fstat`.
- No `__attribute__((constructor))` in the shim: the firmware's glibc 2.13 loader jumps to
  address 0 when it runs `.init_array` of a zig/lld-built library (seen with
  `/usr/bin/cp`, which is a libusb tool, not coreutils, and `qemu-arm -L <stage>`
  reproduces it in a second). The real `open` is therefore looked up on first use.
- Quick load test without booting: `qemu-arm -L <stage> -E LD_PRELOAD=<new.so>
  <stage>/usr/bin/cp` must print usage, not crash.

## Tools added while tracing this (all emulator-side)

- `RCD330_IPCL_TRACE=1`: logs every IPCL message crossing the RH850 bridge and the bridge
  state to `qemu.log` (`IPCL > grp:sub (len) hex [ms]` host→VIP, `IPCL <` VIP→host,
  `BR ...`). This is a local patch to rcd330-fw's `qemu/hw/misc/rcd330_vip.c`, not
  committed there; kept here as `tools/emu/qemu-ipcl-trace.patch` (apply in the `qemu`
  submodule, rebuild with `ninja qemu-system-arm`).
- `gx '<cmd>'` in `--ui` scripts / `tools/emu/guest_exec.py <run>/cmd.sock '<cmd>'`: run a
  shell command in the guest over rcd330-fw's UART2 shell (real mode). The guest has no
  `od`/`hexdump`, and its `cp` is not coreutils: use `cat a > b`, and
  `--add tools/emu/guest_hx.sh:usr/bin/hx` for hex dumps (`dd ... | hx 16`).
- `EMU_APPEND` (extra kernel command line), `VIP_QEMU_ARGS` (extra `qemu-system-rh850`
  arguments, e.g. `-d int,cpu_reset -D file`), `VIP_DFLASH`.
- Getting a file out of the guest: write it to the SD mount
  (`/tmp/race/mount/base/0_0/`, rw) on a scratch copy of the image, then `mcopy -i`.

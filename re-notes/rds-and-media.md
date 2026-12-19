# RDS and media-format investigations

## RDS / RBDS — region patch is orthogonal (2026-11-27)

**Bottom line: RDS is NOT region-gated in the VIP firmware. The region=1 (NAR)
patch neither enables nor breaks RDS — basic RDS (station name PS + RadioText)
works the same in all regions. No extra VIP change is possible or needed for RDS.**

Proven from the VIP decompile:
- **No SAF775x/DSP register-writer reads the region var `fee007f8`.** The ~34
  SAF775x driver functions (`0x3cxxx–0x40xxx`, `0xf2xxxx` register writes, incl.
  RDS demod config) program the DSP identically regardless of region.
- The DSP/tuner path does not read the CAN country code either (`fee00018` /
  Ch47 `ML_Country_Code` is touched only by the adaptation dispatcher `0x21f9a`,
  its writer `0x23354`, and `0x1eac2` — never by a DSP/RDS function).
- `fee007f8` (region) drives **only** band limits/step (its 18 readers are all
  band-plan/seek functions on the `0x577a0`/`0x57818` tables). The sibling
  block-`0x71` bytes (`fee007fc`/`fee00800`) are just FM/AM last-station memory.
- RDS PS (8-char) is in the standard tuner data flow: VIP emits it in the `0x3d`
  status frame → VMF `0x6F` → HMI, region-independent. The RDS/AF state machine
  (`fee00874/875` flags) runs the same for all regions.
  **Corrected 2026-12-08:** an earlier version of this bullet said RadioText
  travels in a `0x3f` frame. It does not: `0x3f` is the preset table and the VIP
  never decodes RadioText. See [`rds-pipeline.md`](rds-pipeline.md).

Nuances (separate from "does RDS work"):
- **RBDS vs RDS display differences** (PI-code → US callsign like "WABC"; US NRSC
  PTY category names) are **HMI-side** (`VAMFMProxy 0xad0f0` / `VTunerMainPage`),
  not in the VIP. If the HMI lacks NAR PTY/callsign tables, that only affects
  display niceties, not whether PS/RadioText appear. Separate HMI investigation if
  wanted.
- **FM deemphasis** (50 µs EU vs 75 µs US) was *not* found region-gated in the DSP
  driver — likely a fixed constant. If fixed at 50 µs, US FM audio is slightly
  bright. Audio-quality detail, independent of RDS; exact source not confirmed.

**Bench test:** flash the region=1 build, tune a strong local FM station that
carries RDS, and check for station name (PS) + RadioText. If PS shows → RDS works
(expected). If only the callsign/PTY *naming* looks off → HMI-side RBDS polish,
not a VIP issue.

### RDS display (HMI) — why it is clunky, and fixability

> **SUPERSEDED 2026-12-08 by [`rds-pipeline.md`](rds-pipeline.md).** The end-to-end
> trace showed several claims below are wrong: there is no RadioText at all,
> `m_pRadioText` shows the PS, the VIP already debounces the PS, status frames are
> event-driven, and the frequency/name switching only happens in HMI region mode 2.
> Kept for history; do not plan work from this section.

Characterized `VTunerMainPage::UpdateStationInfo` (`0x12226c`, `opt/hmi`). There
*are* two widgets: `m_pStationName` (obj `+0x13c`) and `m_pRadioText` (`+0x140`);
PS name buffer at obj `+0x56` (8 bytes), freq at `+0x54`. Called from 5 sites on
band-change/station-info/RDS notifications.

Proven clunk sources:
1. **No change-detection** — every RDS/status frame rebuilds the strings and calls
   the widget `setText` slot unconditionally, even when the text did not change →
   redraw/flicker.
2. **Name field flaps between frequency and PS** — when the PS buffer is empty it
   formats the *frequency* ("101.5") into `m_pStationName`; when PS is present it
   shows the 8-char name. On weak signal or **dynamic PS** (stations rotating the
   8-char PS to fake scrolling), the big field **bounces between frequency and
   name every update** — the most visible jitter.
3. **No RadioText marquee** — the only "scroll" code in the binary is list
   scrollbars (BT/media). RadioText is shown in a fixed-width field and **statically
   truncated**, never scrolled; `m_pRadioText` is also abruptly cleared/repopulated
   on band change / no-RDS.
4. **No PS debounce / dynamic-PS assembly** → strobing on dynamic-PS stations.
5. The `"Non RDS detect (sec)"` ETM timeout (`0x42e938`) governs how fast it
   declares RDS lost and reverts to frequency; if short, it worsens the flap (exact
   consumer not traced).

**This matches the user's report** ("expects only a station name; field short;
garbles with no live scroll"): the display is PS-centric, RadioText is not scrolled,
and dynamic-PS stations strobe.

**Fixability — bigger than the constant patches.** Every improvement is an
`opt/hmi` **code patch** (inject logic into a 9.8 MB Qt4/IGDT binary — no source),
riskier and harder than the band-plan/media constant flips:
- **Change-guard / debounce** (best ROI): only `setText` when the string actually
  changed → kills flicker. Needs injecting a compare+branch.
- **Hold last-good PS** for a few seconds instead of reverting to frequency →
  stops the flap. Needs a small timer/cache.
- **Possible cheap mitigation:** raising the `"Non RDS detect (sec)"` timeout if
  it is a simple constant (unverified) could reduce the flap with minimal risk.
- **True RadioText scrolling marquee:** the largest change (no scroll widget to
  reuse); a cheaper partial is widening the RT field or timer-cycling RT in chunks.

Open RE item before attempting: decode the `VAMFMProxy` `0x6F` handler that writes
`+0x54/+0x56` to confirm update frequency and whether RadioText is even stored
distinctly from PS. Recoverable if a patch breaks the tuner page (reflash a stock
`middleware`/full package), but higher risk than prior mods.

**Status: PARKED (2026-11-27).** Decided to defer. Best pursued once the
**dmaniaa QEMU emulator is built** — unlike the VIP band-plan work (the emulator
stubs the VIP), the HMI boots fully in the emulator, so a patched `opt/hmi` tuner
page can be *seen and iterated* there, with RDS/tuner data injected via the
emulator's `rcd330-vip` stub / CAN-BAP simulator. That makes it a safe,
fast-iteration target (no hardware flashing to test each attempt). Prereq:
build the emulator — the clone at `~/github/rcd330-fw` was checked out **without**
the QEMU submodule, so `git submodule update --init` + `tools/build_qemu.sh` etc.
are needed first (future task). When resumed, start with the low-risk recon
(the "Non RDS detect" timeout constant + the `0x6F` handler) then the
debounce/hold-PS patches, testing each in QEMU.

## Media playback formats

The player is a **GStreamer-0.10 "RACE" framework** (`etc/race_mp_config.xml` maps
logical roles → elements) with Freescale (`mfw_*`, `imx-mm`), Allgo, and ffmpeg
plugins. Key components: `usr/bin/media_player`, `usr/lib/librace_iface.so`
(scanner + supported-formats validation), `opt/media` (the VMF media service).

### Currently present at the engine level (decoders/demuxers all physically ship)
- **Audio:** MP3 (`mpegaudioparse`+`ffdec_mp3`/mfw), **AAC/AAC+** (`mfw_aacdecoder`),
  WMA (`beepdec`/ffmpeg), OGG/Vorbis (`mfw_vorbisdecoder`), APE (`allgoapedec`),
  WavPack (`.wv`), **FLAC** (`allgoflacdec`+`flacparse`), **WAV** (`wavparse`).
- **Containers:** AVI/ASF/MP4/M4A/M4B (`aiurdemux`, `avidemux`).
- **Video:** H.264 / MPEG-2 (`vpudec`), WMV/FLV (ffmpeg).
- `media_player` has full pipeline paths for `.mp3/.aac/.ape/.flac/.m4a/.m4b/.mp4/
  .oga/.ogg/.wav/.wma`, and `librace_iface.so`'s scanner whitelist already lists
  **aac ape flac m3u m4a m4b mp3 mp4 oga ogg wav wma wv**.

### The gate

> **Not to be confused with:** this is the *static, global* capability mask,
> already patched and shipped (see below). There is a separate, *per-drive,
> content-dependent* "no playable files" bug — a drive with only M4A files
> shows no playable media until another format like MP3 is added alongside it
> — fully documented in `re-notes/enumeration-gate.md`. That one is NOT fixed by
> this mask patch (confirmed: the mask is already `0x7ff` in every build that
> exhibits the bug). Its root cause is a second, separate format-bit
> translator in `opt/media` (`0x24b14`) with no case for M4A; fixed by a
> one-byte patch that `--media` now also applies.

Even though the decoders ship and the scanner lists the extensions, the **HMI only
exposes MP3/AAC/OGG/WMA**. A "**supported audio formats**" config (an array/enum,
validated in `librace_iface` — string `"Config param for supported audio formats
is invalid"`) is what actually limits what's browsable/playable. So the missing
formats are **present-but-not-enabled**, gated by that one config.

### Per requested format
| Format | Status | What is needed |
|---|---|---|
| **AAC** | ✅ already works | nothing |
| **MP4 / M4A** (AAC-in-MP4) | enableable | decoders+demux+`media_player` paths present; add to the supported-formats config |
| **FLAC** | enableable | `allgoflacdec`+`flacparse` present, role mapped; config-enable only |
| **WAV** | enableable | `wavparse` present, role mapped; config-enable only |
| **ALAC** | feasible, hardest | bundled ffmpeg has an ALAC decoder, but `.m4a` routes to the AAC decoder — needs a pipeline route to `ffdec_alac` + an `alacdec=ffdec_alac` role in `race_mp_config.xml` + config-enable. Not just a flip. |

### The exact enablement patch (PINNED & verified)

`opt/media` init `FUN_0x1d3a0` builds a `race_initialize` config struct and sets the
**audio-format bitmask at struct offset `0x30`**. `librace_iface.so`'s
`race_bfw_init` (`0x27eac`) validates it (valid audio bits = `0x7ff` = 11 formats)
and filters the media-DB browse query by `Object_Format & mask`. The mask is a
hardcoded literal, variant-gated between two values (`0x483` / `0x203`), each a
literal-pool word referenced exactly once. **Set both to `0x7ff` (enable all
engine-supported audio formats):**

| File offset | vaddr | stock | → patch |
|---|---|---|---|
| `0x15cbc` | `0x1dcbc` | `83 04 00 00` (0x483) | `ff 07 00 00` (0x7ff) |
| `0x15cc0` | `0x1dcc0` | `03 02 00 00` (0x203) | `ff 07 00 00` (0x7ff) |

4 bytes total. Verified: re-opened the patched binary in Ghidra — both literals
read `0x7ff`, the two `ldr → str [r4,#0x30]` instructions unchanged. `opt/media` is
**byte-identical across 5532/5624** (stock md5 `e6c64a5bc21e`), so the patch is
portable across the Gen-2 builds. Patched md5 `ffb2c6bc6023`. Enabling all 11 valid
bits is safe — files whose format lacks a decoder simply never get tagged by the
scanner (no crash).

### Delivered package (software-only — lowest risk)
`Firmware/VW/RCD330-NA-region1-builds/std_plus_pss-6.5inch_media-allformats.tar` —
a `middleware_update:1` + `[file]:[opt]` tar that overlays **only the patched
`opt/media`** (plus `opt/stdplus.ini` with `AP_VER=5.9.9.7` to differ, `config.txt`,
`script/`). No kernel/VIP/bootloader flash — just a userspace file swap, trivially
recoverable by reflashing a stock package. Stock `opt/media` kept alongside as
`opt_media_STOCK_e6c64a5bc21e_recovery.bin`. **This enables FLAC, WAV, M4A, MP4**
(and APE/WavPack/etc.); AAC already worked.

> **Superseded 2026-12-08:** ALAC-in-M4A and WMA (under `platform=opensource`) are both
> fixed in the emulator and shipped in the AP_VER 5.9.9.16 build, awaiting a car test.
> ALAC needed no `alacdec` role or `media_player` patch — it is handled in the preload
> shim (`re-notes/alac-m4a-fix.md`). WMA is a config reroute (`re-notes/wma-opensource-fix.md`).
> The text below is kept as history.

### ALAC — still a follow-up (not in the package above)
`libgstffmpeg.so` exposes `ffdec_alac` (`audio/x-alac`, "ALAC (Apple Lossless)").
But `media_player` routes `.m4a` → `aacdec`, so ALAC-in-M4A needs: (1) add
`<config><name>alacdec</name><value>ffdec_alac</value></config>` to
`etc/race_mp_config.xml`; (2) an `media_player` pipeline patch to detect the ALAC
codec inside an M4A container (from `aiurdemux`'s reported codec) and route to
`ffdec_alac` instead of `aacdec` — a code patch not yet pinned. Moderate effort; the
mask patch alone does **not** enable ALAC.

# RCD330 "Noname" media playback debugging log

> **Superseded status note (2026-12-08):** M4A/AAC playback is now **confirmed
> working on real hardware** (this doc's "PENDING"/"under test" entries below
> predate that confirmation — see `project_media_decode_rootcause.md` memory
> and `re-notes/enumeration-gate.md` for current state). A separate, later-discovered
> bug — a drive with only M4A files shows "no playable files" until another
> format is added alongside it — is tracked in `re-notes/enumeration-gate.md`, not
> here. This file is kept as-is below for its historical build-by-build
> changelog value.

Chronological record of the effort to make **AAC-in-M4A, ALAC, and OGG play** on the
5532 Noname unit, including every build, what it tested, and the result. Written
2026-11-28 as a continuity/handoff doc. Base firmware: `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar`
(see [[reference-rcd330-firmware-sources]]).

## Goal

MP3 plays on the unit; **m4a (AAC), ALAC, and ogg do not** ("Error: File"). Fonts (Korean/
CJK), NA band plan, and the media-format mask were already solved earlier this session; the
hard remaining problem is m4a/ogg **playback**.

## The media stack (how playback works)

HMI (`opt/hmi`) → VMF/IPCL → `media_player` (`usr/bin/media_player`) builds a **GStreamer
0.10** pipeline per track. GStreamer is only the framework; the actual demux/decode are
**plugins** from three origins: **Freescale** (`mfw_*`, `aiurdemux`, `beepdec` — HW path),
**gst-ffmpeg** (`ffdec_*` decoders + some `ffdemux_*`), and **native GStreamer**
(`id3demux`, `mpegaudioparse`, `flacparse`, `wavparse`, and — crucially missing — `qtdemux`
/`oggdemux`). `media_player` picks each role via `/etc/race_mp_config.xml`. The tag scanner
(`librace_iface.so`/`devicemanager`) is a *separate* hand-rolled parser, not in the
playback path. Full stack notes: `re-notes/findings.md`, `re-notes/media-formats-table.md`.

## Confirmed root cause

**There is no working MP4/M4A (or OGG) demuxer on the unit.** Decode is fine (`ffdec_aac`,
`ffdec_alac` are present and registered); it is the **container demuxer** that is missing:
- `aiurdemux` (Freescale) *can* demux mp4/ogg, but its `lib_mp4_parser`/`lib_ogg_parser`
  are **hard-float (VFP) builds**, ABI-mismatched with the soft-float `aiurdemux` → corrupt.
  Proven by: WMA (whose `lib_asf_parser` is **soft-float**) played, while m4a+ogg (hard-float
  parsers) failed, all through the same aiurdemux.
- `ffdemux_mov` — **gst-ffmpeg deliberately does NOT wrap the mov/ogg demuxers** (it defers
  to native qtdemux/oggdemux). Confirmed: not registered in the on-unit registry scan.
- `qtdemux`/`oggdemux` (native GStreamer) — **not installed** in this stripped firmware.

So m4a dies at the type-discovery/demux stage, before any decoder is chosen. **Fix = supply
the missing native demuxer plugin(s).**

## The fix approach

Drop in prebuilt **`libgstisomp4.so` (qtdemux)** and **`libgstogg.so` (oggdemux)** from
**Debian wheezy ARMEL** packages — an exact ABI match (soft-float EABI, glibc ≤2.7, gst
0.10.31/0.10.36). Saved in `extracted/debian-gst-plugins/` with source URLs in `SOURCE.txt`.
Then `race_mp_config.xml`: `platform=opensource`, `quicktime_demuxer=qtdemux`,
`vorbis_demuxer=oggdemux`, `aacdec/aacplusdec=ffdec_aac`, `oggdec=ffdec_vorbis`.

### Hard-won delivery constraints (all verified on hardware)

- **`/usr` is NOT writable by std_plus_pss packages** (neither partial nor full reflash — it is
  a separate immutable base image). Only **`/opt` and `/etc`** are written. So the plugin
  must live in **`/opt/gstplugins`**, installed via `before_app_update.sh` script-copy (the
  proven font-patch mechanism), and found via **`GST_PLUGIN_PATH=/opt/gstplugins`** set in
  `/opt/launch.sh`.
- The on-unit GStreamer uses a **forked `gst-plugin-scanner`** that is **unreliable** (adding
  a plugin dir produced an incomplete registry; even MP3 dropped until a USB replug). Set
  **`GST_REGISTRY_FORK=no`** in `launch.sh` to scan in-process — this both stabilizes the
  registry and makes plugin loading visible in the debug log.
- No serial on the unit. Diagnostics via **GStreamer debug to USB**: in `launch.sh`,
  `GST_DEBUG=...` + `GST_DEBUG_FILE=/tmp/media_gst.log` + a background loop copying that file
  to any mounted FAT medium (reads `/proc/mounts`). `GST_DEBUG_FILE` truncates per
  `media_player` start, so **capture one format at a time**.

## Build-by-build changelog

All in `builds/` (gitignored). AP_VER is the sysupdate version gate (each distinct so they
can be flashed in sequence). Base = stock 5532.

| AP_VER | Build | Changed / tested | Result |
|---|---|---|---|
| 5.9.9.11 | `NAtuner+media+font_min` | NA band + 0x7ff media mask + CJK font (partial) | band ✅, media enumerates ✅, Korean renders ✅ |
| .12 | `media+font_min` | media mask + font only | ✅ |
| .13 | `NAtuner+font_min` | band + font | ✅ |
| .14 | `font_min` | font only | ✅ |
| .15 | `NAtuner+media+font_full` | everything above, full reflash | ✅ |
| .16 | `ffmpeg_min` | **1st m4a attempt:** `platform=opensource` + `quicktime_demuxer=ffdemux_mov_...` + `vorbis_demuxer=ffdemux_ogg` + `aacdec=ffdec_aac` | ❌ m4a still fails; WMA broke (expected); mp3/flac OK. (`ffdemux_mov` does not exist — unknown at the time) |
| .17 | `NAtuner+media+ffmpeg+font_full` | full version of .16 | same as .16 |
| .18 | `gstdebug-to-usb_min` | **diagnostic:** GST_DEBUG→USB | revealed m4a dies at `filesrc ! typefind` (discovery), before any demuxer |
| .19 | `gstdebug2-to-usb_min` | sharper debug (scheduling/typefind) | revealed only the MP3 pipeline ever builds; **no mp4 demuxer registered**; `ffdemux_mov` absent |
| .20 | `qtdemux-m4a_min` | **add `libgstisomp4.so` (qtdemux)** via `[file]:[usr]` + `quicktime_demuxer=qtdemux` | ❌ qtdemux never registered → **discovered `/usr` is not written by the package** |
| .22 | `everything+qtdemux+debug_full` | bake plugin into `/usr/lib/gstreamer-0.10/` via full reflash | ❌ still not registered → **`/usr` not written even by full reflash** |
| .23 | `everything+qtdemux+debug_min` | **plugin → `/opt/gstplugins`** (script-copy) + `GST_PLUGIN_PATH` | plugin loaded, but registry **flaky** (fork scanner) — mp3 broke until USB replug |
| .24 | `everything+qtdemux+debug2_min` | **+ `GST_REGISTRY_FORK=no`** (in-process scan) | ✅ **qtdemux + oggdemux now register reliably** — but the captured log was a FLAC play, not m4a |
| .25 | `everything+qtdemux+debug3_min` | debug tuned to capture the **m4a pipeline** (element makes, typefind, states, qtdemux:5, aacdec:5) | **PENDING** — awaiting a clean m4a-only capture |

## Per-format status (on the .24/.25 config)

| Format | Status | Path |
|---|---|---|
| MP3 | ✅ plays | `id3demux ! mpegaudioparse ! ffdec_mp3` |
| FLAC | ✅ plays | `flacparse ! allgoflacdec` |
| WAV | ✅ (expected) | `wavparse` |
| WMA | ❌ dropped | opensource breaks the `aiurdemux` asf path (acceptable — nice-to-have) |
| **M4A (AAC)** | ❓ under test | should be `qtdemux ! ffdec_aac` now that qtdemux loads |
| **OGG** | ❓ under test | `oggdemux ! ffdec_vorbis` |
| ALAC | ⏳ follow-up | qtdemux demuxes it (recognizes `x-alac`), but m4a's single decoder slot = `ffdec_aac`; needs decode-by-codec (e.g. a `decodebin` in the decoder slot) |

> **Superseded 2026-12-08:** the WMA and ALAC rows above are history. WMA: `re-notes/wma-opensource-fix.md`. ALAC: `re-notes/alac-m4a-fix.md`. Both fixed in the emulator (AP_VER 5.9.9.16), awaiting a car test.
| WavPack / APE | n/a | WavPack has no decoder; APE configured but untested |

## Current state (2026-11-28)

- **qtdemux/oggdemux load and register** on the unit (confirmed in the .24 log). This was the
  core blocker and it is solved.
- The **m4a's own pipeline behavior with qtdemux present is not yet captured** — every debug
  log so far caught mp3 or flac instead (the USB copier snapshots whatever's playing).
- **Next step:** flash .25, play **only** `track06.m4a`, wait ~10 s, pull the USB log.
  That log (debug3 categories) will show whether `media_player` builds `qtdemux ! ffdec_aac`,
  reaches PLAYING, or where it fails. Two live hypotheses: (a) with qtdemux now present the
  m4a discovery+pipeline just work; (b) the m4a still dies at the GstDiscoverer/typefind
  probe for a reason independent of qtdemux (seen in the .18/.19 logs as "typefind sink
  Failed to activate pad") — if so, investigate how `media_player`'s GstDiscoverer builds
  that probe (`FUN_00018a94` and the audio-pipeline builder `FUN_00020154` in media_player).

## Reusable techniques (keep these)

- **Debian wheezy ARMEL = drop-in gst-0.10 plugins** for this firmware (soft-float, glibc
  2.13, gst 0.10.31/36). See `extracted/debian-gst-plugins/SOURCE.txt` and
  [[project_media_decode_rootcause]].
- **User-mode QEMU harness** to run firmware `.so` functions against real inputs:
  [[reference-rcd330-usermode-harness]]. Also a `gst_parse_launch` runner under qemu-arm
  (`scratchpad/gstharness/gst_run.c`) — but it does NOT faithfully replicate `media_player`'s
  pipeline wiring (even known-good mp3 fails in a hand-written gst-launch string), so it is
  unreliable for codec-path validation.
- **GST debug → USB** capture pattern (above) — the only diagnostic without serial.
- **`GST_REGISTRY_FORK=no`** is required whenever adding plugins (the fork scanner is broken).
- **`/opt` + `GST_PLUGIN_PATH`** is the only way to add plugins (/usr is immutable).

## Patcher

`tools/rcd330_patcher.py`: `--tuner` (NA band), `--media` (0x7ff mask), `--font <tar>` (CJK),
`--ffmpeg-media` (opensource + qtdemux/oggdemux/ffdec roles), `--full`. The gst-plugin
baking + `/opt/gstplugins` + `GST_REGISTRY_FORK=no` + debug launch.sh are currently done by
ad-hoc build scripts (not yet folded into the patcher). TODO: add a `--gst-plugins`/
`--debug-log` option and have `--ffmpeg-media` ship the two plugins to `/opt/gstplugins`
with the launch.sh changes, so one `--tuner --media --font --ffmpeg-media` call produces the
working package.

## Key file locations

- Plugins: `extracted/debian-gst-plugins/{libgstisomp4,libgstogg}.so` (+ `SOURCE.txt` URLs).
- Builds: `builds/` (gitignored).
- Stock 5532 (local cache this session): regenerate from the NAS tar (see firmware-sources memory).
- Plugin sources for cross-compile (if ever needed): `scratchpad/qtbuild/` (transient) — or
  re-fetch gst-plugins-good/base 0.10.x from `gstreamer.freedesktop.org/src/`.

## Debug log copies broke SD card reading (2026-12-08)

**Observed in the car (5.9.9.20/21 flashed):** the owner's original SD card (mostly MP3,
some FLAC) opened as a source but showed "Error: Device". USB playback of every format
worked. After deleting the `gst_logs` folder from the card on a computer, the card
worked again.

**Cause, as far as it is known:** the debug builds' log-copy loop in `opt/launch.sh`
wrote `gst_logs/*.log` plus a `.NAME.sz` marker per log to every writable FAT volume,
including the SD card, every 5 s. Which property of that folder makes the unit's scan
fail (file count, size, the dot-files, or FAT damage from power loss mid-write) is
**not determined**. The same build (5.9.9.21) scans and plays an intact SD image in
the emulator (`capture.sh ... sd_all7.img`), so it is not a firmware regression.

**Fix:** the loop now only copies to volumes whose block device is `/dev/sd*` (USB
mass storage) and skips `/dev/mmcblk*` (SD slot). Not yet verified on the unit that
USB sticks appear as `/dev/sd*` there; if a future debug build produces no logs on
USB, check this first. Builds up to and including 5.9.9.20 still write to the SD card.

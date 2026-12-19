# ALAC-in-M4A (Apple Lossless) — root cause and fix

**Status: FIX VALIDATED IN THE EMULATOR (2026-12-08) — awaiting real-hardware
confirmation.** First build with the fix: AP_VER `5.9.9.16`; current builds are `5.9.9.18` (debug) and
`5.9.9.19` (end-user, `--no-debug-logs`), which add notice files and the logging
switch but no playback change. 5.9.9.16 (also carries the
untested-on-hardware WMA fix, `re-notes/wma-opensource-fix.md`). Supersedes the
"ALAC still does not decode" notes in `re-notes/m4a-aac-ogg-decode-fix.md`,
`re-notes/rds-and-media.md` and `re-notes/media-formats-table.md`, which described
only half of the problem.

## Symptom

An `.m4a` holding ALAC is listed (it is just an `.m4a` to the scanner, and its
tags parse) but selecting it gives an error; AAC `.m4a` plays.

## Root cause: two independent blockers (both confirmed in the emulator)

### 1. The pre-scan fails, so no playback pipeline is ever built

Before playback `media_player` runs a `GstDiscoverer` on the file
(`gst_discoverer_discover_uri`, imported from libgstpbutils). Its `decodebin2`
autoplugs by rank, and Freescale `aiurdemux` outranks `qtdemux` for MP4. On an
ALAC file `aiurdemux` fails:

```
aiurdemux_pull_task:<aiurdemux0> error: streaming stopped, reason error, state 1
discoverer handle_message: Setting result to ERROR
```

`media_player` then stops: the log has **no** `creating element "pipeline"
named "media-player"` at all, and the HMI gets `MSG_MEDIA_APP_ERROR_TYPE_RET 2 1`.

For AAC the same pre-scan succeeds through `aiurdemux` (it reports
`codec=AAC`), which is why AAC was never affected. This blocker was not known
before; earlier notes assumed ALAC got as far as the decoder.

### 2. The `.m4a` pipeline has one hardcoded decoder slot

The playback pipeline for `.m4a` is `filesrc → qtdemux("demuxer") →
audio-queue → "audio-decoder" → audio-convert …`, and `"audio-decoder"` is
always created from the `aacdec` role (`ffdec_aac`). The choice is made from
the file extension before the demuxer runs. `ffdec_alac` is registered in the
bundled `libgstffmpeg.so` but never requested.

## Fix: in the preload shim (`tools/media_fixes_shim.c`, piece 5)

Both decisions happen before any demuxer has told the player what the codec
is, so the shim reads it from the file directly. No change to the
`media_player` binary or to `race_mp_config.xml`.

- **`gst_discoverer_discover_uri` interposer** (only inside `media_player`):
  converts the `file://` URI to a path and walks the MP4 box tree
  (`moov → trak → mdia → minf → stbl → stsd`); if the first sample entry of any
  track is `alac`, it sets a flag and calls
  `gst_plugin_feature_set_rank(gst_element_factory_find("aiurdemux"), 0)`.
  With `aiurdemux` out of autoplugging the discoverer builds
  `qtdemux → ffdec_alac` and succeeds.
- **`gst_element_factory_make` interposer**: while the flag is set, a request
  for `ffdec_aac` (or `mfw_aacdecoder`) named `audio-decoder` returns
  `ffdec_alac` instead.

`media_player` is a fresh process per track, so the flag and the rank change
cannot leak into the next track. For every non-ALAC file both interposers are
pure pass-through; AAC still takes exactly the path it took before.

A logged line marks the case:
`[media_fixes] ALAC stream detected: aiurdemux rank -> 0, audio-decoder -> ffdec_alac`.

## Validation (emulator, `tools/emu/capture.sh --gst-logs`, fakesink config)

| Run | Result |
|---|---|
| ALAC-only card, previous shim | discoverer ERROR via `aiurdemux`, no pipeline, error (2,1) |
| ALAC-only card, new shim | discoverer `qtdemux → ffdec_alac`; playback `qtdemux → audio-queue → ffdec_alac → audio-convert`; decode buffers produced, UI shows the track with tags, no error |
| 7-format card (mp3, aac m4a, alac m4a, ogg, wma, flac, wav), new shim + 5.9.9.15 config | every track builds its usual elements and plays; ALAC detection fires exactly once (for the ALAC file, not the AAC one); no `ERROR_TYPE_RET`, no `element link error` |

## Known limits / not verified

- **Real hardware untested.** ALAC decode costs more CPU than AAC and the
  real sink is clock-paced; the emulator's `fakesink` proves the chain, not
  real-time performance. 16-bit/44.1 kHz was the only format tested; hi-res
  (24-bit / 96 kHz) ALAC is untested and may fail at `audioconvert`/resample
  or in the sink.
- The box walk does not handle a `moov` larger than 4 GiB or 64-bit box sizes
  above 4 GiB (it gives up and the file is treated as non-ALAC — the old
  behaviour).
- The emulator harness note: QEMU's SD model requires a power-of-two image
  size; `capture.sh` now aborts with QEMU's message if QEMU exits at startup.
  One run died from an emulated-kernel oops in `disp_work_func` (display
  driver) unrelated to media; rerunning was enough.

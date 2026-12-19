# WMA under `platform=opensource` — root cause and fix

**Status: FIX WORKS IN THE EMULATOR BUT NOT IN THE CAR (2026-12-08). WMA still
does not play on real hardware with the 5.9.9.20/21 builds; cause on hardware not
investigated (no logs pulled). The owner accepted this: WMA is traded for FLAC, WAV,
M4A and ALAC, so this is parked, not open work. Everything below describes the
emulator finding.** First build with the fix: AP_VER
`5.9.9.15`. Related: `re-notes/m4a-aac-ogg-decode-fix.md` (why the platform flag was
flipped in the first place), `re-notes/enumeration-gate.md` (emulator harness).

## Symptom

Since `--ffmpeg-media` switched `etc/race_mp_config.xml` to
`platform=opensource`, WMA no longer plays (stock firmware plays it). The track
is listed, the UI starts it, and a few seconds later reports an error.

## Errors in the earlier theory (superseded)

Earlier notes blamed `aiurdemux_push_pad_buffer` returning
`GST_FLOW_WRONG_STATE` (`Pad audio push error type -2`). Those lines are real
but harmless: before building the playback pipeline, `media_player` runs a
`GstDiscoverer` (`uridecodebin` → `decodebin2` → `aiurdemux` → `ffdec_wmav2` →
`fakesink`) to probe the file. The `-2` errors are that discovery pipeline being
shut down while its demuxer is still pushing. It is torn down cleanly
(`discoverer_cleanup: out`) and the same lines appear on the stock platform
setting.

## Root cause (confirmed)

`.wma` is handled as an ASF *container* by
`gstreamer_create_filesrc_video_pipeline` (`media_player` `fcn.00018fa4`), with
an audio-only pad-added handler (`gstreamer_on_pad_added_audio_only`). The
demuxer is created from the **`universal_demuxer`** role — *not* `asf_demuxer`
(changing only `asf_demuxer` has no effect on `.wma`; verified).

In that function:

```
0x19144  ldr r1, ="freescale"
0x19148  add r0, r7, 0x28          ; config->platform
0x19150  bl  strcmp
0x19158  strne r5, [var_44h]       ; filter = NULL when platform != freescale
0x1915c  beq 0x1b740               ; freescale: gst_element_factory_make(<filter role>, "filter")
```

So only on `platform=freescale` is a capsfilter named `filter` created and
linked `source → filter → demuxer` (seen in the emulator log: `linked source:src
and filter:sink`, `linked filter:src and demuxer:sink`). On `opensource` the
pipeline is `source → demuxer` directly. The caps the filter carries were not
read out; presumably `video/x-ms-asf` (string at `0x3fb90`, referenced from
`fcn.00018a94`) — hypothesis, not needed for the fix.

Freescale `aiurdemux` chooses its parser library from the caps arriving on its
sink pad (`/usr/share/aiur_registry.arm11.cf`: `video/x-ms-asf` →
`lib_asf_parser_arm11_elinux.so.3.1`). Fed by a bare `filesrc` it gets no caps,
never reaches `aiurdemux_loop_state_header`, adds no pads, and the pipeline
never leaves PAUSED: the log shows `<media-player> waiting for element to commit
state … timed out` once a second until the player gives up and the HMI gets
`MSG_MEDIA_APP_ERROR_TYPE_RET 2 1`.

Emulator evidence (`tools/emu/capture.sh --fakesink --gst-logs`, WMA-only card):

| Config | Pipeline | Result |
|---|---|---|
| opensource (5.9.9.14) | `source → aiurdemux` (no filter), `beepdec` ×3 | demuxer silent, state-change timeouts, error (2,1) |
| freescale + fakesink | `source → filter → aiurdemux`, header parsed, pad added | `element link error` at `race_media_player.c:2944` — see caveat below |
| opensource, `asf_demuxer=asfdemux` only | still `aiurdemux` | same hang — role is not used for `.wma` |
| **opensource, fix below** | `source → asfdemux → audio-queue → ffdec_wmav2 → audio-convert …` | decodes the whole track (buffers to 0:59.58), no error, UI shows it playing |

### Emulator caveat: `beepdec` has no pads there

On the stock platform setting the emulator fails one step later: `beepdec`
logs `gst_element_class_add_pad_template: assertion GST_IS_PAD_TEMPLATE failed`
and ends up with no pads, so linking `audio-queue → wmaN-decoder` fails.
`libmfw_gst_beep.so` reads `/usr/share/beep_registry.arm12.cf`, which is in
neither the stock update tar nor the emulator rootfs. **Hypothesis, not
verified:** the real unit has that file from its factory image (stock WMA plays
there), so this is an emulator-only gap. It means the emulator cannot reproduce
stock WMA playback, and it is one more reason not to depend on `beepdec`.

## Fix (in `--ffmpeg-media`, `FFMPEG_MEDIA_EDITS` in `tools/rcd330_patcher.py`)

Route WMA entirely through open-source elements that already ship in the stock
firmware, the same approach as M4A:

| Role | Stock | Patched |
|---|---|---|
| `universal_demuxer` | `aiurdemux` | `asfdemux` (`usr/lib/gstreamer-0.10/libgstasf.so`) |
| `asf_demuxer` | `aiurdemux` | `asfdemux` (unused by `.wma`; kept consistent) |
| `wma1dec` | `beepdec` | `ffdec_wmav1` |
| `wma2dec` | `beepdec` | `ffdec_wmav2` |
| `wma3dec` | `beepdec` | `ffdec_wmapro` |

`asfdemux` detects ASF itself, so the missing capsfilter no longer matters. No
binary patch and no new files. All three `ffdec_wma*` factories exist in the
bundled `libgstffmpeg.so` (the player instantiates all three up front).

**Regression check (emulator, all-formats card, same config):** MP3
(`id3demux`/`mpegaudioparse`/`ffdec_mp3`), M4A (`qtdemux`/`ffdec_aac`), OGG
(`oggdemux`/`mfw_vorbisdecoder`), FLAC (`flacparse`/`allgoflacdec`) and WAV
(`wavparse`) still pick the same elements as before; none of them uses
`universal_demuxer`. No `ERROR_TYPE_RET` in the run.

## Car result: WMA plays when the file carries no embedded picture (reported 2026-12-16)

Reported by the owner on 2026-12-16: WMA does play on the unit, as long as the file has no
embedded album art. This corrects the earlier record "WMA does not play on hardware"
(`re-notes/media-formats-table.md`, car result of 2026-12-08), which was obtained with a file
that had an embedded picture. The test file that plays is `sample_audioonly.wma`
(WMA v2, 44.1 kHz stereo, tags present, no picture stream).

This matches the limit already recorded below ("A WMA file that carries a real video
stream is skipped"): the first test file had its cover encoded by ffmpeg as an
`msmpeg4v3` video stream, `asfdemux` exposes that pad first, and the audio-only handler
fails to link it. The car result therefore confirms on hardware both halves of what the
emulator showed: the WMA fix works, and a file whose artwork is a video stream is
skipped. Not tested on the unit: a WMA file with artwork stored as metadata (the usual
case for files made by Windows Media Player), which is expected to play. Album art is not
shown for WMA in any case, since `libalbumart.so` does not parse ASF.

## Known limits

- **Not yet tested on real hardware**, where the audio sink is clock-paced
  (the emulator uses `fakesink`), and where `ffdec_wmav2` CPU load is unknown
  (expected to be trivial).
- **`universal_demuxer` is also the role for other "video container" types**
  in this function (AVI/FLV/MPEG paths in the same builder). Those were never
  playable audio formats on this unit and are not tested.
- **A WMA file that carries a real video stream is skipped.** The ffmpeg-made
  test file `test-media/sample.wma` has its cover art encoded as an
  `msmpeg4v3` video stream; `asfdemux` exposes that pad first and the
  audio-only pad-added handler posts `element link error`
  (`race_media_player.c:2728`), and the player moves to the next track. Normal
  WMA music files keep artwork in metadata, not as a stream. Test with
  `test-media/sample_audioonly.wma` (`ffmpeg -vn`).
- WMA Lossless / WMA Voice have no decoder role and are not covered.

# M4A/AAC + OGG decode fix — full RE writeup

**Status: CONFIRMED WORKING on real hardware (2026-12-02).** This doc
consolidates the RE chain behind the actual decode-path fix — previously
scattered across `re-notes/findings.md` (narrative), `re-notes/media-decode-debugging.md`
(changelog that stops before the final root cause was found), and the
`tools/media_fixes_shim.c` source comments (the deepest technical detail).
Written so there is one place with the full mechanism, not three partial ones.

**Not the same bug as:** `re-notes/enumeration-gate.md` (a separate, later-found,
per-drive "no playable files" bug that surfaced only *after* this fix made
M4A decode work) or `re-notes/rds-and-media.md`'s `0x7ff` audio-format capability
mask (a separate, already-solved, static config gate). This doc is
specifically about why M4A/AAC and OGG files failed to **decode** at all
before this fix, independent of either of those.

## Symptom

M4A (AAC), ALAC, and OGG all showed **"Error: File"** on the unit; MP3/FLAC/
WAV/WMA already worked. Confirmed via an emulator screencast (2026-11-28,
with the `--media` 0x7ff mask already applied) that this was a **decode-stage**
failure, not a scanner/enumeration failure: every format enumerated correctly
and showed real tags (including the real M4A file's full artist/album tags),
then each track flipped to "Error: File" only *after* the playback attempt was
made — the gate is downstream of the scanner, inside `media_player`'s actual
GStreamer pipeline construction.

## Root cause #1 — no working demuxer existed for MP4/OGG containers

Three independent dead ends, each confirmed before moving to the next:

1. **Freescale `aiurdemux`** *can* demux MP4/OGG, but this firmware's
   `lib_mp4_parser`/`lib_ogg_parser` backing libraries are **hard-float (VFP)
   builds**, ABI-mismatched with the soft-float `aiurdemux` binary itself →
   corrupt output. Proven by contrast: WMA's `lib_asf_parser` *is* soft-float
   and plays fine through the same `aiurdemux`, while the hard-float MP4/OGG
   parsers fail — same demuxer binary, different parser ABI.
2. **gst-ffmpeg deliberately does not wrap the mov/ogg demuxers** — it defers
   to native GStreamer's `qtdemux`/`oggdemux` by design. Confirmed empirically:
   `ffdemux_mov` is not registered in the on-unit GStreamer plugin registry at
   all.
3. **Native `qtdemux`/`oggdemux` were simply not installed** in this stripped
   firmware's rootfs.

So there was no path to a working MP4/OGG demuxer without supplying one.

## The plugin-delivery fix

Dropped in prebuilt **Debian wheezy ARMEL** packages — an exact ABI match for
this firmware (soft-float EABI, glibc ≤2.7, GStreamer 0.10.31/0.10.36):
- `libgstisomp4.so` (qtdemux, from gst-plugins-good)
- `libgstogg.so` (oggdemux) — specifically **gst-plugins-base0.10 0.10.30-1
  armel**, chosen because the 0.10.36 build originally tried needs
  `g_type_class_adjust_private_offset`, a GLib 2.38+ symbol this firmware's
  GLib 2.36 does not export; 0.10.30-1 predates that dependency and loads
  clean.
- `libogg.so.0` (dependency of the above)

Saved in `extracted/debian-gst-plugins/` (`SOURCE.txt` has the exact Debian
package URLs).

**Delivery constraints, all hard-won on real hardware:**
- **`/usr` is not writable by std_plus_pss packages at all — not even under a
  full reflash.** Confirmed the hard way (AP_VER `.20`/`.22`: shipped the
  plugin to `/usr/lib/gstreamer-0.10/` via both a partial `[file]:[usr]`
  overlay and a full reflash; neither got the plugin registered). Only
  `/opt` and `/etc` are ever written. Fix: plugins live in **`/opt/gstplugins`**
  (script-copied in via `before_app_update.sh`, the same mechanism already
  proven for the CJK font patch).
- `opt/launch.sh` needs **`export GST_PLUGIN_PATH=/opt/gstplugins`** so
  GStreamer's plugin scanner even looks there.
- The on-unit GStreamer's **forked `gst-plugin-scanner` is unreliable** —
  adding a plugin directory produced an incomplete registry, and even MP3
  dropped out until a USB replug. Fix: **`export GST_REGISTRY_FORK=no`** in
  `launch.sh`, forcing an in-process scan instead. This both stabilized the
  registry and made plugin-load errors visible in the debug log for the first
  time.

(`tools/rcd330_patcher.py`'s `patch_race_config`/`FFMPEG_MEDIA_EDITS` and the
launch.sh edit around `LAUNCH_SH_ANCHOR` implement all of the above.)

## Root cause #2 — the actual, final blocker: missing typefind registration

Getting the plugins to load and register their **elements** was not enough —
M4A/OGG files still failed with `"TypeFind Failed"` / `"Could not determine
type of stream"`. **Confirmed via full decompilation of `libgstisomp4.so`**:
its `plugin_init` chain is exactly:
```
plugin_init -> gst_element_register("qtdemux")
            -> gst_element_register("rtpxqtdepay")
            -> gst_qt_mux_register()   // registers MUX elements only
            -> gst_element_register("qtmoovrecover")
            -> return
```
**`gst_type_find_register()` is never called anywhere in that chain.** So the
`qtdemux` *element* is perfectly fine once GStreamer decides to use it — but
GStreamer's typefind stage, which runs *before* any element is chosen, can
never recognize an M4A/MP4 file's content in the first place. The file never
gets that far.

The same pattern was confirmed in this firmware's actual `oggdemux` build
(same Debian gst-plugins-base0.10 0.10.30-1 armel package mentioned above):
the element factory registers fine, its typefind does not.

### The fix: register real content-sniffing typefind functions

Implemented in `tools/media_fixes_shim.c` (`mp4_type_find`/`ogg_type_find`,
registered via `gst_type_find_register()` from a constructor), delivered by
`patchelf --add-needed`ing the shim onto `media_player` (**no code bytes in
any shipped binary are touched** — this only adds a `DT_NEEDED` entry):

- **MP4/M4A**: peeks the first top-level box at offset 4 (`gst_type_find_peek`);
  if it is an `'ftyp'` atom — the standard, near-universal signature for a
  modern ISO-BMFF/MP4/M4A file, true for every real encoder's output — suggests
  `audio/x-m4a` at maximum probability (100).
- **OGG**: peeks the literal 4-byte ASCII magic `"OggS"` at offset 0 — Ogg's
  container signature is unambiguous, no heuristics needed — suggests
  `application/ogg` at probability 100.

Both are genuine content sniffing, **not an extension-based hack** — the
`extensions[]` arrays passed to `gst_type_find_register()` are only
GStreamer's own tie-break hint for ambiguous cases, not what actually
detects the format.

## Routing the demux output to a working decoder

`etc/race_mp_config.xml` role edits (`tools/rcd330_patcher.py`'s
`FFMPEG_MEDIA_EDITS`):

| Config key | Stock value | Patched value |
|---|---|---|
| `platform` | `freescale` | `opensource` |
| `quicktime_demuxer` | `aiurdemux` | `qtdemux` |
| `vorbis_demuxer` | `aiurdemux` | `oggdemux` |
| `aacdec` | `mfw_aacdecoder` | `ffdec_aac` |
| `aacplusdec` | `mfw_aacdecoder` | `ffdec_aac` |

`mfw_aacdecoder` (the original Freescale AAC decoder) does not work in this
config, so AAC decode is rerouted to gst-ffmpeg's `ffdec_aac` as well, not just
the demuxer.

**Deliberately NOT rerouted: `oggdec`.** gst-ffmpeg in this firmware build does
not actually register `ffdec_vorbis` (confirmed empirically —
`gst_element_factory_find` returns `NULL`; this `libavcodec` build was not
compiled with Vorbis decode support). The original Freescale
`mfw_vorbisdecoder` and its backing `lib_oggvorbis_dec_arm11_elinux.so.2` are
present and work fine on their own — **only the OGG container demuxer was ever
missing**, not the Vorbis decoder itself. So `oggdec` stays at its stock
value; only `vorbis_demuxer` changes.

## Real-hardware confirmation (2026-12-02)

Flashed `builds/std_plus_pss-6.5inch_5532_ALL-PATCHES_full.tar` (AP_VER
`5.9.9.11`). `gst_0004.log` (one of this build's per-invocation numbered debug
captures) is definitive: `track06.m4a` — the exact file that
previously showed "Error: File" — gets claimed by `qtdemux` (fourcc `mp4a`)
and decoded by `ffdec_aac` (`gst_ffmpegdec_audio_frame`), streaming real audio
sample buffers in real time: reached sample 449 of 7625 (~10.4s into the
track) at ~11s of wall-clock log time — i.e. actually playing audio, not just
discovering the format. `gst_0005.log` shows a second M4A file
(`33 목소리 (Voice).m4a`) doing the same. The other invocations in the same
batch (WMA/FLAC attempts) failed for their own unrelated, already-known
reasons, confirming the M4A fix does not regress anything.

## Emulator decode check with a fake audio sink (2026-12-08)

The emulator has no ALSA device (`hw:0,2` fails to open), so every format dies
at sink-open there. `race_mp_config.xml`'s `alsasink`/`audiosink` roles are
plain element names, so an emulator-only overlay setting both to `fakesink`
lets the whole demux+decode chain run (`tools/emu/capture.sh` with `INITRD=`
pointing at stock rootfs + a concatenated overlay cpio; mirror
`/tmp/gst_logs/*.log` to the console in `launch.sh` to get the per-pipeline
GStreamer logs on serial). One card with all six formats, AP_VER 5.9.9.13
build + the enumeration fix:

| File | Pipeline | Result |
|---|---|---|
| MP3 | `id3demux` / `mpegaudioparse` / `ffdec_mp3` | decodes |
| AAC `.m4a` | `qtdemux` / `ffdec_aac` | decodes |
| **OGG Vorbis** | `oggdemux` / `mfw_vorbisdecoder` | **decodes**: ~1700 frames, every `OggVorbisDecode` return `0`, 44.1 kHz PCM pushed, demuxer position past 0:27 when the capture ended |
| FLAC | `flacparse` / `allgoflacdec` | decodes |
| WMA | `aiurdemux` / `beepdec` | pipeline built but never prerolls — see `re-notes/wma-opensource-fix.md` |
| WAV | none built | **typefind fails**: "Could not determine type of stream" — fixed the same day, see next section |

So the shipped OGG chain is functional for a standard Ogg Vorbis file. OGG
failing on the real unit is therefore either a file issue (e.g. Opus audio in
an `.ogg` container, which `mfw_vorbisdecoder` cannot decode), a build that
predates the typefind fix, or something specific to the real audio sink —
needs a real-hardware `gst_NNNN.log` to tell.

## WAV regression under `platform=opensource` and its fix (2026-12-08)

**Cause.** The firmware's own `usr/lib/gstreamer-0.10/libgsttypefindfunctions.so`
is a stripped 14 KB vendor build. Its registered typefinders (seen in the
GST_TYPEFIND log, and matching its string table) are only `video/x-ms-asf`,
`application/x-id3v2`, `application/x-id3v1`, `application/x-apetag`,
`audio/mpeg`, `application/x-ape` and `audio/x-flac`. There is no
`audio/x-wav`. With `platform=opensource`, `media_player` typefinds every file
before building a pipeline, so `.wav` stopped at `<typefinder> ... Could not
determine type of stream` and `wavparse` (`wav_demuxer` role, plugin present)
was never created. So the missing-typefinder problem is not specific to the
Debian drop-in plugins: any format routed through native GStreamer needs its
detector supplied.

**Fix.** A third typefinder in `tools/media_fixes_shim.c`, `wav_type_find`
(registered as `wav-riff-fix`): `RIFF` at offset 0 and `WAVE` at offset 8 ->
`audio/x-wav`, probability 100.

**Validated in the emulator** (WAV-only card, fakesink overlay, rebuilt shim):
typefind passes, `media_player` builds `wavparse` (+ an `ffdec_adpcm_ima_wav`
decoder element it creates for the WAV case), no error message, and the UI
shows `track1.wav` playing at 0:45 of 0:59. A WAV-only card also enumerates
(wav is format bit `0x04`, which the `opt/media` translator already maps).

**Confirmed on real hardware (2026-12-08):** a WAV-only card is detected and
plays in the car with the AP_VER 5.9.9.14 build.

**No regressions on the same build (real hardware, 2026-12-08):** FLAC and MP3
still play. So on AP_VER 5.9.9.14 the car-confirmed set is MP3, FLAC, WAV and
AAC-in-M4A; OGG is untested on this build, WMA is still broken, ALAC is not routed.

## Known remaining gaps

- **ALAC-in-M4A — fixed in the emulator 2026-12-08, see `re-notes/alac-m4a-fix.md`**
  (awaiting car test, AP_VER 5.9.9.16). The description that follows is the
  earlier, incomplete understanding (it misses the discoverer blocker):
  *Superseded:* **ALAC-in-M4A still does not decode correctly.** `qtdemux` demuxes it fine
  (recognizes the `x-alac` codec), but `media_player`'s `.m4a` case has a
  single decoder slot hardcoded to `aacdec` — so an ALAC file inside an M4A
  container gets routed to the AAC decoder regardless. gst-ffmpeg's
  `ffdec_alac` is present and registered, just never reached for this
  container type. Needs: (1) a `race_mp_config.xml` entry routing an `alacdec`
  role to `ffdec_alac`; (2) a `media_player` pipeline patch to detect the
  actual codec inside an M4A container (from `aiurdemux`'s — or now
  `qtdemux`'s — reported codec) and pick the decoder by codec instead of by
  container extension. Not yet pinned at the instruction level. See
  `re-notes/rds-and-media.md`'s ALAC section for the same gap from the
  capability-mask side.
- **WMA regressed as a side effect of `platform=opensource`** — *root-caused and
  fixed in the emulator 2026-12-08, see `re-notes/wma-opensource-fix.md`.* The
  `GST_FLOW_WRONG_STATE` symptom noted here earlier was a red herring (discovery
  pipeline teardown); the real cause is that the `video/x-ms-asf` capsfilter in
  front of `aiurdemux` is only created on `platform=freescale`. Fixed by routing
  WMA through `asfdemux` + `ffdec_wma*` (AP_VER 5.9.9.15, awaiting car test).
- **The per-drive "no playable files" enumeration bug** (`re-notes/enumeration-gate.md`)
  is downstream of this fix entirely — it was only discoverable once M4A
  decode started working, since before that there was no way to tell "decode
  fails" apart from "never gets scanned at all."

## Key files

- `tools/media_fixes_shim.c` — the typefind-registration fix (`mp4_type_find`/
  `ogg_type_find`), plus unrelated diagnostic-logging pieces bundled into the
  same shared object (see that file's own header comment for the full list).
- `tools/rcd330_patcher.py` — `--ffmpeg-media` flag; `FFMPEG_MEDIA_EDITS`,
  `patch_race_config`, `LAUNCH_SH_ANCHOR`/the `GST_PLUGIN_PATH`/
  `GST_REGISTRY_FORK` launch.sh edit, and the `/opt/gstplugins` file staging.
- `extracted/debian-gst-plugins/SOURCE.txt` — exact Debian package URLs for
  `libgstisomp4.so`/`libgstogg.so`/`libogg.so.0`.
- `re-notes/media-decode-debugging.md` — the chronological build-by-build log that
  led up to this fix (useful for the "what did not work and why" history; this
  doc is the settled answer).

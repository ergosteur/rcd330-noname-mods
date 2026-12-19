# Media formats: capability mask, decode-path fix, and format-by-format RE record

Consolidates the reverse engineering behind every audio format this firmware plays or
was made to play: the capability-mask patch that first exposed FLAC/WAV/M4A to the
browser, the missing-demuxer root cause that then had to be fixed before any of them
would actually decode, and the per-format follow-ups (ALAC, WAV, WMA). This single doc
replaces four that covered pieces of the same investigation (`media-formats-table.md`,
`media-decode-debugging.md`, `m4a-aac-ogg-decode-fix.md`, `alac-m4a-fix.md`); their
content is folded in below rather than kept as separate partial files. WMA's own fix
stays a separate doc ([`wma-opensource-fix.md`](wma-opensource-fix.md)) since it has its
own distinct root cause (a config/platform regression, not a missing demuxer).

**Current, user-facing format-support status is in
[`../docs/media-formats.md`](../docs/media-formats.md).** Everything below is the RE
record: root causes, fixes, and the test history that established that status, kept with
its original dates so later findings can be seen superseding earlier ones rather than
silently replacing them.

## The media stack (how playback works)

HMI (`opt/hmi`) → VMF/IPCL → `media_player` (`usr/bin/media_player`) builds a
**GStreamer 0.10** pipeline per track. GStreamer is only the framework; the actual
demux/decode come from plugins of three origins: **Freescale** (`mfw_*`, `aiurdemux`,
`beepdec` — the hardware path), **gst-ffmpeg** (`ffdec_*` decoders plus some
`ffdemux_*`), and **native GStreamer** (`id3demux`, `mpegaudioparse`, `flacparse`,
`wavparse`, and — the gap this doc is about — `qtdemux`/`oggdemux`, missing from the
stock rootfs). `media_player` picks each role via `/etc/race_mp_config.xml`. The tag
scanner (`librace_iface.so`/`devicemanager`) is a *separate*, hand-rolled parser, not in
the playback path — a file can show correct tags and still fail to decode.

## The capability mask: what the stock software enumerates at all

Before any decode question, the file **scanner** always recognized every extension
below (the whitelist in `librace_iface.so` is a separate, unrelated fact from what
follows); what gates which scanned files are shown and playable at all is an
**audio-format mask** in `opt/media`. Stock mask `0x483` exposes 4 formats; the `--media`
patch sets it to `0x7ff`, the full valid set.

| Format | Extension(s) | Decoder / demux (all present in stock rootfs) | Stock (`0x483`) | After mask patch (`0x7ff`) |
|---|---|---|:---:|:---:|
| MP3 | `.mp3` | `mpegaudioparse` + `ffdec_mp3` / mfw | ✅ | ✅ |
| AAC (ADTS/raw) | `.aac` | `mfw_aacdecoder` | ✅ | ✅ |
| OGG / Vorbis | `.ogg` `.oga` | `mfw_vorbisdecoder` | ✅ | ✅ |
| WMA | `.wma` | `beepdec` / ffmpeg | ✅ | ✅ |
| FLAC | `.flac` | `allgoflacdec` + `flacparse` | ❌ | ✅ newly enabled |
| WAV / PCM | `.wav` | `wavparse` | ❌ | ✅ newly enabled |
| AAC in MP4 / M4A | `.m4a` `.m4b` `.mp4` | `aiurdemux` + `mfw_aacdecoder` | ❌ | ✅ newly enabled (decode needed its own fix — see below) |
| APE (Monkey's Audio) | `.ape` | `allgoapedec` (`apedec` role present) | ❌ | configured; **untested — no sample file** |
| WavPack | `.wv` | **none** — no role in `race_mp_config.xml` | ❌ | **not supported** — no decoder exists |
| ALAC (Apple Lossless) | `.m4a` (ALAC codec) | `ffdec_alac` present, but no routing — see "ALAC" below | ❌ | lists (it is an `.m4a`); needed its own decode fix |

Playlists (`.m3u`) were and remain enabled (separate "playlist" mask, `7`).

Mask bits, for reference (`opt/media`'s `FUN_00024b14`, `0x24b14`):
`m4a 0x10`, `m4b 0x20`, `ogg 0x40`, `flac 0x80`, `ac3 0x100`, `ape 0x400`.

Enabled via `std_plus_pss-6.5inch_5532_media-allformats.tar` originally (a software-only
`middleware_update` patching `opt/media` by 4 bytes); folded into the patcher as
`--media`.

## The enumeration gate (a separate, later bug — not this doc)

A drive containing **only** M4A files showed "no playable files" even once decode
worked, until another recognized format was added alongside it. That is a distinct bug
from everything below it; see [`enumeration-gate.md`](enumeration-gate.md).

## Root cause: M4A/AAC and OGG failed to decode at all

**Symptom.** M4A (AAC), ALAC, and OGG all showed "Error: File"; MP3/FLAC/WAV/WMA already
worked. Confirmed via an emulator screencast (2026-11-28, with the `0x7ff` mask already
applied) that this was a **decode-stage** failure, not a scanner/enumeration failure:
every format enumerated correctly and showed real tags, then each track flipped to
"Error: File" only *after* the playback attempt was made.

### Dead end 1: no working demuxer existed for MP4/OGG containers

Three independent dead ends, each confirmed before moving to the next:

1. **Freescale `aiurdemux`** *can* demux MP4/OGG, but this firmware's
   `lib_mp4_parser`/`lib_ogg_parser` backing libraries are **hard-float (VFP) builds**,
   ABI-mismatched with the soft-float `aiurdemux` binary itself → corrupt output. Proven
   by contrast: WMA's `lib_asf_parser` *is* soft-float and plays fine through the same
   `aiurdemux`, while the hard-float MP4/OGG parsers fail — same demuxer binary,
   different parser ABI.
2. **gst-ffmpeg deliberately does not wrap the mov/ogg demuxers** — it defers to native
   GStreamer's `qtdemux`/`oggdemux` by design. Confirmed empirically: `ffdemux_mov` is
   not registered in the on-unit GStreamer plugin registry at all.
3. **Native `qtdemux`/`oggdemux` were not installed** in this stripped
   firmware's rootfs.

So there was no path to a working MP4/OGG demuxer without supplying one.

### The plugin-delivery fix

Dropped in prebuilt **Debian wheezy ARMEL** packages — an exact ABI match for this
firmware (soft-float EABI, glibc ≤2.7, GStreamer 0.10.31/0.10.36):

- `libgstisomp4.so` (qtdemux, from gst-plugins-good)
- `libgstogg.so` (oggdemux) — specifically **gst-plugins-base0.10 0.10.30-1 armel**,
  chosen because the 0.10.36 build originally tried needs
  `g_type_class_adjust_private_offset`, a GLib 2.38+ symbol this firmware's GLib 2.36
  does not export; 0.10.30-1 predates that dependency and loads clean.
- `libogg.so.0` (dependency of the above)

Saved in `extracted/debian-gst-plugins/` (`SOURCE.txt` has the exact Debian package
URLs).

**Delivery constraints, all hard-won on real hardware:**

- **`/usr` is not writable by std_plus_pss packages at all — not even under a full
  reflash.** Confirmed the hard way (two build attempts shipped the plugin to
  `/usr/lib/gstreamer-0.10/` via a partial overlay and then a full reflash; neither got
  the plugin registered). Only `/opt` and `/etc` are ever written. Fix: plugins live in
  `/opt/gstplugins` (script-copied in via `before_app_update.sh`, the same mechanism
  already proven for the CJK font patch).
- `opt/launch.sh` needs `export GST_PLUGIN_PATH=/opt/gstplugins` so GStreamer's plugin
  scanner even looks there.
- The on-unit GStreamer's **forked `gst-plugin-scanner` is unreliable** — adding a
  plugin directory produced an incomplete registry, and even MP3 dropped out until a
  USB replug. Fix: `export GST_REGISTRY_FORK=no` in `launch.sh`, forcing an in-process
  scan instead. This both stabilized the registry and made plugin-load errors visible in
  the debug log for the first time.

(`tools/rcd330_patcher.py`'s `patch_race_config`/`FFMPEG_MEDIA_EDITS` and the
`LAUNCH_SH_ANCHOR` launch.sh edit implement all of the above.)

### Dead end 2, the actual final blocker: missing typefind registration

Getting the plugins to load and register their **elements** was not enough — M4A/OGG
files still failed with "TypeFind Failed" / "Could not determine type of stream."
Confirmed via full decompilation of `libgstisomp4.so`: its `plugin_init` chain is
exactly:

```
plugin_init -> gst_element_register("qtdemux")
            -> gst_element_register("rtpxqtdepay")
            -> gst_qt_mux_register()   // registers MUX elements only
            -> gst_element_register("qtmoovrecover")
            -> return
```

`gst_type_find_register()` is never called anywhere in that chain. So the `qtdemux`
*element* is perfectly fine once GStreamer decides to use it — but GStreamer's typefind
stage, which runs *before* any element is chosen, can never recognize an M4A/MP4 file's
content in the first place. The file never gets that far. The same pattern was confirmed
in this firmware's actual `oggdemux` build: the element factory registers fine, its
typefind does not.

**The fix: register real content-sniffing typefind functions.** Implemented in
`tools/media_fixes_shim.c` (`mp4_type_find`/`ogg_type_find`, registered via
`gst_type_find_register()` from a constructor), delivered by `patchelf --add-needed`ing
the shim onto `media_player` (no code bytes in any shipped binary are touched — this
only adds a `DT_NEEDED` entry):

- **MP4/M4A**: peeks the first top-level box at offset 4 (`gst_type_find_peek`); if it
  is an `'ftyp'` atom — the standard, near-universal signature for a modern
  ISO-BMFF/MP4/M4A file — suggests `audio/x-m4a` at maximum probability (100).
- **OGG**: peeks the literal 4-byte ASCII magic `"OggS"` at offset 0 — unambiguous, no
  heuristics needed — suggests `application/ogg` at probability 100.

Both are genuine content sniffing, not an extension-based hack — the `extensions[]`
arrays passed to `gst_type_find_register()` are only GStreamer's own tie-break hint for
ambiguous cases, not what actually detects the format.

### Routing the demux output to a working decoder

`etc/race_mp_config.xml` role edits (`tools/rcd330_patcher.py`'s `FFMPEG_MEDIA_EDITS`):

| Config key | Stock value | Patched value |
|---|---|---|
| `platform` | `freescale` | `opensource` |
| `quicktime_demuxer` | `aiurdemux` | `qtdemux` |
| `vorbis_demuxer` | `aiurdemux` | `oggdemux` |
| `aacdec` | `mfw_aacdecoder` | `ffdec_aac` |
| `aacplusdec` | `mfw_aacdecoder` | `ffdec_aac` |

`mfw_aacdecoder` (the original Freescale AAC decoder) does not work in this config, so
AAC decode is rerouted to gst-ffmpeg's `ffdec_aac` as well, not only the demuxer.

**Deliberately NOT rerouted: `oggdec`.** gst-ffmpeg in this firmware build does not
actually register `ffdec_vorbis` (confirmed empirically — `gst_element_factory_find`
returns `NULL`; this `libavcodec` build was not compiled with Vorbis decode support).
The original Freescale `mfw_vorbisdecoder` and its backing
`lib_oggvorbis_dec_arm11_elinux.so.2` are present and work fine on their own — only the
OGG container demuxer was ever missing, not the Vorbis decoder itself. So `oggdec`
stays at its stock value; only `vorbis_demuxer` changes.

### Real-hardware confirmation (2026-12-02)

Flashed `builds/std_plus_pss-6.5inch_5532_ALL-PATCHES_full.tar` (AP_VER `5.9.9.11`).
`gst_0004.log` is definitive: `track06.m4a` — the exact file that previously
showed "Error: File" — gets claimed by `qtdemux` (fourcc `mp4a`) and decoded by
`ffdec_aac` (`gst_ffmpegdec_audio_frame`), streaming real audio sample buffers in real
time: reached sample 449 of 7625 (~10.4s into the track) at ~11s of wall-clock log
time — i.e. actually playing audio, not merely discovering the format. `gst_0005.log`
shows a second M4A file doing the same.

### Emulator decode check with a fake audio sink (2026-12-08)

The emulator has no ALSA device, so every format dies at sink-open there; an
emulator-only overlay setting the sink role to `fakesink` lets the whole demux+decode
chain run and be observed. One card with all six formats, AP_VER 5.9.9.13 build:

| File | Pipeline | Result |
|---|---|---|
| MP3 | `id3demux` / `mpegaudioparse` / `ffdec_mp3` | decodes |
| AAC `.m4a` | `qtdemux` / `ffdec_aac` | decodes |
| **OGG Vorbis** | `oggdemux` / `mfw_vorbisdecoder` | **decodes**: ~1700 frames, every `OggVorbisDecode` return `0`, 44.1 kHz PCM pushed, demuxer position past 0:27 when the capture ended |
| FLAC | `flacparse` / `allgoflacdec` | decodes |
| WMA | `aiurdemux` / `beepdec` | pipeline built but never prerolls — see [`wma-opensource-fix.md`](wma-opensource-fix.md) |
| WAV | none built | typefind fails: "Could not determine type of stream" — fixed the same day, see next section |

So the shipped OGG chain is functional for a standard Ogg Vorbis file in the emulator.
**OGG has never been confirmed on real hardware** (see
[`../docs/media-formats.md`](../docs/media-formats.md)); a failure there, if ever
reported, could be a file issue (e.g. Opus audio in an `.ogg` container, which
`mfw_vorbisdecoder` cannot decode) rather than a regression of this fix.

## WAV regression under `platform=opensource`, and its fix (2026-12-08)

**Cause.** The firmware's own `usr/lib/gstreamer-0.10/libgsttypefindfunctions.so` is a
stripped 14 KB vendor build. Its registered typefinders are only `video/x-ms-asf`,
`application/x-id3v2`, `application/x-id3v1`, `application/x-apetag`, `audio/mpeg`,
`application/x-ape` and `audio/x-flac` — no `audio/x-wav`. With `platform=opensource`,
`media_player` typefinds every file before building a pipeline, so `.wav` stopped at
"Could not determine type of stream" and `wavparse` was never created. So the
missing-typefinder problem is not specific to the Debian drop-in plugins: any format
routed through native GStreamer needs its detector supplied.

**Fix.** A third typefinder in `tools/media_fixes_shim.c`, `wav_type_find` (registered
as `wav-riff-fix`): `RIFF` at offset 0 and `WAVE` at offset 8 → `audio/x-wav`,
probability 100.

**Confirmed on real hardware (2026-12-08):** a WAV-only card is detected and plays in
the car. No regressions on the same build: FLAC and MP3 still play.

## ALAC-in-M4A (Apple Lossless): two independent blockers

**Symptom.** An `.m4a` holding ALAC is listed (it is only an `.m4a` to the scanner, and
its tags parse) but selecting it gives an error; AAC `.m4a` plays.

### Blocker 1: the pre-scan fails, so no playback pipeline is ever built

Before playback `media_player` runs a `GstDiscoverer` on the file
(`gst_discoverer_discover_uri`). Its `decodebin2` autoplugs by rank, and Freescale
`aiurdemux` outranks `qtdemux` for MP4. On an ALAC file `aiurdemux` fails
(`aiurdemux_pull_task:<aiurdemux0> error: streaming stopped`), `media_player` then
stops before any pipeline is built, and the HMI gets
`MSG_MEDIA_APP_ERROR_TYPE_RET 2 1`. For AAC the same pre-scan succeeds through
`aiurdemux`, which is why AAC was never affected.

### Blocker 2: the `.m4a` pipeline has one hardcoded decoder slot

The playback pipeline for `.m4a` is `filesrc → qtdemux("demuxer") → audio-queue →
"audio-decoder" → audio-convert …`, and `"audio-decoder"` is always created from the
`aacdec` role (`ffdec_aac`). The choice is made from the file extension before the
demuxer runs. `ffdec_alac` is registered in the bundled `libgstffmpeg.so` but never
requested.

### Fix: in the preload shim (`tools/media_fixes_shim.c`, piece 5)

Both decisions happen before any demuxer has told the player what the codec is, so the
shim reads it from the file directly:

- **`gst_discoverer_discover_uri` interposer** (only inside `media_player`): converts
  the `file://` URI to a path and walks the MP4 box tree (`moov → trak → mdia → minf →
  stbl → stsd`); if the first sample entry of any track is `alac`, it sets a flag and
  calls `gst_plugin_feature_set_rank(gst_element_factory_find("aiurdemux"), 0)`. With
  `aiurdemux` out of autoplugging the discoverer builds `qtdemux → ffdec_alac` and
  succeeds.
- **`gst_element_factory_make` interposer**: while the flag is set, a request for
  `ffdec_aac` (or `mfw_aacdecoder`) named `audio-decoder` returns `ffdec_alac` instead.

`media_player` is a fresh process per track, so the flag and the rank change cannot
leak into the next track. For every non-ALAC file both interposers are pure pass-through.
A logged line marks the case: `[media_fixes] ALAC stream detected: aiurdemux rank -> 0,
audio-decoder -> ffdec_alac`.

**Validated in the emulator** (ALAC-only card: discoverer `qtdemux → ffdec_alac`,
playback builds and decodes, no error; a 7-format card: every track plays, ALAC
detection fires exactly once for the ALAC file only). **Confirmed in the car** alongside
MP3/FLAC/M4A — see [`../docs/media-formats.md`](../docs/media-formats.md).

**Known limits.** 16-bit/44.1 kHz was the only format tested; hi-res (24-bit/96 kHz)
ALAC is untested. The box walk does not handle a `moov` larger than 4 GiB or 64-bit box
sizes above 4 GiB (falls back to treating the file as non-ALAC — the old behaviour).

## Debug log copies broke SD card reading (2026-12-08)

**Observed in the car:** a card mostly holding MP3/FLAC opened as a source but showed
"Error: Device", after a debug build had been flashed. USB playback of every format
still worked. Deleting the `gst_logs` folder from the card on a computer fixed it.

**Cause, as far as it is known:** debug builds' log-copy loop in `opt/launch.sh` wrote
`gst_logs/*.log` plus a per-file size marker to every writable FAT volume, including the
SD card, every 5 seconds. Which property of that folder makes the unit's scan fail
(file count, size, the dot-files, or FAT damage from power loss mid-write) is not
determined. The same build scans and plays an intact SD image in the emulator, so this
is not a firmware regression triggered by anything else in this patch set.

**Fix:** the loop now only copies to volumes whose block device is `/dev/sd*` (USB mass
storage) and skips `/dev/mmcblk*` (SD slot). This is why the environment dump and debug
logs are USB-only — see [`../docs/homebrew-launcher.md`](../docs/homebrew-launcher.md)
and [`../docs/running-homebrew-apps.md`](../docs/running-homebrew-apps.md) for where that
convention is reused.

## Video and image: not supported, scoped and parked

**Not supported as file playback, stock or patched — by design.** The content-type mask
(`9` = audio + playlist only) disables the video and image categories, and the HMI has
no video/photo player (the video codecs that ship serve the reverse camera / AUX input,
not a file browser). Enabling those masks would only list files the UI cannot present.

### Scoping: what adding video/image would involve (parked)

Fundamentally different from the audio enable. Audio was *unlocking already-wired-up
functionality* (decoder+pipeline+browser+controls all existed; stock only masked
formats off). Video/image have **no player/viewer UI and no decode→display path at
all** — never built for this product. So it is "build a missing feature in a
source-less 9.8 MB Qt4/IGDT binary," not a patch.

Layers needed (✅ feasible / 🔴 hard wall):

1. **Scan/list files** — ✅ trivial: flip the content mask (`9`→enable video/image
   bits) + set the video (`0x34`→`0x1ff`) / image (`0x38`→`0x3f`) masks in `opt/media`.
   Constant patch, like the audio mask.
2. **Decode pipeline** — 🟡 the engine can: `vpudec` (i.MX6 HW H.264/MPEG2), ffmpeg,
   `aiurdemux` ship and are mapped in `race_mp_config.xml`; image needs a JPEG/PNG
   decoder (may partly ship).
3. **Decode → display surface** — 🔴 video needs a V4L2 overlay / GL texture composited
   with the GLES/IGDT UI (HW can — the reverse camera uses a V4L2 overlay — but that path
   is camera-special-cased, not a file player); image rendering into IGDT does not
   exist.
4. **Player/viewer UI page** — 🔴 a video player / image viewer page does not exist;
   adding a new page to the closed Qt4/IGDT binary is the wall.

Layers 1–2 are feasible; 3–4 are the expensive, likely-impractical part. Flipping the
mask alone only makes files appear in the browser with nothing behind them (select →
no-op/error/instability). "Video on screen" already exists via CarPlay/Android
Auto/MirrorLink projection and the reverse camera — only *local-file* playback is
missing, and that is the part with no UI.

**Parked.** Not worth a binary-patch attempt (blocker is a missing UI, not a codec). A
realistic path would be a custom/replacement media UI — large, outside this project's
scope. The homebrew launcher's own video test player and image viewer
([`../docs/homebrew-launcher.md`](../docs/homebrew-launcher.md)) are built entirely
outside the stock software instead, sidestepping this wall.

## Build-by-build changelog that led to the fix (2026-11-28)

Kept for the "what did not work and why" history. All builds gitignored under
`builds/`; base = stock 5532.

| AP_VER | Build | Changed / tested | Result |
|---|---|---|---|
| 5.9.9.11 | `NAtuner+media+font_min` | NA band + `0x7ff` media mask + CJK font (partial) | band ✅, media enumerates ✅, Korean renders ✅ |
| .12 | `media+font_min` | media mask + font only | ✅ |
| .13 | `NAtuner+font_min` | band + font | ✅ |
| .14 | `font_min` | font only | ✅ |
| .15 | `NAtuner+media+font_full` | everything above, full reflash | ✅ |
| .16 | `ffmpeg_min` | 1st m4a attempt: `platform=opensource` + `quicktime_demuxer=ffdemux_mov_...` + `vorbis_demuxer=ffdemux_ogg` + `aacdec=ffdec_aac` | ❌ m4a still fails; WMA broke (expected); mp3/flac OK (`ffdemux_mov` does not exist — unknown at the time) |
| .17 | `NAtuner+media+ffmpeg+font_full` | full version of .16 | same as .16 |
| .18 | `gstdebug-to-usb_min` | diagnostic: GST_DEBUG→USB | revealed m4a dies at `filesrc ! typefind` (discovery), before any demuxer |
| .19 | `gstdebug2-to-usb_min` | sharper debug | revealed only the MP3 pipeline ever builds; no mp4 demuxer registered; `ffdemux_mov` absent |
| .20 | `qtdemux-m4a_min` | add `libgstisomp4.so` (qtdemux) via `[file]:[usr]` | ❌ qtdemux never registered → discovered `/usr` is not written by the package |
| .22 | `everything+qtdemux+debug_full` | bake plugin into `/usr/lib/gstreamer-0.10/` via full reflash | ❌ still not registered → `/usr` not written even by full reflash |
| .23 | `everything+qtdemux+debug_min` | plugin → `/opt/gstplugins` + `GST_PLUGIN_PATH` | plugin loaded, but registry flaky (fork scanner) — mp3 broke until USB replug |
| .24 | `everything+qtdemux+debug2_min` | + `GST_REGISTRY_FORK=no` (in-process scan) | ✅ qtdemux + oggdemux now register reliably |

## Related

[`enumeration-gate.md`](enumeration-gate.md) (the per-drive "no playable files" bug, a
separate mechanism downstream of this fix), [`wma-opensource-fix.md`](wma-opensource-fix.md)
(WMA's own fix), [`rds-and-media.md`](rds-and-media.md), [`findings.md`](findings.md)
(broader stack notes), [`album-art.md`](album-art.md).

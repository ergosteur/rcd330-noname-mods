# Supported media formats

What this unit plays from SD/USB, with the `--media --ffmpeg-media` patcher option
(part of the baseline build; see [`reproducing.md`](reproducing.md)). Reverse-engineering
notes and the per-format fix history are in [`../re-notes/`](../re-notes/) (linked per
row below).

## Audio

| Format | Extension(s) | Status |
|---|---|---|
| MP3 | `.mp3` | Plays. Stock. |
| AAC (raw ADTS) | `.aac` | Plays. Stock. |
| AAC-in-MP4/M4A | `.m4a`, `.m4b`, `.mp4` | Plays. Confirmed in the car. See [`../re-notes/media-formats.md`](../re-notes/media-formats.md), [`../re-notes/enumeration-gate.md`](../re-notes/enumeration-gate.md). |
| ALAC (Apple Lossless, in `.m4a`) | `.m4a` | Plays. Confirmed in the car. See [`../re-notes/media-formats.md`](../re-notes/media-formats.md) ("ALAC-in-M4A"). |
| FLAC | `.flac` | Plays. Confirmed in the car. |
| WAV / PCM | `.wav` | Plays. Confirmed in the car. See [`../re-notes/media-formats.md`](../re-notes/media-formats.md) ("WAV regression"). |
| OGG Vorbis | `.ogg`, `.oga` | Plays in the emulator; **not yet confirmed on a unit**. See [`../re-notes/media-formats.md`](../re-notes/media-formats.md). |
| WMA | `.wma` | Plays, confirmed in the car — **except** a file whose cover art is encoded as a video stream (some rippers do this), which is skipped. Metadata-embedded art (the common Windows Media Player style) is untested but expected to work. See [`../re-notes/wma-opensource-fix.md`](../re-notes/wma-opensource-fix.md). |
| APE (Monkey's Audio) | `.ape` | Configured in principle (decoder and demuxer roles exist); **untested** — no sample file tried. |
| WavPack | `.wv` | **Not supported.** No decoder or demuxer role exists in this firmware. |

Playlists (`.m3u`) are supported.

## Video and image

**Not supported as file playback, stock or patched — by design.** This unit has no
video player or image viewer built into its own software (video and photo display
exist only for CarPlay/Android Auto/MirrorLink projection and the reverse camera, not
for files on a drive). The homebrew launcher adds its own video test player and image
viewer outside the stock software; see [`homebrew-launcher.md`](homebrew-launcher.md).

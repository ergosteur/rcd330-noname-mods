# Album art on the media page

Status (2026-12-16): **works on the unit** (build 5.9.9.36, photos from the owner: a cover
from an SD track and a cover from a USB track, each filling the tile). The first car
test (5.9.9.32) showed the cover for the first track only; cause found and fixed in
5.9.9.35, see "First run on the unit". Patcher option
`rcd330_patcher.py --album-art` (needs `--full`, tag `Art` in the file name), independent
of `--homebrew`. Builds carrying it: 5.9.9.31 (baseline + `Art`), 5.9.9.32 to 5.9.9.35
(baseline + `Art` + `HB`; 37 is the current one, with the album art part unchanged since 35).

The study that preceded this is `docs/album-art-feasibility.md`. Two of its expectations
turned out wrong when run, see "What the emulator runs showed" below.

![media page with covers in the emulator](img/album-art.jpg)

(Run `art34`, build 5.9.9.34: embedded MP3, M4A, FLAC, a 900x500 cover, a track with no
picture, a folder `cover.jpg`.)

## What the user gets

For a track played from SD or USB, the music-note tile on the media page shows:

1. the picture embedded in the file: ID3v2.2 / 2.3 / 2.4 (`PIC` / `APIC`), FLAC `PICTURE`
   block (also behind an ID3 tag), MP4 / M4A `covr`;
2. else a file next to the track: `folder`, `cover`, `album` or `front` with `.jpg`,
   `.jpeg` or `.png` (lower case, capitalised or upper case);
3. else the stock music note.

JPEG and PNG. The picture is centre-cropped to the tile's square face and fills it edge
to edge; the reflection strip under the tile is redrawn from the picture. Limits: 8 MB
encoded, 8 megapixels decoded; larger pictures are treated as "no picture".

Not handled: Ogg / Opus (base64 `METADATA_BLOCK_PICTURE` comment), ASF / WMA
(`WM/Picture`), Bluetooth audio, iPod, CarPlay / Android Auto.

## First run on the unit (build 5.9.9.32, 2026-12-16)

Owner's report: the cover appears for the first track played; not for the track that
follows, and not after browsing to another folder and starting a file there.

So on the real unit the whole chain works once: the picture is read, the tile written,
the Vivante driver takes `glTexSubImage2D` on that texture, and the repaint nudge (or a
natural repaint) shows it.

Cause of the failure after the first track (from the system info reports of the same
drive, `docs/homebrew-launcher.md`, "First run on the unit"): **`/tmp` on the unit is a
5 MB tmpfs and was 100 % full.** The tile is 273 KB and is replaced through a temporary
file next to it, so every replacement needs another 273 KB, which was not there. This is
an inference from `df`; the library's own log was in `/tmp` too and was not retrieved.

Fix in 5.9.9.35: the files live in `/dev/shm/albumart/` (tmpfs, 216 MB on the unit),
with `/tmp/albumart/` only where `/dev/shm` does not exist (the emulator). Checked in
the emulator with a `/dev/shm` created at boot (run `art35`): files appear there, six
tracks, covers as before.

Not explained: what fills `/tmp` on the unit. The environment dump of 5.9.9.35 lists it.

**Second car test, build 5.9.9.36 (same day):** photos show a cover on the media page
for an SD track (source icon SD) and for a USB track (source icon USB, file
`sample.mp3` in a folder that also holds `.ogg`, `.flac`, `.m4a`, `.wma` versions),
edge to edge with the reflection strip. So USB playback works with the same code, and
the Vivante driver accepts the texture update. Which of the other formats in that folder
showed a cover is not yet reported. Owner: **the cover changes with the track**, so
the `/tmp` diagnosis was right.

## How hmi draws the tile (confirmed)

Stock 5532 and 5624 `opt/hmi` are the same file (sha256 `44ccad42...`), so rcd330-fw's
table layout (`src/hmi/tools/gen_igdt_tables.py`, `docs/hmi-internals.md` there) applies
unchanged. Walking screen `0x52` (media overview) with those tables:

- The tile is state node `0x03000c5e` (state slot 3166) with 14 children, each an image
  node at (504,75), 242x282 (children 8 and 13, the AUX pictures, at (381,75)):

  | child | texture file (`gresfiles/im_media_main_overview_...`) | selected for |
  |---|---|---|
  | 0, 2, 4, 6, 7 | `source_bt_ovg.bin` (the music note) | 0 Bluetooth, 4 iPod, 6 SD, 7 USB; 2 by nothing |
  | 1 | `source_cd_ovg.bin` (same picture, other file) | |
  | 3 | `source_dvd_ovg.bin` | |
  | 5 | `source_not_plug_ovg.bin` | |
  | 8 | `gresfiles/img_media_main_overview_aux_icon_ovg.bin` | 8 AUX |
  | 9 | `sourceoff_bt_ovg.bin` | Bluetooth not connected |
  | 10, 12 | `sourceoff_ipod_ovg.bin` | no device |
  | 11 | `sourceoff_sd_ovg.bin` | no device |
  | 13 | `sourceoff_aux_ovg.bin` | |

  (Selection values per source are from `VMediaMainOverview::Refresh`, hmi `0x71fec`, as
  in the feasibility study.)
- hmi's texture cache is keyed by path and size (`0x325d30`), so the five children that
  use `source_bt_ovg.bin` share **one GL texture**. In the emulator it is loaded once,
  when the media page is first shown (texture name 56), and stays.
- The file is headerless PackBits RLE, RGBA8888. Decoded: a square face of fully opaque
  pixels (grey gradient with the note, one-pixel lighter frame) from about (2,2) to
  (239,238), and below it a reflection strip with alpha 26 to 91 fading out.
- hmi draws into an 800x480 FBO that it keeps between frames, repaints only changed
  rectangles of it (`glScissor` per rectangle), and copies it to the window at
  `eglSwapBuffers` (`0x326d8c`, the only call site). On the media page while playing it
  does about 1.6 frames per second (time display).
- State changes go through `hmi_wrapper_igdt_set_state(tag, child)` at `0x616a8`: lock
  the IGDT mutex `0xa0fa40` (recursive), call `0x320f5c`, unlock. `0x320f5c` calls
  `0x322900` and, when that returns 0, sets the redraw flag at `0xa0fa40 + 0x18`.
  `0x322900(tag, child)` checks the tag kind (3), bounds (`<= 0x1b10`), returns 0 without
  doing anything if the child is already selected, else stores the child in the u16 table
  at `0xc524b8` and sets the slot's bit in a dirty bitmap (`0xa11438`).

So there is no stock way to hand hmi a different picture for that tile (no runtime-image
node on this screen, see the study), but the one texture behind it can be given other
pixels, and hmi can be told to repaint it through its own setter.

## Implementation: `libalbumart.so` (`tools/albumart/albumart.c`)

One library, added as a `DT_NEEDED` entry to `usr/bin/media_player` and `opt/hmi` by the
patcher (first in the list, before `libmedia_fixes.so` and `libhb_tap.so`). It decides by
`/proc/self/comm` what to do; in any other process the wrappers only pass on. Rules kept
from the earlier shims: no constructor, lazy `dlsym(RTLD_NEXT)`, small frames.

### In `media_player` (one process per track): find the picture

- **Track path.** `g_filename_to_uri(path, ...)` is wrapped; `media_player` calls it for
  every track. `gst_discoverer_discover_uri()` is wrapped too, but the discoverer only
  runs for some formats (in the emulator: M4A, not MP3 or FLAC), so it cannot be the
  trigger.
- **Picture.** A worker thread (256 KB stack) reads the embedded picture straight from
  the file, or the file next to it, decodes it with `stb_image.h`, draws it into a copy
  of the stock tile (read and RLE-decoded from
  `/opt/gresfiles/im_media_main_overview_source_bt_ovg.bin`), and writes
  - `tile.rgba`: the finished tile, 242x282 RGBA, 272,976 bytes;
  - `now`: `1 <pid>` (the tile is for this player) or `0 <pid>` (this
    track has no picture);

  both through a temporary file and `rename()`. `gst_tag_list_foreach()` is wrapped as
  well and would take an `image` buffer tag, but none arrives (below).
- The embedded-picture reader finds the start of the JPEG / PNG data inside the frame by
  its magic bytes instead of parsing the text encoding, MIME type and description fields.
  ID3 unsynchronisation (whole tag and per frame) and the v2.4 data length indicator are
  handled.

### In `opt/hmi`: show it

- `fopen()` and `glTexImage2D()` are wrapped: when the file just opened is the
  placeholder and the next upload is 242x282 RGBA, the bound texture name and the stock
  pixels are remembered (and the cover is uploaded instead if one is current). If hmi
  later uploads something else into that texture name (cache slot reuse) or deletes it,
  the name is forgotten.
- `eglSwapBuffers()` is wrapped: every 300 ms it checks `now`. On a change
  it reads `tile.rgba` and uploads it with `glTexSubImage2D()` (binding and unpack
  alignment saved and restored); for "no picture" it uploads the stock pixels again.
- **The cover is tied to the player process.** When the pid in `now` is gone (or a
  zombie: an exited player can stay in the process table, and `kill(pid, 0)` still
  succeeds on it) for 4 s, the stock pixels go back. That is what keeps the cover off the
  Bluetooth and iPod tiles, which use the same texture; the 4 s bridge the gap between
  two tracks.
- **Repaint nudge.** New texture pixels alone do not appear: the tile sits in the kept
  FBO and its rectangle is not repainted. After a texture change the library selects
  child 2 of the tile's state node (same picture file, no source uses it) through
  `0x616a8`, and one frame later the child that was selected before. Doing both in the
  same frame sets the dirty bit but does not repaint (run `art3`); across two frames the
  tile's rectangle (504,123 242x282 in GL coordinates) is repainted twice (run `art4`).
  This is the only version-specific part: addresses `0x616a8`, `0x322900` and `0xc524b8`.
  The call is made only if the 16 bytes at each of the two functions are the expected
  instructions and the table address is readable; otherwise the cover appears at the
  next repaint of the tile (page or source change). The nudge is skipped when the
  selected child is not 0, 4, 6 or 7.

### Files and log

`/dev/shm/albumart/` (`/tmp/albumart/` where there is no `/dev/shm`): `tile.rgba`, `now`,
`log` (first 400 lines per process). While a file `debug` exists there, more is logged: tag names in the player; frame rate,
the nudge and the scissor rectangles after it in hmi.

## What the emulator runs showed

Card: `tools/albumart/make_test_sd.sh` (generated tones and covers). Scenario:
`tools/emu/ui_albumart.sh`. Builds 5.9.9.31 to 34, `EMU_VIP=real`. Screenshots and logs
of `art4` and `art34` are kept outside git in `test-media/screenshots/`; the tracks as a
folder to copy to a card in `test-media/albumart-card/card/`. In `art1` to `art4` the
generated covers had a white rectangle drawn in and the tile's one-pixel frame was kept;
the owner asked for no border (2026-12-16), so both are gone since `art33`.

| run | result |
|---|---|
| `art1` | hmi side found the placeholder texture. Player side logged one track only: the discoverer is not used for MP3 / FLAC. |
| `art2` | track path from `g_filename_to_uri` for all six tracks. **No `image` tag in any tag list** (MP3 with APIC: `bitrate`, `audio-codec`, `has-crc`, `channel-mode`, ...; M4A with covr: `title artist album encoder container-format`, ...; FLAC: `sampling_frequency channels`). The folder picture was found, written, and uploaded into the texture, but the screen still showed the note. |
| `art3` | pictures read from the files (MP3, M4A, FLAC, byte-identical to the originals on the workstation). Nudge in one frame: set-state returned 0 twice, the tile's rectangle was not among the repainted ones, screen unchanged. |
| `art4` | nudge across two frames: tile repainted, covers on screen for all four embedded cases and the folder picture; the track with no picture shows the stock note. |
| `art32` | build with `--album-art` and `--homebrew` together: covers shown, launcher running and receiving keys through its tap, no segfault. After playback stopped the last player was still listed as `[media_player]` (a zombie); `kill(pid, 0)` would call that alive, hence the `/proc/<pid>/stat` check. |
| `art33`, `art34` | builds 5.9.9.33 and 5.9.9.34 as the patcher wrote them (`Art+HB`): same results, cover filling the tile edge to edge, stock tile back 4 s after the player is gone, launcher running, no segfault. 34 differs from 33 only in the zombie check. |

Times in the emulator: picture found and tile written 0.25 to 0.75 s after the track is
known for a 600x600 JPEG, 1.5 s for a 1000x1000 PNG; cover on screen about 1.2 s after
the track starts.

Corrections to the feasibility study:

- "The GStreamer tag lists that pass through `media_player` already carry the embedded
  picture": **not in this pipeline.** No `image` or `preview-image` tag reached
  `gst_tag_list_foreach` for any format. Hence the direct file reader.
- "The discoverer URI is the cheapest track signal": the discoverer does not run for
  every format. `g_filename_to_uri` does.
- It left open whether texture replacement alone would show. It does not; the repaint
  nudge is needed.

## Not verified / open

- Everything on the unit. In particular: the Vivante GL driver's behaviour with
  `glTexSubImage2D` on that texture (the emulator uses rcd330-fw's software GL), whether
  the texture is evicted and reloaded more often there, free memory for decoding a large
  cover inside `media_player` (about 4.5 bytes per pixel for a JPEG, so up to 36 MB at
  the 8 MP limit), and decode time on the real CPU.
- USB playback (the emulator has no USB drive). The code path is the same as for SD.
- Pause and resume: not exercised (in the emulator the source is gone after leaving and
  re-entering the media page, with or without this library).
- A track change while the media page is not shown: the texture is updated and the
  nudge's state change is made anyway; not looked at on screen.
- Tracks that share a cover re-decode it each time.
- Ogg and WMA embedded pictures; Exif orientation of cover pictures (ignored).

Related: `docs/album-art-feasibility.md`, `docs/homebrew-launcher.md` (the other
`DT_NEEDED` on hmi), `docs/alac-m4a-fix.md` (discoverer wrapper in `libmedia_fixes.so`).

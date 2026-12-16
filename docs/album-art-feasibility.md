# Album art on the media page: feasibility study

Status: **static analysis only** (2026-12-16). Nothing here was run in the emulator or
on the unit, and no firmware was changed. Sections are split into "confirmed" (seen in
the binary) and "hypothesis / not verified".

**SUPERSEDED IN PART the same day by `docs/album-art.md`**, which describes what was built
(route b) and run in the emulator. Read that first. What did not hold when run:

- Section 3 and step 1 of the suggested order ("the GStreamer tag lists that pass through
  `media_player` already carry the embedded picture"): no `image` tag arrives in this
  firmware's pipeline; the picture is read from the file directly instead.
- Section 2 ("the discoverer URI is the cheapest track signal"): the discoverer is not
  used for every format; `g_filename_to_uri` is the signal.
- Route (b), "unknowns": the note files turned out to be one texture shared by SD, USB,
  Bluetooth and iPod (answered from the scene tables), and replacing its pixels is not
  enough without making hmi repaint the tile.

The rest (RACE's unused album-art API, the dead SPT reply in `opt/media`, the runtime-image
node) stands as written and was not needed.

Question: can the media page show album art for the SD / USB track that is playing,
preferably art embedded in the file (ID3 `APIC`, FLAC `PICTURE`, MP4 `covr`), otherwise
a sidecar `folder.jpg` / `cover.jpg` / `album.jpg`?

## Verdict

**Feasible, but not by switching on a stock feature.** The stock firmware contains the
extraction half of an album-art feature (the AllGo RACE library and a debug-grade
handler in `opt/media`), and nothing on the display half: no message to hmi, no handler
in hmi, no image slot on the media page. The tile on the right of the media page is a
static bitmap.

Recommended route, in two independent halves:

1. **Data** (same for every display route): extend the existing `libmedia_fixes.so`
   inside `media_player`. It already sees every track's `file://` URI, and the
   GStreamer tag lists that pass through `media_player` already carry the embedded
   picture as an `image` buffer tag that the stock callback skips. Dump that buffer (or
   find a sidecar file next to the track) and publish "track X, art file Y" in `/tmp`.
2. **Display**: a small hook inside `opt/hmi` that replaces the pixels of the tile's GL
   texture (route b below). The stock UI then draws the art itself, so there is no
   overlay to keep in sync. The `/dev/fb0` overlay from the homebrew launcher (route c)
   is the cheaper thing to try first in the emulator, but is expected to flicker.

## Binaries analysed

All from the staged rootfs of our build
`std_plus_pss-6.5inch_5533NA-D_VW_PQ_ROW_DBG-ffmpeg+NAfreq+KRfont+RDSline_5.9.9.29`
(`~/github/rcd330-fw/build/cache/<that name>_810663820/stage`). These are the patched
files (extra `DT_NEEDED`, extra load segment at `0x6000`), so hashes differ from stock.

| file | sha256 (first 16) | type | addresses below are |
|---|---|---|---|
| `opt/hmi` | `720c44620feef9e2` | EXEC | file VAs |
| `opt/media` | `a19a059de14d380a` | EXEC | file VAs |
| `usr/bin/media_player` | `a35f64be8c5492e5` | EXEC | file VAs |
| `usr/lib/librace_iface.so` | `9cb0f3cff159fa4b` | DYN | symbol values (Ghidra shows them `+0x10000`) |

Every hmi function I compared sits at the same address as in rcd330-fw's 5624
decompilation (`0xa55a0`, `0x71fec`, `0xd9360`, `0x133734`, `0x325728`), so 5624
addresses from `~/github/rcd330-fw/docs/hmi-internals.md` appear to carry over to our
hmi. That is an observation on five functions, not a proof for the whole binary.

Tools: Ghidra 12.1.4 (through the `rea` tools and a headless decompile dump),
`strings`, `readelf`, `rizin`.

## 1. Is there a stock cover-art path?

### Confirmed: the RACE library can extract embedded art

`librace_iface.so` (AllGo RACE, linked by `opt/media`) exports a complete album-art API:

| symbol | value |
|---|---|
| `race_get_play_track_albumart_info` | `0x104d10` |
| `race_read_play_track_albumart` | `0x104ec0` |
| `race_pfw_get_play_track_albumart_info` | `0xdeab8` |
| `race_pfw_read_play_track_albumart` | `0xdefd8` |
| `race_dbm_get_albumart_info` | `0x808e4` |
| `race_dbm_read_albumart` | `0x8269c` |
| `race_get_albumart_info` / `race_read_albumart` (browse side) | `0xff9c0` / — |

- `race_pfw_get_play_track_albumart_info` validates the player state, then calls the
  per-device player class through a function pointer (`*(player + 0x2c) + 0x48`). The
  library's log strings name the per-device implementations:
  `pfw_fs_get_play_track_albumart_info`, `pfw_fs_read_play_track_albumart` (filesystem
  devices, i.e. SD / USB), `pfw_cdda_get_play_track_albumart_info`,
  `dvfw_iap_get_albumart_info` (iPod).
- `race_dbm_get_albumart_info` calls `race_tpm_get_taginfo` (`0xf019c`), the dispatcher
  for RACE's own tag parsers (`race_id3_tag_parser`, `race_m4a_tag_parser`,
  `race_mp4_tag_parser`, `race_flac_tag_parser`, `race_asf_tag_parser`, ...). So RACE
  finds the picture with its own parsers, not through GStreamer.
- `race_id3_tag_parser` (`0xeecc8`) has explicit picture-frame branches, gated on bit
  `0x80` of the caller's request mask, field index 7:

  ```c
  /* ID3v2.3 / v2.4, 4-character frame IDs */
  else if (id[0] == 'A') {
      if (id[1] == 'P' && id[2] == 'I' && id[3] == 'C' && (mask & 0x80)) { field = 7; mask &= ~0x80; }
  }
  /* ID3v2.2, 3-character frame IDs */
  else if (id[0] == 'P' && id[1] == 'I' && id[2] == 'C' && (*req & 0x80)) { field = 7; ... }
  ```
- Strings in the library for the other containers: `covr` (MP4), `WM/Picture` (ASF),
  `coverart` / `COVERARTMIME` (APE / Vorbis-style).
- Limits and formats, from the library's and `race_test`'s strings:
  `ERROR::Album art size more than 512KB.`,
  `Bmp=1,jpeg=2,png=4,gif=8,tiff=16,raw RGB565 = 32,All=63`,
  `Error :: Get_play_track_albumart_info  is supported only for audio file.`

Not traced: the body of `pfw_fs_get_play_track_albumart_info` (a local function; I did
not locate it in the PIC code), and whether the FLAC parser handles `PICTURE` blocks.

### Confirmed: `opt/media` has a handler that dumps the playing track's art to a file

`opt/media` `0x1fbc0` (called only from `0xcf4c`):

```c
iVar1 = FUN_0001fb64(&size, ..., &format, ..., &handle);   /* race_get_play_track_albumart_info */
buf  = race_osal_mem_malloc(size);
iVar1 = race_read_play_track_albumart(DAT_0007cabc, (&DAT_0007d520)[DAT_0007d53c], handle, 0, size, buf, &got);
if (iVar1 == 0) {
    /* format 2 -> "albumart.jpg", 4 -> "albumart.png", 0x20 -> "albumart.rgb565", else "albumart.bin" */
    f = fopen(name, "wb"); fwrite(buf, 1, got, f); fclose(f);
    realpath(name, resolved);
    FUN_000259a4(1, param_1, 2, resolved);                 /* reply carrying the path */
}
```

- The file name is relative, so it lands in `opt/media`'s working directory.
- `0xcf4c` is case `0x1d` of the internal command loop `0xbd68`; it acknowledges with
  `FUN_00025c3c(status, 4, 0x46)`, i.e. command group 4, id `0x46`.
- The reply built by `0x23f44` is `[len][0x04][0x46][...][path]`, checksummed and queued
  by `0x25348` as message class `0x88`. This is the internal "SPT" packet protocol
  between the RACE-facing half and the VMF-facing half of `opt/media`, not a VMF message.

### Confirmed: the reply goes nowhere

The SPT reply dispatch table in `opt/media` (id, handler pairs; the pair in
question is at file offset `0x53648`) maps id `0x46` to `0x13ad0`, which is `media_spt_analyze_album_art`. Its whole
body:

```c
void FUN_00013ad0(undefined1 *param_1, undefined4 param_2) {
    FUN_0002d0a0(2, "%s lenth = %d, data[0] = %d \n", "media_spt_analyze_album_art", param_2, *param_1);
}
```

A log line and nothing else. The neighbours `media_spt_analyze_file_name` and
`media_spt_analyze_folder_name` (`0x14a4c`) do real work and end up in VMF item `0x10`.

The other `album art` string in `opt/media`,
`DEBUG: %s album art is received` in `0x52e94`
(`iap2_playback_info_iAP2_nowplaying_album_art_callback`), is the iPod (iAP2) path and
also only logs.

Not determined: whether anything in `opt/media` ever sends SPT request 4/`0x46`. I did
not find a sender, but the search was not exhaustive. It does not change the conclusion.

### Confirmed: hmi has no album-art message and no image slot on the media page

- `VMediaProxy::RecieveVmfMsg` (hmi `0xd9360`) switches on the item byte of group
  `0x2a` sub `0x02`. Its cases are `0x0b 0x0d 0x0e 0x0f 0x10 0x11 0x12 0x15 0x16 0x17
  0x19 0x1a 0x1b 0x1f 0x20 0x21 0x22 0x23 0x24 0x29 0x2e 0x2f 0x30 0x31 0x34 0x35 0x36`.
  None carries a picture or a picture path.
- hmi has no string containing `albumart`, `album art`, `artwork`, `APIC` or `covr`.
  The only `cover` hits are licence text and `OnBtnBootCoverClicked`.
- The tile is a state node. `VMediaMainOverview::Refresh` (hmi `0x71fec`) calls
  `hmi_wrapper_igdt_set_state` (`0x616a8`) on node `0x3000c5e` with a fixed value per
  source: AUX 8, USB 7, iPod 4, SD 6, BT 0 (9 when not connected), and 10 / 11 / 12 for
  the "no device" cases. Each state selects one prebuilt bitmap.
- The bitmaps are `opt/gresfiles/im_media_main_overview_source*_ovg.bin`, 242x282
  RGBA8888, PackBits RLE. Decoded: `source_bt` and `source_cd` are both the music-note
  tile seen on screenshots (two different files, same picture); `sourceoff_sd`,
  `sourceoff_ipod` (drawn as USB), `sourceoff_bt`, `sourceoff_aux`, `source_dvd`,
  `source_not_plug` are the greyed source icons.

So the placeholder suggests a cover slot in the design, but in this firmware it is a
static picture. (rcd330-fw's `hmi-internals.md` says `LoadPNGFromBuffer` is used for
"album art"; that is not what the code does, see below.)

### Confirmed: hmi can display runtime-decoded images, on other screens

hmi links `libximage.so.1` (CxImage; source file `display/igdt/extend/igdt_imageprocess.cpp`):

| hmi address | what it does |
|---|---|
| `0xa55a0` (`LoadPNGFromBuffer`) | `CxImage(buf, len, 4 /*PNG*/)` → `Flip` → `Encode2RGBA` → copy into caller's RGBA buffer; returns `{ptr, w, h}` |
| `0xa570c` | maps a file extension to a CxImage type (`.bmp`, `.jpg`, `.png`, ... string table at `0x428ca0`) |
| `0xa592c` | `CxImage::Load(path, type)` → RGBA buffer, with a size cap |
| `0xa5a98` | `QString` wrapper around `0xa592c` |

- The only caller of `0xa55a0` is `0xe7154`, the MirrorLink app list: `mlc_get_app_icon`
  → PNG → RGBA buffer stored per app (`+0x138` pointer, `+0x13c` / `+0x140` size).
- The file loader belongs to `VETMHmiLookFeelPage::findPictureFromSD` (strings
  `findPictureFromSD`, `Load picture from SD`): an engineering-menu page that shows a
  picture from the SD card.
- Those buffers reach the screen through the IGDT "kind 8" runtime-image node. Its
  provider callback is hmi `0x133734(image_id, desc)`: it fills `desc[0]` = pixel format
  (`0x41` RGBA8888), `desc+0xc` / `+0xe` = width / height, `desc+0x14` = pixel pointer,
  and returns 1 when the texture must be re-uploaded. It knows these ids only: two
  tables of 60 MirrorLink icon ids, `0x7a`, `1` (→ `0x22a5e0`, next to the look-and-feel
  page code) and `0` (→ `0x1fa478`). There is no media-page id.

So the mechanism for a runtime image exists, but a kind-8 node has to be present in the
screen's static scene tables, and the media overview screen (`0x52`) uses a kind-3
state node instead. Adding a node means editing compiled scene tables: not a small patch.

Not done: I did not parse the scene tables to prove that screen `0x52` contains no
kind-8 node. The statement rests on the provider callback having no media case.

## 2. Where the current track's path lives

### Confirmed

- **In `media_player`, as a URI.** Our shim already interposes
  `gst_discoverer_discover_uri(disc, uri, err)` (`tools/media_fixes_shim.c`,
  `uri_is_alac`), and `media_player` is started fresh per track and runs the discoverer
  before playback (`docs/alac-m4a-fix.md`). The `file://` URI is the full path. This is
  the cheapest "track changed, path = X" signal and needs no new hook.
- **On VMF, as names.** `opt/media` → hmi, group `0x2a` sub `0x02`, item `0x10`: device
  at byte 1, big-endian file-name and folder-name lengths at 2–5, file name from byte 8,
  folder name after it (layout from rcd330-fw `ipc-and-vgw.md` §6; the hmi handler logs
  `[HMI Media Proxy] foldname len = %d, filename len ...`). Item `0x0f` carries title /
  album / artist / genre, item `0x23` the SD mount path, item `0x05` the track number.

### Hypothesis / not verified

- Whether the folder name in item `0x10` is a full path or only the last component. If
  it is only the leaf, item `0x10` plus the mount path is not enough to open the file.
- Whether a third process can subscribe to group `0x2a` through `libvmf_client.so`
  without disturbing hmi. Not examined. With the URI available in `media_player` there
  is no need to.

## 3. Does the GStreamer pipeline already extract embedded pictures?

### Confirmed

- The tag libraries decode pictures into buffer tags:
  `usr/lib/libgsttag-0.10.so.0.25.0` contains `APIC`, `METADATA_BLOCK_PICTURE`,
  `gst_tag_image_data_to_image_buffer`, `gst_tag_list_add_id3_image`.
  Users: `libgstid3demux.so` (`gst_tag_list_from_id3v2_tag`), our drop-in
  `opt/gstplugins/libgstisomp4.so` (`covr`, `gst_tag_image_data_to_image_buffer`), our
  drop-in `libgstogg.so` and `libgstaudioparsers.so` (flacparse:
  `gst_tag_list_from_vorbiscomment_buffer`, `gst_tag_list_add_id3_image`),
  `libgstasf.so` (`WM/Picture`, `gst_tag_list_add_id3_image`).
- `media_player` receives those tag lists in two places and walks them with
  `gst_tag_list_foreach(list, get_metadata_tag, ctx)`:
  - the bus handler `0x2db28`, message type `0x10` (`GST_MESSAGE_TAG`):
    `gst_message_parse_tag` → `gst_tag_list_foreach` → `gst_tag_list_free`;
  - the discoverer path near `0x161ac`: `gst_discoverer_stream_info_get_tags` →
    `gst_tag_list_foreach`.
- The callback (`0xe7dc`, logs as `get_metadata_tag`) drops buffer-typed tags:

  ```c
  iVar2 = gst_tag_get_type(tag);
  iVar3 = gst_buffer_get_type();
  if (iVar2 != iVar3) {                         /* only non-buffer tags are stringified */
      gst_tag_list_get_value_index(list, tag, i);
      str = g_strdup_value_contents();
  }
  ```

  `image` and `preview-image` are the buffer-typed tags. So the picture is delivered to
  `media_player` and ignored there.
- `libgstreamer-0.10.so.0` exports `gst_tag_list_get_buffer_index` and
  `gst_tag_list_get_buffer`.

So an interposer on `gst_tag_list_foreach` in the shim (same pattern as the existing
`gst_discoverer_discover_uri` interposer) can call
`gst_tag_list_get_buffer_index(list, "image", 0, &buf)`, fall back to
`"preview-image"`, and write the buffer's bytes to a file. The bytes are the original
JPEG / PNG. No tag parser of our own is needed, and it covers MP3, M4A, FLAC, OGG and
WMA through the demuxers already in the build.

### Hypothesis / not verified

- That the tags actually arrive at run time for each format. Our test clips were made
  with `ffmpeg -vn` or without art, so no file with embedded art has been played in the
  emulator. In particular: the playback pipeline is built by hand from
  `etc/race_mp_config.xml` roles (`id3_demuxer` = `id3demux`, `quicktime_demuxer` =
  `qtdemux`, `flacparser` = `flacparse`), the discoverer uses `decodebin2`; either is
  enough, both should be checked.
- A picture stored as a video stream instead of a tag is a different case and already
  known to make the WMA path skip the file (`docs/wma-opensource-fix.md`). That is an
  encoder artefact, not what tagging tools write.
- Large pictures: the tag buffer is held in memory by GStreamer anyway, but writing
  several MB to `/tmp` (tmpfs) per track and decoding it costs time and RAM. A size cap
  (RACE uses 512 KB) and a downscale target of about 240 px are sensible.

## 4. Routes, ranked

Common to all routes, the **data half**: in `libmedia_fixes.so` inside `media_player`,
on each track write the art bytes to e.g. `/tmp/hb_art/cover.bin` and then atomically
rename a small `/tmp/hb_art/now` file (URI, art file name or "none"). Sidecar lookup is
a `stat` of `folder.jpg` / `cover.jpg` / `album.jpg` (and `.png`, any case) in the
track's directory, used when the tag list has no picture. Effort: small. Risk: low, the
shim already runs there; keep the frames small and do nothing in constructors.

### (b) Hook inside hmi that replaces the tile texture: recommended

What the binary gives us (confirmed):

- hmi renders with OpenGL ES 2 through Vivante's fb EGL (`fbGetDisplayByIndex`,
  `fbCreateWindow`, `eglSwapBuffers`), not through Qt painting.
- Every UI bitmap is one GL texture, loaded by `IGDT_LoadOvgTextureEntry` (hmi
  `0x325728`): `fopen` (`0x325950`) → `fread` → `glGenTextures` → `glBindTexture` →
  `glTexImage2D` (`0x3258c0`), with `glDeleteTextures` (`0x3257dc`) on reload. All are
  PLT imports, and `libmedia_fixes.so` is the first `DT_NEEDED` of hmi, so a definition
  in the shim wins.

Design:

1. Interpose `fopen` and `glTexImage2D`. When the file being loaded is one of the two
   music-note tiles (`gresfiles/im_media_main_overview_source_bt_ovg.bin`,
   `..._source_cd_ovg.bin`), remember the bound texture name and keep a copy of the
   242x282 RGBA pixels.
2. Interpose `eglSwapBuffers` (render thread, context current). If `/tmp/hb_art/now`
   changed: decode the art (stb_image, or CxImage which hmi already links), scale it
   into the tile's face, and `glTexSubImage2D` it into the remembered texture; if the
   track has no art, upload the saved original pixels. Restore the previous texture
   binding.

Why this is the best display route: the stock scene graph keeps drawing the tile, so
z-order, popups, page changes, the source push-up and the reflection strip all behave
as stock. No page-visibility logic, no second writer to the framebuffer, no flicker.
No hmi byte patch and no hard-coded hmi address.

Unknowns:

- Which of the two music-note files states 6 (SD) and 7 (USB) use, and whether BT audio
  (state 0) shares it. If shared, the hook must restore the original when the source is
  not SD / USB; the simplest rule is "art only while `/tmp/hb_art/now` is fresh and a
  `media_player` is alive". Needs the state table of node `0x3000c5e` or one emulator run
  with the `fopen` hook logging.
- When textures are loaded and evicted (boot, first draw, on page change). The hook
  handles a reload by re-applying, but this decides where the first upload happens.
- Whether hmi swaps continuously or only when something changed. If only on change, a
  new cover appears with the next repaint; the progress bar updates about once a second,
  so the delay should be at most that. Not measured.
- Whether the emulator's GL shim (`rcd330-fw` `build/arm_gl`) supports
  `glTexSubImage2D` and behaves like the Vivante driver here. Re-uploading with
  `glTexImage2D` at the same size is the fallback.

What could go wrong: hmi is health-monitored by `pwr_agent`; a crash in the hook takes
the UI down. A JPEG decode on the render thread stalls the UI for its duration
(decode in a helper thread or in the launcher process, hand over ready RGBA). Wrong
texture identified → some other bitmap gets overwritten; guard on the exact file name
and on 242x282.

Effort: medium (roughly one new shim piece of a few hundred lines plus an emulator
scenario).

### (c) Launcher process overlays the art on `/dev/fb0`: cheapest to try, weakest result

Needed: the data half, plus in `hb_launcher` a loop that decodes the art with stb_image
and paints it over the tile rectangle. To know when the tile is on screen without
touching hmi, sample the framebuffer: paint only while the tile's border pixels (known
from the decoded `_ovg.bin`) or our own last painted art are at the tile position.

Unknowns and what could go wrong:

- hmi redraws the whole frame through GL and swaps; each swap puts the music note back
  until the launcher's next pass. The media page repaints at least once a second for the
  time display, so periodic flashes of the note are likely. The test card in
  `docs/homebrew-launcher.md` was stable only on a static page.
- `launch.sh` sets `FB_MULTI_BUFFER=2` and the emulator reports a virtual 800x960
  framebuffer, so there may be two pages that are flipped; the overlay then has to track
  the visible one.
- On the unit it is not verified that writes to `/dev/fb0` are visible at all (same open
  point as in `docs/homebrew-launcher.md`).
- Popups and the source push-up cover part of the tile; the pixel probe must fail closed.
- Hypothesis, not examined: the i.MX6 IPU overlay plane (`/dev/fb1`, global alpha /
  colour key; hmi itself issues `MXCFB_SET_GBL_ALPHA` / `MXCFB_SET_CLR_KEY`) would give a
  hardware-composited picture with no repaint fight, but hmi uses those planes for
  camera and phone projection, and visibility would still have to come from somewhere.

Effort: small (the launcher, fb code and stb_image exist). Risk to the stock UI: lowest
of all routes. Visual quality: unknown, probably poor.

### (a) Enable a stock feature: not available

There is no complete stock feature to enable. What exists is reusable only in part:

- Calling `race_get_play_track_albumart_info` / `race_read_play_track_albumart` from
  the shim inside `opt/media` (or provoking `0x1fbc0`) would use RACE's own extractor.
  It needs the session and player handles from `opt/media`'s globals (`DAT_0007cabc`,
  `(&DAT_0007d520)[DAT_0007d53c]`), runs under RACE's player mutex, is limited to
  512 KB, and has never been exercised by this firmware as far as the code shows. The
  GStreamer tag route gets the same bytes with less risk.
- Even with the file written, hmi would still need a display route (b or c), plus a new
  message or a file watch.

Effort: higher than (b) for the same visible result. Not recommended.

### (b') Using hmi's own runtime-image node: not recommended

The kind-8 node and `0x133734` callback would be the "native" way, and CxImage is
already linked. But the media screen has no such node; adding one means changing the
compiled IGDT scene tables and the callback. Large RE effort, hmi byte patches, and a
mistake breaks every screen.

## Suggested order of work

1. Shim, `media_player`: `gst_tag_list_foreach` interposer + sidecar lookup → files in
   `/tmp/hb_art/`. Test in the emulator with MP3 (APIC), M4A (covr), FLAC (PICTURE) and
   OGG clips that really carry a tag picture, and a folder with only `folder.jpg`.
2. Shim, hmi: log-only `fopen` / `glTexImage2D` hook to learn which tile file is loaded
   for SD and USB and when.
3. Texture replacement in the `eglSwapBuffers` hook; emulator screenshots.
4. Only if 3 fails: the fb overlay in the launcher.

## What was not checked

- Nothing was executed; every "should work" above is from static reading.
- `pfw_fs_get_play_track_albumart_info` body, RACE FLAC picture support.
- Sender of SPT request 4/`0x46` in `opt/media`.
- Scene tables of screen `0x52` and the state table of node `0x3000c5e`.
- hmi functions `0x22a5e0`, `0x1fa478`, `0x326e4c` (runtime-image consumers), and the
  look-and-feel page beyond its strings: my decompile dump of hmi was stopped at about
  `0x1dc000`, later addresses were only looked at with `rizin`.
- Bluetooth audio (AVRCP cover art), CarPlay / Android Auto: out of scope.

Related: `docs/homebrew-launcher.md` (fb overlay, hmi `DT_NEEDED` precedent),
`docs/alac-m4a-fix.md` (discoverer interposer), `docs/m4a-aac-ogg-decode-fix.md`
(drop-in demuxers), `docs/rds-and-media.md`.

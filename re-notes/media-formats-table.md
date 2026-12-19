# RCD330 media formats — stock vs. patched (all-formats)

Audio playback formats the unit browses/plays, **before** vs **after** the
`media-allformats` patch (sets `opt/media`'s audio-format mask `0x483`→`0x7ff`).

> **CORRECTION (2026-11-28, real hardware + dynamic test):** the "**AAC in MP4 / M4A
> ✅ newly enabled**" row below is **not confirmed** — it lists but does not yet play.
> The mask makes `.m4a` *list*, and the tag parser **accepts** it (verified by running
> the shipped `librace_iface.so` against real AAC and ALAC files under user-mode QEMU),
> but on hardware it still shows "Error: File" + slashed note. The block is in
> `media_player`'s **GStreamer decode pipeline**, not the mask and not the tag parser.
> (An earlier correction here that blamed `race_m4a_tag_parser` and a `librace_iface.so`
> patch was **wrong and is retracted** — the patch is a proven no-op; see `findings.md`
> → "Media `--media` (M4A)".) Treat AAC/ALAC-in-M4A as **listed but not yet playable**,
> pending the decode-path investigation. FLAC/WAV decoders are self-contained.

How to read this: the file **scanner** always recognized every extension below
(the whitelist in `librace_iface.so` is unchanged). What the patch changes is the
**audio-format mask** that gates which scanned files are actually shown and
playable. Stock mask `0x483` exposed 4 formats; patched `0x7ff` exposes the full set
of mask bits — but **not every exposed extension has a working decoder** (WavPack and
ALAC do not; see notes), and the mask controls *enumeration*, not decode.

## Audio

| Format | Extension(s) | Decoder / demux (all present in stock rootfs) | Stock (`0x483`) | After patch (`0x7ff`) |
|---|---|---|:---:|:---:|
| MP3 | `.mp3` | `mpegaudioparse` + `ffdec_mp3` / mfw | ✅ | ✅ |
| AAC (ADTS/raw) | `.aac` | `mfw_aacdecoder` | ✅ | ✅ |
| OGG / Vorbis | `.ogg` `.oga` | `mfw_vorbisdecoder` | ✅ | ✅ |
| WMA | `.wma` | `beepdec` / ffmpeg | ✅ | ✅ |
| **FLAC** | `.flac` | `allgoflacdec` + `flacparse` | ❌ | ✅ **(newly enabled)** |
| **WAV / PCM** | `.wav` | `wavparse` | ❌ | ✅ **(newly enabled)** |
| **AAC in MP4 / M4A** | `.m4a` `.m4b` `.mp4` | `aiurdemux` + `mfw_aacdecoder` | ❌ | ⚠️ **lists, not yet playable** (see note) |
| APE (Monkey's Audio) | `.ape` | `allgoapedec` (`apedec` role present) | ❌ | ✅ *(configured; untested — no sample)* |
| WavPack | `.wv` | **none** — no role in `race_mp_config.xml` | ❌ | ❌ **not supported** (see note) |
| **ALAC (Apple Lossless)** | `.m4a` (ALAC codec) | **none** — no `alacdec` role | ❌ | ❌ **lists, no decoder** (see note) |

**Playlists** (`.m3u`) were and remain enabled (separate "playlist" mask, `7`).

### Notes / caveats
- **Stock exposed = MP3 / AAC / OGG / WMA** (4 formats) — observed, and consistent
  with the stock audio mask `0x483` (4 bits set). The patch sets the mask to the
  full valid set `0x7ff` (11 bits), exposing every audio format the engine supports.
- The **requested formats FLAC, WAV, M4A, MP4 are provably newly enabled** (were
  masked off, now on; decoders + container demux + scanner entries all already
  shipped). **AAC already worked stock.**
- **WavPack is NOT supported** (corrected 2026-11-28). `race_mp_config.xml` has no
  `wavpackdec` role or demuxer, and `.wv` did **not** enumerate in the emulator
  screencast test. The earlier "✅ after patch" was an untested assumption and is wrong.
- **APE is configured** (`apedec=allgoapedec` + `ape_demuxer=apedemux` in
  `race_mp_config.xml`), so the mask should expose it — but it was **not tested** (no
  sample file available), so treat as unverified rather than confirmed.
- **Car result 2026-12-08 (5.9.9.20/21):** ALAC, MP3, FLAC, M4A (with Korean tags) play; **WMA does not** (corrected 2026-12-16: it plays when the file has no embedded picture, see `re-notes/wma-opensource-fix.md`; originally parked by the owner's choice, see `re-notes/wma-opensource-fix.md`). The WMA ✅ in the table is emulator-only.
- **Superseded 2026-12-08 for ALAC and WMA:** both fixed in the emulator, in the AP_VER 5.9.9.16 build, awaiting a car test — see `re-notes/alac-m4a-fix.md` and `re-notes/wma-opensource-fix.md`. The ALAC row and note here predate that; `ffdec_alac` does ship and is now used via the shim. Car-confirmed on 5.9.9.14: MP3, FLAC, WAV, AAC-in-M4A.
- **ALAC: no decoder at all.** `race_mp_config.xml` has **no `alacdec` role** (contrary
  to the earlier "`ffdec_alac` ships" note). ALAC-in-M4A *lists* (it is an `.m4a`) and the
  tag scan reads it fine, but there is nothing to decode it, so it will not play. Enabling
  it would need both an `alacdec` role and `media_player` codec routing (parked).
- **Emulator screencast (2026-11-28) confirmed the enumeration/decode split:** every
  exposed format (MP3, AAC, OGG, WMA, FLAC, WAV, ALAC, M4B, and the real AAC/ALAC
  `.m4a` incl. the hardware-failing `track06.m4a`) **enumerates and shows its
  tags**; then — because the emulator has no Freescale codec libs / audio sink — each
  track fails at decode and flips to **"Error: File"**, and once the whole list has
  failed the HMI shows **"Error: SD card"** (no playable files). So enumeration + tag
  scan are proven; playback is not testable here. WavPack (`.wv`) did not appear at all.

## Video / image

**Not supported as file playback, stock or patched** — by design. The content-type
mask (`9` = audio + playlist only) disables the video and image categories, and the
HMI has no video/photo player (the video codecs that ship serve the reverse camera /
AUX input, not a file browser). Enabling those masks would only list files the UI
cannot present, so they were left off.

### Scoping: what adding video/image would involve (PARKED)

Fundamentally different from the audio enable. Audio was *unlocking already-wired-up
functionality* (decoder+pipeline+browser+controls all existed; stock just masked
formats off). Video/image have **no player/viewer UI and no decode→display path at
all** — never built for this product. So it is "build a missing feature in a
source-less 9.8 MB Qt4/IGDT binary," not a patch.

Layers needed (✅ feasible / 🔴 hard wall):
1. **Scan/list files** — ✅ trivial: flip the content mask (`9`→enable video/image
   bits) + set the video (`0x34`→`0x1ff`) / image (`0x38`→`0x3f`) masks in
   `opt/media`. Constant patch, like the audio mask.
2. **Decode pipeline** — 🟡 engine can: `vpudec` (i.MX6 HW H.264/MPEG2), ffmpeg,
   `aiurdemux` ship and are mapped in `race_mp_config.xml`; image needs a JPEG/PNG
   decoder (may partly ship).
3. **Decode → display surface** — 🔴 video needs a V4L2 overlay / GL texture
   composited with the GLES/IGDT UI (HW can — the reverse camera uses a V4L2
   overlay — but that path is camera-special-cased, not a file player); image
   rendering into IGDT does not exist.
4. **Player/viewer UI page** — 🔴 a video player / image viewer page does not exist;
   adding a new page to the closed Qt4/IGDT binary is the wall.

Layers 1–2 are feasible; 3–4 are the expensive, likely-impractical part. **Flipping
the mask alone just makes files appear in the browser with nothing behind them**
(select → no-op/error/instability). Note: "video on screen" already exists via
CarPlay/Android Auto/MirrorLink projection and the reverse camera — only *local-file*
playback is missing, and that is the part with no UI.

**Parked.** Not worth a binary-patch attempt (blocker is a missing UI, not a codec).
Realistic path = a custom/replacement media UI (large; the dmaniaa "alternative HMI"
territory). **Emulator to-do:** once the QEMU emulator is built, the cheap first step
is to flip the video/image masks and observe what the HMI does when a video file is
selected — near-zero-risk way to confirm whether any latent handler exists before
investing further. (Same emulator test bench as the parked RDS-display fix.)

## Delivery

Enabled via `std_plus_pss-6.5inch_media-allformats.tar` (software-only
`middleware_update`, patches `opt/media` by 4 bytes). See `rds-and-media.md` and the
NAS `README.md`.

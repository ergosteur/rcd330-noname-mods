# Patches applied to stock firmware 5624 (VW PQ ROW)

Experiment of 2026-12-17: the existing patcher (`tools/rcd330_patcher.py`, unmodified, at
commit `04b3ba1` plus the documentation commits after it) was run on the stock 5624
package, each option alone and then the full standard set, and the resulting package was
booted in the emulator. Nothing was ported or changed in the patcher.

**Nothing described here was tested on a real unit. Flashing a 5624-based build is
untested.** All run-time results are emulator results.

Related documents: [firmware-5532-vs-5624.md](firmware-5532-vs-5624.md) (static comparison
of the two stock packages), [firmware-packages.md](firmware-packages.md),
[vip-tuner-bandplan.md](vip-tuner-bandplan.md), [rds-pipeline.md](rds-pipeline.md),
[enumeration-gate.md](enumeration-gate.md), [album-art.md](album-art.md),
[homebrew-launcher.md](../docs/homebrew-launcher.md), [reproducing.md](../docs/reproducing.md).

## Summary

- Every patcher option applies to stock 5624 without a refusal, a warning or a `NOTE`
  line, and without `--force`.
- The reason is that 5624 is not a different code base. All 3749 tar members have the
  same content in both stock packages except `opt/stdplus.ini` (version labels). The
  radio controller image, `opt/hmi`, `opt/media`, `usr/bin/media_player`,
  `opt/launch.sh`, `etc/race_mp_config.xml`, kernel and boot loader are byte-identical.
  The assumption that the 5624 VIP image differs from the 5532 one is not correct: both
  have md5 `6ab4e48a9f6d7402f0f253ee8e2c655b` (already recorded in
  `firmware-packages.md` and in the patcher's header).
- The full standard set built from 5624 differs from the 5532-based build 5.9.9.45 in
  exactly one file, `opt/stdplus.ini`.
- In the emulator the 5624-based build behaves like the 5532-based builds: boot to the
  radio page in English, North American band plan, all seven test formats decoded, RDS
  name below the frequency, album art, homebrew launcher.
- Porting effort for every patch: none.

## Inputs

| File | Size (bytes) | sha256 |
|---|---:|---|
| `std_plus_pss-6.5inch_5624_VW_PQ_ROW.tar` (rcd330-fw `original-fw/`) | 223362048 | `a96e60b30ab473ad0c9cce8f5a9b4a08ee3f6c8c2efe66eb2e451ff57d3e0f82` |
| `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar` (reference) | 223361024 | `2f1c0b325b488f6ba2679c69138df8113700b343f84483469b68de915ee7a2d6` |
| `std_plus_pss-6.5inch_Korea_font_patch.tar` | 8612864 | `9d8c8b2888ab0726dfef971a9a4cdb859524ed43bb8653da0acc9547f3ff8a02` |
| `extracted/media-fixes-shim/libmedia_fixes.so` | 11124 | `9d3d8f0b0afa…` |
| `extracted/homebrew/hb_launcher` (built 2026-12-16 23:46, as in 5.9.9.45) | 274700 | `52f70fce98a6…` |
| `extracted/homebrew/libhb_tap.so` | 4028 | `e13440422968…` |
| `extracted/albumart/libalbumart.so` | 67980 | `370e5c56b6c0…` |
| `extracted/debian-gst-plugins/` (`libgstisomp4.so`, `libgstogg.so`, `libogg.so.0`) | 352868 / 161004 / 18164 | `e9005bcaa1b4…` / `0c637417c2ff…` / `c87bbdb0dcd9…` |

`patchelf` 0.18.0 on the build host, through `RCD330_PATCHELF_SSH`. No built input was
rebuilt.

### Stock components, 5532 versus 5624

| Member | Size (bytes) | md5 | Same in both |
|---|---:|---|---|
| `vipImage.bin` | 1048588 | `6ab4e48a9f6d7402f0f253ee8e2c655b` | yes |
| `opt/hmi` | 9832364 | `85eebc48bcb6099ba4c22038841e3907` | yes |
| `opt/media` | 384008 | `e6c64a5bc21e0b3fe48d5d9408ef9feb` | yes |
| `usr/bin/media_player` | 275540 | `567508f5cda97b2a6196e1c304741c7a` | yes |
| `opt/launch.sh` | 2177 | `c2485273bdcaf3fd34d32e73eec8bd18` | yes |
| `etc/race_mp_config.xml` | 2749 | `81c511df5c1042151a30002b9aa68f13` | yes |
| `opt/pss` | 53964 | `76d4148dcdf8ae2dfdf37dac627d044b` | yes |
| `kernelImage` | 2977572 | `81848ea38faa5f29c6d1ef3eb19eac38` | yes |
| `u-boot.bin` | 142576 | `8eeb8ff5300bfbecacb1d0b9f22246ae` | yes |
| `config.txt` | 164 | `d4b2163ce8508e9469d9dec40609d724` | yes |
| `opt/stdplus.ini` | 223 / 235 | `6efb018af757…` / `463c402990d2…` | **no** |

Member-by-member comparison of the two tars (name, type, size, sha256, link target):
3749 members each, same names, one content difference (`opt/stdplus.ini`). Tar metadata
differs (member order, mode on 116 members, modification time on 113, owner on 112).
`opt/stdplus.ini` of 5624: `AP_VER=8.8.9.1`, `CUSTM_PQ=5624`, `CUSTM_MQB=5624`,
`UBOOT_VER=uboot_1.5.2`, `UIMAGE_VER=uImage_7.7.12`, `KERNL_VER=3.0.38`,
`VIPAP_VER=8.8.9.2`, `VIPBL_VER=2.1.5`, `BT=0`, added line `CODINGS=0` (5532:
`5.9.9.9`, `5532`, `uboot_1.4.1`, `uImage_5.1.6`, `3.0.35`, `5.4.6.5`, `2.0.3`, `BT=1`).
The higher version labels are not matched by different binaries.

## Patcher runs

Command form: `python3 tools/rcd330_patcher.py <5624.tar> <options> -o <out> --ap-ver <v>`
with `RCD330_PATCHELF_SSH` set. Every run ended with exit status 0. No run printed
`ERROR`, `WARNING` or `NOTE: … md5 … != known-stock`; the only `NOTE` is the standard
closing line about `AP_VER`.

### Single options

| Options | `--ap-ver` | Result | Patcher message (component line) | Output size (bytes) | Changed / added members versus stock |
|---|---|---|---|---:|---|
| `--tuner` (minimal) | 5.9.9.60 | applied | `vipImage.bin: region forced to 1 (North America); checksums recomputed -> md5 79bb226c982c` | 1064960 | package of `vipImage.bin`, `opt/stdplus.ini`, `config.txt` (`vip_update:1`), two scripts |
| `--tuner --full` | 5.9.9.61 | applied | same | 223365120 | `vipImage.bin` (sha256 `45561d85b62d…`), `opt/stdplus.ini` |
| `--media` (minimal) | 5.9.9.62 | applied | `opt/media: audio-format mask -> 0x7ff (all formats) + m4a enumeration fix; -> md5 2acf8618f31c` | 399360 | package of `opt/media`, `opt/stdplus.ini`, `config.txt` (`middleware_update:1`, `[file]:[opt]`), two scripts |
| `--media --full` | 5.9.9.63 | applied | same | 223365120 | `opt/media` (sha256 `31c3df5e776d…`), `opt/stdplus.ini` |
| `--ffmpeg-media --full` (debug) | 5.9.9.64 | applied | none besides the header | 223969280 | `etc/race_mp_config.xml`, `opt/hmi` (9840556), `opt/media` (392200), `usr/bin/media_player` (283732), `opt/launch.sh` (2854), `opt/stdplus.ini`; added: two plugins, `libogg.so.0`, `libmedia_fixes.so`, `media_fixes.debug`, three licence files |
| `--ffmpeg-media --full --no-debug-logs` | 5.9.9.65 | applied | none besides the header | 223948800 | `etc/race_mp_config.xml` (sha256 `4241f11654c9…`), `usr/bin/media_player` (283732), `opt/launch.sh` (2244), `opt/stdplus.ini`; added as above without the marker |
| `--rds-below --full` | 5.9.9.66 | applied | `opt/hmi: tuner page shows the RDS station name below the frequency; -> md5 f1d9860d24c6` | 223365120 | `opt/hmi` (size unchanged), `opt/stdplus.ini` |
| `--font <Korea tar> --full` | 5.9.9.67 | applied | none besides the header | 219781120 | `opt/gresfiles/FZHT_GB18030.ttf` (11905712 -> 8323380), `opt/stdplus.ini`; the two `VWThesis MQB` fonts in the font package equal the stock ones |
| `--album-art --full` | 5.9.9.68 | applied | `opt/hmi, usr/bin/media_player: DT_NEEDED libalbumart.so (album art)` | 223457280 | `opt/hmi` (9840556), `usr/bin/media_player` (283732), `opt/stdplus.ini`; added `opt/lib/libalbumart.so`, one notice |
| `--homebrew --full` | 5.9.9.610 | applied | `opt/hmi: DT_NEEDED libhb_tap.so (homebrew key tap) -> md5 ffefc3f3abd4` | 223682560 | `opt/hmi` (9840556), `opt/launch.sh` (2296), `opt/stdplus.ini`; added `opt/hb_launcher`, `opt/hb_envdump.sh`, `opt/lib/libhb_tap.so`, three licence files |
| `--media --full --sw-ver 5625NA` | 5.9.9.611 | applied | as `--media` | 223365120 | `opt/media`, `opt/stdplus.ini` (`CUSTM_PQ` and `CUSTM_MQB` set) |

The md5 values printed for the patched radio controller image (`79bb226c982c`), `opt/media`
(`2acf8618f31c`) and `opt/hmi` (`f1d9860d24c6`) are the values documented for the
5532-based builds. The single-option packages were scratch outputs and were deleted after
their member lists and hashes were recorded; they are reproducible with the commands above.

### Full standard set

```sh
RCD330_PATCHELF_SSH=<host> python3 tools/rcd330_patcher.py \
    std_plus_pss-6.5inch_5624_VW_PQ_ROW.tar \
    --tuner --media --ffmpeg-media --rds-below --font std_plus_pss-6.5inch_Korea_font_patch.tar \
    --album-art --homebrew --full --no-debug-logs --sw-ver 5533NA --ap-ver 8.8.9.51 \
    -o "builds/std_plus_pss-6.5inch_5624_VW_PQ_ROW_ffmpeg+NAfreq+KRfont+RDSline+Art+HB_8.8.9.51.tar"
```

Patcher output:

```
Patches: tuner media ffmpeg font rds-below album-art homebrew | scope: full reflash
  vipImage.bin: region forced to 1 (North America); checksums recomputed -> md5 79bb226c982c
  opt/media: audio-format mask -> 0x7ff (all formats) + m4a enumeration fix; -> md5 2acf8618f31c
  opt/hmi: tuner page shows the RDS station name below the frequency; -> md5 f1d9860d24c6
  opt/hmi: DT_NEEDED libhb_tap.so (homebrew key tap) -> md5 c8677cc14078
  opt/hmi, usr/bin/media_player: DT_NEEDED libalbumart.so (album art)
Output: builds/std_plus_pss-6.5inch_5624_VW_PQ_ROW_ffmpeg+NAfreq+KRfont+RDSline+Art+HB_8.8.9.51.tar  (220774400 bytes)
Stamped AP_VER=8.8.9.51
```

| Property | Value |
|---|---|
| Package | `builds/std_plus_pss-6.5inch_5624_VW_PQ_ROW_ffmpeg+NAfreq+KRfont+RDSline+Art+HB_8.8.9.51.tar` (gitignored) |
| Size | 220774400 bytes |
| sha256 | `45aafc70f2309c2331eada42b4490e9f0f79e87fe0b5108178eff90711cc8174` |
| File name length | 84 characters (limit 100) |
| Tar members | 3766 |
| `vipImage.bin` | 1048588 bytes, sha256 `45561d85b62d50be8bba370f01909008fd0193b0006453378b9fd19c33d2730f` |
| `opt/hmi` | 9848748 bytes, sha256 `50e1a267cb1cf75822cbae528cf8c17b31e542e0674ca67a3d4ee6cb56e1c737` |
| `opt/media` | 384008 bytes, sha256 `31c3df5e776df63ed650803e34fa373411c99afb5aff789e99895ca50846804b` |
| `usr/bin/media_player` | 291924 bytes, sha256 `2ec69e31e5e32e157bccdf7066f5f3fc220fe4a4713d0b887907cb1c48d5b157` |
| `opt/launch.sh` | sha256 `8072e3a233ec1d73b45d1a2927749bcdda575f637dcb9db786b0cffdb74368f2` |
| `etc/race_mp_config.xml` | sha256 `4241f11654c9d02ec384c1a9c40c7d90f027cbd68379f748b2f0726293c706d8` |

Compared member by member with the 5532-based build 5.9.9.45
(`std_plus_pss-6.5inch_5533NA_VW_PQ_ROW_ffmpeg+NAfreq+KRfont+RDSline+Art+HB_5.9.9.45.tar`,
same size): 3766 members each, the same names, **one** content difference,
`opt/stdplus.ini` (228 versus 240 bytes: the 5624 labels and `AP_VER`). Tar metadata
differs as in the stock packages.

### Observations on the output (not refusals)

- With `--sw-ver` and no `-o`, the automatic name replaces `_5624_` by the label, so the
  default name of the command above would be
  `std_plus_pss-6.5inch_5533NA_VW_PQ_ROW_…_8.8.9.51.tar` and would not show the 5624 base.
  The unit would then display `5533NA` for a package whose other labels are those of 5624.
  The label is cosmetic; a 5624-specific label has to be chosen by the user.
- The help text of `--sw-ver` and `tools/README.md` say "stock 5532"; for this input the
  stock label is 5624.
- `opt/stdplus.ini` uses CR LF line ends; the `AP_VER` line is rewritten with LF and an
  empty line follows it. The 5532-based builds have the same form (5.9.9.45 was compared),
  so this is not specific to 5624.
- `--ap-ver` was given explicitly in every run. Without it the default is stock plus one,
  `8.8.9.2` for this input (not run). Whether a unit running 8.8.9.1 accepts a lower
  `5.9.9.x` number was not tested; the patcher's own note says that the version only has
  to differ.

## Patch location method and porting effort

Checked in `tools/rcd330_patcher.py` and in the 5624 binaries. The byte patches use
absolute file offsets with an exact comparison of the stock bytes before writing
(`apply_byte_patches`); the md5 constants only produce a note. The stock bytes at every
offset were read from the 5624 files:

| Option | Target | Location method | Site in 5624 (file offset: stock bytes -> new) | Applies | Porting effort |
|---|---|---|---|---|---|
| `--tuner` | `vipImage.bin` | absolute offsets, exact-byte check, size check (1048588), two checksums recomputed (`0x100004`, `0x100008`) | `0x3277e`: `e2171e13` -> `01120000`; `0x326ee`: `022a` -> `012a` | yes | none (same file) |
| `--media` | `opt/media` | absolute offsets, exact-byte check | `0x15cbc`: `83040000` -> `ff070000`; `0x15cc0`: `03020000` -> `ff070000`; `0x1cb90` (vaddr `0x24b90`): `080013e3` -> `380013e3` | yes | none (same file) |
| `--rds-below` | `opt/hmi` | absolute offset, exact-byte check | `0x11a2a0` (vaddr `0x1222a0`): `e000000a` -> `0000a0e1` | yes | none (same file) |
| `--ffmpeg-media` | `etc/race_mp_config.xml` | text: each `<name>…</name><value>…</value>` pair must occur exactly once | 10 pairs found once each | yes | none (same file) |
| | `opt/launch.sh` | text anchor `export GST_REGISTRY=/tmp/.gstreamer-0.10/registry.arm.bin`, exactly once | found once | yes | none (same file) |
| | `usr/bin/media_player` (and `opt/hmi`, `opt/media` in a debug build) | `patchelf --add-needed`, no offsets | n/a | yes | none |
| | `libmedia_fixes.so` at run time | symbol lookup `gboRaceLogs`, fallback address `0x52e90` in `media_player` (debug builds only) | `media_player` identical | yes | none |
| `--font` | `opt/gresfiles/*.ttf` | by member name, replace or append | `FZHT_GB18030.ttf` replaced | yes | none |
| `--album-art` | `opt/hmi`, `usr/bin/media_player` | `patchelf --add-needed`; the library finds its texture at run time (`album-art.md`) | n/a | yes | none (same `opt/hmi`) |
| `--homebrew` | `opt/hmi`, `opt/launch.sh` | `patchelf --add-needed`; two lines appended | n/a | yes | none |
| `--sw-ver`, `--ap-ver` | `opt/stdplus.ini` | regular expressions on `AP_VER=`, `CUSTM_PQ=`, `CUSTM_MQB=` (both must exist) | all three present | yes | none; label choice only |

No patch was refused, so no re-analysis was needed. A build that really differs from
5532 (for example the 5614 packages in `firmware-packages.md`, whose VIP and `opt/hmi`
have other hashes) would hit the exact-byte checks; that case was not part of this
experiment.

### VIP side

The radio controller image in the 5624 package is the image the `--tuner` patch was
developed on (md5 `6ab4e48a9f6d7402f0f253ee8e2c655b`, sha256 `16cdd5219765…`).
`extracted/vipImage_5624.bin` and `extracted/vipImage_5624_stock.bin` have the same md5,
and `extracted/vip-decompiled-5624` is the decompilation of that same image, so every
address in `vip-tuner-bandplan.md` (region loader `0x326ce`, band handler `0x335c0`,
tables `0x577a0` / `0x57818`) is valid for 5624 unchanged. The patched image from the
5624 run (md5 `79bb226c982c`) is the image that was confirmed on the unit in the
5532-based builds. `VIPAP_VER=8.8.9.2` / `VIPBL_VER=2.1.5` in the 5624 `stdplus.ini` are
labels only.

## Emulator results

Harness: `tools/emu/capture.sh`, real radio controller image (`EMU_VIP=real`, the default)
unless stated, rcd330-fw fork at `27eb163`, default overlays (`pss_noshim.sh`,
`hmi_default_en.py`). One boot per run; every run reported `language: English after 1
boot(s)`. No kernel oops and no segmentation fault line in any serial log. Result
directories: `/tmp/rcd330-emu/run_<tag>/` (not durable). SD images were copies of
`test-media/sd/sd_all7.img` (sha256 `0fb32e465a8d…`; `a_mp3.mp3`, `b_aac.m4a`,
`c_alac.m4a`, `d_ogg.ogg`, `e_wma.wma`, `f_flac.flac`, `g_wav.wav`), `sd_albumart.img`
and `sd_homebrew.img`.

| Check | Run tag | Firmware | Result |
|---|---|---|---|
| Boot, language | all | both | radio page at 88.3 MHz, English, in every run |
| SD playback, stock baseline | `p5624_stock_sd` (`--fakesink --post 230`) | stock 5624 | 695 playtime lines, 0 `ERROR_TYPE_RET`. 16 `media_player` processes: `a_mp3.mp3` played repeatedly (42 to 52 playtime lines each time), alternating with a second item that was dropped after 1 line (once 3 lines) without an error line. Tags with Hangul were drawn as `?` characters |
| SD playback, patched | `p5624_full_sd` (`--fakesink --gst-logs`, marker file `opt/lib/media_fixes.debug` containing `8.8.9.51`, `--post 260`) | 8.8.9.51 | 450 playtime lines, 0 `ERROR_TYPE_RET`, 0 `element link error`, 0 `Got an error`. The seven files were opened in order and the list wrapped to the first two; elements created per process: MP3 `id3demux`/`mpegaudioparse`/`ffdec_mp3`; AAC `qtdemux`/`ffdec_aac`; ALAC `qtdemux`/`ffdec_alac`; OGG `oggdemux`/`mfw_vorbisdecoder`; WMA `asfdemux`/`ffdec_wmav2`; FLAC `flacparse`/`allgoflacdec`; WAV `wavparse`/`ffdec_adpcm_ima_wav`. Three GStreamer `ERROR` lines in total (`ffmpeg: Header missing` twice on the MP3, `audioresample: failed to allocate workspace` once on the OGG), without effect on the HMI. Playtime lines per track: 51, 1, 1, 61, 1, 1, 61, 47, the same pattern as the 5532-based 5.9.9.45 on this image (run `upshim3`: 48, 1, 1, 61, 1, …); the sink is not clock-paced |
| Band plan FM (`--tuner`) | `p5624_full_fm` (`ui_bandplan.sh`) | 8.8.9.51 | full lap, 229 reports, 102 distinct channels, 87.7 to 107.9 MHz, constant 0.2 MHz step, wrap 87.7 -> 107.9 |
| Band plan AM (`--tuner`) | `p5624_full_am` (`BAND=am`) | 8.8.9.51 | full lap, 139 reports, 119 distinct channels, 530 to 1710 kHz, constant 10 kHz step; tune scale on the page labelled 530 … 1710 |
| RDS name below the frequency (`--rds-below`) | `p5624_full_rds_sim` (`EMU_VIP=sim`, `ui_tuner.sh`) | 8.8.9.51 | `101.4 MHz` with `RADIO 1` on the line below, `98.5 MHz` with `SWR3` below: the patched layout |
| Same scenario, real VIP | `p5624_full_rds` | 8.8.9.51 | no result for the layout: with the real controller the scenario's RADIO press switches to AM and the `TUNER <freq> <name>` commands do not inject a station name (page showed 530, 1602, 990 kHz, no name). The scenario was written for the simulated controller |
| Album art (`--album-art`) | `p5624_full_art` (`ui_albumart.sh`) | 8.8.9.51 | covers shown for embedded MP3, M4A, FLAC, wide MP3 and `cover.jpg`; stock tile for the track without a picture; 5 tiles written (library log). 13 of 15 screenshots pixel-equal to the v0.1.0 reference set (`test-media/screenshots/v0.1.0/na_art`); the two others differ in the elapsed-time display |
| Album art, embedded picture on `sd_all7.img` | `p5624_full_sd` | 8.8.9.51 | cover and tags shown on the media page |
| Homebrew launcher (`--homebrew`) | `p5624_full_menu` (`ui_menu.sh`) | 8.8.9.51 | menu opened by the key chord, viewer, file browser, system info, test card, idle exit and key exits all ran; launcher log has every session opened and closed, no error line. 33 of 46 screenshots pixel-equal to the v0.1.0 reference (`na_hb`, build 5.9.9.41); the 13 others (`e1`, `f7`, `k2`, `m2`, `m3`, `m4`, `m5`, `m8`, `m10`, `r2`, `v1`, `v2`, `v6`) were not compared one by one: the launcher binary is newer than that reference (its menu has the added "Media test" entry, seen in `m2`), and it is the same binary as in 5.9.9.45 |

The stock baseline matches the earlier stock 5624 run recorded in `docs/reproducing.md`
(`upshim5624mp3`). Which file the dropped second item is was not determined in either run.

## Not tested

- Any behaviour on a real unit; installation of a 5624-based package by the unit's
  updater (version comparison, package name, `PACK_TYPE`), with any `AP_VER`.
- A debug build (without `--no-debug-logs`) of the full set on 5624: built once as a
  single option (`--ffmpeg-media --full`), not booted.
- The single-option and the minimal packages in the emulator; only stock and the full
  set were booted.
- Korean/CJK glyph rendering with `--font`: the replaced font file is in the package, a
  screenshot of a Hangul tag on the patched build was not taken (stock showed `?`).
- WMA on hardware (parked for 5532, see `wma-opensource-fix.md`); in the emulator the WMA
  file decoded through `asfdemux`/`ffdec_wmav2`.
- The RDS layout with the real controller image, AM and stations without a name.
- The default `--ap-ver` (`8.8.9.2`) and the default output name.
- Real-time playback and sound (the emulator has no audio device).

## Hypotheses (not verified)

- Since the patched package differs from 5.9.9.45 only in `opt/stdplus.ini`, a unit is
  expected to behave with it as with 5.9.9.45, apart from the labels on the System
  information screen and the updater's version check. This follows from the file
  comparison, not from a test.
- The `BT=0` and `CODINGS=0` entries of the 5624 `stdplus.ini` (5532: `BT=1`, no
  `CODINGS`) may influence the updater or the coding handling on a unit; their meaning was
  not examined here and they do not act in the emulator runs above in any visible way.
- 5624 offers no advantage as a patch base over 5532, because no binary differs.

## Reproduction

```sh
# patcher: the command in "Full standard set"; single options as in the table
# emulator (one run at a time; fixed ports)
P="builds/std_plus_pss-6.5inch_5624_VW_PQ_ROW_ffmpeg+NAfreq+KRfont+RDSline+Art+HB_8.8.9.51.tar"
printf '8.8.9.51\n' > /tmp/media_fixes.debug
tools/emu/capture.sh --fakesink --post 230 --fw <stock 5624.tar> test-media/sd/sd_all7.img p5624_stock_sd
tools/emu/capture.sh --fakesink --gst-logs --add /tmp/media_fixes.debug:opt/lib/media_fixes.debug \
    --post 260 --fw "$P" test-media/sd/sd_all7.img p5624_full_sd
BAND=fm tools/emu/capture.sh --fw "$P" --ui tools/emu/ui_bandplan.sh test-media/sd/sd_all7.img p5624_full_fm
BAND=am tools/emu/capture.sh --fw "$P" --ui tools/emu/ui_bandplan.sh test-media/sd/sd_all7.img p5624_full_am
EMU_VIP=sim tools/emu/capture.sh --fw "$P" --ui tools/emu/ui_tuner.sh test-media/sd/sd_all7.img p5624_full_rds_sim
tools/emu/capture.sh --fw "$P" --ui tools/emu/ui_albumart.sh test-media/sd/sd_albumart.img p5624_full_art
tools/emu/capture.sh --fw "$P" --ui tools/emu/ui_menu.sh test-media/sd/sd_homebrew.img p5624_full_menu
```

The debug marker must contain the build's `AP_VER`; the shim ignores a marker with any
other content (`debug_enabled()` in `tools/media_fixes_shim.c`).

## Follow-up: `--sw-ver +` (2026-12-17)

The naming point above is addressed in the patcher: `--sw-ver +SUFFIX` takes the input's own
software number (`CUSTM_PQ`) plus one, then the suffix. Checked with `--tuner` minimal builds:
`--sw-ver +NA` gives `CUSTM_PQ=CUSTM_MQB=5533NA` on stock 5532 (package byte-identical to
`--sw-ver 5533NA`, sha256 `f4363671...`) and `5625NA` on stock 5624, with the output named
`..._5625NA_VW_PQ_ROW_...`; a bare `+` gives `5625`. An explicit label works as before. The
help text no longer names 5532 as the only stock number. The wizard accepts the same form.

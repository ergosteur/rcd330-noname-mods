# Stock 5532 versus stock 5624 (VW PQ ROW packages)

Static comparison of the two stock update packages, made on 2026-12-17. No emulator
run, no flashing. Related documents: [firmware-packages.md](firmware-packages.md)
(package inventory, which already recorded that the VIP and `opt/hmi` are shared),
[vip-tuner-bandplan.md](vip-tuner-bandplan.md), [enumeration-gate.md](enumeration-gate.md),
[rds-pipeline.md](rds-pipeline.md), [reproducing.md](../docs/reproducing.md).

Short report for readers who only need the outcome:
[firmware-reports/5624.md](../docs/firmware-reports/5624.md).

## Result

The 5624 package is the 5532 package with a different `opt/stdplus.ini` and
rewritten tar metadata. All 3,489 other regular files, all 176 symbolic links and
all 83 directories are the same; every binary, script, resource, kernel, boot
loader, Bluetooth firmware and the VIP image is byte-identical. 5624 contains no
code change, no fix and no added feature relative to 5532.

Consequences:

- Moving the patch base to 5624 brings nothing. Every patch site is at the same
  offset with the same bytes (section "Relevance to the patches").
- Upstream's `docs/diff-5624-vs-5532.md` describes a different "5532" package and
  does not apply to the stock 5532 PQ ROW package (section "Upstream diff
  document").

## Inputs

| Package | Size (bytes) | sha256 |
|---|---:|---|
| `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar` | 223,361,024 | `2f1c0b325b488f6ba2679c69138df8113700b343f84483469b68de915ee7a2d6` |
| `std_plus_pss-6.5inch_5624_VW_PQ_ROW.tar` | 223,362,048 | `a96e60b30ab473ad0c9cce8f5a9b4a08ee3f6c8c2efe66eb2e451ff57d3e0f82` |

The 1,024-byte size difference is one GNU long-name record (`L` header block plus
one data block, at offset 56,282,624) that only the 5624 tar contains; the 5532
tar stores the same 100-character-plus member name without it. Both archives end
with exactly 1,024 zero bytes after the last member.

## Package level

### Confirmed

Both tars are GNU-format archives with 3,749 members: 3,490 regular files, 176
symbolic links, 83 directories. The member name sets are equal; no member is
added or removed. Link targets and file sizes are equal for every member except
`opt/stdplus.ini`.

| Aspect | 5532 | 5624 |
|---|---|---|
| Regular files with different content | — | 1 (`opt/stdplus.ini`) |
| Member order | `opt/libcidb_sdk.so` before `opt/lib/` | `opt/lib/` before `opt/libcidb_sdk.so` (49 positions shifted, same set) |
| Members with changed mode | — | 116, all rewritten to `0777` without file-type bits (from `0755` 88, `0644` 21, `0100777` 6, `0711` 1) |
| Members with changed owner | — | 112: `wangshi` (uid 1000) or `root` replaced by an empty user name with uid 0 |
| Members with changed mtime | — | 113, all set to 2019-10-26 04:56:32, 04:57:32 or 04:58:32 UTC |
| Newest mtime | 2019-10-27 17:53:54 UTC (`opt/feature_config.ini`) | 2019-10-26 04:58:32 UTC |

The rewritten members are: `config.txt`, `kernelImage`, `u-boot.bin`,
`vipImage.bin`, `script/` and its two scripts, `var/` (the rpm database), and 88
members under `opt/` (the executables, kernel modules, shell scripts,
`opt/AndroidAuto/`, `opt/config/`, `opt/tools/`, `opt/lib/libCarPlay*.so`,
`opt/lib/libAirPlay*.so`, `opt/ringtone/`). `opt/gresfiles/`, `usr/`, `etc/`,
`lib/`, `mirrorlink/` and `bt_ac_firm/` keep the 5532 metadata.

`config.txt` (164 bytes, sha256 `12ed841b6357…`) is identical: all five update
flags set (`kernel_update`, `bootloader_update`, `vip_update`, `bt_update`,
`middleware_update`) and the same `[file]` list (`opt`, `etc`, `usr`,
`mirrorlink`, `lib/firmware`). `script/before_app_update.sh` and
`script/after_app_update.sh` are identical, so both packages flash the same
things in the same way. `opt/feature_config.ini` is identical (`PROJECT=ROW`,
`PLATFORM=PQ`, `BRAND=VW`, `SUBPROJECT=NONE`, `CARLIFE_ATTR=INVALID`).

`opt/stdplus.ini` (CRLF line ends in both):

| Key | 5532 | 5624 |
|---|---|---|
| `AP_VER` | `5.9.9.9` | `8.8.9.1` |
| `CUSTM_PQ` / `CUSTM_MQB` | `5532` | `5624` |
| `UBOOT_VER` | `uboot_1.4.1` | `uboot_1.5.2` |
| `UIMAGE_VER` | `uImage_5.1.6` | `uImage_7.7.12` |
| `KERNL_VER` | `3.0.35` | `3.0.38` |
| `BT_VER` | `C210` | `C210` |
| `VIPAP_VER` | `5.4.6.5` | `8.8.9.2` |
| `VIPBL_VER` | `2.0.3` | `2.1.5` |
| `[Upgrade] PACK_TYPE` | `VW_PQ_PSS` | `VW_PQ_PSS` |
| `[CODING] BT` | `1` | `0` |
| `[CODING] CODINGS` | absent | `0` |

The version values in `stdplus.ini` do not describe the shipped binaries in either
package. The binaries themselves report (identical in both packages):

| Component | Embedded identification | Location |
|---|---|---|
| `u-boot.bin` | `Bootloader-1.4.1-gafa5248 (2016-08-03  - 14:20:09)` | string in image |
| `kernelImage` | `Linux-3.0.35-5.1.10-g3847f9f`, uImage timestamp 2017-03-14 09:22:29 | uImage header |
| `vipImage.bin` | application version bytes `05 05 06 01` (5.5.6.1), BAP `V2.25.337.120` | `0xffffc`; string |
| BT firmware | `20161124_UGZZC-X501A_C210_bt_ac_firm.bin` | file name |

5624 therefore declares a kernel 3.0.38, a boot loader 1.5.2 and a VIP 8.8.9.2 that
are not in the package.

### Hypothesis, not verified

- The 5624 tar was produced from an unpacked 5532 tree by a third party, not by
  a vendor build: uniform `0777` modes without type bits, empty owner names and
  mtimes exactly one year after the 5532 build stamp (2018-10-26 to 2019-10-26)
  fit a repack with a different archiver and a hand-set date.
- The purpose of the relabelling is to give the same firmware a different
  `AP_VER`, since `sysupdate` refuses a package whose `AP_VER` equals the
  installed one (see [vip-tuner-bandplan.md](vip-tuner-bandplan.md), packaging
  rules).
- The 5532 tar is itself not an untouched vendor archive: six members
  (`config.txt`, `kernelImage`, `u-boot.bin`, `vipImage.bin`, `opt/stdplus.ini`,
  `opt/feature_config.ini`) carry mode `0100777`, uid 0 and no owner name, unlike
  the rest, and `opt/feature_config.ini` is dated 2019-10-27, one year after every
  other build product (2018-10-26). Which of its values were edited is unknown.

## The `[CODING]` section

This is the only content difference that software reads.

### Confirmed

- `opt/pwr_agent` (identical in both; sha256 `ad354ce516e6…`), function
  `FUN_0001015c`: reads `[CODING] CODINGS` from `/pss1/stdplus.ini` with default
  `-1` and writes the new value when it differs. Its only caller is
  `pwr_agent_evaluate_vmf_POWER_AGENT_IN` (`FUN_0000a35c`), message 4,
  sub-message 5, which passes `data[1] | data[2] << 1` and logs
  `"bt_coding_flag: %d, rvc_coding_flag: %d,"`. `CODINGS` is thus a bit field:
  bit 0 Bluetooth coding, bit 1 rear-view-camera coding, kept up to date at run
  time from a VMF message.
- `opt/sysupdate` (identical in both; sha256 `9444c91c3ebc…`), `FUN_00015f38`:
  after `before_app_update.sh` it reads `CODINGS` from the installed
  `/opt/stdplus.ini` with default `"NA"` and, when the key exists, stores it in
  `/sysupdate/update_info.ini`. `FUN_00016028`: after `after_app_update.sh` it
  reads the stored value (default `0xff`) and, when present, writes `CODINGS`,
  `BT` (bit 0) and `RVC` (bit 1) into the new `/opt/stdplus.ini`.
- `etc/rc.d/rcS` copies `/opt/stdplus.ini` to `/pss1` only when
  `/pss1/stdplus.ini`, `/pss1/config` or `/pss1/hmi_autotest.ini` is missing.
- `opt/hmi` holds the strings `CODING`, `CODINGS`, `/pss1/stdplus.ini` (file
  offsets `0x3c30f4`, `0x3c30fc`, `0x3c3104`) directly before
  `"main RVC===============rvc coding check=====value=%d==="` and
  `"main RVC===============rvc coding off========"`.

### Hypothesis, not verified

- `opt/hmi` reads `CODINGS` at start to decide whether the rear-view camera is
  coded before the VIP has reported the coding. The code was not decompiled.
- With 5624 the initial value is `CODINGS=0` (Bluetooth and camera both not coded)
  until `pwr_agent` receives the coding message; with 5532 the key is absent and
  the readers fall back to their defaults. The practical effect, if any, would be
  limited to the first seconds after a first boot with an empty `/pss1`. The
  source of the VMF message (expected: the VIP, from the vehicle coding) was not
  traced.
- No reader of the plain `[CODING] BT` key was found by string search; it is
  only written by `sysupdate`.

## Kernel and boot

Confirmed: `kernelImage` (2,977,572 bytes, `6fd3eba74880…`), `u-boot.bin`
(142,576 bytes, `b85020f619ca…`) and the Bluetooth firmware (1,250,724 bytes,
`2a2b811c921c…`) are identical. The kernel command line in `u-boot.bin` is the
same (`console=ttymxc3,115200 ubi.mtd=2 root=ubi0:rootfs rootfstype=ubifs ro
lpj=7905280 quiet uboot_version=1.4.1-gafa5248`). The seven kernel modules under
`opt/` are identical (`asix`, `g_ether`, `g_file_storage`, `g_hid`: vermagic
`3.0.35-00009-gafa8214`; `cdc_ncm`, `usbnet`, `g_iap_ncm_audio`: vermagic
`3.0.35-7.6.7-g258ba5b`). `lib/firmware` and `lib/modules` are identical. Neither
package carries a partition image; the root file system is updated file by file
from the `[file]` list.

## Root file system

Confirmed: one changed file. A per-subsystem comparison is therefore a list of
identities; the table gives the files of interest to this project.

| Path | 5532 size / sha256 | 5624 size / sha256 | Change |
|---|---|---|---|
| `opt/stdplus.ini` | 223 / `d1ef81d9596c` | 235 / `d92ed075c8d8` | version labels, `[CODING]` |
| `opt/feature_config.ini` | 327 / `4f9893361207` | same | none |
| `opt/hmi` | 9,832,364 / `44ccad4211fc` | same | none |
| `opt/media` | 384,008 / `6ac7213b4f27` | same | none |
| `usr/bin/media_player` | 275,540 / `73494a26ed18` | same | none |
| `etc/race_mp_config.xml` | 2,749 / `6f3f1875180f` | same | none |
| `opt/launch.sh` | 2,177 / `9e76a06a485c` | same | none (mode only) |
| `opt/pss` | 53,964 / `b395e3d290fe` | same | none |
| `opt/bt` | 680,932 / `f1fdf228ed28` | same | none |
| `opt/diag` | 70,328 / `e6ae6c9b51aa` | same | none |
| `opt/diag_eol` | 19,568 / `c28eee25dbf3` | same | none |
| `opt/pwr_agent` | 49,316 / `ad354ce516e6` | same | none |
| `opt/sysupdate` | 724,208 / `9444c91c3ebc` | same | none |
| `opt/audio_proc` | 168,636 / `8d94e46c4380` | same | none |
| `opt/vgw` | 23,594 / `e9b10244ab5e` | same | none |
| `opt/carplay_App` | 116,508 / `2c7feb949b18` | same | none |
| `opt/carplayd` | 83,340 / `92b66daeca6e` | same | none |
| `opt/lib/libCarPlayAudio.so` | 20,160 / `ace54b29e765` | same | none |
| `opt/carlife_daemon` | 285,928 / `375a0e027946` | same | none |
| `opt/AndroidAuto/bin/AAP_Application` | 154,596 / `dc80403b0426` | same | none |
| `opt/AndroidAuto/bin/aap_service` | 1,741,800 / `cb1827b22d07` | same | none |
| `opt/md_adapter` | 292,387 / `027f6a038b99` | same | none |
| `opt/mdnsd` | 378,928 / `f88030868640` | same | none |
| `opt/gresfiles/FZHT_GB18030.ttf` | 11,905,712 / `3756a9eb9311` | same | none |
| `etc/passwd`, `etc/shadow` | 1,865 / `8399df4e0879`, 1,162 / `0df27858bbe5` | same | none |

By subsystem, all identical: UI (`opt/hmi`, 2,825 files in `opt/gresfiles`
including fonts and scene resources); media (`opt/media`, `media_player`, all 35
plug-ins in `usr/lib/gstreamer-0.10`, the codec libraries in `usr/lib`,
`race_mp_config.xml`); tuner and RDS (in `opt/hmi` and the VIP); Bluetooth
(`opt/bt`, `opt/lib/bt`, ALPS firmware); App-Connect (Android Auto, CarPlay,
CarLife, MirrorLink); diagnostics; power and update; system libraries in `lib/`
and `usr/lib`; scripts and configuration in `etc/` and `opt/`. Supported media
formats, tag reading, album art, playlist handling and the file-enumeration
behaviour cannot differ, since no file that implements them differs. Neither
package contains BusyBox or `/bin`, `/sbin`.

## `vipImage.bin`

Confirmed: 1,048,588 bytes, sha256
`16cdd521976589eaaffe8eb86815fa87ac897a41a7f75318dae1a882e5b7980e`, md5
`6ab4e48a9f6d7402f0f253ee8e2c655b` in both, and equal to the repository copies
`extracted/vipImage_5624.bin` and `extracted/vipImage_5624_stock.bin`. Checksum
trailer at `0x100000`: `e606b7c2 bddf0d92 801f1264` in both. The band-plan tables
are at the same offsets with the same contents (band start table `0x577a0` to
`0x57817`, sha256 prefix `3849f04b55461e43`; span table from `0x57818`, first 64
bytes sha256 prefix `bdeadaabda4a0f51`). All addresses in
[vip-tuner-bandplan.md](vip-tuner-bandplan.md) and in
`extracted/vip-decompiled-5624` apply to both packages unchanged.

## Relevance to the patches

Confirmed by reading the stock bytes at each site of `tools/rcd330_patcher.py` in
both packages (the patcher itself was not run):

| Patch | Member | Site | Expected stock bytes | 5532 | 5624 |
|---|---|---|---|---|---|
| `--tuner` region store | `vipImage.bin` | `0x3277e` | `e2 17 1e 13` | present | present, same offset |
| `--tuner` fallback | `vipImage.bin` | `0x326ee` | `02 2a` | present | present, same offset |
| `--media` format mask | `opt/media` | `0x15cbc`, `0x15cc0` | `83 04 00 00`, `03 02 00 00` | present | present, same offsets |
| `--media` enumeration gate | `opt/media` | `0x1cb90` | `08 00 13 e3` | present | present, same offset |
| RDS name below frequency | `opt/hmi` | `0x11a2a0` | `e0 00 00 0a` | present | present, same offset |
| ffmpeg routing | `etc/race_mp_config.xml` | ten `<name>/<value>` pairs | one match each | one each | one each |
| launch environment | `opt/launch.sh` | `export GST_REGISTRY=…` anchor | one match | one | one |
| `DT_NEEDED` additions, fonts, shim, homebrew, album art | `opt/hmi`, `usr/bin/media_player`, `opt/gresfiles` | whole file | — | — | identical input files |

The md5 gates in the patcher (`VIP_STOCK_MD5 6ab4e48a9f6d…`, `MEDIA_STOCK_MD5
e6c64a5bc21e…`, `HMI_STOCK_MD5 85eebc48bcb6…`) match both packages.

Differences that a build from 5624 would show, all from `stdplus.ini` and tar
metadata, none from code:

- Default `AP_VER` becomes `8.8.9.2` (stock plus one) instead of `5.9.9.10`, and
  the automatic file-name label and `CUSTM_PQ`/`CUSTM_MQB` become `5624` unless
  `--sw-ver` is given.
- The output carries `[CODING] BT=0` and `CODINGS=0` (see above).
- A `--full` build copies the input members, so it inherits the `0777` modes and
  uid 0 owners of the 5624 tar.
- The misleading `UBOOT_VER`, `UIMAGE_VER`, `KERNL_VER`, `VIPAP_VER` and
  `VIPBL_VER` labels are carried over.

For a unit that currently runs 5624 (`AP_VER=8.8.9.1`), a build made from 5532
installs as it is, because its `AP_VER` differs. Nothing in 5624 fixes a problem
that the patches address (format mask, `.m4a` enumeration gate, AAC/M4A/OGG/WMA
decoding, tuner band plan, RDS layout): the affected files are the same.

Recommendation: keep stock 5532 as the patch base.

## Upstream diff document

Upstream: `dmaniaa/rcd330-fw`, `docs/diff-5624-vs-5532.md` and
`docs/decompiled/diff-5624vs5532/` at `origin/main` `cc82dfa`.

### Identity of upstream's "5532"

Upstream's "5532" is `std_plus_pss-6.5inch_280B_5532_rcd330pluscom(1).tar`, a
different package. That tar is not available locally and upstream publishes no
hashes, so the comparison rests on the sizes, names and metadata stated in the
document:

| Property | Upstream "5532" (280B) | Stock 5532 PQ ROW |
|---|---|---|
| Tar size | 222,315,520 | 223,361,024 |
| `AP_VER` | `5.7.9.2` | `5.9.9.9` |
| `PACK_TYPE` / `PLATFORM` | `VW_MQB_PSS` / `MQB` | `VW_PQ_PSS` / `PQ` |
| `opt/hmi` size | 9,828,268 | 9,832,364 |
| `opt/bt` size | 677,216 | 680,932 |
| `opt/pwr_agent` size | 49,296 | 49,316 |
| `opt/carplay_App` size | 120,060 | 116,508 |
| `opt/AndroidAuto/bin/AAP_Application` size | 152,576 | 154,596 |
| Updater | renamed `opt/sysupdat`, not started by `launch.sh` | `opt/sysupdate`, started by `launch.sh` line 66 |
| `etc/passwd` size | 30 | 1,865 |
| `opt/g_iap_ncm_eap.ko`, `script/logo.bin`, `etc/Untitled*.txt` | present | absent |
| `rcd330plus` strings in `opt/hmi` | present | none |
| VIP application | MQB `5.5.6.2` | PQ `5.5.6.1` |

The two are not the same firmware. The repository's own
`std_plus_pss-6.5inch_5532_ALL-PATCHES_full.tar` in upstream's `original-fw/` is a
patched build of this project and was not used as a reference.

### Agreement

Every figure upstream gives for its 5624 column matches the 5624 tar examined
here: tar size 223,362,048; 3,490 files in the shared tree; `u-boot.bin` 142,576
(`Bootloader-1.4.1-gafa5248`); `kernelImage` 2,977,572
(`Linux-3.0.35-5.1.10-g3847f9f`); BT firmware 1,250,724; `vipImage.bin` 1,048,588
with application `5.5.6.1`; sizes of `opt/hmi`, `opt/vgw`, `opt/pwr_agent`,
`opt/audio_proc`, `opt/media`, `opt/bt`, `opt/diag`, `opt/sysupdate`,
`opt/carplay_App`, `libCarPlayAudio.so`, `AAP_Application`, `carlife_daemon`,
`aap_service`, `md_adapter`, `mdnsd`, `g_iap_ncm_audio.ko`; module vermagic
strings. Upstream's 5624 is the same package.

### Disagreement for the stock 5532

None of upstream's differences exists between stock 5532 and 5624. In particular
stock 5532 already contains everything upstream lists as present in 5624 and
missing from its "5532". Spot checks in the stock 5532 files:
`"Request stop due to Framing error"` in `aap_service`, `handleStandByMode` in
`AAP_Application`, `OnBTSetMailBoxCmd` in `opt/hmi`, `stdplus_debug_script.YFVE`
in `opt/sysupdate`, the production certificate names
`Volkswagen-2017-03-06-…` in `etc/aap_system_attributes.xml`, and
`insmod g_iap_ncm_audio.ko` in `opt/launch.sh`. The remaining items (the
`pwr_agent` call after `settimeofday`, the `audio_proc` CarPlay source mapping,
the `opt/diag` byte at `0x14cbc`, the `libaap_vdplayer.so` mutex, the CarPlay
audio sample rates) follow from the files being byte-identical and were not
re-derived individually.

Upstream treats `AP_VER=8.8.9.1` as the version of the 5624 build. For this pair
the label is not evidence of a newer build: the same binaries ship with
`AP_VER=5.9.9.9`. Upstream's findings remain valid as a description of the 5624
binaries and therefore of the stock 5532 binaries; only the pairing "5624 newer
than 5532" does not transfer.

## Reproduction

Work in an empty scratch directory; `A` and `B` are the two tars.

```sh
sha256sum "$A" "$B"
mkdir t5532 t5624
tar -xf "$A" -C t5532 --no-same-owner
tar -xf "$B" -C t5624 --no-same-owner
diff -rq t5532 t5624                      # only opt/stdplus.ini
diff <(tar -tf "$A" | sort) <(tar -tf "$B" | sort)
diff <(tar -tvf "$A") <(tar -tvf "$B")    # metadata and order
diff t5532/opt/stdplus.ini t5624/opt/stdplus.ini
file t5624/kernelImage
strings -a t5624/u-boot.bin | grep -E 'Bootloader|bootargs='
xxd -s 0xffff0 -l 16 t5624/vipImage.bin
xxd -s 0x3277e -l 4 t5624/vipImage.bin; xxd -s 0x326ee -l 2 t5624/vipImage.bin
xxd -s 0x15cbc -l 8 t5624/opt/media;    xxd -s 0x1cb90 -l 4 t5624/opt/media
xxd -s 0x11a2a0 -l 4 t5624/opt/hmi
```

Member types, modes, owners and mtimes were compared with Python `tarfile` over
both archives, and the raw 512-byte headers were walked once to count record
types (per member: type, size, mode, uid, user name, mtime, link target,
sha256 of content). The `[CODING]` readers were located with
`strings -a -t x` on `opt/sysupdate`, `opt/pwr_agent` and `opt/hmi` and decompiled
with Ghidra at the addresses given above.

## Not examined

- Upstream's 280B "5532" tar itself (not available locally); its properties are
  taken from upstream's document.
- The `opt/hmi` code that reads `CODINGS`, the sender of the coding message to
  `pwr_agent`, and the `sysupdate` code around `rm /pss1/stdplus.ini` and
  `cp /pss1/stdplus.ini /opt/`.
- Behaviour on hardware or in the emulator, including whether a unit accepts
  the 5624 package and what it displays as software version afterwards.
- The other packages on the firmware share (covered in
  [firmware-packages.md](firmware-packages.md)); whether an older package holds
  the unedited `feature_config.ini` of the 5532 build.
- Function-level decompilation of the identical binaries; with equal hashes no
  function comparison was needed.

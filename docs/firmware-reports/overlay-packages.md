# Overlay packages: "VariantConflictByPass" and "Korea font patch"

Report date: 2026-12-17. Static analysis of two small update packages and of the updater
(`opt/sysupdate` of firmware 5532, by disassembly). Nothing in this report was tested on a
head unit for this report; where the project has earlier test results they are cited.

## Summary

Both packages are not firmware releases. They use the update mechanism to run a shell
script on the unit and flash nothing: no kernel, boot loader, radio controller or
Bluetooth image.

- **VariantConflictByPass** replaces the installed `/opt/stdplus.ini` by a file with
  `AP_VER=5.5.9.9`. The updater refuses a package whose `AP_VER` equals the installed one;
  after this package any firmware can be installed again, including the one already on the
  unit. It does not defeat the brand/platform comparison, which uses other data.
- **Korea font patch** copies three font files into `/opt/gresfiles/`. Two of them are
  the stock VW fonts; the third replaces the Chinese font `FZHT_GB18030.ttf` by a Korean
  font (Yoon Gothic 740) under the same file name. The replacement has all Hangul
  syllables and **no Chinese characters**. The comment in its script speaks of Arabic
  support; the fonts contain no Arabic.

## Packages

| Package | Size (bytes) | MD5 | SHA-256 |
|---|---:|---|---|
| `std_plus_pss-6.5inch_VariantConflictByPass.tar` | 7,680 | `bedabf8b43173e51b76878d8006bec43` | `e555acaf7eb9935b9d19b756a5c29c4a4e3b07263cf51580c432b48c6b0b9710` |
| `std_plus_pss-6.5inch_Korea_font_patch.tar` | 8,612,864 | `c15cc34fa27e528a1d0adb003060f761` | `9d8c8b2888ab0726dfef971a9a4cdb859524ed43bb8653da0acc9547f3ff8a02` |

Both archives share a skeleton of 2017-02-25 to 2017-03-05 (empty `opt/` and `usr/`
directories, `script/after_app_update.sh` of 33 bytes that only prints a line); the Korea
package still has the `config.txt` of that date. The payload files were added later
(2019-05 and 2018-12 to 2021-01) with owner `0/0` and mode `0777`.

## Treatment of a small package by the updater

Confirmed in `opt/sysupdate` of 5532 (SHA-256
`9444c91c3ebc2837333b2366b9ceba5981efe6254221dd645ea6ba9b322d0982`; function names from
its own log strings, addresses are virtual addresses):

| Step | Function | Behaviour |
|---|---|---|
| Internal "entry" command (point in time not traced) | message handler `0x16df0` | Runs `mount -o remount,rw /` and `cp /pss1/stdplus.ini /opt/` (adjacent strings, with `UPDATE_INTERNAL_MSG_ENTRY_CMD cmd failed!`): the working copy of the label file, which `opt/pwr_agent` also uses, replaces `/opt/stdplus.ini` |
| 1 | `IsPackageValid` `0x147fc` | Extracts `opt/stdplus.ini` from the tar to `/sysupdate/system/` |
| 2 | `CompareVariety` `0x12934` | Package variant = `[Upgrade] PACK_TYPE` of the package. Unit variant = `BRAND`_`PLAT`[_`CANSPEED`] from section `[VIP]` of `/opt/stdplus.ini` (`VW_PQ`, `VW_PQ_HS`, `VW_MQB`, `SKODA_PQ`, `SKODA_MQB`); if that gives no known value, the installed `PACK_TYPE`. Unequal: result code 6. `PACK_TYPE=UPDATE_BT_ONLY` selects a Bluetooth-only mode |
| 3 | `0x11f70` | Compares installed and package `[Version] AP_VER`. A package value beginning with `0` is always accepted. Identical strings: result code 6. Any other difference, higher or lower, is accepted |
| 4 | `IsPackageValid` | Extracts `config.txt` and `script/` |
| 5 | `ParseConfigFile` `0x10fac` | Reads the five `*_update` flags and the `[file]` list. Failure: result code 4 |
| 6 | `SimpleVersionDiff` `0x10aa4` | For each requested component compares a label of the package with the installed label and **clears the flag when they are equal**: `UIMAGE_VER` for the kernel, `UBOOT_VER` for the boot loader, `BT_VER` (installed value from section `[VIP]`) for the Bluetooth firmware. In Bluetooth-only mode it requires differing `BT_VER` values and a match in `compatlist.ini`, otherwise logs "report the variant confi[ct]" and returns code 6 |
| 7 | `IsPackageValid` | Extracts only the images whose flag is still set (`vipImage.bin`, `kernelImage`, `u-boot.bin`, `bt_ac_firm`) |
| 8 | after restart, `HostAppUpdate` `0x1363c` | Runs `script/before_app_update.sh` from `/sysupdate/system/script/`, copies the directories of the `[file]` list (the binary uses `cp -r`) and deletes `/pss1/stdplus.ini`; `script/after_app_update.sh` also runs (exact order not traced) |
| Next start | `etc/rc.d/rcS` | Copies `/opt/stdplus.ini` to `/pss1/` when `/pss1/stdplus.ini` is missing |

For a package with all image flags `0`, steps 6 and 7 do nothing and step 8 is the whole
update: the script runs with the complete `script/` directory of the package available at
`/sysupdate/system/script/`, which is how both packages carry their payload.

Result code 6 is returned for three different conditions: unequal variant, identical
`AP_VER`, and the Bluetooth-only mismatch. `opt/sysupdate` contains the text
`Error: Variant conflict` among its screen messages.

**Hypothesis, not verified:** result code 6 is what the screen shows as "Variant
conflict"; the mapping from the code to the message was not traced. It agrees with the
wiki, which describes the error as appearing when the same firmware is installed again.

Not traced: whether the copy in step 8 removes files that are absent from the package.
The existence of these two packages, whose `opt/` holds one file or none, indicates that
it only adds and overwrites.

A consequence of step 6 beyond these two packages: the labels `UIMAGE_VER` and
`UBOOT_VER` are not only descriptive. A package whose label equals the installed one
does not get its kernel or boot loader flashed even with `kernel_update:1` or
`bootloader_update:1`. 5314 and 5532 both carry `uImage_5.1.6` although their kernel
images differ. Whether this leaves the old kernel in place when 5532 is installed over
5314 was not tested.

## VariantConflictByPass

### Members

| Member | Size | Date | Content |
|---|---:|---|---|
| `config.txt` | 107 | 2019-05-25 | `kernel_update:0`, `bootloader_update:0`, `vip_update:0`, `bt_update:0`, `middleware_update:1`, `[file]:[usr]`, `[file]:[opt]` |
| `opt/stdplus.ini` | 236 | 2019-05-25 | Label file, see below |
| `script/a` | 236 | 2019-05-25 | Byte-identical to `opt/stdplus.ini` |
| `script/before_app_update.sh` | 167 | 2019-05-24 | Prints a site name and "VariantConflictByPass", then `cp /sysupdate/system/script/a /opt/stdplus.ini` |
| `script/after_app_update.sh` | 33 | 2017-02-25 | Prints one line |
| `opt/`, `script/`, `usr/` | | 2017 | Directories; `usr/` is empty. `opt/` and `script/` have mode `0644` (no search permission) in the archive |

The label file:

| Key | Value | Remark |
|---|---|---|
| `AP_VER` | `5.5.9.9` | Not used by any held release |
| `CUSTM_PQ` / `CUSTM_MQB` | `VCPass` / `5314` | Shown as the software number afterwards |
| `UBOOT_VER` | `uboot_1.4.0` | Not used by any held release (they have `uboot_1.4.1`, 5624 `uboot_1.5.2`, Škoda 5606 `uboot_1.4.5`) |
| `UIMAGE_VER` | `uImage_5.1.6` | The label of 5314 and 5532 |
| `KERNL_VER` | `3.0.35` | |
| `BT_VER` | `C150` | Not used by any held release (C180, C210) |
| `VIPAP_VER` / `VIPBL_VER` | `5.4.6.6` / `2.0.3` | The values of 5314 |
| `PACK_TYPE` | `VW_PQ_PSS` | |
| `[CODING] BT`, `CODINGS` | `0`, `0` | |

The file is the 5314 label file with four values changed (`AP_VER`, `CUSTM_PQ`,
`UBOOT_VER`, `BT_VER`).

### Effect

Confirmed from the files and the updater steps above:

- The package itself must pass the checks: it is accepted by a unit of variant `VW_PQ`
  whose installed `AP_VER` is not `5.5.9.9`. It cannot be applied twice in a row.
- The script and the `[file]:[opt]` copy both put the same label file at
  `/opt/stdplus.ini`. The updater then deletes `/pss1/stdplus.ini`, and the next start
  recreates it from the new file.
- Afterwards the installed `AP_VER` is `5.5.9.9`, so the version comparison (step 3)
  accepts every held release, including the release that is installed. This is the
  check the package defeats, and it matches the wiki text "bypass the error Variant
  Conflict so the same firmware can be re-installed".
- No program is changed. The comparison itself stays in place; only its stored operand
  is replaced.

Consequences for the next installed package (from step 6; not tested):

- `UBOOT_VER=uboot_1.4.0` differs from every release, so the boot loader flag stays set.
- `UIMAGE_VER=uImage_5.1.6` equals the label of 5314 and 5532, so for these two the
  kernel flag is cleared and the kernel is not flashed. For a re-installation of the same
  release this changes nothing, since that kernel is already present.
- The new file has no `[VIP]` section, so the installed `BT_VER` reads as absent and a
  requested Bluetooth flash stays requested.

**Hypothesis, not verified:** the package does not help against a real variant mismatch
(a package of another `PACK_TYPE`, or a unit whose radio controller reports another brand
or platform). The unit variant comes from the `[VIP]` keys that `opt/pwr_agent` writes
into `/pss1/stdplus.ini` (the binary contains `PLAT`, `BRAND`, `CANSPEED` next to that
path), and the updater copies that file over `/opt/stdplus.ini` (table above).
When and whether `opt/pwr_agent` writes them was not traced.

The same result is obtained without this package by giving the firmware package itself
another `AP_VER`, which is what `tools/rcd330_patcher.py` does for every build.

## Korea font patch

### Members

| Member | Size | Date | Content |
|---|---:|---|---|
| `config.txt` | 94 | 2017-03-05 | All image flags `0`, `middleware_update:1`, `[file]:[usr]` only |
| `opt/stdplus.ini` | 56 | 2021-01-11 | `AP_VER=3.4.8.9`, `PACK_TYPE=VW_PQ_PSS`, nothing else |
| `script/before_app_update.sh` | 159 | 2018-12-08 | An author credit, the text "Change fonts to arabic support", then `cp /sysupdate/system/script/*ttf /opt/gresfiles/` |
| `script/after_app_update.sh` | 33 | 2017-02-25 | Prints one line |
| `script/FZHT_GB18030.ttf` | 8,323,380 | 2015-11-17 | Korean font, see below |
| `script/VWThesis MQB Light.ttf` | 146,696 | 2014-11-10 | Identical to the stock file |
| `script/VWThesis MQB Regular.ttf` | 134,088 | 2014-11-10 | Identical to the stock file |
| `opt/`, `script/`, `usr/` | | | Directories; `usr/` is empty |

Because `opt` is not in the `[file]` list, `opt/stdplus.ini` serves only the checks
(variant `VW_PQ`, a version that differs from every release) and is not installed. The
installed `AP_VER` stays as it was, so the package can be applied repeatedly and on any
release. The update consists of the one `cp` command.

### Fonts

| File | SHA-256 | Against stock (5314, 5518, 5532, 5614) |
|---|---|---|
| `VWThesis MQB Light.ttf` | `51cdf98bb52fdf8b693eb70e9db02d91add3044c9bf232dba6494a02989acd4f` | Identical |
| `VWThesis MQB Regular.ttf` | `108e46f96d8a37eac809f2e836d6a399c12e01da12a84880d2fb32105187e1fc` | Identical |
| `FZHT_GB18030.ttf` | `da900ef1a137181ba340b432491b40d0d75b7179b5e930333c7dddd3adac240f` | Different font under the same name |

Firmware 5516 is the exception among the stock packages: it ships other versions of all
three fonts (105,984 / 106,436 / 11,905,764 bytes), which this package would replace.

The two `FZHT_GB18030.ttf` files (name tables and character maps read with fontTools):

| Property | Stock (5532) | Korea font patch |
|---|---|---|
| Size (bytes) | 11,905,712 | 8,323,380 |
| Family / full name | `FZHei_GB18030-B01` (方正黑体_GB18030) | `Yoon Gothic 740` (윤고딕 740), PostScript name `YoonGothicPro740` |
| Vendor | Founder Corporation (`BDFZ`) | YoonDesign Inc. (`YDI`) |
| Version string | `1.01` | `Version 1.100; Build 20151118` |
| Glyphs / mapped characters | 28,555 / 28,522 | 14,021 / 14,101 |
| Basic Latin, Latin-1, Latin Extended-A | 95, 20, 8 | 95, 96, 128 |
| Greek, Cyrillic | 48, 66 | 50, 84 |
| Hangul syllables (U+AC00–D7A3) | 0 | 11,172 (all) |
| Hangul jamo, compatibility jamo | 0, 0 | 250, 94 |
| CJK unified ideographs (U+4E00–9FFF) | 20,902 | 0 |
| CJK extension A | 6,582 | 0 |
| Hiragana, Katakana | 87, 89 | 83, 88 |
| Bopomofo | 37 | 0 (U+3100–312F) |
| Arabic (U+0600–06FF and presentation forms) | 0 | 0 |
| Private use area | 25 | 986 |
| Embedding permission (`OS/2.fsType`) | 8 (editable) | 4 (preview and print) |

Notices in the Korean font: copyright "© 2012-2014 YoonDesign Inc. All rights reserved",
a statement that the font may not be reproduced, copied or distributed without written
permission of YoonDesign Inc., a licence address `http://www.YoonDesign.com/license`,
and a Korean description field saying the font software is for in-house use at
YoonDesign. The VWThesis files name "VWThesis MIB Regular/Light", copyright 2012
Cogneus Interface Design, Christoph Luchs. None of these fonts is redistributable with
this repository; the patcher takes them from the user's copy of the package.

### Effect

Confirmed from the files:

- After the package, text that falls to `FZHT_GB18030.ttf` is drawn with the Korean
  font: Hangul becomes available, and the wider Latin and Cyrillic coverage comes with it.
- The replacement holds no Chinese characters. Chinese text, and the kanji of Japanese
  text, lose their glyphs unless the UI finds them in another font. The two VWThesis
  fonts cover Latin, Greek and Cyrillic only (995 mapped characters in Regular).
- The "arabic support" text in the script does not describe this package. The script was
  apparently taken over from another font package.

**Hypothesis, not verified:** on a unit with this package Chinese titles show as missing
glyphs. This was not tested; the project's record so far is that Korean renders
correctly on the unit after the fonts are installed.

### Use by the patcher of this repository

`tools/rcd330_patcher.py --font <Korea_font_patch.tar>` reads every `*.ttf` member of the
package and either writes them to `opt/gresfiles/` of a full package or, for a minimal
package, ships them in `script/` with the same `cp` line. `docs/reproducing.md` records
the package by size and SHA-256 and names the three fonts. Verified here: the hash and
the member names match. Additions to what is recorded:

- Two of the three files are identical to the fonts already present in 5532, so on a
  5532 base the option changes one file, `opt/gresfiles/FZHT_GB18030.ttf`.
- The option replaces Chinese coverage by Korean coverage; it does not add Korean to the
  existing coverage. The tag `KRfont` describes it correctly; "CJK font" does not.
- The package's own `config.txt` lists `[file]:[usr]` with an empty `usr/`, a shape
  without `[file]:[opt]`; the patcher's minimal packages always include `opt`.

## Assessment

| Package | Interest |
|---|---|
| VariantConflictByPass | For re-installing the firmware that is already on a unit, or returning to a release whose `AP_VER` is installed. Unnecessary for packages built with this repository's patcher, which get their own `AP_VER`. Side effects: the unit shows `VCPass` as software number until the next full package, and the kernel flash of a following 5314 or 5532 is skipped |
| Korea font patch | For Korean text in media titles and phone book. Costs Chinese coverage. Contains a commercial font |

## Not examined

- Behaviour of either package on a unit in this investigation.
- The mapping of updater result codes to screen messages.
- Whether the directory copy of the update removes files; the `rm -R` and `/opt/*`
  strings in `opt/sysupdate` were not traced.
- When `opt/pwr_agent` writes the `[VIP]` keys and the content of `compatlist.ini`
  (no held package contains one).
- The updaters of other releases beyond the presence of the same strings.
- Which font the UI uses for which script, and its fallback order.
- The private use area glyphs of the Korean font.

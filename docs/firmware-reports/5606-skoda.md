# Firmware 5606 (Škoda, "DE CV"): a November 2016 vendor build with a community German overlay

Report date: 2026-12-17. Static analysis of the update package and comparison with the
VW packages 5314, 5516 and 5532; nothing in this report was tested on a head unit.

## Summary

The package distributed as **Škoda 5606 DE CV** consists of two layers:

- A vendor build made on 2016-11-07/08 from the same source tree as the VW releases. By
  every embedded version string it lies **between 5314 (2016-08) and 5516 (2017-02)**:
  newer CarPlay and Android Auto components than 5314, older ones than 5516, the kernel
  of 5314, and a radio controller image (`vipImage.bin`) of its own. It is a sibling
  branch (project `GP`, Škoda graphics), not an ancestor or descendant of a VW release:
  its UI binary has every function added between 5314 and 5516 that is not specific to
  the rest-of-world variant, and lacks the rest-of-world functions that both 5314 and
  5516 have.
- A community layer added between 2016-11-23 and 2019-08-01: a Bluetooth update (program,
  phone book library, module firmware C210), an edited `opt/feature_config.ini`, German
  text written over the Brazilian Portuguese text inside `opt/hmi`, one replaced
  language-menu image, an added `rm -rf /opt/gresfiles/*` in the update script, and a
  touched `opt/stdplus.ini`. Twelve archive members carry a different owner and mode
  `0777` and mark this layer.

The package has no fix that the later VW releases lack. Its value is the Škoda
appearance and, as the only held sample of the `GP` branch, as a reference for lineage
and reverse engineering.

## Package

| Package | Size (bytes) | MD5 | SHA-256 |
|---|---:|---|---|
| `std_plus_pss-6.5inch_5606_SKODA_DE_CV.tar` | 202,796,032 | `8bbd67b3398a0563d74bb9a8fb124d82` | `2a7d410eb3c1741d5de8c72e36a763d3dac117bc6b1fd7daa5d3d33f0dd82645` |

3,487 members: 3,230 regular files, 176 symbolic links, 81 directories.

`opt/stdplus.ini` (CRLF line ends, as in the VW packages):

| Key | Value | Remark |
|---|---|---|
| `AP_VER` | `7.1.2.2` | Package version compared by the updater |
| `CUSTM_PQ` / `CUSTM_MQB` | `5606` / `V7071` | Displayed software number |
| `UBOOT_VER` | `uboot_1.4.5` | Label; `u-boot.bin` is the same file as in all VW packages |
| `UIMAGE_VER` | `uImage_7.1.2` | Label; the kernel is the 5314 kernel (`Linux-3.0.35-5.1.6-g6498a9a`) |
| `KERNL_VER` | `3.1.15` | Label; the kernel reports 3.0.35 |
| `BT_VER` | `C210` | Matches the bundled module firmware |
| `VIPAP_VER` / `VIPBL_VER` | `7.1.1.0` / `3.0.1` | Label; the image trailer reads 6.5.5.1 (see below) |
| `PACK_TYPE` | `VW_PQ_PSS` | The same variant identifier as the VW PQ packages |
| `[CODING] BT`, `CODINGS` | `0`, `0` | |

`config.txt` requests every component: `kernel_update:1`, `bootloader_update:1`,
`vip_update:1`, `bt_update:1`, `middleware_update:1`, and the directories `opt`, `etc`,
`usr`, `mirrorlink`, `lib/firmware`. It is identical to the 5516 and 5532 file.

Components:

| Member | Size | MD5 | Relation to VW packages |
|---|---:|---|---|
| `u-boot.bin` | 142,576 | `8eeb8ff5300bfbecacb1d0b9f22246ae` | Identical in all packages |
| `kernelImage` | 2,977,544 | `f520972cfe429118c5c6c580c1acc6b0` | Identical to 5314 and 5515 V2 |
| `vipImage.bin` | 1,048,588 | `cb756d4e07652bf0ef3d52e9bbbc3f39` | Unique |
| `bt_ac_firm/20161124_UGZZC-X501A_C210_bt_ac_firm.bin` | 1,250,724 | `3de5270ab5b0d94d66e32b3bbaec6c05` | Identical to 5516 and later |
| `opt/hmi` | 10,282,460 | `417748f3b7bd3a8e6f95aecd3dc1d30c` | Unique |
| `opt/sysupdate` | 716,016 | `61c09902bc11834c0db1ecf6b0656f7a` | Unique |

## Position in the lineage

Comparison by subsystem (member counts: identical / different / only in 5606 / only in the
other package):

| Area | Against 5314 | Against 5516 |
|---|---|---|
| `opt/gresfiles` (UI images, fonts, start screens) | 532 / 1,117 / 990 / 1,130 | 538 / 1,049 / 1,052 / 1,181 |
| `opt/data` (updater screens, CarPlay icons) | 6 / 36 / 7 / 44 | 6 / 36 / 7 / 44 |
| Programs and scripts directly under `opt/` | 36 / 24 / 0 / 0 | 37 / 23 / 0 / 0 |
| `opt/AndroidAuto` | 7 / 9 / 0 / 0 | 7 / 9 / 0 / 0 |
| `opt/lib` | 31 / 17 / 0 / 0 | 33 / 15 / 0 / 0 |
| `opt/config` (three `.conf` files plus one) | 4 / 0 / 0 / 0 | 1 / 3 / 0 / 0 |
| `usr/lib`, `usr/bin` | 438 / 4 / 0 / 0 | 440 / 2 / 0 / 0 |
| `lib`, `etc/rc.d`, `var`, `mirrorlink` | all identical | all identical |
| `usr/share`, `usr/local`, `etc/udev`, `etc/hotplug`, `etc/iproute2` | absent in 5606 (present in 5314) | absent in 5606 (present in 5516) |

Nearly all of the 1,100 changed and 1,000 one-sided members are images in
`opt/gresfiles`. Outside the graphics and the update-screen set in `opt/data`, about 60
files differ from either VW neighbour.

Files identical to 5314 but changed in 5516: `kernelImage`, `etc/asound.conf`,
`opt/cdc_ncm.ko`, `opt/usbnet.ko`, the three `opt/config/*.conf`
files (`ENABLE=1`; 5516 has `ENABLE=0`). Files identical to 5516 but changed against
5314: the Bluetooth module firmware, `opt/diag_eol`, `opt/mdnsd`, `opt/net_windows.sh`,
`opt/lib/mirrorlink/libaupnp.so`, `opt/lib/mirrorlink/libmlc_iface.so`,
`usr/lib/liballgoapedec.so` and its GStreamer plugin. The build therefore shares
unchanged components with both neighbours, which a release positioned between them in
time would.

Direction: 5314 → (source state of 2016-11, built as 5606 for the `GP` project) → 5516.
The 5606 package is not the parent of 5516: 5516 contains rest-of-world functions absent
from 5606 that 5314 already had (table "UI binary" below).

## Dating evidence

| Evidence | 5314 | 5606 | 5516 | Strength |
|---|---|---|---|---|
| Kernel image header time and name | 2016-09-23 07:15:17, `5.1.6-g6498a9a` | same file | 2017-03-14 09:22:29, `5.1.10-g3847f9f` | Strong (compiled in) |
| CarPlay iAP2 revision string | `CP_IAP2_R2-56-g882b` | `CP_IAP2_R3` | `CP_IAP2_R4-3-geacb` | Strong |
| CarPlay plug-in revision string | `CP_PLUGIN_R11_R2-69-g4811_STDPLUS_R5` | `CP_PLUGIN_R11_R4_STDPLUS_R5` | `CP_PLUGIN_R11_R4-4-g7fc38_STDPLUS_R5` | Strong |
| CarPlay source directory in path strings | none found | `carplay_std_R5_CD30_Sept30` | `carplay_std_R5_CD32_Nov11` | Strong |
| Android Auto SDK string | none found | `AAP_VERSION_5.2.2`, `AAP_RELEASE_DATE_24/8/16` | `AAP_VERSION_5.2.3`, `AAP_RELEASE_DATE_25/10/16` | Strong |
| `opt/g_iap_ncm_eap.ko` vermagic | `3.0.35-unknown-g24a0fea-dirty` | `3.0.35-5.1.6-g6498a9a-dirty` | `3.0.35-5.1.7-ga2ebc23` | Strong |
| Build job in `opt/md_adapter` debug paths | `STDPLUS_6.5INCH_HOST_SUCCESS` | `STDPLUS_6.5INCH_HOST_SUCCESS` | `STDPLUS_6.5INCH_HOST_SOP2_GP_Generate` | Medium |
| Phone book library source path in `opt/lib/bt/libcidb_sdk.so` | `PhoneBook_Rel_1.0.23` | `PhoneBook_Rel_1.0.23` | other tree, with Russian indexing | Medium |
| `vipImage.bin` version trailer (last 4 bytes before the checksum) | `05 04 06 06` | `06 05 05 01` | `05 05 06 01` | Medium (separate numbering for Škoda) |
| `vipImage.bin` first 64 KiB (boot stages) | 26,570 bytes differ from 5516 | identical to 5516 | reference | Medium |
| Qt slot names in `opt/hmi` matching `On…/Sig…/Slot…` | 990 | 1,022 | 1,037 | Medium |
| Most common member date | 2016-08-25 | 2016-11-07 (3,003 members), 2016-11-08 (177) | 2017-02-09 | Weak alone; agrees with the rows above |

No `__DATE__`/`__TIME__` compile stamps were found in the programs of any of the three
packages.

## Differences by subsystem

### Brand resources

Confirmed:

- All 11 `opt/gresfiles/Startscreen_*.png` files and the 13 files in
  `opt/gresfiles/Startscreens_ASIA/` are one and the same 800×480 PNG (MD5
  `adeb9b33189c02fb6b8deac5bc428a5f`), a Škoda logo with the text "Welcome to ŠKODA".
  The VW packages hold a different picture per model name under the same file names
  (5516 has no start screen files at all).
- `opt/gresfiles` has 2,626 entries (5516: 2,768), 80.1 MB (5516: 90.7 MB). Only 538
  image files are identical with 5516; these are mostly vehicle pictures (`img_car_*`,
  395 files) and climate pictures. Buttons, menus, media, phone, system and "off" screens
  differ or have other names.
- `opt/data/sysupdate_source` (graphics of the update screen) has 45 files against 82 in
  5516, with its own font subsets (`VWThesis MQB Light.ttf` 23,452 bytes).
- `opt/data/carplay` holds both `Skoda_Carplay_oemIcon_V1.png` and
  `VW_CarPlay_oemIcon_V1.png`; both are identical to the 5314 files. The VW packages
  therefore also carry the Škoda icon.
- Fonts in `opt/gresfiles`: `VWThesis MQB Light.ttf` and `VWThesis MQB Regular.ttf` are
  identical to 5314 and 5532. `FZHT_GB18030.ttf` has the 5314 size and differs from the
  5314 file in five bytes: the `head` table modification time (2016-03-16 16:15:12
  against 16:14:36) and the resulting checksums. It is the same font saved 36 seconds
  later, not an edited one.

Not examined: the pixel content of the `_ovg.bin` images (colours, logos).

### UI binary (`opt/hmi`)

Confirmed by string comparison:

| Property | 5314 | 5606 | 5516 |
|---|---|---|---|
| Size (bytes) | 9,391,476 | 10,282,460 | 9,828,268 |
| Source file names (`*.cpp`) in strings | 323 | 325 | 333 |
| Brand identifiers | `VWAG_VOLKSWAGEN` | `VWAG_VOLKSWAGEN` and `VWAG_SKODA`; `SKODA` next to `Volkswagen` at the Android Auto vehicle-make code; `Skoda PQ`, `Skoda MQB` at the CarPlay version code | `VWAG_VOLKSWAGEN` |
| Web address string | none | `http://go.skoda.eu/connectivit…` | `http://www.skoda.com.cn/apps/index.html` |
| Model strings | `MIB2G.STDPLUSGP.`, `MIBG_GP_22_17_M9` | same plus `MIB2G Standard Plus GP` | as 5606 |
| `App-Connect` and `SmartLink` | both present | both present | both present |

- 45 slot names are in 5606 and 5516 but not in 5314, for example `OnBtnBaiduCarlife`,
  `OnCarPlayCallEndTimerOut`, `OnAAusbResetTimeout`, `OnMlinkFastPlay`,
  `SigNaviCarplayNotify`, `OnShowSubspeller`, `OnForceShowCarSetupPage`.
- 13 slot names are in 5314 and 5516 but not in 5606: `OnBtnLangChineseClicked`,
  `OnBtnLangMEXICOClicked`, `OnBtnLangRUSSISCHClicked`, `OnBtnAddLanItem_BR/MEX/RUClicked`,
  `OnBtnMultiKeyPadLanClicked`, `OnMailboxClicked`, `OnBtnSummerTimeClicked`,
  `OnBtnSteeringHeaterClicked`, `OnBtnWindowHeaterClicked`, `OnKeyOneBtnLongPress`,
  `OnToggleBtnClicked`. The source files of the safe-code pages
  (`vsystemsafecodeinputpage.cpp` and three pop-ups), `vsystemsetup_AddSpellerLanpage.cpp`
  and `vphonecallextpop.cpp` are likewise absent. The language menu of 5606 has slots for
  English and "BRAZIL" only.
- No slot name and no source file name of 5606 is missing from 5516.

Conclusion: the UI of 5606 is the common code at a state later than 5314 and earlier than
5516, built without the functions of the rest-of-world variant and with a brand selection
that includes Škoda.

**Hypothesis, not verified:** the brand shown at run time is selected from what the radio
controller reports (the part number table in `vipImage.bin` holds VW and Škoda numbers),
not by the package alone. The selecting code was not traced.

### App-Connect components

| Component | State in 5606 |
|---|---|
| CarPlay (`opt/carplayd`, `opt/carplay_App`, `opt/iap2d`, `opt/mfid`, `opt/lib/libCarPlay*.so`, `libAirPlay*.so`) | Present; revision between 5314 and 5516 (table above). `etc/asound.conf` is the 5314 file and defines `pcm.carplay` only; the additional CarPlay PCM devices of 5516 are absent |
| Android Auto (`opt/AndroidAuto`) | Present, SDK 5.2.2. `etc/aap_system_attributes.xml` lists the video resolutions 1920x1080, 1280x720 and 800x480 in this order with `decoder_additional_depth` 6, exactly as 5314 (the file differs from 5314's only by two removed version lines). 5516 lists 800x480 only, depth 2, and VW vendor extension names in place of the SDK example |
| CarLife (`opt/carlife_daemon`, `opt/start_carlife.sh`) | Present; `CARLIFE_ATTR=TRUE` in `opt/feature_config.ini` (VW packages: `INVALID`) |
| MirrorLink (`mirrorlink/`, `opt/lib/mirrorlink`) | Present; libraries identical to 5516 |
| USB gadget module | `opt/launch.sh` loads `g_iap_ncm_eap.ko` (5314 and 5516 load `g_iap_ncm_audio.ko`) and runs two `memtool` register writes that 5516 has commented out |

The Android Auto certificate and key files under `etc/` are the SDK development set
(`etc/aap_dev_*`), as in 5314; they were not opened.

### Bluetooth

- `opt/bt` (670,404 bytes) and `opt/lib/bt/libcidb_sdk.so` are unique to this package,
  dated 2016-11-23/24, two weeks after the rest of the build. The phone book library
  still comes from the `PhoneBook_Rel_1.0.23` tree of 5314; the Russian name indexing of
  5516 is absent.
- The module firmware is the C210 file of 5516 and later, and `bt_update:1` flashes it.
- A second, different copy `opt/libcidb_sdk.so` (234,493 bytes) from the main build
  remains in the package.

### Radio controller image (`vipImage.bin`)

- Same size as all others (1,048,588 bytes). 308,679 bytes differ from the 5516/5532
  image and 337,527 from the 5314 image; the first 64 KiB are identical to 5516/5532.
- Version bytes at offset `0xFFFFC`: `06 05 05 01`. The label `VIPAP_VER=7.1.1.0` in
  `opt/stdplus.ini` does not match them (in 5314 label and bytes agree: 5.4.6.6).
- Part number strings: the same 15 as in 5314 (`6RD035187`, `6RD035187A`, `6RD035187B`,
  `5JF035187`, `5JF035187A`, `5JK035187`, `5LD035187`, `6VD035187`, `16D035187`,
  `3VD035280`, `5ED035280`, `5ED035280A`, `5GD035280`, `5GG035280`, `5TD035280`). The
  5516/5532 image adds `5G0035280A/B/C` and `6RF035187C/D/E`.
- The differences in tuner and audio code were not analysed here.

### Updater, power and other services

- `opt/sysupdate` is 12 KB smaller than the VW ones because it embeds the smaller Škoda
  update-screen set. It contains the same variant identifiers as the VW updaters
  (`VW_PQ_PSS`, `VW_PQ_PSS_HS`, `VW_MQB_PSS`, `SKODA_PQ_PSS`, `SKODA_MQB_PSS`,
  `UPDATE_BT_ONLY`).
- `opt/pwr_agent`, `opt/pss`, `opt/connect_mgr`, `opt/audio_proc`, `opt/media`,
  `opt/exlap`, `opt/md_adapter`, `usr/lib/librace_iface.so` each differ from both
  neighbours and lie between them in size. No per-function comparison was made.
- `opt/feature_config.ini`: `PROJECT=GP` (VW: `ROW`), `BRAND=VW`, `SUBPROJECT=NONE`
  (a key that otherwise appears first in 5532), `CARLIFE_ATTR=TRUE`. This file belongs to
  the community layer (next section), so its values cannot be attributed to the vendor.

## Signs of repacking and modification

Confirmed:

- Archive ownership separates two groups. 3,475 members belong to one named build
  account with ordinary modes. Twelve members have owner `0/0` and mode `0777`:

| Member | Date in archive | Finding |
|---|---|---|
| `opt/hmi` | 2019-08-01 | German text in place of Brazilian Portuguese (below) |
| `opt/gresfiles/img_system_setup_language_select_main_list_item_chinese_checkbox_n_ovg.bin` | 2019-07-08 | 461 bytes; the neighbouring `english` item is 674 bytes and dated 2016-11-07. Replaced language-menu image |
| `script/before_app_update.sh` | 2019-06-02 | Line 3 added: `rm -rf /opt/gresfiles/*`. Otherwise the 5314 script. Byte-identical to the script of 5518 CV v4.2 |
| `bt_ac_firm/` and its `.bin` | 2016-11-23, 2018-06-12 | Module firmware identical to the 5516 file |
| `opt/bt`, `opt/lib/bt/`, `opt/lib/bt/libcidb_sdk.so` | 2016-11-23 | Bluetooth update |
| `opt/feature_config.ini` | 2018-01-18 | See above |
| `opt/stdplus.ini` | 2016-11-07 | Date kept, owner and mode changed |
| `opt/gresfiles/VWThesis MQB Light.ttf`, `… Regular.ttf` | 2014-11-10 | Content identical to the VW stock fonts |

- German translation: `opt/hmi` contains `Deutsch (DE)` at file offset `0x37BD7F`, in
  the language-name position where 5314 and 5516 have `Português (BR)`, padded with two
  spaces to the old length. German strings sit in the Portuguese positions of the string
  table, and where a German string is shorter the tail of the Portuguese one remains
  visible in a plain string dump (`Einstellungen Telefonfone`, `Einstellungen Systemtema`).
  The slot `OnBtnLangBRAZILClicked` is unchanged. No font was altered for the translation.
- `script/system` is absent and the update script has no boot-logo line, as the wiki
  describes for "CV" packages.

**Hypothesis, not verified:**

- The vendor package had `PACK_TYPE=SKODA_PQ_PSS` and Škoda-specific values in
  `opt/feature_config.ini`, and the community layer changed them to the VW values so that
  the package installs on VW-coded units. Basis: the updater knows a separate
  `SKODA_PQ_PSS` variant, and both files are in the touched group. The vendor original is
  not held, so this cannot be decided.
- The added `rm -rf /opt/gresfiles/*` removes the images of the previously installed
  brand, which the updater would otherwise leave in place because it only adds and
  overwrites files.
- The replaced `chinese` list image shows a German label, and German is selected through
  the menu entry that originally selected Chinese or Portuguese. Which entry it is was not
  determined.

## Installation across brands

Confirmed in `opt/sysupdate` of 5532 (disassembly; the same strings are present in the
updaters of 5314, 5516 and 5606):

- The package variant is the `PACK_TYPE` of the package. The unit variant is built from
  the keys `BRAND`, `PLAT` and `CANSPEED` in section `[VIP]` of the installed
  `/opt/stdplus.ini` (`VW_PQ`, `VW_PQ_HS`, `VW_MQB`, `SKODA_PQ`, `SKODA_MQB`); when that
  gives no known value, the installed `PACK_TYPE` is used. `opt/pwr_agent` contains the
  same three key names next to `/pss1/stdplus.ini` and a log text
  `Plat: %d, Brand: %d, Vehicle: %d, PartNum: %d.`
- Unequal variants end the check with result code 6, the same code as an unchanged
  `AP_VER`. Details are in [overlay-packages.md](overlay-packages.md).
- No other brand check was found in `config.txt` or the scripts.

Consequences from the files:

- This package declares `VW_PQ_PSS`, so the updater of a unit whose variant is `VW_PQ`
  accepts it like any VW package. It then flashes the 2016 kernel, its own radio
  controller image and the Škoda graphics.
- A VW package (`VW_PQ_PSS`) is accepted by a unit running this firmware under the same
  condition.
- **Hypothesis, not verified:** on a unit whose radio controller reports the Škoda brand,
  the unit variant is `SKODA_PQ` and both this package and the VW packages are refused
  with "Variant conflict". Whether such units exist with this hardware, and what
  `opt/pwr_agent` writes on them, was not examined.
- The radio controller image of 5606 lacks the six part numbers added in 5516
  (`5G0035280A/B/C`, `6RF035187C/D/E`). The effect on a unit with one of these numbers
  was not examined.

## Published claims checked

| Claim | Finding |
|---|---|
| Škoda firmware 5606 (r/RCD_330 wiki) | Confirmed as to content: Škoda start screen, `VWAG_SKODA` identifiers, label 5606. The label values `uboot_1.4.5`, `uImage_7.1.2`, `3.1.15`, `VIPAP 7.1.1.0` do not describe the bundled components |
| "DE": German by replacement of an existing language | Confirmed: German text overwrites the Brazilian Portuguese text in `opt/hmi` |
| "CV": clean version | Consistent: no `script/system`, no boot-logo line, graphics directory wiped before the update. Absence of a watermark in the images was not checked |
| "Bluetooth" note for this package | Consistent with the separate Bluetooth update of 2016-11-23/24 and module firmware C210. What it fixes is not determinable from the files |
| An Android Auto 480p resolution fix exists "for Skoda FW" | This package does not contain such a fix: it advertises 1920x1080 and 1280x720 before 800x480, as 5314 does. 5516 and later VW packages advertise 800x480 only |

## Comparison with the upstream documentation

The upstream reverse-engineering project (dmaniaa/rcd330-fw, `docs/diff-5624-vs-5606.md`)
describes a package of the same file name and size (202,796,032 bytes) and gives no hash.
The following of its statements were checked against the files and identify the package
as the same one:

| Upstream statement | Check |
|---|---|
| `opt/hmi` 10,282,460 bytes, `Deutsch (DE)` at file offset `0x37bd7f` | Confirmed |
| `vipImage.bin`: 308,679 bytes differ from 5624, all at or above `0x10000` | Confirmed (5624 image = 5532 image) |
| Version bytes `06 05 05 01` at `0xffffc` | Confirmed |
| `opt/md_adapter` build path `STDPLUS_6.5INCH_HOST_SUCCESS` | Confirmed; 5314 has the same job name |
| CarPlay `carplay_std_R5_CD30_Sept30`, `CP_IAP2_R3`; Android Auto `AAP_VERSION_5.2.2` | Confirmed |
| `launch.sh` loads `g_iap_ncm_eap.ko` and runs two `memtool` writes; `ENABLE=1` in three `.conf` files | Confirmed |
| Five late-dated files form the community layer | Extended: twelve members carry the foreign owner and mode, including `opt/bt`, the phone book library, `opt/stdplus.ini` and two fonts |
| `feature_config.ini` (`PROJECT=GP`, `BRAND=VW`) proves an official `GP` build | Values confirmed; the file is part of the community layer, so it is weak evidence. The `GP` model strings in `opt/hmi` support the conclusion independently |
| Part number table grows from 13 to 19 entries in 5624 | The six added numbers are confirmed; a string search finds 15 and 21 number strings, so the absolute counts were not reproduced |
| The Škoda build replaces "App-Connect" by "SmartLink" branding | Not reproduced as a difference: both strings are adjacent in the string table of every examined `opt/hmi`, VW ones included |

## Assessment

| Reader | Interest |
|---|---|
| Owner of a VW unit wanting fixes or features | None. Every program is older than in 5516 and later; the rest-of-world functions (additional languages, safe code, summer time) are missing; the kernel is the 2016 one |
| Owner wanting the Škoda appearance or German menus | The only held package that provides them. German costs Brazilian Portuguese |
| Base for the patches of this repository | Unsuitable: all patched files differ from 5532 |
| Lineage and reverse engineering | Useful: the only sample of the `GP` branch and of a build between 5314 and 5516; its UI binary shows which functions are variant-specific; it documents the multi-brand design (both brands in one source, variant identifiers in the updater) |

## Not examined

- Behaviour on a unit, including installation on VW or Škoda hardware.
- The unmodified vendor package 5606; all statements about the community layer rest on
  archive metadata, dates and comparison with VW packages.
- Pixel content of the `_ovg.bin` images.
- Code differences in `vipImage.bin`, `opt/bt`, `opt/audio_proc`, `opt/media`,
  `opt/pwr_agent` and the other services beyond strings and sizes.
- The code that selects the brand at run time.
- Certificate and key files under `etc/`.

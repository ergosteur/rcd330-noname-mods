# Firmware package inventory

Catalog of the RCD330 "Noname" firmware update packages on hand, with
per-component analysis of what actually differs between them.

**Source:** `<firmware dir>/` (NAS). The raw tars are
**not** committed to this repo (see `.gitignore`); this doc is the durable record.

> ⚠️ **These are community/reseller repacks, not pristine VW factory releases.**
> At least one package (`VariantConflictByPass`) is explicitly stamped
> `RCD330Plus.com` and is a pure version-string spoof. The human-readable version
> numbers in `opt/stdplus.ini` are **not reliable** — they are hand-edited and
> frequently disagree with what the actual binaries are (proven by checksum
> below: e.g. `5515` claims a newer kernel/uImage than `5314` but ships the
> byte-identical kernel). **Trust the binary checksums and embedded build dates,
> not the `stdplus.ini` version fields.**

All packages are `PACK_TYPE=VW_PQ_PSS` — i.e. the **PQ** platform (pre-MQB: Golf
**Mk5/Mk6**-era vehicles; MQB is Mk7+), 6.5-inch, "std_plus" / PSS variant. (The
RCD330 is sold as a retrofit for PQ-era cars; its own coding uses the PQ 0..6
coding-byte scheme, not the MQB 7..24 scheme — see `findings.md`.)

---

## Headline comparison

| Package (tar) | `CUSTM` build | Pkg date¹ | Kernel build | BT fw rev | `stdplus` AP_VER | Notes |
|---|---|---|---|---|---|---|
| `...1014_5314_VW_PQ_GP` | **5314** | 2018-04-09 | 2016-09-23 | **C180** | 5.4.6.6 | Oldest core; only one with C180 BT fw |
| `...180515_5515_v2` | **5515** | 2018-12-04 | 2016-09-23 | C210 | 5.6.7.8 | = 5314 core + newer BT fw + edited version strings |
| `...5516_pq` | **5516** | 2019-01-05 | 2017-03-14 | C210 | 5.7.5.3 | First build on the newer core (gen 2) |
| `...5518_...CV_v4.2` | **5518** | 2019-06-27 | 2017-03-14 | C210 | 7.5.0.3 | Wipes `/opt/gresfiles/*` on update (UI asset reset) |
| `...5532_VW_PQ_ROW` | **5532** | 2019-10-27 | 2017-03-14 | C210 | 5.9.9.9 | **Newest mainline build**; only one with `SUBPROJECT=NONE` in older line |
| `...auto210_VW_PQ_GP` | **Y510** | 2017-12-10 | 2017-03-14 | C210 | 5.5.6.6 | Odd one out — all features OFF except EXLAP (see below) |
| `...VariantConflictByPass` | VCPass | 2019-05-25 | — | — | 5.5.9.9 | **Not a firmware** — a version-string spoof hack (see below) |

¹ *Pkg date* = newest file mtime inside the tar (when it was packaged). Kernel build
date = the uImage header timestamp (when the kernel itself was compiled). The tar
files' own mtimes on the NAS (mostly 2019-07-31, 5532 is 2022-04-24) are just
copy/download dates and are not meaningful.

---

## Component checksum matrix

MD5 (first 12 hex) of each major binary, across the six full packages. This cuts
through the unreliable version strings and shows the true lineage.

| Component | 5314 | 5515 | 5516 | 5518 | 5532 | auto210 |
|---|---|---|---|---|---|---|
| `u-boot.bin` | `8eeb…` | `8eeb…` | `8eeb…` | `8eeb…` | `8eeb…` | `8eeb…` |
| `kernelImage` | `f520…` | `f520…` | `8184…` | `8184…` | `8184…` | `8184…` |
| `vipImage.bin` | `6dca…` | `6dca…` | `6ab4…` | `6ab4…` | `6ab4…` | `6ab4…` |
| `opt/pss` | `fbb6…` | `fbb6…` | `76d4…` | `76d4…` | `76d4…` | `76d4…` |
| `opt/hmi` | `a89d…` | `a89d…` | `8a26…` | `596e…` | `85ee…` | `8d4b…` |
| `bt_ac_firm` | `be66…` (C180) | `3de5…` (C210) | `3de5…` | `3de5…` | `3de5…` | `3de5…` |

### Reading of the matrix

- **`u-boot.bin` never actually changes** — byte-identical in all six, even though
  every `config.txt` sets `bootloader_update:1`. The bootloader flash is a no-op.
- **There are exactly two "core generations":**
  - **Gen 1** (kernel `f520…` built 2016-09-23, vip `6dca…`, pss `fbb6…`): **5314, 5515**
  - **Gen 2** (kernel `8184…` built 2017-03-14, vip `6ab4…`, pss `76d4…`): **5516, 5518, 5532, auto210**
- **`opt/hmi` (the Qt UI/application) is where per-build changes live.** Gen 1's two
  packages share one HMI; each Gen 2 package has its own distinct HMI. So the
  "newer" 55xx releases are overwhelmingly **UI/app-layer updates on a frozen
  2017 kernel + VIP + PSS base.**
- **`5515` is essentially `5314` repackaged:** identical kernel, VIP, PSS **and HMI**
  — the only real binary change is the BT firmware (C180→C210). Its `stdplus.ini`
  nonetheless advertises a higher `AP_VER` (5.6.7.8 vs 5.4.6.6) and a newer
  `UIMAGE_VER` (5.2.0 vs 5.1.6) that **do not correspond to any actual binary
  difference** — a clear example of hand-edited version strings.
- **BT firmware:** only `5314` carries the older **C180** (`20160708_UGZZC-X501A_C180`).
  All others ship identical **C210** (`20161124_UGZZC-X501A_C210`). Confirmed a
  pure Bluetooth-stack MCU image (L2CAP/RFCOMM/OBEX/A2DP), unrelated to the tuner
  — see `findings.md`.
- **VIP** (`vipImage.bin`, the Renesas RH850 MCU — which **also does AM/FM tuner
  DSP control**, see `findings.md`; dataflash tag `RH850_dataflash_V1.3`): multiple
  binary variants (see the VIP matrix below), with embedded version strings
  identical across several distinct binaries — so, again, trust the checksum.

---

## `NEW_UNTESTED/` additions (4 more packages) + VIP identity

Four more tars added later, under `NEW_UNTESTED/` — the key reason: they include
the exact builds the **dmaniaa/rcd330-fw** RE project decompiled (`5624` VW,
`5606` Škoda), so its VIP/HMI addresses can be reused directly.

| Package | `CUSTM` | `PROJECT` | `stdplus` AP_VER | Kernel gen | `vipImage` md5 | `opt/hmi` md5 |
|---|---|---|---|---|---|---|
| `...5606_SKODA_DE_CV` | 5606 | GP (Škoda) | 7.1.2.2 | **Gen 1** (2016) | `cb75…` | `4177…` |
| `...5614_VW_PQ_ROW_CarPlayCallSoundFixed` | 5614 | ROW | 7.4.0.3 | Gen 2 (2017) | `5161…` | `8a26…` |
| `...DE_5614_VW_PQ_ROW` | 5614 | ROW | 7.4.1.1 | Gen 2 | `5161…` | `8828…` |
| `...5624_VW_PQ_ROW` | 5624 | ROW | 8.8.9.1 | Gen 2 | **`6ab4…`** | **`85ee…`** |

### 🔑 The linchpin: the `5532` VIP == `5624` VIP == dmaniaa's decompiled target

`5624`'s `vipImage.bin` md5 is **`6ab4e48a9f6d`** — **byte-identical to the
`5532`** (and `5516`/`5518`/`auto210`). `5624`'s `opt/hmi` (`85ee…`) is **also
byte-identical to the `5532` one**. So the VIP firmware the dmaniaa project reverse-
engineered against build `5624` is *exactly* the file already held. **Every VIP
address they cite (`0x335c0` band setter, `0x23354` country code, `0x21f9a`
adaptation dispatcher, etc.) is a literal offset into the `5532` `vipImage.bin`** — no
build reconciliation needed. This is the single most useful fact for the tuner RE.

### Full VIP binary variant map (all 11 packages)

| VIP md5 | Kernel gen | Packages | Notes |
|---|---|---|---|
| `6dca7a1720e9` | Gen 1 | 5314, 5515 | oldest |
| `cb756d4e0765` | Gen 1 | 5606 (Škoda) | Škoda GP, own lineage |
| `6ab4e48a9f6d` | Gen 2 | **5516, 5518, 5532, auto210, 5624** | **= dmaniaa's RE target** |
| `5161ab3c3fdb` | Gen 2 | 5614, DE_5614 | distinct Gen-2 VIP |

Note `5624` (AP `8.8.9.1`) and `5532` (AP `5.9.9.9`) share **both** VIP and
HMI binaries despite wildly different version stamps — more evidence the
`stdplus.ini` versions are cosmetic. (These 4 tars not yet checksummed for
u-boot/kernel/pss/bt beyond the above; extend if needed.)

---

## `config.txt` (what each package flashes)

Identical across the five mainline full packages (5314, 5515, 5516, 5518, 5532):

```
kernel_update:1  bootloader_update:1  vip_update:1  bt_update:(0 or 1)  middleware_update:1
[file]:[opt] [etc] [usr] [mirrorlink] [lib/firmware]
```

- `bt_update` is **0** for 5314 and 5515, **1** for 5516, 5518 CV v4.2, 5532, 5614, auto210
  and Škoda 5606 (corrected 2026-12-17: an earlier version of this line listed 5518 under 0;
  the package's `config.txt` has `bt_update:1`).
  (The BT blob is still present in the tar regardless; this flag gates whether it is
  actually flashed to the BT MCU.)
- `auto210` matches the full-flash shape too.
- `VariantConflictByPass` is the exception: `middleware_update:1` only, everything
  else 0, and only `[usr]`+`[opt]` (see below).

## Update scripts (`script/before_app_update.sh`, `after_app_update.sh`)

Near-identical PSS NVM backup/restore boilerplate across all mainline packages
(copies `/pss1` + `/pss2` coding/calibration blocks to/from USB around the flash so
settings survive). One real difference:

- **5518** additionally runs `rm -rf /opt/gresfiles/*` in `before_app_update.sh` —
  a full wipe of the UI graphics assets before flashing (forces a clean reinstall
  of the image set; the others patch over the top).

### CJK/international font delivery — observed from the stock Korea font package

`/opt/gresfiles/` (the same UI-asset directory 5518 wipes above) is also where
the **stock Korea-market font package** drops its glyph `.ttf` files — found by
inspecting that official package's own `before_app_update.sh`
(`mkdir -p /opt/gresfiles && cp .../*.ttf /opt/gresfiles/`), not by binary RE.
This project's own `--font` patcher option (`tools/rcd330_patcher.py`,
`FONT_CP_LINES`/`GRESFILES_DIR`) replicates exactly that mechanism to install
other `.ttf` sets (e.g. a CJK glyph set for Korean rendering) via the same
`script/before_app_update.sh` script-copy path used for partial updates, or
baked directly into the rootfs at `opt/gresfiles/<name>` for a full reflash.
Confirmed working on real hardware (Korean glyphs render correctly).

---

## `auto210` — the odd variant

Distinct from the 55xx mainline in several ways:

- `CUSTM_PQ=Y510` / `CUSTM_MQB=Y510` (not a 55xx build number).
- Earliest package date (2017-12-10) but already on the Gen 2 core.
- **Every feature flag is `FALSE` except `EXLAP_ATTR=TRUE`** in
  `feature_config.ini` — BT, RVC, CarPlay, MirrorLink, BAP, ETM, OPS, Climate,
  Android Auto all disabled. This is a **stripped/minimal build** (EXLAP = the VW
  diagnostic/telematics data-access protocol — so possibly a diagnostic,
  demo, or OEM-locked SKU rather than a consumer feature build).
- Filename `auto210` + `Y510` suggest a different target SKU/customer than the
  Golf-oriented 55xx line.

## `VariantConflictByPass` — not a firmware, a spoof hack

A tiny (7.5 KB) community package from **RCD330Plus.com** (string echoed in its
script). It does **not** flash kernel/bootloader/VIP/BT — `config.txt` sets only
`middleware_update:1`. Its `opt/` and `usr/` dirs are empty. The entire payload is
`before_app_update.sh`:

```sh
#RCD330Plus.com
echo "VariantConflictByPass"
cp /sysupdate/system/script/a /opt/stdplus.ini
```

i.e. it overwrites `/opt/stdplus.ini` with a bundled fake (`script/a`, which sets
`CUSTM_PQ=VCPass`, `AP_VER=5.5.9.9`, `BT_VER=C150`, etc.). Purpose: the head unit
throws a **"variant conflict"** error when the flashed firmware variant does not
match what the car's coding/VIN expects; this hack forges the reported version
identity to suppress that check. It is a neat confirmation that these packages are
community-modified, and that `stdplus.ini` is treated as freely rewritable cosmetic
metadata by the modding scene.

---

## Relevance to the AM-step / RDS / NAR goal

- All seven are `PROJECT=ROW` builds (see `findings.md` — `PROJECT` in
  `feature_config.ini` is a feature-capability enum, **not** a tuner/region switch;
  decompiled and confirmed). None is an `NP`/`NAR` build, so none can be diffed to
  directly reveal a North-America AM band-plan change.
- Since the real per-build differences are almost entirely in **`opt/hmi`**, and the
  core kernel/VIP/PSS have been frozen since 2017, any tuner/region behavior that
  *is* software-controlled on this platform would most likely surface as an HMI
  (`VAMFMProxy` / VMF message) difference — which makes `opt/hmi` the primary
  target for the next round of RE, ideally diffing the HMI across builds once it is
  known what to look for.
- **5532** is the best "latest known-good mainline" baseline to work from
  (newest HMI on the frozen Gen 2 core).

---

## The "Software" number on the System information screen (2026-12-08)

**Confirmed in the emulator.** Setup → System information shows `Software:NNNN`. That
number is `CUSTM_PQ` / `CUSTM_MQB` in `opt/stdplus.ini` (stock 5532: both `5532`).
`etc/rc.d/rcS` copies `/opt/stdplus.ini` to `/pss1/stdplus.ini` when it is missing,
`opt/sysupdate` deletes `/pss1/stdplus.ini` during an update (string `rm /pss1/stdplus.ini`),
and `opt/pwr_agent` reads `Version/CUSTM_PQ` and `CUSTM_MQB` from `/pss1/stdplus.ini`
(the key strings sit next to that path in the binary). `opt/hmi` does not contain the
key names, so it gets the value from another process.

The patcher option `--sw-ver NNNN` (4 digits) rewrites both keys. A build made with
`--sw-ver 5533` shows `Software:5533` in the emulator (`docs/img/sw-ver-5533.png`,
scenario `tools/emu/ui_version.sh`).

**SUPERSEDED the same day: do not use text suffixes.** The owner reported that the car
"does not accept the weird versions" (builds 5.9.9.25 `5533NA` and 5.9.9.26 `5533NA-D`).
Exactly how it was refused (update rejected, variant conflict, or something else) was not
recorded, and where the check lives is not traced. `--sw-ver` is restricted to 4 digits
again and those two builds were deleted. The emulator result below stands only as "the
screen can render it".

**Text suffixes display too (emulator, 2026-12-08):** `5533NA` and `5533NA-D` (8
characters) show in full (`docs/img/sw-ver-suffix.png`). `--sw-ver` accepts 1-8 letters,
digits or `-`. Labels in use: `5533` = ROW bands (AP_VER 5.9.9.24), `5533NA` = NA bands
end-user (5.9.9.25), `5533NA-D` = NA bands debug (5.9.9.26, first debug build with the
USB-only log loop). Longer than 8 characters is untested.

**Length and the build number (emulator, 2026-12-17):** the System information screen
shows the first **10 characters** of the label. A 32-character numbered label
(`123456789A123456789B…`, put into `opt/stdplus.ini` and `/pss1/stdplus.ini` with
`capture.sh --add`) is shown as `Software:123456789A` (`docs/img/sw-ver-10-characters.png`);
`pwr_agent` and `hmi` keep running. Where the cut is made (`opt/pwr_agent`, the message
to `opt/hmi`, or the page) is not traced. A dot displays: the patcher option `--sw-build`
appends `.NN`, the last number of `AP_VER`, to the label, and build 5.9.9.46
(`--sw-ver 5533NA --sw-build`) shows `Software:5533NA.46` (`docs/img/sw-ver-build.png`).
The option refuses a result longer than 10 characters. The file name keeps the plain
label. In the emulator the harness seeds `/pss1/stdplus.ini` from the package, so an
`--add` of `opt/stdplus.ini` alone does not change what is shown. Not tried on a unit:
labels longer than 6 characters, and a dot.

**Not verified:** which of the two keys the PQ unit displays (both are set), whether
the value is also reported over diagnostics, and behaviour in a car. The community
"VariantConflictByPass" package above sets `CUSTM_PQ=VCPass`, so the field is known
to tolerate arbitrary values on real units.

### Update refused with "No releases available / The meta info file could not be read" (2026-12-08)

The refusal of the `--sw-ver` builds in the car was this screen, shown right after
selecting the package. Static look at `opt/sysupdate` (text vaddr = file offset + 0x8000):

- `IsPackageValid` (around `0x14a40`) calls `ExtractFileToDir` (`0x190fc`) to pull
  `opt/stdplus.ini`, then `config.txt` and `script/`, out of the tar into
  `/sysupdate/system/`. `ExtractFileToDir` does
  `snprintf(buf, 0x100, "tar -xvf \"%s\"  %s -C  %s ", tar_path, member, dest)` and
  **fails if the result is longer than 255 characters** (`cmp r4,#0xff; bhi` at `0x1915c`),
  otherwise runs it through `system()`. Failure here is the "meta info" error.
- After extraction it compares `AP_VER` and `PACK_TYPE` (`CompareVariety` `0x12934`).
  `opt/sysupdate` contains **no `CUSTM_PQ` / `CUSTM_MQB` string**: the updater never looks
  at the software label. Only `opt/pwr_agent` reads those keys.
- Packages are found with `find -maxdepth 2 -name 'std_plus_pss-6.5inch*.tar'`.

**Hypothesis, not verified:** the cause is the package *filename length*, not the label.
`--sw-ver` also appended `+sw5533NA` / `+sw5533NA-D` to the filename (102 and 111
characters; the longest name known to have flashed is 93 or 100). The 255-character tar
command alone does not explain a limit near 100, so if length is the cause there is a
smaller path buffer upstream that is not yet found. Test: rename a refused package to a
short name matching `std_plus_pss-6.5inch*.tar` and retry. Until that is done the
"digits only" restriction on `--sw-ver` above is a precaution, not an established rule.

**Update, same day:** the owner confirmed both 5.9.9.21 (93-character name) and 5.9.9.20
(100) flashed. So 100 works and 102 / 111 were refused, which fits a path buffer of 128
bytes with a 27-character prefix (for example `/sysupdate/mntPoint/sda1/./`), but that
buffer has **not** been located in the code. Acting on it anyway: the patcher no longer
puts the label in the filename, warns above 100 characters, and accepts suffixed labels
again (1-8 letters, digits or `-`). Builds for the retest, all with names of 100
characters or fewer: 5.9.9.28 (`5533NA`, NA end-user), 5.9.9.29 (`5533NA-D`, NA debug);
plain `5533`: 5.9.9.23 (NA end-user), 5.9.9.24 (ROW), 5.9.9.27 (NA debug). The
"SUPERSEDED ... do not use text suffixes" note above is itself unconfirmed until that
retest.

---

## Cross-reference with the r/RCD_330 wiki firmware list (2026-12-17)

The subreddit wiki's page for the Noname/Visteon units (part numbers `6RD035187A/B/E`) lists
packages with MD5 hashes for some of them. Packages held on the share, hashed on 2026-12-17:

| Wiki entry | Wiki MD5 | File on the share | MD5 of the file | Match |
|---|---|---|---|---|
| 5314 (187B/E) | none given | `std_plus_pss-6.5inch_1014_5314_VW_PQ_GP.tar` | `61c11d9e…` | not checkable |
| 5515 V2 | none given | `std_plus_pss-6.5inch_180515_5515_v2.tar` | `ce7aefec…` | not checkable |
| 5516 generic | none given | `std_plus_pss-6.5inch_5516_pq.tar` | `70c1001f…` | not checkable |
| 5518 V4.2 CV | `db9f0f06d3460daa4c9260ecb01e43cb` | `std_plus_pss-6.5inch_5518_27.06.2019_CV_v4.2.tar` | same | yes |
| Android Auto (187A) | none given | `std_plus_pss-6.5inch_auto210_VW_PQ_GP.tar` (assumed to be this entry) | `1ca9ca18…` | not checkable |
| 5532 | `9abf91b22d47f34d7b6d22740a21c57e` | `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar` | same | yes |
| 5614 "CarPlay call sound fixed" mod | `649BC14D7D0A12032A8F3DEA6E7775E5` | `NEW_UNTESTED/std_plus_pss-6.5inch_5614_VW_PQ_ROW_CarPlayCallSoundFixed.tar` | same | yes |
| 5614 German V3 | none given | `NEW_UNTESTED/std_plus_pss-6.5inch_DE_5614_VW_PQ_ROW.tar` | `e9616866…` | not checkable |
| 5624 | `b2671f3537ff00ae2aa8e039b7a1b724` | `NEW_UNTESTED/std_plus_pss-6.5inch_5624_VW_PQ_ROW.tar` | same | yes |
| Škoda 5606 German CV | `8bbd67b3398a0563d74bb9a8fb124d82` | `NEW_UNTESTED/std_plus_pss-6.5inch_5606_SKODA_DE_CV.tar` | same | yes |
| Variant conflict fix | none given | `std_plus_pss-6.5inch_VariantConflictByPass.tar` | `bedabf8b…` | not checkable |

Listed on the wiki and not held: 5414 (187A), 5522, 5536, the unmodified generic 5614 (wiki
MD5 `b25e769dd573dc75349de32ac981dea5`), the other language variants, Škoda Y802 and the
Bluetooth C210 packages.

Points from the wiki that bear on this project (claims of the wiki, not verified here unless
stated):

- The wiki suspects that 5624 "might be 5532 renamed". Confirmed:
  [firmware-5532-vs-5624.md](firmware-5532-vs-5624.md) (only `opt/stdplus.ini` differs).
- 5536 and 5614 are said to fix a connection problem with wireless CarPlay adapters that plug
  into the USB port (Carlinkit and similar), and 5614 is said to be newer than 5532/5624. If
  true, the wired-phone-emulating adapters discussed in
  [android-auto-carplay.md](android-auto-carplay.md) may be unreliable on 5532. Not checked:
  what 5614 changes in the App-Connect binaries.
- The 5614 mod and 5624 both claim a fix for CarPlay call audio on iOS 16 / iPhone 14. Since
  5624 equals 5532 in every binary, that claim cannot hold for 5624 unless 5532 already had
  the fix.
- 5614 has its own VIP image (`5161ab3c3fdb`) and its own `opt/hmi` (table above), so the
  `--tuner` and `--rds-below` patches would need porting to it; not attempted.

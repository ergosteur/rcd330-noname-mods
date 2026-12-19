# Firmware version reports: overview and lineage

Reports on the firmware update packages in circulation for the RCD 330 "Noname" (Visteon)
head unit, part numbers `6RD 035 187 A/B/E`: what each package really contains, which
package derives from which, what changed between them, and which published claims hold.

Date of the analysis: 2026-12-17. Everything here is static analysis of the package files.
Nothing was installed on a head unit.

## Principal findings

- The ten packages examined contain **six vendor builds**. The other four packages are
  relabelled or repacked copies of those builds.
- Every package examined has been handled by the community after the vendor built it. Version
  labels (`opt/stdplus.ini`) are therefore not evidence of age or content; several are
  invented.
- The vendor software forks in 2017 into two branches whose programs name them in an embedded
  build path: `SOP2_GP` (packages 5516, 5614 and the "Android Auto" package) and `SOP_ROW`
  (5518, 5532, 5624). Each branch has code the other lacks.
- **5532 holds the newest application programs** of all packages examined (vendor packaging
  2018-10-26). 5624 is 5532 with a different label file. 5614, described in the community as
  probably newer, is the 2017-05-15 build repackaged in 2020.
- The "CarPlay call sound fix" distributed as a modification of 5614 consists of two files
  copied from 5624, which are identical to the files in 5518 and 5532. Units on 5518, 5532
  or 5624 already have it.

## Lineage

Vendor builds are in bold; indented lines are community derivatives of the build above them.

```
2016-08/09   **Vendor build, first generation**
             └─ 5314            binaries unmodified; three text files edited 2017-2018
                └─ 5515 V2      5314 with a new label file and a newer Bluetooth blob that
                                its own configuration never flashes (2018-12 or later)

2016-11      **Vendor build, Škoda graphics, project GP**   (sibling branch, between the two
             │                                               VW generations)
             └─ 5606 Škoda "DE CV"   German overlay and script edit (2019)

2017-03-28   **Vendor build, branch SOP2_GP**
             └─ "auto210" / Y510     vendor archive with the UI program, label and feature
                                     file replaced (2017-11/12); the UI is an older state

2017-05-15   **Vendor build, branch SOP2_GP**   (rebuild of the 03-28 state)
             ├─ 5516            repack 2018-12/2019-01: substituted fonts, old updater with
             │                  edited texts, start screens removed, invented labels
             └─ 5614 (stock, not held)   repack 2020-02: new labels, logo, updater variant,
                │                        radio controller version byte changed
                └─ 5614 "CarPlay call sound fixed"   plus two CarPlay files from 5624
                   └─ 5614 German V3                 plus German overlay in the UI program

2017-08-26   **Vendor build, branch SOP_ROW**
             └─ 5518 "CV v4.2"  community edits until 2019-06-27 (watermark text removed,
                │               update script changed)
                │
2018-10-26   **Vendor build, branch SOP_ROW**   (continuation of the 2017-08 build)
             └─ 5532            vendor application tree; kernel, boot loader and radio
                │               controller image carried over from 5518; hand-made label
                └─ 5624         5532 with a different label file (dates set to 2019-10-26)
```

## Packages

| Label | Report | Software really inside | Community layer | Assessment |
|---|---|---|---|---|
| 5314 | [5314.md](5314.md) | Vendor build of 2016-08/09, the oldest held. The only package whose labels match its binaries | Three text files edited, 21 members re-archived | Baseline and reference only |
| 5515 V2 | [5515.md](5515.md) | Identical to 5314 | New label file; newer Bluetooth module firmware added but not flashed, because `bt_update` is 0 | Relabel; no interest |
| Škoda 5606 "DE CV" | [5606-skoda.md](5606-skoda.md) | Vendor build of 2016-11 with Škoda graphics, from the same source tree between the two VW generations | German texts written over the Brazilian Portuguese ones in the UI, update script edit, twelve members touched | Only sample of its branch; of use for the Škoda look or German menus, not for fixes |
| "auto210" / Y510 | [auto210-Y510.md](auto210-Y510.md) | Vendor archive of 2017-03-28 | UI program replaced by an older state that refers to 141 images absent from the package; label and feature file replaced | Not for installation; valuable as the least modified 2017 archive |
| 5516 | [5516.md](5516.md) | Vendor build of 2017-05-15 | Fonts replaced by another typeface, updater replaced by the 2016 one with edited texts, start screens removed, labels invented | Poor base; documents the full root file system |
| 5614 (two derivatives held) | [5614.md](5614.md) | Vendor build of 2017-05-15, the same as in 5516, without 5516's edits | Repackaged 2020-02; the "call sound" variant adds two CarPlay files from 5624; the German variant adds a text overlay | Older than 5532 in every program. One open lead (USB gadget module, below) |
| 5518 "CV v4.2" | [5518.md](5518.md) | Vendor build of 2017-08-26, branch `SOP_ROW` | Eight members re-archived, update script edited, two altered strings where a seller watermark stood | Real release, superseded by 5532 |
| 5532 | [5532.md](5532.md) | Vendor application tree of 2018-10-26; kernel, boot loader and radio controller image from 5518 | Six members re-archived, label file hand-made | Newest programs held; best base. Base of the patches in this repository |
| 5624 | [5624.md](5624.md) | Identical to 5532 | Label file changed | Relabel; no interest |
| Overlays | [overlay-packages.md](overlay-packages.md) | "VariantConflictByPass" (replaces the installed label file) and "Korea font patch" (replaces three fonts) | | Tools, not releases |

Listed on the community wiki and not held: 5414, 5522, 5536, the unmodified 5614, Škoda Y802,
further language variants, Bluetooth C210 packages.

## Vendor changelog, reconstructed

Changes between vendor builds, from the per-release reports. Items are confirmed at file or
string level unless marked.

| Step | Changes |
|---|---|
| 2016-08/09 → 2017-05-15 (first generation → `SOP2_GP`) | New kernel build and radio controller version (5.4.6.6 → 5.5.6.1). Bluetooth module firmware C210, flashed by the package. UI program about 9% larger: rear-view camera filter, driver-assistance and ambient-light menus, CarLife button, CarPlay call-end handling, further Android Auto settings; CD eject pop-ups removed. Bluetooth program: coexistence of Bluetooth audio with CarPlay, Android Auto and CarLife, reconnect rules, echo-cancellation tables. CarPlay application: reworked resource state machine. Newer iAP2, CarPlay interface, Android Auto SDK (5.2.1 → 5.2.3) and MirrorLink versions. The USB gadget for the phone port changes from the audio variant to the External Accessory variant |
| 2016-11 Škoda build | Between the two: Android Auto SDK 5.2.2, intermediate CarPlay versions, the 2016 kernel, its own radio controller image. Has the newer UI features of 2017 but lacks thirteen rest-of-world functions present in both VW generations |
| `SOP2_GP` versus `SOP_ROW` (2017-08-26) | A fork, not a sequence. Only in `SOP_ROW`: voice-mailbox number in the Bluetooth program, Android Auto standby handling, a lock around the Android Auto video sink, a newer Bonjour responder, CarPlay audio library accepting 24 kHz for stream type 4, a USB gadget without the External Accessory interface (and without USB audio). Only in `SOP2_GP`: iPod/Bluetooth-audio arbitration and a health-monitor query in the Bluetooth program, a nesting counter for borrowed screens in the CarPlay application |
| 2017-08-26 → 2018-10-26 (`SOP_ROW`) | New vehicle `VW216` in the UI with 41 images (fader, climate, entry, parking); extended FM scale image; Android Auto: stop request on framing errors and one changed status mapping; one state-machine change in the Bluetooth program (effect not determined). Kernel, boot loader and radio controller image unchanged in the package |

## Published claims

Claims from the r/RCD_330 wiki firmware list, with the finding and the report that holds the
evidence.

| Claim | Finding | Report |
|---|---|---|
| 5314 is the "latest stable and unmodified firmware" | Oldest software held; binaries unmodified, three text files edited | [5314.md](5314.md) |
| 5515 V2: "stable sound, better images" | Refuted as a difference from 5314: audio program, images and UI are identical | [5515.md](5515.md) |
| 5516: Bluetooth firmware C210 | Confirmed | [5516.md](5516.md) |
| 5516: new font | True, as a substitution made by the repacker (another typeface under the stock file names, without Greek), not a vendor change | [5516.md](5516.md) |
| 5516: four separate volume faders | Not confirmed: no new volume strings, classes or images; the per-source volumes exist in 5314. Code not compared | [5516.md](5516.md) |
| 5518: sound improvement, faster interface | Sound: no change in tuning, sound configuration or radio controller against the sibling branch. Speed: not determinable from files | [5518.md](5518.md) |
| 5518 "CV": branding removed, update script changed | Consistent with the files | [5518.md](5518.md) |
| 5614 is probably newer than 5624 | Refuted for the software; only the packaging is newer | [5614.md](5614.md) |
| 5614: Bluetooth issue fixed | Refuted as a 5614 change: the Bluetooth program and firmware are those of the 2017-05-15 build | [5614.md](5614.md) |
| 5614: CarPlay sound suddenly increasing fixed | Not determinable: the audio program is that of the 2017-05-15 build | [5614.md](5614.md) |
| 5614: fixes the connection of wireless CarPlay USB adapters | Not determinable from files. All CarPlay programs equal those of 5532; the one relevant difference is the USB gadget module (see below) | [5614.md](5614.md) |
| 5614: new 2020 start logo | Partly: a logo file dated 2020 is written to flash by the update script; it shows the older emblem | [5614.md](5614.md) |
| 5614 mod: fixes CarPlay call sound (iOS 16, WhatsApp, FaceTime audio) | Mechanism found: the two replaced files come from 5624 and equal those in 5518/5532; the audio library accepts 24 kHz for stream type 4 where the 2017-05-15 library accepts only 8 and 16 kHz. That stream type 4 is call audio is a hypothesis; effect not tested | [5614.md](5614.md) |
| 5624: same fixes as the 5614 mod | True only in the sense that 5532 already contains those files; 5624 changes nothing | [5624.md](5624.md) |
| 5624 "might be 5532 renamed" | Confirmed | [5624.md](5624.md) |
| Škoda: Android Auto 480p fix | Not in the package examined | [5606-skoda.md](5606-skoda.md) |

## Releases of interest

| Purpose | Package | Reason |
|---|---|---|
| Base for patches, newest programs | 5532 | Newest vendor application tree; 5624 is the same |
| Reference for an unmodified 2017 state | "auto210" (except its UI program) and 5614 (for the 2017-05-15 programs) | Least community editing |
| Wireless CarPlay USB adapters | open | 5614, 5516, "auto210" and Škoda 5606 load the gadget module `g_iap_ncm_eap.ko` (iAP with two endpoints, network, External Accessory interface for CarLife on iOS); 5518 and 5532 load a `g_iap_ncm_audio.ko` that, despite its name, presents only iAP (three endpoints) and network; 5314 loads an older build of it that does include USB audio. Details: [../usb-gadget-modules.md](../../re-notes/usb-gadget-modules.md). **Hypothesis, not verified:** this is what the adapter reports about 5614 reflect. If so, the module and one line of `opt/launch.sh` could be carried into a 5532-based build. Untested |
| Nothing gained | 5515 V2, 5624 | Relabels |

## How the updater treats labels

Found while checking the reports (`opt/sysupdate` of 5532, function `SimpleVersionDiff` at
`0x10aa4`, decompiled; the surrounding decision logic is described in
[overlay-packages.md](overlay-packages.md)):

- The package is refused when its `AP_VER` equals the installed one; any difference, higher
  or lower, passes.
- The boot loader, the kernel and the Bluetooth module firmware are each skipped when the
  package's `UBOOT_VER`, `UIMAGE_VER` or `BT_VER` label equals the installed label, and
  written when it differs, whatever the files contain. (Re-checked: the function clears three
  per-component flags on equal labels. That these flags are the flash switches set from
  `config.txt` is taken from the disassembly in the overlay report.)

Consequences, none tested on a unit:

- A relabelled package such as 5624 makes the unit rewrite an identical boot loader and kernel.
- A package whose label equals the installed one although its kernel differs leaves the old
  kernel in place. 5314 and 5532 both say `uImage_5.1.6` while their kernels differ.
- 5314 and 5515 V2 never flash the Bluetooth module, because their `config.txt` has
  `bt_update:0`.

## Relevance to the patches in this repository

- 5532 remains the recommended input. Builds of the patcher keep the input's `UBOOT_VER` and
  `UIMAGE_VER`, so on a unit running 5532 the boot loader and kernel are not rewritten; on a
  unit running a package with other labels (5624, 5518, 5614) they are.
- All patches apply to 5624 unchanged ([../patches-on-5624.md](../../re-notes/patches-on-5624.md)). For
  5518 the radio controller image, `opt/media`, the media player and its configuration are
  the 5532 files, while `opt/hmi` differs. For 5614 see the table in [5614.md](5614.md).
- According to [overlay-packages.md](overlay-packages.md), the font installed by `--font`
  contains the Korean syllables and no Chinese ideographs, so it exchanges Chinese coverage
  for Korean. Reported by the analysis, not re-verified.

## Method and verification

- File level: every member of every package hashed and compared pairwise
  (`tools/package_matrix.py`), single pairs in detail (`tools/compare_packages.py`).
- Dating: the kernel header and banner, the version bytes at the end of the radio controller
  image, compile stamps where present (the Bonjour responder), build paths and version tags
  inside programs, font modification fields, and archive member dates and ownership. Member
  dates are the weakest evidence; several packages carry rewritten ones.
- Community handling shows as a second layer in the archive: members with numeric owner 0,
  no owner name and mode `0777` next to members owned by the vendor's build account.
- The reports were written in parallel on 2026-12-17. Afterwards these points were checked
  again separately: the pairwise matrix; `SimpleVersionDiff`; the sample-rate check in both
  versions of `libCarPlayAudio.so` (function at `0x116b8`); the gadget module loaded by each
  `opt/launch.sh`; the `bt_update` flags. Other statements about program logic that go
  beyond strings and file comparison, in particular in [5516.md](5516.md), rest on the
  individual report alone.

```
tools/package_matrix.py 5314=<5314.tar> 5516=<5516.tar> 5532=<5532.tar> ... --components
tools/compare_packages.py <A.tar> <B.tar> --diff opt/stdplus.ini --list-meta
```

## Conventions

- Inputs are identified by file name, size, MD5 and SHA-256.
- "Confirmed" means observed in the files; hypotheses are marked.
- Firmware files are not part of this repository; only checksums, version strings and short
  configuration values are quoted.

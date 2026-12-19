# Findings log

## Firmware images (source: `<firmware dir>/`)

All named `std_plus_pss-6.5inch_*`, tar archives of an ltib-based embedded Linux
rootfs (NXP/Freescale i.MX-era BSP) plus bootloader/kernel images.

| File | Size | Date | Notes |
|---|---|---|---|
| `std_plus_pss-6.5inch_1014_5314_VW_PQ_GP.tar` | 245M | 2019-07-31 | oldest; bt_ac_firm rev **C180** (2016-07-08) |
| `std_plus_pss-6.5inch_180515_5515_v2.tar` | 245M | 2019-07-31 | bt_ac_firm rev C210 |
| `std_plus_pss-6.5inch_5516_pq.tar` | 234M | 2019-07-31 | bt_ac_firm rev C210 |
| `std_plus_pss-6.5inch_5518_27.06.2019_CV_v4.2.tar` | 221M | 2019-07-31 | bt_ac_firm rev C210 |
| `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar` | 223M | 2022-04-24 | **newest**; bt_ac_firm rev C210 |
| `std_plus_pss-6.5inch_auto210_VW_PQ_GP.tar` | 221M | 2019-07-31 | bt_ac_firm rev C210 |
| `std_plus_pss-6.5inch_VariantConflictByPass.tar` | 7.5K | 2019-07-31 | tiny — just `config.txt` + `opt/stdplus.ini` + 2 scripts, no rootfs. Looks like a standalone patch/workaround package, not a full image. |

Per-tar top level (seen in 5532): `bt_ac_firm/`, `config.txt`, `etc/`, `kernelImage`
(u-boot legacy uImage, Linux 3.0.35, ARM, uncompressed), `lib/`, `mirrorlink/`,
`opt/`, `script/`, `u-boot.bin`, `usr/`, `var/`, `vipImage.bin`.

## Platform architecture (this is genuine VW-internal firmware, not an independent clone)

Terminology and module names (`PSS`, `VIP`, `VMF`, `BAP`, `ETM`, `J503`) match
real VW Group infotainment architecture — this firmware is built from (leaked
or licensed) factory source, repackaged by the "Noname" manufacturer, not
written from scratch. Known pieces, all inside the Linux rootfs tar:

- **`opt/pss`** (ARM EABI5 ELF, stripped) = **Persistent Storage Service**.
  Manages redundant NVM block storage at runtime paths `/pss1/*.pss` and
  `/pss2/*.pss` — e.g. `DIAG_PSS_CODING.pss` (the VCDS-style long/short coding
  bytes — confirmed by the owner: unrelated to tuner, it is feature enable/disable
  like RVC/BT), `AMFM_CURRENT_DATA_PSS_BLK.pss`, `AMFM_PRESET_DATA_PSS_BLK.pss`,
  `CAR_SETUP.pss`, etc. It is a storage manager, not tuner logic.
- **`vipImage.bin`** (~1MB, headerless) = firmware for the **Renesas RH850**
  (`R7F7010253`, QFP-100, 1 MB flash) automotive MCU ("VIP" = Vehicle Interface
  Processor). Strings confirm: VW part/diagnostic identity `J503`,
  `RH850_dataflash`, KWP2000/diagnostic protocol version strings
  (`TP:351 DEH:130 SDS:201 KWP:300`), power-management/anti-theft message names
  (`PWR_IPCL_MSG`, `BrdSysShutDown`, wake-state handling).
  - ⚠️ **CORRECTION (2026-11-27):** the initial conclusion was that this is *only* the
    CAN/diagnostics/power gateway and **ruled it out as the tuner** because it has
    no AM/FM/RDS/band ASCII strings. **That was wrong.** Per the dmaniaa/rcd330-fw
    RE project (see "External resources" below), the RH850 VIP also does
    **AM/FM tuner DSP control** — the tuner is driven by numeric register/SPI I/O
    with no printable strings, exactly the blind spot a `strings` pass can't see.
    **`vipImage.bin` is the primary tuner-firmware target** (see the resolved
    section below).
- **`bt_ac_firm/<date>_UGZZC-X501A_<rev>_bt_ac_firm.bin`** (~1.22MB, ARM
  Thumb-2/Cortex-M) = a **pure Bluetooth stack** (L2CAP, RFCOMM, OBEX, A2DP/AVRCP
  debug strings like `$$LOC_L2CAP_ConnectReq`, `$$OBEX_Receive_Response`). No
  AM/FM/RDS strings at all — ruled out as the tuner.
  6 of 7 images ship the identical blob, rev **C210** (2016-11-24,
  1,250,724 bytes); only the oldest (5314) has rev **C180**.
- **`opt/hmi`** (9.8MB, the Qt-based UI app) has a real AM/FM control-logic
  module: `control_logic/subsystem/amfm/vamfmproxy.cpp` → class `VAMFMProxy`.
  It only *proxies* commands to the tuner over a **VMF** ("Vehicle Message
  Framework"?) message bus (`RecieveVmfMsg`, `nw_vmf_connect`,
  `nw_vmf_register_msg_group` — see `opt/vmf` daemon, 155KB ELF) — ops seen:
  get-current-info, get-station-list, seek/scan (up/down/stop/cancel),
  set-frequency, store/delete preset, set/get seek-mode, sort station list,
  "para set start/send" (generic parameter-set), factory reset. **No explicit
  region/frequency-step/RDS-toggle command** in this proxy.
  - Also found: `display/page/etm/vetmtunerspecialsetup.cpp` — an **ETM**
    ("Engineering Test Mode" / hidden service menu) **"Tuner Special Setup"**
    page, plus `vetmtunertimerinfo.cpp` with string `"Non RDS detect (sec)"`
    (an RDS-related *timeout* setting, implying RDS decoding already happens
    somewhere and is at least partially configurable from the service menu).
  - UI assets exist for both `img_tuner_main_tune_am_ovg.bin` (generic AM) and
    `img_tuner_main_tune_am_row_nar_ovg.bin` ("ROW" vs "**NAR**" — North
    American Radio — graphic variants), meaning the HMI *was built* with NAR
    AM-tuning awareness in its asset set, even though this specific
    `PROJECT=ROW` image may not exercise that code path.
- **`opt/feature_config.ini`** (shipped, not just runtime state): this image
  is `PROJECT=ROW`, `PLATFORM=PQ`, `BRAND=VW`, `SUBPROJECT=NONE`. The file's
  own comment lists valid values: `#NP,GP,ROW`. `opt/pss` also has debug
  strings for recognizing project codes `PRO_MP2016`, `PRO_GP2017`, `PRO_ROW`
  (a slightly different/older token set — maybe a prior firmware generation).
  **Correction**: initially guessed `NP` = a North-America project code — wrong.
  Verified by web search: in real VW terminology `NP` = *Nachprodukt*
  (next-generation/facelift successor platform), `GP` = *Große
  Produktaufwertung* (major mid-cycle facelift, e.g. Golf 7 "GP" = Mk7.5), and
  `ROW` = Rest of World as expected. None of these three is region-specific to
  North America — they appear to encode **vehicle platform/facelift
  generation**, not head-unit market region. The real VW region code for North
  America is **`NAR`** (North American Region) — and `NAR` **does** exist for
  real in this firmware's own resources: `opt/gresfiles/Startscreens_NAR/`
  ships a full set of NAR-specific model startscreens (GTI, GTD, R, R-Line,
  Alltrack, E-Golf, Blue Motion, Twin Drive, Beats Audio, Dynaudio). So this
  image *does* ship NAR-aware assets — they are just not selected via the
  static `PROJECT` ini flag. Most likely NAR/ROW selection happens dynamically
  from vehicle identification data received over CAN/BAP at runtime (how real
  VW infotainment actually works — the car tells the radio its market/platform),
  not from a flashed config value. Have not yet found where that selection
  logic lives or whether it also drives AM/FM band-plan selection.

### Where the AM/FM/RDS tuning engine lives — RESOLVED (2026-11-27)

**The AM/FM tuner DSP is controlled by the RH850 VIP (`vipImage.bin`).** The
full signal path (from the dmaniaa/rcd330-fw RE project, cross-checked against
this project's findings — the HMI class names and `.pss` block names match exactly):

```
HMI VAMFMProxy ──VMF(0x8F,0x22)──▶ opt/vgw ──SPI IPCL(0x05,0x01)──▶ RH850 VIP ──▶ tuner DSP
     ▲                                                                   │
     └──────────VMF(0x6F)◀── opt/vgw ◀──SPI IPCL──────────────────────────┘
        (AM/FM frequency, RDS PS/RT, signal strength, station list)
```

- **Command path** `VAMFMProxy` → VMF group `0x8F` sub `0x22` → `opt/vgw` →
  SPI IPCL `(0x05,0x01)` → RH850. Sub-commands: band switch **`0x30`**, manual
  tune `0x37`, seek, preset recall `0x65`, seek mode `0x4E`. The HMI only issues
  these abstract commands; **the VIP computes the actual next frequency using its
  internal band-plan table** (start/end limits + step). That table — `530..1710`
  kHz / 10 kHz for NAR vs `531..1602` kHz / 9 kHz for EU/ROW — lives in
  `vipImage.bin`. This is why `VAMFMProxy`'s string table has no region/step
  logic: the band plan is not on the Linux side at all.
- **Status/RDS path** VIP → `opt/vgw` → VMF group **`0x6F`** → `VAMFMProxy`
  carries AM/FM frequency, **RDS PS (station name) / RT (radiotext)**, signal
  strength, and station-list updates. So **RDS decoding happens in the VIP and
  the data is already piped to the HMI** — if RDS does not work on the unit, the
  fault is VIP-side (region/deviation config or EU-RDS vs US-RBDS), not a missing
  HMI feature.
- **Strong evidence the band plan is EU/9 kHz in this ROW firmware:** the ETM
  (engineering test mode) hidden menu's **AM test-frequency field is bounded to
  `531..1602` kHz** (`coding.md` ch. 14 in the dmaniaa docs) and FM to
  `87.0..108.0 MHz` — i.e. the European plan. A NAR build would use `530..1710` /
  10 kHz.

### The RF/RDS chip: NXP SAF775x "DIRANA" DSP

The actual RF front-end + demodulator + RDS decoder is an **NXP SAF775x**
("DIRANA" family) car-radio DSP. It is **programmed by the VIP** over IPCL
`(0x03,0x00)` (register writes, e.g. `0xF2433D`-style addresses). So:
- The AM/FM band plan (start/end/step) and RDS/RBDS mode are ultimately
  **SAF775x configuration that the VIP sends** — the VIP holds the band-plan
  constants in its `.rodata` and writes them to the SAF775x on band switch.
- RDS decode happens in the SAF775x; the VIP relays PS/RT up via VMF `0x6F`.

### How region / AM-band is configured — CORRECTED (2026-11-27)

⚠️ **Earlier claim retracted.** An earlier version of this document stated that coding "bytes 7..13"
(VIP tuner/FM/antenna) and "byte 0x0E AM Band Disable" were the region switch.
Per the dmaniaa VIP decompilation, **those bytes are MQB-platform only** (MQB
coding is bytes 7..24). **The test unit is PQ**, and PQ uses only **coding bytes
0..6** — all accounted for and *none* tuner/region related (B1 amp, B2 speakers,
B3 mic/RVC, B4 treble, B5 must-be-0, B6 vehicle model → table `0x55218`). So on
the PQ unit **the AM band plan is NOT a coding byte.**

Remaining candidates for how region/band is selected on PQ:
1. **Hardcoded in the VIP build** (most likely, given this is a ROW build whose
   ETM AM range is the fixed EU `531..1602` / 9 kHz plan), or
2. **Adaptation Channel 47 `ML_Country_Code`** — VIP handler `0x23354` →
   retained-RAM `0xFEE00018`. A country/region adaptation value is the most
   promising *switch* if one exists.
3. CAN vehicle identity the VIP reads at runtime.

- Region is also expressed in boot-logo coding (three banks: `ASIA` / **`NAR`** /
  `EU`), confirming NAR is a first-class region in this firmware family.

### Concrete RE target in `vipImage.bin`

- **`FUN_000335c0` (`0x335c0`, ~882 bytes, 2 callers) = the FM/AM tuner band
  setter.** Invoked by PQ adaptation Ch 12 ("Tuner test band FM/AM"). **This is
  the thread to pull:** reversing it + its 2 callers should expose the band-plan
  table (start/end/step) and the SAF775x writes — i.e. exactly where `531/1602/9`
  lives and what a `530/1710/10` change requires.
- Candidate band-plan data tables found by raw constant-scan sit in the VIP
  `.rodata` (`0x54b2c..0x61330`): a frequency-table-dense region around
  **`0x55000..0x57400`** (FM values 875/879/1079/1080 and AM 531/1602 cluster
  there; `0x56fe0+` visibly tabular). *Candidate, to confirm by xref in Ghidra.*
- Adaptation dispatcher `0x21f9a` (handles Ch 2,3,5,10–14,16,17,36,47,50).
  Country-code Ch47 handler `0x23354`.
- `0x26b` tuner param (`0x40f9a`/`0x41034`/`0x41160`) = a 5-retry reliability
  wrapper around a DSP write, **not** the band table itself — lower priority.

## External resources

- **`dmaniaa/rcd330-fw`** (GitHub, MIT, cloned locally at `~/github/rcd330-fw`) —
  an actively developed (last commit 2026-11-26) **QEMU full-system emulator +
  deep RE** of this exact platform by a single maintainer. Highest-value external
  resource by far. It targets the **`5624` VW** and **`5606` Škoda** builds
  (both *newer* than the newest build held here, `5532`), on the same i.MX6 "Eagle" + RH850 VIP
  hardware. Directly relevant content under its `docs/`:
  - `architecture.md` — full hardware/boot/service map (source of the RH850-tuner
    correction above).
  - `ipc-and-vgw.md` — the complete VMF + SPI IPCL protocol, incl. the tuner
    message IDs (`0x8F:0x22`, `0x6F`) quoted above.
  - `coding.md` — the VW long-coding byte map, incl. the tuner/AM bytes above.
  - `hmi-internals.md`, `diff-5624-vs-5606.md`, `diff-5624-vs-rcd780.md`, and a
    `decompiled/` tree of Ghidra output (raw `functions/*.c` are excluded from the
    public mirror, but many addresses are cited inline).
  - The emulator boots the stock firmware to the HMI but **does not model the
    tuner** (it stubs the RH850 VIP for CAN/BAP/power only) — consistent with the
    band plan living inside `vipImage.bin`, which the emulator doesn't execute.
- VW terminology verified by web search (see memory `feedback-verify-abbreviations`):
  `NP`/`GP`/`ROW` are platform/facelift codes, not regions; `NAR` is the real
  North-America region code.

## Tooling

- **REA + Ghidra 12.1.4 is now working** (`mcp__rea__*`). It needed two env vars
  on the `rea` MCP server, set via `claude mcp add rea -s user -e ... -- npx -y
  rea-agents@6.8.0 mcp`:
  - `GHIDRA_INSTALL_DIR=<apps dir>/ghidra_12.1.4_PUBLIC`
  - `JAVA_HOME=<apps dir>/jdk-25.0.5+8` (the system `java-25-openjdk` is a
    JRE without `javac`; Ghidra needs a full JDK — this was the final blocker).
  - Each change needs a Claude Code restart / MCP reconnect to take effect.
  - Verified working on `opt/pss` (183 procedures decompiled). Used it to confirm
    `pss_feature_manager_ini_read_configuration` (`0xdb34`) maps `PROJECT` to a
    feature-capability enum only — nothing tuner/region.
- `binwalk`, `objdump`, `readelf`, `nm` available locally (no `arm-none-eabi-*`
  toolchain, no `capstone` module).

### RH850 / V850 disassembly recipe (SOLVED)

**No third-party module needed.** The RH850 `R7F7010253` implements the
**V850E3v5** ISA, which stock Ghidra supports via language id
**`V850:LE:32:v850e3v5`** (present in both local 12.1.4 and 12.2 installs). Load
`vipImage.bin` as **raw binary, base address 0** (file offset == address;
`gp`/`ep`=0, absolute addressing).

- dmaniaa's exact reproducible setup is in the clone:
  `~/github/rcd330-fw/tools/ghidra/{vip_headless.sh,VipSetup.java,VipExport.java}`.
  Their `analyzeHeadless` args: `-loader BinaryLoader -loader-baseAddr 0
  -processor V850:LE:32:v850e3v5 -preScript VipSetup.java appMain=0x13de0
  rodataStart=0x54b2c rodataEnd=0x61330`. `VipSetup.java` also materializes the
  ROM→RAM `.data` copy (`0x5fb1c..0x619ad` → RAM `0xfede8000`) and seeds reset/
  interrupt vectors — needed for correct *global-data* decompilation.
- **VIP memory map** (file == 1,048,588 B, flash @0): `0x00000..07FFF` boot mgr ·
  `0x08000..0FFFF` flash loader · **`0x10000..54E67` APP** (`APP_main 0x13de2`,
  reset `0x455d2`) · `.rodata 0x54E68..5FB1B` · `.data`→RAM `0xFEDE8000` ·
  dataflash driver `0x61AA0+`. Retained RAM `0xFEE00000+` holds the PQ 7-byte
  coding mirror `0xFEE00410..0416` (dataflash block `0xB7`) and Ch47 country code
  `0xFEE00018`.
- **REA caveat:** `mcp__rea__open_binary` with `format:"raw-binary"`,
  `architecture:"V850:LE:32:v850e3v5"`, `entry_point:"0x0"` reads the APP code
  fine (where `0x335c0` lives) but will not run `VipSetup.java`, so references into
  `0xfede8000` RAM globals will be unresolved. For full-fidelity global data, run
  dmaniaa's `analyzeHeadless` directly; for reading the band-setter logic, REA is
  enough.

## Band-plan RE: SOLVED → see `vip-tuner-bandplan.md`

**Breakthrough (2026-11-27):** decompiled the VIP (full `V850:LE:32:v850e3v5`
headless-Ghidra run via dmaniaa's scripts; the `5532` image == their `5624`, 2824
functions). The band plan is **table-driven with 5 factory region presets, and
index 1 is already a complete North-America plan** (AM 530–1710, FM 87.7–107.9).
The active region = **byte[1] of VIP DataFlash param block `0x71`** (loader
`0x326ce`, writer `0x33932`, band handler `0x335c0`, tables `0x577a0`/`0x57818`).
**The NA fix reduces to setting that one stored byte to `1`.** Full writeup,
decoded table, and mechanism in **`re-notes/vip-tuner-bandplan.md`**.

## Emulator validation of patched packages (2026-11-28)

Booted the patched **`std_plus_pss-6.5inch_5532NA_full_plus_media.tar`** (the
"everything" deliverable: `--tuner --media --full`) in the dmaniaa/rcd330-fw QEMU
emulator on the workstation, headless, and captured the HMI via QMP `screendump`. Build +
run recipe and gotchas are in the `reference-rcd330-emulator` memory.

What the boot establishes, by which processor runs the code:

| Patch | Runs in emulator? | Result |
|---|---|---|
| **`--full`** repack (kernel/u-boot/HMI/BT rewrapped) | yes (ARM Linux) | **Boots clean** — no kernel panic, no mount failure, HMI rendered (`gl_fb_shim` reached `eglSwapBuffers #2`, `rgb_nz=136284`, same progression as stock 5624). The full reflash assembly is structurally sound. |
| **`--media`** (FLAC/WAV/M4A/MP4 format mask) | yes (`opt/media`, ARM userspace) | **Live & md5-verified** — the running `opt/media` is `ffb2c6bc6023fbac688ca9ca9ba9b5b4` (= the standalone `opt_media_allformats.bin` deliverable), vs stock 5624's `e6c64a5bc21e0b3fe48d5d9408ef9feb`. |
| **`--tuner`** (NA band plan in `vipImage.bin`) | **no** — VIP is stubbed | **Not exercised.** FM presets read **82.4 / 82.6 MHz**, which is the `rcd330-vip` *stub's* default region (driven by `-global rcd330-vip.coding-hex=0E000440040013`), **not** the patched `vipImage.bin`. The emulator never executes VIP firmware, so the band plan still needs **real-hardware** checkout (consistent with Next-steps #3). |

Takeaway: the emulator is a valid bench for everything **north of the HMI↔VIP SPI
link** (HMI, tuner-page UI, RDS rendering, media stack) and deliberately blind to
everything **inside** the VIP (band plan, tuner DSP) — exactly the boundary the two
mod classes split along. It green-lit the one thing it can judge about the full
package: the repack boots and the media patch is in place, so a bad `--full`
assembly should hold no surprise on the bench.

### `--media` patch verified end-to-end with real files (2026-11-28)

Loaded real audio onto the booted patched system and drove the HMI to confirm the
media mask patch does what is claimed at runtime (not just the byte/md5 check above).

- **USB is not emulatable here.** QEMU's `fsl-imx6` instantiates only the USB *PHY*,
  not a host controller, and the `rcd330` machine has no PCI bus for the `usb-ehci`
  device model — so there is no QEMU USB bus to attach `usb-storage` to (kernel brings
  up an empty `fsl-ehci` root hub). The HMI corroborates it: the media **Source picker
  greys out "USB."**
- **SD card is the working stand-in.** The machine wires an SD card to uSDHC1
  (`mmcblk0`) via `run_rcd330.sh --sd <img>` / `-drive if=sd`. A FAT32 image with test
  clips hotplug-mounts through the firmware's **own** removable-media path
  (`mdev` rule `mmcblk0.*` → `/usr/bin/msc` → `/usr/bin/race_daemon`), landing at
  `/tmp/race/mount/base/0_0`, and surfaces as the selectable **"SD card"** source. USB
  sticks take the same `msc`/`race_daemon` path on real HW (they enumerate as `sd*`),
  so SD here faithfully exercises the same scanner.
- **Result (with an A/B control — stock vs patched, same SD, same `/Music` folder):**
  patched `opt/media` (`0x7ff`) **enumerates `TONE_FLAC.flac`, `TONE_M4A.m4a`,
  `TONE_WAV.wav` by name**; **stock `opt/media` (`0x483`) does not** — stock's `/Music`
  shows only `TONE_MP3.mp3` plus one "Error: File", and at the SD root stock lists
  only MP3 (playable) and FLAC (slashed/unplayable) with M4A/WAV/MP4 absent entirely.
  Since the mask gates which scanned files are exposed, this difference is directly
  attributable to the patch. **This confirms the enumeration/exposure layer only.**
- **Playback is NOT demonstrated and is not testable in this emulator.** Every track —
  patched *and* stock, FLAC included — shows the HMI's **slashed-note "unplayable"
  icon**, a now-playing time readout of `--:-- / --:--` (no duration), and a seek dot
  stuck at zero. That is the emulator's GStreamer backend failing to decode (the
  "External plugin loader failed" warning + missing codec helper `.so`s), independent
  of the patch. So actual FLAC/WAV/M4A **decode/playback still needs real hardware**,
  same category as the VIP band plan. (An earlier note here that "FLAC plays" was
  wrong — it had only entered play-mode; nothing decoded.)
- **Root-caused the decode failure (and half-fixed it).** Per-track the `media_player`
  pipeline (`source → typefinder → decoder → sink`) disposes from **READY** and the
  process respawns; MP3 fails too, so it is not format-specific. Two image gaps:
  (1) **`gst-plugin-scanner` absent** → GStreamer 0.10's out-of-process plugin
  introspection fails ("External plugin loader failed") → incomplete registry;
  (2) **proprietary Freescale codec libs absent** (`lib_mp3_dec_arm9_elinux.so`,
  `lib_mp3_enc…`, `lib_WMV789_dec…`) that the `libmfw_gst_*` plugins `dlopen`.
  Setting **`GST_REGISTRY_FORK=no`** in `/opt/launch.sh` (introspect in-process; no
  helper) **eliminated gap (1)** — the loader error went to zero and the open FLAC
  decoder (`libgstallgoflacdec.so`) loads — but **playback still fails**: tracks get
  no duration and the player auto-skips the whole playlist. Remaining blockers are
  structural: the missing proprietary codec libs (cannot ship), and QEMU's `fsl-imx6`
  has **no functional audio output** — `alsasink` targets the registered
  `Eagle2-platform` card but there is no SSI codec/DMA audio clock, so no sink consumes
  samples and the pipeline cannot reach PLAYING. Net: **audio playback is not
  achievable in this emulator** regardless of the patch; it needs real hardware.
- **Emulator weaknesses seen (dmaniaa build gaps, not the patch):** `/sbin/blkid` is
  absent from the rootfs (so `msc`'s `ID_FS_TYPE` falls back to `dummyfs`; the mount
  still succeeds); `/usr/bin/usb_mlc` has a busybox shell-syntax error; and proprietary
  GStreamer codec libs are missing (`lib_mp3_enc…`, `lib_WMV789_dec…`), which is why
  one track's title reads "Error: File" (metadata/decode fallback) even though it is
  still enumerated. FLAC surfaces cleanly because its decoder is open.
- **Headless HMI-driving recipe (reusable for the RDS-display fix):** no Qt faceplate
  needed. Press hardkeys by writing `BTN MEDIA 1` / `BTN MEDIA 0` to the VIP control
  socket (TCP 4444) — `rcd330_vip` enqueues them to the MMIO key FIFO that
  `hal_gpio_shim`'s `event0` thread turns into Linux `EV_KEY` (codes: MEDIA=2,
  VOICE=3, SETUP=4, PHONE=5, APP=10). Inject touch via QMP `input-send-event`
  (`abs` x/y in `0..0x7fff` scaled to 800×480, then `btn left` down/up) into the
  `atmel_mxt` model. Capture with QMP `screendump` (PPM → `magick`).

## Next steps

1. **Find the write path to param `0x71` byte[1]** — trace `0x33932`'s callers +
   the VIP KWP/UDS adaptation handler to see if a VCDS/diagnostic adaptation
   channel sets region. If yes → NA is a coding change, **no firmware patch**.
2. Confirm the AM **step** (9→10 kHz) and FM step travel with region index 1
   (seek/step logic reading `fee007f8`).
3. Fallback: patch `0x326ce` to force region = 1, repack `vipImage.bin`, flash via
   `vip_update:1`. **Validate on real hardware** (emulator stubs the VIP).
4. RDS: check whether SAF775x RDS/RBDS mode is region-gated by the same index.

## Real-hardware validation of the patches (2026-11-28)

The owner flashed the patched packages to his `5532` unit. Results:

### Band plan (`--tuner`) — WORKS (with a one-time caveat)
- FM now steps **200 kHz** (was EU 100 kHz) and AM would be 10 kHz — region 1 is
  active. The **step table** (previously §4.2 "unknown") is a third rodata table at
  **`0x577f0`** (`region*8 + band*2`, u16): region 1 = **FM 200 / AM 10**, region 0
  (EU) = 100 / 9. Readers: `0x33160` returns `START[region][band]` (`0x577a0`),
  `0x3317c` returns `STEP[region][band]` (`0x577f0`); `0x38288` computes
  `start + step*channel` (odd-tenth NA grid, correct).
- **Initial symptom:** FM stepped 0.2 on **even** tenths (88.0/88.2…) instead of the
  NA odd-tenth grid (87.9/88.1…). Cause: the tune/seek code does **not** re-snap the
  stored frequency to the band grid (direct-tune `0x335c0` only bounds-checks; apply
  `0x3164a` just stores). A frequency left over from EU mode keeps its 100 kHz phase.
- **Resolution (confirmed on hardware):** tuning **all the way around the band** (or
  seeking to a real station) re-anchors to `FM_start` = 87.700 MHz (`mod 200 = 100`,
  i.e. the NA odd grid), after which stepping stays on odd tenths. So the patch is
  functionally correct; a one-time band-wrap is the only post-flash action needed.

### Media `--media` (M4A) — "Error: File" is NOT the tag parser (corrected 2026-11-28)
- On hardware, with **media-allformats active** (`opt/media` mask `0x7ff`), an
  **AAC-in-MP4** `.m4a` still shows **"Error: File"** + the slashed "unplayable" icon
  and will not play. A `+faststart` remux also failed.
- **An earlier revision of this section (commit `a80db44`) claimed the cause was
  `race_m4a_tag_parser` rejecting valid AAC and shipped a 4-byte "fix". That was
  wrong, and is retracted below.** The claim came from reading the decompiler's
  terminal `return 10/6` path; a dynamic test disproved it.
- **Dynamic test (definitive):** the *actual shipped* `librace_iface.so` was run under
  user-mode QEMU (`qemu-arm -cpu cortex-a9`, `QEMU_LD_PREFIX=`the firmware rootfs,
  `dlopen(RTLD_LAZY)` to tolerate the host-process symbol `eDevMgrCddaReadFile`) via a
  small harness that calls the exported `race_tpm_get_taginfo(file, mode, format,
  taginfo)`. Against the owner's **real files**, including the exact `track06.m4a`
  that errors on the unit:
  - **stock** `race_m4a_tag_parser` **returns 0 (accept)** for every real `.m4a` —
    both AAC and ALAC — and extracts the tags correctly (title/artist/album/year).
  - It reports a valid codec id (`taginfo[0xc]=0x2`) and audio offset/length for all
    of them; AAC and ALAC look identical and well-formed to the scanner.
  - The `return 6` seen first was a **harness artifact**: calling with an empty tag
    mask (`taginfo[0]=0`) takes a no-extraction path that falls to the reject code.
    With any realistic tag mask (how the real scanner calls it) the result is 0.
  - stock vs the patched lib: **both return 0** for all real files → the patch is a
    **proven no-op**. It has been dropped from the deliverable, and the
    `…-m4afix.tar` package is retired in favour of `…-media-allformats.tar`.
- **So the parser/scan path is fully exonerated** (mask OK, return 0, codec 0x2, tags
  read). The only remaining layer that can produce "Error: File" is the one neither
  this harness nor the QEMU *system* emulator can exercise: **`media_player`'s
  GStreamer-0.10 playback pipeline** (`aiurdemux` → `mfw_aacdecoder`, routed by
  `race_mp_config.xml`). The browser crossed-note is the UI marking the track after
  the play attempt fails. The emulator cannot reach this (no Freescale codec libs, no
  audio sink), so it only ever manifested as "enumerates but will not play".
- **Emulator screencast (2026-11-28) pinned "Error: File" to the decode stage.** With
  the `media-allformats` SD mounted, every format enumerated and showed tags (incl.
  the real `track06.m4a`, full ARTMS/Hyper-Ego tags, normal un-crossed icon) —
  then each track **flipped to "Error: File" only after the playback attempt failed**
  (the emulator has no Freescale codec libs / audio sink, so *everything* fails decode
  here), and once the whole list had failed the HMI showed **"Error: SD card"** (no
  playable files). So "Error: File" is emitted by the **player after decode fails**,
  not by the scanner — confirming the gate is the decode pipeline. On real hardware the
  codecs exist (mp3/etc. play), so the m4a-specific failure is a decode-*routing*
  problem for the MP4 family, which is what to chase next. Also found: **WavPack `.wv`
  does not enumerate at all** (no `wavpackdec`/demuxer role in `race_mp_config.xml`) —
  it is unsupported; `media-formats-table.md` corrected.
- **Next step (no hardware needed):** statically RE how `media_player` builds its
  pipeline for an `.m4a` and check `race_mp_config.xml` routing, to find why
  `aiurdemux`/`aacdec` bails on these specific files.

### M4A playback CONFIRMED WORKING on real hardware (2026-12-02)

The `--ffmpeg-media` fix (Debian `qtdemux` never registering MP4 typefind, fixed via a
`patchelf`-injected shim; routes decode through `ffdec_aac` per `race_mp_config.xml`
`platform=opensource`) is validated on the owner's real `5532` unit, not just the emulator.

- Flashed `builds/std_plus_pss-6.5inch_5532_ALL-PATCHES_full.tar` (AP_VER `5.9.9.11`:
  tuner + media-allformats mask + Korean font + the ffmpeg-media fix + per-invocation
  numbered diagnostic logging). The owner sent back `logs-01.tar.gz` — 5 numbered
  `gst_NNNN.log`/`app_NNNN.log` pairs from one folder containing a mix of WMA, FLAC,
  and M4A files.
- `gst_0004.log` is definitive: **`track06.m4a` — the exact file that showed
  "Error: File" in the 2026-11-28 note above** — now gets claimed by `qtdemux`
  (fourcc `mp4a`) and decoded by `ffdec_aac` (`gst_ffmpegdec_audio_frame`), streaming
  real audio sample buffers in real time (reached sample 449 of 7625, ~10.4s into the
  track, at ~11s of wall-clock log time — i.e. actually playing audio, not just
  discovering the format). `gst_0005.log` shows a second M4A
  (`33 목소리 (Voice).m4a`) doing the same.
- The other three invocations in the same batch (`app_0001`–`0003`) were WMA/FLAC
  attempts that failed for their own unrelated, already-known reasons (WMA's separate
  hard-float-parser issue; FLAC's proprietary decoder `.so` missing) — confirming the
  M4A fix does not regress anything and that this folder's scan attempted every file in
  it regardless of format.
- **New open issue surfaced by this same test, NOT yet root-caused:** the owner reports M4A
  "does not get detected unless there is an mp3 or other originally playable filetype on
  the drive" — i.e. a separate enumeration/browse-time gate on top of the now-working
  decode path. This cannot be the already-identified `opt/media` format-mask byte (this
  build's mask is `0x7ff`, and the emulator A/B test above already showed `0x7ff`
  exposing M4A with zero other formats present on the SD card). Not yet reproduced in
  a log — this batch's folder had WMA+FLAC+M4A mixed together, so it does not isolate
  the claim either way. Next: get an exact repro (M4A-only folder, confirm whether the
  file is simply missing from the browse list vs. some other symptom), then find and
  RE whichever code actually builds the browse list — the `opt/media` mask's
  *consumer* function has never been located/decompiled, only the mask bytes
  themselves were diffed.

> **Reusable capability:** any firmware ARM `.so` function can now be exercised against
> real inputs in seconds — cross-compile a `dlopen`/`dlsym` harness with `zig cc
> -target arm-linux-gnueabi.2.13` and run it under `qemu-arm -cpu cortex-a9` with
> `QEMU_LD_PREFIX` pointing at the `build/cache/<fw>/stage` rootfs. Use `RTLD_LAZY` so
> plugin-style libs with host-supplied symbols load. This is what falsified the
> parser theory; keep it for the `media_player` pipeline work.

### Packaging gotcha (partial-flash / middleware packages)
A minimal `middleware_update` tar is rejected with **"the meta info file could not be
read"** unless it matches the stock `VariantConflictByPass` partial-flasher shape:
- `config.txt` lists overlay dirs **one per line** (`[file]:[opt]` then `[file]:[usr]`),
  NOT space-separated on one line (the old docs showed the wrong form).
- The tar must include explicit **directory member entries** (`opt/`, `usr/`,
  `usr/lib/`, `script/`) — tarring individual files without parent-dir entries fails.
- Stock uses `ustar` format, root ownership; both GNU and ustar parse, but dir
  entries are mandatory. `tools/rcd330_patcher.py build_minimal` was fixed to emit
  these (dir entries + `USTAR_FORMAT` + uid/gid 0).

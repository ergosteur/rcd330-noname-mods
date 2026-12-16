# VIP tuner band plan — reverse-engineering result

**Goal:** make the RCD330 use the North-American AM plan (530–1710 kHz, 10 kHz
steps) and FM plan, instead of the EU/ROW plan it ships with.

**Headline result:** the AM/FM band plan is **table-driven inside the RH850 VIP
firmware** (`vipImage.bin`), with **five factory region presets — and index 1 is
already a complete North-America plan.** Which preset is active is chosen by a
**single stored byte** (DataFlash parameter block `0x71`, byte `[1]`). So the fix
reduces to setting that one byte to `1`, not patching frequency constants.

> Derived by Ghidra decompilation of `vipImage.bin` (RH850 / `V850:LE:32:v850e3v5`,
> loaded at base 0 so file offset == address). Our `5532` image is byte-identical
> to the `5624` build the `dmaniaa/rcd330-fw` project decompiled, so addresses
> match that project's. Reproduce command at the bottom.

---

## 1. The band-plan tables (VIP `.rodata`)

Two parallel tables, both indexed by the region variable `DAT_ram_fee007f8`:

- **Band START** @ **`0x577a0`**, 16-byte stride: `+0` = FM start (kHz, u32),
  `+4` = AM start (kHz, u32).
- **Band SPAN/max** @ **`0x57818`**, 8-byte stride: `+0` = FM span (kHz, u16),
  `+2` = AM span (kHz, u16). (end = start + span.)

Decoded entries (only indices 0–4 are valid; 5–7 are padding/garbage):

| idx | FM band | AM band | Region |
|---|---|---|---|
| 0 | 87.5–108.0 MHz | **531–1602 kHz** | EU / ROW |
| **1** | **87.7–107.9 MHz** | **530–1710 kHz** | **North America** ✅ |
| 2 | 87.0–108.0 MHz | 531–1602 kHz | EU variant *(default fallback)* |
| 3 | 76.0–90.0 MHz | 522–1710 kHz | Japan |
| 4 | 76.0–108.0 MHz | 531–1602 kHz | Japan-wide / world |

(FM start stored in kHz, e.g. `87500`; the ETM tune handler enters FM in 10 kHz
units and multiplies by 10 before subtracting the start. AM is in kHz directly.)

**Index 1 is exactly the target NA plan** (AM 530–1710, FM 87.7–107.9). It is a
complete factory preset, so selecting it should also bring the correct AM **step**
(10 kHz) and FM step — these are tied to the region preset, not stored in the
start/span tables above. *(Step value location still to be confirmed — see §4.)*

## 2. The band/frequency handler — `FUN_000335c0` (`0x335c0`)

The ETM test-mode tuner handler (callers `0x21f9a` adaptation dispatcher,
`0x2305c`). It reads the tables indexed by `DAT_ram_fee007f8`:

- FM set: `offset = entered_freq*10 - FM_start[fee007f8]`, bounds-checked against
  `FM_span[fee007f8]`.
- AM set: `offset = entered_freq - AM_start[fee007f8]`, checked against
  `AM_span[fee007f8]`.

So the whole tuner's notion of "what band am I on and what are the limits" flows
from `DAT_ram_fee007f8`.

## 3. Where the region byte comes from — DataFlash param `0x71`

- **Reader / parser: `FUN_000326ce`** (runs at init). It reads an 84-byte
  (`0x54`) config block, parameter id **`0x71`**, from VIP DataFlash via the
  generic NVM read dispatcher `FUN_000183f8`, then:
  - `DAT_ram_fee007f8 = clamp(block[1], 0..4, else 2)` — **region index = byte[1]
    of block `0x71`** (values ≥5 fall back to 2 = EU).
  - byte[0]→`fee008b4` (band), byte[2]→`fee00800`, byte[3]→`fee007fc`,
    byte[4]→`fee01038`, byte[5]→`fee0103c`, bytes[6..11]→`fee00804[]`,
    bytes[12..]→`fee0081c[]` (36× u16 = stored presets).
  - If the block read fails, defaults region to **2** (EU variant).
- **Writer: `FUN_000033932`** — the exact mirror: packs
  `[band, region, …, presets]` back into an 84-byte buffer and writes it to
  DataFlash param `0x71` via the write dispatcher `FUN_000018338`. Callers include
  tuner-state-change and adaptation paths (`0x1c46a`, `0x32c10`, `0x3345e`,
  `0x37db2`, …).

So **region persists in DataFlash block `0x71` byte[1]**, and any path that calls
`0x33932` after changing `fee007f8` will persist a new region.

## 4. Open questions / next steps

1. **Cleanest fix — is there a diagnostic/VCDS adaptation channel that writes
   region?** Trace the callers of the writer `0x33932` and the VIP KWP/UDS
   adaptation-write handler to see whether an adaptation channel sets
   `fee007f8`/block `0x71`. If yes, North America is a **coding/adaptation change,
   no firmware patch** — the ideal outcome.
2. **Confirm the AM step (9→10 kHz) and FM step** are carried by region index 1
   (find the seek/step logic that reads `fee007f8`). Near-certain given idx 1 is a
   full factory NA preset, but verify.
3. **Fallback — firmware patch:** if no runtime channel exists, force region in
   `0x326ce` (e.g. make it load index 1, or change the default), repack
   `vipImage.bin`, and flash via the `vip_update:1` path. **Validation is on real
   hardware** — the dmaniaa emulator stubs the VIP and won't run a patched image.
4. **RDS:** once AM band is on NA, check whether the SAF775x RDS/RBDS mode is
   region-gated by the same index (NA uses RBDS).

## 5. The "default to North America" firmware patch (code done; NOT yet flash-ready)

Since region is only ever set by the boot loader `0x326ce` (and index 1 is a full
factory NA preset), forcing `fee007f8 = 1` there makes the whole firmware behave as
a factory NA unit. Two in-place, same-length byte patches to `vipImage.bin`
(RH850, base 0 → file offset == address):

| Offset | Before (bytes) | After (bytes) | Effect |
|---|---|---|---|
| `0x3277e` | `e2 17 1e 13` (`cmovgt 0x2,r2,r2`) | `01 12 00 00` (`mov 0x1,r2 ; nop`) | **success branch**: region = 1 (was `clamp(block[1])`) |
| `0x326ee` | `02 2a` (`mov 0x2,tp`) | `01 2a` (`mov 0x1,tp`) | fallback branch: region = 1 (was 2) |

5 bytes total. **Verified** by re-decompiling the patched image — the success
branch now disassembles to:
```
0x3277e: mov 0x1,r2        ; region = 1
0x32780: nop
0x32786: st.w r2,0x7f8[tp] ; DAT_ram_fee007f8 = 1  → North America
```
Patched image saved at `extracted/vipImage_NA_region1.bin` (md5 `8acacccb6b64`;
5 bytes differ from stock `6ab4e48a9f6d`). This forces NA on every boot regardless
of the stored coding byte — and because index 1 is a complete preset, it should
also bring the 10 kHz AM step and NA FM grid (they key off `fee007f8` too).

> **Note:** the bare code-patched image `extracted/vipImage_NA_region1.bin` has a
> stale checksum trailer. The flash-ready image (patch + recomputed checksum) is
> `extracted/vipImage_NA_region1_checksummed.bin` — see §6. Use that one.

### Evidence
Key decompiled functions kept in the private working copy, not published (`0x335c0` band
handler, `0x326ce` region loader, `0x33932` region writer, `0x183f8`/`0x18338` NVM
read/write dispatchers) + `functions_index.json` (address↔name for all 2824). Full
12 MB decompile and both images kept locally under `extracted/` (gitignored).

## 6. Flashing mechanism & packaging (VIP-only update)

From dmaniaa's RE of `opt/sysupdate` (`docs/firmware-packaging-and-update.md`):

- **Packages are flat, unsigned, unencrypted tarballs. `opt/sysupdate` verifies NO
  cryptographic signature and NO CRC over `vipImage.bin`** in standard upgrade
  mode — it just `tar -x`'s the members and `rcS` flashes `vipImage.bin` over SPI
  to the VIP. So the Linux side will not reject a patched image.
- Validation it *does* do: requires `config.txt`, `opt/stdplus.ini`, `script/`
  present; checks `[Upgrade] PACK_TYPE = VW_PQ_PSS`; and **requires the package
  `AP_VER` to differ from the currently-installed `AP_VER`** — so our package must
  bump/alter `AP_VER` or it's treated as already-installed and skipped.
- A **VIP-only package** is therefore: `config.txt` with `vip_update:1` (others 0),
  a minimal `opt/stdplus.ini` (PACK_TYPE `VW_PQ_PSS`, changed `AP_VER`), a `script/`
  dir (minimal before/after hooks), and the patched `vipImage.bin`. Leaves the
  Linux/HMI side untouched. (The `VariantConflictByPass` package proves partial
  updates flash.)

### Target image
The patch is against VIP **`6ab4e48a9f6d`**, shared byte-identical by builds
**5516, 5518, 5532, auto210, 5624**. The owner's unit is believed to be **5532** (to be
confirmed) — same VIP — so the patched image applies directly. If the unit turns
out to run a different VIP (`5614`=`5161…`, older=`6dca…`, Škoda=`cb75…`), the
5-byte patch must be re-derived at the equivalent addresses for that image.

### VIP flash loader — REVERSED (2026-11-27); image is flash-ready

Decompiled the stage-1 flash loader (`0x8000..0xffff`, reset `FL_RESET_handler`
`0xca82`). Findings:

- **Recoverable — low brick risk.** The loader relocates to RAM (`0xca82`→crt0
  `0xcb86` + `0xcb5a` enables flash-control regs `0xffff9000`) and its flash-write
  loop (`0xac34`) writes/erases **only the application region `0x10000..0xeffff`**
  (progress is computed as `(addr-0x10000)/0x2666`, loop ends past `0xeffff`). It
  **never writes the boot manager (`0x0..0x7fff`) or itself (`0x8000..0xffff`)**,
  and the download protocol (`0xe70c`/`0xe86e`/`0xdba0`) bounds-checks every write
  address to the APP region (out-of-range → error code 4). So a bad/interrupted/
  rejected VIP flash leaves the loader intact and re-flashable — same risk profile
  as a normal factory VIP update.
- **The 12-byte trailer is three `acc2` checksums** (`acc2` = sum of big-endian
  32-bit words; identical algorithm on the VIP side `FUN_000acc2` and the Linux
  side `sysupdate` `FUN_00013da0`). Confirmed exactly against stock:
  - word0 `0xe606b7c2` = `acc2(0x0..0x8000)` (boot manager) ✅
  - word1 `0xbddf0d92` = `acc2(0x10000..0x100000)` (APP stage) ✅
  - word2 `0x801f1264` = **`acc2(0x0..0x100008)`** — the whole image minus the
    last 4 bytes (so it covers word0+word1 as data) ✅
- **What actually enforces it:** `sysupdate`'s `ReadVipImage` (`FUN_00014638`)
  computes `acc2(file[0 .. len-4])` and compares it to the **last 4 bytes**
  (`= word2`). A mismatch → "checksum error" → package rejected. So **word2 is the
  gate**, and it covers everything including word1 — meaning word1 must be fixed
  *before* word2 is computed.

### Flash-ready image

`extracted/vipImage_NA_region1_final.bin` (**md5 `79bb226c982c`**) = stock
`6ab4e48a9f6d` + the 5-byte region patch, then **word1 recomputed** (`0xbddf0d92`→
`0x9fcb2b8d`, APP sum) and **word2 recomputed** (`0x801f1264`→`0x43f74e5a`, whole-
image sum). **13 bytes differ from stock** (5 code + 4 word1 + 4 word2). Verified
to pass **both** checks: the VIP per-stage APP sum (word1) *and* the Linux
`ReadVipImage` whole-image sum (word2). Stock kept at
`extracted/vipImage_5624_stock.bin` for recovery.

> An earlier image (`caa943…`) recomputed only word1 and would have **failed**
> `ReadVipImage` — caught by decompiling the Linux validator. Use `79bb226c982c`.

Residual caveats: still modifies the power/CAN/watchdog MCU — flash with stable
power, keep the stock image to reflash; "region 1 ⇒ 10 kHz step" is near-certain
(same `fee007f8` drives it) but not exhaustively traced. Validate on real hardware.

## 7. Packaging & deliverables

`sysupdate` package rules (decompiled `IsPackageValid 0x147fc`, `ParseConfigFile
0x10fac`, `CompareVersion 0x11f70`): flat unsigned tar needing `config.txt`,
`script/`, `opt/stdplus.ini`, and (for `vip_update:1`) `vipImage.bin`;
`PACK_TYPE=VW_PQ_PSS`; **`AP_VER` must merely *differ* from installed** (higher or
lower both pass — so no version-poisoning); `[file]` entries only parsed when
`middleware_update:1`.

Built packages (on the NAS, `Firmware/VW/RCD330-NA-region1-builds/`, and under
`extracted/deliverables/` locally — both gitignored). **Six combos** =
{NA band plan only, media only, both} × {minimal, full reflash}; all mutually
exclusive, each with a distinct `AP_VER` so `sysupdate` accepts it:

| Package | band plan | media | flashes | `AP_VER` |
|---|:--:|:--:|---|---|
| `…_NA-VIPonly_region1.tar` | ✅ | — | VIP only | 5.9.9.8 |
| `…_5532NA_full_region1.tar` | ✅ | — | full + VIP | 5.9.9.8 |
| `…_media-allformats.tar` | — | ✅ | `opt/media` only | 5.9.9.7 |
| `…_5532_full_media-allformats.tar` | — | ✅ | full + `opt/media` (stock VIP) | 5.9.9.4 |
| `…_NA-region1_plus_media.tar` | ✅ | ✅ | VIP + `opt/media` (surgical) | 5.9.9.6 |
| `…_5532NA_full_plus_media.tar` | ✅ | ✅ | full + VIP + `opt/media` | 5.9.9.5 |

Patched VIP = `79bb226c982c`; patched `opt/media` = `ffb2c6bc6023`. Stock recovery
images (`vipImage_STOCK_...`, `opt_media_STOCK_...`) + `README.md` + `MD5SUMS.txt`
alongside. The NAS `README.md` has the authoritative matrix.

## 8. Emulator confirmation with the real VIP image (2026-12-15)

Confirmed in the emulator, with the real `vipImage.bin` running in rcd330-fw's RH850
QEMU (`EMU_VIP=real`): the tune knob was turned a full lap round each band
(`tools/emu/ui_bandplan.sh`, one band per boot) and every frequency the VIP reported was
logged. Same firmware build (5.9.9.28) and same coding in all runs; only the VIP image
differs. The laps wrap edge to edge with one constant step, so each row is the complete
plan, not a partial grid.

| VIP image | FM | AM |
|---|---|---|
| stock (md5 `6ab4e48a9f6d...`) | 87.0 - 108.0 MHz, 0.1 MHz steps (211 channels) | 531 - 1602 kHz, 9 kHz steps (120 channels) |
| NA patch (md5 `79bb226c982c...`) | 87.7 - 107.9 MHz, 0.2 MHz steps (102 channels) | 530 - 1710 kHz, 10 kHz steps (119 channels) |

Both start from a fresh VIP data flash at 88.3 MHz; on the NA image the first step lands
on 88.1 (odd tenths), so the grid is anchored to 87.7 from the first detent in this
set-up. This agrees with the car result (NA band plan confirmed on hardware). Runs:
`run_bp3_na`, `run_bp3_stock` (FM), `run_bp_na2`, `run_bp4_stock_am` (AM). How the
emulator got to the point where the tuner responds at all is in `docs/reproducing.md`
("Why real-VIP mode stalled").

Repeated 2026-12-16 on the two builds of release v0.1.0, each with its own VIP image as
packaged (not an image swapped in): 5.9.9.41 (`--tuner`) gave FM 87.7 - 107.9 MHz in
0.2 MHz steps (102 channels) and AM 530 - 1710 kHz in 10 kHz steps (119 channels);
5.9.9.42 (no `--tuner`, VIP image identical to stock) gave FM 87.0 - 108.0 MHz in 0.1 MHz
steps (211 channels) and AM 531 - 1602 kHz in 9 kHz steps (120 channels). Runs
`run_f_na_fm`, `run_f_na_am2`, `run_f_row_fm`, `run_f_row_am`; logs kept outside git in
`test-media/screenshots/v0.1.0/`. The first AM attempt on 5.9.9.41 (`run_f_na_am`)
logged nothing: in that boot the RADIO press went from band 1 to band 2 and never reached
AM, so the sweep had nothing to record. The repeat switched normally.

## Reproduce

```sh
# our vipImage.bin (from 5624 or 5532 — byte-identical, md5 6ab4e48a9f6d), base 0:
GHIDRA=~/Apps/ghidra_12.2_PUBLIC JAVA_HOME=~/Apps/jdk-25.0.5+8 \
"$GHIDRA/support/analyzeHeadless" <proj_dir> vip \
  -import vipImage.bin -loader BinaryLoader -loader-baseAddr 0 \
  -processor V850:LE:32:v850e3v5 \
  -scriptPath ~/github/rcd330-fw/tools/ghidra \
  -preScript VipSetup.java -postScript VipExport.java out=<decompiled_out_dir>
# Then inspect functions 0x335c0 (band handler), 0x326ce (region loader),
# 0x33932 (region writer), and the tables at 0x577a0 / 0x57818.
```

Key functions/addresses: band handler `0x335c0`; region loader `0x326ce`; region
writer `0x33932`; NVM read/write dispatchers `0x183f8` / `0x18338`; band tables
`0x577a0` (start) / `0x57818` (span); region var `fee007f8`; DataFlash param `0x71`.

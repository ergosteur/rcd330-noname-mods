# Unit runtime reference

The live runtime environment of the RCD330 unit, for development and
reverse-engineering: kernel, board, flash layout, framebuffers, input devices,
loaded modules, the tools present on the unit, the `/opt` firmware inventory, the
running processes, and the interrupt map.

Everything here is a point-in-time dump taken on **2026-12-19** from the live unit
over the USB-Ethernet SSH shell (`docs/usb-ethernet-remote-shell.md`). It is a
snapshot of one running unit, not a specification; a future firmware build or a
different board revision may differ. All facts below are confirmed from that dump
unless marked as a hypothesis. No unit identifiers (serial / VIN / Bluetooth / MAC
/ coding) are recorded here; the board strings below are model-level.

Related: `docs/homebrew-launcher.md` (the framebuffer / input use and the audio
notes), `docs/reproducing.md` (build and emulator harness), and the input-code map
in `reference_rcd330_input_map` / `docs/homebrew-launcher.md`.

## Kernel / CPU / board

- Kernel: `Linux 3.0.35-5.1.10-g3847f9f #10 SMP PREEMPT`, built Tue Mar 14 2017,
  `armv7l`.
- CPU: ARMv7 Processor rev 10 (v7l), Cortex-A9 (CPU part `0xc09`, implementer
  `0x41`). Features: `swp half thumb fastmult vfp edsp neon vfpv3`. One core online.
- Hardware: "Visteon (Freescale i.MX 6Quad/DualLite/Solo) eagle Board",
  Revision `61013`.
- RAM: `MemTotal` 432800 kB (~432 MB).
- Boot cmdline:
  `console=ttymxc3,115200 ubi.mtd=2 root=ubi0:rootfs rootfstype=ubifs ro lpj=7905280 quiet uboot_version=1.4.1-gafa5248`
  — rootfs is read-only (`ro`), console is on `ttymxc3`.

## Flash layout (`/proc/mtd`)

Erase size `0x20000` (128K) on all partitions.

| mtd | Name | Size | Note |
|---|---|---|---|
| mtd0 | `bootloader` | `0x400000` (4M) | |
| mtd1 | `nand.kernel` | `0xc00000` (12M) | |
| mtd2 | `nand.rootfs` | `0xd000000` (208M) | the UBIFS root (`ubi.mtd=2`, `root=ubi0:rootfs`) |
| mtd3 | `pss1` | `0xa00000` (10M) | persistent settings store |
| mtd4 | `pss2` | `0xa00000` (10M) | persistent settings store |
| mtd5 | `logo` | `0xc00000` (12M) | |

Block devices: `mtdblock0`–`mtdblock5`; `sda`/`sda1` = the USB mass-storage stick
(`sda1` ~32 GB FAT). The SD card, when inserted, is `mmcblk0`.

## Framebuffers

| Device | Name | bpp | virtual_size | stride | Role |
|---|---|---|---|---|---|
| fb0 | `DISP3 BG` | 32 | 800x960 | 3200 | Main (background) plane — double-buffered via page flip (960 = 2x480); the plane homebrew draws to. |
| fb1 | `DISP3 FG` | 16 | 800x1440 | 1600 | Overlay (foreground) plane; can be made the opaque top plane so content on it sits above hmi's fb0 output. |

## Input devices

| Device | Driver | Detail |
|---|---|---|
| event0 | `matrix-keypad` | `EV=13`, KEY bitmap `0x7e` (codes 1–6), reports `EV_MSC` |
| event1 | `atmel_mxt_ts` | T100 multi-touch touchscreen, i2c-3 addr `0x4b` |
| /dev/tuner_knob | GPIO | char device, GPIO irq "tuner_knob" |

The input-code map (which code is which faceplate key) is in
`reference_rcd330_input_map` / `docs/homebrew-launcher.md`.

## Loaded kernel modules

`asix` (USB-Ethernet), `g_iap_ncm_audio` (iAP USB gadget), `cdc_ncm`, `usbnet`.

## Tools available on the unit (for dev/RE)

The useful part of what is present on the unit.

| Tool | Path / form | Use |
|---|---|---|
| `gdbserver` | `/usr/bin/gdbserver` | remote debugging of firmware processes from a workstation with a cross-gdb |
| `devmem` | busybox | physical memory / register peek-poke |
| `memtool` | `/opt/memtool` | register tool |
| `i2cdetect` | `/opt/i2cdetect` (also in `/opt`) | I2C bus scan |
| `ts_calibrate` | `/usr/bin` | touchscreen calibration, writes `/etc/pointercal` |
| `lsof` | | open-file listing |
| `md5sum` / `sha1sum` | `/bin` | checksums |
| `sha256sum` | busybox applet | not symlinked in PATH; may need `busybox sha256sum` |
| `strings` | | |
| `fbset` | | framebuffer mode query/set |
| `insmod` / `modinfo` / `modprobe` | | kernel module handling |
| `adb` | | |
| `aplay` / `aserver` | | audio |
| `gst-launch-0.10` / `gst-inspect-0.10` | mode `0644`, run via `/lib/ld-linux.so.3` | GStreamer 0.10 |
| `media_player` | | the firmware media player |
| `kobs-ng` | | |
| `ubiupdatevol` / `ubiformat` | | UBI flashing |

A full busybox is installed (`ash`, `vi`, `awk`, `sed`, `tar`, `nc`, `telnet`,
`udhcpc`, etc.).

Absent / notable:

- **No `strace`.**
- **No full `gdb`** — only `gdbserver` (debug from a workstation with a cross-gdb).
- **No `amixer` / `alsamixer` / `alsactl`**, and the cards expose zero ALSA controls
  anyway (see the audio notes in `docs/homebrew-launcher.md`). Volume / EQ / routing
  are not ALSA mixer controls on this unit.

## `/opt` inventory (firmware apps and libs)

- **UI / core:** `hmi`, `media`, `audio_proc`, `vmf`, `vgw`, `pwr_agent`, `mfid`,
  `pss`.
- **Connectivity / projection:** `bt`, `exlap`, `connect_mgr`, `carplayd`,
  `carplay_App`, `carlife_daemon`, `iap2d`, `aap_adapter` (Android Auto),
  `md_adapter`, `mdnsd`, `aoa_adapter`.
- **Diagnostics / update:** `diag`, `diag_eol`, `sysupdate`, `memtool`, `i2cdetect`,
  `screenshot`.
- **Kernel modules:** `asix.ko`, `cdc_ncm.ko`, `usbnet.ko`, `g_ether.ko`,
  `g_file_storage.ko`, `g_hid.ko`, `g_iap_ncm_audio.ko`, `g_iap_ncm_eap.ko`.
- **Assets / config:** `gresfiles`, `gstplugins`, `licenses`, `stdplus.ini`,
  `feature_config.ini`, `config`, `data`.
- **Scripts:** `launch.sh`, `launch_aa.sh`, `start_carplay.sh`, `start_carlife.sh`,
  `start_mdnsd.sh`, `clear-cache.sh`.
- **Homebrew (ours):** `hb_launcher`, `hb_net.sh`, `hb_envdump.sh`, `dropbearmulti`.

## Running processes (architecture)

`init` →

- **System:** `vmf`, `pwr_agent`, `sysupdate`, `mfid`, `vgw`, `hmi`, `media`,
  `audio_proc`, `pss`, `bt`, `exlap`, `devicemanager`, `diag` / `diag_eol`,
  `screenshot`, `mdnsd`, `connect_mgr`.
- **Projection:** `carplay_App`, `carplayd`, `iap2d`, `aap_service` /
  `AAP_Application`.
- **Storage:** `race_daemon` (per-drive USB mount handler), `usb-storage`.
- **Our stack:** `hb_launcher`, `dropbear` (from the net app).

A `getty` runs on `ttymxc3` (the serial console).

**Hypothesis (not yet verified): `/opt/audio_proc` is the audio routing / volume
processor.** It is almost certainly the non-ALSA path that manages the VIP/DSP
source selection and volume. This makes it a prime RE target for the
audio-routing questions, since volume / EQ / routing are not ALSA mixer controls on
this unit (see "Tools available" above and `docs/homebrew-launcher.md`). Not
confirmed by tracing yet.

## Interrupts of note (`/proc/interrupts`)

| IRQ | Source | Note |
|---|---|---|
| 35 | `VPU_JPG_IRQ` | video decode (JPEG) |
| 37 / 38 | `imx-ipuv3` | display controller |
| 44 | `VPU_CODEC_IRQ` | video decode (codec) |
| 82 | `asrc` | sample-rate converter |
| 63 / 64 | `spi_imx` | the VIP link |
| 67 / 68 / 70 | `imx-i2c` | I2C buses |
| 283 | `atmel_mxt_ts` | touchscreen (GPIO) |
| 340 / 341 | `matrix-keypad` | faceplate keys (GPIO) |
| 344 | `tuner_knob` | tuner dial (GPIO) |
| 75 | usb / `ehci` | USB host |
| 54 | `mmc0` | SD slot |

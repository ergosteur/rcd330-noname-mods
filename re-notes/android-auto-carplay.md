# Android Auto and CarPlay (App-Connect): architecture, wireless feasibility, defects

Static analysis only. Nothing in this document was run on a unit or in the emulator.

- **Firmware examined**: stock `std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar` (`AP_VER=5.9.9.9`) and the
  extracted 5624 root filesystem of the upstream emulator project (`AP_VER=8.8.9.1`).
- **Tools**: `strings`, `readelf`, `nm`, rizin 0.9.1 disassembly, Ghidra pseudocode for two
  functions (`pwr_agent` `0xd59c`, `iap2d` `0xfdc8`), and a small ELF table reader.
- **Upstream references** (clone of `dmaniaa/rcd330-fw`, `origin/main` at `cc82dfa`), cited by path
  and not restated: `docs/architecture.md`, `docs/ipc-and-vgw.md`,
  `docs/bugs/android-auto-echo-ecnr.md`,
  `docs/decompiled/5624/services/{AAP_Application,carplay_App,carplayd,iap2d,mfid,connect_mgr,libCarPlayAudio,libCarPlayPlatformSystem,bt,audio_proc}/README.md`,
  `docs/diff-5624-vs-{5532,5606,8599,rcd780,rcd360-pro2}.md`.

## Summary

| Question | Answer | Status |
|---|---|---|
| Wireless CarPlay code present | Fragments only: iAP2 Wi-Fi configuration and out-of-band Bluetooth pairing messages in `iap2d`/`libiap2.so`, a dead `./wifi` process slot in `pwr_agent`. No Wi-Fi process, driver, supplicant or access-point daemon; the kernel is built without wireless and without Bluetooth | Confirmed |
| Wireless Android Auto code present | No trace | Confirmed (string and symbol level) |
| Wi-Fi hardware or driver in the unit | None in the kernel; one stale SDIO `ath6kl.ko` that cannot load | Confirmed |
| USB Wi-Fi/Bluetooth dongle to enable wireless CarPlay | Not realistic; blockers ranked under [Dongle feasibility](#dongle-feasibility) | Assessment |
| Commercial wireless adapter that presents itself as a wired iPhone | Needs no firmware change as far as the wired path shows | Consistent with findings, not tested |

## Firmware versions and binary identity

**Confirmed.** Every App-Connect binary, script and configuration file compared is byte-identical
between the 5532 tar used by this project and the 5624 stage: `carplayd`, `carplay_App`, `iap2d`,
`mfid`, `mdnsd`, `connect_mgr`, `pwr_agent`, `bt`, `audio_proc`, `hmi`, `aoa_adapter`,
`md_adapter`, everything under `opt/AndroidAuto/`, `libAirPlay*.so`, `libCarPlay*.so`,
`libiap2.so`, `libmfi.so`, `libdns_sd.so`, all `opt/*.ko`, `mirrorlink/*.ko`, all `opt/*.sh`,
`etc/aap_system_attributes.xml`, `etc/asound.conf`, `etc/mdev.conf` (SHA-256 compared file by
file). The kernel is identical too (`kernelImage` payload equals the 5624 `zImage`, SHA-256
`a89abd9b…064a`). Function addresses quoted for 5624 in the upstream documents therefore apply to
this project's 5532 unchanged.

**Disagreement with upstream.** `docs/diff-5624-vs-5532.md` reports 13 differing core binaries.
That comparison used a different "5532" package (the upstream text attributes it to
`rcd330plus.com`). For the tar on this project's share only `opt/stdplus.ini`, `etc/profile` and
`usr/bin/msc` differ in `opt`, `etc` and `usr` (plus files added by the emulator build). The full
5532/5624 comparison is outside this document.

## Process and library map

### Start-up

**Confirmed** (`opt/launch.sh`, `pwr_agent` client table at `0x1b630`, 0x18 bytes per entry, names
at `0x1ba9c`, quiet command variants at `0x11334`; start groups at `0x113f8` onward; spawn by
`system()` in `start_next_group_transition`, `0xd59c`).

| Started by | Command | Purpose |
|---|---|---|
| `launch.sh` | `insmod /mirrorlink/usbnet.ko`, `cdc_ncm.ko` | CDC-NCM host driver (MirrorLink) |
| `launch.sh` | `./mfid &` | Apple authentication coprocessor daemon |
| `launch.sh` | `insmod g_iap_ncm_audio.ko` | USB gadget used after the CarPlay role switch (iAP2 + NCM + audio) |
| `pwr_agent` group with `PC_DIAG` | `./start_mdnsd.sh` | Bonjour responder `mdnsd -debug` |
| `pwr_agent` group `PC_CM, PC_CARPLAY, PC_CARLIFE, PC_ANDAUTO` | `./connect_mgr`, `./start_carplay.sh`, `./start_carlife.sh`, `./launch_aa.sh` | Projection stack |
| `pwr_agent` last group | `./net_windows.sh`, `./clear-cache.sh` | TCP buffer sizes, cache drop |

`start_carplay.sh` starts `iap2d`, `carplayd`, `carplay_App`. `launch_aa.sh` starts `aap_service`,
sleeps 2 s, then starts `AAP_Application`. Feature gating by `feature_config.ini`
(`CARPLAY_ATTR=TRUE`, `ANDAUTO_ATTR=TRUE`, `MLINK_ATTR=TRUE`, `CARLIFE_ATTR=INVALID`) is described
in the upstream service READMEs and was not re-traced here.

### CarPlay

| Component | Role | Evidence |
|---|---|---|
| `opt/connect_mgr` | USB hot-plug monitor on `fsl-ehci.0/usb1/1-1`, phone identification, role switch by `echo 1 > /proc/driver/usbroleswitch/0/mode`, waits for uevent `add@/devices/virtual/ipodout/ipodout0` | strings, upstream README |
| kernel | `otgRoleSwitchModeWriteFunc`, `driver/usbroleswitch`, `USBRoleSwitch` built in; gadget `g_iap_ncm_audio.ko` | kernel strings |
| `opt/media` | Own iAP2 stack (`ipod_iap2_*`), opens `/dev/ipodout0`, imports `MFI_CreateSignature`/`MFI_GetCertificate` | strings, dynamic symbols |
| `opt/mfid` + `libmfi.so` | Coprocessor on `/dev/i2c-2`, address `0x10`, reset GPIO 39; RPC socket `/tmp/MFISocket` | `$Features:` string |
| `opt/iap2d` + `libiap2.so` | Allgo iAP2 daemon (`$IAP: 5.3 $`, `CP_IAP2_R4-3`), RPC socket `/tmp/RPCSocket` | strings |
| `opt/carplayd` | Apple AirPlay receiver (`libAirPlay.so`, `libAirPlaySupport.so`, `libdns_sd.so`), plug-in interface `CP_INTERFACE_2.0_1.0_210.81`, build tree `carplay_std_R5_CD32_Nov11` | NEEDED list, `$Revision:` strings |
| `libCarPlayPlatformDevice.so` | Netlink watcher for interface `usb0`, `ifconfig` through `system()`, uevent reader matching product id `12a8` and `ipodout` | strings, `DeviceActivateNetwork` `0x3144` |
| `libCarPlayPlatformScreen.so` | H.264 decode through the i.MX VPU wrapper (`VPU_Dec*`), output through `/dev/mxc_ipu` to overlay `/dev/fb1`, geometry read from `/dev/fb0` | strings |
| `libCarPlayAudio.so` | ALSA playback and capture, VMF notifications | upstream README |
| `opt/carplay_App` | State machine and VMF bridge to `hmi`, `audio_proc`, `pwr_agent`; touch and keys through `CarPlayInputTouch`, `CarPlayInputKeys`, `CarPlayInputTelKeys` in `libCarPlayClient.so` | imports |

Session sequence, assembled from the above: phone attached as USB device, `connect_mgr`
identifies it, role switch, the unit becomes a USB device with the iAP2/NCM/audio gadget, iAP2
identification and MFi authentication run over `/dev/ipodout0`, the NCM interface `usb0` receives
an IPv6 link-local address, the AirPlay receiver is found through Bonjour on that interface, video
arrives as H.264 over the NCM link.

**Hypothesis, not verified.** Which process owns the iAP2 link during a CarPlay session. No binary
in the image imports `IAP2_Open` (dynamic symbols of everything under `opt` and `usr` checked; the
string occurs only in `libiap2.so`), and `CarPlayDeviceOpenIAP2` (`0x279c`) only invokes a callback
twice with event codes `0x100a` and `0x1008`. This suggests that `opt/media` carries the link and
that `iap2d` is largely idle, with `carplay_App` using only `IAP2_StartPowerUpdates` and
`IAP2_PowerSourceUpdate`. A `dlsym` path was not excluded.

### Android Auto

| Component | Role | Evidence |
|---|---|---|
| `opt/connect_mgr` | Android detection, `android_get_aoa_capability`, `android_auto_setup_accessory` (Android Open Accessory switch), timer `cm_active_aoap_accessory_timeout_handle` | strings |
| `aap_service` | Google receiver library built with Allgo `ALLGO_AAPSDK_E4.1.0`; TLS with bundled `libssl`/`libcrypto` 1.0.0; certificates named in `/etc/aap_system_attributes.xml` | readme, XML |
| `libaap_vdplayer.so` | GStreamer 0.10 pipeline fed through `appsrc` | strings |
| `libaap_adplayer.so`, `libaap_adrecorder.so` | ALSA: media `hw:0,2`, guidance `hw:1,2`, microphone `hw:0,4` | XML |
| `AAP_Application` | State machine, VMF groups `0xDC`/`0xDD` to `hmi` | upstream README |
| `opt/bt` | Phone calls stay on Bluetooth HFP; pairing request `tm_fun_core_aa_req_pair_cmd` | strings, upstream bug document |

The video sink element and display plane of the Android Auto path were not traced.

## Wireless CarPlay

### Present

**Confirmed.**

1. `pwr_agent` client 9 is `PC_WIFI` with commands `./wifi &` and `./wifi  > /dev/null 2>&1 &`,
   VMF group byte 0 and all timers 0. No start-group table contains client 9, and no file named
   `wifi` exists in `opt` of any of the six stock tars on the share (5314, 5515, 5516, 5518, 5532,
   auto210). The slot is dead configuration.
2. `iap2d` function `0xfdc8` (identification set-up) registers the callback
   `IAP2_RequestAccessoryWiFiConfigInfo` (`0xec44`), which is a two-instruction thunk
   (`mov r2, 0x1a; b 0xa834`) that forwards event `0x1a` to the RPC client. `libiap2.so` exports
   the matching reply `IAP2_AccessoryWiFiConfigInformation` and contains the field names `ssid`
   and `passPhrase`.
3. The same function declares message ids `0x5703` (sent) and `0x5702` (received) only when the
   device-mode byte is 1 or 3:
   `if (*pcVar6 == '\x01' || *pcVar6 == '\x03') { … = 0x5703; … = 0x5702; }`.
   In those modes the transport component is named `"Bluetooth"` and takes six address bytes from
   the caller, with a built-in placeholder otherwise. Mode 3 installs caller-supplied transport
   callbacks (`OpenCustomTransport`, `ReadCustomTransport`, …); mode 1 is rejected at the top of
   the function (`if (cVar1 != '\x03') return 0xffffffff;` after the mode 0 case).
4. Message ids `0x00B0`–`0x00B4` are declared in every identification, and callbacks
   `IAP2_StartOOBBTPairing` (`0xf400`, event `0x22`), `IAP2_StopOOBBTPairing` (`0xf6bc`, event
   `0x23`) and `IAP2_OOBBTPairingLinkKeyInfo` (`0xf408`) are registered.
5. iAP2 over Bluetooth exists independently of the above: `opt/bt` configures an iOS SPP UUID on
   the ALPS module (`tm_fun_config_set_ios_spp_uuid`, `SendAlpsSendIOSSppDataReq`) and passes SPP
   data to `opt/media` (`tm_fun_spp_send_data_to_media`), which has an SPP link layer
   (`ipod_iap2_link_parse_link_packet_spp`, `iap2_device_init_bt_connection`).

**Hypothesis, not verified.** The reading of `0x5702`/`0x5703` as the iAP2 accessory Wi-Fi
configuration request and reply, and of `0x00B0`–`0x00B4` as the out-of-band Bluetooth pairing
group, rests on recollection of the iAP2 specification and on the callback names; the
specification was not consulted.

### Absent

**Confirmed.**

- No importer of `IAP2_AccessoryWiFiConfigInformation`, `IAP2_OOBBTPairingAccessoryInfo` or
  `IAP2_OOBBTPairingCompleteInfo` exists; the replies can never be sent.
- `opt/media`, which actually runs iAP2 over SPP, contains no Wi-Fi or wireless CarPlay strings.
- `CarPlayDeviceStartBonjour` (`0x278c`) and `CarPlayDeviceStopBonjour` (`0x2794`) in
  `libCarPlayPlatformDevice.so` are `mov r0, 0; bx lr`. The platform layer is written around the
  literal interface name `usb0` ("Checking for usb0 Interface ...", "usbIntError : Making usb0 as
  default"). `CarPlayDeviceGetType` (`0x2244`) returns the constant 1.
- `opt/hmi` contains no string matching Wi-Fi, WLAN, wireless or hotspot; there is no user
  interface for it.
- No `wpa_supplicant`, `hostapd`, `dnsmasq`, BlueZ or `hciattach`. BusyBox does provide
  `udhcpd`, `udhcpc`, `zcip` and `brctl`, and `/etc/udhcpd.conf` is the unmodified sample.
- `libAirPlay.so` carries the generic Apple strings (`_airplay._tcp.`, `bonjourDisabled`,
  `audioBufferMainAltWiFiMs`), which belong to the SDK and do not indicate product support.

### Gate

The gate is not a coding bit or a configuration switch. The feature is not implemented: process,
drivers, kernel subsystems and the glue between `opt/bt`, the iAP2 stack and `carplayd` are
missing. `[CODING] BT=1` in `stdplus.ini` and the `feature_config.ini` attributes have no wireless
counterpart.

### Other variants

The upstream comparison documents for 8.5.9.9, RCD 780 and RCD 360 contain no mention of wireless
CarPlay, Wi-Fi or WLAN (text search over `origin/main:docs`), and state that `carplayd`, `iap2d`,
`mfid`, `connect_mgr` and `libCarPlay*` are byte-identical between 5624 and the RCD 780 package.
Those packages were not available locally and were not examined here. Four of the older tars carry
an additional gadget `opt/g_iap_ncm_eap.ko`; it was not analysed.

**Upstream QEMU pull request "wireless-carplay-fixes"** (merge `95c4ccd` in the `qemu` submodule):
its three commits make the emulated ChipIdea port run at high speed and fix a lost-character bug in
the i.MX UART model. Nothing in it concerns firmware. **Hypothesis:** the branch name reflects the
author's use case (passing a real USB device into the emulator); it is no evidence of wireless
CarPlay in any firmware variant.

## Wireless Android Auto

**Confirmed.** `aap_service` contains the Bluetooth service of the wired protocol
(`BluetoothEndpoint.cpp`, `BluetoothPairingRequest`, "Sending Bluetooth ready to pair info to
phone."), which only asks the phone to pair for HFP. No string matching Wi-Fi, WLAN, SSID, BSSID,
WPA or RFCOMM occurs in `aap_service`, `AAP_Application`, `ConnectionMgr`, `libaap_interface.so`,
`aoa_adapter` or `md_adapter`. The receiver is tagged `ALLGO_AAPSDK_E4.1.0`.

**Not examined.** Whether `aap_service` has a TCP transport that could be pointed at a network
interface.

## Dongle feasibility

### Kernel facts

**Confirmed** from the configuration embedded in the kernel image (`IKCFG_ST` marker, extracted
from the decompressed image; Linux `3.0.35-5.1.10-g3847f9f`, built 14 March 2017).

| Option | Value | Consequence |
|---|---|---|
| `CONFIG_WIRELESS`, `CONFIG_WLAN`, `CONFIG_RFKILL` | not set | No cfg80211, mac80211 or wireless extensions; no symbol with those prefixes is exported |
| `CONFIG_BT` | not set | No HCI core, L2CAP or RFCOMM; a USB Bluetooth dongle has nothing to attach to |
| `CONFIG_MODULES`, `CONFIG_MODVERSIONS` | y | Modules load; symbol CRCs must match |
| `CONFIG_MODULE_FORCE_LOAD` | not set | No forced loading |
| `CONFIG_IP_MULTICAST` | not set | No IPv4 multicast; IPv6 is enabled |
| `CONFIG_NETFILTER`, `CONFIG_BRIDGE`, `CONFIG_TUN` | not set | |
| `CONFIG_CRYPTO_AES/CBC/ECB` | y; no CCM, ARC4, Michael MIC | |
| `CONFIG_USB_EHCI_ARC_H1` | m, module not shipped | Only the OTG controller is usable |
| `CONFIG_USB_ACM`, `CONFIG_USB_SERIAL`, `CONFIG_HIDRAW` | not set | |
| `CONFIG_IKCONFIG_PROC` | y | `/proc/config.gz` exists on a running unit |

Modules shipped: `usbnet`, `cdc_ncm`, `asix`, `g_ether`, `g_file_storage`, `g_hid`,
`g_iap_ncm_audio`. Their version strings name three different kernel builds
(`3.0.35-7.6.7-g258ba5b`, `3.0.35-00009-gafa8214`, bare `3.0.35`), none equal to the running
kernel, yet `launch.sh` loads them. **Hypothesis:** this works because with module versioning the
release part of the version string is ignored and only the flags plus per-symbol CRCs are compared;
it implies that a module built from the matching Freescale 3.0.35 tree with this configuration
could load.

`lib/modules/3.0.35-2154-g94689e1/…/ath6kl.ko` is a leftover of the Freescale reference root
filesystem: an SDIO driver (`sdio:c*v0271d0301*`) built without SMP, with 16 undefined cfg80211
symbols. It cannot load. `mdev.conf` contains `-$MODALIAS=.* @modprobe "$MODALIAS"`, but the module
directory name does not match the running kernel release, so automatic loading finds nothing.

### Requirements for wireless CarPlay through dongles

| # | Blocker | Detail |
|---|---|---|
| 1 | Bluetooth side of the handshake | The phone starts wireless CarPlay over iAP2 on Bluetooth and expects the wireless transport and the Wi-Fi credential reply. The ALPS module does offer iAP2 over SPP into `opt/media`, but that stack lacks the messages; the stack that has them (`iap2d`) is not connected to Bluetooth and nothing calls its reply function. New code is required in closed binaries, or a replacement iAP2 implementation with access to the MFi coprocessor through `mfid` |
| 2 | Wireless subsystem in the kernel | cfg80211/mac80211 would have to be built as modules against a kernel whose source tree and exact configuration are not available here, with matching symbol CRCs. A vendor out-of-tree driver with its own 802.11 layer still needs wireless extensions or cfg80211 in most cases |
| 3 | AirPlay receiver and platform layer | Plug-in generation 210.81 with a platform layer bound to `usb0`, Bonjour start/stop stubs and a device type constant. **Hypothesis:** this generation predates wireless CarPlay in Apple's plug-in; not verified against Apple documentation |
| 4 | User space | `hostapd` or equivalent, DHCP service (BusyBox `udhcpd` is present), 5 GHz access-point mode, regulatory settings; all to be cross-built for glibc 2.13 |
| 5 | Session arbitration and user interface | `connect_mgr` decides only from USB events; `hmi` has no wireless state or screens |
| 6 | USB topology | One usable controller. A Wi-Fi dongle on it excludes a wired phone unless a hub is used, and the role switch for wired CarPlay turns the port into a device |
| 7 | Bluetooth dongle | Useless without `CONFIG_BT`, and unnecessary because the ALPS module already provides SPP |

**Verdict** (see the revision in the next section). Adding a dongle does not enable wireless CarPlay on this firmware. The hardware gap
(a Wi-Fi radio) is the smallest part; blockers 1 to 3 each amount to re-implementing a closed
component. The same holds for wireless Android Auto, for which no code exists at all.

### Comparison with the Desay wireless CarPlay project (added 2026-12-17)

[mofman/vw-rcd330-desay-b-version-air](https://github.com/mofman/vw-rcd330-desay-b-version-air)
(GPL-3.0) adds wireless CarPlay to the Desay-built RCD 330 (`6RD 035 187B`, firmware SW0317/SW0318)
with one RTL8821CU Wi-Fi and Bluetooth USB dongle. Its README reports it running in one car with
one iPhone. The Desay unit is a different design from the unit described here (other SoC, kernel,
user land and CarPlay service), so none of its code applies directly. Read from its README,
`docs/how-it-works.md`, `docs/status.md`, `scripts/build_kernel.sh`, `kernel/` and
`src/libwcp-carplay/wcp_carplay.c` on 2026-12-17; nothing was built or run.

| Aspect | Desay unit (per that repository) | This unit (5532/5624) |
|---|---|---|
| SoC, kernel | TI DRA7xx, Linux 3.14.57, modules with symbol versions | i.MX6, Linux 3.0.35, modules with symbol versions |
| Kernel wireless/Bluetooth | `CONFIG_BT=m`, `CONFIG_WIRELESS=y`, `CONFIG_WLAN=y` already set; `cfg80211`, `btusb`, `rfcomm` and the dongle driver added as modules | `CONFIG_BT`, `CONFIG_WIRELESS`, `CONFIG_WLAN`, `CONFIG_RFKILL`, `CONFIG_IP_MULTICAST` all unset |
| Kernel source | Public TI 3.14 tree; vendor differences in structure layouts recovered from the kernel's symbol CRCs (`kernel/patches/0001-...`) so that every import CRC matches | Not attempted. A public Freescale 3.0.35 BSP tree exists (from memory, not checked against this kernel's CRCs) |
| Stock CarPlay service | `carplayservice` exports `carplayserver_register_StartWifiCarplayIap` and carries an Opus converter; C++ symbols present. The project preloads a library that starts the AirPlay session on the Wi-Fi interface, adds AAC-LC/Opus to the offered audio formats and adds the `pk` key to the Bonjour TXT record | `opt/carplayd` with plug-in interface 210.81, Bonjour start/stop stubs, platform layer bound to `usb0`; no wireless entry point found |
| iAP2 over Bluetooth | Not taken from the stock firmware: an own daemon (`wcpd`, Rust, on the open `lvalen91/carplayd` iAP2 crate) pairs through the dongle, runs iAP2 over RFCOMM and has the stock service sign with the unit's Apple authentication chip | Stock stacks unusable for this (blocker 1) |
| Unit's own Bluetooth module | Not used for the handshake ("cannot do the set-up part") | ALPS module; same conclusion expected |
| USB port | Stock role switch and port power cut suppressed while the dongle is attached; wired CarPlay only with the dongle unplugged | Same single-port conflict (blocker 6) |
| Recovery | Serial console inside the unit | Not established for this unit |

Consequences for the blocker table above:

- **Blocker 1 is weaker than stated.** The Desay project did not use or modify a stock iAP2 stack;
  it supplied its own from open code and only needed signing by the authentication chip. The
  equivalent here would be an own daemon that reaches the coprocessor through `mfid` or directly.
  **Hypothesis:** feasible; the `mfid` interface was not analysed for this.
- **Blocker 2 is harder here than it was there.** The Desay kernel already had the Bluetooth core
  and the wireless option enabled, so three in-tree modules and one driver were enough. Here the
  Bluetooth core (`bluetooth.ko`), RFCOMM, `btusb` and `cfg80211` would all have to be built as
  modules for a kernel configured without them, on a 2012-era 3.0.35 base, with the same CRC
  recovery work. Whether these subsystems can be added purely as modules to this kernel (no
  built-in hooks missing) was not checked. A current RTL8821CU driver on 3.0.35 is a further
  unknown.
- **Blocker 3 becomes the deciding one.** The Desay service already contained a wireless start
  hook and the audio codecs; the project redirected and corrected an existing path. Nothing
  comparable was found in `opt/carplayd`. If the 210.81 receiver cannot run a session over an
  ordinary network interface with the audio formats a wireless session uses, the receiver itself
  would have to be replaced. Not verified either way.

Revised verdict: not impossible in principle, as the Desay work shows for a better-equipped base,
but on this unit it would be a substantially larger project with two unproven prerequisites
(wireless and Bluetooth subsystems as add-on modules for this kernel; a wireless-capable AirPlay
receiver). The adapter route below remains the practical one.

### Adapters that emulate a wired phone

Commercial wireless CarPlay or Android Auto adapters attach to the USB port and present themselves
to the head unit as a wired iPhone or Android phone, terminating the wireless link themselves. The
wired path described above identifies the phone by USB descriptors, iAP2 and MFi authentication
initiated by the unit, and the NCM link after the role switch; nothing in it checks for anything a
conforming wired device would not provide. Such an adapter therefore needs no firmware change.
This follows from the analysis and was not tested on a unit; compatibility of a specific adapter
with this unit's role-switch timing is unknown.

## Defects and code quality

| # | Location | Finding | Confidence |
|---|---|---|---|
| 1 | `opt/bt`, `opt/hmi` | Echo on Bluetooth calls after Android Auto voice recognition: ECNR left off on the ALPS module. See `docs/bugs/android-auto-echo-ecnr.md` upstream; not re-verified here | Upstream finding |
| 2 | `opt/start_carplay.sh`, `opt/sourceme.sh` | `cd /carplay/bin` and `LD_LIBRARY_PATH=…:/carplay/libs/` refer to a directory that does not exist in the root filesystem. The daemons start only because the working directory is still `/opt` and `launch.sh` exported `/opt/lib`. No shebang, `source` used under `system()` | Confirmed in script; effect inferred |
| 3 | `usr/bin/usb_mlc` (mdev hook) | Any USB device with vendor `1a0a`, product `0104` makes the hook run `/opt/carplay_testmode.sh`, which writes a USB PHY register through `memtool`, sleeps 300 s twice and switches the port role. A factory signal-quality test left reachable in production | Confirmed in script |
| 4 | `usr/bin/usb_mlc`, `usr/bin/net_mlc` | Bodies of `if`/`else` and `&&` chains consist only of comments, which is a shell syntax error; the scripts abort at that point on every hot-plug event | Confirmed by reading; shell behaviour not run |
| 5 | `connect_mgr` | Shell commands through `system()`/`popen()`: `adb devices -l > /tmp/devlist.txt`, `rm -rf /tmp/devlist.txt`, `echo N > /proc/driver/usbroleswitch/0/mode`. Fixed strings, so no injection, but a predictable file in `/tmp` and a role switch whose result is not read back | Strings confirmed; call sites not decompiled |
| 6 | `libCarPlayPlatformDevice.so` `DeviceActivateNetwork` (`0x3144`) | Builds `ifconfig <name> …` with three unbounded `strcat` calls into a stack buffer and passes it to `system()`. The name comes from the kernel, so exploitation is unlikely | Disassembly; buffer size not measured |
| 7 | `iap2d` `0xfdc8` | Vehicle and accessory strings copied with `strcpy` into 64-byte stack arrays (`acStack_468`, `acStack_422`, `acStack_3e2`, `acStack_3a2`) without length checks; inputs come from the local RPC client | Pseudocode |
| 8 | `iap2d` `0xfdc8` | `malloc` results used unchecked before `strcpy`; slot search loop keeps overwriting `puVar15` and marks every free slot as used instead of stopping at the first | Pseudocode |
| 9 | `iap2d` `0xfdc8` | All five ids `0x00B0`–`0x00B4` placed in the "sent by accessory" list although three have receive callbacks | Pseudocode; depends on the id reading above |
| 10 | `pwr_agent` table | The quiet command for `PC_CARLIFE` runs `./carlife_daemon` directly, the verbose one runs `start_carlife.sh` (which creates `/tmp/carlife` and extends the library path). Behaviour differs with the trace setting; inactive on ROW (`CARLIFE_ATTR=INVALID`) | Confirmed in table |
| 11 | `opt/start_mdnsd.sh` | `mdnsd` always started with `-debug`, output discarded | Confirmed in script |
| 12 | `etc/` | An Android Auto head-unit private key file ships in the update package next to the certificates | File present; content not inspected |
| 13 | `opt/launch_aa.sh` | Fixed `sleep 2` between `aap_service` and `AAP_Application` instead of a readiness check | Confirmed in script |

General impression: three vendor layers (Visteon/YFVE services, the Allgo CarPlay, iAP2 and Android
Auto packages, Apple and Google reference code) joined by shell scripts and `system()` calls, with
test hooks and unused features left in place.

## Not examined

- `carplayd`, `carplay_App`, `AAP_Application`, `aap_service`, `mfid`, `libCarPlayAudio.so`,
  `mdnsd`, `aoa_adapter`, `md_adapter` and `opt/hmi` were inspected at string and symbol level
  only. Function-level claims about them come from the upstream READMEs.
- `connect_mgr` session arbitration, the Android Open Accessory exchange and the role-switch
  timers were not decompiled. A planned pseudocode pass over `libCarPlayPlatformDevice.so` and
  `connect_mgr` did not take place; rizin disassembly was used for the few functions cited.
- The audio routing of CarPlay and Android Auto beyond the ALSA device names; the Android Auto
  video sink; MirrorLink and CarLife.
- The 8.5.9.9, RCD 780 and RCD 360 packages; `g_iap_ncm_eap.ko` in older packages.
- `docs/private` and unit dumps were not read. No runtime check of any statement was made.

# USB gadget modules for the phone port (`g_iap_ncm_audio.ko`, `g_iap_ncm_eap.ko`)

Static analysis of the kernel modules that define what the head unit presents on its USB
port when it acts as a USB device towards an iPhone (wired CarPlay, CarLife for iOS).
Checked on 2026-12-17 from the update packages described in
[firmware-reports/README.md](../docs/firmware-reports/README.md). Nothing here was tested on a unit
or with a phone or adapter.

Background: [android-auto-carplay.md](android-auto-carplay.md) (CarPlay process map),
[firmware-reports/5614.md](../docs/firmware-reports/5614.md) (where the difference was first noted).

## Summary

- Three different gadget modules are in use across the packages. The module is loaded once
  at start by `opt/launch.sh` (`insmod`, line 75 in every package), not at the role switch.
- The module loaded by 5518 and 5532 is named `g_iap_ncm_audio.ko` but **contains no USB
  audio function**. It presents two functions: iAP and network (NCM).
- The module loaded by the 2017 `SOP2_GP` packages (5516, 5614, "auto210") and by Škoda
  5606, `g_iap_ncm_eap.ko`, presents three: iAP, NCM and an External Accessory
  native-transport interface. That third interface exists for **Baidu CarLife on iOS**
  (the module carries the protocol string `com.baidu.CarLifeVehicleProtocol`, and
  `opt/carlife_daemon` opens `/dev/eap0`).
- The two also differ in the iAP interface itself: three endpoints (with an interrupt IN
  endpoint) in the `audio` builds, two endpoints (bulk only) in the `eap` builds.
- Whether either difference is what makes plug-in wireless CarPlay adapters behave
  differently on 5614 is not established.

## Modules and where they are used

| Module file | Size | SHA-256 prefix | Built for kernel (`vermagic`) | Loaded by |
|---|---:|---|---|---|
| `g_iap_ncm_audio.ko` (2016 build) | 70,501 | `f4a5d33f6fd8` | `3.0.35-00009-gafa8214` | 5314, 5515 V2. Present but not loaded in 5606, "auto210", 5516, 5614 |
| `g_iap_ncm_eap.ko` (2016 build) | 64,873 | `4807ab98cad9` | `3.0.35-unknown-g24a0fea-dirty` | present in 5314, not loaded |
| `g_iap_ncm_eap.ko` (Škoda build) | 65,057 | `90ee47a765c7` | `3.0.35-5.1.6-g6498a9a-dirty` | Škoda 5606 |
| `g_iap_ncm_eap.ko` (2017 build) | 65,049 | `51c2384fa0fd` | `3.0.35-5.1.7-ga2ebc23` | "auto210", 5516, 5614 (both) |
| `g_iap_ncm_audio.ko` (2017-08 build) | 58,824 | `28df3023566e` | `3.0.35-7.6.7-g258ba5b` | 5518, 5532, 5624. These packages contain no `g_iap_ncm_eap.ko` |

The only difference between the `launch.sh` of 5532 and of 5516 in this area is the module
name in the `insmod` line.

## What each module presents

**Confirmed** from the modules' symbol tables, descriptor data, relocation tables and the
decompiled configuration functions (`iap_ncm_audio_do_config`, `iap_ncm_eap_do_config`).

All three use the same device descriptor: vendor `0x1d6b`, product `0x0104`, device class
`EF/02/01` (composite with interface associations), description "Multifunction Composite
Gadget".

| | `audio`, 2016 build (5314) | `audio`, 2017-08 build (5532) | `eap`, 2017 build (5614, 5516) |
|---|---|---|---|
| Functions bound, in order | iAP, NCM, USB Audio Class 2 | iAP, NCM | iAP, NCM, External Accessory |
| iAP interface (`FF/F0/00`, string "iAP Interface") | 3 endpoints: bulk IN, bulk OUT, interrupt IN (16 bytes, interval 1) | the same 3 endpoints | **2 endpoints**: bulk IN, bulk OUT |
| Network | CDC NCM (control interface with notify endpoint, data interface with two alternate settings) | the same | the same |
| USB audio | Audio control and two streaming interfaces with isochronous endpoints; an ALSA card in the kernel (`snd_uac2_*`, `uac2_pcm_*`) | **none**. The class-specific audio descriptors and the six audio module parameters remain as unused data; the standard audio interface descriptors, the interface association and all audio functions are gone. `iap_ncm_audio_do_config` shrank from 824 to 84 bytes and calls only `iap_bind_config` and `ncm_bind_config` | none |
| External Accessory | none | none | Interface `FF/F0/01` with alternate setting 0 (no endpoints) and alternate setting 1 (bulk IN and bulk OUT); character device `/dev/eap0` |
| Character device for iAP | `ipodout` class (`f_ipodg_*`) | the same | the same, with smaller `iap_bind` (680 against 844 bytes) and `f_ipodg_write` (768 against 932 bytes), consistent with the missing interrupt endpoint |

The iAP function code of the 2017-08 `audio` build has the same function sizes as the 2016
`audio` build; the difference between those two is the removed audio function.

## Users of the device nodes

- `/dev/eap0` is named by `opt/carlife_daemon` (strings `init_carlife_ios`,
  `setup_eap_connection`, "Send IAP2 App Launch command to iOS device"), identically in 5516
  and 5532. In 5532 the daemon is shipped but the module that creates the node is not, so
  CarLife for iOS cannot work there. `CARLIFE_ATTR` is `INVALID` in the feature file of both
  and `FALSE` in 5614.
- The `ipodout` node is named by `opt/connect_mgr`, `opt/media`, `opt/md_adapter` and
  `opt/hmi` in both.

This matches the branch names found in the builds: `SOP2_GP` (CarLife market) loads the
`eap` module, `SOP_ROW` the reduced `audio` module.

## Relevance to plug-in wireless CarPlay adapters

Such an adapter is the USB host towards the head unit and plays the part of a wired iPhone.
What it sees after the role switch differs between the two families:

| Seen by the USB host | 5532 (`audio`, 2017-08) | 5614 (`eap`, 2017) |
|---|---|---|
| iAP interface endpoints | bulk IN, bulk OUT, interrupt IN | bulk IN, bulk OUT |
| Interfaces after the network function | none | one more vendor interface with two alternate settings |

**Hypothesis, not verified:** an adapter whose iAP host code expects exactly two bulk
endpoints, or mishandles the interrupt endpoint, would work with the `eap` module and fail
with the `audio` module. A genuine iPhone accepts both, since both families are in the
field with wired CarPlay.

Against over-reading this:

- The community claim concerns 5536 (not held) and 5614. Stock 5614 is not held either; the
  two derivatives held load the `eap` module, but so does 5516, for which no such claim is
  recorded.
- 5614 differs from 5532 in other parts of the CarPlay path as well: it carries the 2017-05
  builds of `opt/carplay_App` and `libCarPlayAudio.so` (replaced in the "call sound" variant
  by the 5532 files), and older builds of `opt/bt` and `opt/hmi`. `carplayd`, `iap2d`,
  `mfid` and `connect_mgr` are identical.
- No adapter, phone or unit was involved in this analysis.

## Carrying the `eap` module into a 5532-based build

Not done; assessment only.

- **Loadability.** 5516 and 5614 ship the same `kernelImage` file as 5532 and load the 2017
  `eap` module with it, so the module's symbol checksums match that kernel. Its `vermagic`
  release string (`5.1.7`) differs from the kernel's (`5.1.10`), which the kernel's
  module-versioning check ignores, as the shipped packages show.
- **Change needed.** Add `opt/g_iap_ncm_eap.ko` (from a package that has it) and change the
  one `insmod` line in `opt/launch.sh`. No other file names the module.
- **Side effects to expect.** `/dev/eap0` appears; CarLife stays off through the feature
  file. The iAP interface loses its interrupt endpoint; whether `iap2d` or `opt/media` use
  that endpoint was not checked (the 2017 `SOP2_GP` builds of those programs ran without
  it, and `iap2d` is the same file in both families).
- **Licence.** The module declares GPL; it is a vendor-built binary and would be taken from
  the user's own firmware package at build time, not distributed.

## Not examined

- The use of the interrupt endpoint by `iap2d`, `opt/media` and `md_adapter`.
- The code differences inside `iap_bind`, `iap_set_alt` and `f_ipodg_write` beyond their
  sizes.
- The 2016 and Škoda builds of the `eap` module in detail.
- Any behaviour with a real phone or adapter.

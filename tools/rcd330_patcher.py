#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
rcd330_patcher.py — generate patched RCD330 "Noname" firmware update packages.

Applies the North-America band-plan patch (RH850 VIP firmware) and/or the media
all-formats patch (opt/media) to a STOCK RCD330 `std_plus_pss` firmware .tar that
YOU supply, and writes a flashable update .tar.

  *** This tool contains NO Volkswagen firmware. You must provide your own ***
  *** stock image (e.g. std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar).          ***

What the patches do (derived by reverse engineering — see the project docs):
  --tuner : Force the VIP's AM/FM region index to 1 (North America): AM 530-1710
            kHz / 10 kHz steps, FM 87.7-107.9 MHz, instead of EU/ROW. Patches 5
            instruction bytes in the VIP boot loader and recomputes the two image
            checksums the firmware/updater verify.
  --media : Set opt/media's audio-format mask to 0x7ff, exposing FLAC, WAV, M4A,
            MP4 (plus APE/WavPack) in addition to the stock MP3/AAC/OGG/WMA.

Package scope:
  (default)  minimal — flashes ONLY the patched component(s):
             --tuner        -> vip_update (VIP only)
             --media        -> middleware_update (opt/media only; lowest risk)
             --tuner --media-> VIP + opt/media (surgical)
  --full     full reflash — rewraps the whole input package with the patched
             component(s) swapped in (also reflashes kernel/u-boot/HMI/BT).

Compatibility: the patches target VIP image md5 6ab4e48a9f6d (firmware builds
5516/5518/5532/auto210/5624) and opt/media md5 e6c64a5bc21e (5532/5624). The tool
verifies the exact bytes it is about to change and refuses on a mismatch unless
--force is given.

Reverse-engineering for interoperability / personal use on hardware you own.
Outside the vendor's terms; no warranty. Flashing the VIP (power/CAN/watchdog MCU)
carries risk — keep your stock image to reflash, use stable power. See the repo
README for the recovery procedure.

Usage:
  rcd330_patcher.py STOCK.tar --tuner
  rcd330_patcher.py STOCK.tar --media
  rcd330_patcher.py STOCK.tar --tuner --media
  rcd330_patcher.py STOCK.tar --tuner --media --full -o out.tar
  rcd330_patcher.py STOCK.tar --media --ap-ver 5.9.9.8
"""
import argparse
import hashlib
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
MEDIA_PLAYER_MEMBER = "usr/bin/media_player"
HMI_MEMBER = "opt/hmi"
LAUNCH_SH_MEMBER = "opt/launch.sh"
QTDEMUX_SO = REPO_ROOT / "extracted/debian-gst-plugins/libgstisomp4.so"
OGGDEMUX_SO = REPO_ROOT / "extracted/debian-gst-plugins/libgstogg.so"
LIBOGG_SO = REPO_ROOT / "extracted/debian-gst-plugins/libogg.so.0"
MEDIA_FIXES_SHIM_SO = REPO_ROOT / "extracted/media-fixes-shim/libmedia_fixes.so"
LICENSES_DIR = REPO_ROOT / "tools/licenses"
# --homebrew (docs/homebrew-launcher.md): built by tools/homebrew/build.sh
HB_TAP_SO = REPO_ROOT / "extracted/homebrew/libhb_tap.so"
HB_LAUNCHER = REPO_ROOT / "extracted/homebrew/hb_launcher"
HB_ENVDUMP_SH = REPO_ROOT / "tools/homebrew/hb_envdump.sh"
HB_LICENSES_DIR = REPO_ROOT / "tools/licenses/homebrew"
# --net-shell (docs/usb-ethernet-remote-shell.md): built by tools/net/build.sh
NET_DROPBEAR = REPO_ROOT / "extracted/net/dropbearmulti"
NET_SH = REPO_ROOT / "tools/net/hb_net.sh"
NET_LICENSES_DIR = REPO_ROOT / "tools/licenses/net"
# --album-art (re-notes/album-art.md): built by tools/albumart/build.sh
ALBUMART_SO = REPO_ROOT / "extracted/albumart/libalbumart.so"
ALBUMART_LICENSES_DIR = REPO_ROOT / "tools/licenses/albumart"
# Appended to opt/launch.sh. Both are separate background processes that pwr_agent does
# not monitor; opt/hmi only gains a DT_NEEDED on libhb_tap.so (the key tap).
HB_LAUNCH_LINES = """
# homebrew launcher (rcd330_patcher.py --homebrew; docs/homebrew-launcher.md)
/opt/hb_envdump.sh &
/opt/hb_launcher &
"""

# ---------------------------------------------------------------------------
# Patch definitions (file offset, expected stock bytes, replacement bytes)
# ---------------------------------------------------------------------------
VIP_MEMBER = "vipImage.bin"
VIP_STOCK_MD5 = "6ab4e48a9f6d7402f0f253ee8e2c655b"
VIP_CODE_PATCHES = [
    # success-branch region store: cmovgt 0x2,r2,r2  ->  mov 0x1,r2 ; nop
    (0x3277E, bytes.fromhex("e2171e13"), bytes.fromhex("01120000")),
    # fallback-branch region store: mov 0x2,tp  ->  mov 0x1,tp
    (0x326EE, bytes.fromhex("022a"), bytes.fromhex("012a")),
]
VIP_SIZE = 1048588          # 1 MiB flash + 12-byte checksum trailer
VIP_W1_OFF = 0x100004       # trailer word1 = acc2(APP 0x10000..0x100000)
VIP_W2_OFF = 0x100008       # trailer word2 = acc2(0..0x100008) -- the enforced one

MEDIA_MEMBER = "opt/media"
MEDIA_STOCK_MD5 = "e6c64a5bc21e0b3fe48d5d9408ef9feb"
MEDIA_PATCHES = [
    # audio-format mask literals 0x483 / 0x203  ->  0x7ff  (all valid formats)
    (0x15CBC, bytes.fromhex("83040000"), bytes.fromhex("ff070000")),
    (0x15CC0, bytes.fromhex("03020000"), bytes.fromhex("ff070000")),
    # vaddr 0x24b90, RACE formats-present -> media-type translator: `tst r3,#8` (aac
    # only) -> `tst r3,#0x38` (aac|m4a|m4b). Without it a drive holding only .m4a
    # reports "no playable files" (re-notes/enumeration-gate.md).
    (0x1CB90, bytes.fromhex("080013e3"), bytes.fromhex("380013e3")),
]

# opt/hmi tuner page (re-notes/rds-pipeline.md). VTunerMainPage::UpdateStationInfo,
# vaddr 0x1222a0: `beq 0x122628` taken when GetRegionMode() == 2 (North America),
# where the RDS station name replaces the frequency in the large field. NOP it so
# every region uses the other layout: frequency always in the large field, station
# name on the line below.
HMI_STOCK_MD5 = "85eebc48bcb6099ba4c22038841e3907"
HMI_RDS_BELOW_PATCHES = [
    (0x11A2A0, bytes.fromhex("e000000a"), bytes.fromhex("0000a0e1")),
]

# --no-pause-mute (re-notes/mute-and-pause.md): the stock software ties pause and mute
# together. opt/hmi sends a mute request after a pause (on-screen button, browser,
# iPod path) and when a Bluetooth phone reports "paused" (which silences every other
# app on the phone); opt/bt asks for a source mute on a repeated paused/stopped report;
# and at volume 0 opt/hmi pauses the source. Each patch removes one call or branch.
# File offsets (vaddr - 0x8000), stock 5532/5624 files.
HMI_NO_PAUSE_MUTE_PATCHES = [
    (0xCFAA0, bytes.fromhex("5a00000a"), bytes.fromhex("0000a0e1")),  # P1 ControlHMIPlayMode: beq -> mute after pause
    (0xD0970, bytes.fromhex("6cc1fdea"), bytes.fromhex("1eff2fe1")),  # P2 SetPlayModeFromBrowers pause: b onSetMuteCmd -> bx lr
    (0x647E4, bytes.fromhex("cf71ffeb"), bytes.fromhex("0000a0e1")),  # P3 OnPauseClicked, iPod state: bl onSetMuteCmd
    (0x295DC, bytes.fromhex("515e00eb"), bytes.fromhex("0000a0e1")),  # B1 Bluetooth stream status "paused": bl onSetMuteCmd
    (0x427D4, bytes.fromhex("8b3402eb"), bytes.fromhex("0000a0e1")),  # V1 volume 0: bl ControlHMIPlayMode(0,0,0)
]
BT_MEMBER = "opt/bt"
BT_STOCK_MD5 = None   # checked by exact bytes only
BT_NO_PAUSE_MUTE_PATCHES = [
    (0x105A0, bytes.fromhex("c7f2ffeb"), bytes.fromhex("0000a0e1")),  # B2 player status paused/stopped: bl BtAudioMuteUnmuteReq(1)
]

STDPLUS_MEMBER = "opt/stdplus.ini"


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------
def acc2(buf) -> int:
    """Sum of big-endian 32-bit words + leftover bytes (the firmware's checksum)."""
    total = 0
    n = len(buf)
    whole = (n >> 2) * 4
    for i in range(0, whole, 4):
        total = (total + ((buf[i] << 24) | (buf[i + 1] << 16) | (buf[i + 2] << 8) | buf[i + 3])) & 0xFFFFFFFF
    r = n & 3
    if r == 1:
        total = (total + (buf[whole] << 24)) & 0xFFFFFFFF
    elif r == 2:
        total = (total + ((buf[whole] << 24) | (buf[whole + 1] << 16))) & 0xFFFFFFFF
    elif r == 3:
        total = (total + ((buf[whole] << 24) | (buf[whole + 1] << 16) | (buf[whole + 2] << 8))) & 0xFFFFFFFF
    return total


def md5_12(b: bytes) -> str:
    return hashlib.md5(b).hexdigest()[:12]


def apply_byte_patches(data: bytearray, patches, label: str, force: bool):
    for off, orig, rep in patches:
        cur = bytes(data[off : off + len(orig)])
        if cur != orig:
            msg = (f"{label}: byte mismatch at 0x{off:x}: expected {orig.hex()}, "
                   f"found {cur.hex()}. This image is not a supported stock build "
                   f"(or is already patched).")
            if not force:
                raise SystemExit("ERROR: " + msg + "  Use --force to override (risky).")
            print("WARNING: " + msg + "  (--force) patching anyway.", file=sys.stderr)
        data[off : off + len(rep)] = rep


def patch_vip(data: bytearray, force: bool) -> bytearray:
    if len(data) != VIP_SIZE and not force:
        raise SystemExit(f"ERROR: {VIP_MEMBER} is {len(data)} bytes, expected {VIP_SIZE}. "
                         f"Unsupported build. Use --force to override.")
    stock_md5 = md5_12(bytes(data))
    if stock_md5 != VIP_STOCK_MD5[:12]:
        print(f"NOTE: {VIP_MEMBER} md5 {stock_md5} != known-stock "
              f"{VIP_STOCK_MD5[:12]}; relying on exact-byte checks.", file=sys.stderr)
    apply_byte_patches(data, VIP_CODE_PATCHES, VIP_MEMBER, force)
    # recompute checksums: word1 (APP) first (it is inside word2's range), then word2
    struct.pack_into(">I", data, VIP_W1_OFF, acc2(data[0x10000:0x100000]))
    struct.pack_into(">I", data, VIP_W2_OFF, acc2(data[0:0x100008]))
    # self-check
    assert acc2(data[0x10000:0x100000]) == struct.unpack_from(">I", data, VIP_W1_OFF)[0]
    assert acc2(data[0:0x100008]) == struct.unpack_from(">I", data, VIP_W2_OFF)[0]
    print(f"  {VIP_MEMBER}: region forced to 1 (North America); "
          f"checksums recomputed -> md5 {md5_12(bytes(data))}")
    return data


def patch_media(data: bytearray, force: bool) -> bytearray:
    stock_md5 = md5_12(bytes(data))
    if stock_md5 != MEDIA_STOCK_MD5[:12]:
        print(f"NOTE: {MEDIA_MEMBER} md5 {stock_md5} != known-stock "
              f"{MEDIA_STOCK_MD5[:12]}; relying on exact-byte checks.", file=sys.stderr)
    apply_byte_patches(data, MEDIA_PATCHES, MEDIA_MEMBER, force)
    print(f"  {MEDIA_MEMBER}: audio-format mask -> 0x7ff (all formats) + m4a enumeration fix; "
          f"-> md5 {md5_12(bytes(data))}")
    return data


def read_member(tf: tarfile.TarFile, name: str) -> bytes:
    try:
        f = tf.extractfile(name)
    except KeyError:
        f = None
    if f is None:
        raise SystemExit(f"ERROR: member '{name}' not found in the input package.")
    return f.read()


# --sw-ver: the 4-digit software number the unit shows (stock "5532"). It is the
# CUSTM_PQ / CUSTM_MQB value in opt/stdplus.ini, read by opt/pwr_agent from
# /pss1/stdplus.ini. Set from the CLI; None leaves it stock.
SW_VER_OVERRIDE = None
# --sw-build: append ".NN", the last number of the AP_VER being stamped, to the label
# the unit shows (5533NA with AP_VER 5.9.9.46 -> 5533NA.46), so the build can be read
# off the unit's own System information screen. The file name keeps the plain label.
SW_VER_BUILD = False


def bump_ap_ver(stdplus_text: str, override) -> (str, str):
    """Return (new_text, chosen_ap_ver). Default: increment the last numeric
    segment of the stock AP_VER so it differs (sysupdate requires a different
    version; higher or lower both pass)."""
    m = re.search(r"(?m)^(AP_VER=)(\S+)\s*$", stdplus_text)
    stock = m.group(2) if m else "5.9.9.9"
    if override:
        new_ver = override
    else:
        parts = stock.split(".")
        if parts and parts[-1].isdigit():
            parts[-1] = str(int(parts[-1]) + 1)
            new_ver = ".".join(parts)
        else:
            new_ver = stock + ".1"
    if m:
        new_text = stdplus_text[: m.start()] + "AP_VER=" + new_ver + "\n" + stdplus_text[m.end():]
    else:
        new_text = "[Version]\nAP_VER=" + new_ver + "\n" + stdplus_text
    if SW_VER_OVERRIDE or SW_VER_BUILD:
        label = SW_VER_OVERRIDE
        if not label:
            lm = re.search(r"(?m)^CUSTM_PQ=(\S+)", stdplus_text)
            label = lm.group(1) if lm else ""
        if SW_VER_BUILD:
            label += "." + new_ver.split(".")[-1]
            if not re.fullmatch(r"[0-9A-Za-z.-]{1,10}", label):
                raise SystemExit("--sw-build: the label '%s' is longer than 10 characters (what the System information screen shows) or has other "
                                 "characters than letters, digits, '-' and '.'" % label)
        print("  opt/stdplus.ini: software label %s" % label)
        new_text, n = re.subn(r"(?m)^(CUSTM_(?:PQ|MQB)=)\S*", r"\g<1>" + label, new_text)
        if n != 2:
            raise SystemExit("opt/stdplus.ini: expected CUSTM_PQ and CUSTM_MQB, found %d" % n)
    return new_text, new_ver


# Fixed build timestamp (2021-01-01 UTC) for reproducible packages; stock/
# VariantConflictByPass members carry real dates, so avoid epoch-0 (1969).
PKG_MTIME = 1609459200


def ti(name: str, data: bytes, mode: int = 0o644) -> tarfile.TarInfo:
    t = tarfile.TarInfo(name)
    t.size = len(data)
    t.mode = mode
    t.mtime = PKG_MTIME
    t.uid = t.gid = 0
    t.uname = t.gname = ""
    return t


def dir_ti(name: str) -> tarfile.TarInfo:
    t = tarfile.TarInfo(name.rstrip("/") + "/")
    t.type = tarfile.DIRTYPE
    t.mode = 0o755
    t.mtime = PKG_MTIME
    t.uid = t.gid = 0
    t.uname = t.gname = ""
    return t


# International/CJK font support. The stock Korea font patch drops glyph TTFs
# (FZHT_GB18030.ttf + VWThesis MQB *.ttf) into /opt/gresfiles/ on the unit via a
# before_app_update.sh that copies them from the unpacked update's script/ dir.
GRESFILES_DIR = "opt/gresfiles"
FONT_CP_LINES = ("mkdir -p /opt/gresfiles\n"
                 "cp /sysupdate/system/script/*ttf /opt/gresfiles/\n"
                 "echo \"RCD330: intl/CJK fonts installed to /opt/gresfiles\"\n")


def load_font_ttfs(font_tar):
    """Extract the *.ttf glyph files from a font-patch tar (looks in script/).
    Returns [(basename, bytes), ...]."""
    ttfs = []
    with tarfile.open(font_tar, "r:*") as tf:
        for m in tf.getmembers():
            if m.isfile() and m.name.lower().endswith(".ttf"):
                ttfs.append((m.name.rsplit("/", 1)[-1], tf.extractfile(m).read()))
    if not ttfs:
        raise SystemExit("no .ttf files found in font tar: %s" % font_tar)
    return ttfs


# Route media playback through gst-ffmpeg instead of the Freescale aiurdemux +
# mfw_* stack. On this franken-firmware the mp4/ogg aiur parsers are hard-float
# (ABI-mismatched with soft-float aiurdemux) and mfw_aacdecoder is broken, so
# m4a/ogg/AAC fail to play; MP3 works because it already uses ffdec_mp3. gst-ffmpeg
# ships ALAC/AAC/vorbis decoders + mov/ogg demuxers compiled in. See
# re-notes/findings.md / project memory. NOTE: ALAC-in-m4a still needs a decoder-by-
# codec change (media_player's m4a case has one decoder slot); not fixed here.
RACE_CFG_MEMBER = "etc/race_mp_config.xml"
# gst-ffmpeg does NOT wrap the mov/ogg demuxers (it defers to GStreamer's native
# qtdemux/oggdemux), so those must be the real native elements -- shipped as the
# libgstisomp4.so / libgstogg.so plugins (Debian wheezy armel drop-ins; see memory).
FFMPEG_MEDIA_EDITS = [
    ("platform", "freescale", "opensource"),
    ("quicktime_demuxer", "aiurdemux", "qtdemux"),
    ("vorbis_demuxer", "aiurdemux", "oggdemux"),
    ("aacdec", "mfw_aacdecoder", "ffdec_aac"),
    ("aacplusdec", "mfw_aacdecoder", "ffdec_aac"),
    # oggdec: NOT rerouted. gst-ffmpeg in this firmware build does not actually
    # register ffdec_vorbis (confirmed empirically -- gst_element_factory_find
    # returns NULL; libavcodec here wasn't built with vorbis decode support).
    # mfw_vorbisdecoder (the original Freescale decoder) is present, its backing
    # lib_oggvorbis_dec_arm11_elinux.so.2 exists on-device, and it registers and
    # works fine on its own -- only oggdemux (the container demuxer) was ever
    # missing, not the vorbis decoder itself. Leave oggdec at its original value.
    #
    # WMA. media_player builds .wma with the "universal_demuxer" role (NOT
    # asf_demuxer) and only inserts the video/x-ms-asf capsfilter in front of it
    # when platform == "freescale" (strcmp at 0x1914c). Under opensource aiurdemux
    # therefore gets no caps, never picks its ASF parser, and the pipeline hangs in
    # PAUSED. Route WMA through the stock libgstasf.so asfdemux (needs no caps) and
    # the gst-ffmpeg WMA decoders instead. See re-notes/wma-opensource-fix.md.
    ("universal_demuxer", "aiurdemux", "asfdemux"),
    ("asf_demuxer", "aiurdemux", "asfdemux"),  # not used for .wma; kept consistent
    ("wma1dec", "beepdec", "ffdec_wmav1"),
    ("wma2dec", "beepdec", "ffdec_wmav2"),
    ("wma3dec", "beepdec", "ffdec_wmapro"),
]


def patch_race_config(xml_text, force):
    for name, old, new in FFMPEG_MEDIA_EDITS:
        pat = "<name>%s</name><value>%s</value>" % (name, old)
        rep = "<name>%s</name><value>%s</value>" % (name, new)
        n = xml_text.count(pat)
        if n != 1:
            msg = "race_mp_config.xml: expected exactly 1 '%s', found %d" % (pat, n)
            if force:
                print("WARNING(--force): " + msg, file=sys.stderr); continue
            raise SystemExit(msg)
        xml_text = xml_text.replace(pat, rep)
    return xml_text


LAUNCH_SH_ANCHOR = "export GST_REGISTRY=/tmp/.gstreamer-0.10/registry.arm.bin\n"
# Numbered log files land in /tmp/gst_logs/{gst,app,hmi}_NNNN.log (written by
# libmedia_fixes.so -- see tools/media_fixes_shim.c -- never overwritten, a
# fresh NNNN per media_player invocation, plus one hmi_NNNN.log per boot).
# This loop is the only thing that gets them off the unit: no serial console,
# so otherwise they're stuck in tmpfs until the next reboot wipes them.
# Busybox-compatible on purpose (no bashisms): polls /proc/mounts every 5s for
# any writable FAT medium and copies over any numbered file that's grown or
# changed since its last copy (tracked in a sibling ".NAME.sz" size-marker
# file next to each copy on the destination). Re-copies, not copy-once: an
# earlier version only copied a filename once ever (`[ -e dest ] || cp`),
# which silently froze a file at whatever partial snapshot the first sweep
# caught (e.g. 0 bytes right after it's created) and never updated it again
# even as the source kept growing -- confirmed by two real-hardware pulls of
# the same drive showing mismatched sizes for files that should have been
# stable. Safe to leave running indefinitely -- re-copying a file that
# stopped growing is a cheap stat+cp no-op once its size marker catches up,
# and `-e`/`-w` the only liveness checks let a mount drop out and reappear
# without needing a restart.
# USB only (block device /dev/sd*), never the SD slot (/dev/mmcblk*): on
# 2026-12-08 the owner's SD card stopped being readable in the car ("Error:
# Device") after debug builds had filled its gst_logs folder, and worked again
# once that folder was deleted. See re-notes/media-decode-debugging.md.
USB_LOG_COPY_LOOP = """
(
  while true; do
    for mnt in $(awk '($3=="vfat"||$3=="msdos") && $1 ~ /^\\/dev\\/sd/ {print $2}' /proc/mounts 2>/dev/null); do
      [ -w "$mnt" ] || continue
      mkdir -p "$mnt/gst_logs" 2>/dev/null
      for f in /tmp/gst_logs/*.log; do
        [ -e "$f" ] || continue
        b=$(basename "$f")
        sz=$(wc -c < "$f" 2>/dev/null)
        sizefile="$mnt/gst_logs/.$b.sz"
        oldsz=$(cat "$sizefile" 2>/dev/null)
        if [ "$sz" != "$oldsz" ]; then
          cp "$f" "$mnt/gst_logs/$b" 2>/dev/null && echo "$sz" > "$sizefile" 2>/dev/null
        fi
      done
    done
    sleep 5
  done
) &
"""
LAUNCH_SH_ENV = (LAUNCH_SH_ANCHOR +
                 "export GST_PLUGIN_PATH=/opt/gstplugins\n"
                 "export GST_REGISTRY_FORK=no\n")
# Marker file the shim checks before doing any diagnostic logging (see
# debug_enabled() in tools/media_fixes_shim.c). Shipped unless --no-debug-logs.
DEBUG_MARKER_MEMBER = "opt/lib/media_fixes.debug"


def patch_launch_sh_homebrew(text):
    """Start the homebrew launcher and the one-shot environment dump at the end of
    opt/launch.sh (stock or already carrying the --ffmpeg-media additions)."""
    if "/opt/hb_launcher" in text:
        raise SystemExit("opt/launch.sh already starts the homebrew launcher: use a stock image")
    return text.rstrip("\n") + "\n" + HB_LAUNCH_LINES


def patch_launch_sh(text, force, debug_logs=True):
    """Add the two env vars the qtdemux/oggdemux drop-ins need, plus the
    numbered-log USB-copy loop (see USB_LOG_COPY_LOOP above). /opt/lib is
    already on stock LD_LIBRARY_PATH (verified against std_plus_pss-6.5inch_5624_
    VW_PQ_ROW.tar), so libmedia_fixes.so / libogg.so.0 need no launch.sh change --
    only the plugin scan path (GST_PLUGIN_PATH) and GST_REGISTRY_FORK=no (the
    forked gst-plugin-scanner is broken on this unit; see project memory)."""
    n = text.count(LAUNCH_SH_ANCHOR)
    if n != 1:
        msg = "opt/launch.sh: expected exactly 1 '%s', found %d" % (LAUNCH_SH_ANCHOR.strip(), n)
        if force:
            print("WARNING(--force): " + msg, file=sys.stderr)
            return text
        raise SystemExit(msg)
    return text.replace(LAUNCH_SH_ANCHOR,
                        LAUNCH_SH_ENV + (USB_LOG_COPY_LOOP if debug_logs else ""))


# patchelf lays the rewritten file out differently from version to version, so the
# patched opt/hmi and usr/bin/media_player are only byte-identical to the builds tested
# on the unit when this version is used. Code and data sections are the same either
# way (re-notes/reproducing.md, "patchelf version").
PATCHELF_TESTED = "0.18.0"
_patchelf_noted = False


def _note_patchelf_version(exe):
    global _patchelf_noted
    if _patchelf_noted:
        return
    _patchelf_noted = True
    try:
        ver = subprocess.run([exe, "--version"], capture_output=True, text=True,
                             timeout=20).stdout.strip().split()[-1]
    except (OSError, subprocess.SubprocessError, IndexError):
        ver = "unknown"
    if ver == PATCHELF_TESTED:
        print("  patchelf %s (the version the tested builds were made with)" % ver)
    else:
        print("  NOTE: patchelf %s; the builds tested on the unit were made with %s. "
              "The patched programs will have the same code but a different file layout "
              "than those builds." % (ver, PATCHELF_TESTED))


def _patchelf(args, label):
    """Run patchelf: the local one, or, only when $RCD330_PATCHELF_SSH names an SSH
    host, a patchelf on that host (the file is copied there and back with scp). There
    is no implicit remote host: without patchelf and without that variable the patch
    stops with a message."""
    local = shutil.which("patchelf")
    if local:
        _note_patchelf_version(local)
        subprocess.run([local] + args, check=True)
        return
    host = os.environ.get("RCD330_PATCHELF_SSH", "").strip()
    if not host:
        hint = ("patchelf has no native Windows build: run this patch under WSL, Linux or "
                "macOS; --tuner, --media, --font and --rds-below work without it"
                if os.name == "nt" else
                "install it (apt/dnf/pacman/brew install patchelf), or set "
                "RCD330_PATCHELF_SSH=<host> to use the patchelf of an SSH host")
        raise SystemExit("%s: this patch needs the program patchelf, which was not found. %s."
                         % (label, hint[0].upper() + hint[1:]))
    remote_tmp = "/tmp/rcd330_patchelf_" + os.path.basename(args[-1])
    try:
        subprocess.run(["scp", "-q", args[-1], host + ":" + remote_tmp], check=True)
        remote_args = args[:-1] + [remote_tmp]
        subprocess.run(["ssh", host, "patchelf"] + remote_args, check=True)
        subprocess.run(["scp", "-q", host + ":" + remote_tmp, args[-1]], check=True)
        subprocess.run(["ssh", host, "rm", "-f", remote_tmp], check=False)
    except (subprocess.CalledProcessError, OSError) as e:
        raise SystemExit("%s: patchelf through RCD330_PATCHELF_SSH=%s failed (%s)." % (label, host, e))


def patch_media_player(data: bytes) -> bytes:
    """Make media_player depend on libmedia_fixes.so via a normal DT_NEEDED entry
    (patchelf --add-needed), so it loads automatically with no LD_PRELOAD anywhere.
    Confirmed safe: this only adds a dependency to media_player's own ELF dynamic
    section, no code bytes change, so it doesn't invalidate any other byte-offset
    patch applied elsewhere. See extracted/media-fixes-shim/SOURCE.txt for why this
    is needed and extracted/debian-gst-plugins/SOURCE.txt for the matching
    qtdemux/oggdemux drop-ins."""
    if not MEDIA_FIXES_SHIM_SO.is_file():
        raise SystemExit("missing %s -- see extracted/media-fixes-shim/SOURCE.txt" % MEDIA_FIXES_SHIM_SO)
    with tempfile.TemporaryDirectory() as td:
        tmp = os.path.join(td, "media_player")
        with open(tmp, "wb") as f:
            f.write(data)
        os.chmod(tmp, 0o755)
        _patchelf(["--add-needed", "libmedia_fixes.so", tmp], "media_player")
        with open(tmp, "rb") as f:
            return f.read()


def patch_hmi_rds_below(data: bytearray, force: bool) -> bytearray:
    stock_md5 = md5_12(bytes(data))
    if stock_md5 != HMI_STOCK_MD5[:12]:
        print(f"NOTE: {HMI_MEMBER} md5 {stock_md5} != known-stock "
              f"{HMI_STOCK_MD5[:12]}; relying on exact-byte checks.", file=sys.stderr)
    apply_byte_patches(data, HMI_RDS_BELOW_PATCHES, HMI_MEMBER, force)
    print(f"  {HMI_MEMBER}: tuner page shows the RDS station name below the frequency; "
          f"-> md5 {md5_12(bytes(data))}")
    return data


def patch_hmi_homebrew(data: bytes) -> bytes:
    """--homebrew: DT_NEEDED on libhb_tap.so (tools/homebrew/hb_tap.c). The tap wraps
    read() inside opt/hmi and copies faceplate key records to the launcher's socket; it
    changes no code bytes and consumes nothing. Applied after the --rds-below byte patch
    and after the debug build's libmedia_fixes.so add-needed, like patch_hmi()."""
    for f in (HB_TAP_SO, HB_LAUNCHER, HB_ENVDUMP_SH):
        if not f.is_file():
            raise SystemExit("missing %s -- run tools/homebrew/fetch_stb.sh and "
                             "tools/homebrew/build.sh first (docs/reproducing.md)" % f)
    with tempfile.TemporaryDirectory() as td:
        tmp = os.path.join(td, "hmi")
        with open(tmp, "wb") as f:
            f.write(data)
        os.chmod(tmp, 0o755)
        _patchelf(["--add-needed", "libhb_tap.so", tmp], "hmi")
        with open(tmp, "rb") as f:
            return f.read()


def add_needed(data: bytes, lib: str, label: str) -> bytes:
    """patchelf --add-needed LIB on an ELF given as bytes; no code bytes change."""
    with tempfile.TemporaryDirectory() as td:
        tmp = os.path.join(td, label)
        with open(tmp, "wb") as f:
            f.write(data)
        os.chmod(tmp, 0o755)
        _patchelf(["--add-needed", lib, tmp], label)
        with open(tmp, "rb") as f:
            return f.read()


def patch_hmi(data: bytes) -> bytes:
    """Same DT_NEEDED add-needed as patch_media_player(), targeting opt/hmi
    instead, so the shim's running_as_hmi()-gated stdout/stderr capture
    (tools/media_fixes_shim.c piece 5) fires inside the UI process too. Every
    other piece in the shim is gated on running_as_media_player(), so this is
    a no-op for them -- see that file's header comment for why this is safe
    unlike the historical global-LD_PRELOAD approach. Still, validate any
    build that calls this in the QEMU emulator before flashing to real
    hardware: opt/hmi is the whole UI, not a single track's player process."""
    if not MEDIA_FIXES_SHIM_SO.is_file():
        raise SystemExit("missing %s -- see extracted/media-fixes-shim/SOURCE.txt" % MEDIA_FIXES_SHIM_SO)
    with tempfile.TemporaryDirectory() as td:
        tmp = os.path.join(td, "hmi")
        with open(tmp, "wb") as f:
            f.write(data)
        os.chmod(tmp, 0o755)
        _patchelf(["--add-needed", "libmedia_fixes.so", tmp], "hmi")
        with open(tmp, "rb") as f:
            return f.read()


def patch_opt_media_elf(data: bytes) -> bytes:
    """Same DT_NEEDED add-needed as patch_hmi(), targeting opt/media (the VMF
    browse/play service) -- NOT to be confused with patch_media() above, which
    byte-patches this same file's audio-format mask when --media is set. The
    two are independent and both may apply to opt/media: call patch_media()
    first (if --media), then this, on its output. Added to chase the
    confirmed "drive with only M4A never gets scanned at all" bug: RE traced
    the rejection to opt/media building a PlayScope request librace_iface.so
    validates, but couldn't pin opt/media's own struct offsets from static
    analysis -- librace_iface.so exports gboRaceLogs with default visibility
    and opt/media links it directly, so the shim's running_as_opt_media()
    branch (piece 6 in tools/media_fixes_shim.c) can force it on and capture
    the exact reject reason + compared mask values on the next real-hardware
    test, same pattern as piece 1 for media_player."""
    if not MEDIA_FIXES_SHIM_SO.is_file():
        raise SystemExit("missing %s -- see extracted/media-fixes-shim/SOURCE.txt" % MEDIA_FIXES_SHIM_SO)
    with tempfile.TemporaryDirectory() as td:
        tmp = os.path.join(td, "media")
        with open(tmp, "wb") as f:
            f.write(data)
        os.chmod(tmp, 0o755)
        _patchelf(["--add-needed", "libmedia_fixes.so", tmp], "opt/media")
        with open(tmp, "rb") as f:
            return f.read()


# ---------------------------------------------------------------------------
# Package builders
# ---------------------------------------------------------------------------
def build_minimal(in_tar, do_tuner, do_media, out_path, ap_ver_override, force,
                  font_ttfs=None, do_ffmpeg=False):
    if do_ffmpeg:
        raise SystemExit(
            "--ffmpeg-media now also patches usr/bin/media_player and adds new "
            "opt/gstplugins + opt/lib files (the qtdemux/oggdemux typefind fix) -- "
            "the minimal/partial update package's overlay semantics for a new file "
            "under usr/ aren't verified against real hardware, so this combination "
            "is refused. Use --full (a whole-package reflash) instead.")
    do_font = bool(font_ttfs)
    with tarfile.open(in_tar, "r:*") as tf:
        stdplus = read_member(tf, STDPLUS_MEMBER).decode("latin-1")
        vip = patch_vip(bytearray(read_member(tf, VIP_MEMBER)), force) if do_tuner else None
        media = patch_media(bytearray(read_member(tf, MEDIA_MEMBER)), force) if do_media else None
        racecfg = (patch_race_config(read_member(tf, RACE_CFG_MEMBER).decode("latin-1"), force)
                   if do_ffmpeg else None)

    new_std, ap_ver = bump_ap_ver(stdplus, ap_ver_override)
    # The font install runs from before_app_update.sh, which only executes as part
    # of the middleware_update flow -> force middleware_update:1 + an [file]:[opt]
    # overlay (we always ship opt/stdplus.ini) whenever media/fonts/ffmpeg are included.
    want_mw = do_media or do_font or do_ffmpeg
    cfg = ["kernel_update:0", "bootloader_update:0",
           "vip_update:%d" % (1 if do_tuner else 0),
           "bt_update:0",
           "middleware_update:%d" % (1 if want_mw else 0)]
    if want_mw:
        cfg.append("[file]:[opt]")
    if do_ffmpeg:
        cfg.append("[file]:[etc]")
    config_txt = "\n".join(cfg) + "\n"
    tag = "+".join([p for p in [("NA-tuner" if do_tuner else ""),
                                ("media" if do_media else ""),
                                ("ffmpeg" if do_ffmpeg else ""),
                                ("font" if do_font else "")] if p]) or "noop"
    before = "#!/bin/sh\necho before_app_update RCD330-%s\n" % tag
    if do_font:
        before += FONT_CP_LINES
    after = "#!/bin/sh\necho after_app_update RCD330-%s\n" % tag

    # Collect members, then emit parent-directory entries before their files.
    # The RCD330 updater's overlay step ([file]:[opt] etc.) needs the directory
    # members present in the tar, or it fails to read the package ("meta info
    # file could not be read"). USTAR format + root ownership match the stock
    # VariantConflictByPass partial-flash package that is known to apply.
    members = [("config.txt", config_txt.encode(), 0o644),
               ("opt/stdplus.ini", new_std.encode("latin-1"), 0o644),
               ("script/before_app_update.sh", before.encode(), 0o755),
               ("script/after_app_update.sh", after.encode(), 0o755)]
    if do_tuner:
        members.append(("vipImage.bin", bytes(vip), 0o755))
    if do_media:
        members.append(("opt/media", bytes(media), 0o755))
    if do_ffmpeg:
        members.append((RACE_CFG_MEMBER, racecfg.encode("latin-1"), 0o644))
    if do_font:
        # fonts ride in script/, copied to /opt/gresfiles by before_app_update.sh
        for base, data in font_ttfs:
            members.append(("script/" + base, data, 0o644))

    dirs = []
    seen = set()
    for name, _, _ in members:
        parts = name.split("/")[:-1]
        for i in range(1, len(parts) + 1):
            d = "/".join(parts[:i])
            if d and d not in seen:
                seen.add(d)
                dirs.append(d)

    with tarfile.open(out_path, "w", format=tarfile.USTAR_FORMAT) as out:
        for d in dirs:
            out.addfile(dir_ti(d))
        for name, data, mode in members:
            out.addfile(ti(name, data, mode), io.BytesIO(data))
    return ap_ver


def build_full(in_tar, do_tuner, do_media, out_path, ap_ver_override, force,
               font_ttfs=None, do_ffmpeg=False, debug_logs=True, do_rds_below=False,
               do_homebrew=False, do_album_art=False, do_no_pause_mute=False, do_net_shell=False):
    do_font = bool(font_ttfs)
    # Patch the components first
    with tarfile.open(in_tar, "r:*") as tf:
        stdplus = read_member(tf, STDPLUS_MEMBER).decode("latin-1")
        vip = patch_vip(bytearray(read_member(tf, VIP_MEMBER)), force) if do_tuner else None
        # opt/media gets two independent patches that can both apply: the
        # --media audio-format-mask byte patch (patch_media), then the
        # --ffmpeg-media add-needed (patch_opt_media_elf) layered on top of
        # whatever patch_media produced (or the raw stock bytes if --media
        # wasn't passed).
        media = patch_media(bytearray(read_member(tf, MEDIA_MEMBER)), force) if do_media else None
        # opt/hmi and opt/media load the shim ONLY for log capture, so a
        # --no-debug-logs build leaves both ELF files un-patchelf'd.
        if do_ffmpeg and debug_logs:
            media_base = bytes(media) if do_media else read_member(tf, MEDIA_MEMBER)
            media = bytearray(patch_opt_media_elf(media_base))
        racecfg = (patch_race_config(read_member(tf, RACE_CFG_MEMBER).decode("latin-1"), force)
                   if do_ffmpeg else None)
        media_player = patch_media_player(read_member(tf, MEDIA_PLAYER_MEMBER)) if do_ffmpeg else None
        # opt/hmi: optional tuner-page byte patch first, then (debug builds) the
        # add-needed on top of it.
        hmi = (bytes(patch_hmi_rds_below(bytearray(read_member(tf, HMI_MEMBER)), force))
               if do_rds_below else None)
        bt = None
        if do_no_pause_mute:
            # byte patches at stock offsets: before any DT_NEEDED edit of the file
            hb = bytearray(hmi if hmi is not None else read_member(tf, HMI_MEMBER))
            apply_byte_patches(hb, HMI_NO_PAUSE_MUTE_PATCHES, HMI_MEMBER, force)
            hmi = bytes(hb)
            bt = bytearray(read_member(tf, BT_MEMBER))
            apply_byte_patches(bt, BT_NO_PAUSE_MUTE_PATCHES, BT_MEMBER, force)
            print(f"  {HMI_MEMBER}, {BT_MEMBER}: pause no longer mutes, volume 0 no longer pauses "
                  f"-> md5 {md5_12(hmi)}, {md5_12(bytes(bt))}")
        if do_ffmpeg and debug_logs:
            hmi = patch_hmi(hmi if hmi is not None else read_member(tf, HMI_MEMBER))
        if do_homebrew:
            hmi = patch_hmi_homebrew(hmi if hmi is not None else read_member(tf, HMI_MEMBER))
            print(f"  {HMI_MEMBER}: DT_NEEDED libhb_tap.so (homebrew key tap) "
                  f"-> md5 {md5_12(hmi)}")
        if do_album_art:
            # libalbumart.so goes into both programs: media_player (finds the picture) and
            # opt/hmi (shows it). Added last, so it is the first DT_NEEDED and its wrappers
            # run before libmedia_fixes.so's (both pass on with RTLD_NEXT).
            if not ALBUMART_SO.is_file():
                raise SystemExit("missing %s -- run tools/homebrew/fetch_stb.sh and "
                                 "tools/albumart/build.sh first (docs/reproducing.md)" % ALBUMART_SO)
            hmi = add_needed(hmi if hmi is not None else read_member(tf, HMI_MEMBER),
                             "libalbumart.so", "hmi")
            media_player = add_needed(media_player if media_player is not None
                                      else read_member(tf, MEDIA_PLAYER_MEMBER),
                                      "libalbumart.so", "media_player")
            print(f"  {HMI_MEMBER}, {MEDIA_PLAYER_MEMBER}: DT_NEEDED libalbumart.so (album art)")
        launch_sh = None
        if do_ffmpeg or do_homebrew:
            launch_sh = read_member(tf, LAUNCH_SH_MEMBER).decode("latin-1")
            if do_ffmpeg:
                launch_sh = patch_launch_sh(launch_sh, force, debug_logs)
            if do_homebrew:
                launch_sh = patch_launch_sh_homebrew(launch_sh)
    new_std, ap_ver = bump_ap_ver(stdplus, ap_ver_override)

    replacements = {STDPLUS_MEMBER: new_std.encode("latin-1")}
    if do_tuner:
        replacements[VIP_MEMBER] = bytes(vip)
    if media is not None:
        replacements[MEDIA_MEMBER] = bytes(media)
    if do_ffmpeg:
        replacements[RACE_CFG_MEMBER] = racecfg.encode("latin-1")
    if media_player is not None:
        replacements[MEDIA_PLAYER_MEMBER] = media_player
    if launch_sh is not None:
        replacements[LAUNCH_SH_MEMBER] = launch_sh.encode("latin-1")
    if hmi is not None:
        replacements[HMI_MEMBER] = hmi
    if bt is not None:
        replacements[BT_MEMBER] = bytes(bt)

    # Fonts are baked straight into the rootfs at opt/gresfiles/<name> (a full
    # reflash writes the whole filesystem, so no install script is needed).
    font_targets = {}
    if do_font:
        for base, data in font_ttfs:
            font_targets[GRESFILES_DIR + "/" + base] = data

    # qtdemux/oggdemux + their runtime deps + the typefind-fix shim: brand new
    # files not present in any stock image, so they always get appended, never
    # replaced in place -- same mechanism as a brand-new font file.
    new_file_targets = {}
    if do_ffmpeg:
        new_file_targets["opt/gstplugins/libgstisomp4.so"] = (QTDEMUX_SO.read_bytes(), 0o755)
        new_file_targets["opt/gstplugins/libgstogg.so"] = (OGGDEMUX_SO.read_bytes(), 0o755)
        new_file_targets["opt/lib/libogg.so.0"] = (LIBOGG_SO.read_bytes(), 0o755)
        new_file_targets["opt/lib/libmedia_fixes.so"] = (MEDIA_FIXES_SHIM_SO.read_bytes(), 0o755)
        if debug_logs:
            # the marker holds this build's AP_VER; the shim ignores a marker that does not
            # match the installed firmware (a stale one from an older build stays on the unit)
            new_file_targets[DEBUG_MARKER_MEMBER] = ((ap_ver + "\n").encode(), 0o644)
        # Notices + licence texts for the binaries added above (re-notes/licenses-screen.md).
        for lic in sorted(LICENSES_DIR.glob("*.txt")):
            new_file_targets["opt/licenses/" + lic.name] = (lic.read_bytes(), 0o644)
    if do_homebrew:
        new_file_targets["opt/lib/libhb_tap.so"] = (HB_TAP_SO.read_bytes(), 0o755)
        new_file_targets["opt/hb_launcher"] = (HB_LAUNCHER.read_bytes(), 0o755)
        new_file_targets["opt/hb_envdump.sh"] = (HB_ENVDUMP_SH.read_bytes(), 0o755)
        for lic in sorted(HB_LICENSES_DIR.glob("*.txt")):
            new_file_targets["opt/licenses/" + lic.name] = (lic.read_bytes(), 0o644)
    if do_net_shell:
        for f in (NET_DROPBEAR, NET_SH):
            if not f.is_file():
                raise SystemExit("missing %s -- run tools/net/fetch_dropbear.sh and "
                                 "tools/net/build.sh first (docs/reproducing.md)" % f)
        new_file_targets["opt/dropbearmulti"] = (NET_DROPBEAR.read_bytes(), 0o755)
        new_file_targets["opt/hb_net.sh"] = (NET_SH.read_bytes(), 0o755)
        for lic in sorted(NET_LICENSES_DIR.glob("*.txt")):
            new_file_targets["opt/licenses/" + lic.name] = (lic.read_bytes(), 0o644)
        print("  opt/dropbearmulti, opt/hb_net.sh: SSH server and USB Ethernet script (started from the launcher only)")
    if do_album_art:
        new_file_targets["opt/lib/libalbumart.so"] = (ALBUMART_SO.read_bytes(), 0o755)
        for lic in sorted(ALBUMART_LICENSES_DIR.glob("*.txt")):
            new_file_targets["opt/licenses/" + lic.name] = (lic.read_bytes(), 0o644)
    font_pending = set(font_targets)
    new_file_pending = set(new_file_targets)

    # Re-stream the whole package, substituting the patched members in place
    with tarfile.open(in_tar, "r:*") as tf, tarfile.open(out_path, "w") as out:
        for m in tf.getmembers():
            if m.isfile() and m.name in replacements:
                data = replacements.pop(m.name)
                nm = tarfile.TarInfo(m.name)
                nm.size = len(data); nm.mode = m.mode
                nm.mtime = m.mtime; nm.uid = m.uid; nm.gid = m.gid
                nm.uname = m.uname; nm.gname = m.gname; nm.type = m.type
                out.addfile(nm, io.BytesIO(data))
            elif m.isfile() and m.name in font_targets:
                # replace an existing gresfiles font with the CJK/intl version
                data = font_targets[m.name]
                font_pending.discard(m.name)
                nm = tarfile.TarInfo(m.name)
                nm.size = len(data); nm.mode = m.mode
                nm.mtime = m.mtime; nm.uid = m.uid; nm.gid = m.gid
                nm.uname = m.uname; nm.gname = m.gname; nm.type = m.type
                out.addfile(nm, io.BytesIO(data))
            else:
                out.addfile(m, tf.extractfile(m) if m.isfile() else None)
        # append any fonts that were new (not present in the stock rootfs)
        for name in sorted(font_pending):
            data = font_targets[name]
            out.addfile(ti(name, data, 0o644), io.BytesIO(data))
        # append the qtdemux/oggdemux/shim files (brand new paths in every stock
        # image we've seen -- opt/gstplugins doesn't exist yet, so give it an
        # explicit directory entry; opt/lib already exists in stock, no dir entry
        # needed for files landing directly in it)
        if do_ffmpeg:
            out.addfile(dir_ti("opt/gstplugins"))
        if new_file_pending:
            out.addfile(dir_ti("opt/licenses"))
        for name in sorted(new_file_pending):
            data, mode = new_file_targets[name]
            out.addfile(ti(name, data, mode), io.BytesIO(data))
    if replacements:
        print("WARNING: these members were not found to replace: %s"
              % ", ".join(replacements), file=sys.stderr)
    return ap_ver


def main():
    ap = argparse.ArgumentParser(
        description="Patch a stock RCD330 firmware .tar with the NA band-plan and/or "
                    "media all-formats patch.",
        epilog="You supply your own stock image; no VW firmware is included in this tool.")
    ap.add_argument("input", help="stock std_plus_pss .tar you provide")
    ap.add_argument("--tuner", action="store_true", help="apply the NA band-plan (VIP) patch")
    ap.add_argument("--media", action="store_true", help="apply the media all-formats (opt/media) patch")
    ap.add_argument("--full", action="store_true",
                    help="full reflash package (default: minimal, only the patched components)")
    ap.add_argument("-o", "--output", help="output .tar path (default: auto-named)")
    ap.add_argument("--sw-ver", help="software number shown by the unit (the input's own, e.g. 5532 or "
                                     "5624), as a label of up to 8 letters, digits or '-' (e.g. 5533NA), "
                                     "or '+' for the input's number plus one, optionally with a suffix "
                                     "('+NA': 5532 -> 5533NA, 5624 -> 5625NA); "
                                     "sets CUSTM_PQ and CUSTM_MQB in opt/stdplus.ini. "
                                     "Cosmetic label only; default: unchanged")
    ap.add_argument("--sw-build", action="store_true",
                    help="append '.NN', the last number of AP_VER, to the software label the unit shows "
                         "(5533NA with AP_VER 5.9.9.46 -> 5533NA.46); the file name keeps the plain label")
    ap.add_argument("--ap-ver", help="AP_VER to stamp (default: stock + 1; must differ from "
                                     "the version currently installed on your unit)")
    ap.add_argument("--force", action="store_true",
                    help="patch even if byte/size checks fail (unsupported builds; risky)")
    ap.add_argument("--font", metavar="FONT_TAR",
                    help="path to a font-patch .tar (e.g. the Korea/CJK font patch); its "
                         "*.ttf glyph files are installed to /opt/gresfiles on the unit")
    ap.add_argument("--no-pause-mute", action="store_true",
                    help="with --full: pause no longer mutes (on-screen pause, and a Bluetooth phone "
                         "reporting 'paused', which otherwise silences the phone's other apps), and "
                         "volume 0 no longer pauses playback (re-notes/mute-and-pause.md)")
    ap.add_argument("--rds-below", action="store_true",
                    help="with --full: on the radio page keep the frequency in the large "
                         "field and show the RDS station name on the line below it, instead "
                         "of the North America layout where the name replaces the frequency "
                         "(opt/hmi byte patch; re-notes/rds-pipeline.md)")
    ap.add_argument("--album-art", action="store_true",
                    help="with --full: show album art on the media page for SD / USB tracks "
                         "(re-notes/album-art.md): the picture embedded in the file, else "
                         "folder.jpg / cover.jpg / album.jpg / front.jpg (.jpeg, .png) next to "
                         "it. Adds /opt/lib/libalbumart.so and a DT_NEEDED entry for it on "
                         "usr/bin/media_player and opt/hmi (no code bytes changed). Independent "
                         "of --homebrew. Build the library first with tools/albumart/build.sh. "
                         "Tested in the emulator only.")
    ap.add_argument("--net-shell", action="store_true",
                    help="with --homebrew: add an SSH server (dropbear, /opt/dropbearmulti) and "
                         "/opt/hb_net.sh, started by the launcher's Network entry. It loads the "
                         "firmware's own USB Ethernet driver (opt/asix.ko: ASIX AX88772 adapters), "
                         "sets an address (DHCP, else 192.168.77.2) and starts the server, and only "
                         "if a drive has homebrew/net/authorized_keys (keys only, no passwords). "
                         "For test sessions; gives root access to whoever holds such a key. Build "
                         "first with tools/net/fetch_dropbear.sh and tools/net/build.sh. File name "
                         "tag Net. Not tried on a unit.")
    ap.add_argument("--homebrew", action="store_true",
                    help="with --full: add the homebrew launcher (docs/homebrew-launcher.md). "
                         "Adds /opt/hb_launcher (touch menu on a key chord: PHONE+SETUP held "
                         "2 s on a PQ unit), /opt/lib/libhb_tap.so (key tap, loaded by opt/hmi "
                         "through an added DT_NEEDED, no code bytes changed) and "
                         "/opt/hb_envdump.sh (writes one hardware/software report per boot to "
                         "rcd330_env/ on a USB drive, at most 30 files), and starts the launcher "
                         "and the report from opt/launch.sh. Build the binaries first with "
                         "tools/homebrew/build.sh. Tested in the emulator only.")
    ap.add_argument("--no-debug-logs", action="store_true",
                    help="with --ffmpeg-media: end-user build. Keeps every playback fix but "
                         "omits the diagnostics: no forced gboRaceLogs, no GStreamer/stdout "
                         "capture to /tmp/gst_logs, no USB log-copy loop in launch.sh, and "
                         "opt/hmi and opt/media are left unmodified (they only load the shim "
                         "for log capture). Output is named 'ffmpeg' instead of 'ffmpeg-dbglog'.")
    ap.add_argument("--ffmpeg-media", action="store_true",
                    help="fix M4A and OGG playback (confirmed working end-to-end in the QEMU "
                         "emulator). Edits etc/race_mp_config.xml (platform=opensource, "
                         "qtdemux/oggdemux demuxer roles, aacdec/aacplusdec->ffdec_aac), drops "
                         "in Debian qtdemux/oggdemux .so plugins + libogg.so.0 (the shipped "
                         "firmware has neither), adds GST_PLUGIN_PATH/GST_REGISTRY_FORK=no to "
                         "opt/launch.sh, and patches usr/bin/media_player (via patchelf "
                         "--add-needed, no code bytes changed) to depend on a small shim that "
                         "registers the typefind functions those two demuxer plugins never "
                         "register themselves (confirmed root cause via decompilation -- see "
                         "extracted/debian-gst-plugins/SOURCE.txt). Also captures per-attempt "
                         "diagnostics for real-hardware debugging (no serial console on the "
                         "unit): each media_player invocation gets its own never-overwritten "
                         "/tmp/gst_logs/{gst,app}_NNNN.log (GStreamer debug + stdout/stderr, "
                         "including media_player's own gboRaceLogs diagnostics, which the old "
                         "static GST_DEBUG_FILE setup never captured at all), copied to any "
                         "mounted USB FAT medium (not the SD slot) by a background loop in opt/launch.sh (which "
                         "now re-copies a file whenever it grows, not just once). Also "
                         "patches opt/hmi and opt/media the same way (add-needed only, no code "
                         "bytes changed) to capture their stdout/stderr to "
                         "/tmp/gst_logs/{hmi,media}_NNNN.log -- one file per boot each, for "
                         "diagnosing browse/enumeration-level issues (e.g. a drive showing no "
                         "playable files) that happen before media_player is ever invoked; "
                         "opt/media additionally gets gboRaceLogs forced on (same mechanism as "
                         "media_player) since librace_iface.so exports it and opt/media links "
                         "that lib directly. Needs --full (not yet supported in minimal/partial "
                         "packages). ALAC-in-M4A still needs a separate media_player fix (not "
                         "yet done).")
    args = ap.parse_args()

    if not (args.tuner or args.media or args.font or args.ffmpeg_media or args.rds_below
            or args.homebrew or args.album_art or args.no_pause_mute):
        ap.error("choose at least one of --tuner / --media / --font / --ffmpeg-media / "
                 "--rds-below / --homebrew / --album-art")
    if args.no_pause_mute and not args.full:
        ap.error("--no-pause-mute needs --full")
    if args.rds_below and not args.full:
        ap.error("--rds-below needs --full")
    if args.net_shell and not args.homebrew:
        ap.error("--net-shell needs --homebrew")
    if args.homebrew and not args.full:
        ap.error("--homebrew needs --full")
    if args.album_art and not args.full:
        ap.error("--album-art needs --full")

    font_ttfs = load_font_ttfs(args.font) if args.font else None

    if args.sw_ver and not re.fullmatch(r"[0-9A-Za-z-]{1,8}|\+[0-9A-Za-z-]{0,7}", args.sw_ver):
        ap.error("--sw-ver must be 1-8 letters, digits or '-' (e.g. 5533NA), "
                 "or '+' with an optional suffix (e.g. +NA) for the input's number plus one")

    # Resolve AP_VER once, up front, so it can go in the auto-named filename
    # too -- peek opt/stdplus.ini ourselves rather than letting the builder
    # pick it, and pass that exact value through as the override below so
    # the filename and the stamped AP_VER never disagree.
    with tarfile.open(args.input, "r:*") as tf:
        stdplus_peek = read_member(tf, STDPLUS_MEMBER).decode("latin-1")
    if args.sw_ver:
        # "+SUFFIX": the input's own software number plus one, then the suffix
        # (5532 -> 5533, 5624 -> 5625), so the label follows whichever stock
        # package is being patched.
        if args.sw_ver.startswith("+"):
            m = re.search(r"(?m)^CUSTM_PQ=(\S+)", stdplus_peek)
            if not m or not m.group(1).isdigit():
                ap.error("--sw-ver %s: the input's software number (CUSTM_PQ=%s in opt/stdplus.ini) "
                         "is not a plain number; give the label in full"
                         % (args.sw_ver, m.group(1) if m else "missing"))
            stock_sw = m.group(1)
            args.sw_ver = str(int(stock_sw) + 1).zfill(len(stock_sw)) + args.sw_ver[1:]
            if len(args.sw_ver) > 8:
                ap.error("--sw-ver: '%s' is longer than 8 characters" % args.sw_ver)
        global SW_VER_OVERRIDE
        SW_VER_OVERRIDE = args.sw_ver
    if args.sw_build:
        global SW_VER_BUILD
        SW_VER_BUILD = True
    _, resolved_ap_ver = bump_ap_ver(stdplus_peek, args.ap_ver)

    out = args.output
    if not out:
        # cross-platform basename (handles both / and \ path separators)
        base = re.sub(r"\.tar$", "", re.split(r"[\\/]", args.input)[-1]) or "rcd330"
        # With --sw-ver, the stock software number in the input name (e.g. the
        # "5532" in std_plus_pss-6.5inch_5532_VW_PQ_ROW) becomes the new label.
        if args.sw_ver:
            m = re.search(r"(?m)^CUSTM_PQ=(\S+)", stdplus_peek)
            if m:
                base = base.replace("_%s_" % m.group(1), "_%s_" % args.sw_ver, 1)
        # Short tags, in this fixed order, so the name says what was patched but
        # stays well under 100 characters: the unit's updater refused packages
        # with 102- and 111-character names ("meta info file could not be read")
        # while 100 flashed.
        #   DBG-      prefix on the whole tag list: debug-logging build
        #             (--ffmpeg-media without --no-debug-logs)
        #   ffmpeg    --ffmpeg-media
        #   media     --media without --ffmpeg-media
        #   NAfreq    --tuner (NA band plan)
        #   KRfont    --font
        #   RDSline   --rds-below
        #   NoPM      --no-pause-mute
        #   Art       --album-art
        #   HB        --homebrew
        #   Net       --net-shell
        parts = []
        if args.ffmpeg_media:
            parts.append("ffmpeg")
        elif args.media:
            parts.append("media")
        if args.tuner:
            parts.append("NAfreq")
        if args.font:
            parts.append("KRfont")
        if args.rds_below:
            parts.append("RDSline")
        if args.no_pause_mute:
            parts.append("NoPM")
        if args.album_art:
            parts.append("Art")
        if args.homebrew:
            parts.append("HB")
        if args.net_shell:
            parts.append("Net")
        dbg = "DBG-" if (args.ffmpeg_media and not args.no_debug_logs) else ""
        out = "%s_%s%s_%s%s.tar" % (base, dbg, "+".join(parts), resolved_ap_ver,
                                   "" if args.full else "_min")

    print("Input : %s" % args.input)
    print("Patches: %s%s%s%s%s%s | scope: %s"
          % ("tuner " if args.tuner else "", "media " if args.media else "",
             "ffmpeg " if args.ffmpeg_media else "", "font " if args.font else "",
             "rds-below " if args.rds_below else "",
             ("album-art " if args.album_art else "") + ("homebrew " if args.homebrew else "")
             + ("no-pause-mute " if args.no_pause_mute else "") + ("net-shell" if args.net_shell else ""),
             "full reflash" if args.full else "minimal"))
    if args.full:
        ap_ver = build_full(args.input, args.tuner, args.media, out, resolved_ap_ver, args.force,
                            font_ttfs, args.ffmpeg_media, not args.no_debug_logs,
                            args.rds_below, args.homebrew, args.album_art, args.no_pause_mute, args.net_shell)
    else:
        ap_ver = build_minimal(args.input, args.tuner, args.media, out, resolved_ap_ver,
                               args.force, font_ttfs, args.ffmpeg_media)

    with open(out, "rb") as f:
        total = f.seek(0, 2)
    print("Output: %s  (%d bytes)" % (out, total))
    if len(os.path.basename(out)) > 100:
        print("WARNING: output filename is %d characters; the unit's updater has refused "
              "names over 100. Rename it shorter (keep the std_plus_pss-6.5inch prefix "
              "and .tar)." % len(os.path.basename(out)), file=sys.stderr)
    print("Stamped AP_VER=%s" % ap_ver)
    print("  NOTE: AP_VER must differ from the version currently installed on your "
          "unit, or sysupdate will skip the package. Override with --ap-ver if needed.")
    print("Flash via the unit's normal USB update. Keep your STOCK .tar to recover.")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Step-by-step wrapper around rcd330_patcher.py.

    python3 tools/wizard.py [stock_firmware.tar]

Checks the tools on this machine, looks at the firmware file you give it, asks
which patches you want, fetches and builds what those patches need, then runs
the patcher and tells you where the update file is. It does nothing the
individual scripts do not do; the exact patcher command is printed at the end.

    --yes            take the default answer to every question (needs the tar
                     on the command line)
    --out-dir DIR    where to write the update file (default: current directory)
    --ssh HOST       build the add-ons on HOST over SSH instead of locally
                     (passed to the build scripts; HOST needs zig)
"""
import argparse
import hashlib
import json
import os
import platform
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
import rcd330_patcher as P  # noqa: E402

TTY = sys.stdout.isatty()
ASSUME_YES = False


def c(code, s):
    return "\033[%sm%s\033[0m" % (code, s) if TTY else s


def head(s):
    print("\n" + c("1", "== %s ==" % s))


def ok(s):
    print("  " + c("32", "ok  ") + " " + s)


def bad(s):
    print("  " + c("31", "miss") + " " + s)


def note(s):
    print("  " + c("33", "note") + " " + s)


def stop(msg, code=1):
    print("\n" + msg)
    sys.exit(code)


def ask(question, default=""):
    shown = " [%s]" % default if default else ""
    if ASSUME_YES:
        print("%s%s: %s" % (question, shown, default))
        return default
    try:
        a = input("%s%s: " % (question, shown)).strip()
    except (EOFError, KeyboardInterrupt):
        stop("Cancelled. Nothing was written.")
    return a or default


def yn(question, default):
    d = "Y/n" if default else "y/N"
    while True:
        a = ask("%s (%s)" % (question, d)).lower()
        if not a:
            return default
        if a in ("y", "yes"):
            return True
        if a in ("n", "no"):
            return False
        print("  Please answer y or n.")


def clean_path(s):
    """A path typed or dragged into a terminal: may be quoted or have escaped spaces."""
    s = s.strip()
    if s.startswith("file://"):
        s = s[7:]
    try:
        parts = shlex.split(s)
        if len(parts) == 1:
            s = parts[0]
    except ValueError:
        pass
    return Path(os.path.expanduser(s))


# --------------------------------------------------------------------------
# Tools
# --------------------------------------------------------------------------
def install_hint(pkgs):
    for mgr, cmd in (("apt-get", "sudo apt install"), ("dnf", "sudo dnf install"),
                     ("pacman", "sudo pacman -S"), ("zypper", "sudo zypper install"),
                     ("brew", "brew install")):
        if shutil.which(mgr):
            return "%s %s" % (cmd, " ".join(pkgs))
    return "install: %s" % " ".join(pkgs)


LOCAL_ZIG = ROOT / "extracted/zig/zig"
ZIG_PLATFORMS = {("Linux", "x86_64"), ("Linux", "aarch64"), ("Linux", "arm64"),
                 ("Darwin", "x86_64"), ("Darwin", "arm64")}


def find_zig():
    """Same order as the build scripts: $ZIG, then the fetched one, then PATH."""
    if os.environ.get("ZIG"):
        return shutil.which(os.environ["ZIG"])
    if LOCAL_ZIG.is_file():
        return str(LOCAL_ZIG)
    return shutil.which("zig")


def check_tools(ssh_host):
    """Returns the set of available tool names."""
    head("1. Tools on this machine")
    have = set()
    if sys.version_info < (3, 8):
        stop("Python 3.8 or newer is needed; this is %s." % platform.python_version())
    ok("python %s" % platform.python_version())
    if os.name == "nt":
        stop("The fetch and build scripts are bash scripts. On Windows run this "
             "inside WSL (Ubuntu from the Microsoft Store works).")
    # only tools that a step still to do needs count as missing (a release zip
    # ships the built files, so there it is just patchelf)
    pending = set()
    for opt in OPTION_STEPS:
        pending |= set(steps_for(opt, ssh_host))
    wanted_tools = {"bash", "patchelf"}
    for st in pending:
        wanted_tools |= STEPS[st][2]
    missing_pkgs = []
    # the patcher runs patchelf on an SSH host instead of locally when
    # RCD330_PATCHELF_SSH names one (see rcd330_patcher.py _patchelf); honour the
    # same variable here so a machine without a local patchelf is not blocked
    patchelf_ssh = os.environ.get("RCD330_PATCHELF_SSH", "").strip()
    for tool, pkg, why in (
            ("bash", "bash", "needed to run the fetch and build scripts"),
            ("patchelf", "patchelf", "needed for music formats, album art and the launcher"),
            ("curl", "curl", "needed to download the Debian libraries, stb headers and zig"),
            ("ar", "binutils", "needed to unpack the Debian packages"),
            ("tar", "tar", "needed to unpack the downloads"),
            ("xz", "xz-utils" if shutil.which("apt-get") else "xz", "needed to unpack the downloads"),
            ("cmake", "cmake", "needed to build the fast JPEG library for the launcher"),
            ("sha256sum", "coreutils", "needed to check the downloads")):
        if tool == "patchelf" and not shutil.which(tool) and patchelf_ssh:
            have.add(tool)
            ok("patchelf  on %s over SSH (RCD330_PATCHELF_SSH; not checked here)" % patchelf_ssh)
        elif shutil.which(tool):
            have.add(tool)
            ok(tool)
        elif tool not in wanted_tools:
            print("  -    %-9s not installed, and not needed: the files it is for are already here" % tool)
        else:
            bad("%-9s %s" % (tool, why))
            missing_pkgs.append(pkg)
    if not (pending & BUILD_STEPS):
        ok("zig       not needed: the add-ons are already built")
    elif ssh_host:
        have.add("zig")
        ok("zig       on %s over SSH (not checked here)" % ssh_host)
    else:
        z = find_zig()
        if z:
            have.add("zig")
            try:
                v = subprocess.run([z, "version"], capture_output=True, text=True,
                                   timeout=20).stdout.strip()
            except (OSError, subprocess.SubprocessError):
                v = "?"
            ok("zig %s  (%s)" % (v, z))
        elif ((platform.system(), platform.machine()) in ZIG_PLATFORMS
              and {"curl", "tar", "xz"} <= have
              and (shutil.which("sha256sum") or shutil.which("shasum"))):
            have.add("zig-fetch")
            note("zig is not installed. It is needed to build the media library, album art")
            print("       and launcher. The wizard can download it into this folder later")
            print("       (about 55 MB, from ziglang.org, nothing installed system-wide).")
        else:
            bad("zig       needed to build the media library, album art and launcher")
            print("         Get it from https://ziglang.org/download/ (0.17.1 was used),")
            print("         unpack it and put 'zig' on your PATH, or set ZIG=/path/to/zig.")
    if missing_pkgs:
        print("\n  To install the missing ones:  " + install_hint(sorted(set(missing_pkgs))))
        print("  Patches that need a missing tool are switched off until it is installed.")
        if yn("  Stop here so you can install them and run this again?", True):
            stop("Stopped. Nothing was written.", 0)
    return have


# --------------------------------------------------------------------------
# Firmware file
# --------------------------------------------------------------------------
# SHA-256 of the files used for development and all tests. Reported for reference
# only: the patcher checks the bytes of the components it changes, not these.
REFERENCE_SHA256 = {
    "2f1c0b325b488f6ba2679c69138df8113700b343f84483469b68de915ee7a2d6":
        "std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar",
    "9d8c8b2888ab0726dfef971a9a4cdb859524ed43bb8653da0acc9547f3ff8a02":
        "std_plus_pss-6.5inch_Korea_font_patch.tar",
}


def sha256_big(path):
    h = hashlib.sha256()
    with open(str(path), "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def report_reference(path, indent="  "):
    digest = sha256_big(path)
    name = REFERENCE_SHA256.get(digest)
    if name:
        print("%sSHA-256 %s... matches the reference file %s" % (indent, digest[:16], name))
    else:
        print("%sSHA-256 %s... is not one of the reference files (not an error; the "
              "contents are checked next)" % (indent, digest[:16]))
    return digest


def bytes_match(data, patches):
    return all(bytes(data[o:o + len(orig)]) == orig for o, orig, _ in patches)


def inspect_firmware(path):
    """Returns a dict describing the file, or stops with a plain message."""
    head("2. Firmware file")
    if not path.is_file():
        stop("Not found: %s" % path)
    if not tarfile.is_tarfile(str(path)):
        stop("%s is not a tar file. Give the std_plus_pss-...tar update file as it "
             "came, not unpacked and not zipped." % path.name)
    info = {"path": path}
    print("  Reading %s (%d MB), this takes a moment..."
          % (path.name, path.stat().st_size // (1 << 20)))
    with tarfile.open(str(path), "r:*") as tf:
        names = set(tf.getnames())

        def get(member):
            if member not in names:
                return None
            f = tf.extractfile(member)
            return f.read() if f else None

        ini = get(P.STDPLUS_MEMBER)
        if ini is None:
            stop("This tar has no %s, so it is not a full RCD330 update package "
                 "(a font patch or a partial package will not work as the input)."
                 % P.STDPLUS_MEMBER)
        text = ini.decode("latin-1")
        m = re.search(r"(?m)^AP_VER=(\S+)", text)
        info["ap_ver"] = m.group(1) if m else None
        m = re.search(r"(?m)^CUSTM_PQ=(\S+)", text)
        info["sw_ver"] = m.group(1) if m else None
        _, info["next_ap_ver"] = P.bump_ap_ver(text, None)
        vip, media, hmi = get(P.VIP_MEMBER), get(P.MEDIA_MEMBER), get(P.HMI_MEMBER)
        info["has_launch"] = P.LAUNCH_SH_MEMBER in names
        info["has_player"] = P.MEDIA_PLAYER_MEMBER in names

    info["vip_ok"] = bool(vip) and len(vip) == P.VIP_SIZE and bytes_match(vip, P.VIP_CODE_PATCHES)
    info["media_ok"] = bool(media) and bytes_match(media, P.MEDIA_PATCHES)
    info["hmi_stock"] = bool(hmi) and hashlib.md5(hmi).hexdigest() == P.HMI_STOCK_MD5
    info["known"] = (info["hmi_stock"] and info["media_ok"] and info["vip_ok"]
                     and bool(vip) and P.md5_12(vip) == P.VIP_STOCK_MD5[:12]
                     and P.md5_12(media) == P.MEDIA_STOCK_MD5[:12])

    report_reference(path)
    print("  Software number %s, AP version %s" % (info["sw_ver"] or "?", info["ap_ver"] or "?"))
    if info["known"]:
        ok("this is the stock build the patches were made for")
    else:
        note("this is not byte-for-byte the stock build the patches were made for.")
        if not info["vip_ok"]:
            print("       Radio controller image differs: the band plan patch is not offered.")
        if not info["media_ok"]:
            print("       Media service differs: the media format patch is not offered.")
        if not info["hmi_stock"]:
            print("       Main UI program differs: RDS line, album art and launcher are not offered.")
        print("       If this file was already patched, start again from the stock file.")
    return info


# --------------------------------------------------------------------------
# Inputs the patches need (fetched or built)
# --------------------------------------------------------------------------
PREBUILT = ROOT / "extracted/prebuilt.json"


def sha256_file(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def prebuilt_ok(src_list, out_list):
    """A release zip ships built files with extracted/prebuilt.json, which records
    the hash of every built file and of the sources it came from. File dates do not
    survive every unzip tool, so for those files the hashes decide."""
    try:
        rec = json.loads(PREBUILT.read_text())["files"]
        for f in list(out_list) + [x for x in src_list if Path(x).is_file()]:
            if rec.get(Path(f).relative_to(ROOT).as_posix()) != sha256_file(f):
                return False
        return all(Path(o).relative_to(ROOT).as_posix() in rec for o in out_list)
    except (OSError, ValueError, KeyError):
        return False


def newer(src_list, out_list):
    """True if any output is missing or older than any source that exists."""
    outs = [Path(o) for o in out_list]
    if not all(o.is_file() for o in outs):
        return True
    if prebuilt_ok(src_list, out_list):
        return False
    newest_src = max((Path(s).stat().st_mtime for s in src_list if Path(s).is_file()), default=0)
    return newest_src > min(o.stat().st_mtime for o in outs)


STB = [HERE / "homebrew/stb_image.h", HERE / "homebrew/stb_truetype.h"]
# fetched/built add-ons with no path in rcd330_patcher.py
JPEG_SRC = ROOT / "extracted/image/libjpeg-turbo-3.0.4.tar.gz"      # tools/homebrew/fetch_libjpegturbo.sh
JPEG_A = ROOT / "extracted/image/install/lib/libjpeg.a"            # tools/homebrew/build_libjpegturbo.sh
DROPBEAR_SRC = ROOT / "extracted/net/dropbear-2026.95.tar.bz2"      # tools/net/fetch_dropbear.sh

# name -> (what it is, command, tools needed, is-it-needed test)
STEPS = {
    "zig": ("download the zig compiler 0.17.1 (about 55 MB, from ziglang.org, into extracted/zig)",
            ["tools/fetch_zig.sh"], {"bash", "curl", "tar", "xz"},
            lambda: find_zig() is None),
    "debian": ("download three Debian libraries (about 3 MB, from archive.debian.org)",
               ["tools/fetch_gst_dropins.sh"], {"bash", "curl", "ar", "tar", "sha256sum"},
               lambda: not all(f.is_file() for f in (P.QTDEMUX_SO, P.OGGDEMUX_SO, P.LIBOGG_SO))),
    "shim": ("build the media library",
             ["tools/build_shim.sh"], {"bash", "zig"},
             lambda: newer([HERE / "media_fixes_shim.c"], [P.MEDIA_FIXES_SHIM_SO])),
    "stb": ("download two stb headers (about 0.5 MB, from github.com/nothings/stb)",
            ["tools/homebrew/fetch_stb.sh"], {"bash", "curl", "sha256sum"},
            lambda: not all(f.is_file() for f in STB)),
    "art": ("build the album art library",
            ["tools/albumart/build.sh"], {"bash", "zig"},
            lambda: newer([HERE / "albumart/albumart.c"] + STB[:1], [P.ALBUMART_SO])),
    "jpeg_src": ("download the libjpeg-turbo source (about 2.4 MB, from github.com/libjpeg-turbo)",
                 ["tools/homebrew/fetch_libjpegturbo.sh"], {"bash", "curl", "sha256sum"},
                 lambda: not JPEG_SRC.is_file()),
    "jpeg": ("build the fast JPEG library for the launcher's image viewer",
             ["tools/homebrew/build_libjpegturbo.sh"], {"bash", "zig", "cmake"},
             lambda: not JPEG_A.is_file()),
    "hb": ("build the launcher",
           ["tools/homebrew/build.sh"], {"bash", "zig"},
           lambda: newer(sorted((HERE / "homebrew").glob("hb_*.[ch]")) + STB + [JPEG_A],
                         [P.HB_TAP_SO, P.HB_LAUNCHER])),
    "net_src": ("download the dropbear SSH server source (about 2.4 MB, from matt.ucc.asn.au)",
                ["tools/net/fetch_dropbear.sh"], {"bash", "curl", "sha256sum"},
                lambda: not DROPBEAR_SRC.is_file()),
    "net": ("build the SSH server for the remote shell",
            ["tools/net/build.sh"], {"bash", "zig"},
            lambda: not P.NET_DROPBEAR.is_file()),
}
# builds that take $ZIG and can run on an --ssh host. jpeg is left out on purpose:
# build_libjpegturbo.sh has no --ssh path (it needs cmake and builds locally), and
# the launcher build scp's the resulting libjpeg.a to the host itself.
BUILD_STEPS = {"shim", "art", "hb", "net"}
# net needs the launcher too (the patcher's --net-shell requires --homebrew); that is
# handled by forcing hb on when net is chosen (see choose()), not as a step dependency.
OPTION_STEPS = {"media": ["debian", "shim"], "art": ["art"], "hb": ["hb"], "net": ["net"]}
# What a step needs done first; only consulted when the step itself is needed, so a
# release zip that ships the built add-ons (but not their source tarballs) asks for no
# compiler, no cmake and no downloads. The launcher links libjpeg, so its source and
# build come before it; the SSH server's source comes before its build.
BUILD_DEPS = {"shim": ["zig"], "art": ["zig", "stb"],
              "hb": ["zig", "stb", "jpeg_src", "jpeg"], "net": ["zig", "net_src"]}


def steps_for(option, ssh_host=None):
    """Ordered steps still to do for this option, given what is already here."""
    out = []
    for s in OPTION_STEPS[option]:
        if not STEPS[s][3]():
            continue
        for dep in BUILD_DEPS.get(s, []):
            if dep == "zig" and ssh_host:
                continue
            if dep not in out and STEPS[dep][3]():
                out.append(dep)
        out.append(s)
    return out


def blockers(option, have):
    """Tools missing for this option, given what is already fetched/built."""
    need = {"patchelf"}
    todo = steps_for(option, "zig" in have and find_zig() is None)
    for s in todo:
        need |= STEPS[s][2]
    if "zig" in todo:
        need.discard("zig")          # fetched first, so the builds do not need it yet
        if "zig-fetch" not in have:
            need.add("zig")
    return sorted(need - have)


# --------------------------------------------------------------------------
# Questions
# --------------------------------------------------------------------------
def choose(info, have):
    head("3. What to patch")
    print("  Answer y or n. Enter takes the answer in capitals.\n")
    sel = {}

    def offer(key, title, lines, default, allowed=True, why_not=""):
        print(c("1", "  " + title))
        for ln in lines:
            print("    " + ln)
        if not allowed:
            print("    " + c("33", "Not available: " + why_not))
            sel[key] = False
        else:
            sel[key] = yn("    Add it?", default)
        print()

    b = blockers("media", have)
    offer("media", "More music formats",
          ["Plays M4A/AAC, ALAC, FLAC, OGG and WAV from SD and USB, next to MP3.",
           "Confirmed in a car. WMA plays only without embedded cover art."],
          True, info["media_ok"] and info["has_player"] and info["has_launch"] and not b,
          "missing " + ", ".join(b) if b else "this firmware file is not the supported stock build")
    if sel["media"]:
        sel["debug"] = yn("    Debug build that writes playback logs to a USB stick? "
                          "Only useful for reporting a problem.", False)
        print()
    else:
        sel["debug"] = False

    offer("tuner", "North American radio band plan",
          ["FM in 0.2 MHz steps on odd frequencies, AM in 10 kHz steps.",
           "Only for a car driven in North America. Leave it off anywhere else.",
           "This one changes the radio controller image, which also runs power and CAN.",
           "Confirmed in a car, but it is the patch with the most at stake if it goes wrong."],
          False, info["vip_ok"], "the radio controller image in this file is not the stock one")

    offer("rds", "RDS station name on its own line",
          ["With North American settings the station name replaces the frequency.",
           "This keeps the frequency and shows the name on the line below it.",
           "Confirmed in a car."],
          sel["tuner"], info["hmi_stock"], "the main UI program in this file is not the stock one")

    offer("nopm", "Pause no longer mutes",
          ["On-screen pause, and a Bluetooth phone reporting 'paused' (which otherwise",
           "silences the phone's other apps), no longer mute, and volume 0 no longer",
           "pauses playback. Part of the standard build. Confirmed in a car."],
          True, info["hmi_stock"], "the main UI program in this file is not the stock one")

    print(c("1", "  Korean / CJK font"))
    print("    Shows Korean, Chinese and Japanese track titles instead of boxes.")
    print("    Needs VW's font patch file (std_plus_pss-6.5inch_Korea_font_patch.tar),")
    print("    which is not part of this project. Confirmed in a car.")
    sel["font"] = None
    while True:
        a = ask("    Path to the font patch tar, or Enter to skip")
        if not a:
            break
        p = clean_path(a)
        try:
            n = len(P.load_font_ttfs(str(p)))
            print("    Found %d font files." % n)
            report_reference(p, "    ")
            sel["font"] = p.resolve()
            break
        except (SystemExit, OSError, tarfile.TarError) as e:
            print("    That did not work (%s)." % e)
            if ASSUME_YES:
                break
    print()

    b = blockers("art", have)
    offer("art", "Album art",
          ["Shows the cover on the media page for SD and USB tracks: the picture inside",
           "the file, or folder.jpg / cover.jpg next to it. Tested on one unit."],
          True, info["hmi_stock"] and info["has_player"] and not b,
          "missing " + ", ".join(b) if b else "the main UI program in this file is not the stock one")

    b = blockers("hb", have)
    offer("hb", "Homebrew launcher (experimental)",
          ["Hold PHONE + SETUP for two seconds to open a small touch menu with a picture",
           "viewer, a file browser and system reports. It also writes a hardware report",
           "to a USB stick at each boot. Tested on one unit. Skip it unless you want to",
           "experiment."],
          False, info["hmi_stock"] and info["has_launch"] and not b,
          "missing " + ", ".join(b) if b else "the main UI program in this file is not the stock one")

    b = sorted(set(blockers("hb", have)) | set(blockers("net", have)))
    offer("net", "Remote shell over USB Ethernet (experimental)",
          ["Adds an SSH server, started only from the launcher's Network entry and only",
           "when a drive carries homebrew/net/authorized_keys. Loads the firmware's own",
           "USB Ethernet driver for ASIX AX88772 adapters. Needs, and turns on, the",
           "launcher. For test sessions; gives root to whoever holds the key."],
          False, info["hmi_stock"] and info["has_launch"] and not b,
          "missing " + ", ".join(b) if b else "the main UI program in this file is not the stock one")
    if sel["net"]:
        sel["hb"] = True        # the patcher's --net-shell requires --homebrew

    if not any((sel["media"], sel["tuner"], sel["rds"], sel["nopm"], sel["font"],
                sel["art"], sel["hb"], sel["net"])):
        stop("Nothing was selected, so there is nothing to build.")
    return sel


def versions(info, sel):
    head("4. Version numbers")
    print("  The unit only installs an update whose AP version differs from the one it")
    print("  already has. Stock is %s. If you flashed a build from this project before," % info["ap_ver"])
    print("  pick a number you have not used yet.")
    while True:
        ap = ask("  AP version for this build", info["next_ap_ver"])
        if re.fullmatch(r"\d+(\.\d+){3}", ap) and ap != info["ap_ver"]:
            break
        print("  Use four numbers with dots, like %s, and not the stock version." % info["next_ap_ver"])
        if ASSUME_YES:
            stop("Bad default version.")
    print("\n  The software number on the unit's system information screen (stock %s) can be"
          % info["sw_ver"])
    print("  changed so you can see on the unit that the patched build is installed.")
    print("  Up to 8 letters, digits or '-'. It is only a label. A '+' means the stock number")
    print("  plus one, and letters can follow it: '+NA' turns 5532 into 5533NA.")
    while True:
        sw = ask("  Software number, or Enter to leave it", "")
        if not sw or re.fullmatch(r"[0-9A-Za-z-]{1,8}|\+[0-9A-Za-z-]{0,7}", sw):
            break
        print("  Up to 8 letters, digits or '-', or a '+' with letters after it.")
    if sw.startswith("+") and (info["sw_ver"] or "").isdigit():
        sw = str(int(info["sw_ver"]) + 1).zfill(len(info["sw_ver"])) + sw[1:]
        print("  Software number: %s" % sw)
    return ap, sw


# --------------------------------------------------------------------------
# Run
# --------------------------------------------------------------------------
def run(cmd, cwd):
    print(c("2", "  $ " + " ".join(shlex.quote(str(x)) for x in cmd)))
    sys.stdout.flush()
    return subprocess.run([str(x) for x in cmd], cwd=str(cwd)).returncode


def prepare(sel, ssh_host):
    wanted = []
    for opt in ("media", "art", "hb", "net"):
        if sel[opt]:
            for s in steps_for(opt, ssh_host):
                if s not in wanted:
                    wanted.append(s)
    head("5. Getting the pieces the patches need")
    if not wanted:
        ok("everything is already here")
        return
    for s in wanted:
        print("  - " + STEPS[s][0])
    if not yn("  Do these now?", True):
        stop("Stopped. Nothing was written.")
    for s in wanted:
        cmd = ["bash", ROOT / STEPS[s][1][0]]
        if ssh_host and s in BUILD_STEPS:
            cmd += ["--ssh", ssh_host]
        if run(cmd, ROOT) != 0:
            hint = ""
            if s in BUILD_STEPS and not ssh_host and not LOCAL_ZIG.is_file():
                hint = (" If the compiler itself is the problem (builds were made with zig "
                        "0.17.1), run tools/fetch_zig.sh to get that version and try again.")
            stop("That step failed (%s). The message above says why. Fix it and run "
                 "the wizard again; finished steps are not repeated.%s" % (STEPS[s][0], hint))
        if STEPS[s][3]():
            stop("%s ran but its output is still missing." % STEPS[s][1][0])
    ok("done")


def main():
    global ASSUME_YES
    ap = argparse.ArgumentParser(description="Step-by-step RCD330 firmware patching.")
    ap.add_argument("firmware", nargs="?", help="stock std_plus_pss ... .tar")
    ap.add_argument("--yes", action="store_true", help="take every default answer")
    ap.add_argument("--out-dir", default=".", help="where to write the update file")
    ap.add_argument("--ssh", metavar="HOST", help="build the add-ons on HOST over SSH")
    args = ap.parse_args()
    ASSUME_YES = args.yes
    if args.yes and not args.firmware:
        ap.error("--yes needs the firmware tar on the command line")

    print(c("1", "RCD330 Noname firmware patching, step by step"))
    print("""
  This makes a patched copy of a stock firmware update file. Your stock file is
  only read, never changed.

  Flashing firmware can brick the head unit. Keep the stock file so you can
  flash it back, and do not flash on a weak battery. You do this at your own
  risk. Nothing here is affiliated with Volkswagen or Visteon.""")
    if not yn("\n  Continue?", True):
        stop("Stopped.", 0)

    have = check_tools(args.ssh)

    fw = args.firmware
    if not fw:
        print("\n  Which file is your stock firmware? It is a .tar of about 220 MB named like")
        print("  std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar. You can drag it into this window.")
        fw = ask("  Firmware file")
        if not fw:
            stop("No file given.")
    info = inspect_firmware(clean_path(fw).resolve())

    sel = choose(info, have)
    ap_ver, sw_ver = versions(info, sel)
    prepare(sel, args.ssh)

    cmd = [sys.executable, HERE / "rcd330_patcher.py", info["path"], "--full",
           "--ap-ver", ap_ver]
    if sel["media"]:
        cmd += ["--media", "--ffmpeg-media"]
        if not sel["debug"]:
            cmd.append("--no-debug-logs")
    if sel["tuner"]:
        cmd.append("--tuner")
    if sel["rds"]:
        cmd.append("--rds-below")
    if sel["nopm"]:
        cmd.append("--no-pause-mute")
    if sel["font"]:
        cmd += ["--font", sel["font"]]
    if sel["art"]:
        cmd.append("--album-art")
    if sel["hb"]:
        cmd.append("--homebrew")
    if sel["net"]:
        cmd.append("--net-shell")
    if sw_ver:
        cmd += ["--sw-ver", sw_ver]
    cmd.append("--sw-build")       # stamp the AP build number onto the on-unit label

    head("6. Build")
    picked = [t for k, t in (("media", "music formats"), ("tuner", "NA band plan"),
                             ("rds", "RDS line"), ("nopm", "pause-no-mute"),
                             ("font", "CJK font"), ("art", "album art"),
                             ("hb", "launcher"), ("net", "remote shell")) if sel[k]]
    print("  Patches   : " + ", ".join(picked) + (" (debug logs)" if sel["debug"] else ""))
    print("  AP version: %s%s" % (ap_ver, ", software number %s" % sw_ver if sw_ver else ""))
    out_dir = Path(args.out_dir).expanduser().resolve()
    print("  Output in : %s" % out_dir)
    if not yn("  Build the update file?", True):
        stop("Stopped. Nothing was written.")
    out_dir.mkdir(parents=True, exist_ok=True)
    before = {p.name for p in out_dir.glob("*.tar")}
    if run(cmd, out_dir) != 0:
        stop("The patcher stopped with an error (see above). No update file was made.")
    new = sorted(p for p in out_dir.glob("*.tar") if p.name not in before) or \
        sorted(out_dir.glob("*_%s.tar" % ap_ver), key=lambda p: p.stat().st_mtime)[-1:]
    if not new:
        stop("The patcher finished but the output file was not found in %s." % out_dir)
    out = new[-1]

    head("Done")
    print("  Update file: %s" % out)
    if len(out.name) > 100:
        note("the name is %d characters. The unit refuses names over 100, so shorten it"
             % len(out.name))
        print("       (keep the std_plus_pss-6.5inch start and the .tar end).")
    print("""
  Next:
   1. Copy that file, with its name unchanged, to a FAT32 USB stick.
   2. Install it on the unit with its normal software update.
   3. To go back, install your stock file the same way.

  If the unit says the package cannot be read, check the file name length. If it
  skips the package, the AP version is the one already installed: run this again
  with another number.""")


if __name__ == "__main__":
    main()

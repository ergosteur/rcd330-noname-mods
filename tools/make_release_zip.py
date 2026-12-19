#!/usr/bin/env python3
"""Make the end-user release zip: the patcher, the wizard, the sources and the
already-built add-ons, so a build needs only Python 3 and patchelf.

    python3 tools/make_release_zip.py v0.1.0 [out_dir]

Run it in a tree where the add-ons are fetched and built (the wizard does that, or
the fetch/build scripts in docs/reproducing.md). It refuses to run if one is
missing. The zip holds:

    README.md, LICENSE, QUICKSTART.txt
    tools/        everything except tools/emu (emulator test scripts) and
                  tools/homebrew/apps/ (optional drive-app build scripts)
    extracted/    the three Debian libraries and the four built files, plus
                  prebuilt.json (their hashes and the hashes of the sources they
                  were built from; tools/wizard.py uses it to see they are current)

No firmware and no vendor file is included. Entries are stored in sorted order with
one fixed date, so the same inputs give the same zip.
"""
import hashlib
import json
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
import wizard as W  # noqa: E402  (the list of built files and their sources)
import rcd330_patcher as P  # noqa: E402

DATE = (2026, 1, 1, 0, 0, 0)
SKIP_DIRS = {"emu", "__pycache__", "apps"}   # tools/homebrew/apps/ = optional drive-app build scripts (DOOM, emulators), not firmware-patcher inputs; built from the repo, not the zip
SKIP_FILES = {"stb_image.h", "stb_truetype.h"}      # fetched again only for a rebuild

QUICKSTART = """RCD330 Noname mods %(ver)s

This makes a patched copy of a stock RCD330 Noname firmware update file.
You bring the stock file. Nothing from VW is in this zip.

Flashing firmware can brick the head unit. Keep your stock file so you can
flash it back. You do this at your own risk.

What you need
  - Linux or macOS (WSL on Windows should work but is untested)
  - Python 3.8 or newer
  - patchelf      (Debian/Ubuntu: sudo apt install patchelf
                   Fedora: sudo dnf install patchelf, macOS: brew install patchelf)
  - your stock update file, named like std_plus_pss-6.5inch_5532_VW_PQ_ROW.tar

What to do
  1. Unzip this somewhere.
  2. Open a terminal in the unzipped folder.
  3. Run:   python3 tools/wizard.py /path/to/your/stock.tar
  4. Answer the questions. The update file is written to the folder you are in.
  5. Copy it to a FAT32 USB stick and install it with the unit's software update.

The add-ons in extracted/ are already built, so no compiler is needed. Their
sources are in tools/ and the wizard rebuilds them if you change one.

Docs, test results and the source history:
  https://github.com/ergosteur/rcd330-noname-mods

Third-party parts and their licences: tools/licenses/
Source for the three Debian libraries: the release "third-party-debian-1" at the
address above, or archive.debian.org.
"""


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    ver = sys.argv[1]
    out_dir = Path(sys.argv[2] if len(sys.argv) > 2 else ".").resolve()
    top = "rcd330-noname-mods-%s" % ver

    built = {
        "shim": ([HERE / "media_fixes_shim.c"], [P.MEDIA_FIXES_SHIM_SO]),
        "art": ([HERE / "albumart/albumart.c"], [P.ALBUMART_SO]),
        "hb": (sorted((HERE / "homebrew").glob("hb_*.[ch]")), [P.HB_TAP_SO, P.HB_LAUNCHER]),
        "debian": ([], [P.QTDEMUX_SO, P.OGGDEMUX_SO, P.LIBOGG_SO]),
        # prebuilt dropbear for --net-shell. hb_net.sh ships with the rest of tools/;
        # the launcher already links libjpeg, so no separate JPEG artifact is needed.
        "net": ([], [P.NET_DROPBEAR]),
    }
    record = {}
    files = {}
    for step, (srcs, outs) in built.items():
        for f in outs:
            if not Path(f).is_file():
                sys.exit("missing %s: fetch and build first (python3 tools/wizard.py, or "
                         "docs/reproducing.md)" % f)
        if step not in ("debian", "net") and W.STEPS[step][3]() and not W.prebuilt_ok(srcs, outs):
            sys.exit("%s is older than its source: rebuild first" % outs[0])
        for f in list(srcs) + list(outs):
            rel = Path(f).relative_to(ROOT).as_posix()
            record[rel] = hashlib.sha256(Path(f).read_bytes()).hexdigest()
        for f in outs:
            files[Path(f).relative_to(ROOT).as_posix()] = Path(f).read_bytes()

    for f in sorted(HERE.rglob("*")):
        rel = f.relative_to(ROOT)
        if not f.is_file() or SKIP_DIRS & set(rel.parts) or f.name in SKIP_FILES \
                or f.suffix == ".pyc":
            continue
        files[rel.as_posix()] = f.read_bytes()
    for name in ("README.md", "LICENSE"):
        files[name] = (ROOT / name).read_bytes()
    files["QUICKSTART.txt"] = (QUICKSTART % {"ver": ver}).encode()
    files["extracted/prebuilt.json"] = (json.dumps(
        {"version": ver, "files": dict(sorted(record.items()))}, indent=1) + "\n").encode()

    out_dir.mkdir(parents=True, exist_ok=True)
    out = out_dir / (top + ".zip")
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for rel in sorted(files):
            zi = zipfile.ZipInfo("%s/%s" % (top, rel), DATE)
            exe = rel.endswith((".sh", ".py")) or rel.endswith("hb_launcher")
            zi.external_attr = (0o100755 if exe else 0o100644) << 16
            zi.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(zi, files[rel])
    print("%s  %s  (%d files, %d bytes)" % (hashlib.sha256(out.read_bytes()).hexdigest(),
                                           out, len(files), out.stat().st_size))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Zip each fully open-source, ready-to-copy homebrew app directory for a GitHub
release, parallel to tools/make_release_zip.py but for drive apps instead of the
firmware patcher. One zip per app, deterministic (sorted entries, one fixed date):

    python3 tools/homebrew/make_apps_release.py [out_dir [app...]]

Each app must already be built and staged at extracted/homebrew-apps/<name>/ (see
each app's README under tools/homebrew/apps/ for its own build command). Only apps
with no licensing question are included: the project's own code (hb_inputtest, vmfspy, the
libretro host, doomgeneric's RCD330 port) plus bundled content whose own license
explicitly permits redistribution (the Doom shareware IWAD, and the four starter
ROMs with a stated open-source license). Drive apps with no stated license on their
bundled content (e.g. the itch.io-only starter ROMs some READMEs also link, fetched
by a separate script) are deliberately not included here; see each app's README.
"""
import hashlib
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
STAGE = ROOT / "extracted/homebrew-apps"
DATE = (2026, 1, 1, 0, 0, 0)

APPS = ["inputtest", "vmfspy", "doom", "thwaite", "nova", "gbatris", "noonlight_paradox"]


def zip_app(name: str, out_dir: Path) -> None:
    src = STAGE / name
    if not src.is_dir():
        sys.exit("missing %s: build and stage it first (see its README)" % src)
    out = out_dir / ("%s.zip" % name)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for f in sorted(src.rglob("*")):
            if not f.is_file():
                continue
            rel = f.relative_to(src).as_posix()
            zi = zipfile.ZipInfo("%s/%s" % (name, rel), DATE)
            zi.external_attr = (0o100755 if rel == "app" else 0o100644) << 16
            zi.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(zi, f.read_bytes())
    print("%s  %s" % (hashlib.sha256(out.read_bytes()).hexdigest(), out))


def main():
    out_dir = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    for name in sys.argv[2:] or APPS:
        zip_app(name, out_dir)


if __name__ == "__main__":
    main()

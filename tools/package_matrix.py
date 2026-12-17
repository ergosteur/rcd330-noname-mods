#!/usr/bin/env python3
"""Pairwise comparison of several RCD330 update packages (.tar).

    tools/package_matrix.py LABEL=FILE.tar [LABEL=FILE.tar ...] [--components]

Every member of every archive is read. For each pair of packages the table gives
    changed / only in the row package / only in the column package
where "changed" counts regular files whose SHA-256 differs and symbolic links whose
target differs. Directories and metadata are ignored. Small numbers mean close
relatives; the table is the starting point for working out which package derives from
which. tools/compare_packages.py then shows one pair in detail.

  --components   also print the SHA-256 prefix of the main components per package
"""
import hashlib
import sys
import tarfile

COMPONENTS = ["kernelImage", "u-boot.bin", "vipImage.bin", "opt/hmi", "opt/media", "opt/bt",
              "opt/audio_proc", "opt/pwr_agent", "opt/sysupdate", "opt/vgw", "opt/carplayd",
              "opt/carplay_App", "opt/iap2d", "opt/connect_mgr", "opt/diag", "opt/stdplus.ini"]


def index(path):
    out = {}
    with tarfile.open(path, "r:*") as t:
        for m in t:
            if m.isfile():
                h = hashlib.sha256()
                src = t.extractfile(m)
                for block in iter(lambda: src.read(1 << 20), b""):
                    h.update(block)
                out[m.name] = h.hexdigest()
            elif m.issym():
                out[m.name] = "-> " + m.linkname
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) < 2 or any("=" not in a for a in args):
        print(__doc__, file=sys.stderr)
        return 2
    labels, idx = [], {}
    for a in args:
        label, path = a.split("=", 1)
        labels.append(label)
        idx[label] = index(path)
        print("%-12s %5d files and links  %s" % (label, len(idx[label]), path))
    w = max(17, max(len(x) for x in labels) + 2)
    print("\nchanged / only in row / only in column\n")
    print(" " * w + "".join(x.ljust(w) for x in labels))
    for a in labels:
        row = a.ljust(w)
        for b in labels:
            if a == b:
                row += "-".ljust(w)
                continue
            A, B = idx[a], idx[b]
            common = set(A) & set(B)
            row += ("%d/%d/%d" % (sum(A[n] != B[n] for n in common), len(set(A) - set(B)),
                                  len(set(B) - set(A)))).ljust(w)
        print(row)
    if "--components" in sys.argv:
        print("\nSHA-256 prefix of the main components\n")
        cw = max(len(c) for c in COMPONENTS) + 2
        print(" " * cw + "".join(x.ljust(11) for x in labels))
        for c in COMPONENTS:
            print(c.ljust(cw) + "".join(idx[x].get(c, "absent")[:8].ljust(11) for x in labels))
    return 0


if __name__ == "__main__":
    sys.exit(main())

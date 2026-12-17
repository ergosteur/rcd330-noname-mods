#!/usr/bin/env python3
"""Compare two RCD330 update packages (.tar) member by member.

    tools/compare_packages.py A.tar B.tar [--diff NAME ...] [--list-meta]

Every member of both archives is read. Regular files are compared by the SHA-256 of
their contents, symbolic links by their target, everything else by its type. Member
metadata (mode, owner, modification time) is compared separately and never counts as
a content difference.

  --diff NAME   also print a line diff of this member (text files; CR removed)
  --list-meta   list every member whose metadata differs (default: counts only)

Exit status: 0 when the contents are identical, 1 when they differ.
"""
import argparse
import collections
import difflib
import hashlib
import sys
import tarfile
import time


def kind(m):
    if m.isfile():
        return "file"
    if m.issym():
        return "symlink"
    if m.isdir():
        return "dir"
    return "type-%s" % m.type.decode("latin-1")


def index(path):
    """name -> (kind, content key, size, mode, uid, gid, uname, gname, mtime)"""
    out = collections.OrderedDict()
    whole = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            whole.update(block)
    with tarfile.open(path, "r:*") as t:
        for m in t:
            k = kind(m)
            if k == "file":
                h = hashlib.sha256()
                src = t.extractfile(m)
                for block in iter(lambda: src.read(1 << 20), b""):
                    h.update(block)
                key = h.hexdigest()
            elif k == "symlink":
                key = "-> " + m.linkname
            else:
                key = k
            if m.name in out:
                print("warning: %s: member %s appears more than once; last one used" % (path, m.name),
                      file=sys.stderr)
            out[m.name] = (k, key, m.size, m.mode, m.uid, m.gid, m.uname, m.gname, m.mtime)
    return out, whole.hexdigest()


def text_of(path, name):
    with tarfile.open(path, "r:*") as t:
        return t.extractfile(t.getmember(name)).read().decode("latin-1").replace("\r", "").splitlines()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--diff", action="append", default=[], metavar="NAME")
    ap.add_argument("--list-meta", action="store_true")
    args = ap.parse_args()

    ia, ha = index(args.a)
    ib, hb = index(args.b)
    for label, path, idx, h in (("A", args.a, ia, ha), ("B", args.b, ib, hb)):
        c = collections.Counter(v[0] for v in idx.values())
        print("%s: %s" % (label, path))
        print("   sha256 %s" % h)
        print("   %d members: %s" % (len(idx), ", ".join("%d %s" % (n, k) for k, n in sorted(c.items()))))

    only_a = [n for n in ia if n not in ib]
    only_b = [n for n in ib if n not in ia]
    common = [n for n in ia if n in ib]
    changed = [n for n in common if ia[n][:2] != ib[n][:2]]

    print("\nContent")
    print("   only in A: %d" % len(only_a))
    for n in only_a:
        print("      %s (%s)" % (n, ia[n][0]))
    print("   only in B: %d" % len(only_b))
    for n in only_b:
        print("      %s (%s)" % (n, ib[n][0]))
    print("   in both, different content: %d" % len(changed))
    for n in changed:
        a, b = ia[n], ib[n]
        if a[0] == b[0] == "file":
            print("      %s  %d -> %d bytes  %s -> %s" % (n, a[2], b[2], a[1][:16], b[1][:16]))
        else:
            print("      %s  %s %s -> %s %s" % (n, a[0], a[1][:40], b[0], b[1][:40]))
    print("   in both, identical content: %d" % (len(common) - len(changed)))

    fields = (("mode", 3), ("uid/gid", (4, 5)), ("owner name", (6, 7)), ("mtime", 8))
    print("\nMetadata of members present in both (not a content difference)")
    meta = collections.OrderedDict()
    for fname, pos in fields:
        pick = (lambda v, p=pos: tuple(v[i] for i in p)) if isinstance(pos, tuple) else (lambda v, p=pos: v[p])
        diff = [n for n in common if pick(ia[n]) != pick(ib[n])]
        meta[fname] = diff
        print("   %-10s differs on %d" % (fname, len(diff)))
    order_same = [n for n in ia if n in ib] == [n for n in ib if n in ia]
    print("   member order: %s" % ("same" if order_same else "different"))
    for label, idx in (("A", ia), ("B", ib)):
        modes = collections.Counter(oct(v[3]) for v in idx.values())
        days = collections.Counter(time.strftime("%Y-%m-%d", time.gmtime(v[8])) for v in idx.values())
        print("   %s modes: %s" % (label, ", ".join("%s x%d" % kv for kv in modes.most_common(6))))
        print("   %s mtime days (UTC): %s" % (label, ", ".join("%s x%d" % kv for kv in days.most_common(6))))
    if args.list_meta:
        names = sorted(set(n for d in meta.values() for n in d))
        for n in names:
            a, b = ia[n], ib[n]
            print("      %s  %s %d:%d '%s' %s -> %s %d:%d '%s' %s" % (
                n, oct(a[3]), a[4], a[5], a[6], time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(a[8])),
                oct(b[3]), b[4], b[5], b[6], time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(b[8]))))

    for n in args.diff:
        if n not in ia or n not in ib:
            print("\n--diff %s: not present in both" % n)
            continue
        print("\nDiff of %s" % n)
        for line in difflib.unified_diff(text_of(args.a, n), text_of(args.b, n), "A/" + n, "B/" + n, lineterm=""):
            print("   " + line)

    same = not (only_a or only_b or changed)
    print("\nResult: contents %s" % ("identical" if same else "differ"))
    return 0 if same else 1


if __name__ == "__main__":
    sys.exit(main())

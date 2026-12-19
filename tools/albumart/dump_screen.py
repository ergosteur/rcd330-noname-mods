"""Dump one screen's scene tree from the stock opt/hmi (5532 / 5624), with texture files.

    dump_screen.py <stock opt/hmi> <screen id, e.g. 0x52>

Uses rcd330-fw's table loader (RCD330_FW, default ~/github/rcd330-fw). This is how the
media page's cover tile was located (re-notes/album-art.md).
"""
import os, sys, struct
sys.path.insert(0, os.path.join(os.environ.get('RCD330_FW', os.path.expanduser('~/github/rcd330-fw')), 'src/hmi/tools'))
import hmi_elf, gen_igdt_tables as g
elf = hmi_elf.Elf(sys.argv[1])
SID = int(sys.argv[2], 0)
def tex(i):
    fmt, flags, a0, a1, a2, bsz, w, h, tint, pva = elf.unpack("<BBHhhIHHII", g.TEX_TABLE + i*24)
    path = elf.cstr(pva) if hasattr(elf,'cstr') else '?'
    return fmt, flags, a0, a1, a2, bsz, w, h, tint, path
def rec_img(tag):
    idx = tag & 0xfffff
    base = g.DYN_IMG if tag & 0x40000000 else g.STATIC_IMG
    a, = elf.unpack("<B", base + idx*g.IMG_STRIDE)
    x, y = elf.unpack("<hh", base + idx*g.IMG_STRIDE + 4)
    return a, x, y
def rec_grp(tag):
    idx = tag & 0xfffff
    base = g.DYN_GRP if tag & 0x40000000 else g.STATIC_GRP
    x, y = elf.unpack("<hh", base + idx*g.GRP_STRIDE + 4)
    return x, y
def walk(va, cnt, depth, show):
    for i in range(cnt):
        eidx, ccnt, tag, cptr = elf.unpack("<HHII", va + i*12)
        kind = (tag >> 24) & 0xf
        s = "  "*depth + "[%d] tag %08x kind %d eidx %d children %d" % (i, tag, kind, eidx, ccnt)
        if kind == 2:
            s += " img rec(alpha,x,y)=%s tex=%s" % (rec_img(tag), tex(eidx))
        if kind == 0:
            s += " grp xy=%s" % (rec_grp(tag),)
        if kind == 3:
            s += " STATE slot %d init %d" % (eidx, elf.unpack("<H", g.STATE_INIT + eidx*2)[0])
        if kind == 1:
            s += " BRANCH slot %d init %d" % (eidx, elf.unpack("<H", g.BRANCH_INIT + eidx*2)[0])
        if show: print(s)
        if cptr and ccnt: walk(cptr, ccnt, depth+1, show)
lg, _, rc, _, _, bg, root = elf.unpack("<BBBBIII", g.SCR_TABLE + SID*16)
print("screen %#x layer_group %d roots %d root %#x" % (SID, lg, rc, root))
walk(root, rc, 0, True)

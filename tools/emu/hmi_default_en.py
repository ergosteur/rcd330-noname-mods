#!/usr/bin/env python3
"""Emulator-only: make opt/hmi's built-in default language en_US instead of zh_CN.

    hmi_default_en.py <stock opt/hmi> <patched out>

Never applied to firmware builds. Under the emulator the HMI's one read of the saved
language (PSS block 0x4b) often gets no reply, and the UI then stays on the built-in
default, index 1 = zh_CN (re-notes/emulator-harness.md, "Language race"). Three instructions set
that default (addresses for the unshifted hmi, vaddr = file offset + 0x8000):

  0x53208  VDisplayProxy::Init   str r4,[sl,#0x48] -> str r5,[sl,#0x48]   language = 0
  0x5320c  VDisplayProxy::Init   str r4,[sl,#0x44] -> str r5,[sl,#0x44]   region   = 0
  0x60ef4  hmi_wrapper_igdt_init mov r0,#1         -> mov r0,#0           IGDT language 0
(r4 is 1 and r5 is 0 at that point in Init.)
"""
import sys

# (unique byte pattern, replacement). Patterns, not offsets: debug builds carry an hmi
# that patchelf has shifted by 0x2000, so the addresses above only hold for the plain one.
# The bl displacements inside the second pattern are relative and survive the shift.
PATCHES = [
    ("4040cae5 4140cae5 48408ae5 44408ae5 4c40cae5",
     "4040cae5 4140cae5 48508ae5 44508ae5 4c40cae5"),
    ("0100a0e3 51eb0aeb 50409fe5 0100a0e3 c4f00aeb",
     "0100a0e3 51eb0aeb 50409fe5 0000a0e3 c4f00aeb"),
]

def main():
    src, dst = sys.argv[1], sys.argv[2]
    data = bytearray(open(src, "rb").read())
    for old, new in PATCHES:
        old, new = bytes.fromhex(old), bytes.fromhex(new)
        n = data.count(old)
        if n != 1:
            sys.exit("hmi_default_en: pattern %s found %d times, expected 1 (different hmi build?)" % (old.hex(), n))
        off = data.find(old)
        data[off:off + len(old)] = new
    open(dst, "wb").write(data)

if __name__ == "__main__":
    main()

# The HMI "Copyright information" screen, and notices for added components

**Status (2026-12-08): mechanism identified; option 1 below is implemented**
(notice files shipped in the firmware from AP_VER 5.9.9.17 on). **The on-screen page is
unchanged.** Offsets are for the `opt/hmi` inside the AP_VER 5.9.9.16 build (i.e.
after the patcher's `patchelf --add-needed`; stock offsets differ by the
patchelf shift).

## How the screen works (confirmed by RE)

- Page class `VSystemCopyrightsPage`
  (`display/page/system_setup/vsystemsetup_copyrightspage.cpp`), opened by
  `OnBtnCopyrightsClicked()`. It shows licence *texts* only — there is no
  per-component credits list.
- The text is not a file. Every display line is a separate C string in
  `.rodata` (first one `"Apache License 2.0"` at vaddr `0x42fda4`, file
  `0x429da4`). A static initializer fills a fixed global `QString` array one
  slot per line:

  ```
  mvn r1, #0
  ldr r0, =<line string>               ; literal pool
  bl  QString::fromAscii_helper(const char*, int)
  str r0, [r4, #slot*4]
  ```

  The literal pools holding the line pointers start at file `0xc658`; **2017
  lines** in total, longest 49 characters (pre-wrapped for the widget), none
  blank.
- Sections, by line index: Apache 2.0 (0), Curl (231), Expat (256), GNU Library
  GPL v2 (≈290), GNU Lesser GPL v2.1 (≈740), libpng (1387), MIT (1434), MPL 2.0
  (1463), OpenSSL + SSLeay (1855), zlib (1993).
- Consequence: **there are no spare lines.** The slot count is fixed in code and
  in the array's size. New text can only (a) replace existing lines — by
  editing strings in place within their allocated bytes, or by repointing
  literal-pool entries to other strings — or (b) come with new code that grows
  the list. The third-party "rcd330plus" build of 5624 did (a): it overwrote
  the Apache preamble with its own watermark (see the `rcd330-fw` repo,
  `docs/diff-5624-vs-5532.md`).

## Components added to the firmware, and their licences

| Component | Origin | Licence | Already on the screen? |
|---|---|---|---|
| `libgstisomp4.so` (`qtdemux`) | GStreamer gst-plugins-good 0.10.31, Debian wheezy armel build | LGPL v2 or later | yes — Library GPL v2 and Lesser GPL v2.1 texts are both present |
| `libgstogg.so` (`oggdemux`) | GStreamer gst-plugins-base 0.10.30, Debian wheezy armel build | LGPL v2 or later | yes, same |
| `libogg.so.0` | Xiph.Org libogg 1.3.0, Debian wheezy armel build | BSD 3-clause (Xiph.Org Foundation) | **no** — the only BSD-style text shown is OpenSSL/SSLeay's, which names different copyright holders |
| `libmedia_fixes.so` | this repo, `tools/media_fixes_shim.c` | this repo's own code | n/a |

Stock firmware components that are merely *put to use* (`asfdemux` from
gst-plugins-ugly, `ffdec_*` from gst-ffmpeg) were already shipped by the vendor.

Debian is the builder/packager of the three binaries, not a licensor; naming it
is a courtesy and provenance note, not a licence requirement. The unmodified
binaries and their exact source packages are identified in
`docs/reproducing.md` / `tools/fetch_gst_dropins.sh` (which is also how the
LGPL "where is the source" question is answered: Debian's archive carries the
matching source packages).

## Shipped state (option 1, chosen 2026-12-08)

`--ffmpeg-media` adds `/opt/licenses/` to the firmware, copied from
`tools/licenses/` in this repo: `NOTICE.txt` (what was added, exact Debian
package of each binary, where the source is), `LGPL-2.0-or-later.txt`, and
`libogg-BSD-3-Clause.txt`. To credit another component, add or edit a `.txt`
there; every `*.txt` in that directory is packaged.

## Options for showing it on the unit

1. **Ship notice files in the firmware** (`/opt/licenses/…`) and keep this
   table in the repo. No HMI change, no risk; not visible on screen. **Done.**
2. **Replace a few existing lines on the screen** with a short credits block
   (e.g. "Additional components: GStreamer qtdemux/oggdemux (LGPL), Xiph.Org
   libogg (BSD) — Debian wheezy armel builds"). Static patch of `opt/hmi`
   strings/pool pointers; verifiable in the emulator. Cost: some existing
   licence wording has to give way, since there are no free lines.
3. **Grow the list** with new code (or a runtime patch from the shim, which is
   already loaded into `opt/hmi`). Keeps every existing line, but it is a code
   change in the process that draws the whole UI — the highest-risk option.

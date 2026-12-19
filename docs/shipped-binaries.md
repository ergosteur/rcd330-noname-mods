# Shipped binaries

The end-user release zip ships a small set of **prebuilt ARM binaries** so that building a
patched firmware needs only Python 3 and `patchelf` — no compiler. This page lists exactly
what those binaries are, how they were built, and where the third-party ones come from. No
firmware image and no vendor (VW/Visteon) file is ever shipped; the user supplies their own
stock update file.

Every shipped binary and its SHA-256 (and the hashes of the sources it was built from) is
also recorded in `extracted/prebuilt.json` inside the zip, which the wizard checks to confirm
the prebuilt files are current.

## Built from source in this repository

| Binary (in the zip) | Target ABI | Built from | Role |
|---|---|---|---|
| `libmedia_fixes.so` | glibc 2.13 (armv7, soft-float) | `tools/media_fixes_shim.c` | media-decode fix, injected alongside the stock media player |
| `libalbumart.so` | glibc 2.13 (armv7, soft-float) | `tools/albumart/albumart.c` | album-art rendering |
| `libhb_tap.so` | glibc 2.13 (armv7, soft-float) | `tools/homebrew/hb_tap.c` | key-tap in `opt/hmi` that opens the launcher chord |
| `hb_launcher` | static musl (armv7, soft-float) | `tools/homebrew/*.c/.h` | the homebrew launcher; **libjpeg-turbo is statically linked in** (the fast JPEG image viewer) |
| `dropbearmulti` | static musl (armv7, soft-float) | dropbear source (`tools/net/fetch_dropbear.sh`) | SSH server for the optional net-shell |

All are built with zig (`extracted/zig/zig`); `docs/reproducing.md` has the exact commands.

**Why two ABIs.** The three libraries that run inside the unit's own glibc processes
(`media_fixes`/`albumart` alongside the media player, `hb_tap` inside `opt/hmi`) are built for
the unit's glibc 2.13 so they are ABI-compatible with what they hook. The two standalone
programs (`hb_launcher`, `dropbearmulti`) are static musl so they carry no libc dependency.

## Third-party, redistributed prebuilt

Fetched as prebuilt Debian wheezy `armel` packages (not built here), used as gstreamer
drop-ins for the media patch:

| Binary | What it is |
|---|---|
| `libgstisomp4.so` | gstreamer `qtdemux` (MP4/MOV demux) |
| `libgstogg.so` | gstreamer ogg demux |
| `libogg.so.0` | libogg |

`tools/fetch_gst_dropins.sh` fetches them (pinned, checksummed) from archive.debian.org, with
the project's own `third-party-debian-1` pre-release as a fallback mirror. Their **source
packages** are published in that same `third-party-debian-1` release for licence compliance;
third-party licences are in `tools/licenses/`.

## Not shipped

- **No firmware, no VW/Visteon files** — the user brings their own stock update file.
- **No DOOM or emulator binaries.** DOOM and the libretro emulator apps are drive apps built
  separately from the `tools/homebrew/apps/doom/` and `tools/homebrew/apps/libretro/` scripts (which ship as source);
  game ROMs and WADs are always user-supplied and never in the repo or the zip.
- **libjpeg-turbo is not shipped as a file** — it is statically linked into `hb_launcher`, so
  the fast viewer has no extra runtime dependency. Its source (and the stb headers) are
  fetched on demand only when a user rebuilds the launcher.

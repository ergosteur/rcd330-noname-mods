# Image viewer: JPEG decode path

The homebrew launcher's image viewer (Files -> open a picture) decodes JPEG with
libjpeg-turbo using scale-on-decode, so a large camera photo is never decoded at full
resolution. BMP is decoded by a built-in reader; PNG, and JPEG as a fallback, go through
`stb_image`. The i.MX6 hardware JPEG decoder (the VPU) was evaluated for still images and
rejected (see "Why not the hardware VPU"). The viewer, its controls, rotation, zoom/pan,
the kept-copy cache and the forked decoder child are described in
`../docs/homebrew-launcher.md` ("Menu" -> "Files and the image viewer"); this doc covers only the JPEG
decode path and the reverse-engineering behind it.

Status: findings are from the committed source (`tools/homebrew/hb_launcher.c`, the two
libjpeg-turbo build scripts) and measurements on the unit, 2026-12-19, commit 35f789f.
Items marked CONFIRMED were observed; items marked hypothesis or option were not.

## The slow path it replaces

Previously JPEG and PNG both went through `stb_image` in `load_image()`: `stbi_load`
decoded the picture at **full resolution**, then `scale_image` block-averaged the whole
full-resolution buffer down to the roughly 800x480 display. For a 12-32 MP phone photo
both steps scale with the full pixel count, and `stb_image` has no SIMD, so the decode
took many seconds on the i.MX6 (792 MHz single-core Cortex-A9).

## libjpeg-turbo scale-on-decode

The JPEG path is `load_jpeg_turbo()` in `tools/homebrew/hb_launcher.c`, guarded by
`-DHB_HAVE_JPEGTURBO`. `load_image()` routes `.jpg` / `.jpeg` to it when the library was
built in, and falls back to `stb_image` otherwise.

- **Classic libjpeg API with the reduced IDCT.** It calls `jpeg_read_header`, then sets
  `cinfo.scale_num` / `cinfo.scale_denom` so libjpeg decodes directly at a reduced scale
  through its reduced inverse-DCT. This is far less work than a full decode followed by a
  separate downscale. Output is `JCS_RGB` (3 bytes per pixel, matching the viewer's
  `struct image`), `dct_method = JDCT_ISLOW` (its scaled IDCTs cover every `M/8` ratio;
  `JDCT_IFAST` only implements 1/2, 1/4, 1/8), with a `setjmp`-based error handler so a
  libjpeg fatal error produces an error page rather than aborting. Baseline and progressive
  JPEG and any chroma subsampling are all handled. The decode runs in the viewer's existing
  forked child process, so a crash or OOM is isolated from the launcher.

- **Long-edge target (CONFIRMED important).** libjpeg-turbo scales by any `M/8` (not only
  powers of two), so the decoder aims for about 1024 px on the long edge when downscaling:
  enough for the 800x480 screen and for the viewer's zoom/pan, without decoding full
  resolution. A picture whose long edge is already 1024 px or less is decoded 1:1.

  ```c
  unsigned long md = image_width > image_height ? image_width : image_height;
  if (md > 1024) { num = (1024*8 + md/2) / md; clamp num to 1..8; }
  cinfo.scale_num = num; cinfo.scale_denom = 8;
  ```

  An earlier screen-fit rule used only powers of two and so overshot: a 3072x4096 portrait
  kept 1536x2048 (at an even earlier AND-form stage the narrow dimension hit the screen
  bound first and stopped halving). The `M/8` long-edge target lands close to 1024 instead
  (for example 4000x3000 -> 1/4 -> 1000x750; 3072x4096 -> 1/4 -> 768x1024), giving a sharper
  kept copy for zooming while still avoiding a full-resolution decode.

- **Fallback.** PNG and BMP are unchanged: PNG via `stb_image`, BMP via the built-in
  reader. JPEG falls back to `stb_image` only if libjpeg-turbo was not built in.

## Measured decode times (unit, dev launcher via `--app`, 2026-12-19)

All decoded with the long-edge target above (output long edge near 1024 px):

| Picture | Decode time | Output size |
|---|---|---|
| 12 MP smooth test pattern | ~390 ms | 1000x750 |
| 12 MP progressive / non-4:2:0 test | ~1.1-1.3 s | 1000x750 |
| Real phone photos (~8-32 MP originals), baseline | ~0.3-0.8 s | ~720x960 to ~917x1223 |
| Real phone photos, progressive | ~1.2-1.8 s | ~720x960 to ~917x1223 |

(An earlier screen-fit heuristic decoded to only ~384-612 px long edge, ~0.2-1.6 s; the
1024-px target trades a little more time for a sharper kept copy for zoom.)

**The residual ~1 s on large photos is the Huffman entropy decode (CONFIRMED).**
Scale-on-decode cheapens only the IDCT and the colour conversion; the entropy pass must
still read the entire full-resolution coefficient stream regardless of the output scale,
so it does not shrink with `scale_denom`. Progressive JPEGs are slower because they carry
multiple Huffman passes.

Option (not done): NEON SIMD would speed the IDCT and colour conversion roughly 2x but
would not move the Huffman floor, and would require switching the launcher build to a
softfp/NEON ABI (it is currently `-mfloat-abi=soft`), so it was not pursued.

## Why not the hardware VPU (RE finding, CONFIRMED on the unit)

The i.MX6 has a hardware JPEG decoder (the `vpudec` GStreamer element; `VPU_JPG_IRQ` in
`/proc/interrupts`), already proven for MJPEG video in the launcher's media test
(`../docs/homebrew-launcher.md`, "Media test"). It was tested for a still JPEG by wrapping a
single JPEG as a one-frame MJPEG AVI and feeding
`filesrc ! avidemux ! vpudec ! mfw_v4lsink device=/dev/video17`:

- `avidemux` emits `image/jpeg` caps from the MJPG AVI and `vpudec` decodes it: CONFIRMED
  for a 1600x1200 4:2:0 baseline image (`VPU_JPG_IRQ` incremented, image shown on the
  foreground overlay plane).
- It FAILS for a 4000x3000 (12 MP) image: `VPU_DecGetMem failed` /
  `Can not allocate enough framebuffers for output` plus a v4l2 mmap failure. The VPU
  allocates about seven framebuffers sized to the full image, which exceeds its reserved
  DMA carveout.
- It rejects non-4:2:0 sampling: a 4:4:4 image gives `Not Supported Sampling Factor` (the
  JPU handles 4:2:0 / 4:2:2 only).

So the VPU works only for moderate-size 4:2:0 / 4:2:2 baseline images, which are exactly
the cases that were already fast, and it cannot handle the large, progressive or 4:4:4
photos that are the slow case. It also decodes to the video overlay plane, not an RGB
buffer the framebuffer viewer can use. Software libjpeg-turbo with scale-on-decode is
therefore the right path. The overlay plane and the `vpudec` / MJPEG path are covered in
`homebrew-launcher.md` ("Overlay plane") and `../docs/homebrew-launcher.md` ("Media test").

## Building the library

libjpeg-turbo is not in git (BSD-licensed; the built artifacts under `extracted/image/`
are gitignored). Reproduce with:

```sh
tools/homebrew/fetch_libjpegturbo.sh    # pinned 3.0.4,
                                        # sha256 99130559e7d62e8d695f2c0eaeef912c5828d5b84a0537dcb24c9678c9d5b76b
tools/homebrew/build_libjpegturbo.sh    # cmake + zig cc
```

`build_libjpegturbo.sh` cross-compiles with `zig cc -target arm-linux-musleabi
-mcpu=cortex_a9 -mfloat-abi=soft` and `ENABLE_SHARED=OFF WITH_SIMD=OFF
WITH_TURBOJPEG=OFF`, producing `extracted/image/install/{lib/libjpeg.a,include}`.
`tools/homebrew/build.sh` links the static library and defines `HB_HAVE_JPEGTURBO`
automatically when it is present; without it the launcher builds with the `stb_image`
JPEG fallback.

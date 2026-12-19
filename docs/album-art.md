# Album art on the media page

Shows a cover picture on the media page's music-note tile, for a track played from SD
or USB. Added by the patcher option `--album-art` (needs `--full`), independent of
`--homebrew` — either can be given alone or together. Build instructions are in
[`reproducing.md`](reproducing.md) ("Album art"). Implementation and reverse-engineering
notes are in [`../re-notes/album-art.md`](../re-notes/album-art.md).

![media page with covers](img/album-art.jpg)

## What is shown

For each track, the tile shows, in order:

1. the picture embedded in the file — ID3v2.2/2.3/2.4 (`PIC`/`APIC`), FLAC `PICTURE`
   block (also behind an ID3 tag), or MP4/M4A `covr`;
2. else a file next to the track named `folder`, `cover`, `album` or `front` with
   extension `.jpg`, `.jpeg` or `.png` (any case);
3. else the stock music-note picture.

The picture is centre-cropped to the tile's square face and fills it edge to edge; the
reflection strip under the tile is redrawn to match.

## Limits

| Limit | Value |
|---|---|
| Format | JPEG and PNG only |
| Encoded size | 8 MB |
| Decoded size | 8 megapixels |

A picture over either limit is treated as "no picture" (falls through to the next
source, or the stock picture).

## Not handled

Ogg/Opus embedded pictures (`METADATA_BLOCK_PICTURE`), ASF/WMA embedded pictures
(`WM/Picture`), Bluetooth audio, iPod, and CarPlay/Android Auto sources.

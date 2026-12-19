# Homebrew launcher

A menu, opened by a key chord on the faceplate, that runs this project's own tools —
and, through the app loader, drive-resident programs — without touching CarPlay,
Android Auto, or any health-monitored process. Added by the patcher option `--homebrew`
(needs `--full`; build instructions in
[`reproducing.md`](reproducing.md)). Design rationale, the key-code and display-plane
reverse engineering, and the full unit-test record are in
[`../re-notes/homebrew-launcher.md`](../re-notes/homebrew-launcher.md).

## Opening it

Hold **PHONE + SETUP** together for about 2 seconds. The chord, hold time, and the set
of keys that close a session can be changed with launcher flags (`--keys`, `--hold`,
`--close-keys`); see `tools/README.md`.

A session ends on the menu's back button, on the chord again, on a function key
(RADIO, MEDIA, PHONE, APP, SETUP), or after an idle timeout — which defaults to **never**
(stays open until Back or a close key); a positive `--idle S` still times out, and never
while a picture is being viewed. The tuning dial and volume knob never close a session
and are not taken from the stock software: it keeps reacting to them underneath.

## Menu

Seven entries, two pages (six rows per page):

| Entry | Does |
|---|---|
| Files | Browse the drives and the system; opens pictures in the image viewer, other files as text |
| Apps | Run a program from a drive with no reflash (the app loader); see [`running-homebrew-apps.md`](running-homebrew-apps.md) |
| Network (USB Ethernet, SSH) | Start the USB-Ethernet driver and SSH server from a drive's key file; see [`usb-ethernet-remote-shell.md`](usb-ethernet-remote-shell.md) |
| Media test | Diagnostic for video playback and sound output; see "Media test" below |
| System info | Nine diagnostic reports (hardware, memory, processes, storage, devices, network, kernel log, interrupts, I/O), saved to the drive |
| Environment dump to USB | Writes one combined hardware/software report file; see below |
| Display test card | Colour bars, border and corner marks, gradients, and the framebuffer geometry |

The `homebrew/` folder that apps, images, and reports live under can be on a USB drive,
the SD card, or both; USB is listed first when both are present.

### Files and the image viewer

The file browser lists drives (USB first, then SD) and the system root; folders first,
then files with their size. A picture opens in the image viewer over that folder's
pictures; any other regular file opens as text (first 256 KB). Nothing is written by
browsing.

The image viewer shows BMP, JPEG, and PNG, scaled to fit with aspect kept. Controls are
stock-style boxes drawn over the picture — back, previous/next, rotate, zoom out, zoom
in, and a label with position, file name and zoom — which show on a new picture or a tap
and hide after 3 seconds without a touch.

| Control | Effect |
|---|---|
| Previous / next | step through the folder's pictures |
| Rotate | turn 90° clockwise per tap, overriding a JPEG's Exif orientation tag (remembered per picture until the folder reloads; not written to the file) |
| Zoom | levels 1 (fit), 1.5, 2, 3, 4, 6 |
| Drag, zoomed in | pan |
| Sideways drag, at fit size | previous/next picture (more than 80 px) |

A very large picture (above roughly half of free memory, or 40 megapixels) is refused up
front rather than risking the process being killed for memory; `--no-memcheck` skips
that check. Each picture is decoded in a separate child process, so a decode failure or
an out-of-memory kill shows an error page rather than taking down the launcher.

### Environment dump

Writes one combined report of the unit's hardware and software state (kernel, CPU,
memory, mounts, disk usage, modules, interrupts, sound and network devices, process
list, calibration files, and the launcher's own log) to `<drive>/rcd330_env/env_NNN.txt`
on a **USB drive only** — never the SD card, which earlier debug builds filled with log
files to the point of making the unit's own software unable to read it. At most 30 dump
files are kept; delete some to get more. It also runs once, automatically, about 45
seconds after boot, if a USB drive is present. Everything it collects is read-only;
nothing personal (phone book, paired-device list) is gathered on purpose.

### Media test

A diagnostic for video playback and sound output — not a player with transport
controls. Opening a video file (`.mp4`, `.m4v`, `.mov`, `.avi`, `.h264`, `.264`) in the
file browser plays it at once; a touch, a key, or the 20-minute per-file limit stops it.

| Row | Does |
|---|---|
| Audio and video info | Report on sound cards, video devices, and available decode elements |
| Tone, media output, GStreamer | Plays a generated tone through a GStreamer pipeline |
| Play mode | Cycles the play mode used for files opened from Files (below) |
| Sound output | Cycles the output device used by the tone rows and video playback |
| Tone on each output in turn | Plays the tone on every sound output, 3 seconds each |

**Play modes:**

| Mode | After a file ends |
|---|---|
| one file | back to the file list |
| repeat one file | the same file again |
| folder | the next video file of the folder, in list order |
| repeat folder | as folder, looping back to the first after the last |
| shuffle folder | a random order each round, never the same file twice in a row |

A file with a playback error is skipped in a sequence; the sequence ends after three
such files in a row, or after a round with no file that played. A report is saved per
file, for the first 40 files of a sequence.

## Audio outputs

| Sink | Role |
|---|---|
| `plughw:0,0`, `plughw:0,2` | Main music output (the same physical ESAI output; `0,2` adds hardware sample-rate conversion). Homebrew default: `plughw:0,2` |
| `plughw:0,1`, `plughw:1,1`, `plughw:1,2` | Fixed-rate 48 kHz aux inputs (phone ring/call, navigation); volume knob has no effect on these, and audio not already at 48 kHz plays audibly fast |
| `plughw:0,3`, `plughw:0,4` | Dead — no audible output |

There are no ALSA mixer controls on either sound card (volume and routing are handled
by the VIP/DSP, not ALSA), so no mixer app is included.

## Known limitations

- Video: confirmed working at full frame rate for H.264, MPEG-4, and MJPEG from MP4/MOV
  and AVI, 360p through 1080p/12 Mbit/s. MP4 files with an H.264 track are converted
  on the fly to an AVI byte stream before decoding; this is the only well-tested route.
- The tuning-knob *rotation* and the volume knob are not available to homebrew apps:
  the stock software (`hmi`) holds the tuning-dial device open exclusively for as long as
  it runs, which is always. Only the tune-knob *press* (a keypad code) is available.
  Where the volume knob's rotation is read is not established.
- Touch is single-finger; there is no pinch-to-zoom in the image viewer.
- USB-drive testing (file browser, environment dump, apps) is confirmed on the unit;
  the development emulator has no USB drive, so that path is unit-only.

# capture.sh --ui scenario: H.264 from MP4 through the launcher's own converter
# (tools/homebrew/hb_mp4.h, `hb_launcher --annexb` and `--avi`; docs/homebrew-launcher.md).
# SD image as for ui_media.sh (video/short.mp4 = an H.264 + AAC MP4), on a --homebrew
# build; add --add extracted/homebrew/hb_launcher:opt/hb_launcher for a newer launcher.
#
# The emulator has no hardware decoder, so the converted stream goes into the software
# decoder here. Checked: the stream decodes to the track's frame count (f1), the same
# with qtdemux supplying the sound in a second branch of one pipeline (f2), and the
# launcher's own route for a tapped file (p1: fails at the decoder as every hardware
# route does here, but the report shows the conversion and the pipe ends cleanly).
viphold() { ( for st in "$@"; do printf '%s\n' "${st%%|*}"; sleep "${st##*|}"; done ) | timeout 30 nc 127.0.0.1 4444 >/dev/null 2>&1 & }
chord() { viphold "BTN SETUP 1|0.2" "BTN PHONE 1|$1" "BTN PHONE 0|0.1" "BTN SETUP 0|0.5"; }
BACK="749 31"; ROW1="300 99"; ROW2="300 167"
F=/tmp/race/mount/base/0_0/video/short.mp4
E='export GST_REGISTRY=/dev/shm/hb_gst_registry.bin GST_PLUGIN_PATH=/opt/gstplugins GST_REGISTRY_FORK=no; G="/lib/ld-linux.so.3 /usr/bin/gst-launch-0.10"; C="video/x-h264,width=854,height=480,framerate=(fraction)30/1"'
gx "$E; /opt/hb_launcher --annexb $F 2>/dev/shm/f1.err | \$G -v fdsrc ! \"\$C\" ! ffdec_h264 ! fakesink sync=false > /dev/shm/f1.log 2>&1; echo \"exit \$?\"; cat /dev/shm/f1.err; grep -c 'last-message.*chain' /dev/shm/f1.log; grep -i 'error\|EOS' /dev/shm/f1.log | head -5" 300 > $OUT/f1.txt
gx "$E; /opt/hb_launcher --annexb $F 2>/dev/shm/f2.err | \$G -v fdsrc ! \"\$C\" ! ffdec_h264 ! fakesink name=v sync=false filesrc location=$F ! qtdemux name=d d.audio_00 ! queue ! ffdec_aac ! audioconvert ! fakesink name=a sync=false > /dev/shm/f2.log 2>&1; echo \"exit \$?\"; cat /dev/shm/f2.err; grep -c 'FakeSink:v: last-message.*chain' /dev/shm/f2.log; grep -c 'FakeSink:a: last-message.*chain' /dev/shm/f2.log; grep -i 'error\|EOS' /dev/shm/f2.log | head -5" 300 > $OUT/f2.txt
# the same track as a video-only AVI stream (`--avi`, the route of 5.9.9.46): what the stock
# avidemux makes of it from a pipe (f3: buffers, their sizes and time stamps, the caps),
# and decoded with the sound branch beside it (f4)
gx "$E; /opt/hb_launcher --avi $F 2>/dev/shm/f3.err | \$G -v fdsrc ! avidemux name=v v.video_00 ! fakesink sync=false > /dev/shm/f3.log 2>&1; echo \"exit \$?\"; cat /dev/shm/f3.err; grep -c 'last-message.*chain' /dev/shm/f3.log; grep 'last-message.*chain' /dev/shm/f3.log | head -4; grep 'last-message.*chain' /dev/shm/f3.log | tail -1; grep -m1 'sink: caps' /dev/shm/f3.log; grep -i 'error\|EOS\|warn' /dev/shm/f3.log | head -8" 300 > $OUT/f3.txt
gx "$E; /opt/hb_launcher --avi $F 2>/dev/shm/f4.err | \$G -v fdsrc ! avidemux name=v v.video_00 ! queue ! ffdec_h264 ! fakesink name=v2 sync=false filesrc location=$F ! qtdemux name=d d.audio_00 ! queue ! ffdec_aac ! audioconvert ! fakesink name=a sync=false > /dev/shm/f4.log 2>&1; echo \"exit \$?\"; cat /dev/shm/f4.err; grep -c 'FakeSink:v2: last-message.*chain' /dev/shm/f4.log; grep -c 'FakeSink:a: last-message.*chain' /dev/shm/f4.log; grep 'FakeSink:v2: last-message.*chain' /dev/shm/f4.log | sed -n '1p;2p;\$p'; grep -i 'error\|EOS' /dev/shm/f4.log | head -5" 300 > $OUT/f4.txt
shot d0_before
chord 3; sleep 5
tap $ROW2; sleep 2; tap $ROW1; sleep 2; shot p0_sd
# an image that already holds homebrew/ (reports of an earlier run) lists it first
tap $ROW2; sleep 2; shot p0b_video; tap $ROW1; sleep 25; shot p1_played
tap $BACK; sleep 2; shot p2_variants
tap $BACK; sleep 1; tap $BACK; sleep 1; tap $BACK; sleep 1; tap $BACK; sleep 1; tap $BACK; sleep 3; shot x1_restored
gx 'for f in /tmp/race/mount/base/0_0/homebrew/reports/media_*; do echo "##### $f"; head -c 2500 $f; echo; done; echo ---; ps | grep -i "gst\|annexb\|--avi" | grep -v grep; echo "--- log"; tail -n 15 /dev/shm/hb.log' 60 > $OUT/media_reports.txt

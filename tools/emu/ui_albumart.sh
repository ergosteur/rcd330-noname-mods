# capture.sh --ui scenario for album art (re-notes/album-art.md), with the SD image from
# tools/albumart/make_test_sd.sh and a firmware built with the patcher's --album-art:
#   tools/emu/capture.sh --fw builds/<...+Art_...>.tar --ui tools/emu/ui_albumart.sh \
#       test-media/sd/sd_albumart.img <tag>
#   a0  media page before a source is chosen (stock tile)
#   a1  SD chosen, first track playing        a2..a6  "next" five times
#   a7  "previous"
#   b1  RADIO key (other page), b2 MEDIA key (back on the media page: cover still there)
#   b3  playback paused (Play button)         b4  resumed
# art.txt: the library's log, the files in /tmp/albumart, the process list, and the first
# lines of the homebrew launcher's log if the build has it. ART_DEBUG=1 switches the
# library's extra logging on.
NEXT="554 440"; PREV="312 440"; PLAY="442 440"
key() { ( printf 'BTN %s 1\n' "$1"; sleep 0.4; printf 'BTN %s 0\n' "$1"; sleep 0.3 ) | timeout 5 nc 127.0.0.1 4444 >/dev/null 2>&1; }
[ -n "${ART_DEBUG:-}" ] && gx "d=/tmp; [ -d /dev/shm ] && d=/dev/shm; mkdir -p \$d/albumart; touch \$d/albumart/debug" >/dev/null   # more logging
key MEDIA; sleep 6; shot a0_media
tap 65 440; sleep 4; shot a0_source
tap $SD_TAP; sleep ${ART_FIRST:-16}; shot a1_track
for i in 2 3 4 5 6; do tap $NEXT; sleep ${ART_WAIT:-10}; shot a${i}_next; done
tap $PREV; sleep ${ART_WAIT:-10}; shot a7_prev
key RADIO; sleep 5; shot b1_radio
key MEDIA; sleep 5; shot b2_media_again
tap $PLAY; sleep 4; shot b3_paused
tap $PLAY; sleep 4; shot b4_resumed
gx 'cat /dev/shm/albumart/log /tmp/albumart/log 2>/dev/null; echo ---; ls -la /dev/shm/albumart /tmp/albumart 2>/dev/null; echo ---; ps | grep -i "media\|hmi\|hb_"; echo ---; head -3 /dev/shm/hb.log /tmp/hb.log 2>/dev/null; echo --- gst_logs; ls -la /tmp/gst_logs 2>&1 | head -6' 60 > $OUT/art.txt

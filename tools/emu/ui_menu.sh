# capture.sh --ui scenario for the homebrew launcher (tools/homebrew/,
# docs/homebrew-launcher.md), with the SD image from tools/homebrew/make_test_sd.sh.
# Two ways to run it:
#   firmware built with the patcher's --homebrew option (launcher defaults: idle 60 s,
#   viewer controls hide after 3 s):
#     tools/emu/capture.sh --fw builds/<...+HB_...>.tar --ui tools/emu/ui_menu.sh <sd.img> <tag>
#   any other build, launcher added by the harness:
#     tools/emu/run_homebrew.sh <sd.img> <tag>        (HB_IDLE=<s> if HB_ARGS changes --idle)
#
#   m0   before                 m1  controls: one key alone, chord held 1 s: no menu
#   m2   chord held 3 s: menu
#   v1   viewer, first picture with controls; v1h after 4 s: controls hidden
#   v2-9 "next" through the other eight (BMP x4 incl. a broken file -> error page,
#        baseline JPEG, progressive JPEG, PNG with transparency, JPEG with Exif
#        orientation 6 -> shown upright)
#   v9r  rotate button           v10 "previous" x3 (back to the baseline JPEG)
#   z1 z2  zoom in twice         z3 drag: panned        z4 z5 zoom out twice
#   s1   sideways drag at fit size: next picture       m3 back -> menu
#   k1   MEDIA pressed and released: launcher closed, hmi on its media page
#   k2   menu again; tuning dial pressed and turned: menu still up
#   e1   "Environment dump to USB" with no USB drive: message
#   r1 r2 System info list, its first entry "Homebrew logs" (also saved to homebrew/reports/ on the card)
#   f1-7 Files: top level, SD card, homebrew/images/, a picture opened from there (viewer
#        over that folder), back, a text file (note.txt), back up to the menu
#   m4   Test card, m5 touch -> menu
#   m6   back -> stock screen restored, m7 a tap reaches hmi again
#   m8   menu, m9 after the idle timeout: restored
#   n1   viewer left alone for longer than the idle timeout: still showing the picture
#   n2   PHONE alone pressed and released: closed
#   m10  menu, m11 chord again: closed
# env_dump.txt: /opt/hb_envdump.sh run by hand with HB_ENV_ANY=1 (the emulator has no USB
# drive, so the SD card stands in), env_001.txt: the file it wrote.
# hb.txt gets the launcher log, memory and the process list.
# Keys must be held over ONE control connection: the emulated VIP releases every held
# key when the connection closes, so the one-shot vip() helper can only tap.
# viphold "<cmd>|<seconds to wait after it>" ...   (runs in the background)
viphold() { ( for st in "$@"; do printf '%s\n' "${st%%|*}"; sleep "${st##*|}"; done ) | timeout 30 nc 127.0.0.1 4444 >/dev/null 2>&1 & }
chord() { viphold "BTN SETUP 1|0.2" "BTN PHONE 1|$1" "BTN PHONE 0|0.1" "BTN SETUP 0|0.5"; }
key() { viphold "BTN $1 1|0.4" "BTN $1 0|0.3"; }
# vt X Y: press a viewer button. Waits until the controls have hidden themselves, taps
# the picture to show them, then taps the button.
vt() { sleep 3.8; tap 400 200; sleep 0.8; tap $1 $2; sleep ${3:-4}; }
IDLE=${HB_IDLE:-60}
BACK="749 31"; ROW1="300 99"; ROW2="300 167"; ROW3="300 235"; ROW4="300 303"; ROW5="300 371"; DOWN="749 443"
# main menu: ROW1 Image viewer, ROW2 Files, ROW3 System info, ROW4 Environment dump, ROW5 Test card
PREV="37 240"; NEXT="762 240"; ROT="336 443"; ZOUT="399 443"; ZIN="462 443"
gx 'ls -la /tmp/hb_keys.sock /dev/fb0 /dev/event0 /dev/event1; ps | grep hb_' > $OUT/hb_pre.txt
shot m0_before
key MEDIA; sleep 4
chord 0.8; sleep 6; shot m1_short
echo "=== MARK menu $(date +%s)" >> $OUT/marks
chord 3; sleep 5; shot m2_menu
tap $ROW1; sleep 4; shot v1
sleep 4; shot v1h_hidden
for i in 2 3 4 5 6 7 8 9; do vt $NEXT; shot v$i; done
vt $ROT; shot v9r_rotated
vt $PREV 3; vt $PREV 3; vt $PREV; shot v10_prev
vt $ZIN; shot z1_zoom
vt $ZIN; shot z2_zoom
drag 500 300 250 180; sleep 2; shot z3_panned
vt $ZOUT; shot z4_zoom
vt $ZOUT; shot z5_fit
drag 600 240 200 250; sleep 3; shot s1_swipe_next
vt $BACK; shot m3_menu
echo "=== MARK keys $(date +%s)" >> $OUT/marks
key MEDIA; sleep 4; shot k1_media_closed
chord 3; sleep 5
key TUNE_OK; sleep 1; vip "ENC TUNE 1"; sleep 0.5; vip "ENC TUNE -1"; sleep 2; shot k2_dial_stays
tap $ROW4; sleep 6; shot e1_envdump_nousb
tap $BACK; sleep 2
tap $ROW3; sleep 2; shot r1_reports
tap $ROW1; sleep 3; shot r2_logs
tap $BACK; sleep 2; tap $BACK; sleep 2
# file browser: top level -> SD card -> homebrew/ -> images/ -> a picture -> back -> a text file
tap $ROW2; sleep 2; shot f1_files_top
tap $ROW1; sleep 2; shot f2_sd_root
tap $ROW1; sleep 2; tap $ROW1; sleep 2; shot f3_images_folder
tap $ROW2; sleep 5; shot f4_picture_from_browser
sleep 3.8; tap 400 200; sleep 0.8; tap $BACK; sleep 2; shot f5_back_in_folder
tap $DOWN; sleep 2; tap $ROW4; sleep 3; shot f6_text_file
tap $BACK; sleep 2; tap $BACK; sleep 2; tap $BACK; sleep 2; tap $BACK; sleep 2; tap $BACK; sleep 2; shot f7_menu_again
tap $ROW5; sleep 2; shot m4_card
tap 400 300; sleep 2; shot m5_menu
tap $BACK; sleep 3; shot m6_restored
tap 775 15; sleep 4; shot m7_hmi_touch
gx 'HB_ENV_ANY=1 /opt/hb_envdump.sh --now' 60 > $OUT/env_dump.txt
gx 'cat /tmp/race/mount/base/0_0/rcd330_env/env_001.txt' 60 > $OUT/env_001.txt
echo "=== MARK idle $(date +%s)" >> $OUT/marks
chord 3; sleep 5; shot m8_menu2
sleep $((IDLE + 3)); shot m9_idle_restored
echo "=== MARK noidle $(date +%s)" >> $OUT/marks
chord 3; sleep 5; tap $ROW1; sleep $((IDLE + 8)); shot n1_viewer_no_idle
key PHONE; sleep 4; shot n2_phone_closed
echo "=== MARK chord-exit $(date +%s)" >> $OUT/marks
chord 3; sleep 5; shot m10_menu3
chord 3; sleep 5; shot m11_chord_exit
gx 'ls -la /tmp/race/mount/base/0_0/homebrew/reports /tmp/race/mount/base/0_0/rcd330_env; grep race /proc/mounts' > $OUT/hb_reports.txt
gx 'cat /dev/shm/hb.log /tmp/hb.log 2>/dev/null; echo ---; cat /proc/meminfo; echo ---; ps' > $OUT/hb.txt

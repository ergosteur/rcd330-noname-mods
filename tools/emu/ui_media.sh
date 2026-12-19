# capture.sh --ui scenario for the launcher's media test (docs/homebrew-launcher.md,
# "Media test"). SD image: any FAT image with video/<file>.mp4 as its only top-level
# folder, e.g.
#   tools/emu/make_sd.sh test-media/sd/sd_media.img test-media/video/short_Jhj_480p.mp4:video/short.mp4
# Run on a --homebrew build; to test a new launcher binary on an older build add
#   --add extracted/homebrew/hb_launcher:opt/hb_launcher
#
# The emulator has no hardware video decoder, no video output device and no sound card,
# so playback itself cannot work here. What this checks is the flow around it: the pages,
# that a failing pipeline ends with its output shown and saved, that the overlay plane is
# handed over and taken back, that a run can be stopped by touch, and the one pipeline
# that needs no device (software decode into fakesink).
#   d1  Media test menu          d2  Audio and video info
#   d3  tone on the media output through GStreamer, d3a play mode row, d3b sound output row,
#   d3c/d3d tone on each output in turn (the emulator has the cards but no sound comes out)
#   d4  "Test variants for the last video" before any video was opened: message
#   p1  Files -> SD -> video/ -> the file: played at once, fails here, output shown
#   p2  back: list of test variants
#   p3  Decode speed, software: running      p4  stopped by touch after 25 s: result
#   p5  Decode speed, hardware (fails: no decoder)      p6  Sound only (fails)
#   p7  Video and sound, main plane (fails)             p8  back x2: file list again
#   p9  menu -> Media test -> Test variants for the last video: the list again
#   x1  back out of everything: stock screen restored
viphold() { ( for st in "$@"; do printf '%s\n' "${st%%|*}"; sleep "${st##*|}"; done ) | timeout 30 nc 127.0.0.1 4444 >/dev/null 2>&1 & }
chord() { viphold "BTN SETUP 1|0.2" "BTN PHONE 1|$1" "BTN PHONE 0|0.1" "BTN SETUP 0|0.5"; }
BACK="749 31"; ROW1="300 99"; ROW2="300 167"; ROW3="300 235"; ROW4="300 303"; ROW5="300 371"; ROW6="300 439"
shot d0_before
chord 3; sleep 5
tap $ROW6; sleep 2; shot d1_media_menu
tap $ROW1; sleep 25; shot d2_info
tap $BACK; sleep 2
tap $ROW2; sleep 12; shot d3_tone_gst
tap $BACK; sleep 2
# row 3 is the play mode selector (ui_playmodes.sh tests the modes): one tap, shot, then on round to "one file"
tap $ROW3; sleep 2; shot d3a_play_mode; for i in 1 2 3 4; do tap $ROW3; sleep 1; done
# row 4 is the sound output selector: each tap takes the next output (no page change)
tap $ROW4; sleep 2; shot d3b_output_1; tap $ROW4; sleep 2; shot d3b_output_2
tap $ROW2; sleep 10; shot d3b_tone_chosen
tap $BACK; sleep 2
tap $ROW5; sleep 8; shot d3c_each_running
sleep 30; shot d3d_each_done
tap $BACK; sleep 2
tap $ROW6; sleep 2; shot d4_no_video_yet
tap $BACK; sleep 2; tap $BACK; sleep 2
# the reports saved above created homebrew/ on the card, so video/ is the second folder
tap $ROW2; sleep 2; tap $ROW1; sleep 2; tap $ROW2; sleep 2; shot p0_video_folder
tap $ROW1; sleep 25; shot p1_played
tap $BACK; sleep 2; shot p2_variants
tap $ROW5; sleep 25; shot p3_sw_running
tap 400 300; sleep 8; shot p4_sw_stopped
tap $BACK; sleep 2
tap $ROW4; sleep 20; shot p5_hw
tap $BACK; sleep 2
tap $ROW3; sleep 20; shot p6_audio
tap $BACK; sleep 2
tap $ROW6; sleep 20; shot p7_main_plane
tap $BACK; sleep 2; tap $BACK; sleep 2; shot p8_files_again
tap $BACK; sleep 1; tap $BACK; sleep 1; tap $BACK; sleep 2
tap $ROW6; sleep 2; tap $ROW6; sleep 2; shot p9_variants_from_menu
tap $BACK; sleep 1; tap $BACK; sleep 1; tap $BACK; sleep 3; shot x1_restored
gx 'ls -la /tmp/race/mount/base/0_0/homebrew/reports; for f in /tmp/race/mount/base/0_0/homebrew/reports/media_*; do echo "##### $f"; head -c 6000 $f; echo; done' 60 > $OUT/media_reports.txt
gx 'cat /dev/shm/hb.log /tmp/hb.log 2>/dev/null; echo ---; ps' > $OUT/hb.txt

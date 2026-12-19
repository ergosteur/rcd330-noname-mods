# capture.sh --ui scenario for the launcher's play modes (docs/homebrew-launcher.md,
# "Play modes"). SD image: homebrew/play_variant containing "5" (software decode without
# picture, the one variant that runs in the emulator) and a folder video/ with three
# short clips a.mp4, b.mp4, c.mp4 (a few seconds, small picture, so that each decodes in
# seconds here) and bad.mp4 (random bytes), e.g.
#   tools/emu/make_sd.sh test-media/sd/sd_playmodes.img pv:homebrew/play_variant \
#       a.mp4:video/a.mp4 b.mp4:video/b.mp4 bad.mp4:video/bad.mp4 c.mp4:video/c.mp4
# Run on a --homebrew build; for a new launcher binary on an older build add
#   --add extracted/homebrew/hb_launcher:opt/hb_launcher
# The order the files were run in is in hb.txt ("files: play ..." lines).
#   m1  Play mode row: folder          f1  a.mp4 tapped: a, b, bad (skipped), c, then the list
#   m2  repeat folder                  r1  b.mp4 tapped, running; r2 stopped by touch
#   m3  shuffle folder                 s1  running; s2 stopped by touch
#   m4  repeat one file                o1  bad.mp4: ends at its first failure, output shown
#                                      o2  a.mp4: running again and again; o3 stopped by touch
viphold() { ( for st in "$@"; do printf '%s\n' "${st%%|*}"; sleep "${st##*|}"; done ) | timeout 30 nc 127.0.0.1 4444 >/dev/null 2>&1 & }
chord() { viphold "BTN SETUP 1|0.2" "BTN PHONE 1|$1" "BTN PHONE 0|0.1" "BTN SETUP 0|0.5"; }
BACK="749 31"; ROW1="300 99"; ROW2="300 167"; ROW3="300 235"; ROW4="300 303"; ROW5="300 371"; ROW6="300 439"
tovideo() { tap $ROW2; sleep 2; tap $ROW1; sleep 2; tap $ROW2; sleep 2; }      # menu -> Files -> SD card -> video/
tomenu() { tap $BACK; sleep 1; tap $BACK; sleep 1; tap $BACK; sleep 2; }       # video/ -> menu
mode() { tap $ROW6; sleep 2; local i; for i in $(seq $1); do tap $ROW3; sleep 1; done; shot $2; tap $BACK; sleep 2; }
chord 3; sleep 5
mode 2 m1_folder
tovideo; shot f0_video_folder
tap $ROW1; sleep 1; shot f1_running; sleep 25; shot f1_after
tomenu; mode 1 m2_repeat_folder
tovideo; tap $ROW2; sleep 40; shot r1_running
tap 400 300; sleep 12; shot r2_stopped
tomenu; mode 1 m3_shuffle
tovideo; tap $ROW1; sleep 40; shot s1_running
tap 400 300; sleep 12; shot s2_stopped
tomenu; mode 2 m4_repeat_one
tovideo; tap $ROW3; sleep 15; shot o1_bad
tap $BACK; sleep 2; tap $BACK; sleep 2
tap $ROW1; sleep 30; shot o2_running
tap 400 300; sleep 12; shot o3_stopped
gx 'cat /dev/shm/hb.log /tmp/hb.log 2>/dev/null; echo ---; ls -la /tmp/race/mount/base/0_0/homebrew/reports; ps' 60 > $OUT/hb.txt

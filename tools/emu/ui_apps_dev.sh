# capture.sh --ui scenario: launch the launcher itself as an app via --app (the
# "launcher-dev" app loads a drive copy of hb_launcher run with args=--app). Proves the
# reflash-free launcher self-hosting (docs/running-homebrew-apps.md). Same SD as ui_apps.sh.
#   HB_UI=tools/emu/ui_apps_dev.sh tools/emu/run_homebrew.sh test-media/sd/sd_apps.img appsdev
#   d2  the dev launcher's own Homebrew menu, drawn as a child app
#   d3  a page inside the dev launcher (its Media test), proving it is interactive
#   d5  back out of the dev launcher -> it exits -> the loader's result page
viphold() { ( for st in "$@"; do printf '%s\n' "${st%%|*}"; sleep "${st##*|}"; done ) | timeout 30 nc 127.0.0.1 4444 >/dev/null 2>&1 & }
chord() { viphold "BTN SETUP 1|0.2" "BTN PHONE 1|$1" "BTN PHONE 0|0.1" "BTN SETUP 0|0.5"; }
BACK="749 31"; DOWN="749 440"; ROW2="300 167"; ROW6="300 439"

chord 3; sleep 5
tap $DOWN; sleep 1                       # menu page 2
tap $ROW2; sleep 2; shot d1_apps         # Apps page (Input test, Launcher (dev))
tap $ROW2; sleep 4; shot d2_dev_menu     # Launcher (dev) = ROW2, running via --app: its Homebrew menu
tap $ROW6; sleep 2; shot d3_dev_media    # tap "Media test" inside the dev launcher
tap $BACK; sleep 2; shot d4_dev_menu2    # back inside the dev launcher
tap $BACK; sleep 3; shot d5_result       # back on the dev menu -> session ends -> loader result
tap $BACK; sleep 2; shot d6_back_to_apps
gx 'echo ---LOG---; cat /dev/shm/hb.log /tmp/hb.log 2>/dev/null | tail -n 60; echo ---PS---; ps 2>/dev/null | grep -i hb_launcher | grep -v grep' 60 > "$OUT/hb.txt"

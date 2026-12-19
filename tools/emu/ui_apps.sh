# capture.sh --ui scenario for the launcher's app loader (docs/running-homebrew-apps.md).
# SD image with two apps:
#   tools/emu/make_sd.sh test-media/sd/sd_apps.img \
#     extracted/homebrew/hb_inputtest:homebrew/apps/inputtest/app \
#     inputtest.ini:homebrew/apps/inputtest/app.ini \
#     extracted/homebrew/hb_launcher:homebrew/apps/launcherdev/app \
#     launcherdev.ini:homebrew/apps/launcherdev/app.ini
# (app.ini: "name=Input test"; "name=Launcher (dev)\nargs=--app"). Run with a new launcher:
#   HB_UI=tools/emu/ui_apps.sh tools/emu/run_homebrew.sh test-media/sd/sd_apps.img apps
# The loader copies the app to /tmp (no /dev/shm in the emulator) and runs it. Keys come
# from a pipe inside hmi here, so /dev/event0 is absent in the app: the keypad boxes stay
# dark and exit is by the back button (both are real on the unit).
#   a2  apps list (Input test, Launcher (dev))
#   a3/a4  inputtest running, then a centre touch (crosshair + coordinates)
#   a5  inputtest exited: the result text page
#   a7  launcher-dev running as an app via --app (its own Homebrew menu)
viphold() { ( for st in "$@"; do printf '%s\n' "${st%%|*}"; sleep "${st##*|}"; done ) | timeout 30 nc 127.0.0.1 4444 >/dev/null 2>&1 & }
chord() { viphold "BTN SETUP 1|0.2" "BTN PHONE 1|$1" "BTN PHONE 0|0.1" "BTN SETUP 0|0.5"; }
BACK="749 31"; DOWN="749 440"
ROW1="300 99"; ROW2="300 167"

chord 3; sleep 5
shot a0_menu_page1
tap $DOWN; sleep 1; shot a1_menu_page2          # Network (row 0), Apps (row 1)
tap $ROW2; sleep 2; shot a2_apps_list            # PAGE_APPS: Input test, Launcher (dev)

# first app: Input test
tap $ROW1; sleep 3; shot a3_inputtest_running
tap 400 300; sleep 1; shot a4_inputtest_touch    # a touch inside the app: crosshair + coords
tap 250 430; sleep 1; shot a4b_inputtest_touch2
tap 635 30; sleep 1; shot a4c_map_mode           # toggle to the guided mapping screen
tap 120 124; sleep 1; shot a4d_armed             # tap the RADIO target: it arms (highlights)
tap 638 324; sleep 1; shot a4d2_knob_armed       # tap TUNE Press: a knob sub-control arms
tap 635 30; sleep 1; shot a4e_back_to_live        # toggle back to live view
tap $BACK; sleep 2; shot a5_inputtest_result     # app's back button -> exit -> result page
tap $BACK; sleep 2; shot a6_back_to_apps         # result page back -> apps list

# second app: Launcher (dev), run via --app
tap $ROW2; sleep 3; shot a7_launcherdev_running  # its own Homebrew menu, drawn as a child
tap $BACK; sleep 2; shot a8_launcherdev_result   # its back button -> exit -> result page
tap $BACK; sleep 2; shot a9_back_to_apps

gx 'echo ---INPUTLOG---; cat /tmp/race/mount/base/0_0/homebrew/apps/inputtest/inputtest-log.txt 2>/dev/null;
    echo ---LOG---; cat /dev/shm/hb.log /tmp/hb.log 2>/dev/null | tail -n 70;
    echo ---APPSDIR---; ls -laR /tmp/race/mount/base/0_0/homebrew/apps 2>/dev/null;
    echo ---HBAPP---; ls -la /tmp/hbapp 2>/dev/null;
    echo ---REPORTS---; ls -la /tmp/race/mount/base/0_0/homebrew/reports 2>/dev/null;
    echo ---PS---; ps 2>/dev/null | grep -i "hb\|app" | grep -v grep' 60 > "$OUT/hb.txt"

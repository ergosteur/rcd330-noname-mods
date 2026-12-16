# capture.sh --ui scenario: step through every picture in homebrew/images/ with the
# launcher's image viewer and screenshot each (p01.png ...). For real photos, where a
# decode can take a long time under emulation: waits for the launcher's log line for
# each picture instead of a fixed delay. Run through tools/emu/run_homebrew.sh with
# HB_UI=tools/emu/ui_photos.sh HB_ARGS="--idle 120". hb.txt gets the launcher log.
viphold() { ( for st in "$@"; do printf '%s\n' "${st%%|*}"; sleep "${st##*|}"; done ) | timeout 30 nc 127.0.0.1 4444 >/dev/null 2>&1 & }
# number of "viewer: ..." lines in the launcher log: one for the folder scan, then one
# per picture shown or refused
shown() { gx "cat /dev/shm/hb.log /tmp/hb.log 2>/dev/null | grep -c 'viewer: '" 2>/dev/null | grep -o '^[0-9]\+' | head -1; }
wait_shown() {  # wait until that count reaches $1 (max 240 s)
  local t=0 n
  while [ $t -lt 240 ]; do
    n=$(shown); [ "${n:-0}" -ge "$1" ] && break
    sleep 2; t=$((t + 2))
  done
  sleep 1
}
viphold "BTN SETUP 1|0.2" "BTN PHONE 1|3" "BTN PHONE 0|0.1" "BTN SETUP 0|0.5"; sleep 5; shot p00_menu
tap 300 99
N=$(gx 'ls /tmp/race/mount/base/0_0/homebrew/images | grep -c -i "\.\(jpg\|jpeg\|png\|bmp\)$"' | grep -o '^[0-9]\+' | head -1)
echo "pictures: $N" >> $OUT/marks
i=1
while [ $i -le ${N:-0} ]; do
  wait_shown $((i + 1))          # +1 for the folder scan line
  shot "$(printf 'p%02d' $i)"
  [ $i -lt $N ] && drag 600 240 200 250     # sideways drag = next (works with the controls shown or hidden)
  i=$((i + 1))
done
sleep 3.8; tap 400 200; sleep 0.8; tap 749 31; sleep 2; tap 749 31; sleep 3; shot p99_exit   # show the controls, back, back
gx 'cat /dev/shm/hb.log /tmp/hb.log 2>/dev/null; echo ---; cat /proc/meminfo; echo ---; ps | grep hb_' > $OUT/hb.txt

# --ui scenario: dump pwr_agent's health-monitor state from the live guest (real-VIP mode).
#   capture.sh --wait 45 --post 5 --ui tools/emu/ui_health.sh \
#       --add tools/emu/guest_hx.sh:usr/bin/hx <sd.img> <tag>
#   python3 tools/emu/health_decode.py <stage>/opt/pwr_agent <run>/health.txt
# Writes $OUT/health.txt: 96 bytes at 0x1bbfe (3 per client), the client table at 0x1b630
# (0x18 per client: VMF group, name pointer, four timeouts), then `ps`.
# See re-notes/emulator-harness.md, "Cause of the real-VIP mode stall".
sleep 5
gx 'P=$(ps | grep "pwr_agent" | grep -v grep | head -1); set -- $P; echo PID=$1; dd if=/proc/$1/mem bs=1 skip=113662 count=96 2>/dev/null | hx 24; echo TABLE; dd if=/proc/$1/mem bs=1 skip=112176 count=768 2>/dev/null | hx 24; echo PS; ps' 120 > $OUT/health.txt 2>&1

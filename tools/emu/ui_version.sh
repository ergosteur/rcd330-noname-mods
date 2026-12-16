# capture.sh --ui scenario: SETUP key -> System settings -> System information,
# the screen that shows the software number (opt/stdplus.ini CUSTM_PQ / CUSTM_MQB,
# see patcher --sw-ver). Result in v2_sysinfo.png.
vip "BTN SETUP 1"; sleep 0.3; vip "BTN SETUP 0"; sleep 5; shot v1_system
for i in 1 2 3 4 5 6; do tap 750 440; sleep 1; done; sleep 2
tap 300 372; sleep 4; shot v2_sysinfo

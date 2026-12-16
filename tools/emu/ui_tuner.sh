# capture.sh --ui snippet: go to the radio page and feed it simulated stations.
# "TUNER <freq in 10 kHz> <PS>" makes the VIP stub send a status frame with that
# frequency and station name; without a name the stub invents one, so a station
# with no RDS cannot be simulated this way.
vip "BTN RADIO 1"; sleep 0.3; vip "BTN RADIO 0"; sleep 6; shot t1_radio
vip "TUNER 10140 RADIO 1"; sleep 4; shot t2_ps_radio1
vip "TUNER 9850 SWR3"; sleep 4; shot t3_ps_swr3
vip "TUNER 999"; sleep 4; shot t4_am

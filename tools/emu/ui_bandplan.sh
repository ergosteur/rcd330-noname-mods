# capture.sh --ui scenario (EMU_VIP=real): turn the tune knob all the way round one band,
# logging every frequency the radio controller reports to $OUT/b_$BAND.log. A full lap is
# needed: band edges and the channel grid only show at the wrap (re-notes/vip-tuner-bandplan.md).
#   BAND=fm (default)  the unit boots on the FM radio page; sweep 230 detents
#   BAND=am            press RADIO once right after boot (switches FM -> AM); 140 detents
# One band per boot: a RADIO press after a sweep did not switch band in our runs.
# Run once per vipImage.bin (VIP_IMAGE=<stock vipImage.bin> for the stock plan).
BAND=${BAND:-fm}
if [ "$BAND" = am ]; then
  vip "BTN RADIO 1"; sleep 0.3; vip "BTN RADIO 0"; sleep 6; N=-140
else
  N=-230
fi
shot b1_$BAND
python3 $HERE/vip_tune_sweep.py $N 0.35 > $OUT/b_$BAND.log 2>&1; shot b2_${BAND}_after

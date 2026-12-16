#!/bin/bash
# In-guest hex dump (the rootfs has no od/hexdump/xxd): stdin -> hex, $1 bytes per line.
# Put it in the guest with: capture.sh --add tools/emu/guest_hx.sh:usr/bin/hx
export LC_ALL=C
w=${1:-16}; n=0
while IFS= read -r -d '' -n 1 c; do
  printf '%02x ' "'$c"
  n=$((n+1)); [ $((n % w)) -eq 0 ] && echo
done
echo

#!/bin/sh
# hb_envdump.sh: write one text file describing the unit's hardware and software
# environment to a USB drive. Installed as /opt/hb_envdump.sh by the patcher's
# --homebrew option (docs/homebrew-launcher.md).
#
#   hb_envdump.sh          boot mode (started from opt/launch.sh): wait 45 s, then wait up
#                          to an hour for a USB drive and write one dump to it
#   hb_envdump.sh --now    write one dump now (the launcher's "Environment dump to USB")
#
# Output: <drive>/rcd330_env/env_NNN.txt, first unused number, at most 30 files (after
# that nothing is written: delete old ones to get new dumps). One file per dump, built in
# memory (/dev/shm, or /tmp where there is none) and written to the drive in one go.
#
# USB only (/dev/sd*), never the SD slot: files written to the SD card by earlier debug
# builds made it unreadable for the unit once (re-notes/media-decode-debugging.md).
# HB_ENV_ANY=1 also accepts the SD card; that is for the emulator, which has no USB drive.
#
# Everything here only reads. Nothing personal is collected on purpose (no phone book,
# no paired-device list), but the process list, kernel log and mount table are included
# as they are.

MODE=boot
[ "$1" = "--now" ] && MODE=now
MAXFILES=30
# Scratch space and logs: /dev/shm where it exists (the unit: tmpfs, 216 MB), else /tmp
# (the emulator). On the unit /tmp is a 5 MB tmpfs and was 100 % full in the first car
# test, so nothing of ours goes there.
if [ -d /dev/shm ]; then SCRATCH=/dev/shm; else SCRATCH=/tmp; fi

# No awk, free or other optional tools here: the emulator's root file system has no awk
# (the stock clear-cache.sh fails there for that reason), so only shell built-ins and
# cat / ls / tr / head / wc are relied on (not cp, see write_dump). Anything else is run "if it is there".
find_drive() {
    while read -r dev mnt fs rest; do
        case "$fs" in vfat|msdos) ;; *) continue;; esac
        case "$dev" in
            /dev/sd*) ;;
            *) [ "$HB_ENV_ANY" = 1 ] || continue;;
        esac
        [ -w "$mnt" ] && { echo "$mnt"; return; }
    done < /proc/mounts
}

sec() { echo; echo "===== $*"; }
run() { sec "$*"; "$@" 2>&1; }
show() { for p in "$@"; do [ -e "$p" ] || continue; sec "$p"; cat "$p" 2>&1; done; }
# every small readable file in a sysfs directory as "name: value"
attrs() {
    for d in "$@"; do
        [ -d "$d" ] || continue
        echo "--- $d"
        for x in "$d"/*; do
            [ -f "$x" ] && [ -r "$x" ] || continue
            echo "${x##*/}: $(head -c 400 "$x" 2>/dev/null | tr '\n' ' ')"
        done
    done
}

collect() {
    echo "RCD330 environment dump (hb_envdump.sh, mode $MODE)"
    run date
    show /proc/uptime /proc/loadavg
    show /pss1/stdplus.ini /opt/stdplus.ini
    show /proc/version
    run uname -a
    show /proc/cmdline /proc/cpuinfo /proc/meminfo
    run free
    show /proc/swaps /proc/mounts /proc/partitions /proc/mtd /proc/filesystems
    run mount
    run df
    run df -h
    sec "du -sk (top level, staying on each file system)"
    for d in /bin /sbin /lib /usr /etc /opt /var /tmp /home /root /pss1 /mirrorlink /sysupdate /dev; do
        [ -d "$d" ] && du -skx "$d" 2>&1
    done
    sec "du -sk /opt/* /usr/*"
    du -skx /opt/* /usr/* 2>&1
    show /proc/stat /proc/vmstat /proc/zoneinfo /proc/slabinfo /proc/sysvipc/shm /proc/sysvipc/msg /proc/sysvipc/sem
    run ipcs
    run hostname
    run uptime
    run lsmod
    sec "kernel settings"
    for x in osrelease version hostname printk core_pattern hotplug modprobe panic panic_on_oops pid_max threads-max; do
        [ -r /proc/sys/kernel/$x ] && echo "$x: $(cat /proc/sys/kernel/$x)"
    done
    sec "C library"
    for l in /lib/libc.so.6 /lib/libc-*.so; do [ -x "$l" ] && { "$l" 2>&1 | head -4; break; }; done
    run fw_printenv
    run hwclock -r
    show /proc/driver/rtc /proc/tty/drivers /proc/consoles /proc/net/unix
    run netstat -an
    show /proc/devices /proc/misc /proc/fb /proc/modules /proc/bus/input/devices
    show /proc/interrupts /proc/iomem /proc/ioports /proc/buddyinfo
    show /proc/asound/cards /proc/asound/devices /proc/asound/pcm
    show /proc/net/dev /proc/net/route
    run ifconfig -a
    sec "vm settings"
    for x in overcommit_memory overcommit_ratio min_free_kbytes swappiness oom_kill_allocating_task; do
        [ -r /proc/sys/vm/$x ] && echo "$x: $(cat /proc/sys/vm/$x)"
    done
    run id
    sec "ulimit -a"; ulimit -a 2>&1
    sec "environment"; env 2>&1

    sec "cpu (sysfs)"
    for x in online possible present kernel_max; do
        [ -r /sys/devices/system/cpu/$x ] && echo "$x: $(cat /sys/devices/system/cpu/$x)"
    done
    attrs /sys/devices/system/cpu/cpu0/cpufreq
    sec "thermal"
    for d in /sys/class/thermal/thermal_zone*; do attrs "$d"; done

    sec "framebuffers (sysfs)"
    for d in /sys/class/graphics/fb*; do
        [ -d "$d" ] || continue
        echo "--- $d"
        for x in name mode modes virtual_size bits_per_pixel stride pan rotate state blank \
                 fsl_disp_property fsl_disp_dev_property; do
            [ -r "$d/$x" ] && echo "$x: $(head -c 400 "$d/$x" 2>/dev/null | tr '\n' ' ')"
        done
    done
    sec "backlight"
    for d in /sys/class/backlight/*; do attrs "$d"; done
    sec "gpu (galcore)"
    attrs /sys/module/galcore/parameters
    for x in /sys/kernel/debug/gc/info /sys/kernel/debug/gc/meminfo /sys/kernel/debug/gc/version; do
        [ -r "$x" ] && { echo "--- $x"; cat "$x" 2>&1; }
    done
    sec "/opt/hb_launcher --probe (framebuffers and input devices, read only)"
    /opt/hb_launcher --probe 2>&1

    sec "usb devices (sysfs)"
    for d in /sys/bus/usb/devices/*; do
        [ -r "$d/idVendor" ] || continue
        echo "${d##*/}: $(cat "$d/idVendor"):$(cat "$d/idProduct") class $(cat "$d/bDeviceClass" 2>/dev/null) speed $(cat "$d/speed" 2>/dev/null) \"$(cat "$d/manufacturer" 2>/dev/null)\" \"$(cat "$d/product" 2>/dev/null)\""
    done
    run lsusb
    sec "block devices (sysfs)"
    for d in /sys/block/*; do
        case "${d##*/}" in ram*|loop*) continue;; esac
        echo "${d##*/}: size $(cat "$d/size" 2>/dev/null) sectors, removable $(cat "$d/removable" 2>/dev/null), model \"$(cat "$d/device/model" 2>/dev/null)\" name \"$(cat "$d/device/name" 2>/dev/null)\""
    done
    sec "sysfs classes and buses"
    ls /sys/class 2>&1
    ls /sys/bus 2>&1
    sec "sysfs class members"
    for c in /sys/class/*; do
        [ -d "$c" ] || continue
        echo "${c##*/}: $(ls "$c" 2>/dev/null | tr '\n' ' ')"
    done
    sec "names (input, video4linux, i2c adapters, rtc, regulators, mtd, mmc, net)"
    for x in /sys/class/input/*/name /sys/class/video4linux/*/name /sys/class/i2c-adapter/*/name \
             /sys/class/rtc/*/name /sys/class/regulator/*/name /sys/class/regulator/*/microvolts \
             /sys/class/regulator/*/state /sys/class/mtd/*/name /sys/class/mtd/*/size \
             /sys/class/mtd/*/erasesize /sys/class/mtd/*/type /sys/class/net/*/address \
             /sys/class/net/*/operstate /sys/class/leds/*/brightness; do
        [ -r "$x" ] && echo "$x: $(head -c 200 "$x" 2>/dev/null | tr '\n' ' ')"
    done
    for d in /sys/class/mmc_host/*/*; do
        [ -r "$d/name" ] || continue
        echo "${d}: name $(cat "$d/name" 2>/dev/null) type $(cat "$d/type" 2>/dev/null) manfid $(cat "$d/manfid" 2>/dev/null) oemid $(cat "$d/oemid" 2>/dev/null) date $(cat "$d/date" 2>/dev/null)"
    done
    sec "platform devices"
    ls /sys/bus/platform/devices 2>&1
    sec "i2c and spi devices"
    for d in /sys/bus/i2c/devices/* /sys/bus/spi/devices/*; do
        [ -e "$d" ] && echo "${d##*/}: $(cat "$d/name" 2>/dev/null) $(cat "$d/modalias" 2>/dev/null)"
    done
    show /sys/kernel/debug/gpio

    run ps
    sec "processes: pid, name, VmSize kB, VmRSS kB, threads, command line"
    for p in /proc/[0-9]*; do
        [ -r "$p/status" ] || continue
        n=; r=; z=; t=
        while read -r k v rest; do
            case "$k" in Name:) n=$v;; VmSize:) z=$v;; VmRSS:) r=$v;; Threads:) t=$v;; esac
        done < "$p/status" 2>/dev/null
        echo "${p##*/} $n size ${z:--} rss ${r:--} threads ${t:--} : $(tr '\0' ' ' < "$p/cmdline" 2>/dev/null)"
    done
    run top -b -n 1
    for name in hmi media media_player pwr_agent; do
        # no pidof: the unit has none (its first dumps lacked these sections), so look the
        # name up in /proc
        pid=
        for p in /proc/[0-9]*; do
            read -r n < "$p/comm" 2>/dev/null || continue
            [ "$n" = "$name" ] && { pid=${p##*/}; break; }
        done
        [ -n "$pid" ] || continue
        sec "$name (pid $pid): cmdline, status, open files, maps"
        tr '\0' ' ' < /proc/$pid/cmdline 2>/dev/null; echo
        cat /proc/$pid/status 2>&1
        echo "--- environment"; tr '\0' '\n' < /proc/$pid/environ 2>&1
        echo "--- open files"; ls -l /proc/$pid/fd 2>&1
        echo "--- maps"
        cat /proc/$pid/maps 2>&1
    done

    sec "files (top level, devices, temporary files)"
    for d in / /dev /dev/input /dev/snd /tmp /tmp/race/mount/base /var /var/log /var/run; do
        [ -d "$d" ] && { echo "--- ls -la $d"; ls -la "$d" 2>&1; }
    done
    run busybox
    show /etc/pointercal /etc/ts.conf /etc/fstab /etc/inittab /etc/init.d/rcS /etc/profile \
         /etc/mdev.conf /etc/ld.so.conf /etc/issue /etc/version /etc/os-release /etc/hostname /opt/launch.sh
    sec "what is in /tmp (5 MB on the unit) and /dev/shm"
    for d in /tmp /tmp/* /dev/shm /dev/shm/*; do
        [ -d "$d" ] || continue
        case "$d" in /tmp/race*) continue;; esac     # the storage drives are mounted below it
        echo "--- ls -la $d"; ls -la "$d" 2>&1
    done
    show /dev/shm/hb.log /tmp/hb.log /dev/shm/albumart/log /tmp/albumart/log /dev/shm/albumart/now /tmp/albumart/now
    run dmesg
    sec "every file on the system file systems (ls -laR; the storage drives are not listed)"
    for d in /bin /sbin /lib /usr /etc /opt /pss1 /mirrorlink /home /root /sysupdate; do
        [ -d "$d" ] && ls -laR "$d" 2>&1
    done
    echo
    echo "===== end"
}

write_dump() {
    mnt=$1
    dir="$mnt/rcd330_env"
    mkdir -p "$dir" 2>/dev/null || { echo "Cannot create $dir"; return 1; }
    n=1
    while [ $n -le $MAXFILES ] && [ -e "$dir/env_$(printf %03d $n).txt" ]; do n=$((n + 1)); done
    if [ $n -gt $MAXFILES ]; then
        echo "Not written: $dir already holds $MAXFILES dumps. Delete some first."
        return 1
    fi
    out="$dir/env_$(printf %03d $n).txt"
    tmp=$SCRATCH/hb_envdump.$$
    collect > "$tmp" 2>&1
    # cat, not cp: in the emulator's root file system "cp" resolves to a multi-call
    # binary that does not implement it (it prints lsusb's usage text)
    err=$( { cat "$tmp" > "$out"; } 2>&1 )
    if [ $? -eq 0 ] && [ -s "$out" ]; then
        sync
        echo "Saved ${out#$mnt/} ($(wc -c < "$tmp") bytes)"
        echo "on the drive mounted at $mnt"
        rm -f "$tmp"
        return 0
    fi
    echo "Could not write $out"
    echo "$err"
    echo "(the report is $(wc -c < "$tmp" 2>/dev/null) bytes)"
    rm -f "$tmp" "$out" 2>/dev/null
    return 1
}

if [ "$MODE" = now ]; then
    mnt=$(find_drive)
    if [ -z "$mnt" ]; then
        echo "No USB drive found."
        echo "Plug in a FAT-formatted USB drive and try again."
        exit 1
    fi
    write_dump "$mnt"
    exit $?
fi

sleep 45                       # let the system finish starting, so the dump shows it running
i=0
while [ $i -lt 720 ]; do
    mnt=$(find_drive)
    if [ -n "$mnt" ]; then
        write_dump "$mnt" >> $SCRATCH/hb.log 2>&1
        exit 0
    fi
    sleep 5
    i=$((i + 1))
done
exit 0

#!/bin/sh
set -eu
export PATH=/sbin:/bin:/usr/sbin:/usr/bin
base=$(CDPATH= cd "$(dirname "$0")" && pwd -P)
host=/sys/bus/platform/devices/4320000.wifi-sd/mmc_host/mmc0
case "${1:-query}" in
    status)
        for module in ky50_wifi cfg80211 8189fs ky50_sdprobe; do
            if [ -d "/sys/module/$module" ]; then echo "$module loaded"; else echo "$module absent"; fi
        done
        if [ -r /sys/module/8189fs/version ]; then cat /sys/module/8189fs/version; fi
        if [ ! -d "$host" ]; then echo "SDIO1 host absent"; exit 1; fi
        if [ -r /sys/kernel/debug/mmc0/ios ]; then cat /sys/kernel/debug/mmc0/ios; fi
        func=/sys/bus/sdio/devices/mmc0:0001:1
        if [ -r "$func/uevent" ]; then
            cat "$func/uevent"
            if [ -L "$func/driver" ]; then readlink "$func/driver"; else echo "SDIO function unbound"; fi
        else
            echo "No SDIO function at mmc0:0001:1"
        fi
        if [ -d /sys/class/net/wlan0 ]; then echo "wlan0 present"; else echo "wlan0 absent"; fi
        exit 0
        ;;
    query) hold=0 ;;
    meter)
        hold=6000
        echo "U15 CMD(16) / CLK(17), 6s each: H/L  L/L  H/L  H/H  H/L"
        echo "High is nominally 1.8V. Do not connect an external supply."
        ;;
    *) echo "Usage: $0 [status|query|meter]" >&2; exit 2;;
esac
if [ ! -d "$host" ] || [ ! -d /sys/module/ky50_wifi ] || [ -e /sys/class/net/wlan0 ] ||
   [ -e /sys/module/ky50_sdprobe ]; then
    echo "Requires ky50_wifi loaded, no active WLAN or other diagnostic." >&2
    exit 1
fi
insmod "$base/ky50_sdprobe.ko" hold_ms="$hold"
trap 'rmmod ky50_sdprobe' EXIT
result=$(cat /sys/module/ky50_sdprobe/parameters/result)
dmesg | awk '/ky50_sdprobe: begin/{out=""} /ky50_sdprobe:/{out=out $0 "\n"} END{printf "%s",out}'
case "$result" in
    0) exit 0 ;;
    -110) echo "No reliable CMD5 reply." >&2 ;;
    -16) echo "SDIO host or pins busy. Test skipped." >&2 ;;
    *) echo "Test error $result" >&2 ;;
esac
exit 1

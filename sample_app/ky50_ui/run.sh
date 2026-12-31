#!/bin/sh
# Stage the executable in one sequential read. Firmware models stay on local
# SquashFS. NFS deployments must keep working after unplugging Ethernet.
set -eu
# Dropbear non-interactive commands may omit /sbin from PATH.
export PATH=/sbin:/bin:/usr/sbin:/usr/bin
src=$(CDPATH= cd "$(dirname "$0")" && pwd -P)
dst=/tmp/ky50-ui
if [ -r /run/ky50-ui.pid ]; then
    pid=$(cat /run/ky50-ui.pid)
    case "$pid" in ''|*[!0-9]*) pid=0;; esac
    if [ "$(readlink "/proc/$pid/exe" 2>/dev/null || true)" = "$dst/ky50_ui" ]; then
        echo "ky50_ui already running: $pid" >&2; exit 1
    fi
fi
for proc in /proc/[0-9]*; do
    exe=$(readlink "$proc/exe" 2>/dev/null || true)
    case "$exe" in */ky50_sensor_capture|*/sample_ky50_lcd|*/ky50_ui)
        echo "Stop the current media application first: ${proc##*/} $exe" >&2;exit 1;;
    esac
done
mkdir -p "$dst"
cp "$src/stop.sh" "$dst/stop.sh"
rm -f "$dst/ky50_ui.new"
cp "$src/ky50_ui" "$dst/ky50_ui.new"
chmod 755 "$dst/ky50_ui.new"
mv "$dst/ky50_ui.new" "$dst/ky50_ui"
cp "$src/ky50_eth" "$dst/ky50_eth"
chmod 700 "$dst/ky50_eth"
mkdir -p "$dst/wifi"
cp "$src"/wifi/* "$dst/wifi/"
chmod 700 "$dst/wifi/ky50_wlan" "$dst/wifi/wpa_supplicant" "$dst/wifi/lease.sh"
# The package contains exactly the models selected at build time. Use a fresh
# directory so switching to a smaller release cannot reuse an old model.
rm -rf "$dst/pva" "$dst/spk" "$dst/tts"
if [ -d "$src/tts" ]; then
    if [ "$src" = /system/ky50-ui ]; then
        ln -s "$src/tts" "$dst/tts"
    else
        cp -R "$src/tts" "$dst/tts"
        chmod 755 "$dst/tts/ky50_zh"
    fi
fi
if [ -d "$src/spk" ]; then
    cp -R "$src/spk" "$dst/spk"
    chmod 755 "$dst/spk/ky50_play"
    # Only the K13 package owns both DAC pads, even when SPK is idle.
    if [ -d /sys/module/ky50_ao ] && [ "$(cat /sys/module/ky50_ao/version 2>/dev/null || true)" != "2.2" ]; then
        # 2.2 waits for the speaker amp before the first prompt frame.
        # Never force removal while the audio device has an open handle.
        rmmod ky50_ao
    fi
    if [ ! -d /sys/module/ky50_ao ]; then
        insmod "$dst/spk/ky50_ao.ko" k13=1 volume=32 || echo "SPK unavailable" >&2
    fi
    if [ -d /sys/module/ky50_ai ] && [ "$(cat /sys/module/ky50_ai/version 2>/dev/null || true)" != "1.1" ]; then
        rmmod ky50_ai
    fi
    if [ ! -d /sys/module/ky50_ai ]; then
        insmod "$dst/spk/ky50_ai.ko" || echo "MIC unavailable" >&2
    fi
fi
rm -f "$dst/device_authorize" "$dst/ky50_isp_ctrl"
if [ -f "$src/ky50_isp_ctrl" ]; then
    cp "$src/ky50_isp_ctrl" "$dst/ky50_isp_ctrl"
    chmod 700 "$dst/ky50_isp_ctrl"
fi
if [ -d "$src/pva" ]; then
    if [ "$src" = /system/ky50-ui ]; then
        ln -s "$src/pva" "$dst/pva"
    else
        cp -R "$src/pva" "$dst/pva"
    fi
fi
if [ -f "$src/device_authorize" ]; then
    if [ "$src" = /system/ky50-ui ]; then
        ln -s "$src/device_authorize" "$dst/device_authorize"
    else
        cp "$src/device_authorize" "$dst/device_authorize"
        chmod 700 "$dst/device_authorize"
    fi
fi
# BMRuntime stays on local /system; neither executable nor model depends on NFS.
export LD_LIBRARY_PATH=/system/lib:/usr/lib:/lib
mkdir -p "$dst/assets"
mkdir -p "$dst/assets/ime"
cp "$src/assets/ime/pinyin.tsv" "$dst/assets/ime/pinyin.tsv"
# A factory-validated profile ships with the application and is reused by the
# same camera assembly. A deliberate local recalibration overrides this file.
if [ -r "$src/assets/face_ir_calibration.conf" ]; then
    cp "$src/assets/face_ir_calibration.conf" "$dst/assets/face_ir_calibration.conf.new"
    mv "$dst/assets/face_ir_calibration.conf.new" "$dst/assets/face_ir_calibration.conf"
else
    rm -f "$dst/assets/face_ir_calibration.conf"
fi
# /mnt/cfg and /mnt/data are each about 1 MiB on this board. Business data
# belongs on the larger persistent system UBIFS, outside the installed app.
umask 077
mkdir -p /mnt/system/ky50-data/avatars
if [ -d "$dst/pva" ]; then
    mkdir -p /mnt/system/ky50-data/pva
fi
if [ -x "$dst/device_authorize" ]; then
    mkdir -p /mnt/cfg/ky50-ui/pva || echo "Device licence storage unavailable"
fi
# Do not import legacy template files. On a v1/v2 users database the
# application clears old profiles and both SDK stores once, then uses schema 4. Existing v3 users migrate without deletion.
for name in ky50_i2c1 ky50_touch ky50_relay ky50_lights ky50_cards; do
    cp "$src/$name.ko" "$dst/$name.ko"
    # Upgrade device protocols after the old app has closed its fds.
    # Never unload media/VO here. An in-use relay fails safely via rmmod.
    case "$name" in
        ky50_relay|ky50_cards) required_version=2.0 ;;
        ky50_lights) required_version=2.1 ;;
        *) required_version= ;;
    esac
    if [ -n "$required_version" ] && [ -d "/sys/module/$name" ] &&
       [ "$(cat "/sys/module/$name/version" 2>/dev/null || true)" != "$required_version" ]; then
        rmmod "$name"
    fi
    if [ ! -d "/sys/module/$name" ]; then
        # Touch must probe after the application's LCD/TP reset sequence.
        if [ "$name" = ky50_i2c1 ]; then
            insmod "$dst/$name.ko" || echo "Touch I2C unavailable; continuing LCD startup" >&2
        fi
        if [ "$name" = ky50_relay ]; then
            insmod "$dst/$name.ko" || echo "Relay unavailable; other tests remain usable" >&2
        fi
        if [ "$name" = ky50_lights ]; then
            insmod "$dst/$name.ko" || echo "Factory lights unavailable; other tests remain usable" >&2
        fi
        if [ "$name" = ky50_cards ]; then
            insmod "$dst/$name.ko" || echo "Factory card readers unavailable" >&2
        fi
    fi
done
# J19 is claimed only while the peripheral test page is open. The Wi-Fi
# host stays registered until reboot. Never unload the vendor MMC driver.
load_peripherals() {
for name in ky50_io ky50_uart ky50_wifi 8189fs; do
    if [ ! -d "/sys/module/$name" ]; then
        if [ "$name" = 8189fs ] && [ ! -d /sys/module/cfg80211 ]; then
            insmod /system/ko/cfg80211.ko || { echo "cfg80211 unavailable" >&2; continue; }
        fi
        insmod "$src/$name.ko" || echo "Optional module $name unavailable" >&2
    fi
done
}
if [ "$src" = /system/ky50-ui ]; then
    load_peripherals &
else
    load_peripherals
fi
printf '%s\n' "$$" > /run/ky50-ui.pid
cd "$dst"
# Set only AFTER the two clock nets have physically been exchanged. The
# shipped/schematic wiring must never enable CAM_MCLK0 on a sensor output.
if [ -r /mnt/cfg/ky50-ui/dvp-clock-wiring ]; then
    wiring=$(cat /mnt/cfg/ky50-ui/dvp-clock-wiring)
    case "$wiring" in
        schematic|swapped) export KY50_DVP_CLOCK_WIRING="$wiring";;
        *) echo "Invalid DVP wiring setting; refusing to drive an unverified clock pin" >&2;exit 1;;
    esac
fi
exec ./ky50_ui "$@"

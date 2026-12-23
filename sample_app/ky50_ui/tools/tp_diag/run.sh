#!/bin/sh
# NFS delivers a self-contained local copy. Only "enable" installs a boot hook.
set -eu
export PATH=/sbin:/bin:/usr/sbin:/usr/bin
base=$(CDPATH= cd "$(dirname "$0")" && pwd -P)
local_dir=/tmp/ky50-tp-diag
install_dir=/mnt/system/ky50-tp-diag
hook=/mnt/data/auto.sh
stock=/etc/init.d/S99zz_ky50_ui
log=/tmp/ky50-tp.log

stage() {
    mkdir -p "$1"
    for file in ky50_tp_diag ky50_touch.ko run.sh FONT-LICENSE.txt SHA256SUMS; do
        cp "$base/$file" "$1/$file"
    done
    chmod 755 "$1/ky50_tp_diag" "$1/run.sh"
    (cd "$1" && sha256sum -c SHA256SUMS)
}

wait_ui() {
    for attempt in $(seq 1 60); do
        if pidof ky50_ui >/dev/null &&
           grep -qE 'TOUCH /dev/input|TOUCH unavailable|UI page=' /tmp/ky50-ui-boot.log 2>/dev/null; then
            return 0
        fi
        usleep 250000
    done
    echo "Original UI did not finish startup" >&2
    return 1
}

stop_diag() {
    pid=$(cat /run/ky50-tp.pid 2>/dev/null || true)
    case "$pid" in ''|*[!0-9]*) return 0 ;; esac
    test "$(readlink "/proc/$pid/exe" || true)" = "$local_dir/ky50_tp_diag" || return 0
    kill -TERM "$pid"
    n=0
    while test -f /run/ky50-tp.pid; do
        n=$((n+1))
        test "$n" -le 80 || return 1
        usleep 250000
    done
    wait_ui
}

restore() {
    trap - EXIT
    if test -d /sys/module/ky50_touch; then rmmod ky50_touch || true; fi
    if ! pidof ky50_ui >/dev/null; then "$stock" start 9>&-; fi
    rm -f /run/ky50-tp.pid
}

case "${1:-start}" in
    boot|start)
        exec 9>/tmp/ky50-tp.lock
        flock -n 9 || { echo "Diagnostic already starting or running"; exit 1; }
        if test "${1:-start}" = boot; then
            wait_ui
            sleep 1
        fi
        if test "$base" = "$local_dir"; then
            (cd "$local_dir" && sha256sum -c SHA256SUMS)
        else
            stage "$local_dir"
        fi
        cd "$local_dir"
        trap '' HUP
        sh ./run.sh supervise </dev/null >"$log" 2>&1 &
        supervisor=$!
        for attempt in $(seq 1 120); do
            kill -0 "$supervisor" 2>/dev/null || { tail -12 "$log" >&2; exit 1; }
            if test -f /run/ky50-tp.pid && grep -q '^LIVE ' "$log"; then
                echo "Diagnostic ready. Log: $log"
                exit 0
            fi
            usleep 250000
        done
        echo "Diagnostic still starting, check $log" >&2
        exit 1
        ;;
    supervise)
        test "$base" = "$local_dir"
        test -x "$stock"
        test ! -d /sys/module/sitronix_ts
        test ! -e /sys/bus/i2c/devices/1-0028
        pid=$(pidof ky50_ui)
        test "$pid" = "$(cat /run/ky50-ui.pid)"
        test "$(readlink "/proc/$pid/exe")" = /tmp/ky50-ui/ky50_ui
        state=unbound
        if test -e /sys/bus/i2c/devices/1-0055/driver; then state=bound; fi
        echo "Original ky50_tddi $state"
        "$stock" stop
        trap restore EXIT
        if test -d /sys/module/ky50_touch; then rmmod ky50_touch; fi
        if ! test -c /dev/i2c-1 && ! test -d /sys/module/ky50_i2c1; then
            insmod /system/ky50-ui/ky50_i2c1.ko || echo "I2C1 unavailable"
        fi
        ./ky50_tp_diag "$state" &
        child=$!
        echo "$child" >/run/ky50-tp.pid
        wait "$child"
        ;;
    stop) stop_diag ;;
    enable)
        test ! -e "$hook" && test ! -L "$hook" && test ! -e "$install_dir" || {
            echo "Existing auto.sh or installation. Refusing to replace it."; exit 1;
        }
        work=$(mktemp -d /mnt/system/.ky50-tp.XXXXXX)
        stage "$work"
        cat > "$work/auto.sh" <<'HOOK'
# KY50 TP diagnostic entry. S99user sources this in a background shell.
if test -f /system/auto.sh; then sh /system/auto.sh; fi
sh /mnt/system/ky50-tp-diag/run.sh boot </dev/null >/tmp/ky50-tp-start.log 2>&1
HOOK
        mv "$work" "$install_dir"
        entry=$(mktemp /mnt/data/.ky50-tp.XXXXXX)
        cp "$install_dir/auto.sh" "$entry"
        ln "$entry" "$hook"
        rm "$entry"
        sync
        echo "Diagnostic enabled from next power-on"
        ;;
    disable)
        if test -e "$hook"; then
            cmp -s "$hook" "$install_dir/auto.sh" || { echo "Different auto.sh, keeping it"; exit 1; }
            rm "$hook"
            sync
        fi
        stop_diag
        if test -f "$install_dir/SHA256SUMS"; then
            (cd "$install_dir" && sha256sum -c SHA256SUMS)
            for file in ky50_tp_diag ky50_touch.ko run.sh FONT-LICENSE.txt SHA256SUMS auto.sh; do
                rm -f "$install_dir/$file"
            done
            rmdir "$install_dir"
        fi
        ;;
    *) echo "Usage: sh run.sh [start|stop|enable|disable]"; exit 2 ;;
esac

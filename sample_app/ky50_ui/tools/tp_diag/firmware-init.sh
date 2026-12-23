#!/bin/sh
# rcS runs this after S99user has loaded VO and MIPI. The display application
# owns the TP reset and probes the touch driver only after the Flash check.
set -eu
export PATH=/sbin:/bin:/usr/sbin:/usr/bin
cd -P "$(dirname "$0")/../../system/ky50-tp-diag"
pidfile=/run/ky50-tp.pid

case "${1:-}" in
    start)
        exec 9>/tmp/ky50-tp.lock
        flock -n 9 || exit 0
        if test -d /sys/module/ky50_touch; then rmmod ky50_touch; fi
        if ! test -c /dev/i2c-1 && ! test -d /sys/module/ky50_i2c1; then
            insmod ./ky50_i2c1.ko || echo "I2C1 unavailable, starting diagnostic display"
        fi
        trap '' HUP
        ./ky50_tp_diag </dev/null >/tmp/ky50-tp.log 2>&1 &
        echo "$!" >"$pidfile"
        ;;
    stop)
        pid=$(cat "$pidfile" 2>/dev/null || true)
        case "$pid" in ''|*[!0-9]*) exit 0 ;; esac
        if test "$(readlink "/proc/$pid/exe" || true)" = "$PWD/ky50_tp_diag"; then
            kill -TERM "$pid"
            for attempt in $(seq 1 80); do
                test -e "/proc/$pid/exe" || break
                usleep 250000
            done
            test ! -e "/proc/$pid/exe" || exit 1
        fi
        if test -d /sys/module/ky50_touch; then rmmod ky50_touch; fi
        rm -f "$pidfile"
        ;;
    *) exit 2 ;;
esac

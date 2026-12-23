#!/bin/sh
# KY50 V1.0 jumper: disconnect F2/C25 from J10.12 before wiring K13.
# No J2/U15 UART TX driver may drive K13. Do not use on an unmodified PCB.
set -eu
export PATH=/sbin:/bin:/usr/sbin:/usr/bin
test "${1:-}" = --rst-k13 || { echo 'Requires --rst-k13 (rewired board)' >&2; exit 2; }
for addr in 041C0000 04160000; do
    status=$(tr -d '\000' <"/proc/device-tree/serial@$addr/status")
    echo "serial@$addr $status"
    test "$status" = disabled || { echo "UART active, refusing K13" >&2; exit 1; }
done
base=
for chip in /sys/class/gpio/gpiochip*; do
    if [ "$(cat "$chip/label")" = 5021000.gpio ]; then base=$(cat "$chip/base"); break; fi
done
test -n "$base"
gpio=$((base + 16))
node=/sys/class/gpio/gpio$gpio
test ! -d "$node" || { echo "GPIO $gpio busy" >&2; exit 1; }
mux=$(devmem 0x030010c8 32)
case "$((mux & 7))" in 0|3|5) ;; *) echo 'Unexpected K13 mux' >&2; exit 1;; esac
echo "$gpio" > /sys/class/gpio/export
trap 'echo "$gpio" > /sys/class/gpio/unexport' EXIT
# The latched high release level remains until the next owner or reboot.
echo high > "$node/direction"
devmem 0x030010c8 32 "$(((mux & ~7) | 3))"
test "$(( $(devmem 0x030010c8 32) & 7 ))" = 3
test "$(cat "$node/value")" = 1
echo 'RST_LCD K13 PWR_GPIO16 high'
sleep 0.02
trap 'exit 1' INT HUP TERM
trap 'echo 1 > "$node/value"; echo "$gpio" > /sys/class/gpio/unexport' EXIT
echo 0 > "$node/value"
sleep 0.02
test "$(cat "$node/value")" = 0
echo 'RST_LCD K13 low'
echo 1 > "$node/value"
sleep 0.12
test "$(cat "$node/value")" = 1
echo 'RST_LCD K13 high, reset released'

#!/bin/sh
# Transient output test for the KY50 no-audio image. Never install at boot.
set -eu
export PATH=/sbin:/bin:/usr/sbin:/usr/bin
if [ "${1:-}" != --lcd-disconnected ] && [ "${1:-}" != --rst-k13 ] || [ "$#" -gt 6 ]; then
    echo "Usage: sh run.sh (--rst-k13|--lcd-disconnected) [WAV [repeat=1 [volume=32 [gain_percent=100 [linear|speech|clear]]]]]" >&2
    exit 2
fi
here=$(CDPATH= cd "$(dirname "$0")" && pwd)
wav=${2:-"$here/custom.wav"}
repeat=${3:-1}
volume=${4:-32}
gain=${5:-100}
case "${6:-linear}" in
    speech|clear) filter=--$6;;
    linear) filter=;;
    *) echo "filter must be linear, speech or clear" >&2; exit 2;;
esac
case "$gain" in [1-9]|[1-9][0-9]|1[0-9][0-9]|200) ;; *) echo "gain must be 1..200" >&2; exit 2;; esac
case "$repeat" in [1-9]|[1-9][0-9]) ;; *) echo 'repeat must be 1..99' >&2; exit 2;; esac
case "$volume" in [1-9]|[12][0-9]|3[0-2]) ;; *) echo 'volume must be 1..32' >&2; exit 2;; esac
test -r "$wav" || { echo "Cannot read $wav" >&2; exit 1; }
if [ -d /proc/asound ] || [ -d /sys/module/ky50_ao ] || [ -e /dev/ky50-amp ]; then
    echo 'Requires the KY50 no-audio image and an idle audio device' >&2
    exit 1
fi
for name in ky50_ui sample_ky50_lcd ky50_sensor_capture; do
    if pidof "$name" >/dev/null; then
        echo "$name is using LCD reset / AOUTL. Stop the display owner first." >&2
        exit 1
    fi
done
if [ "$1" = --rst-k13 ]; then sh "$here/rst_k13.sh" --rst-k13; fi
loaded=0
cleanup() {
    if [ "$loaded" = 1 ]; then
        rmmod ky50_ao || { echo 'Cannot unload ky50_ao' >&2; exit 1; }
    fi
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP
insmod "$here/ky50_ao.ko" volume="$volume"
loaded=1
i=1
while [ "$i" -le "$repeat" ]; do
    echo "KY50 play $i/$repeat volume=$volume"
    "$here/ky50_play" $filter "$wav" "$gain"
    i=$((i + 1))
done

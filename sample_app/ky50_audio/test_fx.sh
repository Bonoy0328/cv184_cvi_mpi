#!/bin/sh
# Run on CV184X in the UI runtime directory. --stdout never opens the DAC.
set -eu
player=${1:-./spk/ky50_play}
wav=./spk/long.wav
work=$(mktemp -d /tmp/ky50-fx.XXXXXX)
trap 'rm -f "$work"/in "$work"/file "$work"/stream "$work"/ref; rmdir "$work"' EXIT
# The bundled text2audio.wav is 24 kHz mono PCM with a 44-byte header.
test "$(sha256sum "$wav" | cut -d ' ' -f1)" = 5c7ab70bd466fb49ca469a82aecbefdda039d66847e8a48373c5b12a51465c62
dd if="$wav" of="$work/in" bs=44 skip=1 2>/dev/null
for mode in --clear --flat; do
    "$player" --stdout "$mode" --level 4 "$wav" >"$work/ref"
    for fx in 0,0 1,0 0,1 1,1 1,1,max 1,0,min; do
        case "$fx" in
            *,max) cfg=1,1,100:6:50,100:6:50,100:6:50,100:6:50,100:6:50 ;;
            *,min) cfg=1,0,10000:-6:3,10000:-6:3,10000:-6:3,10000:-6:3,10000:-6:3 ;;
            *) cfg=$fx,250:-4:10,500:-2:10,1000:0:10,2500:2:10,4000:2:10 ;;
        esac
        "$player" --stdout "$mode" --level 4 --fx "$cfg" "$wav" >"$work/file"
        "$player" --stdout "$mode" --level 4 --fx "$cfg" --stream 0 <"$work/in" >"$work/stream"
        test "$(wc -c <"$work/file")" -eq 510240
        sha=$(sha256sum "$work/file" | cut -d ' ' -f1)
        test "$sha" = "$(sha256sum "$work/stream" | cut -d ' ' -f1)"
        ref=$(sha256sum "$work/ref" | cut -d ' ' -f1)
        if [ "$fx" = 0,0 ]; then test "$sha" = "$ref"; else test "$sha" != "$ref"; fi
        echo "PASS $mode $fx $sha"
    done
done

#!/bin/sh
# CV184X, run from the staged UI directory. No sound card is opened.
set -eu
player=./spk/ky50_play
tmp=$(mktemp -d /tmp/ky50-dn.XXXXXXXX)
trap 'rm -f "$tmp/in" "$tmp/out" "$tmp/log"; rmdir "$tmp"' EXIT
render() {
    "$player" --stdout "$mode" --level 4 --fx "$fx" --dnvqe "$@" >"$tmp/out" 2>"$tmp/log" || {
        cat "$tmp/log" >&2; exit 1;
    }
    sha=$(sha256sum "$tmp/out" | cut -d ' ' -f1)
    test "$(wc -c <"$tmp/out")" -eq "$((n*8))"
    if [ "$1" = 1 ]; then
        grep -q "DnVQE mask=0x0f blocks=$(((n+159)/160)) changed=[1-9]" "$tmp/log"
    fi
}
mode=--clear
fx=0,0,250:-4:10,500:-2:10,1000:0:10,2500:2:10,4000:2:10
count=0
for file in ./spk/ch_*.wav ./spk/en_*.wav ./spk/long.wav; do
    # All prompts have a canonical PCM header of exactly 44 bytes.
    dd if="$file" of="$tmp/in" bs=44 skip=1 2>/dev/null
    n=$(($(wc -c <"$tmp/in")/2))
    render 0 "$file"; off=$sha
    render 1 "$file"; on=$sha
    test "$on" != "$off"
    grep -Eq 'peak=[1-9]' "$tmp/log"
    render 1 --stream 0 <"$tmp/in"
    test "$on" = "$sha"
    echo "PASS $file $n samples $sha"
    count=$((count+1))
done
test "$count" = 19
for mode in --clear --flat; do
    for toggles in 0,0 1,0 0,1 1,1; do
        fx=$toggles,250:-4:10,500:-2:10,1000:0:10,2500:2:10,4000:2:10
        render 1 ./spk/long.wav; on=$sha
        render 1 --stream 0 <"$tmp/in"
        test "$on" = "$sha"
        echo "PASS $mode $toggles $sha"
    done
done

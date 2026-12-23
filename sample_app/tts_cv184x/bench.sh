#!/bin/sh
# Run from the NFS runtime directory. Only the supplied scratch directory is written.
set -eu
out=${1:?usage: sh bench.sh existing_output_dir [repeat_pairs]}
repeats=${2:-50}
test -d "$out"
sha256sum -c SHA256SUMS
for d in /sys/kernel/debug/ion/cvi_carveout_heap_dump /sys/kernel/debug/ion/*carveout*; do
    if test -r "$d/alloc_mem"; then
        export TTS_ION_DIR="$d"
        break
    fi
done
snapshot() {
    echo "SNAPSHOT $1"
    cat /proc/uptime
    grep -E 'MemAvailable|MemFree|MemTotal' /proc/meminfo
    if test -n "${TTS_ION_DIR:-}"; then
        awk '/heap size:/{print} /free memory regions:/{free_map=1}
             free_map && NF==4 && $4~/^[0-9]+$/ {sum+=$4; if ($4>max)max=$4}
             END{print "ion_free_bytes="sum+0,"ion_max_block_bytes="max+0}' "$TTS_ION_DIR/summary"
    fi
}
snapshot before
./tts_demo --out "$out" --repeat "$repeats"
snapshot after

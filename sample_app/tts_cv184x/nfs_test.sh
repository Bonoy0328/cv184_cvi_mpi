#!/usr/bin/env bash
# SSH handles authentication using the caller's existing configuration.
# The NFS export is expected to have no_root_squash, like the KY50 lab host.
set -euo pipefail
cd "$(dirname "$0")"
: "${BOARD:?set BOARD to the verified SSH host or alias}"
: "${SERVER:?set SERVER to the host IPv4 address for NFS}"
: "${STAGE:?set STAGE to the host NFS test directory containing runtime/}"
[[ "$SERVER" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]]
[[ "$STAGE" =~ ^/home/bonoy/NFS_Files/ky50_tts_[A-Za-z0-9]+$ ]]
pairs=${PAIRS:-50}
[[ "$pairs" =~ ^[1-9][0-9]{0,3}$ ]]
ssh_opts=(-T -o StrictHostKeyChecking=yes -o ConnectTimeout=6)
if [[ -n "${KNOWN_HOSTS:-}" ]]; then
    ssh_opts+=(-o "UserKnownHostsFile=$KNOWN_HOSTS")
fi
(cd "$STAGE/runtime" && sha256sum -c SHA256SUMS)
output=$(mktemp -d "$STAGE/run_XXXXXXXX")
echo "Output: $output"
ssh "${ssh_opts[@]}" "$BOARD" "sh -s -- '$SERVER:/home/bonoy/NFS_Files' '${STAGE##*/}' '${output##*/}' '$pairs'" <<'REMOTE' | tee "$output/console.log"
set -eu
export LC_ALL=C
umask 022
mp=$(mktemp -d /tmp/tts-nfs-XXXXXX)
mounted=0
cleanup() {
    cd /
    if [ "$mounted" = 1 ]; then umount "$mp" || return 1; fi
    rmdir "$mp"
}
trap cleanup EXIT
trap 'exit 1' INT TERM HUP
mount -t nfs -o vers=3,nolock,tcp "$1" "$mp"
mounted=1
cd "$mp/$2/runtime"
out="$mp/$2/$3"
uname -a
sha256sum ./tts_demo /system/lib/libbmrt.so.1.0 /system/lib/libbmlib.so.0
pid=$(pidof ky50_ui || true)
echo "UI pid before=$pid"
# Only use a regular log. Never read a process pipe, a tty or any image samples.
log=
if [ -n "$pid" ] && [ -f "/proc/$pid/fd/1" ]; then
    log="/proc/$pid/fd/1"
    sha256sum "/proc/$pid/exe"
fi
snapshot_ui() {
    test -n "$log" || return 0
    bytes=$(wc -c < "$log")
    if [ "$bytes" -ge "$offset" ]; then
        tail -c "+$((offset+1))" "$log" | head -c "$((bytes-offset))" |
            grep -E '^(STATS elapsed=|PERF biometric.detect |FACE_STATS |PALM_STATS )' >"$out/$1.log" || true
    fi
    offset=$bytes
}
if [ -n "$log" ]; then
    offset=$(wc -c < "$log")
    sleep 20
    snapshot_ui baseline
fi
sh bench.sh "$out" "$4"
snapshot_ui concurrent
echo "UI pid after=$(pidof ky50_ui || true)"
REMOTE
python3 verify.py "$output" | tee "$output/check.txt"
python3 summarize.py "$output/console.log" --pairs "$pairs" | tee "$output/timing.txt"

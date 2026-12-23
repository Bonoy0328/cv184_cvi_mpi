#!/bin/bash
# Build native copies and run a real BusyBox DHCP exchange on a private veth.
set -euo pipefail
cd "$(dirname "$0")/.."
export test_dir
test_dir=$(mktemp -d /tmp/ky50-eth-test.XXXXXXXX)
trap 'rm -rf -- "$test_dir"' EXIT
flags=(-I. -O2 -Wall -Wextra -Werror "-DETH_CONFIG_DIR=\"$test_dir/cfg\""
       "-DETH_LOCK=\"$test_dir/lock\"" "-DETH_UDHCPC=\"$test_dir/udhcpc\"")
gcc "${flags[@]}" eth_config.c eth_apply.c -o "$test_dir/apply"
gcc "${flags[@]}" eth_config.c tools/eth_check.c -o "$test_dir/check"
cd "$test_dir"
./check
mkdir bin
ln -s "$(command -v busybox)" bin/udhcpc
cat >udhcpc <<'SCRIPT'
#!/bin/sh
exec "$test_dir/bin/udhcpc" "$@" -s "$test_dir/lease" -T 1 -A 1
SCRIPT
cat >lease <<'SCRIPT'
#!/bin/sh
case "$1" in
    bound|renew)
        busybox ifconfig "$interface" "$ip" netmask "$subnet" up
        busybox route add default gw "$router" dev "$interface" ;;
    deconfig) busybox ifconfig "$interface" 0.0.0.0 ;;
esac
SCRIPT
chmod 755 udhcpc lease
cat >server.conf <<EOF
interface server0
start 192.0.2.20
end 192.0.2.20
max_leases 1
option subnet 255.255.255.0
option router 192.0.2.254
lease_file $test_dir/leases
pidfile $test_dir/server.pid
EOF
unshare --user --map-root-user --net --pid --mount-proc --fork --kill-child /bin/bash -se <<'TEST'
set -eu
test "$$" = 1
ip link add eth0 type veth peer name server0
ip addr add 192.0.2.1/24 dev server0
ip link set server0 up
ip link set eth0 up
ip link set lo up
touch leases
busybox udhcpd -f -a 1 server.conf &
sleep .1
wait_dhcp() {
    for n in {1..60}; do
        if ip route show dev eth0 | grep -q 'default via 192.0.2.254'; then break; fi
        sleep .1
    done
    ./check dhcp 192.0.2.20 192.0.2.254 255.255.255.0
}
./apply start
wait_dhcp
static=(static 198.51.100.88 198.51.100.65 255.255.255.192)
./apply "${static[@]}"
./check "${static[@]}"
if ./apply static 198.51.100.88 192.0.2.1 255.255.255.0; then exit 1; fi
./check "${static[@]}"
ip -4 addr flush dev eth0
./apply start
./check "${static[@]}"
# A failed atomic save must restore both the old address and its default route.
mkdir cfg/eth0.tmp
if ./apply static 203.0.113.7 203.0.113.1 255.255.255.0; then exit 1; fi
rmdir cfg/eth0.tmp
./check "${static[@]}"
./apply dhcp
wait_dhcp
TEST

#!/bin/sh
# Dedicated BusyBox lease hook. Never delete another interface's routes.
set -efu
export PATH=/sbin:/bin:/usr/sbin:/usr/bin
dir=/run/ky50-wlan
policy=/proc/sys/net/ipv4/conf/eth0/ignore_routes_with_linkdown
case "$1" in
    cleanup) ;;
    *) [ "$interface" = wlan0 ] || exit 1 ;;
esac
clear_dns() {
    # Match the SDK's /run/resolv.conf format, preserving ETH entries.
    [ -e /run/resolv.conf ] || return 0
    grep -v ' # wlan0$' /run/resolv.conf >"$dir/dns" || :
    cat "$dir/dns" > /run/resolv.conf
}
case "$1" in
    deconfig|cleanup|nak)
        if [ -e "$dir/bound" ]; then
            ifconfig wlan0 0.0.0.0 || :
            clear_dns
            rm -f "$dir/bound"
        fi
        if [ -f "$dir/policy" ]; then
            cat "$dir/policy" >"$policy" || :
            rm -f "$dir/policy"
        fi
        ;;
    bound|renew)
        [ -n "$ip" ] && [ -n "$subnet" ] || exit 1
        ifconfig wlan0 "$ip" netmask "$subnet" up
        if [ -n "${router:-}" ]; then
            set -- $router
            ip route replace default via "$1" dev wlan0 metric 600 || {
                ifconfig wlan0 0.0.0.0
                exit 1
            }
        fi
        # The kernel keeps eth0 routes even on cable loss. Ignore them
        # while down, restoring the previous policy on lease removal.
        if [ -w "$policy" ] && [ ! -f "$dir/policy" ]; then
            cat "$policy" >"$dir/policy"
            echo 1 >"$policy" || :
        fi
        clear_dns
        for server in ${dns:-}; do
            case "$server" in *[!0-9.]*) continue;; esac
            printf 'nameserver %s # wlan0\n' "$server" >> /run/resolv.conf
        done
        touch "$dir/bound"
        ;;
esac

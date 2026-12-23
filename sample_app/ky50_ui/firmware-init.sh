#!/bin/sh
# Run after storage, eth0 MAC setup and the SDK media module loader.
case "$1" in
    start)
        echo "KY50: starting UI, log /tmp/ky50-ui-boot.log"
        # Keep startup diagnostics bounded on the RAM-backed /tmp.
        {
            KY50_BOOT_TRACE=1 /system/ky50-ui/run.sh
            echo "KY50: UI exited rc=$?, see /tmp/ky50-ui-boot.log" >/dev/console
        } </dev/null 2>&1 | {
            head -c 65536 >/tmp/ky50-ui-boot.log
            cat >/dev/null
        } &
        ;;
    stop)
        /system/ky50-ui/stop.sh
        ;;
esac

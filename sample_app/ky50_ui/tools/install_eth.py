"""Hook KY50 address selection after the board's existing MAC setup."""
from pathlib import Path
import sys

path = Path(sys.argv[1])
source = path.read_text()
original = "      start-stop-daemon -b -q -S -x /sbin/udhcpc -- -b -i eth0 -R"
replacement = """      /system/ky50-ui/ky50_eth start || {
        echo "KY50 ETH startup failed, falling back to DHCP"
        start-stop-daemon -b -q -S -x /sbin/udhcpc -- -b -i eth0 -R
      }"""
if replacement not in source:
    if source.count(original) != 1:
        raise SystemExit("Unexpected S20network, check the eth0 DHCP startup command")
    path.write_text(source.replace(original, replacement))

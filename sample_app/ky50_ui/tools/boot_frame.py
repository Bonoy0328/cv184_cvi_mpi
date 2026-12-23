"""Pack LVGL's boot.ppm for the CV1842HP RGB888 display DMA."""
import gzip
from pathlib import Path
import sys

header = b"P6\n480 854\n255\n"
ppm = Path(sys.argv[1]).read_bytes()
if not ppm.startswith(header) or len(ppm) != len(header) + 1440 * 854:
    sys.exit("expected 480x854 RGB24 LVGL boot.ppm")
rgb = ppm[len(header):]
frame = b"".join(rgb[i:i + 1440] + bytes(32) for i in range(0, len(rgb), 1440))
Path(sys.argv[2]).write_bytes(gzip.compress(frame, compresslevel=9, mtime=0))

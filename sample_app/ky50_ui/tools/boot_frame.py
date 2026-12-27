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
dest = Path(sys.argv[2])
# V2-01 identifies itself in the first row's unused 32-byte DMA padding.
# Both boot stages can then use a single kernel with either UI generation.
if dest.name == "ky50_frame_v2.rgbz":
    if rgb[0:3] != bytes.fromhex("f5faff") or rgb[(770*480+200)*3:(770*480+201)*3] == bytes.fromhex("14355c"):
        sys.exit("expected Qingyu boot-early.ppm with an empty progress track")
    frame = frame[:1440] + b"QY01" + frame[1444:]
dest.write_bytes(gzip.compress(frame, compresslevel=9, mtime=0))

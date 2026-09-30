#!/usr/bin/env python3
"""Sample a few pixels from a before/after pair. Diagnostic only."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ppm_to_png import load_image  # noqa: E402


def read_rgb(path):
    width, height, depth, pixels = load_image(Path(path).read_bytes())
    if depth == 3:
        return width, height, pixels
    out = bytearray(width * height * 3)
    for i in range(width * height):
        out[i * 3:i * 3 + 3] = pixels[i * 4:i * 4 + 3]
    return width, height, bytes(out)


for name in sys.argv[1:]:
    wa, ha, a = read_rgb("build/beta173/before/%s.ppm" % name)
    wb, hb, b = read_rgb("build/beta173/after/%s.ppm" % name)
    print("== %s  %dx%d vs %dx%d" % (name, wa, ha, wb, hb))
    for x, y in [(120, 30), (120, 60), (120, 90), (120, 110), (120, 130),
                 (120, 170), (120, 210), (40, 200), (200, 200)]:
        i = (y * wa + x) * 3
        print("   (%3d,%3d) before=%s after=%s"
              % (x, y, tuple(a[i:i + 3]), tuple(b[i:i + 3])))

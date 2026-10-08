"""Quick photometry for the interior gate captures: mean/percentile luminance,
unique colours and the share of near-black pixels. Proves a capture is a
picture of something rather than a blank frame."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ppm_to_png import load_image  # noqa: E402


def stats(path):
    w, h, ch, px = load_image(Path(path).read_bytes())
    assert ch == 3, ch
    lum = []
    colors = set()
    for i in range(0, len(px), 3):
        r, g, b = px[i], px[i + 1], px[i + 2]
        lum.append((r * 299 + g * 587 + b * 114) // 1000)
        colors.add((r, g, b))
    lum.sort()
    n = len(lum)
    dark = sum(1 for v in lum if v <= 8) / n
    print('%-24s %dx%d  mean %5.1f  p10 %3d  p50 %3d  p90 %3d  dark %.0f%%  colors %d'
          % (Path(path).name, w, h, sum(lum) / n, lum[n // 10], lum[n // 2],
             lum[(n * 9) // 10], dark * 100, len(colors)))


for arg in sys.argv[1:]:
    stats(arg)

"""Build a self-contained HTML contact sheet from the gate captures.

The PNGs are embedded as data URIs so the sheet is one file with no sibling
assets: the preview panel serves it on its own. Each tile is drawn at the
native 240x240 with `image-rendering: pixelated`, so the era's pixels stay
pixels, beside the photometry the capture was verified with
(`scripts/gate_capture_stats.py -- <capture.ppm>...`).
"""
import base64
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ppm_to_png import load_image  # noqa: E402

CAPTURES = [
    ('gate-cave', 'CAVE (unlit reference)', 'A pocket with a solid roof: the honest dark frame.'),
    ('gate-cave-torch', 'CAVE + TORCH', 'The same pocket with a torch: stone, depth, "little light".'),
    ('gate-village', 'VILLAGE (NORMAL)', 'Seed-deterministic settlement: houses, farm, lanes.'),
    ('gate-inventory', 'INVENTORY', 'Full-tile 16x16 -> 8x8 icons; dark ink on the light panel.'),
    ('gate-items', 'ITEM CATALOG', 'Edge-detail sprites (torch, tools, flowers) keep their silhouette.'),
]


def photometry(path):
    w, h, ch, px = load_image(Path(path).read_bytes())
    lum = []
    for i in range(0, len(px), 3):
        lum.append((px[i] * 299 + px[i + 1] * 587 + px[i + 2] * 114) // 1000)
    lum.sort()
    n = len(lum)
    return 'mean %.1f  p10 %d  p50 %d  p90 %d' % (
        sum(lum) / n, lum[n // 10], lum[n // 2], lum[(n * 9) // 10])


rows = []
for name, title, note in CAPTURES:
    png = Path('build/%s.png' % name)
    if not png.exists():
        continue
    data = base64.b64encode(png.read_bytes()).decode('ascii')
    rows.append(
        '<figure><img src="data:image/png;base64,%s" alt="%s">'
        '<figcaption><b>%s</b><br>%s<br><span class="m">%s</span></figcaption></figure>'
        % (data, title, title, note, photometry('build/%s.ppm' % name)))

html = """<!doctype html>
<meta charset="utf-8">
<title>Minenano — gate captures</title>
<style>
  :root { color-scheme: dark }
  body { margin: 0; padding: 16px; background: #15181c; color: #e6e6e0;
         font: 13px/1.45 ui-monospace, "Cascadia Mono", Consolas, monospace }
  h1 { font-size: 16px; margin: 0 0 4px }
  p.sub { margin: 0 0 16px; color: #9aa1a9 }
  main { display: flex; flex-wrap: wrap; gap: 16px }
  figure { margin: 0; background: #1d2228; border: 1px solid #2c333b;
           border-radius: 6px; padding: 10px; width: 300px }
  img { display: block; width: 240px; height: 240px; image-rendering: pixelated;
        border: 1px solid #0c0e11; background: #000 }
  figcaption { margin-top: 8px; color: #c3c9d0 }
  .m { color: #7d8894 }
</style>
<h1>Minenano — visual gate captures (240x240, NORMAL)</h1>
<p class="sub">Built from the shipping renderer with the staged scenes in
<code>tests/preview_scenes.c</code>; photometry from the PPM the frame was
written to.</p>
<main>
%s
</main>
""" % ('\n'.join(rows))

Path('build/gate-sheet.html').write_text(html, encoding='utf-8')
print('wrote build/gate-sheet.html', len(rows), 'tiles')

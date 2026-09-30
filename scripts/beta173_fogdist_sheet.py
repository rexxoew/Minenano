#!/usr/bin/env python3
"""BETA173 fog-distance sheet: the shipping preset against each candidate, with
the difference beside every pair.

Reuses the surface, font and PNG writer from `beta173_sheet.py`, so the labels
are legible in the game's own letterforms.

usage: beta173_fogdist_sheet.py [--out PATH] [--scale N] [--diff]
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from beta173_sheet import Surface, read_rgb, write_png  # noqa: E402

SCENES = ["village", "water-land", "mountain", "forest", "beach",
          "cave", "cave-torch", "sunset", "night"]
# The reference arm and the candidates, in the order the report presents them.
ARMS = ["n15", "n24s30", "n24", "n30s40", "n30"]
# step, fog, texture cutoff
CFG = {
    "n15":    (30, 15, 15),
    "n24s30": (30, 24, 24),
    "n24":    (48, 24, 24),
    "n30s40": (40, 30, 30),
    "n30":    (60, 30, 30),
}

BG = (0x20, 0x24, 0x29)
BORDER = (0x6b, 0x76, 0x84)
TEXT = (0xe8, 0xe4, 0xd8)
MUTED = (0x9a, 0xa6, 0xb2)
ACCENT = (0xff, 0xd8, 0x75)


def diff_mask(a: bytes, b: bytes, count: int) -> bytes:
    """Amplified difference, or black where the two frames agree."""
    out = bytearray(count * 3)
    for i in range(count):
        d = max(abs(a[3 * i] - b[3 * i]),
                abs(a[3 * i + 1] - b[3 * i + 1]),
                abs(a[3 * i + 2] - b[3 * i + 2]))
        if d == 0:
            continue
        v = min(255, d * 3)
        out[3 * i] = out[3 * i + 1] = out[3 * i + 2] = v
    return bytes(out)


def main() -> int:
    args = sys.argv[1:]
    out = Path("build/beta173/fogdist/fogdist-sheet.png")
    scale = 2
    want_diff = True
    i = 0
    while i < len(args):
        if args[i] == "--out" and i + 1 < len(args):
            out = Path(args[i + 1]); i += 2
        elif args[i] == "--scale" and i + 1 < len(args):
            scale = max(1, int(args[i + 1])); i += 2
        elif args[i] == "--no-diff":
            want_diff = False; i += 1
        else:
            print(__doc__); return 2

    root = Path("build/beta173/fogdist")
    tile = 240
    gap = 6
    label_w = 74
    margin = 16
    cols = len(ARMS) * (2 if want_diff else 1)
    title_h = 5 * scale * 2 + 30
    row_h = tile + 26
    width = margin * 2 + label_w + cols * tile + (cols - 1) * gap
    height = margin * 2 + title_h + len(SCENES) * row_h

    surf = Surface(width, height, BG)
    surf.text_centered(width // 2, margin,
                       "BETA 1.7.3 - FOG DISTANCE: SHIPPING VS CANDIDATES", TEXT,
                       scale)
    y = margin + 5 * scale + 8
    surf.text_centered(width // 2, y,
                       "ONE BINARY - SAME SEED, CAMERA, DAY PHASE, LIGHTING, "
                       "LOD, OCCUPANCY. ONLY STEPS / FOG / TEXTURE CUTOFF "
                       "DIFFER.", MUTED, 1)
    y += 10
    surf.text_centered(width // 2, y,
                       "EACH PAIR IS THE CANDIDATE AND ITS DIFFERENCE FROM "
                       "SHIPPING (n15), AMPLIFIED 3X.", MUTED, 1)

    ty = margin + title_h
    for k, arm in enumerate(ARMS):
        steps, fog, cutoff = CFG[arm]
        tx = margin + label_w + k * (2 if want_diff else 1) * (tile + gap)
        colour = ACCENT if arm == "n15" else MUTED
        surf.text_centered(tx + tile // 2, ty - 12,
                           "%s  STEPS %d" % (arm.upper(), steps), colour, 1)
        surf.text_centered(tx + tile // 2, ty - 4,
                           "FOG %d  CUT %d" % (fog, cutoff), colour, 1)
        if want_diff:
            surf.text_centered(tx + tile + gap + tile // 2, ty + tile // 2 - 2,
                               "DIFF", MUTED, 1)
    ty += 16

    for scene in SCENES:
        ref_path = root / "n15" / ("%s.ppm" % scene)
        if not ref_path.exists():
            print("missing %s" % ref_path)
            return 3
        rw, rh, ref = read_rgb(ref_path)
        count = rw * rh
        surf.text(margin, ty + tile // 2 - 2, scene.upper()[:11], TEXT, 1)
        for k, arm in enumerate(ARMS):
            p = root / arm / ("%s.ppm" % scene)
            step = (2 if want_diff else 1) * (tile + gap)
            tx = margin + label_w + k * step
            if not p.exists():
                surf.fill(tx, ty, tile, tile, (0x2c, 0x31, 0x38))
                continue
            w, h, rgb = read_rgb(p)
            surf.fill(tx - 1, ty - 1, w + 2, h + 2, BORDER)
            surf.blit(tx, ty, w, h, rgb)
            if want_diff and arm != "n15":
                d = diff_mask(ref, rgb, count)
                dx = tx + tile + gap
                surf.fill(dx - 1, ty - 1, w + 2, h + 2, BORDER)
                surf.blit(dx, ty, w, h, d)
        ty += row_h

    out.parent.mkdir(parents=True, exist_ok=True)
    write_png(out, width, height, bytes(surf.px))
    print("%s  %dx%d" % (out, width, height))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

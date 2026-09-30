#!/usr/bin/env python3
"""Lay the fog-distance experiment out as one PNG: one row per scene, one tile
per fog distance, so "is 15 blocks too short" is answered by looking.

Reuses the surface, font and PNG writer from `beta173_sheet.py` rather than
duplicating them — the point of the sheet is that it is legible in the game's
own letterforms, and that is already implemented there.

usage: beta173_distance_sheet.py [--out PATH] [--scale N]
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from beta173_sheet import Surface, read_rgb, write_png  # noqa: E402

DISTANCES = ["15", "24", "40", "96"]
SCENES = [("village", "VILLAGE"), ("border", "WATER-LAND"),
          ("mountain", "MOUNTAIN")]

BG = (0x20, 0x24, 0x29)
BORDER = (0x6b, 0x76, 0x84)
TEXT = (0xe8, 0xe4, 0xd8)
MUTED = (0x9a, 0xa6, 0xb2)
ACCENT = (0xff, 0xd8, 0x75)


def main() -> int:
    args = sys.argv[1:]
    out = Path("build/beta173/fog/beta173-fog-distance-sheet.png")
    scale = 2
    i = 0
    while i < len(args):
        if args[i] == "--out" and i + 1 < len(args):
            out = Path(args[i + 1]); i += 2
        elif args[i] == "--scale" and i + 1 < len(args):
            scale = max(1, int(args[i + 1])); i += 2
        else:
            print(__doc__); return 2

    root = Path("build/beta173/fog/distance")
    tile = 240
    gap = 6
    label_w = 5 * scale * 2 + 40          # room for the scene name
    margin = 16
    title_h = 5 * scale * 2 + 30
    row_h = 5 * scale + 8 + tile

    width = margin * 2 + label_w + len(DISTANCES) * tile + \
        (len(DISTANCES) - 1) * gap
    height = margin * 2 + title_h + len(SCENES) * row_h + 24

    surf = Surface(width, height, BG)
    surf.text_centered(width // 2, margin,
                       "BETA 1.7.3 - FOG DISTANCE EXPERIMENT", TEXT, scale)
    y = margin + 5 * scale + 8
    surf.text_centered(width // 2, y,
                       "EXPERIMENT ONLY - SHIPPING PRESET NOT CHANGED. "
                       "SAME BINARY, ONLY THE PINNED FOG DISTANCE DIFFERS.",
                       MUTED, 1)
    y += 10
    surf.text_centered(width // 2, y,
                       "15 = SHIPPING NORMAL.  96 = FAR.  HUD OFF.",
                       MUTED, 1)

    ty = margin + title_h
    for k, d in enumerate(DISTANCES):
        tx = margin + label_w + k * (tile + gap)
        surf.text_centered(tx + tile // 2, ty,
                           ("%s BLOCKS" % d) if d == "15" else d,
                           ACCENT if d == "15" else MUTED, scale)
    ty += 5 * scale + 8

    for scene, label in SCENES:
        surf.text(margin, ty + tile // 2, label, TEXT, scale)
        for k, d in enumerate(DISTANCES):
            p = root / ("%s-d%s.ppm" % (scene, d))
            tx = margin + label_w + k * (tile + gap)
            if not p.exists():
                surf.fill(tx, ty, tile, tile, (0x2c, 0x31, 0x38))
                continue
            w, h, rgb = read_rgb(p)
            surf.fill(tx - 1, ty - 1, w + 2, h + 2, BORDER)
            surf.blit(tx, ty, w, h, rgb)
        ty += row_h

    out.parent.mkdir(parents=True, exist_ok=True)
    write_png(out, width, height, bytes(surf.px))
    print("%s  %dx%d" % (out, width, height))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

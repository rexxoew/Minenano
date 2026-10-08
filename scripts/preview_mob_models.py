#!/usr/bin/env python3
"""Preview renderer for docs/MOB_MODELS_SPEC.md — host only, no game code.

Draws the 3 spec'd billboard models (pig / sheep / zombie) x 4 poses
(FRONT, SIDE-A, SIDE-B, BACK) feet-anchored on dark backing, 4x zoom.
Output: docs/images/mob-models-preview.png
"""
import os
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "images", "mob-models-preview.png")

S = 40  # px per block at preview zoom
BG = (16, 18, 22)
PANEL = (32, 36, 44)
WHITE = (255, 255, 255)
FAINT = (140, 150, 160)


def hx(h):
    h = h.lstrip("#")
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16))


PAL = {
    "pig_base": hx("E59AAE"), "pig_head": hx("F2C2CE"),
    "pig_dark": hx("C97B8C"), "eyes": hx("2A2028"),
    "wool": hx("DCDCD2"), "belly": hx("C4C4B8"),
    "face": hx("8A8A82"), "sheep_legs": hx("6E6E66"),
    "shirt": hx("567E3E"), "arms": hx("6A9450"),
    "skin": hx("6E9A4E"), "pants": hx("3A4A6B"),
    "zeyes": hx("7A1A1A"),
}


def rect(d, ox, baseline, x0u, y0u, wu, hu, fill):
    """Unit rect: x in body-widths from centre, y in blocks above feet."""
    x0 = ox + x0u * S
    x1 = ox + (x0u + wu) * S
    y1 = baseline - y0u * S
    y0 = baseline - (y0u + hu) * S
    d.rectangle([x0, y0, x1, y1], fill=fill)


def pig(d, ox, baseline, pose, phase):
    W, H = 0.9, 0.9
    sw = 0.06 if phase == "A" else -0.06
    if pose == "FRONT":
        for sx in (-0.30, -0.10, 0.10, 0.30):
            rect(d, ox, baseline, sx - 0.08, 0, 0.16, 0.25, PAL["pig_dark"])
        rect(d, ox, baseline, -0.50, 0.25, 1.0, 0.45, PAL["pig_base"])
        rect(d, ox, baseline, -0.275, 0.55, 0.55, 0.30, PAL["pig_head"])
        rect(d, ox, baseline, -0.11, 0.58, 0.22, 0.12, PAL["pig_dark"])
        rect(d, ox, baseline, -0.28, 0.85, 0.10, 0.08, PAL["pig_dark"])
        rect(d, ox, baseline, 0.18, 0.85, 0.10, 0.08, PAL["pig_dark"])
        ex = [-0.16, 0.12]
        for e in ex:
            rect(d, ox, baseline, e, 0.70, 0.04, 0.05, PAL["eyes"])
    elif pose == "BACK":
        for sx in (-0.30, 0.14):
            rect(d, ox, baseline, sx - 0.08, 0, 0.16, 0.25, PAL["pig_dark"])
        rect(d, ox, baseline, -0.50, 0.25, 1.0, 0.45, PAL["pig_base"])
        rect(d, ox, baseline, -0.275, 0.55, 0.55, 0.30, PAL["pig_head"])
    else:  # SIDE
        sgn = 1 if pose == "SIDE-A" else -1
        rect(d, ox, baseline, -0.30 + sw * sgn - 0.08, 0, 0.16, 0.25,
             PAL["pig_dark"])
        rect(d, ox, baseline, 0.14 - sw * sgn - 0.08, 0, 0.16, 0.25,
             PAL["pig_dark"])
        rect(d, ox, baseline, -0.50, 0.25, 1.0, 0.45, PAL["pig_base"])
        hx0 = -0.05 if sgn > 0 else -0.50
        rect(d, ox, baseline, hx0, 0.55, 0.55, 0.30, PAL["pig_head"])
        sx0 = hx0 + 0.33 if sgn > 0 else hx0
        rect(d, ox, baseline, sx0, 0.58, 0.22, 0.12, PAL["pig_dark"])
        rect(d, ox, baseline, hx0 + 0.05, 0.85, 0.10, 0.08, PAL["pig_dark"])
        rect(d, ox, baseline, sx0 + 0.06, 0.70, 0.04, 0.05, PAL["eyes"])


def sheep(d, ox, baseline, pose, phase):
    W, H = 0.9, 1.3
    sw = 0.06 if phase == "A" else -0.06
    if pose == "FRONT":
        for sx in (-0.30, -0.10, 0.10, 0.30):
            rect(d, ox, baseline, sx - 0.07, 0, 0.14, 0.30, PAL["sheep_legs"])
        rect(d, ox, baseline, -0.50, 0.30, 1.0, 0.60, PAL["wool"])
        rect(d, ox, baseline, -0.50, 0.30, 1.0, 0.08, PAL["belly"])
        rect(d, ox, baseline, -0.20, 0.75, 0.40, 0.30, PAL["face"])
        rect(d, ox, baseline, -0.25, 1.00, 0.50, 0.18, PAL["wool"])
        for e in (-0.12, 0.08):
            rect(d, ox, baseline, e, 0.88, 0.04, 0.05, PAL["eyes"])
    elif pose == "BACK":
        for sx in (-0.30, 0.16):
            rect(d, ox, baseline, sx - 0.07, 0, 0.14, 0.30, PAL["sheep_legs"])
        rect(d, ox, baseline, -0.50, 0.30, 1.0, 0.60, PAL["wool"])
        rect(d, ox, baseline, -0.25, 1.00, 0.50, 0.18, PAL["wool"])
    else:
        sgn = 1 if pose == "SIDE-A" else -1
        rect(d, ox, baseline, -0.30 + sw * sgn - 0.07, 0, 0.14, 0.30,
             PAL["sheep_legs"])
        rect(d, ox, baseline, 0.16 - sw * sgn - 0.07, 0, 0.14, 0.30,
             PAL["sheep_legs"])
        rect(d, ox, baseline, -0.50, 0.30, 1.0, 0.60, PAL["wool"])
        rect(d, ox, baseline, -0.50, 0.30, 1.0, 0.08, PAL["belly"])
        hx0 = 0.10 if sgn > 0 else -0.50
        rect(d, ox, baseline, hx0, 0.75, 0.40, 0.30, PAL["face"])
        rect(d, ox, baseline, hx0 - 0.05, 1.00, 0.50, 0.18, PAL["wool"])
        ex0 = hx0 + 0.28 if sgn > 0 else hx0 + 0.08
        rect(d, ox, baseline, ex0, 0.88, 0.04, 0.05, PAL["eyes"])


def zombie(d, ox, baseline, pose, phase):
    bob = 1 if phase == "A" else -1
    if pose == "FRONT":
        rect(d, ox, baseline, -0.25, 0, 0.22, 0.55, PAL["pants"])
        rect(d, ox, baseline, 0.03, 0, 0.22, 0.55, PAL["pants"])
        rect(d, ox, baseline, -0.45, 0.55, 0.90, 0.55, PAL["shirt"])
        rect(d, ox, baseline, -0.63, 0.55 + bob * 0.02, 0.18, 0.55,
             PAL["arms"])
        rect(d, ox, baseline, 0.45, 0.55 - bob * 0.02, 0.18, 0.55, PAL["arms"])
        rect(d, ox, baseline, -0.275, 1.10, 0.55, 0.35, PAL["skin"])
        for e in (-0.16, 0.08):
            rect(d, ox, baseline, e, 1.24, 0.05, 0.05, PAL["zeyes"])
    elif pose == "BACK":
        rect(d, ox, baseline, -0.25, 0, 0.22, 0.55, PAL["pants"])
        rect(d, ox, baseline, 0.03, 0, 0.22, 0.55, PAL["pants"])
        rect(d, ox, baseline, -0.45, 0.55, 0.90, 0.55, PAL["shirt"])
        rect(d, ox, baseline, -0.45, 1.02, 0.90, 0.06, PAL["pants"])
        rect(d, ox, baseline, -0.275, 1.10, 0.55, 0.35, PAL["skin"])
    else:
        sgn = 1 if pose == "SIDE-A" else -1
        zsw = 0.13 if phase == "A" else -0.13
        rect(d, ox, baseline, -0.25 + zsw * sgn, 0, 0.22, 0.55, PAL["pants"])
        rect(d, ox, baseline, -0.25 - zsw * sgn, 0, 0.22, 0.55, PAL["pants"])
        rect(d, ox, baseline, -0.45, 0.55, 0.90, 0.55, PAL["shirt"])
        ax0 = 0.27 if sgn > 0 else -0.45
        rect(d, ox, baseline, ax0, 0.60 + bob * 0.02, 0.18, 0.50, PAL["arms"])
        hx0 = -0.10 if sgn > 0 else -0.45
        rect(d, ox, baseline, hx0, 1.10, 0.55, 0.35, PAL["skin"])
        ex0 = hx0 + 0.38 if sgn > 0 else hx0 + 0.10
        rect(d, ox, baseline, ex0, 1.24, 0.05, 0.05, PAL["zeyes"])


sw_ = 0.06

KINDS = [("PIG 0.9x0.9", pig), ("SHEEP 0.9x1.3", sheep),
         ("ZOMBIE 0.6x1.9", zombie)]
POSES = [("FRONT", "A"), ("SIDE-A", "A"), ("SIDE-B", "B"), ("BACK", "A")]

CELL_W, CELL_H = 150, 210
TOP = 40
img = Image.new("RGB", (CELL_W * 4 + 20, TOP + CELL_H * 3 + 20), BG)
d = ImageDraw.Draw(img)
d.text((10, 8), "MOB MODELS SPEC preview — 4x zoom, feet-anchored (1x read judges on device)",
       fill=FAINT)
for r, (kname, kfn) in enumerate(KINDS):
    y0 = TOP + r * CELL_H
    d.text((10, y0 + 4), kname, fill=WHITE)
    for c, (pname, phase) in enumerate(POSES):
        x0 = c * CELL_W + 10
        d.rectangle([x0, y0 + 18, x0 + CELL_W - 10, y0 + CELL_H - 4],
                    fill=PANEL)
        d.text((x0 + 4, y0 + 20), pname, fill=FAINT)
        ox = x0 + (CELL_W - 10) / 2
        baseline = y0 + CELL_H - 14
        kfn(d, ox, baseline, pname, phase)

img.save(OUT)
print("wrote", OUT)

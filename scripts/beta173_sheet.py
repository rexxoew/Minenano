#!/usr/bin/env python3
"""Compose one contact sheet PNG from a BETA173 A/B capture set.

Reads `build/beta173/{before,after,diff}/<scene>.ppm` and writes a single PNG
showing every scene as ANTES | DEPOIS | DIFF, with the per-scene difference
statistics taken from the JSON that `ppm_diff.py` writes beside the diff.

Pure standard library: no Pillow on this machine, and the project's own
`ppm_to_png.py` already parses P6/P7, so the only thing written here is a
minimal RGB8 PNG encoder and a tiny raster surface.

The labels use the game's own bitmap font (3x5 glyphs, 4 px advance, the table
in `src/renderer/voxel_renderer.c`), so the sheet is legible in the same
letterforms the device draws. That font has no accented characters, so labels
are unaccented by construction.

usage: beta173_sheet.py [--cols N] [--scale N] [--out PATH]
"""
from __future__ import annotations

import json
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ppm_to_png import load_image  # noqa: E402

# --- the game's 3x5 font -----------------------------------------------------
# glyphs[n] is five rows of three bits; bit 2 is the leftmost column.
GLYPHS = [
    (7, 5, 5, 5, 7), (2, 6, 2, 2, 7), (7, 1, 7, 4, 7), (7, 1, 7, 1, 7),
    (5, 5, 7, 1, 1), (7, 4, 7, 1, 7), (7, 4, 7, 5, 7), (7, 1, 1, 1, 1),
    (7, 5, 7, 5, 7), (7, 5, 7, 1, 7),
    (2, 5, 7, 5, 5), (6, 5, 6, 5, 6), (3, 4, 4, 4, 3), (6, 5, 5, 5, 6),
    (7, 4, 6, 4, 7), (7, 4, 6, 4, 4), (3, 4, 5, 5, 3), (5, 5, 7, 5, 5),
    (7, 2, 2, 2, 7), (1, 1, 1, 5, 2), (5, 5, 6, 5, 5), (4, 4, 4, 4, 7),
    (5, 7, 7, 5, 5), (5, 7, 7, 7, 5), (2, 5, 5, 5, 2), (6, 5, 6, 4, 4),
    (2, 5, 5, 7, 3), (6, 5, 6, 5, 5), (3, 4, 2, 1, 6), (7, 2, 2, 2, 2),
    (5, 5, 5, 5, 7), (5, 5, 5, 5, 2), (5, 5, 7, 7, 5), (5, 5, 2, 5, 5),
    (5, 5, 2, 2, 2), (7, 1, 2, 4, 7),
    (3, 2, 2, 2, 3), (6, 2, 2, 2, 6),   # [ ]
    (4, 2, 1, 2, 4), (1, 2, 4, 2, 1),   # > <
    (0, 0, 7, 0, 0), (0, 0, 0, 0, 2),   # - .
    (1, 1, 2, 4, 4), (0, 2, 7, 2, 0),   # / +
]
SPECIAL = {"[": 36, "]": 37, ">": 38, "<": 39, "-": 40, ".": 41, "/": 42,
           "+": 43}


def glyph_for(ch: str):
    if "0" <= ch <= "9":
        return GLYPHS[ord(ch) - ord("0")]
    if "A" <= ch <= "Z":
        return GLYPHS[10 + ord(ch) - ord("A")]
    if ch in SPECIAL:
        return GLYPHS[SPECIAL[ch]]
    return None


def text_width(text: str, scale: int) -> int:
    return len(text) * 4 * scale


# --- a tiny RGB surface ------------------------------------------------------
class Surface:
    def __init__(self, width: int, height: int, background: tuple[int, int, int]):
        self.width = width
        self.height = height
        self.px = bytearray(bytes(background) * (width * height))

    def fill(self, x, y, w, h, color):
        if w <= 0 or h <= 0:
            return
        x0 = max(0, x)
        y0 = max(0, y)
        x1 = min(self.width, x + w)
        y1 = min(self.height, y + h)
        if x0 >= x1 or y0 >= y1:
            return
        row = bytes(color) * (x1 - x0)
        for yy in range(y0, y1):
            off = (yy * self.width + x0) * 3
            self.px[off:off + len(row)] = row

    def blit(self, x, y, w, h, rgb: bytes):
        """Copy an RGB byte string, clipped."""
        for yy in range(h):
            ty = y + yy
            if ty < 0 or ty >= self.height:
                continue
            sx0 = 0 if x >= 0 else -x
            dx0 = x + sx0
            count = min(w - sx0, self.width - dx0)
            if count <= 0:
                continue
            src = (yy * w + sx0) * 3
            dst = (ty * self.width + dx0) * 3
            self.px[dst:dst + count * 3] = rgb[src:src + count * 3]

    def text(self, x, y, s, color, scale):
        cursor = x
        for ch in s.upper():
            g = glyph_for(ch)
            if g:
                for row in range(5):
                    for col in range(3):
                        if g[row] & (1 << (2 - col)):
                            self.fill(cursor + col * scale, y + row * scale,
                                      scale, scale, color)
            cursor += 4 * scale

    def text_centered(self, cx, y, s, color, scale):
        self.text(cx - text_width(s, scale) // 2, y, s, color, scale)


def write_png(path: Path, width: int, height: int, rgb: bytes) -> None:
    raw = bytearray()
    stride = width * 3
    for y in range(height):
        raw.append(0)                       # filter type 0
        raw += rgb[y * stride:(y + 1) * stride]

    def chunk(kind: bytes, data: bytes) -> bytes:
        return (struct.pack(">I", len(data)) + kind + data +
                struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
        chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def read_rgb(path: Path):
    width, height, depth, pixels = load_image(path.read_bytes())
    if depth == 3:
        return width, height, pixels
    out = bytearray(width * height * 3)
    for i in range(width * height):
        out[i * 3:i * 3 + 3] = pixels[i * 4:i * 4 + 3]
    return width, height, bytes(out)


def read_diff_on_grey(path: Path, grey=(0x3a, 0x40, 0x48),
                      hot=(0xff, 0x38, 0x38)):
    """Render a ppm_diff heat map (black = unchanged, red = changed) as a red
    wash over a mid grey.

    The raw heat map is black where nothing moved, which on a dark sheet is
    indistinguishable from a tile that failed to load. Mapping "unchanged" to a
    grey makes the tile read as a picture and keeps "no change" legible as a
    fact rather than as an absence. The heat map is P6, so the red channel is
    the level `ppm_diff.py` wrote.
    """
    width, height, depth, pixels = load_image(path.read_bytes())
    out = bytearray(width * height * 3)
    for i in range(width * height):
        level = pixels[i * depth]
        if level == 0:
            out[i * 3:i * 3 + 3] = bytes(grey)
            continue
        t = min(255, level) / 255.0
        out[i * 3] = int(grey[0] + (hot[0] - grey[0]) * t)
        out[i * 3 + 1] = int(grey[1] + (hot[1] - grey[1]) * t)
        out[i * 3 + 2] = int(grey[2] + (hot[2] - grey[2]) * t)
    return width, height, bytes(out)


def main() -> int:
    args = sys.argv[1:]
    cols = 2
    scale = 2
    out = Path("build/beta173/beta173-lighting-pass1-sheet.png")
    title = "BETA 1.7.3 - ANTES / DEPOIS / DIFF"
    subtitle = ""
    root = Path("build/beta173")
    i = 0
    while i < len(args):
        if args[i] == "--cols" and i + 1 < len(args):
            cols = max(1, int(args[i + 1])); i += 2
        elif args[i] == "--scale" and i + 1 < len(args):
            scale = max(1, int(args[i + 1])); i += 2
        elif args[i] == "--out" and i + 1 < len(args):
            out = Path(args[i + 1]); i += 2
        elif args[i] == "--root" and i + 1 < len(args):
            root = Path(args[i + 1]); i += 2
        elif args[i] == "--title" and i + 1 < len(args):
            title = args[i + 1]; i += 2
        elif args[i] == "--subtitle" and i + 1 < len(args):
            subtitle = args[i + 1]; i += 2
        else:
            print(__doc__); return 2

    names = sorted(p.stem for p in (root / "before").glob("*.ppm"))
    if not names:
        print("no captures under %s/before" % root, file=sys.stderr)
        return 1

    # Tile geometry.
    tile = 240
    tgap = 6
    block_w = 3 * tile + 2 * tgap
    label_h = 5 * scale + 6
    caption_h = 5 * scale + 4
    block_h = label_h + tile + caption_h
    colgap = 24
    margin = 16
    title_h = 5 * scale * 2 + 30
    if subtitle:
        title_h += 10

    rows = (len(names) + cols - 1) // cols
    width = margin * 2 + cols * block_w + (cols - 1) * colgap
    height = margin * 2 + title_h + rows * block_h + (rows - 1) * 18

    BG = (0x20, 0x24, 0x29)
    BORDER = (0x6b, 0x76, 0x84)
    TEXT = (0xe8, 0xe4, 0xd8)
    MUTED = (0x9a, 0xa6, 0xb2)
    ACCENT = (0xff, 0xd8, 0x75)

    surf = Surface(width, height, BG)

    title = "BETA 1.7.3 - PASSE 1 DE ILUMINACAO - ANTES / DEPOIS / DIFF"
    surf.text_centered(width // 2, margin, title, TEXT, scale)
    y = margin + 5 * scale + 8
    if subtitle:
        surf.text_centered(width // 2, y, subtitle, MUTED, 1)
        y += 10
    legend = ("DIFF: CINZA = SEM MUDANCA   VERMELHO = PIXEL MUDADO X8   "
              "PX/MAX = PIXELS DIFERENTES E DELTA MAXIMO")
    surf.text_centered(width // 2, y, legend, MUTED, 1)

    stats_cache = {}
    for name in names:
        jpath = root / "diff" / f"{name}.json"
        if jpath.exists():
            stats_cache[name] = json.loads(jpath.read_text(encoding="utf-8"))

    for idx, name in enumerate(names):
        row = idx // cols
        col = idx % cols
        bx = margin + col * (block_w + colgap)
        by = margin + title_h + row * (block_h + 18)

        stats = stats_cache.get(name)
        label = name.upper().replace("_", "-")
        surf.text(bx, by, label, TEXT, scale)
        if stats:
            info = "%dPX MAX%d" % (stats["pixels_diff"], stats["max_delta"])
            surf.text(bx + block_w - text_width(info, scale), by, info,
                      ACCENT if stats["pixels_diff"] else MUTED, scale)

        ty = by + label_h
        for k, (sub_dir, caption, is_diff) in enumerate(
                (("before", "ANTES", False), ("after", "DEPOIS", False),
                 ("diff", "DIFF", True))):
            if is_diff:
                # ppm_diff.py writes `<scene>-diff.ppm` beside `<scene>.json`.
                path = root / sub_dir / f"{name}-diff.ppm"
            else:
                path = root / sub_dir / f"{name}.ppm"
            tx = bx + k * (tile + tgap)
            if not path.exists():
                surf.fill(tx, ty, tile, tile, (0x2c, 0x31, 0x38))
                surf.text_centered(tx + tile // 2, ty + tile // 2,
                                   "SEM DIFF", MUTED, 1)
                surf.text_centered(tx + tile // 2, ty + tile + 4, caption,
                                   MUTED, scale)
                continue
            if is_diff:
                w, h, rgb = read_diff_on_grey(path)
            else:
                w, h, rgb = read_rgb(path)
            if w != tile or h != tile:
                print("warning: %s is %dx%d, not %dx%d" % (path, w, h, tile, tile),
                      file=sys.stderr)
            surf.fill(tx - 1, ty - 1, w + 2, h + 2, BORDER)
            surf.blit(tx, ty, w, h, rgb)
            surf.text_centered(tx + tile // 2, ty + tile + 4, caption, MUTED,
                               scale)

    out.parent.mkdir(parents=True, exist_ok=True)
    write_png(out, width, height, bytes(surf.px))
    print("%s  %dx%d  %d scenes, %d cols" % (out, width, height, len(names), cols))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

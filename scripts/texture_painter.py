"""Minecraft-style block painters for the procedural atlas.

Every tile here is drawn from deterministic arithmetic, like the rest of
generate_texture_atlas.py: no external art, no sampling of any game's assets.
What this module adds is *style*: the classic 16x16 look is a small palette
per material (4-6 tones), per-pixel noise grouped into clumps, hard dark
outlines where one object meets another (a cobble stone, a plank seam, an ore
nugget) and a lit top-left edge on every raised shape. These painters follow
those rules so the blocks read as the familiar materials at a glance.

paint(tile, x, y) returns an (r, g, b) tuple, or None when this module does
not own the tile (the original generator then draws it). Only opaque tiles are
owned here: cutouts, the crack stages, the grass fringe mask and the tool
sprites keep their original painters and alpha rules.
"""
from __future__ import annotations


def _hash(x: int, y: int, salt: int) -> int:
    """32-bit integer hash, stable across Python versions."""
    h = (x * 374761393 + y * 668265263 + salt * 2147483647) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return (h ^ (h >> 16)) & 0xFFFFFFFF


def _rand(x: int, y: int, salt: int) -> float:
    return _hash(x, y, salt) / 4294967296.0


def _clump(x: int, y: int, salt: int, size: int = 2) -> float:
    """Noise that varies in size x size blocks with a little per-pixel jitter,
    wrapped at 16 so a tile repeats without a seam."""
    return _rand((x // size) % 16, (y // size) % 16, salt) * 0.7 + \
        _rand(x % 16, y % 16, salt + 7) * 0.3


def _pick(palette, t: float):
    i = int(t * len(palette))
    return palette[min(len(palette) - 1, max(0, i))]


def _mix(a, b, t: float):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def _add(c, d: int):
    return tuple(max(0, min(255, v + d)) for v in c)


# --------------------------------------------------------------------------
# Natural ground
# --------------------------------------------------------------------------

STONE = [(104, 104, 104), (116, 116, 116), (125, 125, 125), (125, 125, 125),
         (134, 134, 134), (143, 143, 143)]


def stone(x: int, y: int, salt: int = 3):
    # Mid grey with irregular dark patches (2-3 px blobs that run a little
    # sideways) and scattered light flecks: the classic rock reads as one
    # material with visible grain, not as flat concrete or a checkerboard.
    c = _pick(STONE, _rand(x, y, salt))
    blob = _rand((x + (y // 2) % 2) // 3 % 16, y // 2 % 16, salt + 11)
    if blob < 0.16:
        c = (98, 98, 98) if _rand(x, y, salt + 12) < 0.6 else (110, 110, 110)
    elif blob > 0.9 and _rand(x, y, salt + 13) < 0.6:
        c = (150, 150, 150)
    return c


DIRT = [(96, 67, 46), (114, 80, 55), (134, 96, 67), (134, 96, 67),
        (150, 108, 76), (121, 85, 58)]


def dirt(x: int, y: int):
    c = _pick(DIRT, _rand(x, y, 2))
    # Small grey pebbles, 1-2 px.
    if _rand(x // 2, y // 2, 92) < 0.06 and _rand(x, y, 93) < 0.7:
        c = (118, 108, 98) if _rand(x, y, 94) < 0.5 else (98, 88, 80)
    return c


def sand(x: int, y: int):
    pal = [(212, 199, 150), (219, 207, 163), (219, 207, 163),
           (226, 214, 171), (230, 220, 180)]
    c = _pick(pal, _rand(x, y, 8))
    if _rand(x, y, 81) < 0.04:
        c = (196, 182, 136)
    return c


def gravel(x: int, y: int):
    # Loose pebbles: many small irregular stones (Voronoi cells), each of
    # its own grey or brown tone, dark gaps between them and a lit pixel on
    # each stone's upper-left.
    d1, d2, tag = _nearest(x + 0.5, y + 0.5, _GRAVEL)
    edge = (d2 ** 0.5) - (d1 ** 0.5)
    tones = [(136, 126, 122), (112, 106, 104), (150, 144, 140),
             (126, 112, 100), (98, 94, 94), (162, 152, 144), (120, 120, 118)]
    base = tones[tag % len(tones)]
    if edge < 0.7:
        return (78, 72, 70)
    n1 = _nearest(x - 0.5, y - 0.5, _GRAVEL)[2]
    if n1 != tag:
        return _add(base, 18)
    return _add(base, int(_rand(x, y, 161) * 12) - 6)


def bedrock(x: int, y: int):
    # High-contrast blotches of near-black and mid grey.
    t = _clump(x, y, 99, 2)
    pal = [(28, 28, 28), (52, 52, 52), (78, 78, 78), (104, 104, 104),
           (130, 130, 130)]
    return _pick(pal, t * t * 1.15 if t < 0.9 else t)


def clay(x: int, y: int):
    pal = [(150, 156, 170), (158, 164, 177), (164, 170, 182), (170, 176, 188)]
    return _pick(pal, _clump(x, y, 82, 2))


def snow(x: int, y: int):
    pal = [(236, 244, 244), (242, 250, 250), (250, 254, 254), (228, 238, 240)]
    return _pick(pal, _rand(x, y, 80))


def ice(x: int, y: int):
    pal = [(118, 160, 232), (128, 170, 240), (138, 180, 246), (150, 190, 250)]
    c = _pick(pal, _clump(x, y, 79, 2))
    if (x + y) % 9 == 0 or (x - y) % 13 == 0:
        c = _add(c, 24)
    return c


# --------------------------------------------------------------------------
# Built stone
# --------------------------------------------------------------------------

def _cells(salt: int):
    """Voronoi seeds for the cobble stones: 9 seeds in a jittered 3x3 grid,
    tiled so the pattern wraps."""
    seeds = []
    for gy in range(3):
        for gx in range(3):
            sx = gx * 16 / 3 + 1 + _rand(gx, gy, salt) * 3.4
            sy = gy * 16 / 3 + 1 + _rand(gx, gy, salt + 1) * 3.4
            seeds.append((sx, sy, _hash(gx, gy, salt + 2)))
    return seeds


_COBBLE = _cells(10)


def _small_cells(salt: int, grid: int):
    seeds = []
    step = 16 / grid
    for gy in range(grid):
        for gx in range(grid):
            sx = gx * step + _rand(gx, gy, salt) * step
            sy = gy * step + _rand(gx, gy, salt + 1) * step
            seeds.append((sx, sy, _hash(gx, gy, salt + 2)))
    return seeds


_GRAVEL = _small_cells(16, 5)


def _nearest(x: float, y: float, seeds):
    best = d1 = d2 = 1e9
    tag = 0
    for sx, sy, h in seeds:
        for ox in (-16, 0, 16):
            for oy in (-16, 0, 16):
                dx, dy = x - (sx + ox), y - (sy + oy)
                d = dx * dx + dy * dy
                if d < d1:
                    d2, d1, tag = d1, d, h
                elif d < d2:
                    d2 = d
    return d1, d2, tag


def cobble(x: int, y: int, moss: bool = False):
    d1, d2, tag = _nearest(x + 0.5, y + 0.5, _COBBLE)
    edge = (d2 ** 0.5) - (d1 ** 0.5)
    tones = [(122, 122, 122), (134, 134, 134), (108, 108, 108), (146, 146, 146)]
    base = tones[tag % len(tones)]
    if edge < 1.0:
        c = (64, 64, 64)                      # mortar / outline
    elif edge < 1.8:
        # Rim: lit on the upper-left of each stone, shaded lower-right.
        n1 = _nearest(x - 0.5, y - 0.5, _COBBLE)[2]
        c = _add(base, 22) if n1 == tag else _add(base, -22)
    else:
        c = _add(base, int(_rand(x, y, 101) * 14) - 7)
    if moss and _clump(x, y, 48, 2) > 0.62 and edge >= 1.0:
        c = _mix(c, (74, 112, 58), 0.75)
    return c


def bricks(x: int, y: int, brick=(150, 74, 58), mortar=(172, 162, 150)):
    row = y // 4
    ly = y % 4
    offset = 0 if row % 2 == 0 else 4
    lx = (x + offset) % 8
    if ly == 3 or lx == 7:
        return _add(mortar, int(_rand(x, y, 451) * 10) - 5)
    c = _add(brick, int(_rand((x + offset) // 8, row, 452) * 20) - 10)
    if ly == 0:
        c = _add(c, 16)
    elif ly == 2:
        c = _add(c, -12)
    return _add(c, int(_rand(x, y, 453) * 10) - 5)


def obsidian(x: int, y: int):
    pal = [(16, 12, 26), (22, 18, 34), (30, 24, 46), (40, 30, 60)]
    c = _pick(pal, _clump(x, y, 49, 2))
    if _rand(x, y, 491) < 0.05:
        c = (82, 62, 120)
    return c


def sandstone_side(x: int, y: int):
    pal = [(214, 202, 152), (220, 208, 160), (226, 214, 168)]
    c = _pick(pal, _rand(x, y, 24))
    if y <= 2:
        c = _add(c, 6)
    if y in (3, 12):
        c = (192, 178, 128)
    if y >= 13:
        c = _add(c, -10)
    return c


def sandstone_top(x: int, y: int):
    pal = [(216, 204, 156), (222, 210, 162), (228, 216, 168)]
    return _pick(pal, _rand(x, y, 97))


def sandstone_bottom(x: int, y: int):
    pal = [(206, 192, 142), (214, 200, 150), (198, 184, 136)]
    c = _pick(pal, _clump(x, y, 98, 2))
    if _rand(x, y, 981) < 0.05:
        c = (182, 166, 120)
    return c


# --------------------------------------------------------------------------
# Wood
# --------------------------------------------------------------------------

def log_side(x: int, y: int, light=(124, 98, 60), mid=(102, 81, 50),
             dark=(76, 60, 36), salt: int = 4):
    # Vertical bark furrows: each column has a tone, broken into irregular
    # runs so the stripes are not ruler-straight.
    col_tone = _hash(x, 0, salt) % 3
    run = (y + _hash(x, 1, salt) % 5) // 4
    if _rand(x, run, salt + 1) < 0.22:
        col_tone = (col_tone + 1) % 3
    c = (dark, mid, light)[col_tone]
    return _add(c, int(_rand(x, y, salt + 2) * 8) - 4)


def log_top(x: int, y: int, bark=(102, 81, 50), wood=(176, 142, 88),
            ring=(150, 118, 70)):
    if x in (0, 15) or y in (0, 15):
        return _add(bark, int(_rand(x, y, 51) * 10) - 5)
    # Square-ish growth rings, as the classic log end grain is drawn.
    d = max(abs(x - 7.5), abs(y - 7.5))
    r = int(d)
    if r % 2 == 0 and r > 0:
        c = ring
    else:
        c = wood
    if r == 0:
        c = _add(ring, -10)
    return _add(c, int(_rand(x, y, 52) * 8) - 4)


PLANK = (157, 128, 79)


def planks(x: int, y: int, base=PLANK, salt: int = 7):
    board = y // 4
    ly = y % 4
    # Seam between boards, and a butt joint per board at a staggered column.
    if ly == 3:
        return _add(base, -48)
    joint = (board * 5 + 3) % 16
    if x == joint:
        return _add(base, -40)
    tone = _hash(board, 0, salt) % 3 * 6 - 6
    c = _add(base, tone)
    # Grain: short horizontal streaks.
    if _rand(x // 3, y, salt + 1) < 0.25:
        c = _add(c, -14)
    elif _rand(x // 2, y, salt + 2) < 0.12:
        c = _add(c, 10)
    if ly == 0:
        c = _add(c, 8)
    return c


def bookshelf(x: int, y: int):
    if y <= 1 or y >= 14:
        return planks(x, y)
    if y in (7, 8):
        return planks(x, y + 2)
    # Book spines between the shelves.
    spine = x // 2
    colors = [(122, 34, 34), (40, 70, 130), (64, 110, 50), (150, 120, 60),
              (110, 50, 110), (60, 60, 60), (160, 80, 40), (90, 40, 30)]
    shelf = 0 if y < 7 else 1
    c = colors[_hash(spine, shelf, 47) % len(colors)]
    if x % 2 == 1:
        c = _add(c, -26)
    top = 2 if shelf == 0 else 9
    if y == top + _hash(spine, shelf, 471) % 2:
        return (40, 30, 20)
    if y == top + 2:
        c = _add(c, 30)                  # label band
    return c


def crafting_top(x: int, y: int):
    if x in (0, 15) or y in (0, 15):
        return (98, 72, 40)
    c = planks(x, y, base=(176, 138, 88), salt=99)
    if x in (5, 10) or y in (5, 10):
        c = (90, 66, 38)
    return c


def crafting_side(x: int, y: int):
    if y <= 2:
        return crafting_top(x, y + 2) if y > 0 else (98, 72, 40)
    c = planks(x, y, base=(150, 112, 66), salt=100)
    # A saw (left) and a hammer (right) hung on the side.
    if 4 <= y <= 12 and x in (3, 4) and y < 12:
        c = (180, 180, 186) if x == 3 else (140, 140, 146)
    if y == 12 and x in (2, 3, 4, 5):
        c = (96, 64, 34)
    if 10 <= x <= 12 and 5 <= y <= 12:
        if y <= 6:
            c = (120, 120, 126)
        elif x == 11:
            c = (110, 74, 40)
    return c


def chest_side(x: int, y: int):
    if x in (0, 15) or y in (0, 15):
        return (66, 44, 20)
    if y == 5:
        return (66, 44, 20)
    c = planks(x, y, base=(160, 112, 56), salt=54)
    if 6 <= x <= 9 and 4 <= y <= 7:
        c = (196, 196, 204) if (x, y) not in ((6, 7), (9, 7)) else (90, 90, 96)
    return c


# --------------------------------------------------------------------------
# Ores and mineral blocks
# --------------------------------------------------------------------------

def _ore_nugget(x: int, y: int, salt: int):
    """1 inside a nugget, 2 on its lit pixel, 3 on its shadow, 0 outside.
    Seven clusters of 3-6 pixels, placed by hash and kept off the border."""
    for k in range(7):
        cx = 2 + _hash(k, 0, salt) % 12
        cy = 2 + _hash(k, 1, salt) % 12
        shape = _hash(k, 2, salt)
        cells = [(0, 0), (1, 0), (0, 1)]
        if shape & 1:
            cells.append((1, 1))
        if shape & 2:
            cells.append((-1, 0))
        if shape & 4:
            cells.append((0, -1))
        for i, (ox, oy) in enumerate(cells):
            if (cx + ox, cy + oy) == (x, y):
                if i == 0:
                    return 2
                if (ox, oy) in ((1, 1), (1, 0)) and shape & 8:
                    return 3
                return 1
    return 0


def ore(x: int, y: int, light, mid, dark, salt: int):
    k = _ore_nugget(x, y, salt)
    if k == 0:
        return stone(x, y, salt + 300)
    return (mid, light, dark)[k - 1]


def metal_block(x: int, y: int, light, mid, dark, salt: int):
    # Bevelled plate: lit top-left rim, dark bottom-right, faint brushed
    # interior with a diagonal shine.
    if x == 0 or y == 0:
        return light
    if x == 15 or y == 15:
        return dark
    if x == 1 or y == 1:
        return _mix(light, mid, 0.5)
    if x == 14 or y == 14:
        return _mix(mid, dark, 0.5)
    c = _add(mid, int(_rand(x, y, salt) * 10) - 5)
    if 2 <= (x + y) % 11 <= 3 and x + y < 22:
        c = _mix(c, light, 0.6)
    return c


def gem_block(x: int, y: int, light, mid, dark, salt: int):
    # Faceted: a lattice of light/dark diagonals over the bevel.
    if x in (0, 15) or y in (0, 15):
        return dark
    d = (x + y) % 6
    e = (x - y) % 6
    if d == 0 or e == 0:
        return light
    if d == 3 or e == 3:
        return _mix(mid, dark, 0.5)
    return _add(mid, int(_rand(x, y, salt) * 10) - 5)


def lapis_block(x: int, y: int):
    pal = [(28, 58, 150), (36, 70, 170), (44, 82, 188), (24, 50, 132)]
    if x in (0, 15) or y in (0, 15):
        return (22, 40, 110)
    c = _pick(pal, _clump(x, y, 22, 2))
    if _rand(x, y, 221) < 0.06:
        c = (210, 200, 120)          # flecks of pyrite
    return c


def wool(x: int, y: int, base=(222, 222, 222)):
    # Fibrous: short curls of light and shade.
    t = _clump(x, y, 35, 2)
    c = _add(base, int(t * 24) - 12)
    if (x + 2 * y) % 5 == 0 and _rand(x, y, 351) < 0.5:
        c = _add(c, -18)
    return c


def netherrack(x: int, y: int):
    pal = [(98, 38, 38), (112, 46, 46), (126, 52, 52), (88, 32, 34),
           (140, 64, 60)]
    return _pick(pal, _clump(x, y, 87, 2))


def soul_sand(x: int, y: int):
    pal = [(78, 58, 46), (88, 66, 52), (98, 74, 58), (70, 52, 42)]
    c = _pick(pal, _rand(x, y, 88))
    # Faint faces in the sand: two dark eye dots and a mouth per cell.
    lx, ly = x % 8, y % 8
    if (lx, ly) in ((2, 2), (5, 2)) or (ly == 5 and 2 <= lx <= 5):
        c = (52, 38, 30)
    return c


def glowstone(x: int, y: int):
    pal = [(150, 112, 56), (196, 150, 76), (232, 196, 110), (252, 232, 160)]
    t = _clump(x, y, 89, 2)
    if (x % 4 == 0 or y % 4 == 0) and _rand(x, y, 891) < 0.5:
        t *= 0.4
    return _pick(pal, t)


def tnt_side(x: int, y: int):
    if 5 <= y <= 10:
        c = (232, 232, 224)
        # "TNT" in a tiny 3x5 hand of pixels.
        letters = {
            'T': ["###", ".#.", ".#.", ".#.", ".#."],
            'N': ["#.#", "###", "###", "#.#", "#.#"],
        }
        word = "TNT"
        for i, ch in enumerate(word):
            gx = 2 + i * 4
            if gx <= x < gx + 3 and 6 <= y <= 10:
                if letters[ch][y - 6][x - gx] == '#':
                    return (24, 24, 24)
        if y in (5, 10):
            return (200, 200, 190)
        return c
    stripe = (x // 2) % 2
    c = (188, 44, 34) if stripe else (160, 30, 24)
    return _add(c, int(_rand(x, y, 46) * 10) - 5)


def pumpkin_side(x: int, y: int):
    rib = x % 5 in (0,)
    c = (210, 120, 24) if not rib else (168, 88, 14)
    if y in (0, 15):
        c = _add(c, -20)
    return _add(c, int(_rand(x, y, 86) * 10) - 5)


def furnace_side(x: int, y: int):
    if y <= 1:
        return stone(x, y, 61)
    c = stone(x, y, 62)
    return _add(c, -10) if y >= 14 else c


def furnace_front(x: int, y: int, lit: bool):
    c = cobble(x, y)
    if 4 <= x <= 11 and 6 <= y <= 12:
        if x in (4, 11) or y in (6, 12):
            return (52, 52, 52)
        if lit:
            if y >= 10:
                return (255, 168, 40) if (x + y) % 2 else (240, 110, 20)
            return (90, 40, 20) if y == 9 else (30, 26, 24)
        return (22, 22, 22)
    return c


def furnace_top(x: int, y: int):
    c = stone(x, y, 101)
    if x in (0, 15) or y in (0, 15):
        c = _add(c, -18)
    return c


def jukebox(x: int, y: int):
    if x in (0, 15) or y in (0, 15):
        return (70, 48, 30)
    c = planks(x, y, base=(132, 92, 60), salt=84)
    if 5 <= x <= 10 and 5 <= y <= 10:
        c = (44, 30, 22)
    return c


def note_block(x: int, y: int):
    if x in (0, 15) or y in (0, 15):
        return (70, 48, 30)
    c = planks(x, y, base=(124, 84, 54), salt=25)
    # A note glyph burned into the panel.
    if (x == 9 and 4 <= y <= 10) or (y == 4 and 9 <= x <= 11) or \
       (6 <= x <= 8 and 9 <= y <= 11):
        c = (36, 24, 16)
    return c


def sponge(x: int, y: int):
    pal = [(196, 192, 76), (208, 204, 86), (184, 180, 66)]
    c = _pick(pal, _rand(x, y, 19))
    if _rand(x // 2, y // 2, 191) < 0.2:
        c = (150, 146, 48)
    return c


def spawner(x: int, y: int):
    if x % 4 == 0 or y % 4 == 0:
        return (40, 46, 56) if (x + y) % 3 else (68, 76, 90)
    return (14, 18, 24)


# --------------------------------------------------------------------------
# Dispatch
# --------------------------------------------------------------------------

def paint(tile: int, x: int, y: int):
    if tile == 2:
        return dirt(x, y)
    if tile == 3:
        return stone(x, y)
    if tile == 4:
        return log_side(x, y)
    if tile == 5:
        return log_top(x, y)
    if tile == 7:
        return planks(x, y)
    if tile == 8:
        return sand(x, y)
    if tile == 10:
        return cobble(x, y)
    if tile == 11:
        return ore(x, y, (70, 70, 70), (36, 36, 36), (20, 20, 20), 11)
    if tile == 16:
        return gravel(x, y)
    if tile == 17:
        return ore(x, y, (255, 236, 120), (232, 196, 60), (170, 130, 30), 17)
    if tile == 18:
        return ore(x, y, (236, 200, 172), (210, 168, 136), (160, 120, 96), 18)
    if tile == 19:
        return sponge(x, y)
    if tile == 21:
        return ore(x, y, (90, 120, 230), (36, 68, 180), (20, 40, 120), 21)
    if tile == 22:
        return lapis_block(x, y)
    if tile == 24:
        return sandstone_side(x, y)
    if tile == 25:
        return note_block(x, y)
    if tile == 35:
        return wool(x, y)
    if tile == 36:                      # bedrock (the moving block is never drawn)
        return bedrock(x, y)
    if tile == 41:
        return metal_block(x, y, (255, 250, 150), (240, 200, 60), (180, 130, 30), 41)
    if tile == 42:
        return metal_block(x, y, (250, 250, 250), (214, 214, 214), (150, 150, 150), 42)
    if tile == 45:
        return bricks(x, y)
    if tile == 46:
        return tnt_side(x, y)
    if tile == 47:
        return bookshelf(x, y)
    if tile == 48:
        return cobble(x, y, moss=True)
    if tile == 49:
        return obsidian(x, y)
    if tile == 52:
        return spawner(x, y)
    if tile == 54:
        return chest_side(x, y)
    if tile == 56:
        return ore(x, y, (200, 255, 250), (92, 222, 220), (40, 150, 150), 56)
    if tile == 57:
        return gem_block(x, y, (200, 255, 250), (100, 220, 216), (40, 140, 140), 57)
    if tile == 73:
        return ore(x, y, (255, 90, 90), (200, 20, 20), (120, 10, 10), 73)
    if tile == 74:
        return ore(x, y, (255, 160, 150), (255, 60, 50), (180, 20, 20), 73)
    if tile == 79:
        return ice(x, y)
    if tile == 80:
        return snow(x, y)
    if tile == 82:
        return clay(x, y)
    if tile == 84:
        return jukebox(x, y)
    if tile == 87:
        return netherrack(x, y)
    if tile == 88:
        return soul_sand(x, y)
    if tile == 89:
        return glowstone(x, y)
    if tile == 97:
        return sandstone_top(x, y)
    if tile == 98:
        return sandstone_bottom(x, y)
    if tile == 99:
        return crafting_top(x, y)
    if tile == 100:
        return crafting_side(x, y)
    if tile == 101:
        return furnace_top(x, y)
    if tile in (102, 104):
        return furnace_side(x, y)
    if tile == 103:
        return furnace_front(x, y, False)
    if tile == 105:
        return furnace_front(x, y, True)
    if tile == 107:
        return pumpkin_side(x, y)
    if tile == 110:                     # birch bark: white with black flecks
        c = (216, 214, 206) if _rand(x, y, 110) > 0.1 else (190, 188, 180)
        if _rand(x // 3, y, 1101) < 0.12:
            c = (40, 40, 36)
        return c
    if tile == 111:
        return log_top(x, y, bark=(210, 208, 200), wood=(206, 180, 120),
                       ring=(180, 154, 98))
    if tile == 122:
        return log_side(x, y, light=(90, 66, 40), mid=(70, 50, 30),
                        dark=(50, 36, 22), salt=122)
    if tile == 123:
        return log_top(x, y, bark=(70, 50, 30), wood=(150, 112, 66),
                       ring=(122, 90, 52))
    return None

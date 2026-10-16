#!/usr/bin/env python3
"""Generate a tiny, original 16x16-tile voxel texture atlas as binary PAM (P7).

Output is RGB_ALPHA so leaves, glass and plants can use a cutout pass. Crack
stages for progressive mining live in tiles 112..121, and tile 126 is the grass
fringe mask: the renderer reads its alpha to know which texels of a grass block's
side face wear the biome tint, the way the era's dirt-and-overhang side did.

Every tile is drawn from the small deterministic helpers below: no external art
and no sampling of any existing game's assets. The grass and soil set (tiles 0,
1, 2 and the mask) is written to match the *look* of the era: a fine, low
contrast mottle on top, and a side that is ordinary dirt wearing a ragged two to
four pixel grass overhang.

The grass and foliage tiles are neutral detail layers — grey, not green —
because that is what the era's were: the game multiplied them by a per-biome
colour from its colormap, so the biome decided the hue and the texture only
decided the mottle. The renderer does the same multiply (tint_neutral in
src/renderer/voxel_renderer.c), and the colormap those multiplies land on is the
era's own, in worldgen_grass_tint / worldgen_leaf_tint. Soil, sand, stone and
the plants that the era never tinted keep their absolute colours here.
"""
from __future__ import annotations

import math
from pathlib import Path

import texture_painter

TILE = 16
# Keep existing tiles 0..96 in place. Row 14 holds face variants; row 15 holds
# ten mining crack stages (112..121).
COLS = 8
ROWS = 16

FACE_TILES = {
    97: "sandstone_top", 98: "sandstone_bottom",
    99: "crafting_top", 100: "crafting_side",
    101: "furnace_top", 102: "furnace_side", 103: "furnace_front",
    104: "lit_furnace_side", 105: "lit_furnace_front",
    106: "pumpkin_top", 107: "pumpkin_side",
    108: "jack_o_lantern_front", 109: "dispenser_front",
}

# Original internal IDs 0..11 have dedicated legacy tiles above. New internal
# IDs 12..96 each get one original procedural texture, in enum order.
NEW_BLOCK_COLORS = {
    12: (64, 150, 54),    # sapling
    13: (44, 100, 194),   # flowing water
    14: (228, 82, 30),    # flowing lava
    15: (238, 105, 38),   # stationary lava
    16: (139, 132, 118),  # gravel
    17: (250, 208, 66),   # gold ore
    18: (216, 171, 137),  # iron ore
    19: (194, 191, 112),  # sponge
    20: (143, 203, 212),  # glass
    21: (52, 74, 168),    # lapis ore
    22: (40, 69, 174),    # lapis block
    23: (105, 105, 105),  # dispenser
    24: (190, 169, 126),  # sandstone
    25: (135, 94, 59),    # note block
    26: (158, 61, 61),    # bed
    27: (111, 91, 70),    # powered rail
    28: (126, 101, 68),   # detector rail
    29: (103, 111, 117),  # sticky piston
    30: (126, 132, 119),  # cobweb
    31: (92, 151, 63),    # tall grass
    32: (150, 119, 70),   # dead bush
    33: (130, 122, 108),  # piston
    34: (158, 143, 116),  # piston head (technical)
    35: (221, 214, 193),  # wool
    36: (130, 122, 108),  # moving block (technical)
    37: (235, 188, 48),   # dandelion
    38: (195, 54, 50),    # rose
    39: (119, 84, 55),    # brown mushroom
    40: (194, 55, 49),    # red mushroom
    41: (207, 166, 45),   # gold block
    42: (188, 190, 193),  # iron block
    43: (141, 137, 132),  # double slab
    44: (160, 155, 145),  # slab
    45: (151, 86, 64),    # bricks
    46: (176, 55, 42),    # TNT
    47: (145, 93, 52),    # bookshelf
    48: (94, 116, 82),    # mossy cobblestone
    49: (54, 47, 83),     # obsidian
    50: (214, 166, 64),   # torch
    51: (233, 87, 32),    # fire
    52: (78, 75, 72),     # monster spawner
    53: (153, 112, 70),   # wood stairs
    54: (126, 81, 48),    # chest
    55: (161, 38, 42),    # redstone wire
    56: (92, 222, 232),   # diamond ore
    57: (65, 197, 207),   # diamond block
    58: (157, 117, 70),   # crafting table
    59: (121, 175, 55),   # crops
    60: (112, 94, 57),    # farmland
    61: (122, 122, 124),  # furnace
    62: (237, 92, 37),    # lit furnace
    63: (191, 164, 115),  # standing sign
    64: (156, 116, 73),   # wood door
    65: (126, 99, 61),    # ladder
    66: (116, 104, 81),   # rail
    67: (129, 119, 108),  # cobblestone stairs
    68: (181, 148, 102),  # wall sign
    69: (134, 113, 75),   # lever
    70: (139, 137, 132),  # stone pressure plate
    71: (177, 177, 174),  # iron door
    72: (167, 126, 78),   # wood pressure plate
    73: (200, 42, 38),    # redstone ore
    74: (255, 96, 72),    # lit redstone ore
    75: (91, 40, 44),     # redstone torch off
    76: (213, 67, 48),    # redstone torch on
    77: (143, 140, 132),  # stone button
    78: (224, 230, 234),  # snow layer
    79: (153, 203, 219),  # ice
    80: (227, 233, 237),  # snow block
    81: (68, 153, 55),    # cactus
    82: (183, 171, 131),  # clay
    83: (120, 184, 72),   # sugar cane
    84: (130, 95, 57),    # jukebox
    85: (147, 111, 68),   # fence
    86: (226, 132, 40),   # pumpkin
    87: (118, 49, 34),    # netherrack
    88: (123, 82, 51),    # soul sand
    89: (210, 181, 94),   # glowstone
    90: (218, 112, 47),   # nether portal
    91: (229, 134, 45),   # jack o lantern
    92: (238, 220, 177),  # cake
    93: (152, 145, 128),  # redstone repeater off
    94: (203, 74, 54),    # redstone repeater on
    95: (80, 78, 75),     # legacy locked chest
    96: (159, 117, 73),   # trapdoor
    # Generator version 2 species. Tiles 110, 111 and 122..125 are the four
    # slots the old layout left unused next to the face variants and the
    # mining crack stages; tile 127 is the cactus crown (top face).
    110: (226, 219, 202),  # birch bark (side)
    111: (240, 234, 218),  # birch top
    122: (86, 68, 44),     # spruce bark (side)
    123: (132, 104, 64),   # spruce top
    124: (108, 176, 66),   # birch leaves
    125: (58, 96, 66),     # spruce leaves
    127: (66, 144, 52),    # cactus crown (top face; drawn by special_color)
}

ORE_BLOCKS = {17, 18, 21, 56, 73, 74}
STRIPED_BLOCKS = {
    24, 41, 42, 45, 47, 53, 54, 58, 61, 62, 63, 64, 65, 66, 67,
    68, 69, 70, 71, 72, 77, 83, 84, 86, 91, 93, 94
}
MOTIF_BLOCKS = {
    30, 31, 32, 37, 38, 39, 40, 50, 51, 55, 59, 65, 66, 68,
    75, 76, 81, 83, 89
}

# Mining crack stages occupy the last full row (tiles 112..121).
CRACK_TILES = set(range(112, 122))

# Beta tool + smoke sprites live in atlas cells the renderer never samples
# for world faces, so no existing index moves: crafting table renders through
# face tiles 99/100 (never tile 58), furnace / lit furnace through 101..105
# (never tiles 61/62), pumpkin and jack-o'-lantern through 106..108 (never
# tiles 86/91). The 8x16 grid is full — the loader in
# src/renderer/voxel_renderer.c rejects any other size — so these five dead
# cells are the whole free space and there is no sixth: SHEARS has no tile
# yet and needs a future coordinated atlas growth.
TOOL_PICKAXE_TILE = 58
TOOL_AXE_TILE = 61
TOOL_SHOVEL_TILE = 62
TOOL_SWORD_TILE = 86
SMOKE_TILE = 91
TOOL_TILES = {
    TOOL_PICKAXE_TILE: "pickaxe",
    TOOL_AXE_TILE: "axe",
    TOOL_SHOVEL_TILE: "shovel",
    TOOL_SWORD_TILE: "sword",
    SMOKE_TILE: "smoke",
}

# The one tile whose alpha is a *mask* rather than a cutout: the grass overhang
# on a side face. The renderer asks for it so the biome tint colors the grass
# and leaves the soil under it alone.
GRASS_FRINGE_TILE = 126

# Shared branching topology for the ten mining stages. Every path is a
# deterministic 16x16 polyline rooted near the face centre; stages reveal
# longer paths first, then thicken existing fissures, so coverage grows
# monotonically and each stage reads as a further-broken copy of the last.
CRACK_PATHS = (
    # (reveal_stage, points from the centre outward)
    (0, ((8, 8), (8, 7), (7, 6), (6, 5), (6, 4), (5, 3))),
    (0, ((8, 8), (9, 9), (10, 10), (11, 10), (12, 11), (13, 12))),
    (1, ((8, 8), (7, 9), (6, 10), (5, 10), (4, 11), (3, 12))),
    (1, ((8, 8), (9, 7), (10, 6), (11, 6), (12, 5), (13, 4))),
    (3, ((8, 8), (8, 9), (8, 10), (8, 11), (9, 12), (9, 13))),
    (3, ((8, 8), (7, 7), (6, 6), (5, 6), (4, 5), (3, 4))),
    (5, ((8, 8), (9, 8), (10, 8), (11, 9), (12, 9), (13, 9))),
    (5, ((8, 8), (7, 8), (6, 8), (5, 9), (4, 9), (3, 8))),
    (7, ((8, 8), (9, 6), (9, 5), (10, 4), (11, 3))),
    (7, ((8, 8), (6, 9), (5, 8), (4, 7), (3, 6))),
)

# Final stages widen the fissures with 1-px offshoots so the last stage reads
# as a heavy shattered web instead of thin hairlines.
CRACK_WIDEN_OFFSETS = ((1, 0), (-1, 0), (0, 1), (0, -1))


def crack_pixels_for_stage(stage: int) -> set[tuple[int, int]]:
    if stage < 0:
        stage = 0
    if stage > 9:
        stage = 9
    visible = [path for path in CRACK_PATHS if path[0] <= stage]
    pixels = {(x, y) for _, points in visible for x, y in points}
    if stage >= 8:
        widened = set(pixels)
        for x, y in pixels:
            if stage >= 9 or (x + y) % 2 == 0:
                for dx, dy in CRACK_WIDEN_OFFSETS:
                    px, py = x + dx, y + dy
                    if 0 <= px < 16 and 0 <= py < 16:
                        widened.add((px, py))
        pixels = widened
    return pixels


def crack_mask(stage: int, x: int, y: int) -> bool:
    return (x, y) in crack_pixels_for_stage(stage)

# Blocks whose texture uses binary cutout (alpha 0 holes). Tile index equals
# the internal block id for the default face mapping.
CUTOUT_TILES = {
    6,   # leaves
    124, 125,  # birch / spruce leaves
    12,  # sapling
    20,  # glass
    30,  # cobweb
    31,  # tall grass
    32,  # dead bush
    37, 38, 39, 40,  # flowers / mushrooms
    50,  # torch
    51,  # fire
    55,  # redstone wire
    59,  # crops
    65,  # ladder
    66, 27, 28,  # rails
    75, 76,  # redstone torches
    83,  # sugar cane
    58, 61, 62, 86, 91,  # beta tool + smoke sprites (cutout, see tool_pixel)
}


def variation(x: int, y: int, salt: int, span: int) -> int:
    value = (x * 73 + y * 151 + x * y * 29 + salt * 199) & 0xFFFFFFFF
    value ^= value >> 13
    value = (value * 1274126177) & 0xFFFFFFFF
    value ^= value >> 16
    return value % span


def alpha_for(tile: int, x: int, y: int, rgb: tuple[int, int, int]) -> int:
    """Binary cutout alpha: 0 for holes, 255 for solid texels."""
    if tile in CRACK_TILES:
        # Crack stages are black lines on a fully transparent field. The mask
        # is topological, not derived from the RGB darkness.
        return 255 if crack_mask(tile - 112, x, y) else 0
    if tile == GRASS_FRINGE_TILE:
        return grass_fringe_mask(x, y)
    if tile in TOOL_TILES:
        # Tool/smoke sprites: cutout silhouettes, shared shape with the RGB.
        return tool_pixel(tile, x, y)[1]
    if tile not in CUTOUT_TILES:
        return 255
    if tile in (6, 124, 125):  # leaves holes
        return 0 if leaf_hole(tile, x, y) else 255
    if tile == 20:  # glass: Beta is almost invisible, outer border only
        frame = x in (0, 15) or y in (0, 15)
        glint = (x, y) in {(3, 2), (2, 3), (12, 12)}
        return 255 if frame or glint else 0
    if tile in (12, 31, 32, 37, 38, 39, 40, 59, 83):  # plants
        # Stem / bloom silhouette so cross-quads read at 16px.
        cx, cy = x - 8, y - 8
        if tile == 37:  # dandelion: base leaves, central stem, faceted star blossom
            if y == 15 and 6 <= x <= 9: return 255
            if y == 14 and 5 <= x <= 10: return 255
            if y == 13 and (x in (5, 7, 8, 10)): return 255
            if 8 <= y <= 12 and x in (7, 8): return 255
            if y == 11 and x == 6: return 255  # leaf shoot
            if y == 7 and 6 <= x <= 9: return 255
            if y in (5, 6) and 5 <= x <= 10: return 255
            if y == 4 and 6 <= x <= 9: return 255
            if y == 3 and x in (7, 8): return 255
            return 0
        if tile == 38:  # rose: base leaves, thorny stem, layered blossom
            if y == 15 and x in (7, 8): return 255
            if y == 14 and 6 <= x <= 9: return 255
            if y == 13 and 6 <= x <= 9: return 255
            if 8 <= y <= 12 and x in (7, 8): return 255
            if y == 10 and x == 9: return 255  # leaf shoot
            if y == 7 and x in (7, 8): return 255  # calyx
            if y == 6 and 6 <= x <= 9: return 255
            if y in (4, 5) and 5 <= x <= 10: return 255
            if y == 3 and 6 <= x <= 9: return 255
            if y == 2 and x in (7, 8): return 255
            return 0
        if tile in (39, 40):  # mushrooms: dome cap crowning a pale stalk
            cap = y <= 6 and abs(cx) <= (y // 2 + 2)
            stem = x in (7, 8) and y >= 6
            return 255 if cap or stem else 0
        if tile == 59:  # crops: vertical rows
            return 255 if (x % 3 != 2 and y >= 2) else 0
        # sapling / bush: narrow trunk of leaves; tall grass and cane get
        # their own silhouettes below (a shared column read as two names for
        # one plant).
        blade = abs(cx) <= 1 and y >= 4
        side = (x in (4, 11) and y % 3 == 0 and y >= 6)
        if tile == 31:
            # Tall grass tuft: 5 distinct blades fanning out with pointed tips
            # and negative space, keeping the light airy feel of Beta 1.7.3.
            blades = (
                (4, 4, -2),   # bx=4, tip_y=4, lean=-2
                (6, 2, -1),   # bx=6, tip_y=2, lean=-1
                (8, 3, 0),    # bx=8, tip_y=3, lean=0 (central upright)
                (10, 2, 1),   # bx=10, tip_y=2, lean=+1
                (12, 5, 2),   # bx=12, tip_y=5, lean=+2
            )
            for bx, tip_y, lean in blades:
                if tip_y <= y <= 15:
                    center = bx + lean * (15 - y) / (15 - tip_y)
                    if abs(x - center) <= 0.5:
                        return 255
            # Root tuft at the very bottom so all blades unite cleanly
            if y == 15 and 5 <= x <= 11:
                return 255
            return 0
        if tile == 83:
            # Cana Beta retinha: 3 talos retos de 2px, altura total, sem
            # brotos laterais flutuantes. Topo (y=0) == fundo (y=15) por
            # coluna, então blocos empilhados conectam sem linha
            # transparente — era o "desconexa empilhada" do print.
            return 255 if x in (2, 3, 7, 8, 12, 13) else 0
        return 255 if blade or side else 0
    if tile == 30:  # cobweb: sparse strands
        return 255 if ((x + y) % 4 == 0 or (x - y) % 5 == 0) else 0
    if tile in (50, 75, 76):  # torches: stick + flame
        stick = x in (7, 8) and y >= 4
        tip = y <= 4 and abs(x - 8) <= 1
        return 255 if stick or tip else 0
    if tile == 51:  # fire: flickering tongues
        return 255 if (y >= 8 - (x * 5 + y * 3) % 6) else 0
    if tile == 55:  # redstone wire: cross lines
        return 255 if (x in (7, 8) or y in (7, 8)) else 0
    if tile in (65,):  # ladder: rails + rungs
        side = x in (1, 2, 13, 14)
        rung = y % 5 == 0 and 2 <= x <= 13
        return 255 if side or rung else 0
    if tile in (66, 27, 28):  # rails: two ties + sleepers
        rail = x in (3, 12) or (y % 5 == 0 and 3 <= x <= 12)
        return 255 if rail else 0
    return 255


def shade(base: tuple[int, int, int], tone: int) -> tuple[int, int, int]:
    return (max(0, min(255, base[0] + tone)),
            max(0, min(255, base[1] + tone)),
            max(0, min(255, base[2] + tone)))


def water_pixel(x: int, y: int, n: int) -> tuple[int, int, int]:
    # The era's water is a strong, flat blue with one light crest every few
    # rows: no gradient, no highlight, nothing that reads as a surface normal.
    # The base sits deep — (38, 83, 196) — so it survives the 37.5% see-through
    # blend as a true Beta blue instead of washing toward sky. Compared with
    # build/refs/BetaOcean.png the old crest (+6 every 8 rows) was invisible
    # past 10 blocks; the crest is now +14 every 6 rows with a staggered
    # offset, so the wave survives fog as a single readable line.
    band = (y + x // 4) % 6
    tone = n // 2 + (14 if band == 0 else 0)
    return shade((38, 83, 196), tone)


def lava_pixel(x: int, y: int) -> tuple[int, int, int]:
    v = variation(x // 2, y // 2, 14, 12)
    if v < 2:
        return (255, 224, 88)
    if v < 5:
        return (255, 168, 44)
    if v > 9:
        return (148, 44, 14)
    return shade((232, 104, 24), variation(x, y, 15, 7) - 3)


def ore_pixel(x: int, y: int, ore: tuple[int, int, int], n: int,
              salt: int = 11) -> tuple[int, int, int]:
    """Solid nuggets with ragged edges — the era drew few, chunky, irregular
    pieces, not lace. Membership is decided on 2-px blocks: a block belongs to
    a nugget when it is inside the seed's reach, and the reach itself wobbles
    per block, so the boundary bites in and out while the body stays solid.
    Four nuggets sit near the four corners so every ore tile reads at a
    glance, chunky at 16 px. The rim is lit on the upper-left and shaded on
    the lower-right, the single light direction the era's ore texture caught.
    `salt` separates the ores so they do not share one shape."""

    def on_nugget(i: int, cx: int, cy: int) -> bool:
        base_x, base_y = ((1, 1), (6, 2), (2, 6), (6, 6))[i]
        sx = base_x + variation(salt, i * 2 + 1, salt * 31 + 1, 2)
        sy = base_y + variation(salt, i * 2 + 2, salt * 31 + 2, 2)
        reach = 1 + variation(salt, i + 7, salt * 31 + 3, 2)
        dist = (cx - sx) ** 2 + (cy - sy) ** 2
        return dist <= reach + variation(cx, cy, salt * 13 + i, 3) - 1

    block_x, block_y = x // 2, y // 2
    for i in range(4):
        if not on_nugget(i, block_x, block_y):
            continue
        if (not on_nugget(i, block_x - 1, block_y) or
                not on_nugget(i, block_x, block_y - 1)):
            return shade(ore, 52)          # lit rim, facing the upper-left
        if (not on_nugget(i, block_x + 1, block_y) or
                not on_nugget(i, block_x, block_y + 1)):
            return shade(ore, -24)         # shaded rim, facing the lower-right
        return shade(ore, 8 + n // 3)
    # Stone background: fewer fissure lines than before, so the nuggets own
    # the tile instead of competing with the cracks.
    tone = n * 2
    if (x + y * 2) % 21 == 0:
        tone -= 24
    return shade((126, 126, 128), tone)


# The era's cobblestone is five to six irregular stones, not a 4x4 grid of
# tiles. The grouping below is a flood fill over the tile's 8x8 two-pixel
# cells: six seeds, two per horizontal band and jittered by hash, claim cells
# outward in a stable queue, and colliding seeds simply drop out, so a salt
# sometimes lays five stones instead of six. Wrapped borders let stones run
# across the tile edge, so no straight grid line survives. Computed once per
# salt and memoised, because cobble_pixel runs 256 times per tile.
_STONE_CELLS: dict[int, list[list[int]]] = {}


def _stone_cells(salt: int) -> list[list[int]]:
    cells = _STONE_CELLS.get(salt)
    if cells is not None:
        return cells
    seeds: list[tuple[int, int]] = []
    for band in range(3):
        for half in range(2):
            jx = variation(half, band, salt * 5 + 1, 5) - 2
            jy = variation(half, band, salt * 5 + 2, 3) - 1
            seeds.append(((half * 8 + 4 + jx) % 8, (band * 5 + 2 + jy) % 8))
    owner = [[-1] * 8 for _ in range(8)]
    frontier: list[tuple[int, int, int]] = []
    for i, (sx, sy) in enumerate(seeds):
        if owner[sy][sx] < 0:
            owner[sy][sx] = i
            frontier.append((sx, sy, i))
    head = 0
    while head < len(frontier):
        cx, cy, i = frontier[head]
        head += 1
        for nx, ny in (((cx + 1) % 8, cy), ((cx - 1) % 8, cy),
                       (cx, (cy + 1) % 8), (cx, (cy - 1) % 8)):
            if owner[ny][nx] < 0:
                owner[ny][nx] = i
                frontier.append((nx, ny, i))
    _STONE_CELLS[salt] = owner
    return owner


def cobble_pixel(x: int, y: int, n: int, salt: int = 10,
                 base: tuple[int, int, int] = (146, 146, 148)
                 ) -> tuple[int, int, int]:
    cells = _stone_cells(salt)
    cell_x, cell_y = x // 2, y // 2
    owner = cells[cell_y][cell_x]
    tone = (variation(owner, salt, salt * 7 + 3, 9) - 4) * 5 + n * 2
    joined = any(cells[(cell_y + dy) % 8][(cell_x + dx) % 8] != owner
                 for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
    if joined:
        return shade(base, tone - 40)      # the dark mortar between stones
    # Interior: a lit rim on a stone's upper and left side, a shaded one on
    # its lower and right side, plain fill at the centre, so each stone reads
    # rounded with three flat tones and no gradient.
    near = [cells[(cell_y + dy) % 8][(cell_x + dx) % 8] != owner
            for dx, dy in ((2, 0), (-2, 0), (0, 2), (0, -2),
                           (1, 1), (-1, 1), (1, -1), (-1, -1))]
    lit = near[1] or near[3] or near[7]
    shaded = near[0] or near[2] or near[4]
    if lit:
        tone += 14
    elif shaded:
        tone -= 12
    return shade(base, tone)


def plank_pixel(x: int, y: int, n: int,
                base: tuple[int, int, int] = (176, 136, 82),
                salt: int = 0) -> tuple[int, int, int]:
    """Oak boards the way the era drew them: four horizontal rails per face,
    the grain running along each rail, a dark seam where one board meets the
    next with a lit edge under it, and staggered vertical board joints. There
    is intentionally no knot: a centered knot read as a hole or a "T" at game
    scale. `salt` staggers the vertical joints and the grain so two plank
    users can differ if they ever need to.
    Base darkened (186->176) toward the Beta oak: the old boards blew out to
    straw next to the new olive grass."""
    row = y % 4
    board = y // 4
    tone = (variation(x, y, 7 + salt, 7) - 3) * 4 + n
    if row == 0:
        tone -= 48                             # seam between boards
    elif row == 1:
        tone += 14                             # lit edge below the seam
    elif row == 3:
        tone -= 14                             # shadow above the next seam
    if variation(x, row, 8 + salt, 9) == 0:
        tone += 10                             # a grain streak along the rail
    seam_x = (board * 7 + 4 + salt * 3) % 16
    if x == seam_x:
        tone -= 44                             # vertical board joint
    elif seam_x < 15 and x == seam_x + 1:
        tone += 8                              # lit edge beside the joint
    return shade(base, tone)


# --- Tinted materials: grass and foliage -----------------------------------
# The era's grass_top, the overhang of its grass_side and its leaves were
# *neutral* textures that the game multiplied by a per-biome colour taken from
# a colormap: the biome supplied the hue, the texture supplied the mottle. These
# tiles follow that, and so does the renderer (tint_neutral in
# src/renderer/voxel_renderer.c multiplies exactly these tiles). It is also why
# the detail layer below is grey and not green: a green texture under a green
# multiply comes out twice as saturated as the colormap ever was, which is the
# mint the flat captures show.
#
# The base sits at 0.63 of white. Era grass_top averaged about 0.57, but
# the multiply chain (detail x colormap, no display gamma in this pipeline)
# lands olive-dark against the Beta screenshots; 0.63 keeps the olive hue
# while reading sunlit instead of muddy. Above this the lime returns.
GRASS_DETAIL = 160
# Foliage, per species. The three leaf tiles share one colormap colour, so the
# species have to read apart by sprite rather than by hue — the era's birch and
# spruce leaves did exactly that, darker or lighter tiles under the same
# multiply. Birch is the light one, spruce the deep one.
#
# REVERTED BY ART-DIRECTION DECISION. The palette pass raised these to
# 186/200/158 and narrowed the mottle, on the argument that the darkest texels
# were landing near zero and taking the canopy toward black. Measured on the
# gate and judged on the captures, that was the wrong trade: the darker,
# higher-contrast canopy is what gives a tree its silhouette and its identity
# against the sky, and lightening it cost both. The old values are kept
# deliberately — this is a decided look, not an oversight, and it must not be
# "corrected" again without a new art-direction call. Every other material in
# this file keeps the palette pass's values.
LEAF_DETAIL = {6: 156, 124: 190, 125: 140}

# Soil is not tinted, so it keeps its own colour and this base is absolute.
# Warm Beta earth: the red channel leads slightly so lit texels stay
# soil-brown instead of going grey or terracotta.
DIRT_BASE = (132, 95, 62)


def neutral(base: int, tone: int) -> tuple[int, int, int]:
    """One grey texel of a detail layer, `tone` brighter or darker than base.
    The renderer's multiply turns it into the biome's colour, so what this
    function decides is contrast and nothing else."""
    value = max(0, min(255, base + tone))
    return (value, value, value)


def grass_fringe_depth(x: int) -> int:
    """How many pixels of grass hang over a side face's column.

    Beta fringe: ragged stepped overhang with deeper tufts (2..5 px).
    """
    pattern = (3, 4, 2, 3, 5, 4, 2, 4, 3, 5, 2, 4, 4, 3, 5, 3)
    return pattern[x % 16]


def grass_mottle(x: int, y: int, n: int) -> int:
    """The mottle of a grass surface, in units of the detail layer.

    Beta-strong grass surface mottle: sharp contrasts and visible clumps.
    Against build/refs/Beta_1.7.3.png the old mottle read flat lime; the
    dark gaps now bite deeper (-24) and the bright blades stay restrained
    (+12) so the top face keeps the olive clumps of the era.
    """
    tone = (n - 9) * 2                                   # -18..+18 speckle
    tone += (variation(x // 2, y // 2, 2, 5) - 2) * 9    # -18..+18 clumps
    if variation(x, y, 4, 9) == 0:
        tone += 12                                       # a bright blade
    elif variation(x, y, 6, 11) == 0:
        tone -= 24                                       # a shaded gap
    return tone


def grass_top_pixel(x: int, y: int, n: int) -> tuple[int, int, int]:
    return neutral(GRASS_DETAIL, grass_mottle(x, y, n))


def grass_blade(x: int, y: int) -> tuple[int, int, int]:
    """The texel the top face shows at (x, y), shared with the overhang below
    it: the era's grass_side hung copies of the top texture's own pixels down
    the side, so the fringe has to be the same mottle and not a lookalike."""
    return grass_top_pixel(x, y, variation(x, y, 1, 19))


def dirt_pixel(x: int, y: int) -> tuple[int, int, int]:
    """Warm, clumpy soil with distinct pebbles and cavities. Shared by the dirt
    tile and by the soil under the grass overhang, so a grass side meets a dirt
    block without a seam.
    """
    n = variation(x, y, 1, 19)
    clump = (variation(x // 2, y // 2, 8, 7) - 3) * 6
    tone = (n - 9) + clump
    pebble = variation(x, y, 29, 17)
    if pebble == 0:
        return (168, 132, 92)                          # a light pebble of soil
    if pebble == 1:
        return (82, 54, 32)                            # a dark soil cavity / pebble shadow
    if variation(x, y, 12, 11) == 0:
        tone += 10
    if variation(x, y, 13, 7) == 0:
        tone -= 12
    return (max(0, min(255, DIRT_BASE[0] + tone)),
            max(0, min(255, DIRT_BASE[1] + tone)),
            max(0, min(255, DIRT_BASE[2] + tone)))


def grass_side_pixel(x: int, y: int, n: int) -> tuple[int, int, int]:
    depth = grass_fringe_depth(x)
    if y >= depth:
        return dirt_pixel(x, y)
    if y == depth - 1:
        # The row that gives the ragged edge its shadow: the same mottle, one
        # step darker, so the overhang reads as a lip and not as a second
        # texture.
        blade = grass_blade(x, y)
        return tuple(max(0, value - 34) for value in blade)
    return grass_blade(x, y)


def leaf_hole(tile: int, x: int, y: int) -> bool:
    """The hole predicate shared by the alpha channel and the detail layer:
    when the two disagreed, a texel could be drawn black and still opaque,
    which is the black speck every leaf tile used to sprinkle over the canopy.
    Grouped by hash on 2-px blocks — the same coverage the old `(x + y) % 3`
    screen had, without its diagonal periodicity.

    The 1-in-11 coverage is the original and was RESTORED by art-direction
    decision together with the rest of the leaf art (see LEAF_DETAIL). It is
    also the one part of the leaves that is *geometry* rather than colour: the
    DDA tests this alpha, so the density of the canopy is a traversal fact.
    A palette change here is a change to `cells_lod0` and has to be measured as
    one — see docs/BETA173_PALETTE_PASS.md §5.1.
    """
    return variation(x // 2, y // 2, tile * 7 + 3, 11) == 0


def leaf_detail_pixel(tile: int, x: int, y: int, n: int) -> tuple[int, int, int]:
    """A texel of a leaf tile's neutral detail layer.

    The wide span (+-27 from the speckle, +-30 from the clump) is the original
    and was RESTORED by art-direction decision: it is what puts the dark clumps
    in the canopy, and the dark clumps are the silhouette.
    """
    cluster = variation(x // 2, y // 2, tile, 13)
    if leaf_hole(tile, x, y):
        return (0, 0, 0)                            # cutout hole, alpha 0
    tone = (n - 9) * 3 + (cluster - 6) * 5
    if cluster >= 10:
        tone += 16                                  # a lit clump of foliage
    return neutral(LEAF_DETAIL[tile], tone)


def grass_fringe_mask(x: int, y: int) -> int:
    """Alpha for tile 126: 255 on the texels of a side face that are grass."""
    return 255 if y < grass_fringe_depth(x) else 0


def special_color(tile: int, x: int, y: int, base: tuple[int, int, int],
                  n: int) -> tuple[int, int, int] | None:
    tone = n * 2
    if tile == 12:
        return shade((64, 150, 54), (10 - y) * 5 + n * 2)
    if tile == 13:
        return water_pixel(x, y, n)
    if tile in (14, 15):
        return lava_pixel(x, y)
    if tile == 16:
        # Gravel is loose stones: 2-px clusters rise or sink whole, instead
        # of per-pixel speckle that reads as static. Contrast widened toward
        # the Beta beach gravel: dark pits and pale pebbles both step out.
        cluster = variation(x // 2, y // 2, 16, 12)
        if cluster == 0:
            return shade(base, -50)
        if cluster == 1:
            return shade(base, 36)
        return shade(base, n + (cluster - 6) * 4)
    if tile in ORE_BLOCKS:
        return ore_pixel(x, y, base, n, salt=tile)
    if tile == 19:
        v = variation(x, y, 19, 9)
        if v == 0:
            return shade(base, -60)
        if v == 1:
            return shade(base, 34)
        return shade(base, n)
    if tile == 20:
        if x in (0, 15) or y in (0, 15):
            return shade((190, 220, 232), n + (10 if (x + y) % 3 == 0 else -8))
        return (206, 236, 244)
    if tile in (22, 41, 42, 57):
        # Beta metal blocks are beveled cubes with corner rivets, not flat
        # plates: the inner top row and left column catch the light, the
        # inner bottom row and right column fall off, and four 2x2 rivets
        # pin the corners, so a treasure stack reads at 240x240. The old
        # diagonal sheen (bright top-left corner fading out) stays out: it
        # is a gradient, and gradients are not the epoch.
        if x in (0, 15) or y in (0, 15):
            return shade(base, -60)
        if y == 1 or x == 1:
            return shade(base, 26)
        if y == 14 or x == 14:
            return shade(base, -34)
        if (x in (3, 4) or x in (11, 12)) and (y in (3, 4) or y in (11, 12)):
            return shade(base, 44)
        cluster = variation(x // 2, y // 2, tile * 3 + 1, 7)
        if cluster == 0:
            return shade(base, 40)
        if cluster == 1:
            return shade(base, -30)
        return shade(base, n)
    if tile == 23:
        return cobble_pixel(x, y, n, salt=23)
    if tile == 24:
        t = n * 2
        if y < 2:
            t += 20
        elif y in (2, 9):
            t -= 24
        elif y == 7:
            t -= 34                               # chiselled waist, Beta side
        elif y > 13:
            t -= 12
        if (x * 5 + y * 3) % 17 == 0:
            t += 12
        return shade(base, t)
    if tile == 25:
        t = n * 2
        if x % 4 == 0 or y % 4 == 0:
            t -= 26
        if (x * 3 + y * 5) % 11 == 0:
            t += 16
        return shade((142, 102, 62), t)
    if tile == 26:
        if x < 4 and y < 7:
            return shade((232, 232, 226), n)
        t = n * 2
        if y in (0, 7, 15):
            t -= 26
        return shade((158, 52, 52), t)
    if tile in (27, 28, 66):
        if y % 5 == 0 and 3 <= x <= 12:
            return shade((126, 94, 54), n)
        if tile == 27:
            return shade((234, 196, 58), n + (18 if (x + y) % 6 == 0 else 0))
        if tile == 28:
            return shade((146, 152, 158), n + (22 if (x * y) % 7 == 0 else 0))
        return shade((172, 172, 176), n)
    if tile == 29:
        if y < 5:
            return shade((92, 164, 72), n)
        return plank_pixel(x, y, n, (150, 118, 70))
    if tile == 33:
        if y < 5:
            return shade((152, 148, 140), n)
        return plank_pixel(x, y, n, (150, 118, 70))
    if tile == 34:
        t = n
        if y in (0, 1, 14, 15):
            t -= 30
        return shade((176, 142, 92), t)
    if tile == 36:
        return shade(base, tone)
    if tile == 30:
        return shade((206, 206, 206), n)
    if tile == 31:
        # Fan silhouette: blades darken toward the roots like the era's tuft.
        t = (12 - y) * 3 + n * 2
        return shade((88, 152, 56), t)
    if tile == 83:
        # Cana Beta retinha e empilhavel: SEM gradiente vertical (o antigo
        # (14-y)*4 dava +60 de salto na emenda, o outro motivo do
        # "desconexa"). Base unica proxima do fallback do renderer
        # (110,180,75), shading cilindrico por talo e juntas a cada 4px
        # com periodo exato (y%4==3 inclui y=15, escondendo a fronteira).
        if x in (2, 7, 12):
            t = n - 18      # borda esquerda do talo, sombra
        elif x in (3, 8, 13):
            t = n + 12      # borda direita do talo, luz
        else:
            t = n           # fora do talo (alpha 0, cor irrelevante)
        if y % 4 == 3:
            # No/anel de cana, como os aneis da Beta.
            t -= 28
        elif y % 4 == 0:
            # Rim claro logo abaixo do no: le como segmento, nao como faixa.
            t += 10
        return shade((120, 184, 72), t)
    if tile == 32:
        v = variation(x, y, 32, 6)
        return shade((156, 112, 58), n * 2 + (-30 if v == 0 else 0))
    if tile == 35:
        # The era's wool is a 2-px checkerboard of two tones — the weave —
        # over almost no noise, which is what makes it read as fabric.
        weave = 6 if ((x // 2) + (y // 2)) % 2 == 0 else -6
        return shade(base, n // 2 + weave)
    if tile == 37:
        if y <= 7:
            if x in (7, 8) and y in (5, 6):
                return (226, 160, 24)  # warm gold center
            if y in (3, 4):
                return (255, 238, 54) if (x + y) % 2 else (244, 204, 32)
            return (240, 196, 28) if (x + y) % 2 else (228, 180, 24)
        if y >= 13:
            return shade((54, 116, 32), n)  # base leaves
        return shade((68, 138, 40), n)      # stem
    if tile == 38:
        if y <= 6:
            if y in (2, 3):
                return (238, 52, 44) if (x + y) % 2 else (218, 36, 32)
            if y in (4, 5):
                return (196, 30, 28) if (x + y) % 2 else (172, 24, 22)
            return (138, 18, 20)  # shadow under cup
        if y == 7:
            return (56, 108, 34)  # green calyx
        if y >= 13:
            return shade((50, 104, 30), n)  # base leaves
        return shade((64, 126, 38), n)      # stem
    if tile in (39, 40):
        if y > 6:
            return shade((206, 192, 166), n)
        # Dome: darker skirt where the cap meets the stalk, bright crown.
        if y == 6:
            return shade((110, 76, 48), n - 8) if tile == 39 \
                else shade((150, 40, 36), n - 8)
        if tile == 39:
            return shade((132, 94, 62), n + (14 if y < 3 else 0))
        if (x * 3 + y * 5) % 7 == 0:
            return (236, 228, 216)
        return shade((192, 56, 50), n + (16 if y < 4 else 0))
    if tile in (43, 44):
        t = n
        if (x * 3 + y * 7) % 29 == 0:
            t += 16
        if tile == 44 and y in (0, 15):
            t -= 20
        return shade((168, 164, 154), t)
    if tile == 45:
        offset = 4 if (y // 4) % 2 else 0
        if y % 4 == 0 or (x + offset) % 8 == 0:
            return shade((176, 168, 158), n)
        return shade(base, n + (variation(x, y, 45, 7) - 3))
    if tile == 46:
        if y in (5, 10):
            return (74, 34, 26)
        if 6 <= y <= 9:
            if y == 6:
                letter = ((2 <= x <= 5) or (7 <= x <= 10) or
                          (12 <= x <= 14))
            else:
                letter = (x in (3, 4, 7, 10, 13, 14) or
                          x == 7 + (y - 6))
            # Beta band is off-white paper with black stencil letters, not
            # red-on-white: the old red letters vanished past 6 blocks.
            return (28, 20, 16) if letter else (230, 226, 220)
        t = n * 2 + (variation(x // 2, y // 2, 46, 5) - 2) * 6
        if y in (0, 15) or x in (0, 15):
            t -= 30
        return shade((176, 58, 44), t)
    if tile == 47:
        if y < 3 or y > 12:
            return plank_pixel(x, y, n, (160, 122, 72))
        # Beta shelf: red, green, tan and brown spines only. The old rainbow
        # (blue/purple/grey) read as toy blocks next to the Beta refs.
        books = ((150, 44, 36), (64, 112, 52),
                 (170, 136, 72), (112, 78, 46))
        if x % 4 == 3:
            return (44, 32, 22)
        if variation(x, 0, 47, 6) == 0 and y < 5:
            return plank_pixel(x, y, n, (160, 122, 72))
        if variation(x, 1, 47, 7) == 0 and y > 10:
            return plank_pixel(x, y, n, (160, 122, 72))
        return shade(books[(x * 3 + x // 4) % len(books)], n)
    if tile == 48:
        if variation(x, y, 48, 5) < 2:
            return shade((78, 118, 66), n + 10)
        return cobble_pixel(x, y, n, salt=48)
    if tile == 49:
        v = variation(x // 2, y // 2, 49, 9)
        if v == 0:
            return (98, 62, 152)
        if v == 1:
            return (58, 36, 98)
        if v > 6:
            return (34, 26, 52)
        return shade((24, 18, 40), n)
    if tile in (50, 75, 76):
        if y <= 4:
            if tile == 75:
                return (96, 34, 30) if (x + y) % 2 else (70, 24, 22)
            if (x + y) % 3 == 0:
                return (255, 236, 140)
            if tile == 76:
                return (255, 92, 56)
            return (255, 164, 48)
        return shade((124, 94, 46), n)
    if tile == 51:
        v = variation(x, y, 51, 5)
        if y >= 11 - v // 2:
            return shade((255, 224, 96), v - 2)
        if y >= 8 - v // 2:
            return shade((255, 152, 40), v - 2)
        return shade((218, 74, 24), v * 2 - 4)
    if tile == 52:
        t = n
        if x % 4 == 0 or y % 4 == 0:
            t += 48
        if x in (7, 8) and y in (7, 8):
            return (46, 78, 186)
        if x in (6, 9) and y in (7, 8):
            return (30, 44, 110)
        return shade((54, 54, 58), t)
    if tile == 53:
        return plank_pixel(x, y, n, (154, 118, 70))
    if tile in (54, 95):
        t = n * 2
        if x in (0, 15) or y in (0, 15):
            t -= 46
        elif y in (1, 14):
            t -= 18
        color = shade((130, 86, 46), t)
        if y == 7 and x not in (0, 15):
            color = shade(color, -28)
        if x in (7, 8) and y in (6, 7, 8, 9):
            return (198, 198, 178) if y in (7, 8) else (132, 132, 118)
        return color
    if tile == 55:
        if x in (7, 8) or y in (7, 8):
            if variation(x, y, 55, 5) == 0:
                return (255, 108, 84)
            return shade((186, 38, 30), n + 8)
        return shade((148, 30, 26), n - 6)
    if tile == 58:
        return plank_pixel(x, y, n, (158, 120, 72))
    if tile == 59:
        return shade((80, 120, 44), (15 - y) * 6 + n * 2)
    if tile == 60:
        t = n * 2
        if y % 4 == 0:
            t -= 42
        elif y % 4 == 2:
            t += 14
        if (x * 3 + y * 5) % 13 == 0:
            t -= 14
        return shade((112, 78, 46), t)
    if tile in (61, 62):
        c = cobble_pixel(x, y, n, salt=61)
        if tile == 62:
            return (min(255, c[0] + 36), min(255, c[1] + 18), c[2])
        return c
    if tile in (63, 68):
        return plank_pixel(x, y, n, (178, 140, 92))
    if tile == 64:
        t = n * 2
        if x in (0, 15) or y in (0, 15):
            t -= 34
        elif x in (2, 3, 12, 13):
            t -= 30
        return shade((160, 122, 74), t)
    if tile == 65:
        if y % 5 == 0 and 2 <= x <= 13:
            return shade((122, 90, 50), n)
        return shade((172, 134, 82), n)
    if tile == 67:
        return cobble_pixel(x, y, n, salt=67)
    if tile == 69:
        if x in (7, 8) and y >= 5:
            return shade((148, 116, 66), n + (18 if x == 8 else -10))
        if y >= 13:
            return shade((150, 148, 142), n)
        return shade((128, 126, 122), tone)
    if tile == 70:
        t = n
        if x in (0, 15) or y in (0, 15):
            t -= 40
        elif x == 1 or y == 1:
            t += 18
        return shade((148, 148, 148), t)
    if tile == 71:
        t = n
        if x in (0, 15) or y in (0, 15):
            t -= 46
        elif x in (1, 14) or y in (1, 14):
            t += 16
        return shade((186, 188, 190), t)
    if tile == 72:
        return plank_pixel(x, y, n, (168, 130, 80))
    if tile == 77:
        t = n
        if x in (6, 7, 8, 9) and y in (6, 7, 8, 9):
            t += 30 if y < 9 else -25
        elif x in (5, 10) or y in (5, 10):
            t -= 18
        return shade((150, 150, 148), t)
    if tile in (78, 80):
        # Snow: broad tone steps, no speckle — the era's drifts are wide.
        t = n // 2
        if tile == 78 and y > 10:
            t -= 14
        if variation(x // 2, y // 2, 78, 9) == 0:
            t += 10
        return shade((240, 246, 252), t)
    if tile == 79:
        # Ice: one hard gleam line and wide flat fields, the era's look.
        if x + y in (15, 16):
            return (214, 232, 250)
        if variation(x // 2, y // 2, 79, 8) == 0:
            return shade((150, 192, 236), n + 22)
        return shade((150, 192, 236), n // 2)
    if tile == 81:
        # Ribbed column: soft vertical valleys, lit ridge crowns and pale
        # spines down the valleys — and no dark rim. The old 1-px black
        # frame on every edge doubled into a 2-px grid wherever two cacti
        # touched, which is the ugly outline this replaces.
        if x % 4 == 0 and y % 3 == 1:
            return (222, 232, 190)               # spine
        if x % 4 == 0:
            t = tone - 18                        # valley
        elif x % 4 == 2:
            t = tone + 12                        # ridge crown
        else:
            t = tone
        return shade((66, 144, 52), t)
    if tile == 127:
        # Cactus crown: the column seen from above. A soft darker rind for
        # the silhouette, fleshy lighter flesh and four pale spines.
        if (x, y) in ((5, 5), (10, 5), (5, 10), (10, 10)):
            return (222, 232, 190)
        if x in (0, 15) or y in (0, 15):
            return shade((56, 124, 44), tone - 6)
        if x in (6, 7, 8, 9) or y in (6, 7, 8, 9):
            return shade((76, 158, 60), tone)
        return shade((66, 144, 52), tone)
    if tile == 82:
        # Clay: nearly flat — wide smudges, not per-pixel fuzz.
        v = variation(x // 2, y // 2, 82, 5)
        return shade((166, 168, 180), n // 2 + (v - 2) * 4)
    if tile == 84:
        if x in (0, 15) or y in (0, 15):
            return shade(base, n - 44)
        if 3 <= x <= 12 and 3 <= y <= 12:
            if y in (7, 8) and 4 <= x <= 11:
                return (34, 24, 16)
            if x in (3, 12) or y in (3, 12):
                return shade(base, n - 30)
            return shade(base, n + 16)
        return shade(base, n)
    if tile == 85:
        t = tone
        if x in (0, 15) or x % 4 == 0:
            t -= 34
        return shade((146, 112, 66), t)
    if tile in (86, 91):
        t = tone
        if x in (1, 2, 7, 8, 13, 14):
            t -= 28
        if y in (0, 15):
            t -= 18
        if tile == 91 and ((y in (5, 6) and x in (4, 5, 10, 11)) or
                           (y in (9, 10, 11) and x in range(5, 11))):
            return (255, 214, 70)
        return shade((226, 120, 24), t)
    if tile == 87:
        v = variation(x // 2, y // 2, 87, 8)
        if v == 0:
            return (64, 26, 22)
        if v == 1:
            return (154, 82, 60)
        if v == 2:
            return (132, 62, 46)
        return shade((114, 54, 42), n)
    if tile == 88:
        # Soulsand pits: 2-px clusters dip whole, two carved hollows stay,
        # and the noise salt is this tile's own.
        d1 = (x - 5) ** 2 + (y - 6) ** 2
        d2 = (x - 11) ** 2 + (y - 9) ** 2
        if (d1 < 5 or d2 < 5) and variation(x, y, 88, 3):
            return shade(base, -34)
        v = variation(x // 2, y // 2, 88, 9)
        if v == 0:
            return shade(base, -40)
        if v == 1:
            return shade(base, 26)
        return shade(base, n)
    if tile == 89:
        v = variation(x // 2, y // 2, 89, 7)
        if v == 0:
            return (255, 238, 152)
        if v == 1:
            return (255, 214, 96)
        if v > 4:
            return shade(base, -52)
        return shade(base, n)
    if tile == 90:
        v = variation(x // 2, y // 2, 90, 8)
        if v == 0:
            return (196, 118, 246)
        if v == 1:
            return (154, 72, 214)
        if v > 5:
            return (58, 16, 92)
        return shade((114, 44, 164), n)
    if tile == 92:
        if y < 5:
            if (x * 5 + y * 3) % 19 == 0:
                return (214, 60, 52)
            return shade((240, 234, 214), n)
        if y > 12:
            return shade((146, 96, 52), n)
        return shade((224, 196, 138), n + (12 if y % 3 == 0 else 0))
    if tile in (93, 94):
        t = n
        if x in (0, 15) or y in (0, 15):
            t -= 30
        if y in (7, 8) and 2 <= x <= 13:
            return shade((96, 92, 84), n)
        if y in (5, 6) and x in (5, 10):
            return (210, 60, 44) if tile == 94 or x == 5 else (140, 70, 50)
        return shade((160, 154, 140), t)
    if tile == 96:
        t = tone
        if x in (0, 1, 14, 15) or y in (0, 1, 14, 15):
            t -= 44
        elif x in (7, 8) or y in (7, 8):
            t -= 24
        elif (x + y) % 7 == 0:
            t += 16
        return shade((152, 114, 66), t)
    return None


def species_pixel(tile: int, x: int, y: int, n: int) -> tuple[int, int, int] | None:
    """Birch and spruce timber/foliage. Bark runs vertically, the cut face
    shows growth rings, and the two leaf tiles reuse the oak cluster pattern in
    their own colours so a mixed forest reads as mixed at 240x240."""
    if tile == 110:   # birch bark: pale, with dark lenticel dashes
        dash = -78 if ((x * 3 + y * 7) % 23 == 0) else 0
        dash -= 34 if ((x * 5 + y) % 17 == 0) else 0
        edge = -20 if x in (0, 15) else 0
        tone = (variation(x // 2, y // 3, 110, 5) - 2) * 6 + dash + edge
        return shade((232, 226, 210), tone)
    if tile == 122:   # spruce bark: dark, deep vertical ridges
        groove = -34 if x in (2, 7, 12) else (12 if x in (4, 9, 14) else 0)
        dash = -16 if (y * 5 + x) % 13 == 0 else 0
        return shade((92, 72, 47), n // 2 + groove + dash)
    if tile in (111, 123):   # cut timber: rings, like the oak top
        base = (236, 229, 212) if tile == 111 else (150, 120, 76)
        dx = x - 7.5
        dy = y - 7.5
        radius = math.sqrt(dx * dx + dy * dy)
        if radius >= 6.8:
            return shade(base, (n - 9) * 2 - 34)
        ring = -22 if (int(radius * 1.5) % 2 == 0) else 12
        return shade(base, (n - 9) * 2 + ring)
    if tile in (124, 125):   # leaves: oak's cluster mask, neutral like the oak
        return leaf_detail_pixel(tile, x, y, n)
    return None


# --- Beta tool + smoke sprites ------------------------------------------------
# Simple diagonal pixel art on a transparent field: a brown handle and a grey
# head, legible at a glance the way the era's item sprites are. The smoke is a
# three-tone grey puff. All five reuse dead atlas cells (see TOOL_TILES), so
# the renderer — which never samples those cells for world faces — is
# unaffected, and every existing tile index is untouched.
TOOL_HANDLE = (139, 90, 43)
TOOL_HANDLE_DARK = (104, 66, 30)
TOOL_STEEL = (170, 170, 173)
TOOL_STEEL_LIGHT = (224, 224, 227)
TOOL_STEEL_DARK = (76, 76, 80)
SMOKE_OUTER = (158, 158, 164)
SMOKE_MID = (196, 196, 200)
SMOKE_INNER = (227, 227, 231)


def _tool_handle_x(y: int) -> int:
    """Left column of the 2-px diagonal handle shared by pickaxe/axe/shovel."""
    return 3 + (14 - y) * 7 // 8


def _tool_shape(tile: int, x: int, y: int) -> tuple[int, int, int] | None:
    """Opaque texel colour of a tool/smoke sprite, or None when transparent."""
    if tile == TOOL_PICKAXE_TILE:
        # Head: a steel bar with a lit top edge, dark tips curving down, the
        # handle disappearing under its middle.
        if y == 2 and 5 <= x <= 11:
            return TOOL_STEEL_LIGHT
        if y == 2 and x in (4, 12):
            return TOOL_STEEL_DARK
        if y == 3 and 4 <= x <= 12:
            return TOOL_STEEL
        if y == 4 and 4 <= x <= 12:
            return TOOL_STEEL_DARK
        if (x, y) in ((3, 3), (3, 4), (13, 3), (13, 4), (4, 5), (12, 5)):
            return TOOL_STEEL_DARK
        if 5 <= y <= 14:
            hx = _tool_handle_x(y)
            if x in (hx, hx + 1):
                return TOOL_HANDLE
            if x == hx - 1 and y >= 9:
                return TOOL_HANDLE_DARK
        return None
    if tile == TOOL_AXE_TILE:
        # Head: a steel wedge at the top-right, blade edge on the right.
        if y == 2 and 9 <= x <= 12:
            return TOOL_STEEL_DARK
        if y in (3, 4) and 9 <= x <= 13:
            if x == 13:
                return TOOL_STEEL_LIGHT
            return TOOL_STEEL
        if y == 5 and 9 <= x <= 12:
            return TOOL_STEEL_DARK
        if (x, y) in ((8, 3), (8, 4)):
            return TOOL_HANDLE_DARK
        if 5 <= y <= 14:
            hx = _tool_handle_x(y)
            if x in (hx, hx + 1):
                return TOOL_HANDLE
            if x == hx - 1 and y >= 9:
                return TOOL_HANDLE_DARK
        return None
    if tile == TOOL_SHOVEL_TILE:
        # Head: a rounded spade, handle socketed into its top.
        if y == 1 and 8 <= x <= 10:
            return TOOL_STEEL_DARK if x in (8, 10) else TOOL_STEEL
        if y in (2, 3) and 7 <= x <= 11:
            if x in (7, 11):
                return TOOL_STEEL_DARK
            if x == 9 and y == 2:
                return TOOL_STEEL_LIGHT
            return TOOL_STEEL
        if y == 4 and 8 <= x <= 10:
            return TOOL_STEEL_DARK
        if (x, y) == (9, 5):
            return TOOL_STEEL_DARK
        if 4 <= y <= 14:
            hx = _tool_handle_x(y)
            if x in (hx, hx + 1) and not (y <= 4 and 8 <= x <= 10):
                return TOOL_HANDLE
            if x == hx - 1 and y >= 9:
                return TOOL_HANDLE_DARK
        return None
    if tile == TOOL_SWORD_TILE:
        # Blade: a lit diagonal fuller with steel sides, point top-right.
        if 3 <= y <= 11 and 4 <= x <= 13:
            d = x + y - 16
            if d == 0:
                return TOOL_STEEL_LIGHT
            if d in (-1, 1):
                return TOOL_STEEL
        # Guard across the blade with a brown grip and a steel pommel.
        if y == 11 and 4 <= x <= 8:
            return TOOL_STEEL_DARK if x in (4, 8) else TOOL_HANDLE_DARK
        if 12 <= y <= 14 and x in (5, 6):
            return TOOL_HANDLE
        if y == 15 and x in (5, 6):
            return TOOL_STEEL_DARK
        return None
    if tile == SMOKE_TILE:
        # Puff: a ragged three-tone disc, bright core fading to a dark rim.
        dx = x - 7.5
        dy = y - 7.5
        radius = math.sqrt(dx * dx + dy * dy)
        wobble = variation(x, y, 91, 5) - 2          # -2..+2
        if radius > 5.0 + wobble * 0.5:
            return None
        if radius <= 2.8:
            return SMOKE_INNER
        if radius <= 4.2:
            return SMOKE_MID
        return SMOKE_OUTER
    return None


def tool_pixel(tile: int, x: int, y: int) -> tuple[tuple[int, int, int], int]:
    """One texel of a tool/smoke sprite as (rgb, alpha), cutout style."""
    shape = _tool_shape(tile, x, y)
    if shape is None:
        return (0, 0, 0), 0
    return shape, 255


def color_for(tile: int, x: int, y: int) -> tuple[int, int, int]:
    # The Minecraft-style painters own the opaque materials; everything
    # they do not draw (cutouts, neutral grass/leaf layers, cracks, tools,
    # the fringe mask) keeps the painters below.
    painted = texture_painter.paint(tile, x, y)
    if painted is not None:
        return painted
    n = variation(x, y, tile + 1, 19)
    if tile in FACE_TILES:
        kind = FACE_TILES[tile]
        # Simple, crisp 16x16 pixel-art motifs designed to remain legible at
        # the Nano's small render size. No runtime texture cost is added.
        if kind == "sandstone_top":
            band = -18 if y in (0, 1, 7, 8, 14, 15) else 0
            grain = ((x * 5 + y * 3) % 13 == 0) * 10
            tone = (n - 9) + band + grain
            return tuple(max(0, min(255, c + tone)) for c in (218, 202, 151))
        if kind == "sandstone_bottom":
            tone = (n - 9) * 2
            seam = -17 if y in (0, 8, 15) else 0
            return tuple(max(0, min(255, c + tone + seam)) for c in (177, 153, 111))
        if kind == "crafting_top":
            seam = -32 if x in (0, 1, 14, 15) or y in (0, 1, 14, 15) else 0
            grid = -30 if x in (5, 10) or y in (5, 10) else 0
            # A compact 3x3 work grid cut into pale oak.
            cell = 11 if (x in (3, 4, 6, 7, 8, 9, 11, 12) and
                          y in (3, 4, 6, 7, 8, 9, 11, 12)) else 0
            return tuple(max(0, min(255, c + (n - 9) + seam + grid + cell))
                         for c in (174, 130, 78))
        if kind in ("crafting_side",):
            edge = -35 if x in (0, 15) or y in (0, 15) else 0
            tool = -38 if (x in (6, 7, 8) and y in range(4, 12)) else 0
            tool += -38 if (y in (4, 5, 10, 11) and x in range(4, 12)) else 0
            handle = 22 if (x in (8, 9) and y in range(7, 14)) else 0
            return tuple(max(0, min(255, c + (n - 9) * 2 + edge + tool + handle))
                         for c in (153, 103, 58))
        if kind == "furnace_top":
            vent = -55 if x in range(4, 12) and y in range(5, 11) else 0
            inner = -22 if x in (3, 12) or y in (4, 11) else 0
            return tuple(max(0, min(255, c + (n - 9) * 2 + vent + inner))
                         for c in (116, 116, 113))
        if kind in ("furnace_side", "lit_furnace_side"):
            tone = (n - 9) * 2
            seam = -24 if y in (0, 1, 14, 15) or x in (0, 15) else 0
            glow = 8 if kind == "lit_furnace_side" and (x + y) % 5 == 0 else 0
            return tuple(max(0, min(255, c + tone + seam + glow))
                         for c in (112, 112, 109))
        if kind in ("furnace_front", "lit_furnace_front"):
            rim = x < 3 or x > 12 or y < 3 or y > 12
            if rim:
                base = (119, 119, 116)
            else:
                mouth = x in range(5, 11) and y in range(5, 12)
                if kind == "lit_furnace_front" and mouth:
                    # Black oven mouth with a bright orange coal bed.
                    coal = y >= 9 and x in range(6, 10)
                    flame = y == 7 and x in (7, 8, 9)
                    base = (255, 139, 30) if coal or flame else (38, 30, 27)
                else:
                    base = (48, 43, 39) if mouth else (104, 104, 101)
            tone = (n - 9) if base[0] > 80 else 0
            return tuple(max(0, min(255, c + tone)) for c in base)
        if kind == "pumpkin_top":
            stem = x in range(6, 10) and y in range(5, 10)
            if stem:
                return (77, 111 + ((x + y) % 3) * 8, 42)
            ring = -28 if (x - 7) ** 2 + (y - 7) ** 2 > 40 else 0
            return tuple(max(0, min(255, c + (n - 9) * 2 + ring))
                         for c in (220, 119, 27))
        if kind == "pumpkin_side":
            rib = -28 if x in (1, 2, 7, 8, 13, 14) else 0
            edge = -18 if y in (0, 15) else 0
            return tuple(max(0, min(255, c + (n - 9) * 2 + rib + edge))
                         for c in (224, 119, 24))
        if kind == "jack_o_lantern_front":
            eye = y in (5, 6) and x in (4, 5, 10, 11)
            nose = y in (7, 8) and x in (7, 8)
            mouth = ((y == 9 and x in range(4, 12)) or
                     (y == 10 and x in (4, 7, 8, 11)) or
                     (y == 11 and x in range(5, 11)))
            if eye or nose or mouth:
                return (255, 221, 80)
            rib = -23 if x in (1, 2, 13, 14) else 0
            return tuple(max(0, min(255, c + (n - 9) * 2 + rib))
                         for c in (226, 119, 22))
        if kind == "dispenser_front":
            edge = x < 2 or x > 13 or y < 2 or y > 13
            inset = x in range(4, 12) and y in range(4, 12)
            hole = x in range(6, 10) and y in range(6, 10)
            base = (77, 77, 77) if edge else (135, 135, 132)
            if inset: base = (104, 104, 101)
            if hole: base = (49, 49, 49)
            tone = (n - 9) if not hole else 0
            return tuple(max(0, min(255, c + tone)) for c in base)

    if tile == 0:  # Grass top: neutral mottle, the biome tint colours it
        return grass_top_pixel(x, y, n)

    if tile == 1:  # Grass side: soil wearing a ragged neutral overhang
        return grass_side_pixel(x, y, n)

    if tile == 2:  # Dirt: warm clumpy earth, shared with the grass side
        return dirt_pixel(x, y)

    if tile == 126:  # Grass fringe mask: black, its alpha is the whole point
        return (0, 0, 0)

    if tile == 3:  # Stone: neutral grey with organic 2x2/1x1 mottled noise
        # Beta rock: coarse, mottled noise in 2-px clumps and 1-px grain with
        # 4-5 shades of grey — no continuous diagonal cracks or seams. Dark
        # pits deepened (-18 -> -26) so mountain faces in Beta_Mountain.png
        # read as crags rather than as flat concrete.
        patch = variation(x // 2, y // 2, 3, 7) - 3      # -3..+3
        grain = variation(x, y, 19, 5) - 2               # -2..+2
        tone = patch * 8 + grain * 5                     # -34..+34
        if variation(x // 2, (y + 1) // 2, 31, 9) == 0:
            tone -= 26                                   # dark indentation
        elif variation(x, y, 47, 13) == 0:
            tone += 14                                   # a lit fleck
        value = max(0, min(255, 125 + tone))
        return (value, value, value)

    if tile == 4:  # Wood side (vertical bark): rugged staggered ridges
        # The era's oak log is mid-dark brown, not orange: against the refs
        # the old (142, 102, 60) base rendered trunks grey-tan in sunlight.
        # The first Beta pass went to (114, 82, 48) with -38 grooves, which
        # read black under canopy shade on the 3D captures; (122, 88, 52)
        # with -32 grooves keeps the brown hue one step up without returning
        # to orange. Grooves stagger with y, giving rough tree bark.
        groove_col = (x + (y // 3) % 2) % 6
        is_groove = groove_col == 0
        groove = -32 if is_groove else (12 if groove_col in (2, 4) else 0)
        tone = (n - 9) * 2 + groove
        if (y * 3 + x) % 11 == 0:
            tone += 12  # bark fleck highlight
        elif (y + x * 3) % 7 == 0:
            tone -= 14  # bark indentation
        return (max(0, min(255, 122 + tone)),
                max(0, min(255, 88 + tone)),
                max(0, min(255, 52 + tone // 2)))

    if tile == 5:  # Wood top: outer bark border and concentric tree growth rings
        dx = x - 7.5
        dy = y - 7.5
        radius = math.sqrt(dx * dx + dy * dy)
        if radius >= 6.8:  # outer bark ring
            tone = (n - 9) * 2 - 24
            return (max(0, min(255, 128 + tone)),
                    max(0, min(255, 90 + tone)),
                    max(0, min(255, 54 + tone // 2)))
        ring = -20 if (int(radius * 1.5) % 2 == 0) else 10
        tone = (n - 9) * 2 + ring
        return (max(0, min(255, 190 + tone)),
                max(0, min(255, 148 + tone)),
                max(0, min(255, 96 + tone // 2)))

    if tile in CRACK_TILES:
        # One shared branching skeleton: later stages reveal more paths and
        # thicken them. Color follows the same mask as the alpha channel.
        stage = tile - 112  # 0..9
        if crack_mask(stage, x, y):
            return (16, 14, 12)
        return (0, 0, 0)  # transparent (alpha 0) via alpha_for

    if tile == 6:  # Leaves: neutral clustered foliage, the foliage tint colors it
        return leaf_detail_pixel(tile, x, y, n)

    if tile == 7:  # Oak planks: four horizontal rails, grain along, one knot
        return plank_pixel(x, y, n - 9)

    if tile == 8:  # Sand: pale, flat, almost speckless — the era's beaches
        # Beta sand is (219, 205, 158): the old (224, 212, 160) blew out to
        # paper next to water. Two faint grains of shell and shadow keep it
        # from going chapado.
        tone = n - 9
        if (x * 7 + y * 11) % 17 == 0:
            tone += 7
        if (x * 13 + y * 5) % 23 == 0:
            tone -= 9
        return (max(0, min(255, 219 + tone)),
                max(0, min(255, 205 + tone)),
                max(0, min(255, 158 + tone)))

    if tile == 9:  # Water: stepped wave bands, crisp retro blue
        return water_pixel(x, y, n - 9)

    if tile in TOOL_TILES:  # Beta tool + smoke sprites (dead cells reused)
        return tool_pixel(tile, x, y)[0]

    if tile >= 12:
        species = species_pixel(tile, x, y, n)
        if species is not None:
            return species
        base = NEW_BLOCK_COLORS.get(tile, (132, 126, 115))
        n = variation(x, y, tile + 1, 19) - 9
        special = special_color(tile, x, y, base, n)
        if special is not None:
            return special
        tone = n * 2
        if tile in ORE_BLOCKS:
            # Same hash-grown nuggets as ore_pixel, so every ore reads alike.
            # (Unreachable in practice: special_color owns these tiles.)
            color = ore_pixel(x, y, base, n, salt=tile)
        elif tile in STRIPED_BLOCKS:
            seam = -24 if y in (0, 7, 8, 15) else (10 if (x + y) % 7 == 0 else 0)
            color = tuple(max(0, min(255, c + tone + seam)) for c in base)
        else:
            color = tuple(max(0, min(255, c + tone)) for c in base)
        if tile in MOTIF_BLOCKS:
            # Crisp built-in motifs for small plants, rails and redstone details.
            if (x + 2 * y + tile) % 7 in (0, 1):
                color = tuple(max(0, min(255, c - 32)) for c in color)
        return color

    if tile == 10:  # Cobblestone: interlocking rounded stones with dark mortar
        return cobble_pixel(x, y, n - 9)

    # Tile 11: Coal Ore (stone base with coal mineral pockets)
    return ore_pixel(x, y, (38, 38, 40), n - 9, salt=11)


def main() -> None:
    width, height = COLS * TILE, ROWS * TILE
    pixels = bytearray()
    for y in range(height):
        for x in range(width):
            tile = (y // TILE) * COLS + x // TILE
            rgb = color_for(tile, x % TILE, y % TILE)
            a = alpha_for(tile, x % TILE, y % TILE, rgb)
            pixels.extend((rgb[0], rgb[1], rgb[2], a))
    header = (
        f"P7\nWIDTH {width}\nHEIGHT {height}\nDEPTH 4\n"
        f"MAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n"
    ).encode("ascii")
    output = Path(__file__).resolve().parents[1] / "assets" / "minenano-atlas.ppm"
    output.write_bytes(header + pixels)
    print(output)


if __name__ == "__main__":
    main()

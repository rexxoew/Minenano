#!/usr/bin/env python3
"""Generate a tiny, original 16x16-tile voxel texture atlas as binary PPM."""
from __future__ import annotations

import math
from pathlib import Path

TILE = 16
COLS = 4
ROWS = 2


def variation(x: int, y: int, salt: int, span: int) -> int:
    value = (x * 73 + y * 151 + x * y * 29 + salt * 199) & 0xFFFFFFFF
    value ^= value >> 13
    value = (value * 1274126177) & 0xFFFFFFFF
    value ^= value >> 16
    return value % span


def color_for(tile: int, x: int, y: int) -> tuple[int, int, int]:
    n = variation(x, y, tile + 1, 17)
    if tile == 0:  # grass top
        tone = n - 8
        if (x + 2 * y) % 13 == 0:
            tone -= 13
        return (max(0, 85 + tone), max(0, 145 + tone), max(0, 54 + tone // 2))
    if tile == 1:  # grassy dirt side
        if y < 3 or (y == 3 and (x * 5 + x // 3) % 7 < 3):
            tone = n - 8
            return (max(0, 72 + tone), max(0, 130 + tone), max(0, 47 + tone // 2))
        tone = n - 8
        if (x * 3 + y * 5) % 19 < 2:
            tone -= 18
        return (max(0, 132 + tone), max(0, 88 + tone), max(0, 51 + tone // 2))
    if tile == 2:  # dirt
        tone = n - 8
        return (max(0, 137 + tone), max(0, 91 + tone), max(0, 55 + tone // 2))
    if tile == 3:  # stone with sparse pixel flecks and seams
        tone = n - 8
        if (x + 2 * y) % 17 == 0:
            tone -= 19
        if (x * 3 + y) % 23 == 0:
            tone += 15
        return (max(0, 127 + tone), max(0, 130 + tone), max(0, 132 + tone))
    if tile == 4:  # vertical bark
        stripe = -18 if x % 5 == 0 else (8 if x % 5 == 1 else 0)
        tone = n - 8 + stripe
        return (max(0, 139 + tone), max(0, 94 + tone), max(0, 52 + tone // 2))
    if tile == 5:  # cut trunk end, concentric grain
        radius = math.sqrt((x - 7.5) ** 2 + (y - 7.5) ** 2)
        ring = -15 if int(radius * 1.7) % 4 == 0 else 0
        tone = n - 8 + ring
        return (max(0, 172 + tone), max(0, 124 + tone), max(0, 75 + tone // 2))
    if tile == 6:  # pixelated leaves
        cluster = variation(x // 2, y // 2, 11, 19)
        if cluster < 3:
            return (36, 88, 37)
        tone = n - 8
        return (max(0, 57 + tone), max(0, 124 + tone), max(0, 48 + tone // 2))
    # plank boards with alternating seams and occasional knots
    seam = -25 if y % 5 == 0 or ((y + 2) % 5 == 0 and x % 8 < 2) else 0
    knot = -13 if ((x - 4) ** 2 + (y - 7) ** 2 < 3 or
                   (x - 12) ** 2 + (y - 13) ** 2 < 2) else 0
    tone = n - 8 + seam + knot
    return (max(0, 187 + tone), max(0, 145 + tone), max(0, 93 + tone // 2))


def main() -> None:
    width, height = COLS * TILE, ROWS * TILE
    pixels = bytearray()
    for y in range(height):
        for x in range(width):
            tile = (y // TILE) * COLS + x // TILE
            pixels.extend(color_for(tile, x % TILE, y % TILE))
    header = f"P6\n{width} {height}\n255\n".encode("ascii")
    output = Path(__file__).resolve().parents[1] / "assets" / "minenano-atlas.ppm"
    output.write_bytes(header + pixels)
    print(output)


if __name__ == "__main__":
    main()

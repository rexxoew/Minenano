"""Atlas crack-mask checks: tiles 112..121 must be progressive transparent
masks drawn from the shared branching topology in the generator source."""

import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "scripts"))

from generate_texture_atlas import (  # noqa: E402
    COLS,
    CRACK_TILES,
    FACE_TILES,
    GRASS_FRINGE_TILE,
    ROWS,
    SMOKE_TILE,
    TOOL_AXE_TILE,
    TOOL_PICKAXE_TILE,
    TOOL_SHOVEL_TILE,
    TOOL_SWORD_TILE,
    TOOL_TILES,
    alpha_for,
    color_for,
    crack_mask,
    special_color,
    tool_pixel,
)


def check_new_sprites() -> int:
    # Existing tile indices must not move: the renderer uses fixed indices.
    if (COLS, ROWS) != (8, 16):
        print(f"atlas grid moved: COLS={COLS} ROWS={ROWS}")
        return 1
    if set(FACE_TILES) != set(range(97, 110)):
        print(f"face tiles moved: {sorted(FACE_TILES)}")
        return 1
    if set(CRACK_TILES) != set(range(112, 122)):
        print(f"crack tiles moved: {sorted(CRACK_TILES)}")
        return 1
    if GRASS_FRINGE_TILE != 126:
        print(f"fringe tile moved: {GRASS_FRINGE_TILE}")
        return 1
    # New sprites reuse only renderer-dead cells (crafting/furnace/pumpkin
    # render through face tiles, never through these indices).
    if TOOL_TILES != {
        TOOL_PICKAXE_TILE: "pickaxe",
        TOOL_AXE_TILE: "axe",
        TOOL_SHOVEL_TILE: "shovel",
        TOOL_SWORD_TILE: "sword",
        SMOKE_TILE: "smoke",
    } or set(TOOL_TILES) != {58, 61, 62, 86, 91}:
        print(f"tool tiles moved: {TOOL_TILES}")
        return 1
    for tile in TOOL_TILES:
        opaque = 0
        browns = 0
        steels = 0
        for y in range(16):
            for x in range(16):
                rgb, alpha = tool_pixel(tile, x, y)
                # color_for/alpha_for must agree with the sprite shape exactly.
                if color_for(tile, x, y) != rgb:
                    print(f"tile {tile}: color/shape mismatch at ({x}, {y})")
                    return 1
                if alpha_for(tile, x, y, rgb) != alpha:
                    print(f"tile {tile}: alpha/shape mismatch at ({x}, {y})")
                    return 1
                if alpha not in (0, 255):
                    print(f"tile {tile}: non-binary alpha at ({x}, {y})")
                    return 1
                if alpha == 255:
                    opaque += 1
                    if rgb in ((139, 90, 43), (104, 66, 30)):
                        browns += 1
                    if rgb in ((170, 170, 173), (224, 224, 227),
                               (76, 76, 80)):
                        steels += 1
                    if tile == SMOKE_TILE:
                        # Smoke is grey: channels nearly equal, mid to light.
                        if max(rgb) - min(rgb) > 8 or sum(rgb) < 3 * 140:
                            print(f"tile {tile}: smoke texel off-grey at "
                                  f"({x}, {y}): {rgb}")
                            return 1
        # Sprites, not squares: a silhouette on a transparent field.
        if not 20 <= opaque <= 150:
            print(f"tile {tile}: opaque count out of sprite range: {opaque}")
            return 1
        if tile != SMOKE_TILE and (browns < 6 or steels < 8):
            print(f"tile {tile}: handle/head too small "
                  f"(brown={browns} steel={steels})")
            return 1
        # Corners stay transparent so icons never show a filled square.
        for cx, cy in ((0, 0), (15, 0), (0, 15), (15, 15)):
            if tool_pixel(tile, cx, cy)[1] != 0:
                print(f"tile {tile}: corner ({cx}, {cy}) is opaque")
                return 1
    print(f"atlas tool/smoke sprites passed: {TOOL_TILES}")
    return 0


def main() -> int:
    coverage = []
    for tile in range(112, 122):
        stage = tile - 112
        count = 0
        for y in range(16):
            for x in range(16):
                base = special_color(tile, x, y, (0, 0, 0), 0)
                alpha = alpha_for(tile, x, y, base)
                on_mask = crack_mask(stage, x, y)
                # Alpha must follow the mask exactly, on and off the fissures.
                if on_mask != (alpha == 255):
                    print(f"tile {tile}: alpha/mask mismatch at ({x}, {y})")
                    return 1
                count += alpha == 255
        coverage.append(count)

    for a, b in zip(coverage, coverage[1:]):
        if a > b:
            print(f"coverage not monotonic: {coverage}")
            return 1
    if not (1 <= coverage[0] <= 25):
        print(f"stage 0 coverage out of range: {coverage[0]}")
        return 1
    if coverage[-1] < 64:
        print(f"stage 9 coverage too thin: {coverage[-1]}")
        return 1
    print(f"atlas crack-mask checks passed: coverage {coverage}")
    return check_new_sprites()


if __name__ == "__main__":
    sys.exit(main())

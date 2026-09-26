"""Atlas crack-mask checks: tiles 112..121 must be progressive transparent
masks drawn from the shared branching topology in the generator source."""

import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "scripts"))

from generate_texture_atlas import alpha_for, crack_mask, special_color  # noqa: E402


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
    return 0


if __name__ == "__main__":
    sys.exit(main())

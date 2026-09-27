#!/usr/bin/env python3
"""Pixel-level A/B comparison of two captures.

Prints the statistics the LOD1 post-fog-cap ritual asks for — differing pixel
count, percentage, maximum and mean delta, bounding box — and optionally writes
a difference image plus a JSON file so a harness can accumulate them.

usage: ppm_diff.py A.ppm B.ppm [--diff OUT.ppm] [--json OUT.json]
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ppm_to_png import load_image  # noqa: E402


def read_rgb(path: Path) -> tuple[int, int, bytes]:
    width, height, depth, pixels = load_image(path.read_bytes())
    if depth == 3:
        return width, height, pixels
    rgb = bytearray(width * height * 3)
    for i in range(width * height):
        rgb[i * 3:i * 3 + 3] = pixels[i * depth:i * depth + 3]
    return width, height, bytes(rgb)


def main() -> int:
    args = sys.argv[1:]
    diff_path: Path | None = None
    json_path: Path | None = None
    paths: list[Path] = []
    i = 0
    while i < len(args):
        if args[i] == "--diff" and i + 1 < len(args):
            diff_path = Path(args[i + 1])
            i += 2
        elif args[i] == "--json" and i + 1 < len(args):
            json_path = Path(args[i + 1])
            i += 2
        else:
            paths.append(Path(args[i]))
            i += 1
    if len(paths) != 2:
        print(__doc__)
        return 2

    wa, ha, a = read_rgb(paths[0])
    wb, hb, b = read_rgb(paths[1])
    if (wa, ha) != (wb, hb):
        print(f"size mismatch: {wa}x{ha} vs {wb}x{hb}")
        return 1

    total = wa * ha
    diff_count = 0
    max_delta = 0
    sum_delta = 0          # over differing pixels, per-channel abs
    sum_delta_frame = 0    # over the whole frame
    buckets = {1: 0, 2: 0, 4: 0, 8: 0, 16: 0, 32: 0}
    min_x, min_y, max_x, max_y = wa, ha, -1, -1
    diff_img = bytearray(total * 3) if diff_path else None

    for p in range(total):
        o = p * 3
        d0 = abs(a[o] - b[o])
        d1 = abs(a[o + 1] - b[o + 1])
        d2 = abs(a[o + 2] - b[o + 2])
        pixel_max = d0 if d0 > d1 else d1
        if d2 > pixel_max:
            pixel_max = d2
        if pixel_max == 0:
            continue
        diff_count += 1
        if pixel_max > max_delta:
            max_delta = pixel_max
        d_sum = d0 + d1 + d2
        sum_delta += d_sum
        sum_delta_frame += d_sum
        for threshold in buckets:
            if pixel_max >= threshold:
                buckets[threshold] += 1
        x = p % wa
        y = p // wa
        if x < min_x:
            min_x = x
        if y < min_y:
            min_y = y
        if x > max_x:
            max_x = x
        if y > max_y:
            max_y = y
        if diff_img is not None:
            # Heat: dim red for a 1-unit delta, saturated for 32 and above.
            level = min(255, pixel_max * 8)
            diff_img[o] = level
            diff_img[o + 1] = 0
            diff_img[o + 2] = 0

    mean_diff = (sum_delta / (diff_count * 3)) if diff_count else 0.0
    mean_frame = sum_delta_frame / (total * 3)
    stats = {
        "a": str(paths[0]),
        "b": str(paths[1]),
        "width": wa,
        "height": ha,
        "pixels_total": total,
        "pixels_diff": diff_count,
        "pct_diff": 100.0 * diff_count / total,
        "max_delta": max_delta,
        "mean_delta_diff": mean_diff,
        "mean_delta_frame": mean_frame,
        "bbox": [min_x, min_y, max_x, max_y] if diff_count else None,
        "buckets": {f"ge_{k}": v for k, v in sorted(buckets.items())},
    }

    print(f"pixels_total {total}")
    print(f"pixels_diff {diff_count}")
    print(f"pct_diff {stats['pct_diff']:.6f}")
    print(f"max_delta {max_delta}")
    print(f"mean_delta_diff {mean_diff:.6f}")
    print(f"mean_delta_frame {mean_frame:.6f}")
    print("bbox " + (
        f"{min_x} {min_y} {max_x} {max_y}" if diff_count else "-"))
    print("buckets " + " ".join(f"{k}={v}" for k, v in stats["buckets"].items()))

    if diff_path is not None and diff_img is not None:
        with diff_path.open("wb") as handle:
            handle.write(f"P6\n{wa} {ha}\n255\n".encode("ascii"))
            handle.write(bytes(diff_img))
        print(f"diff_image {diff_path}")
    if json_path is not None:
        json_path.write_text(json.dumps(stats, indent=2), encoding="utf-8")
        print(f"json {json_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

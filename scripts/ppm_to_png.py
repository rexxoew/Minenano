#!/usr/bin/env python3
from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path


def chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def main() -> None:
    if len(sys.argv) not in (3, 4):
        raise SystemExit("usage: ppm_to_png.py SOURCE.ppm DEST.png [integer-scale]")
    source, destination = map(Path, sys.argv[1:3])
    scale = int(sys.argv[3]) if len(sys.argv) == 4 else 1
    if not 1 <= scale <= 32:
        raise ValueError("scale must be between 1 and 32")
    data = source.read_bytes()
    header, dimensions, depth, pixels = data.split(b"\n", 3)
    width, height = dimensions.split()
    if header != b"P6" or depth != b"255" or len(pixels) != int(width) * int(height) * 3:
        raise ValueError("expected a binary P6 PPM image")
    w, h = int(width), int(height)
    expanded_rows = []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            offset = (y * w + x) * 3
            row.extend(pixels[offset:offset + 3] * scale)
        scanline = b"\0" + row
        expanded_rows.extend([scanline] * scale)
    rows = b"".join(expanded_rows)
    output_width, output_height = w * scale, h * scale
    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", output_width, output_height, 8, 2, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))
    destination.write_bytes(png)
    print(destination)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path


def chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def main() -> None:
    source, destination = map(Path, sys.argv[1:3])
    data = source.read_bytes()
    header, dimensions, depth, pixels = data.split(b"\n", 3)
    width, height = dimensions.split()
    if header != b"P6" or depth != b"255" or len(pixels) != int(width) * int(height) * 3:
        raise ValueError("expected a binary P6 PPM image")
    w, h = int(width), int(height)
    rows = b"".join(b"\0" + pixels[y * w * 3:(y + 1) * w * 3] for y in range(h))
    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))
    destination.write_bytes(png)
    print(destination)


if __name__ == "__main__":
    main()

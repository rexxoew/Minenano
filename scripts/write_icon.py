#!/usr/bin/env python3
"""Create the tiny original icon used in the OPK; needs only Python stdlib.

Usage: write_icon.py [output.png] [--debug]

With no arguments the historical behaviour is unchanged: the icon is written to
build/opk/minenano.png. The diagnostic OPK passes its own path so the two
stages never fight over one file, and --debug adds an amber frame around the
art so the Auto Debug entry cannot be mistaken for the game in the launcher
list at 32x32.
"""
from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path


def chunk(kind: bytes, data: bytes) -> bytes:
    return (struct.pack(">I", len(data)) + kind + data +
            struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))


def main() -> None:
    arguments = [a for a in sys.argv[1:]]
    debug = '--debug' in arguments
    paths = [a for a in arguments if not a.startswith('--')]
    width = height = 32
    rows = []
    for y in range(height):
        row = bytearray([0])
        for x in range(width):
            color = (32, 55, 74, 255)
            if 7 <= x < 25 and 6 <= y < 26:
                color = (65, 133, 57, 255)
            if 7 <= y < 17 and 15 <= x < 25:
                color = (117, 186, 65, 255)
            if 15 <= y < 26 and 7 <= x < 16:
                color = (55, 112, 49, 255)
            if 15 <= y < 26 and 16 <= x < 25:
                color = (105, 77, 42, 255)
            if (x, y) in {(15, 6), (16, 6), (7, 16), (24, 16),
                           (15, 25), (16, 25)}:
                color = (215, 212, 160, 255)
            if debug and (x in (0, 1, width - 2, width - 1) or
                          y in (0, 1, height - 2, height - 1)):
                color = (214, 138, 42, 255)
            row.extend(color)
        rows.append(bytes(row))
    raw = b"".join(rows)
    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    if paths:
        output = Path(paths[0])
    else:
        output = (Path(__file__).resolve().parents[1] / "build" / "opk" /
                  "minenano.png")
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(png)
    print(output)


if __name__ == "__main__":
    main()

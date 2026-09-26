#!/usr/bin/env python3
from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path


def chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def load_image(data: bytes) -> tuple[int, int, int, bytes]:
    """Return (width, height, channels, raw samples) for P6 PPM or P7 PAM."""
    if data.startswith(b"P6"):
        header, dimensions, depth, pixels = data.split(b"\n", 3)
        width_s, height_s = dimensions.split()
        if header != b"P6" or depth != b"255":
            raise ValueError("expected a binary P6 PPM image")
        w, h = int(width_s), int(height_s)
        if len(pixels) != w * h * 3:
            raise ValueError("P6 pixel count mismatch")
        return w, h, 3, pixels
    if data.startswith(b"P7"):
        header, rest = data.split(b"\n", 1)
        fields: dict[str, str] = {}
        body_start = 0
        pos = 0
        while True:
            nl = rest.find(b"\n", pos)
            if nl < 0:
                raise ValueError("truncated P7 header")
            line = rest[pos:nl]
            pos = nl + 1
            if line == b"ENDHDR":
                body_start = pos
                break
            key, _, value = line.partition(b" ")
            fields[key.decode("ascii")] = value.decode("ascii")
        w = int(fields["WIDTH"])
        h = int(fields["HEIGHT"])
        depth = int(fields.get("DEPTH", "4"))
        if fields.get("TUPLTYPE", "RGB_ALPHA") not in ("RGB_ALPHA", "RGB"):
            raise ValueError("expected RGB or RGB_ALPHA PAM")
        if depth not in (3, 4):
            raise ValueError("DEPTH must be 3 or 4")
        pixels = rest[body_start:]
        if len(pixels) != w * h * depth:
            raise ValueError("P7 pixel count mismatch")
        return w, h, depth, pixels
    raise ValueError("expected P6 PPM or P7 PAM source")


def main() -> None:
    if len(sys.argv) not in (3, 4):
        raise SystemExit("usage: ppm_to_png.py SOURCE.ppm DEST.png [integer-scale]")
    source, destination = map(Path, sys.argv[1:3])
    scale = int(sys.argv[3]) if len(sys.argv) == 4 else 1
    if not 1 <= scale <= 32:
        raise ValueError("scale must be between 1 and 32")
    w, h, depth, pixels = load_image(source.read_bytes())
    expanded_rows = []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            offset = (y * w + x) * depth
            sample = pixels[offset:offset + 3]
            if depth == 4 and pixels[offset + 3] < 128:
                # Checker so cutout holes are visible in previews.
                on = ((x + y) & 1) == 0
                sample = bytes((48, 48, 48) if on else (32, 32, 32))
            row.extend(sample * scale)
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

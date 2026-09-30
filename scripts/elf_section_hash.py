#!/usr/bin/env python3
"""Print the SHA-256 of each named ELF section, so two builds can be compared
section by section instead of as whole files.

Motivation: a change that swaps the *values* of a constant table but not the
code that reads it must leave `.text` byte-identical and may only move
`.rodata`. Comparing whole object files cannot show that — the differing data
makes them differ anyway. Comparing `.text` alone can.

usage: elf_section_hash.py FILE [SECTION ...]
       (default sections: .text .rodata)
"""
from __future__ import annotations

import hashlib
import struct
import sys
from pathlib import Path


def sections(data: bytes):
    """Yield (name, offset, size) for every section of a 32/64-bit ELF."""
    if data[:4] != b"\x7fELF":
        raise ValueError("not an ELF file")
    is64 = data[4] == 2
    little = data[5] == 1
    endian = "<" if little else ">"
    if is64:
        e_shoff, = struct.unpack_from(endian + "Q", data, 0x28)
        e_shentsize, e_shnum, e_shstrndx = struct.unpack_from(
            endian + "HHH", data, 0x3A)
        sh_fmt, sh_size = endian + "IIQQQQIIQQ", 64
    else:
        e_shoff, = struct.unpack_from(endian + "I", data, 0x20)
        e_shentsize, e_shnum, e_shstrndx = struct.unpack_from(
            endian + "HHH", data, 0x2E)
        sh_fmt, sh_size = endian + "IIIIIIIIII", 40

    headers = []
    for i in range(e_shnum):
        base = e_shoff + i * e_shentsize
        fields = struct.unpack_from(sh_fmt, data, base)
        # name, type, flags, addr, offset, size, link, info, align, entsize
        headers.append((fields[0], fields[4], fields[5]))
    strtab_off, strtab_size = headers[e_shstrndx][1], headers[e_shstrndx][2]
    strtab = data[strtab_off:strtab_off + strtab_size]
    for name_off, offset, size in headers:
        end = strtab.find(b"\0", name_off)
        name = strtab[name_off:end].decode("utf-8", "replace")
        yield name, offset, size
    del sh_size


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    path = Path(sys.argv[1])
    wanted = sys.argv[2:] or [".text", ".rodata"]
    data = path.read_bytes()
    found = {}
    for name, offset, size in sections(data):
        if name in wanted:
            found[name] = (offset, size)
    print("%s" % path)
    for name in wanted:
        if name not in found:
            print("  %-10s ABSENT" % name)
            continue
        offset, size = found[name]
        digest = hashlib.sha256(data[offset:offset + size]).hexdigest()
        print("  %-10s %8d bytes  %s" % (name, size, digest))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

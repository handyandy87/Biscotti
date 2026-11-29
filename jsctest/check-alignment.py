#!/usr/bin/env python3
"""Fails the build when a section asks for more alignment than the Cafe OS loader gives it.

elf2rpl tells the loader to align text to 32 bytes, data to 4 KiB and the loader's own sections
to 32 bytes, and the loader then places every section at its segment's base plus the section's
offset in the segment. A section that needs more than its segment's alignment ends up misaligned,
and the loader refuses the whole RPX with error 160-2203.

  check-alignment.py file.elf

Deletes the ELF when it finds one, so elf2rpl never turns it into an RPX.
"""
import os
import struct
import sys

SHF_ALLOC = 0x2
SHF_EXECINSTR = 0x4
TEXT_ALIGN, DATA_ALIGN, LOAD_ALIGN = 32, 4096, 32
# wut's linker script puts the loader's sections (imports, exports, symbols) up here.
LOAD_BASE = 0xC0000000


def sections(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 2:
        sys.exit(f"{path}: not a 32-bit big-endian ELF")
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    headers = [struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    strtab_offset = headers[shstrndx][4]
    for name, _type, flags, addr, _offset, size, _link, _info, align, _entsize in headers:
        end = data.index(b"\0", strtab_offset + name)
        yield data[strtab_offset + name:end].decode(), flags, addr, size, align


def main():
    path = sys.argv[1]
    bad = []
    for name, flags, addr, size, align in sections(path):
        if not flags & SHF_ALLOC or not size:
            continue
        if addr >= LOAD_BASE:
            segment, limit = "load", LOAD_ALIGN
        elif flags & SHF_EXECINSTR:
            segment, limit = "text", TEXT_ALIGN
        else:
            segment, limit = "data", DATA_ALIGN
        if align > limit:
            bad.append(f"  {name}: aligned to {align}, but the loader only aligns {segment} to {limit}")
    if bad:
        print(f"{path}: the Cafe OS loader would refuse this:", file=sys.stderr)
        print("\n".join(bad), file=sys.stderr)
        os.remove(path)
        sys.exit(1)


main()

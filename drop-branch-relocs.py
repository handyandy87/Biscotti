#!/usr/bin/env python3
"""Drops the branch relocations that point back into the section they sit in, in place.

--emit-relocs keeps a relocation for every branch the linker resolved. An R_PPC_REL24 whose symbol
is in the same section as the branch gives the same displacement wherever the loader puts that
section, since both ends move together, so the loader rewrites the word the linker already wrote.
The loader still inflates every one of them in its code area, and in a big app they're most of
.rela.text. This keeps the rest: branches to other sections, to imports and to weak symbols, and
every other relocation type.

  drop-branch-relocs.py file.elf

Shrinks each relocation section's size in its header and zeroes the tail, so elf2rpl reads only
what's left. Running it again finds nothing more to drop. Prints one line:

  branch relocations: dropped 1087755 of 1556406 in .rela.text
"""
import struct
import sys

SHT_SYMTAB = 2
SHT_RELA = 4
SHF_EXECINSTR = 0x4
R_PPC_REL24 = 10
RELA = 12


def section_headers(f):
    head = f.read(0x34)
    if head[:4] != b"\x7fELF" or head[4] != 1 or head[5] != 2:
        return None
    shoff, = struct.unpack_from(">I", head, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", head, 0x2E)
    f.seek(shoff)
    table = f.read(shentsize * shnum)
    headers = [list(struct.unpack_from(">IIIIIIIIII", table, i * shentsize)) for i in range(shnum)]
    return headers, shoff, shentsize, shstrndx


def read(f, offset, size):
    f.seek(offset)
    return f.read(size)


def symbol_sections(f, symtab):
    data = read(f, symtab[4], symtab[5])
    entsize = symtab[9] or 16
    return [struct.unpack_from(">H", data, i + 14)[0] for i in range(0, len(data), entsize)]


def keep(relocs, target, shndx):
    kept = bytearray()
    for i in range(0, len(relocs), RELA):
        info, = struct.unpack_from(">I", relocs, i + 4)
        if info & 0xFF == R_PPC_REL24 and shndx[info >> 8] == target:
            continue
        kept += relocs[i:i + RELA]
    return bytes(kept)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = sys.argv[1]
    lines = []
    with open(path, "r+b") as f:
        table = section_headers(f)
        if table is None:
            sys.exit(f"{path}: not a 32-bit big-endian ELF")
        headers, shoff, shentsize, shstrndx = table
        names = read(f, headers[shstrndx][4], headers[shstrndx][5])
        tables = {}
        for index, header in enumerate(headers):
            sh_type, size, link, info = header[1], header[5], header[6], header[7]
            if sh_type != SHT_RELA or info >= len(headers) or not headers[info][2] & SHF_EXECINSTR:
                continue
            if headers[link][1] != SHT_SYMTAB:
                continue
            if link not in tables:
                tables[link] = symbol_sections(f, headers[link])
            relocs = read(f, header[4], size)
            kept = keep(relocs, info, tables[link])
            name = names[header[0]:names.index(b"\0", header[0])].decode()
            lines.append(f"branch relocations: dropped {(size - len(kept)) // RELA} of {size // RELA} in {name}")
            if len(kept) == size:
                continue
            f.seek(header[4])
            f.write(kept + bytes(size - len(kept)))
            header[5] = len(kept)
            f.seek(shoff + index * shentsize + 20)
            f.write(struct.pack(">I", len(kept)))
    print("\n".join(lines) if lines else "branch relocations: no relocations in code sections")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Zeroes the symbol names in an RPX's .strtab so the section compresses to almost nothing.

  slim-rpx.py in.rpx out.rpx

The loader reads the whole file from the SD card, and .strtab is 5 MB of the engine apps' 46 MB. It
has to keep its size, since .symtab (which the relocations use for their values) points into it by
offset, so only the text of the names goes. A name stays when its symbol isn't in .text, .rodata,
.data, .bss or .eh_frame: imports, exports and the special symbols. The unslimmed ELF is what
addr2line reads for a crash.

The sections after .strtab move down in the file, and its CRC entry in the CRC section is redone
(the CRC covers the inflated bytes). The output is read back and every section's CRC checked.
"""
import struct
import sys
import zlib

SHT_SYMTAB = 2
SHT_STRTAB = 3
SHT_RPL_CRCS = 0x80000003
SHF_RPL_ZLIB = 0x08000000
SHF_ALLOC = 0x2
CODE_DATA_SECTIONS = (".text", ".rodata", ".data", ".bss", ".eh_frame")
LEVEL = 6


class RpxError(Exception):
    pass


class Section:
    def __init__(self, index, fields):
        (self.name_offset, self.type, self.flags, self.addr, self.offset, self.size, self.link,
         self.info, self.align, self.entsize) = fields
        self.index = index
        self.name = ""

    def pack(self):
        return struct.pack(">IIIIIIIIII", self.name_offset, self.type, self.flags, self.addr, self.offset,
                           self.size, self.link, self.info, self.align, self.entsize)


def read_sections(data):
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 2:
        raise RpxError("not a 32-bit big-endian ELF")
    shoff, = struct.unpack(">I", data[0x20:0x24])
    shentsize, shnum, shstrndx = struct.unpack(">HHH", data[0x2e:0x34])
    if shentsize != 40 or not shnum or shoff + shnum * 40 > len(data):
        raise RpxError("bad section table")
    sections = [Section(i, struct.unpack(">IIIIIIIIII", data[shoff + i * 40:shoff + i * 40 + 40])) for i in range(shnum)]
    names = section_data(data, sections[shstrndx])
    for s in sections:
        end = names.index(b"\0", s.name_offset)
        s.name = names[s.name_offset:end].decode("ascii", "replace")
    return shoff, sections


def section_data(data, s):
    """The inflated bytes of a section."""
    raw = data[s.offset:s.offset + s.size]
    if len(raw) != s.size:
        raise RpxError("section %d runs past the file" % s.index)
    if s.flags & SHF_RPL_ZLIB:
        inflated, = struct.unpack(">I", raw[:4])
        out = zlib.decompress(raw[4:])
        if len(out) != inflated:
            raise RpxError("section %d inflates to the wrong size" % s.index)
        return out
    return raw


def section_crc(data, s):
    return zlib.crc32(section_data(data, s)) & 0xffffffff


def check_crcs(data, sections):
    """Every section's CRC against the CRC section's entry for it."""
    crc_section = next((s for s in sections if s.type == SHT_RPL_CRCS), None)
    if not crc_section or crc_section.flags & SHF_RPL_ZLIB:
        raise RpxError("no plain CRC section")
    table = struct.unpack(">%dI" % (crc_section.size // 4), data[crc_section.offset:crc_section.offset + crc_section.size])
    for s in sections:
        if s.type == 8 or not s.size or s is crc_section or s.index >= len(table):
            continue
        if s.type == 0x80000004:
            continue
        if section_crc(data, s) != table[s.index]:
            raise RpxError("CRC of section %d (%s) is wrong" % (s.index, s.name))
    return crc_section, table


def slim_names(strtab, symtab, sections):
    """strtab with every name zeroed that no kept symbol points at."""
    keep = bytearray(len(strtab))
    keep[0] = 1
    for position in range(0, len(symtab) - 15, 16):
        name, _value, _size, _info, _other, shndx = struct.unpack(">IIIBBH", symtab[position:position + 16])
        in_code = shndx < len(sections) and sections[shndx].name in CODE_DATA_SECTIONS
        if not name or in_code:
            continue
        if name >= len(strtab):
            raise RpxError("a symbol's name points past .strtab")
        end = strtab.index(b"\0", name) + 1
        keep[name:end] = b"\x01" * (end - name)
    return bytes(b if keep[i] else 0 for i, b in enumerate(strtab))


def slim(data):
    """The slimmed file's bytes and (strtab bytes before, after). Raises RpxError if it can't."""
    shoff, sections = read_sections(data)
    original = read_sections(data)[1]
    strtab = next((s for s in sections if s.name == ".strtab" and s.type == SHT_STRTAB), None)
    symtab = next((s for s in sections if s.type == SHT_SYMTAB), None)
    if not strtab or not symtab or symtab.link != strtab.index:
        raise RpxError("no .symtab with a .strtab")
    if not strtab.flags & SHF_RPL_ZLIB:
        raise RpxError(".strtab isn't compressed")
    crc_section, table = check_crcs(data, sections)

    inflated = section_data(data, strtab)
    slimmed = slim_names(inflated, section_data(data, symtab), sections)
    stored = struct.pack(">I", len(slimmed)) + zlib.compress(slimmed, LEVEL)
    if len(stored) >= strtab.size:
        return data, (strtab.size, strtab.size)
    delta = strtab.size - len(stored)

    after = strtab.offset + strtab.size
    out = bytearray(data[:strtab.offset] + stored + data[after:])
    for s in sections:
        if s.size and s.type != 8 and s.offset > strtab.offset:
            s.offset -= delta
    if shoff > strtab.offset:
        shoff -= delta
        out[0x20:0x24] = struct.pack(">I", shoff)
    strtab.size = len(stored)
    new_crc = zlib.crc32(slimmed) & 0xffffffff
    for s in sections:
        out[shoff + s.index * 40:shoff + s.index * 40 + 40] = s.pack()
    entry = crc_section.offset + strtab.index * 4
    out[entry:entry + 4] = struct.pack(">I", new_crc)

    out = bytes(out)
    _shoff, check_sections = read_sections(out)
    check_crcs(out, check_sections)
    for old, new in zip(original, check_sections):
        if old.index != strtab.index and old.type not in (8, SHT_RPL_CRCS) and old.size and section_data(data, old) != section_data(out, new):
            raise RpxError("section %d changed" % old.index)
    return out, (len(stored) + delta, len(stored))


def main(argv):
    if len(argv) != 3:
        sys.stderr.write(__doc__)
        return 2
    with open(argv[1], "rb") as f:
        data = f.read()
    try:
        out, (before, after) = slim(data)
    except RpxError as error:
        sys.stderr.write("slim-rpx: %s\n" % error)
        return 1
    with open(argv[2], "wb") as f:
        f.write(out)
    print("slim-rpx: .strtab %d to %d bytes, file %d to %d" % (before, after, len(data), len(out)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

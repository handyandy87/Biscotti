#!/usr/bin/env python3
"""Tests for slim-rpx.py on small RPX files built here.

  python3 slim-rpx-test.py
"""
import importlib.util
import os
import struct
import unittest
import zlib

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("slim_rpx", os.path.join(here, "slim-rpx.py"))
slim = importlib.util.module_from_spec(spec)
spec.loader.exec_module(slim)

ZLIB = slim.SHF_RPL_ZLIB


def compress(raw):
    return struct.pack(">I", len(raw)) + zlib.compress(raw, 6)


def symbol(name, shndx):
    return struct.pack(">IIIBBH", name, 0x02000000, 4, 0x12, 0, shndx)


def build_rpx(trailing_after_strtab=True):
    """sections: 0 null, 1 .text, 2 .symtab, 3 .strtab, 4 .shstrtab, 5 CRCs, 6 .dimport. The
    .strtab holds a name for a function in .text, one for an import and one for an absolute."""
    names = b"\0.text\0.symtab\0.strtab\0.shstrtab\0.dimport_x\0"
    offset = lambda text: names.index(text + b"\0")
    strtab = b"\0" + b"cairo_fill\0" + b"OSReport\0" + b"ABS_THING\0" + b"".join(b"name_%d\0" % (n * 7919 % 100003) for n in range(4000))
    fill = strtab.index(b"cairo_fill")
    imp = strtab.index(b"OSReport")
    absolute = strtab.index(b"ABS_THING")
    symtab = symbol(0, 0) + symbol(fill, 1) + symbol(imp, 6) + symbol(absolute, 0xfff1)
    text = bytes(range(256)) * 20
    contents = {
        1: (1, 0x8000006, text, True),
        2: (2, 0x8000002, symtab, True),
        3: (3, 0x8000002, strtab, True),
        4: (3, 0x8000002, names, True),
        6: (0x80000002, 0x8000002, b"import data " * 3, True),
    }
    body = {}
    crcs = [0] * 7
    for index, (_type, _flags, raw, compressed) in contents.items():
        body[index] = compress(raw) if compressed else raw
        crcs[index] = zlib.crc32(raw) & 0xffffffff
    crc_data = struct.pack(">7I", *crcs)
    headers = [bytes(40)]
    layout = 64 + 7 * 40
    position = layout + len(crc_data)
    blob = b""
    order = [1, 2, 3, 4, 6] if trailing_after_strtab else [3, 1, 2, 4, 6]
    offsets = {}
    for index in order:
        offsets[index] = position + len(blob)
        blob += body[index]
    section_names = {1: ".text", 2: ".symtab", 3: ".strtab", 4: ".shstrtab", 6: ".dimport_x"}
    for index in range(1, 7):
        if index == 5:
            headers.append(struct.pack(">IIIIIIIIII", 0, slim.SHT_RPL_CRCS, 0, 0, layout, len(crc_data), 0, 0, 4, 4))
            continue
        kind, flags, raw, _ = contents[index]
        link = 3 if index == 2 else 0
        headers.append(struct.pack(">IIIIIIIIII", offset(section_names[index].encode()), kind, flags, 0xc0000000 + index * 0x1000,
                                   offsets[index], len(body[index]), link, 0, 4, 16 if index == 2 else 0))
    header = bytearray(52)
    header[0:4] = b"\x7fELF"
    header[4] = 1
    header[5] = 2
    header[0x20:0x24] = struct.pack(">I", 64)
    header[0x2e:0x34] = struct.pack(">HHH", 40, 7, 4)
    header = bytes(header) + bytes(12)
    return header + b"".join(headers) + crc_data + blob, (fill, imp, absolute)


class SlimRpxTest(unittest.TestCase):
    def test_zeroes_code_names_and_keeps_the_rest(self):
        data, (fill, imp, absolute) = build_rpx()
        out, (before, after) = slim.slim(data)
        self.assertLess(len(out), len(data) - 100)
        self.assertEqual(len(data) - len(out), before - after)
        _shoff, sections = slim.read_sections(out)
        strtab = slim.section_data(out, sections[3])
        self.assertEqual(strtab[fill:fill + 10], bytes(10))
        self.assertEqual(strtab[imp:imp + 8], b"OSReport")
        self.assertEqual(strtab[absolute:absolute + 9], b"ABS_THING")

    def test_everything_else_is_unchanged(self):
        data, _ = build_rpx()
        out, _ = slim.slim(data)
        _a, before = slim.read_sections(data)
        _b, after = slim.read_sections(out)
        for old, new in zip(before, after):
            self.assertEqual((old.name, old.type, old.flags, old.addr), (new.name, new.type, new.flags, new.addr))
            if old.index != 3 and old.type != slim.SHT_RPL_CRCS:
                self.assertEqual(slim.section_data(data, old), slim.section_data(out, new))
        slim.check_crcs(out, after)

    def test_a_strtab_before_the_other_sections_moves_them(self):
        data, _ = build_rpx(trailing_after_strtab=False)
        out, _ = slim.slim(data)
        _shoff, sections = slim.read_sections(out)
        slim.check_crcs(out, sections)
        self.assertEqual(slim.section_data(out, sections[1]), bytes(range(256)) * 20)

    def test_slimming_twice_changes_nothing_more(self):
        data, _ = build_rpx()
        once, _ = slim.slim(data)
        twice, _ = slim.slim(once)
        self.assertEqual(once, twice)

    def test_a_bad_crc_is_refused(self):
        data, _ = build_rpx()
        bad = bytearray(data)
        _shoff, sections = slim.read_sections(data)
        crc_section = next(s for s in sections if s.type == slim.SHT_RPL_CRCS)
        bad[crc_section.offset + 4] ^= 1
        with self.assertRaises(slim.RpxError):
            slim.slim(bytes(bad))

    def test_a_file_that_isnt_an_elf_is_refused(self):
        with self.assertRaises(slim.RpxError):
            slim.slim(b"not an rpx" * 20)


if __name__ == "__main__":
    unittest.main()

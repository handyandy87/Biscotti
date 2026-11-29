#!/usr/bin/env python3
"""Tests for drop-branch-relocs.py on small ELFs, and a replay of the loader's R_PPC_REL24 and
ADDR16 rules that checks the text comes out the same with the dropped entries or without them.

  python3 drop-branch-relocs-test.py
"""
import contextlib
import importlib.util
import io
import os
import struct
import sys
import tempfile
import unittest

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("drop_branch_relocs", os.path.join(here, "drop-branch-relocs.py"))
drop = importlib.util.module_from_spec(spec)
spec.loader.exec_module(drop)

SHT_PROGBITS = 1
SHT_SYMTAB = 2
SHT_STRTAB = 3
SHT_RELA = 4
ALLOC_EXEC = 0x6
ALLOC_WRITE = 0x3
R_PPC_ADDR16_LO = 4
R_PPC_ADDR16_HA = 6
R_PPC_REL24 = 10
TEXT = 0x02000000
DATA = 0x10000000
TEXT_INDEX, DATA_INDEX, SYMTAB_INDEX = 1, 2, 3


def branch(at, to):
    return 0x48000001 | ((to - at) & 0x3FFFFFC)


def build(relocs, text_words, rela_target=TEXT_INDEX):
    """An ELF with .text, .data, a symbol table and a relocation section for `rela_target`.
    Symbol 1 is .text's start, 2 is 0x40 into .text, 3 is in .data and 4 is undefined."""
    text = b"".join(struct.pack(">I", w) for w in text_words)
    data = bytes(16)
    symbols = bytes(16)
    for value, shndx in ((TEXT, TEXT_INDEX), (TEXT + 0x40, TEXT_INDEX), (DATA, DATA_INDEX), (0, 0)):
        symbols += struct.pack(">IIIBBH", 0, value, 0, 0x12, 0, shndx)
    rela = b"".join(struct.pack(">IIi", *r) for r in relocs)
    names = b"\0.text\0.data\0.symtab\0.rela.text\0.shstrtab\0"
    bodies = [text, data, symbols, rela, names]
    offsets, body = [], b""
    for b in bodies:
        offsets.append(0x34 + len(body))
        body += b
    shoff = 0x34 + len(body)
    headers = [
        (0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
        (1, SHT_PROGBITS, ALLOC_EXEC, TEXT, offsets[0], len(text), 0, 0, 32, 0),
        (7, SHT_PROGBITS, ALLOC_WRITE, DATA, offsets[1], len(data), 0, 0, 4, 0),
        (13, SHT_SYMTAB, 0, 0, offsets[2], len(symbols), 5, 1, 4, 16),
        (21, SHT_RELA, 0x40, 0, offsets[3], len(rela), SYMTAB_INDEX, rela_target, 4, 12),
        (32, SHT_STRTAB, 0, 0, offsets[4], len(names), 0, 0, 1, 0),
    ]
    head = b"\x7fELF\x01\x02\x01" + bytes(9) + struct.pack(">HHI", 2, 20, 1)
    head += struct.pack(">III", 0, 0, shoff) + struct.pack(">IHHHHHH", 0, 0x34, 0, 0, 40, len(headers), 5)
    return head + body + b"".join(struct.pack(">IIIIIIIIII", *h) for h in headers)


def sections(path):
    with open(path, "rb") as f:
        data = f.read()
    shoff, = struct.unpack_from(">I", data, 0x20)
    headers = [struct.unpack_from(">IIIIIIIIII", data, shoff + i * 40) for i in range(6)]
    return data, headers


def relocations(path):
    data, headers = sections(path)
    rela = headers[4]
    return [struct.unpack_from(">IIi", data, rela[4] + i) for i in range(0, rela[5], 12)]


def place(path, text_base, data_base):
    """The text after the loader applies every relocation with .text at `text_base` and .data at
    `data_base`, the way LiCpu_RelocAdd does for REL24, ADDR16_LO and ADDR16_HA."""
    data, headers = sections(path)
    text = bytearray(data[headers[1][4]:headers[1][4] + headers[1][5]])
    bases = {TEXT_INDEX: text_base, DATA_INDEX: data_base, 0: 0}
    symtab = headers[3]
    for offset, info, addend in relocations(path):
        sym = symtab[4] + (info >> 8) * 16
        value, = struct.unpack_from(">I", data, sym + 4)
        shndx, = struct.unpack_from(">H", data, sym + 14)
        if shndx:
            value = value - headers[shndx][3] + bases[shndx]
        value = (value + addend) & 0xFFFFFFFF
        at = offset - TEXT
        target = text_base + at
        word, = struct.unpack_from(">I", text, at & ~3)
        if info & 0xFF == R_PPC_REL24:
            struct.pack_into(">I", text, at, (word & 0xFC000003) | ((value - target) & 0x3FFFFFC))
        elif info & 0xFF == R_PPC_ADDR16_LO:
            struct.pack_into(">H", text, at, value & 0xFFFF)
        elif info & 0xFF == R_PPC_ADDR16_HA:
            struct.pack_into(">H", text, at, ((value + 0x8000) >> 16) & 0xFFFF)
    return bytes(text)


class Drop(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def write(self, elf):
        path = os.path.join(self.tmp.name, "app.elf")
        with open(path, "wb") as f:
            f.write(elf)
        return path

    def run_drop(self, path):
        out = io.StringIO()
        argv = sys.argv
        sys.argv = ["drop-branch-relocs.py", path]
        try:
            with contextlib.redirect_stdout(out):
                drop.main()
        finally:
            sys.argv = argv
        return out.getvalue()

    def app(self, rela_target=TEXT_INDEX):
        # 0x00: bl to 0x40 through symbol 2, 0x04: bl to .text + 0x10 through the section start,
        # 0x08: bl to .data, 0x0c: bl to an undefined weak, 0x10-0x14: lis/addi of .data,
        # 0x18: an ADDR16_HA against .text.
        words = [branch(0x00, 0x40), branch(0x04, 0x10), 0x48000001, 0x48000001,
                 0x3D601000, 0x396B0000, 0x3D800200] + [0x60000000] * 13
        relocs = [
            (TEXT + 0x00, 2 << 8 | R_PPC_REL24, 0),
            (TEXT + 0x04, 1 << 8 | R_PPC_REL24, 0x10),
            (TEXT + 0x08, 3 << 8 | R_PPC_REL24, 0),
            (TEXT + 0x0C, 4 << 8 | R_PPC_REL24, 0),
            (TEXT + 0x12, 3 << 8 | R_PPC_ADDR16_HA, 0),
            (TEXT + 0x16, 3 << 8 | R_PPC_ADDR16_LO, 0),
            (TEXT + 0x1A, 1 << 8 | R_PPC_ADDR16_HA, 0),
        ]
        return self.write(build(relocs, words, rela_target))

    def test_drops_only_branches_into_the_same_section(self):
        path = self.app()
        out = self.run_drop(path)
        self.assertEqual(out, "branch relocations: dropped 2 of 7 in .rela.text\n")
        kept = [(offset - TEXT, info & 0xFF) for offset, info, _ in relocations(path)]
        self.assertEqual(kept, [(0x08, R_PPC_REL24), (0x0C, R_PPC_REL24), (0x12, R_PPC_ADDR16_HA),
                                (0x16, R_PPC_ADDR16_LO), (0x1A, R_PPC_ADDR16_HA)])

    def test_size_shrinks_and_the_tail_is_zeroed(self):
        path = self.app()
        before, _ = sections(path)
        self.run_drop(path)
        data, headers = sections(path)
        self.assertEqual(len(data), len(before))
        self.assertEqual(headers[4][5], 5 * 12)
        self.assertEqual(data[headers[4][4] + 60:headers[4][4] + 84], bytes(24))

    def test_running_again_drops_nothing(self):
        path = self.app()
        self.run_drop(path)
        once = sections(path)[0]
        self.assertEqual(self.run_drop(path), "branch relocations: dropped 0 of 5 in .rela.text\n")
        self.assertEqual(sections(path)[0], once)

    def test_relocations_of_a_data_section_stay(self):
        path = self.app(rela_target=DATA_INDEX)
        before = sections(path)[0]
        self.assertEqual(self.run_drop(path), "branch relocations: no relocations in code sections\n")
        self.assertEqual(sections(path)[0], before)

    def test_the_loader_places_the_same_text_either_way(self):
        path = self.app()
        moved = [(0x0C100000, 0x10502200), (0x02000000, 0x10000000), (0x08100000, 0x12000000)]
        full = [place(path, *bases) for bases in moved]
        self.run_drop(path)
        for bases, expected in zip(moved, full):
            self.assertEqual(place(path, *bases), expected)

    def test_the_kept_entries_still_move(self):
        path = self.app()
        self.run_drop(path)
        text = place(path, 0x0C100000, 0x10502200)
        self.assertEqual(struct.unpack_from(">H", text, 0x12)[0], 0x1050)
        self.assertEqual(struct.unpack_from(">H", text, 0x1A)[0], 0x0C10)

    def test_not_an_elf(self):
        path = self.write(b"MZ" + bytes(100))
        with self.assertRaises(SystemExit) as raised:
            self.run_drop(path)
        self.assertIn("not a 32-bit big-endian ELF", str(raised.exception.code))


if __name__ == "__main__":
    unittest.main()

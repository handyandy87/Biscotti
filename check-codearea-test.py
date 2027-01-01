#!/usr/bin/env python3
"""Tests for check-codearea.py on ELFs built from a section table.

  python3 check-codearea-test.py
"""
import contextlib
import importlib.util
import io
import os
import re
import struct
import sys
import tempfile
import unittest
import zlib

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("check_codearea", os.path.join(here, "check-codearea.py"))
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)

MIB = 1 << 20
SHT_PROGBITS = 1
SHT_RELA = 4
SHT_NOBITS = 8
ALLOC = 0x2
ALLOC_EXEC = 0x6
ALLOC_WRITE = 0x3


def section(sh_type, flags, addr, size, offset=0, info=0):
    return (0, sh_type, flags, addr, offset, size, 0, info, 4, 0)


def build_elf(sections, payloads=None, rpx=False):
    """A 32-bit big-endian ELF whose section table is `sections`. `payloads` maps a section index
    to the bytes at its offset, which is filled in here. `rpx` marks it with the Cafe OS ABI bytes
    elf2rpl writes."""
    payloads = payloads or {}
    body = b""
    headers = [section(0, 0, 0, 0)]
    for index, sec in enumerate(sections, start=1):
        sec = list(sec)
        if index in payloads:
            sec[4] = 0x34 + len(body)
            sec[5] = len(payloads[index])
            body += payloads[index]
        headers.append(tuple(sec))
    shoff = 0x34 + len(body)
    ident = b"\x7fELF\x01\x02\x01" + (b"\xca\xfe" if rpx else bytes(2)) + bytes(7)
    head = ident + struct.pack(">HHI", 2, 20, 1)
    head += struct.pack(">III", 0, 0, shoff) + struct.pack(">IHHHHHH", 0, 0x34, 0, 0, 40, len(headers), 0)
    table = b"".join(struct.pack(">IIIIIIIIII", *h) for h in headers)
    return head + body + table


def rela_bytes(count, seed, rel_type=6):
    out = bytearray()
    for i in range(count):
        out += struct.pack(">III", 0x02000000 + i * 4, (seed + i) << 8 | rel_type, i * 8)
    return bytes(out)


def packed(data):
    return 4 + len(zlib.compress(data, 6))


class Measure(unittest.TestCase):
    def measure(self, sections, payloads=None):
        with tempfile.NamedTemporaryFile(suffix=".elf") as f:
            f.write(build_elf(sections, payloads))
            f.flush()
            f.seek(0)
            table = check.headers(f)
            return check.text_size(table), check.reloc_size(f, table)

    def test_text_is_the_code_range_only(self):
        text, reloc = self.measure([
            section(SHT_PROGBITS, ALLOC_EXEC, 0x02000000, 10 * MIB),
            section(SHT_PROGBITS, ALLOC, 0x10000000, 30 * MIB),
            section(SHT_NOBITS, ALLOC_WRITE, 0x10ccc000, 5 * MIB),
            section(SHT_PROGBITS, ALLOC_EXEC, 0xC0000020, 0x20),
            section(SHT_PROGBITS, 0, 0, 100 * MIB),
        ])
        self.assertEqual(text, 10 * MIB)
        self.assertEqual(reloc, 0)

    def test_text_runs_to_the_last_section_in_range(self):
        text, _ = self.measure([
            section(SHT_PROGBITS, ALLOC_EXEC, 0x02000000, 4 * MIB),
            section(SHT_PROGBITS, ALLOC_EXEC, 0x02500000, 0x1000),
        ])
        self.assertEqual(text, 0x501000)

    def test_no_code_sections(self):
        text, _ = self.measure([section(SHT_PROGBITS, ALLOC, 0x10000000, MIB)])
        self.assertEqual(text, 0)

    def test_reloc_is_zlib_of_the_alloc_relas(self):
        rela = rela_bytes(2000, 1)
        other = rela_bytes(3000, 7)
        debug = rela_bytes(5000, 9)
        _, reloc = self.measure([
            section(SHT_PROGBITS, ALLOC_EXEC, 0x02000000, MIB),
            section(SHT_RELA, 0x40, 0, 0, info=1),
            section(SHT_PROGBITS, ALLOC, 0x10000000, MIB),
            section(SHT_RELA, 0x40, 0, 0, info=3),
            section(SHT_PROGBITS, 0, 0, MIB),
            section(SHT_RELA, 0x40, 0, 0, info=5),
        ], {2: rela, 4: other, 6: debug})
        self.assertEqual(reloc, packed(rela) + packed(other))

    def test_text_rounds_up_to_32_bytes(self):
        text, _ = self.measure([section(SHT_PROGBITS, ALLOC_EXEC, 0x02000000, 0x1001)])
        self.assertEqual(text, 0x1020)

    def test_rel32_splits_into_a_hi_in_place_and_a_lo_at_the_end(self):
        rela = rela_bytes(3, 5, rel_type=6) + rela_bytes(2, 9, rel_type=26)
        expected = rela_bytes(3, 5, rel_type=6)
        lows = b""
        for i in range(2):
            offset, addend = 0x02000000 + i * 4, i * 8
            expected += struct.pack(">IIi", offset, (9 + i) << 8 | 252, addend)
            lows += struct.pack(">IIi", offset + 2, (9 + i) << 8 | 253, addend + 2)
        self.assertEqual(check.split_rel32(rela), expected + lows)
        _, reloc = self.measure([
            section(SHT_PROGBITS, ALLOC, 0x10000000, MIB),
            section(SHT_RELA, 0x40, 0, 0, info=1),
        ], {2: rela})
        self.assertEqual(reloc, packed(expected + lows))

    def test_a_section_under_0x18_bytes_stays_uncompressed(self):
        rela = rela_bytes(1, 1)
        _, reloc = self.measure([
            section(SHT_PROGBITS, ALLOC_EXEC, 0xC0000020, 0x20),
            section(SHT_RELA, 0, 0, 0, info=1),
        ], {2: rela})
        self.assertEqual(reloc, 12)


class Main(unittest.TestCase):
    def run_check(self, text_mib, rela_count=0, extra=()):
        sections = [section(SHT_PROGBITS, ALLOC_EXEC, 0x02000000, int(text_mib * MIB))]
        payloads = {}
        if rela_count:
            sections.append(section(SHT_RELA, 0x40, 0, 0, info=1))
            payloads[2] = rela_bytes(rela_count, 3)
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "app.elf")
            with open(path, "wb") as f:
                f.write(build_elf(sections, payloads))
            out, err = io.StringIO(), io.StringIO()
            code = 0
            argv = sys.argv
            sys.argv = ["check-codearea.py", path, *extra]
            try:
                with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                    check.main()
            except SystemExit as e:
                code = e.code
            finally:
                sys.argv = argv
            return out.getvalue(), err.getvalue(), code, os.path.exists(path)

    def test_line_format(self):
        out, err, code, kept = self.run_check(42)
        self.assertEqual(out, "code area: 42.0 MiB text + 0.0 MiB relocation = 42.0 of 64 MiB\n")
        self.assertEqual((err, code, kept), ("", 0, True))

    def test_at_the_warning_limit_is_quiet(self):
        _, err, code, kept = self.run_check(58)
        self.assertEqual((err, code, kept), ("", 0, True))

    def test_past_the_warning_limit_warns_and_keeps_the_elf(self):
        out, err, code, kept = self.run_check(58.5)
        self.assertIn("58.5 MiB text", out)
        self.assertIn("warning", err)
        self.assertEqual((code, kept), (0, True))

    def test_at_the_failure_limit_still_links(self):
        _, err, code, kept = self.run_check(62)
        self.assertIn("warning", err)
        self.assertEqual((code, kept), (0, True))

    def test_past_the_failure_limit_deletes_the_elf(self):
        out, err, code, kept = self.run_check(62.5)
        self.assertIn("62.5 MiB text", out)
        self.assertEqual((code, kept), (1, False))
        self.assertIn("won't take it", err)

    def test_relocations_count_toward_the_total(self):
        out, _, code, kept = self.run_check(55.9, rela_count=400000)
        reloc = float(out.split("+ ")[1].split(" MiB")[0])
        total = float(out.split("= ")[1].split(" of")[0])
        self.assertGreater(reloc, 0.1)
        self.assertAlmostEqual(total, 55.9 + reloc, delta=0.11)
        self.assertEqual((code, kept), (0, True))

    def test_within_the_budget_passes(self):
        out, err, code, kept = self.run_check(42, extra=("--budget", "42"))
        self.assertEqual((err, code, kept), ("", 0, True))

    def test_budget_line_says_whats_left(self):
        out, _, _, _ = self.run_check(41.5, extra=("--budget", "42"))
        self.assertEqual(out.splitlines()[1], "budget: 42 MiB, 0.5 left")

    def test_past_the_budget_deletes_the_elf(self):
        out, err, code, kept = self.run_check(42.5, extra=("--budget", "42"))
        self.assertEqual((code, kept), (1, False))
        self.assertIn("past its 42 MiB budget", err)

    def test_budget_doesnt_lift_the_failure_limit(self):
        out, err, code, kept = self.run_check(62.5, extra=("--budget", "63"))
        self.assertEqual((code, kept), (1, False))

    def test_bad_budget_argument(self):
        out, err, code, kept = self.run_check(42, extra=("--budget", "lots"))
        self.assertNotEqual(code, 0)

    def test_not_an_elf(self):
        with tempfile.NamedTemporaryFile() as f:
            f.write(b"MZ" + bytes(100))
            f.flush()
            argv = sys.argv
            sys.argv = ["check-codearea.py", f.name]
            try:
                with self.assertRaises(SystemExit) as raised:
                    check.main()
            finally:
                sys.argv = argv
            self.assertIn("not a 32-bit big-endian ELF", str(raised.exception.code))


class Rpx(unittest.TestCase):
    """The loader's own numbers: textSize from the file info and the span of the sections that
    aren't SHF_ALLOC."""

    def run_rpx(self, text_size, relas, extra_sections=()):
        info = struct.pack(">II", 0xCAFE0402, text_size) + bytes(0x58)
        sections = [
            section(SHT_PROGBITS, ALLOC_EXEC, 0x02000000, 1),
            section(SHT_PROGBITS, ALLOC, 0x10000000, 1),
        ]
        payloads = {}
        for rela in relas:
            sections.append(section(SHT_RELA, 0, 0, 0, info=1))
            payloads[len(sections)] = rela
        for sec, data in extra_sections:
            sections.append(sec)
            payloads[len(sections)] = data
        sections.append(section(0x80000004, 0, 0, 0))
        payloads[len(sections)] = info
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "app.rpx")
            with open(path, "wb") as f:
                f.write(build_elf(sections, payloads, rpx=True))
            out, err = io.StringIO(), io.StringIO()
            argv = sys.argv
            sys.argv = ["check-codearea.py", path]
            try:
                with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                    check.main()
            finally:
                sys.argv = argv
            with open(path, "rb") as f:
                sizes = check.rpx_sizes(f, check.headers(f))
            return out.getvalue(), err.getvalue(), sizes, os.path.exists(path)

    def test_text_comes_from_the_file_info(self):
        _, _, (text, _), _ = self.run_rpx(51 * MIB, [b"x" * 100])
        self.assertEqual(text, 51 * MIB)

    def test_relocation_is_the_span_of_the_sections_that_arent_alloc(self):
        _, _, (_, reloc), _ = self.run_rpx(MIB, [b"x" * 100, b"y" * 60])
        self.assertEqual(reloc, 160)

    def test_crcs_dont_count(self):
        crcs = (section(0x80000003, 0, 0, 0), bytes(64))
        _, _, (_, reloc), _ = self.run_rpx(MIB, [b"x" * 100], [crcs])
        self.assertEqual(reloc, 100)

    def test_past_the_failure_limit_is_only_measured(self):
        out, err, _, kept = self.run_rpx(63 * MIB, [b"x" * 100])
        self.assertIn("63.0 MiB text", out)
        self.assertEqual((err, kept), ("", True))


class AppTypes(unittest.TestCase):
    def run_check(self, text_mib, extra):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "app.elf")
            with open(path, "wb") as f:
                f.write(build_elf([section(SHT_PROGBITS, ALLOC_EXEC, 0x02000000, int(text_mib * MIB))]))
            out, err = io.StringIO(), io.StringIO()
            code = 0
            argv = sys.argv
            sys.argv = ["check-codearea.py", path, *extra]
            try:
                with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                    check.main()
            except SystemExit as e:
                code = e.code
            finally:
                sys.argv = argv
            return out.getvalue(), err.getvalue(), code, os.path.exists(path)

    def test_the_table_has_every_type_and_flavor(self):
        types = check.load_types()
        self.assertEqual(sorted(types), ["engine", "native", "web"])
        self.assertEqual(types["native"], (12.0, 12.0, 12.0, False))
        self.assertTrue(types["web"][3] and types["engine"][3])

    def test_ceilings_grow_with_the_flavor(self):
        for name, (base, jit, dfg, _) in check.load_types().items():
            self.assertLessEqual(base, jit, name)
            self.assertLessEqual(jit, dfg, name)

    def test_no_ceiling_is_past_the_failure_limit(self):
        for name, ceilings in check.load_types().items():
            self.assertLess(max(ceilings[:3]), check.FAIL_AT / MIB, name)

    def test_a_native_app_under_its_ceiling_passes_and_says_the_type(self):
        out, err, code, kept = self.run_check(5, ["--type", "native"])
        self.assertIn("type: native (base), ceiling 12 MiB\n", out)
        self.assertIn("budget: 12 MiB, 7.0 left\n", out)
        self.assertEqual((err, code, kept), ("", 0, True))

    def test_a_native_app_past_its_ceiling_loses_its_elf(self):
        _, err, code, kept = self.run_check(13, ["--type", "native"])
        self.assertIn("past its 12 MiB budget", err)
        self.assertEqual((code, kept), (1, False))

    def test_the_flavor_picks_the_column(self):
        out, _, _, _ = self.run_check(5, ["--type", "web", "--flavor", "dfg"])
        self.assertIn("type: web (dfg), ceiling 56 MiB\n", out)

    def test_a_budget_under_the_ceiling_is_the_one_applied(self):
        out, err, code, kept = self.run_check(5, ["--type", "web", "--budget", "4"])
        self.assertIn("budget: 4 MiB, -1.0 left", out)
        self.assertEqual((code, kept), (1, False))

    def test_a_budget_past_the_ceiling_fails_the_link(self):
        _, err, code, kept = self.run_check(5, ["--type", "native", "--budget", "13"])
        self.assertIn("past the 12 MiB ceiling of a native app", err)
        self.assertEqual((code, kept), (1, False))

    def test_slack_raises_the_ceiling_for_the_trims(self):
        out, err, code, kept = self.run_check(5, ["--type", "native", "--budget", "13", "--slack", "1.0"])
        self.assertIn("ceiling 13 MiB", out)
        self.assertEqual((err, code, kept), ("", 0, True))

    def test_an_unknown_type_is_refused(self):
        _, _, code, kept = self.run_check(5, ["--type", "plugin"])
        self.assertIn("not an app type", code)
        self.assertTrue(kept)

    def test_a_bad_flavor_prints_the_usage(self):
        _, _, code, kept = self.run_check(5, ["--type", "web", "--flavor", "ludicrous"])
        self.assertIn("check-codearea.py file.elf", code)
        self.assertTrue(kept)

    def test_every_budget_in_the_tree_fits_its_type(self):
        types = check.load_types()
        root = os.path.dirname(here)
        found = 0
        for dirpath, dirs, files in os.walk(root):
            dirs[:] = [d for d in dirs if d not in ("build", "src", ".git", ".scratch", "node_modules")]
            # An app on a shared build in wiiu/mk sets its budgets in its app.cmake, and its type
            # there too or takes the one that build sets.
            for name in ("CMakeLists.txt", "app.cmake"):
                if name not in files:
                    continue
                text = open(os.path.join(dirpath, name)).read()
                budgets = dict(re.findall(r"^set\(CODEAREA_(BUDGET|JIT_BUDGET|DFG_BUDGET)_MIB ([0-9.]+)\)$", text, re.M))
                if not budgets:
                    continue
                where = os.path.relpath(os.path.join(dirpath, name), root)
                kind = re.search(r"^set\(CODEAREA_TYPE (\w+)\)$", text, re.M)
                if not kind and name == "app.cmake":
                    makefile = open(os.path.join(dirpath, "Makefile")).read()
                    shared = re.search(r"^include \$\(WIIU\)/mk/(\w+)\.mk$", makefile, re.M)
                    self.assertIsNotNone(shared, f"{where} has no shared build in its Makefile")
                    build = open(os.path.join(root, "wiiu", "mk", shared.group(1), "CMakeLists.txt")).read()
                    kind = re.search(r"^set\(CODEAREA_TYPE (\w+)\)$", build, re.M)
                self.assertIsNotNone(kind, f"{where} sets a code area budget with no CODEAREA_TYPE")
                self.assertIn(kind.group(1), types, where)
                for budget, column in (("BUDGET", 0), ("JIT_BUDGET", 1), ("DFG_BUDGET", 2)):
                    if budget in budgets:
                        found += 1
                        self.assertLessEqual(float(budgets[budget]), types[kind.group(1)][column],
                                             f"{where} {budget} is past its {kind.group(1)} ceiling")
        self.assertGreater(found, 10)

    def test_every_app_that_calls_ffmpeg_set_has_a_type(self):
        root = os.path.dirname(here)
        for dirpath, dirs, files in os.walk(root):
            dirs[:] = [d for d in dirs if d not in ("build", "src", ".git", ".scratch")]
            if "CMakeLists.txt" in files:
                text = open(os.path.join(dirpath, "CMakeLists.txt")).read()
                if re.search(r"^ffmpeg_set\(", text, re.M):
                    self.assertRegex(text, r"(?m)^set\(CODEAREA_TYPE \w+\)$", os.path.relpath(dirpath, root))


if __name__ == "__main__":
    unittest.main()

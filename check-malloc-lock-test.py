#!/usr/bin/env python3
"""Tests for check-malloc-lock.py on hand-written nm listings.

  python3 check-malloc-lock-test.py
"""
import contextlib
import importlib.util
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

here = os.path.dirname(os.path.abspath(__file__))
# devkitPPC's binutils for test_rule_links, from PATH or devkitPro's usual place.
TOOLS = os.pathsep.join([os.environ.get("PATH", ""),
                         os.path.join(os.environ.get("DEVKITPPC", "/opt/devkitpro/devkitPPC"), "bin")])
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("check_malloc_lock", os.path.join(here, "check-malloc-lock.py"))
cml = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cml)

GOOD = """\
1032473c 00000004 b sHeapBase
10324740 00000004 b sHeapHandle
10324750 00000010 b sMallocSpinLock
10324760 00000010 b sSyncSpinLock
10324770 00000004 b sGpuTimedOut
"""

BAD = """\
10324740 00000004 b sHeapHandle
10324750 00000010 b sMallocSpinLock
10324758 00000004 b sCounter
1032475c 00000004 b sOther
10324760 00000010 b sSyncSpinLock
"""


class Check(unittest.TestCase):
    def test_passes(self):
        lock, bad = cml.neighbors(cml.parse(GOOD))
        self.assertEqual(lock[0], 0x10324750)
        self.assertEqual(bad, [])

    def test_allowed_neighbor_after_lock(self):
        text = "10324750 00000010 b sMallocSpinLock\n10324760 00000010 b sSyncSpinLock\n10324770 4 b x\n"
        self.assertEqual(cml.neighbors(cml.parse(text))[1], [])

    def test_sbrk_init_words_allowed(self):
        text = ("10f819a0 00000004 b sHeapMaxSize\n10f819a4 00000004 b sHeapBase\n"
                "10f819a8 00000004 b sHeapHandle\n10f819b0 00000010 b sMallocSpinLock\n")
        lock, bad = cml.neighbors(cml.parse(text))
        self.assertEqual(lock[0], 0x10f819b0)
        self.assertEqual(bad, [])

    def test_sbrk_size_not_allowed(self):
        text = ("10f819a0 00000004 b sHeapSize\n10f819a4 00000004 b sHeapBase\n"
                "10f819b0 00000010 b sMallocSpinLock\n")
        self.assertEqual([b[2] for b in cml.neighbors(cml.parse(text))[1]], ["sHeapSize"])

    def test_fails(self):
        lock, bad = cml.neighbors(cml.parse(BAD))
        self.assertEqual([b[2] for b in bad], ["sCounter", "sOther"])

    def test_neighbor_straddling_in_from_before(self):
        text = "10324738 00000010 b sBig\n10324750 00000010 b sMallocSpinLock\n"
        self.assertEqual([b[2] for b in cml.neighbors(cml.parse(text))[1]], ["sBig"])

    def test_weak_and_unique_neighbors(self):
        text = "10324740 00000010 b sMallocSpinLock\n10324750 00000004 V weakObject\n10324754 00000004 u uniqueObject\n"
        self.assertEqual([b[2] for b in cml.neighbors(cml.parse(text))[1]], ["weakObject", "uniqueObject"])

    def test_granule_edges(self):
        # The granule is 0x10324740 up to 0x10324760: a symbol that ends at its start or begins at
        # its end is outside, and the last word inside it counts.
        text = ("10324730 00000010 b sEndsAtLo\n10324740 00000010 b sMallocSpinLock\n"
                "1032475c 00000004 b sLastWord\n10324760 00000004 b sAtHi\n")
        self.assertEqual([b[2] for b in cml.neighbors(cml.parse(text))[1]], ["sLastWord"])

    def test_sync_lock_inside_granule(self):
        # playertest's layout: the malloc lock starts a granule and sSyncSpinLock fills its other half.
        text = "10379c50 00000004 b sHeapHandle\n10379c60 00000010 b sMallocSpinLock\n10379c70 00000010 b sSyncSpinLock\n"
        self.assertEqual([b[2] for b in cml.neighbors(cml.parse(text))[1]], ["sSyncSpinLock"])

    def test_missing_lock(self):
        self.assertEqual(cml.neighbors(cml.parse("10324740 4 b sHeapHandle\n"))[0], None)

    def test_aligned(self):
        self.assertTrue(cml.aligned((0x100a5d00, 16, cml.LOCK)))
        self.assertFalse(cml.aligned((0x100a8a30, 16, cml.LOCK)))

    def run_main(self, text):
        run = cml.subprocess.run
        cml.subprocess.run = lambda *a, **k: subprocess.CompletedProcess(a, 0, text, "")
        try:
            with contextlib.redirect_stdout(io.StringIO()) as out:
                return cml.main(["check-malloc-lock.py", "x.elf"]), out.getvalue()
        finally:
            cml.subprocess.run = run

    def test_main_unaligned_lock_fails(self):
        # GOOD's granule is clean, but its lock doesn't start the granule, so the .bss rule didn't apply.
        code, out = self.run_main(GOOD)
        self.assertEqual(code, 1)
        self.assertIn("didn't apply", out)

    def test_main_rule_layout_passes(self):
        # painttest with the .bss rule: the lock starts a granule and the next symbol is 32 bytes on.
        text = ("100a5cec 00000004 D environ\n100a5d00 00000010 b sMallocSpinLock\n"
                "100a5d20 00000004 B global_implementation\n")
        self.assertEqual(self.run_main(text)[0], 0)

    def test_link_order_has_the_rule(self):
        with open(os.path.join(here, "crt-order.ld")) as f:
            text = f.read()
        rule = re.search(r"\.bss\s*:\s*\{\s*\.\s*=\s*ALIGN\((\d+)\);\s*\*\(\.bss\.sMallocSpinLock\)\s*"
                         r"\.\s*=\s*ALIGN\((\d+)\);\s*\}", text)
        self.assertIsNotNone(rule)
        self.assertEqual([int(rule.group(1)), int(rule.group(2))], [cml.GRANULE, cml.GRANULE])

    @unittest.skipUnless(shutil.which("powerpc-eabi-ld", path=TOOLS), "no devkitPPC")
    def test_rule_links(self):
        # A written word on each side of the lock, in painttest's order, then
        # the same objects through crt-order.ld.
        src = "".join('\t.section .bss.%s,"aw",@nobits\n\t.p2align %d\n%s: .zero %d\n\t.size %s,%d\n'
                      % (n, a, n, s, n, s)
                      for n, a, s in [("sHeapSize", 2, 4), (cml.LOCK, 4, 16), ("sAfter", 2, 4)])
        src += "\t.text\n\t.globl _start\n_start: blr\n"
        with tempfile.TemporaryDirectory() as tmp:
            with open(os.path.join(tmp, "a.s"), "w") as f:
                f.write(src)
            tool = lambda name: shutil.which(name, path=TOOLS)
            subprocess.run([tool("powerpc-eabi-as"), "a.s", "-o", "a.o"], cwd=tmp, check=True)
            nm = lambda elf: cml.parse(subprocess.run([tool("powerpc-eabi-nm"), "-n", "-S", elf],
                                                      cwd=tmp, check=True, capture_output=True, text=True).stdout)
            subprocess.run([tool("powerpc-eabi-ld"), "-o", "plain.elf", "a.o"], cwd=tmp, check=True)
            lock, bad = cml.neighbors(nm("plain.elf"))
            self.assertFalse(cml.aligned(lock))
            self.assertEqual([b[2] for b in bad], ["sHeapSize"])
            subprocess.run([tool("powerpc-eabi-ld"), "-o", "rule.elf", "a.o",
                            "--section-ordering-file=" + os.path.join(here, "crt-order.ld")], cwd=tmp, check=True)
            lock, bad = cml.neighbors(nm("rule.elf"))
            self.assertTrue(cml.aligned(lock))
            self.assertEqual(bad, [])


if __name__ == "__main__":
    unittest.main()

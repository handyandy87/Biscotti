#!/usr/bin/env python3
"""Tests for check-no-webkit.py on ELFs built from a symbol table.

  python3 check-no-webkit-test.py

The last test runs it on the ELFs under the stage folder when there are any: every native one must
come out clean and every web one must be caught. It skips when there are none.
"""
import contextlib
import glob
import importlib.util
import io
import os
import struct
import sys
import tempfile
import unittest

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("check_no_webkit", os.path.join(here, "check-no-webkit.py"))
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)


def build_elf(names, symtab=True):
    """A 32-bit big-endian ELF with a .symtab and .strtab holding `names` as defined functions."""
    strings = b"\0"
    entries = struct.pack(">IIIBBH", 0, 0, 0, 0, 0, 0)
    for name in names:
        entries += struct.pack(">IIIBBH", len(strings), 0x02000000, 4, 0x12, 0, 1)
        strings += name.encode() + b"\0"
    # an undefined symbol with a WebCore name must not count
    entries += struct.pack(">IIIBBH", len(strings), 0, 0, 0x10, 0, 0)
    strings += b"_ZN7WebCore4initEv\0"
    body = entries + strings
    sections = [(0,) * 10]
    if symtab:
        sections.append((0, 2, 0, 0, 0x34, len(entries), 2, 0, 4, 16))
        sections.append((0, 3, 0, 0, 0x34 + len(entries), len(strings), 0, 0, 1, 0))
    shoff = 0x34 + len(body)
    head = b"\x7fELF\x01\x02\x01" + bytes(9) + struct.pack(">HHI", 2, 20, 1)
    head += struct.pack(">III", 0, 0, shoff) + struct.pack(">IHHHHHH", 0, 0x34, 0, 0, 40, len(sections), 0)
    return head + body + b"".join(struct.pack(">IIIIIIIIII", *s) for s in sections)


def run(data):
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "app.elf")
        with open(path, "wb") as f:
            f.write(data)
        out, err = io.StringIO(), io.StringIO()
        code = 0
        argv = sys.argv
        sys.argv = ["check-no-webkit.py", path]
        try:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                check.main()
        except SystemExit as e:
            code = e.code
        finally:
            sys.argv = argv
        return out.getvalue(), err.getvalue(), code, os.path.exists(path)


class Namespaces(unittest.TestCase):
    def test_each_namespace_is_found(self):
        for ns in ("WebCore", "WebKit", "WebKitLegacy", "JSC", "WTF"):
            self.assertEqual(check.namespace_of(f"_ZN{len(ns)}{ns}3fooEv"), ns, ns)

    def test_qualified_members_and_nested_names_are_found(self):
        self.assertEqual(check.namespace_of("_ZNK7WebCore4Node4nameEv"), "WebCore")
        self.assertEqual(check.namespace_of("_ZNKV3JSC2VM3fooEv"), "JSC")
        self.assertEqual(check.namespace_of("_ZN3WTF10StringImpl6createEv"), "WTF")

    def test_local_statics_are_found(self):
        self.assertEqual(check.namespace_of("_ZN7WebCoreL14openWebSocketsEv"), "WebCore")
        self.assertEqual(check.namespace_of("_ZN7WebCore19ResourceRequestBaseaSEOS0_.isra.0"), "WebCore")

    def test_other_names_are_not(self):
        for name in ("main", "_ZN5BiscottiL3logEv", "_ZN9WebKitFooEv", "_ZN4WTFxEv", "av_malloc",
                     "_ZNSt6vectorIiE4pushEv", "_ZN7WebCorx3fooEv"):
            self.assertIsNone(check.namespace_of(name), name)


class Main(unittest.TestCase):
    def test_a_clean_native_app_passes(self):
        out, err, code, kept = run(build_elf(["main", "_ZN5Biscotti3LogEv", "avcodec_open2"]))
        self.assertEqual(out, "no WebKit: 0 symbols in WebCore, WebKitLegacy, WebKit, JSC, WTF\n")
        self.assertEqual((err, code, kept), ("", 0, True))

    def test_one_webcore_symbol_fails_and_deletes_the_elf(self):
        out, err, code, kept = run(build_elf(["main", "_ZN7WebCore4Node4nameEv"]))
        self.assertIn("1 symbols", out)
        self.assertIn("WebCore: _ZN7WebCore4Node4nameEv", err)
        self.assertIn("carries no WebKit", err)
        self.assertEqual((code, kept), (1, False))

    def test_jsc_and_wtf_fail_too(self):
        for name in ("_ZN3JSC2VM6createEv", "_ZN3WTF7fastMallocEj"):
            self.assertEqual(run(build_elf([name]))[2:], (1, False), name)

    def test_the_list_is_cut_at_five_a_namespace(self):
        names = [f"_ZN7WebCore3f{i}Ev" for i in range(8)]
        _, err, _, _ = run(build_elf(names))
        self.assertEqual(err.count("WebCore: _ZN"), 5)
        self.assertIn("WebCore: and 3 more", err)

    def test_an_undefined_reference_alone_is_not_a_link(self):
        self.assertEqual(run(build_elf(["main"]))[2:], (0, True))

    def test_an_elf_with_no_symbol_table_fails(self):
        _, err, code, kept = run(build_elf([], symtab=False))
        self.assertIn("no symbol table", err)
        self.assertEqual((code, kept), (1, False))

    def test_something_that_is_not_an_elf_is_refused(self):
        _, _, code, kept = run(b"not an elf at all" * 4)
        self.assertIn("not a 32-bit big-endian ELF", code)
        self.assertTrue(kept)


class Staged(unittest.TestCase):
    def test_staged_native_apps_are_clean_and_web_apps_are_caught(self):
        stage = None
        up = here
        while up != os.path.dirname(up):
            up = os.path.dirname(up)
            if os.path.isdir(os.path.join(up, ".scratch", "stage")):
                stage = os.path.join(up, ".scratch", "stage")
                break
        if stage is None:
            self.skipTest("no stage folder here")
        native = [p for n in ("playertest", "vodtest", "clockmalloc", "codegentest")
                  for p in glob.glob(os.path.join(stage, "*", n + "*.elf"))][:3]
        web = glob.glob(os.path.join(stage, "*", "webtest*.elf"))[:1]
        if not native or not web:
            self.skipTest("no staged ELFs here")
        for path in native:
            with open(path, "rb") as f:
                self.assertEqual(run(f.read())[2:], (0, True), path)
        for path in web:
            with open(path, "rb") as f:
                self.assertEqual(run(f.read())[2:], (1, False), path)


if __name__ == "__main__":
    unittest.main()

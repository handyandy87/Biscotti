#!/usr/bin/env python3
"""Unit tests for check-stwcx.py on a hand-built ELF and linker map, no toolchain needed.

  python3 test-check-stwcx.py
"""
import contextlib
import importlib.util
import io
import os
import struct
import sys
import tempfile
import unittest

# Loading check-stwcx.py would otherwise leave a __pycache__ next to it.
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("check_stwcx", os.path.join(HERE, "check-stwcx.py"))
check_stwcx = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check_stwcx)

TEXT = 0x02000000
NOP = 0x60000000
BLR = 0x4E800020
STB_GLOBAL = 1
STB_WEAK = 2
RELEASE = "_ZNSt16_Sp_counted_baseILN9__gnu_cxx12_Lock_policyE2EE10_M_releaseEv"
PROJECT = "CMakeFiles/app.dir/main.o"


def stwcx(rs, ra, rb):
    return 0x7C00012D | rs << 21 | ra << 16 | rb << 11


def dcbst(ra, rb):
    return 0x7C00006C | ra << 16 | rb << 11


UNFIXED = [NOP, stwcx(4, 3, 5), BLR, NOP]
FIXED = [dcbst(3, 5), stwcx(4, 3, 5), BLR, NOP]


def build_elf(funcs):
    """Writes .text at TEXT with each (name, words, binding) laid out in order, plus a symbol table."""
    code = b"".join(struct.pack(">I", word) for _, words, _ in funcs for word in words)
    strtab = b"\0"
    symtab = b"\0" * 16
    address = TEXT
    for name, words, binding in funcs:
        symtab += struct.pack(">IIIBBH", len(strtab), address, len(words) * 4, binding << 4 | 2, 0, 1)
        strtab += name.encode() + b"\0"
        address += len(words) * 4
    shstrtab = b"\0.text\0.symtab\0.strtab\0.shstrtab\0"
    body = [code, symtab, strtab, shstrtab]
    offsets = []
    at = 52
    for part in body:
        offsets.append(at)
        at += len(part)
    shoff = at
    headers = [
        (0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
        (1, 1, 0x6, TEXT, offsets[0], len(code), 0, 0, 4, 0),
        (7, 2, 0, 0, offsets[1], len(symtab), 3, 1, 4, 16),
        (15, 3, 0, 0, offsets[2], len(strtab), 0, 0, 1, 0),
        (23, 3, 0, 0, offsets[3], len(shstrtab), 0, 0, 1, 0),
    ]
    ident = b"\x7fELF\x01\x02\x01" + b"\0" * 9
    header = ident + struct.pack(">HHIIIIIHHHHHH", 2, 20, 1, TEXT, 0, shoff, 0, 52, 0, 0, 40, len(headers), 4)
    return header + b"".join(body) + b"".join(struct.pack(">IIIIIIIIII", *h) for h in headers)


def build_map(inputs, elf="app.elf"):
    """ld's map for .text made of (input section, size, file), laid out from TEXT in order."""
    lines = [
        "Archive member included to satisfy reference by file (symbol)",
        "",
        "Discarded input sections",
        "",
        f" .text.{RELEASE}",
        f"                0x00000000       0x10 {PROJECT}",
        "",
        "Memory Configuration",
        "",
        "Name             Origin             Length             Attributes",
        "*default*        0x00000000         0xffffffff",
        "",
        "Linker script and memory map",
        "",
        f"LOAD {PROJECT}",
        f".text           {TEXT:#010x}    {sum(size for _, size, _ in inputs):#x}",
        " *(.text .text.*)",
    ]
    address = TEXT
    for section, size, source in inputs:
        if len(section) >= 15:
            lines += [f" {section}", f"                {address:#010x}    {size:#8x} {source}"]
        else:
            lines.append(f" {section:<14} {address:#010x}    {size:#8x} {source}")
        lines.append(f"                {address:#010x}                some_function()")
        address += size
    lines += [
        " *fill*         0x02001000        0x4 ",
        "",
        ".debug_info     0x00000000  0x3000000",
        f" .debug_info    0x00000000  0x3000000 {PROJECT}",
        f"OUTPUT({elf} elf32-powerpc)",
    ]
    return "\n".join(lines) + "\n"


class CheckStwcx(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.devkitpro = os.path.join(self.dir.name, "devkitpro")
        saved = os.environ.get("DEVKITPRO")
        if saved is None:
            self.addCleanup(os.environ.pop, "DEVKITPRO")
        else:
            self.addCleanup(os.environ.update, DEVKITPRO=saved)
        os.environ["DEVKITPRO"] = self.devkitpro
        self.elf = os.path.join(self.dir.name, "app.elf")
        self.map = os.path.join(self.dir.name, "app.map")

    def archive(self, library, member, root=None):
        lib = os.path.join(root or os.path.join(self.devkitpro, "devkitPPC"), "lib", "gcc", "powerpc-eabi", "16.1.0",
                           "..", "..", "..", "..", "powerpc-eabi", "lib", library)
        return f"{lib}({member})"

    def run_check(self, funcs, inputs, *extra, map_text=None):
        with open(self.elf, "wb") as f:
            f.write(build_elf(funcs))
        if inputs is not None:
            with open(self.map, "w") as f:
                f.write(map_text or build_map(inputs))
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = check_stwcx.main([self.elf, self.map, *extra])
        return code, err.getvalue()

    def assert_passes(self, result):
        code, err = result
        self.assertEqual(code, 0, err)
        self.assertTrue(os.path.exists(self.elf))

    def assert_fails(self, result, *messages):
        code, err = result
        self.assertEqual(code, 1, err)
        self.assertFalse(os.path.exists(self.elf))
        for message in messages:
            self.assertIn(message, err)

    def test_fixed_sites_pass_without_prebuilt_code(self):
        self.assert_passes(self.run_check([("atomic_add", FIXED, STB_GLOBAL)], [(".text", 16, PROJECT)]))

    def test_site_in_archive_member_is_let_through(self):
        result = self.run_check([("_ZNSt6locale5_ImplD2Ev", UNFIXED, STB_GLOBAL)],
                                [(".text", 16, self.archive("libstdc++.a", "locale.o"))])
        self.assert_passes(result)
        self.assertIn("1 stwcx. without dcbst in 1 functions", result[1])

    def test_libsupcxx_member_is_let_through(self):
        self.assert_passes(self.run_check([("__cxa_guard_release", UNFIXED, STB_GLOBAL)],
                                          [(".text", 16, self.archive("libsupc++.a", "guard.o"))]))

    def test_weak_symbol_from_archive_is_let_through(self):
        funcs = [("main", FIXED, STB_GLOBAL), (RELEASE, UNFIXED, STB_WEAK)]
        shared_ptr = self.archive("libstdc++.a", "shared_ptr.o")
        inputs = [(".text", 16, PROJECT), (f".text.{RELEASE}", 16, shared_ptr)]
        self.assert_passes(self.run_check(funcs, inputs))

    def test_same_name_from_project_object_fails(self):
        funcs = [("main", FIXED, STB_GLOBAL), (RELEASE, UNFIXED, STB_WEAK)]
        inputs = [(".text", 16, self.archive("libstdc++.a", "locale.o")), (f".text.{RELEASE}", 16, PROJECT)]
        self.assert_fails(self.run_check(funcs, inputs), f"0x2000014 in {RELEASE} from {PROJECT}")

    def test_libstdcxx_outside_devkitppc_fails(self):
        other = self.archive("libstdc++.a", "locale.o", root=os.path.join(self.dir.name, "elsewhere"))
        funcs = [("_ZNSt6locale5_ImplD2Ev", UNFIXED, STB_GLOBAL)]
        self.assert_fails(self.run_check(funcs, [(".text", 16, other)]), "from " + other)

    def test_other_devkitppc_archive_fails(self):
        source = self.archive("libstdc++exp.a", "debugging.o")
        self.assert_fails(self.run_check([("_ZSt10breakpointv", UNFIXED, STB_GLOBAL)], [(".text", 16, source)]),
                          "_ZSt10breakpointv")

    def test_object_asked_for_is_let_through(self):
        funcs = [("main", FIXED, STB_GLOBAL), ("plain_add", UNFIXED, STB_GLOBAL)]
        inputs = [(".text", 16, PROJECT), (".text.plain", 16, "CMakeFiles/app.dir/plain.cpp.o")]
        code, err = self.run_check(funcs, inputs, "--let-through-object", "plain.cpp.o")
        self.assert_passes((code, err))
        self.assertIn("1 stwcx. without dcbst in 1 functions from plain.cpp.o, let through as asked", err)

    def test_object_not_asked_for_still_fails(self):
        funcs = [("main", FIXED, STB_GLOBAL), ("plain_add", UNFIXED, STB_GLOBAL)]
        inputs = [(".text", 16, PROJECT), (".text.plain", 16, "CMakeFiles/app.dir/plain.cpp.o")]
        self.assert_fails(self.run_check(funcs, inputs, "--let-through-object", "main.cpp.o",
                                         "--let-through-object", "plain.cpp"),
                          "in plain_add from CMakeFiles/app.dir/plain.cpp.o")

    def test_site_nowhere_in_map_fails(self):
        self.assert_fails(self.run_check([("stray", UNFIXED, STB_GLOBAL)], []), "nowhere in the map")

    def test_missing_map_fails_and_deletes_elf(self):
        self.assert_fails(self.run_check([("atomic_add", FIXED, STB_GLOBAL)], None),
                          "can't read the linker map", "-Wl,-Map=" + self.map)

    def test_map_for_another_elf_fails(self):
        text = build_map([(".text", 16, PROJECT)], elf="other.elf")
        self.assert_fails(self.run_check([("atomic_add", FIXED, STB_GLOBAL)], [], map_text=text),
                          "map is for other.elf")

    def test_allowlist_round_trip(self):
        allowlist = os.path.join(self.dir.name, "allow.txt")
        funcs = [("_ZNSt6locale5_ImplD2Ev", UNFIXED + UNFIXED, STB_GLOBAL), (RELEASE, UNFIXED, STB_WEAK)]
        inputs = [(".text", 32, self.archive("libstdc++.a", "locale.o")),
                  (f".text.{RELEASE}", 16, self.archive("libstdc++.a", "shared_ptr.o"))]
        self.assert_passes(self.run_check(funcs, inputs, "--write-allowlist", allowlist))
        with open(allowlist) as f:
            self.assertEqual(f.read(), f"libstdc++.a(locale.o) _ZNSt6locale5_ImplD2Ev 2\n"
                                       f"libstdc++.a(shared_ptr.o) {RELEASE} 1\n")
        self.assert_passes(self.run_check(funcs, inputs, "--allowlist", allowlist))
        self.assert_passes(self.run_check(funcs[:1], inputs[:1], "--allowlist", allowlist))

    def test_allowlist_refuses_growth_and_new_entries(self):
        allowlist = os.path.join(self.dir.name, "allow.txt")
        with open(allowlist, "w") as f:
            f.write("# member function count\nlibstdc++.a(locale.o) _ZNSt6locale5_ImplD2Ev 1\n")
        locale = self.archive("libstdc++.a", "locale.o")
        self.assert_fails(self.run_check([("_ZNSt6locale5_ImplD2Ev", UNFIXED + UNFIXED, STB_GLOBAL)],
                                         [(".text", 32, locale)], "--allowlist", allowlist),
                          "2 sites, the allowlist has 1")
        self.assert_fails(self.run_check([("_ZNSt6localeD1Ev", UNFIXED, STB_GLOBAL)], [(".text", 16, locale)],
                                         "--allowlist", allowlist),
                          "function isn't in the allowlist")
        self.assert_fails(self.run_check([("__cxa_guard_release", UNFIXED, STB_GLOBAL)],
                                         [(".text", 16, self.archive("libsupc++.a", "guard.o"))],
                                         "--allowlist", allowlist),
                          "libsupc++.a(guard.o): member isn't in the allowlist")


if __name__ == "__main__":
    unittest.main()

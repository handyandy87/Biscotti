#!/usr/bin/env python3
"""check-olv-import.py over small ELFs built here: one with an nn_olv function import, one with
none, one with the section but no stub, one whose header names another library, and files that
aren't ELFs. --want deletes the ELF only when the answer is wrong. Then --want-for's decision, and
which apps call biscotti_olv_import: the ones with a Miiverse post chip do, the others don't.

  python3 check-olv-import-test.py
"""
import importlib.util
import os
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("check_olv_import", os.path.join(HERE, "check-olv-import.py"))
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)

INIT = "Initialize__Q2_2nn3olvFPCQ3_2nn3olv15InitializeParam"
TEXT_ADDR = 0x02000000
IMPORT_ADDR = 0x02100000


def import_header(library):
    name = library.encode() + b"\0"
    return struct.pack(">II", 1, 0) + name + b"\0" * (8 - len(name))


def elf(sections, symbols):
    """A big-endian 32-bit ELF: `sections` as (name, addr, bytes), `symbols` as (name, value,
    section name), plus .symtab, .strtab and .shstrtab."""
    shstr = b"\0"
    names = {}
    for name in [s[0] for s in sections] + [".symtab", ".strtab", ".shstrtab"]:
        names[name] = len(shstr)
        shstr += name.encode() + b"\0"
    index = {s[0]: i + 1 for i, s in enumerate(sections)}
    strtab = b"\0"
    symtab = b"\0" * 16
    for name, value, section in symbols:
        symtab += struct.pack(">IIIBBH", len(strtab), value, 8, 0x12, 0, index[section])
        strtab += name.encode() + b"\0"
    body = b""
    placed = []
    offset = 0x34
    for name, addr, data in sections:
        placed.append((names[name], 1, 6, addr, offset + len(body), len(data), 0, 0, 4, 0))
        body += data
    count = len(sections)
    placed.append((names[".symtab"], 2, 0, 0, offset + len(body), len(symtab), count + 2, 1, 4, 16))
    body += symtab
    placed.append((names[".strtab"], 3, 0, 0, offset + len(body), len(strtab), 0, 0, 1, 0))
    body += strtab
    placed.append((names[".shstrtab"], 3, 0, 0, offset + len(body), len(shstr), 0, 0, 1, 0))
    body += shstr
    shoff = offset + len(body)
    head = b"\x7fELF" + bytes([1, 2, 1]) + b"\0" * 9
    head += struct.pack(">HHIIIIIHHHHHH", 2, 20, 1, TEXT_ADDR, 0, shoff, 0, 0x34, 0, 0, 40, len(placed) + 1, len(placed))
    table = b"\0" * 40 + b"".join(struct.pack(">IIIIIIIIII", *p) for p in placed)
    return head + body + table


def with_import(library="nn_olv", stubs=(INIT,)):
    data = import_header(library) + b"\0" * (8 * len(stubs))
    symbols = [("main", TEXT_ADDR, ".text")]
    symbols += [(name, IMPORT_ADDR + 16 + 8 * i, ".fimport_nn_olv") for i, name in enumerate(stubs)]
    return elf([(".text", TEXT_ADDR, b"\0" * 16), (".fimport_nn_olv", IMPORT_ADDR, data)], symbols)


def without_import():
    return elf([(".text", TEXT_ADDR, b"\0" * 16), (".fimport_coreinit", IMPORT_ADDR, import_header("coreinit") + b"\0" * 8)],
               [("main", TEXT_ADDR, ".text"), ("OSReport", IMPORT_ADDR + 16, ".fimport_coreinit")])


failures = 0


def expect(label, got, want):
    global failures
    if got != want:
        failures += 1
        sys.stderr.write("%s: got %r, want %r\n" % (label, got, want))


expect("import", check.describe(with_import()),
       (True, "nn_olv import: 1 function (%s), 0 data" % INIT))
expect("two stubs", check.describe(with_import(stubs=(INIT, "IsInitialized__Q2_2nn3olvFv")))[0], True)
expect("none", check.describe(without_import()), (False, "nn_olv import: none"))
expect("header only", check.describe(with_import(stubs=())), (False, "nn_olv import: none"))
expect("other library", check.describe(with_import(library="nn_act"))[0], None)
expect("not an ELF", check.describe(b"not an elf at all, just text that is long enough to read" * 2)[0], None)
expect("little-endian", check.describe(b"\x7fELF\x01\x01" + b"\0" * 64)[0], None)
expect("no symbols", check.describe(elf([(".text", TEXT_ADDR, b"\0" * 16)], []))[0], None)

with tempfile.TemporaryDirectory() as work:
    def run(want, data):
        path = os.path.join(work, "app.elf")
        with open(path, "wb") as f:
            f.write(data)
        null = open(os.devnull, "w")
        out, err = sys.stdout, sys.stderr
        sys.stdout = sys.stderr = null
        try:
            code = check.main(["check-olv-import.py", "--want", want, path])
        finally:
            sys.stdout, sys.stderr = out, err
            null.close()
        return code, os.path.exists(path)

    expect("want import, has it", run("import", with_import()), (0, True))
    expect("want import, has none", run("import", without_import()), (1, False))
    expect("want none, has none", run("none", without_import()), (0, True))
    expect("want none, has it", run("none", with_import()), (1, False))
    expect("bad usage", run("maybe", without_import()), (2, True))

CALLS = "include(olv-import.cmake)\nbiscotti_olv_import(App)\n"
expect("calls, option default", check.want_for(CALLS, ""), "import")
expect("calls, option on", check.want_for(CALLS, "BISCOTTI_OLV_IMPORT:BOOL=ON\n"), "import")
expect("calls, option off", check.want_for(CALLS, "BISCOTTI_OLV_IMPORT:BOOL=OFF\n"), "none")
expect("no call", check.want_for("add_wiimote(App)\n", "BISCOTTI_OLV_IMPORT:BOOL=ON\n"), "none")
expect("commented call", check.want_for("# biscotti_olv_import(App)\n", ""), "none")

# The apps whose CMake calls biscotti_olv_import. Twitch, Reddit and Connect have Miiverse post
# chips and LitefinU a Share to Miiverse button; Biscotti Web posts nothing, so an unresolved import
# must never stop it launching.
REPO = os.path.normpath(os.path.join(HERE, "..", ".."))
APPS = {
    "wiiu/TwitchU/app.cmake": "import",
    "wiiu/RedditU/app.cmake": "import",
    "wiiu/SpotifyConnectU/app.cmake": "import",
    "wiiu/BiscottiWeb/app.cmake": "none",
    "wiiu/LitefinU/app.cmake": "import",
}
for app, want in APPS.items():
    expect("app table " + app, check.want_for(check.read_text(os.path.join(REPO, app)), ""), want)

if failures:
    sys.stderr.write("check-olv-import-test: %d failed\n" % failures)
    sys.exit(1)
print("check-olv-import-test: ok")

#!/usr/bin/env python3
"""Checks whether an app's ELF imports nn_olv.rpl, and deletes the ELF when the answer isn't the
one asked for, the way the other link checks do.

  check-olv-import.py --want import file.elf    testclient-olvimport, or an app that calls
                                                biscotti_olv_import: the import has to be there
  check-olv-import.py --want none file.elf      every other app: no import of nn_olv at all
  check-olv-import.py --want-for app.cmake CMakeCache.txt
                                                prints import or none: which of the two an app's
                                                ELF should have, from its CMake and its build

It reads the ELF itself, so it needs no toolchain. The import is wut's .fimport_nn_olv section:
a 16-byte header whose name field says "nn_olv", then one 8-byte stub per imported function, and
the import table is the symbols defined in that section. elf2rpl only writes an import for a
section that holds stubs, so the import counts when the header names nn_olv and at least one
symbol sits past the header. .dimport_nn_olv, the data imports, counts the same way. Prints one
line:

  nn_olv import: 1 function (Initialize__Q2_2nn3olvFPCQ3_2nn3olv15InitializeParam), 0 data
  nn_olv import: none

and exits 1, deleting the ELF, when that isn't what --want asked for.
"""
import os
import struct
import sys

SHT_SYMTAB = 2
HEADER_BYTES = 16
LIBRARY = b"nn_olv"
SHOW = 5


def read_elf(data):
    """(sections, symbols): sections as (name, type, addr, offset, size, link) and symbols as
    (name, value, section index). None for anything that isn't a big-endian 32-bit ELF."""
    if len(data) < 0x34 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 2:
        return None
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    if shoff + shentsize * shnum > len(data) or shstrndx >= shnum:
        return None
    raw = [struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    names_at = raw[shstrndx][4]

    def cstring(at):
        end = data.index(b"\0", at)
        return data[at:end].decode("latin-1")

    sections = [(cstring(names_at + s[0]), s[1], s[3], s[4], s[5], s[6]) for s in raw]
    symbols = []
    for _name, sh_type, _addr, offset, size, link in sections:
        if sh_type != SHT_SYMTAB:
            continue
        strings_at = sections[link][3]
        for i in range(16, size - 15, 16):
            name, value, _size, _info, _other, shndx = struct.unpack_from(">IIIBBH", data, offset + i)
            if name and shndx:
                symbols.append((cstring(strings_at + name), value, shndx))
        break
    return sections, symbols


def imports(data, kind):
    """Names of the symbols in .<kind>import_nn_olv past its header, or None when the section
    isn't there or its header doesn't name nn_olv."""
    sections, symbols = data
    for index, (name, _type, addr, offset, size, _link) in enumerate(sections):
        if name != "." + kind + "import_nn_olv":
            continue
        if size < HEADER_BYTES:
            return None
        return [s for s, value, shndx in symbols if shndx == index and value >= addr + HEADER_BYTES]
    return None


def header_names_library(raw, data, kind):
    sections, _ = data
    for name, _type, _addr, offset, size, _link in sections:
        if name == "." + kind + "import_nn_olv" and size >= HEADER_BYTES:
            return raw[offset + 8:offset + 8 + len(LIBRARY) + 1] == LIBRARY + b"\0"
    return False


def describe(raw):
    """(imported, line) for the ELF's bytes, or (None, why) when it can't be read."""
    data = read_elf(raw)
    if data is None:
        return None, "not a big-endian 32-bit ELF"
    if not data[1]:
        return None, "no symbol table, so the import table can't be read"
    found = {}
    for kind in ("f", "d"):
        names = imports(data, kind)
        if names is not None and not header_names_library(raw, data, kind):
            return None, "." + kind + "import_nn_olv's header doesn't name nn_olv"
        found[kind] = names or []
    count = len(found["f"]) + len(found["d"])
    if not count:
        return False, "nn_olv import: none"
    shown = sorted(found["f"] + found["d"])[:SHOW]
    noun = "function" if len(found["f"]) == 1 else "functions"
    return True, "nn_olv import: %d %s (%s), %d data" % (len(found["f"]), noun, ", ".join(shown), len(found["d"]))


def want_for(cmake_text, cache_text):
    """import when the app's CMake calls biscotti_olv_import and its build didn't turn
    BISCOTTI_OLV_IMPORT off, none otherwise. A line that starts with # is a comment."""
    calls = any(line.strip().startswith("biscotti_olv_import(") for line in cmake_text.splitlines())
    off = any(line.strip() in ("BISCOTTI_OLV_IMPORT:BOOL=OFF", "BISCOTTI_OLV_IMPORT:BOOL=0", "BISCOTTI_OLV_IMPORT:BOOL=FALSE", "BISCOTTI_OLV_IMPORT:BOOL=NO")
              for line in cache_text.splitlines())
    return "import" if calls and not off else "none"


def read_text(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def main(argv):
    if len(argv) == 4 and argv[1] == "--want-for":
        print(want_for(read_text(argv[2]), read_text(argv[3])))
        return 0
    if len(argv) != 4 or argv[1] != "--want" or argv[2] not in ("import", "none"):
        sys.stderr.write("usage: check-olv-import.py --want import|none file.elf\n"
                         "       check-olv-import.py --want-for app.cmake CMakeCache.txt\n")
        return 2
    path = argv[3]
    with open(path, "rb") as f:
        raw = f.read()
    imported, line = describe(raw)
    print(line)
    want = argv[2] == "import"
    if imported is None or imported != want:
        expected = "an nn_olv import" if want else "no nn_olv import"
        sys.stderr.write("check-olv-import: %s should have %s, deleting it\n" % (path, expected))
        os.remove(path)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

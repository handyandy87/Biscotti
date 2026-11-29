#!/usr/bin/env python3
"""Fails the build when an app that must not carry WebKit has a WebKit, WebCore, JavaScriptCore
or WTF symbol defined in its ELF, and deletes the ELF the way the other link checks do.

  check-no-webkit.py file.elf

It reads the ELF's own symbol table, so it needs no toolchain. A defined symbol counts when its
mangled name starts in the WebCore, WebKit, WebKitLegacy, JSC or WTF namespace, with or without
the const, volatile and restrict qualifiers a member function carries. The linker takes archive
members one object at a time, so one stray reference from a native app's code to the engine pulls
that object in, and with it a chain of the rest. Prints one line:

  no WebKit: 0 symbols in WebCore, WebKit, WebKitLegacy, JSC, WTF

With symbols it lists the first few of each and exits 1. An ELF with no symbol table fails too,
since a stripped one can't be told from a clean one.
"""
import os
import re
import struct
import sys

SHT_SYMTAB = 2
NAMESPACES = ("WebCore", "WebKitLegacy", "WebKit", "JSC", "WTF")
MANGLED = re.compile(r"^_ZN[KVr]*(\d+)(.*)$", re.S)
SHOW = 5


def sections(f):
    head = f.read(0x34)
    if head[:4] != b"\x7fELF" or head[4] != 1 or head[5] != 2:
        return None
    shoff, = struct.unpack_from(">I", head, 0x20)
    shentsize, shnum = struct.unpack_from(">HH", head, 0x2E)
    f.seek(shoff)
    table = f.read(shentsize * shnum)
    return [struct.unpack_from(">IIIIIIIIII", table, i * shentsize) for i in range(shnum)]


def defined_names(f, secs):
    """Names of the defined symbols in the first symbol table, or None without one."""
    for _name, sh_type, _flags, _addr, offset, size, link, *_ in secs:
        if sh_type != SHT_SYMTAB:
            continue
        f.seek(secs[link][4])
        strings = f.read(secs[link][5])
        f.seek(offset)
        data = f.read(size)
        names = []
        for i in range(16, len(data) - 15, 16):
            name, _value, _size, _info, _other, shndx = struct.unpack_from(">IIIBBH", data, i)
            if shndx == 0 or not name:
                continue
            names.append(strings[name:strings.index(b"\0", name)].decode("latin-1"))
        return names
    return None


def namespace_of(name):
    m = MANGLED.match(name)
    if not m:
        return None
    length = int(m.group(1))
    word = m.group(2)[:length]
    return word if word in NAMESPACES else None


def scan(names):
    found = {ns: [] for ns in NAMESPACES}
    for name in names:
        ns = namespace_of(name)
        if ns:
            found[ns].append(name)
    return found


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = sys.argv[1]
    with open(path, "rb") as f:
        secs = sections(f)
        if secs is None:
            sys.exit(f"{path}: not a 32-bit big-endian ELF")
        names = defined_names(f, secs)
    if names is None:
        print(f"{path}: no symbol table, can't tell whether WebKit is in it", file=sys.stderr)
        os.remove(path)
        sys.exit(1)
    found = scan(names)
    total = sum(len(v) for v in found.values())
    print(f"no WebKit: {total} symbols in {', '.join(NAMESPACES)}")
    if not total:
        return
    for ns in NAMESPACES:
        for name in found[ns][:SHOW]:
            print(f"  {ns}: {name}", file=sys.stderr)
        if len(found[ns]) > SHOW:
            print(f"  {ns}: and {len(found[ns]) - SHOW} more", file=sys.stderr)
    print(f"{path}: this app type carries no WebKit, but {total} of its symbols are", file=sys.stderr)
    os.remove(path)
    sys.exit(1)


if __name__ == "__main__":
    main()

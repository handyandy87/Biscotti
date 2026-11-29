#!/usr/bin/env python3
"""Reports how much of the loader's 64 MiB code area the app takes, warns when it gets close and
fails the build when it can't fit.

The loader takes two blocks out of the code area: the app's text, and one buffer it reads the
RPX's relocation sections into, still compressed, before it inflates them in chunks. This works
out both and prints one line:

  code area: 51.0 MiB text + 6.0 MiB relocation = 57.0 of 64 MiB

  check-codearea.py file.elf [--budget MiB] [--type TYPE [--flavor base|jit|dfg] [--slack MiB]]
  check-codearea.py file.rpx

From an ELF, it does what elf2rpl does to get the same numbers: text is every SHF_ALLOC section in
0x02000000-0x0FFFFFFF, measured from 0x02000000 to the end of the last one and rounded up to 32
bytes (the RPX's textSize). Relocation is every relocation section of an SHF_ALLOC section with
each R_PPC_REL32 split into a GHS_REL16_HI in place and a GHS_REL16_LO added at the end, then
compressed with zlib level 6 behind a 4-byte size, except the ones under 0x18 bytes, which stay as
they are. The sections at 0x10000000 and up (rodata, data, bss, eh_frame), the import and export
sections at 0xC0000000 and the symbol and string tables go to the data and load areas.

From an RPX, it reads what the loader reads: textSize from the file info, and the file span the
sections that aren't SHF_ALLOC cover (the relocation sections), less the file info and CRCs.

Warns past 58 MiB and deletes the ELF past 62 MiB, so elf2rpl never turns it into an RPX.
--budget MiB is the app's own ceiling: past it the check fails and deletes the ELF the same way,
and a second line says how much of it is left:

  budget: 58 MiB, 1.0 left

--type TYPE reads the ceiling for that app type and flavor from app-types.txt, next to this
file. The budget can't be past it, plus --slack for the trims a build turned off, and with no
--budget the ceiling is the budget. A line after the first names it:

  type: web (base), ceiling 51.2 MiB

An RPX is only measured.

Not established: what else Aroma or the system puts in the 64 MiB before the app loads. The 58
and 62 MiB limits leave 2 MiB of that unknown.
"""
import os
import struct
import sys
import zlib

SHT_RELA = 4
SHF_ALLOC = 0x2
SHT_RPL_IMPORTS = 0x80000002
SHT_RPL_CRCS = 0x80000003
SHT_RPL_FILEINFO = 0x80000004
R_PPC_REL32 = 26
R_PPC_GHS_REL16_HI = 252
R_PPC_GHS_REL16_LO = 253
DEFLATE_MIN = 0x18
TEXT_ALIGN = 32
CODE_BASE = 0x02000000
CODE_END = 0x10000000
CODE_AREA = 64 << 20
WARN_AT = 58 << 20
FAIL_AT = 62 << 20
MIB = 1 << 20
FLAVORS = ("base", "jit", "dfg")
TYPES_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "app-types.txt")


def load_types(path=TYPES_FILE):
    """{type: (base, jit, dfg, webkit)} from app-types.txt, ceilings in MiB."""
    types = {}
    with open(path) as f:
        for line in f:
            line = line.split("#", 1)[0].split()
            if len(line) == 5 and line[4] in ("yes", "no"):
                types[line[0]] = (float(line[1]), float(line[2]), float(line[3]), line[4] == "yes")
    return types


def headers(f):
    head = f.read(0x34)
    if head[:4] != b"\x7fELF" or head[4] != 1 or head[5] != 2:
        return None
    shoff, = struct.unpack_from(">I", head, 0x20)
    shentsize, shnum = struct.unpack_from(">HH", head, 0x2E)
    f.seek(shoff)
    table = f.read(shentsize * shnum)
    return [struct.unpack_from(">IIIIIIIIII", table, i * shentsize) for i in range(shnum)]


def is_rpx(f):
    f.seek(7)
    abi = f.read(2)
    f.seek(0)
    return abi == b"\xca\xfe"


def text_size(sections):
    end = CODE_BASE
    for _name, _type, flags, addr, _offset, size, *_ in sections:
        if flags & SHF_ALLOC and CODE_BASE <= addr < CODE_END:
            end = max(end, addr + size)
    return -(-(end - CODE_BASE) // TEXT_ALIGN) * TEXT_ALIGN


def split_rel32(relocs):
    """elf2rpl's rewrite: each R_PPC_REL32 becomes a GHS_REL16_HI where it was and a GHS_REL16_LO
    two bytes on, and the LO entries go after all the others."""
    out = bytearray(relocs)
    added = bytearray()
    for i in range(0, len(relocs), 12):
        offset, info, addend = struct.unpack_from(">IIi", relocs, i)
        if info & 0xFF == R_PPC_REL32:
            struct.pack_into(">I", out, i + 4, (info & ~0xFF) | R_PPC_GHS_REL16_HI)
            added += struct.pack(">IIi", offset + 2, (info & ~0xFF) | R_PPC_GHS_REL16_LO, addend + 2)
    return bytes(out + added)


def packed_size(data):
    if len(data) < DEFLATE_MIN:
        return len(data)
    return 4 + len(zlib.compress(data, 6))


def reloc_size(f, sections):
    total = 0
    for _name, sh_type, _flags, _addr, offset, size, _link, info, *_ in sections:
        if sh_type == SHT_RELA and sections[info][2] & SHF_ALLOC:
            f.seek(offset)
            total += packed_size(split_rel32(f.read(size)))
    return total


def rpx_sizes(f, sections):
    text = 0
    low, high = None, 0
    for _name, sh_type, flags, _addr, offset, size, *_ in sections[1:]:
        if sh_type == SHT_RPL_FILEINFO:
            f.seek(offset)
            info = f.read(size)
            if flags & 0x08000000:
                info = zlib.decompress(info[4:])
            text, = struct.unpack_from(">I", info, 4)
            continue
        if not size or flags & SHF_ALLOC or sh_type in (SHT_RPL_IMPORTS, SHT_RPL_CRCS):
            continue
        low = offset if low is None else min(low, offset)
        high = max(high, offset + size)
    return text, high - (low or 0)


def main():
    args = sys.argv[1:]
    budget = None
    app_type = None
    flavor = "base"
    slack = 0.0
    paths = []
    try:
        while args:
            arg = args.pop(0)
            if arg == "--budget":
                budget = float(args.pop(0)) * MIB
            elif arg == "--type":
                app_type = args.pop(0)
            elif arg == "--flavor":
                flavor = args.pop(0)
            elif arg == "--slack":
                slack = float(args.pop(0)) * MIB
            else:
                paths.append(arg)
    except (ValueError, IndexError):
        sys.exit(__doc__)
    if len(paths) != 1 or flavor not in FLAVORS:
        sys.exit(__doc__)
    args = paths
    ceiling = None
    if app_type is not None:
        types = load_types()
        if app_type not in types:
            sys.exit(f"{app_type}: not an app type in app-types.txt ({', '.join(sorted(types))})")
        ceiling = types[app_type][FLAVORS.index(flavor)] * MIB + slack
    path = args[0]
    with open(path, "rb") as f:
        sections = headers(f)
        if sections is None:
            sys.exit(f"{path}: not a 32-bit big-endian ELF")
        rpx = is_rpx(f)
        if rpx:
            text, reloc = rpx_sizes(f, sections)
        else:
            text = text_size(sections)
            reloc = reloc_size(f, sections)
    total = text + reloc
    print(f"code area: {text / MIB:.1f} MiB text + {reloc / MIB:.1f} MiB relocation = "
          f"{total / MIB:.1f} of {CODE_AREA // MIB} MiB")
    if rpx:
        return
    if ceiling is not None:
        print(f"type: {app_type} ({flavor}), ceiling {ceiling / MIB:g} MiB")
        if budget is None:
            budget = ceiling
        elif budget > ceiling + 1:
            print(f"{path}: its {budget / MIB:g} MiB budget is past the {ceiling / MIB:g} MiB ceiling "
                  f"of a {app_type} app", file=sys.stderr)
            os.remove(path)
            sys.exit(1)
    if budget is not None:
        print(f"budget: {budget / MIB:g} MiB, {(budget - total) / MIB:.1f} left")
    if budget is not None and total > budget:
        print(f"{path}: past its {budget / MIB:g} MiB budget", file=sys.stderr)
        os.remove(path)
        sys.exit(1)
    if total > FAIL_AT:
        print(f"{path}: past {FAIL_AT // MIB} MiB, the loader won't take it", file=sys.stderr)
        os.remove(path)
        sys.exit(1)
    if total > WARN_AT:
        print(f"warning: {path} passes {WARN_AT // MIB} MiB of the {CODE_AREA // MIB} MiB code area",
              file=sys.stderr)


if __name__ == "__main__":
    main()

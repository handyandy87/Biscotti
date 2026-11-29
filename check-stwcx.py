#!/usr/bin/env python3
"""Fails the build when a stwcx. in the app has no dcbst on the same address right before it.

Espresso's cores only keep lwarx/stwcx. atomic between them when the reserved block is flushed
with dcbst first. espresso/as puts one in front of every stwcx. in what the engine compiles, and
this checks nothing got past it. devkitPPC's libstdc++ and libsupc++ come compiled already, so a
stwcx. the link's map places in a member of one of those two archives gets counted and let
through. The same function linked from anything else fails, weak copies included.

  check-stwcx.py file.elf file.map [--allowlist FILE | --write-allowlist FILE] [--let-through-object NAME ...]

The map is the one ld wrote for file.elf with -Map. --write-allowlist writes what got let through,
per archive member and function, and --allowlist fails on a member or function that isn't in the
file or on a count that grew. --let-through-object lets through and counts the sites from an object
whose file name is NAME, for a test that leaves the dcbst out on purpose. Deletes the ELF on any
failure, so elf2rpl never turns it into an RPX.
"""
import argparse
import os
import re
import struct
import sys

SHT_PROGBITS = 1
SHT_SYMTAB = 2
SHF_EXECINSTR = 0x4
STT_FUNC = 2
# stwcx. rS,rA,rB is primary opcode 31, extended opcode 150, record bit set: the last byte is 0x2d
# and the one before it ends in binary 001.
STWCX = re.compile(rb"[\x7c-\x7f][\x00-\xff][" + re.escape(bytes(range(1, 256, 8))) + rb"]\x2d", re.DOTALL)
PREBUILT = ("libstdc++.a", "libsupc++.a")
MAP_START = "Linker script and memory map"
# An output section starts in column 0 and an input section in column 1. Either one's name gets a
# line to itself when it's too long, with the address and size on the next line. Symbol lines,
# script statements and fill are indented further or have no size, so they don't match.
MAP_SECTION = re.compile(r"^(?:(?P<out>\S+)| (?P<in>[^\s*]\S*))(?:\n[ \t]+|[ \t]+)0x(?P<addr>[0-9a-fA-F]+)"
                         r"[ \t]+0x(?P<size>[0-9a-fA-F]+)(?:[ \t]+(?P<file>\S[^\n]*))?$", re.M)
MEMBER = re.compile(r"^(?P<archive>.+\.a)\((?P<member>[^()]+)\)$")


class Failure(Exception):
    pass


def is_stwcx(word):
    return word & 0xFC0007FF == 0x7C00012D


def is_dcbst_for(word, stwcx):
    return word & 0xFFE007FF == 0x7C00006C and word & 0x001FF800 == stwcx & 0x001FF800


def load(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 2:
        raise Failure(f"{path}: not a 32-bit big-endian ELF")
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    headers = [struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    return data, headers, headers[shstrndx][4]


def cstring(data, at):
    return data[at:data.index(b"\0", at)].decode(errors="replace")


def unfixed(data, headers, shstrtab):
    found = []
    for name, sh_type, flags, sh_addr, offset, size, *_ in headers:
        if sh_type != SHT_PROGBITS or not flags & SHF_EXECINSTR:
            continue
        section = cstring(data, shstrtab + name)
        for match in STWCX.finditer(data, offset, offset + size):
            at = match.start()
            if (at - offset) % 4:
                continue
            word, = struct.unpack_from(">I", data, at)
            if not is_stwcx(word):
                continue
            before = struct.unpack_from(">I", data, at - 4)[0] if at - 4 >= offset else 0
            if not is_dcbst_for(before, word):
                found.append((sh_addr + at - offset, section))
    return found


def functions(data, headers):
    found = []
    for _name, sh_type, _flags, _addr, offset, size, link, _info, _align, entsize in headers:
        if sh_type != SHT_SYMTAB:
            continue
        strtab = headers[link][4]
        for i in range(size // entsize):
            name, value, sym_size, info = struct.unpack_from(">IIIB", data, offset + i * entsize)
            if info & 0xF != STT_FUNC or not sym_size:
                continue
            found.append((value, value + sym_size, cstring(data, strtab + name)))
    found.sort()
    return found


def containing(ranges, address):
    low, high = 0, len(ranges)
    while low < high:
        middle = (low + high) // 2
        if ranges[middle][0] <= address:
            low = middle + 1
        else:
            high = middle
    if low and ranges[low - 1][0] <= address < ranges[low - 1][1]:
        return ranges[low - 1]
    return None


def read_map(path, elf):
    """Returns {output section: sorted [(start, end, input file, input section)]} from ld's map."""
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            text = f.read()
    except OSError as e:
        raise Failure(f"{path}: can't read the linker map ({e.strerror}); the link needs -Wl,-Map={path}")
    start = text.find(MAP_START)
    output = re.search(r"^OUTPUT\((\S+) ", text, re.M)
    if start < 0 or not output:
        raise Failure(f"{path}: not a GNU ld map")
    if os.path.basename(output.group(1)) != os.path.basename(elf):
        raise Failure(f"{path}: map is for {output.group(1)}, not {elf}")
    sections = {}
    current = None
    for match in MAP_SECTION.finditer(text, start):
        if match["out"]:
            current = sections.setdefault(match["out"], [])
            continue
        size = int(match["size"], 16)
        if current is None or not size or not match["file"]:
            continue
        addr = int(match["addr"], 16)
        current.append((addr, addr + size, match["file"].strip(), match["in"]))
    for inputs in sections.values():
        inputs.sort()
    return sections


def prebuilt_member(source, devkitppc):
    """Returns "libstdc++.a(locale.o)" when source is a member of a prebuilt archive under devkitPPC."""
    match = MEMBER.match(source)
    if not match:
        return None
    archive = os.path.realpath(match["archive"])
    if os.path.basename(archive) not in PREBUILT:
        return None
    if not archive.startswith(os.path.join(os.path.realpath(devkitppc), "")):
        return None
    return f"{os.path.basename(archive)}({match['member']})"


def sort_sites(sites, funcs, sections, devkitppc, objects=()):
    """Splits sites into ({(member, function): count} let through, [lines for the ones that fail],
    {(object, function): count} let through by name)."""
    let_through = {}
    bad = []
    asked = {}
    for address, section in sites:
        func = containing(funcs, address)
        name = func[2] if func else None
        source = containing(sections.get(section, []), address)
        member = prebuilt_member(source[2], devkitppc) if source else None
        if member:
            key = (member, name or source[3])
            let_through[key] = let_through.get(key, 0) + 1
        elif source and os.path.basename(source[2]) in objects:
            key = (os.path.basename(source[2]), name or source[3])
            asked[key] = asked.get(key, 0) + 1
        else:
            origin = source[2] if source else "nowhere in the map"
            bad.append(f"  {address:#x} in {name or 'no function'} from {origin}")
    return let_through, bad, asked


def write_allowlist(path, let_through):
    with open(path, "w") as f:
        for (member, function), count in sorted(let_through.items()):
            f.write(f"{member} {function} {count}\n")


def read_allowlist(path):
    allowed = {}
    try:
        with open(path) as f:
            lines = f.read().splitlines()
    except OSError as e:
        raise Failure(f"{path}: can't read the allowlist ({e.strerror})")
    for number, line in enumerate(lines, 1):
        if not line.strip() or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) != 3 or not parts[2].isdigit():
            raise Failure(f"{path}:{number}: expected \"member function count\"")
        allowed[(parts[0], parts[1])] = int(parts[2])
    return allowed


def against_allowlist(let_through, allowed):
    members = {member for member, _ in allowed}
    bad = []
    for (member, function), count in sorted(let_through.items()):
        if member not in members:
            bad.append(f"  {member}: member isn't in the allowlist ({function}, {count})")
        elif (member, function) not in allowed:
            bad.append(f"  {member} {function}: function isn't in the allowlist ({count})")
        elif count > allowed[(member, function)]:
            bad.append(f"  {member} {function}: {count} sites, the allowlist has {allowed[(member, function)]}")
    return bad


def check(elf, map_path, allowlist=None, write=None, devkitppc=None, objects=()):
    """Returns the error lines, empty when the ELF passes."""
    if devkitppc is None:
        devkitppc = os.path.join(os.environ.get("DEVKITPRO", "/opt/devkitpro"), "devkitPPC")
    data, headers, shstrtab = load(elf)
    sections = read_map(map_path, elf)
    sites = unfixed(data, headers, shstrtab)
    let_through, bad, asked = sort_sites(sites, functions(data, headers), sections, devkitppc, set(objects))
    if let_through:
        print(f"{elf}: {sum(let_through.values())} stwcx. without dcbst in {len(let_through)} functions from "
              "devkitPPC's prebuilt libstdc++ and libsupc++, let through", file=sys.stderr)
    for name in sorted({name for name, _ in asked}):
        count = sum(n for (object_name, _), n in asked.items() if object_name == name)
        functions_in = sum(1 for object_name, _ in asked if object_name == name)
        print(f"{elf}: {count} stwcx. without dcbst in {functions_in} functions from {name}, let through as asked",
              file=sys.stderr)
    if bad:
        return [f"{elf}: stwcx. without a dcbst on the same address in front of it:"] + bad
    if write:
        write_allowlist(write, let_through)
    if allowlist:
        over = against_allowlist(let_through, read_allowlist(allowlist))
        if over:
            return [f"{elf}: stwcx. let through that {allowlist} doesn't allow:"] + over
    return []


def main(argv=None):
    parser = argparse.ArgumentParser(description="Fails when a stwcx. has no dcbst for its address before it.")
    parser.add_argument("elf")
    parser.add_argument("map")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--allowlist", metavar="FILE")
    modes.add_argument("--write-allowlist", metavar="FILE")
    parser.add_argument("--let-through-object", metavar="NAME", action="append", default=[])
    args = parser.parse_args(argv)
    try:
        errors = check(args.elf, args.map, args.allowlist, args.write_allowlist, objects=args.let_through_object)
    except Failure as e:
        errors = [str(e)]
    if not errors:
        return 0
    print("\n".join(errors[:21]), file=sys.stderr)
    if len(errors) > 21:
        print(f"  and {len(errors) - 21} more", file=sys.stderr)
    if os.path.exists(args.elf):
        os.remove(args.elf)
    return 1


if __name__ == "__main__":
    sys.exit(main())

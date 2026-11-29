#!/usr/bin/env python3
"""Fails the build when __init or __fini reaches its runner through a stub inside itself.

__init and __fini each call the runner for the constructor or destructor table with a bl. When the
runner is more than 32 MiB away, the linker puts a long-branch stub straight after the bl, so the
runner returns into the stub and runs again, forever. crt-order.ld keeps the runners close.

  check-crt-calls.py file.elf

Deletes the ELF when it finds one, so elf2rpl never turns it into an RPX.
"""
import os
import struct
import sys

BLR = 0x4E800020
SHT_SYMTAB = 2


def load(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 2:
        sys.exit(f"{path}: not a 32-bit big-endian ELF")
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum = struct.unpack_from(">HH", data, 0x2E)
    headers = [struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    return data, headers


def symbols(data, headers, wanted):
    found = {}
    for _name, sh_type, _flags, _addr, offset, size, link, _info, _align, entsize in headers:
        if sh_type != SHT_SYMTAB:
            continue
        strtab = headers[link][4]
        for i in range(size // entsize):
            name, value = struct.unpack_from(">II", data, offset + i * entsize)
            end = data.index(b"\0", strtab + name)
            text = data[strtab + name:end].decode()
            if text in wanted:
                found[text] = value
    return found


def file_offset(headers, addr):
    for _name, sh_type, flags, sh_addr, offset, size, *_ in headers:
        if flags & 0x2 and sh_type == 1 and sh_addr <= addr < sh_addr + size:
            return offset + addr - sh_addr
    return None


def main():
    path = sys.argv[1]
    data, headers = load(path)
    found = symbols(data, headers, {"__init", "__fini"})
    bad = []
    for name in ("__init", "__fini"):
        start = found.get(name)
        offset = start is not None and file_offset(headers, start)
        if not offset:
            bad.append(f"  no {name} in the ELF")
            continue
        # A bl whose target falls between the function's start and its blr is a call into a stub
        # the linker put inside the function.
        branches = []
        pc = start
        while True:
            insn, = struct.unpack_from(">I", data, offset + pc - start)
            if insn == BLR:
                break
            if insn & 0xFC000003 == 0x48000001:
                displacement = insn & 0x03FFFFFC
                if displacement & 0x02000000:
                    displacement -= 0x04000000
                branches.append((pc, pc + displacement))
            pc += 4
        for at, target in branches:
            if start <= target <= pc:
                bad.append(f"  {name}: the bl at {at:#x} goes to a stub at {target:#x} inside {name}")
    if bad:
        print(f"{path}: the constructor or destructor table would run in a loop:", file=sys.stderr)
        print("\n".join(bad), file=sys.stderr)
        os.remove(path)
        sys.exit(1)


main()

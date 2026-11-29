#!/usr/bin/env python3
"""Fails the build when a long-branch stub leads to one of libgcc's register save helpers.

A prologue GCC builds for size copies CR into r12, calls _savegpr_N or _savefpr_N and stores r12
after the call, counting on the helper to leave r12 alone. The linker's long-branch stub is
lis r12 / addi r12 / mtctr r12 / bctr, so a call that needs one saves the helper's address as the
caller's CR, and the function hands garbage back in cr2-cr4 when it returns. crt-order.ld keeps
the helpers within reach of every caller.

  check-savres-calls.py file.elf

Deletes the ELF when it finds one, so elf2rpl never turns it into an RPX.
"""
import os
import re
import struct
import sys

SHT_SYMTAB = 2
MTCTR_R12_BCTR = bytes.fromhex("7d8903a64e800420")
HELPER = re.compile(r"^_save(gpr|fpr)_\d+$")


def load(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 2:
        sys.exit(f"{path}: not a 32-bit big-endian ELF")
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum = struct.unpack_from(">HH", data, 0x2E)
    headers = [struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    return data, headers


def helpers(data, headers):
    found = {}
    for _name, sh_type, _flags, _addr, offset, size, link, _info, _align, entsize in headers:
        if sh_type != SHT_SYMTAB:
            continue
        strtab = headers[link][4]
        for i in range(size // entsize):
            name, value = struct.unpack_from(">II", data, offset + i * entsize)
            end = data.index(b"\0", strtab + name)
            text = data[strtab + name:end].decode(errors="replace")
            if HELPER.match(text):
                found[value] = text
    return found


def main():
    path = sys.argv[1]
    data, headers = load(path)
    targets = helpers(data, headers)
    if not targets:
        return
    bad = []
    for _name, sh_type, flags, sh_addr, offset, size, *_ in headers:
        # Executable PROGBITS: the app's code.
        if sh_type != 1 or not flags & 0x4:
            continue
        end = offset + size
        at = data.find(MTCTR_R12_BCTR, offset, end)
        while at != -1:
            if at - 8 >= offset:
                lis, addi = struct.unpack_from(">II", data, at - 8)
                if lis & 0xFFFF0000 == 0x3D800000 and addi & 0xFFFF0000 == 0x398C0000:
                    low = addi & 0xFFFF
                    target = ((lis & 0xFFFF) << 16) + (low - 0x10000 if low & 0x8000 else low)
                    if target in targets:
                        bad.append(f"  stub at {sh_addr + at - 8 - offset:#x} leads to {targets[target]}")
            at = data.find(MTCTR_R12_BCTR, at + 4, end)
    if bad:
        print(f"{path}: calls to libgcc's save helpers go through stubs that overwrite r12:", file=sys.stderr)
        print("\n".join(bad[:20]), file=sys.stderr)
        if len(bad) > 20:
            print(f"  and {len(bad) - 20} more", file=sys.stderr)
        os.remove(path)
        sys.exit(1)


main()

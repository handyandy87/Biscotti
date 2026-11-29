#!/usr/bin/env python3
"""Checks hangwatch.cpp's watchdog in a linked jsctest ELF.

  check-watchdog.py file.elf

Runs powerpc-eabi-nm and powerpc-eabi-objdump (NM and OBJDUMP, or next to NM). Fails and deletes
the ELF when:
- reading __syscall_malloc_lock or WTF::Thread::resume the way codeanchor.h does doesn't give the
  address nm has for sMallocSpinLock or WTF's stoppedThreadCount;
- the watchdog thread's loop, its report or the alarm callback calls anything but OSReport,
  OSSleepTicks, OSGetSystemTime and libgcc's 64-bit division, which take no lock and allocate
  nothing.
Also prints which of libwiiucompat's generic atomics, the only code that takes atomic.c's
genericLock, the link has. An ELF without hangwatch.cpp passes.
"""
import os
import re
import subprocess
import sys

ANCHORS = {
    "__syscall_malloc_lock": "sMallocSpinLock",
    "_ZN3WTF6Thread6resumeERKNS_19ThreadSuspendLockerE": "_ZN3WTFL18stoppedThreadCountE",
}
ANCHOR_INSTRUCTIONS = 32
# The functions the watchdog runs on core 2 or the alarm runs on core 1, by their names in the
# anonymous namespace.
ROOTS = ("5watch", "11reportStall", "9alarmTick")
ALLOWED = {"OSReport", "OSSleepTicks", "OSGetSystemTime", "__divdi3", "__udivdi3"}
GENERIC_ATOMICS = ("__atomic_load", "__atomic_store", "__atomic_exchange", "__atomic_compare_exchange")
CALL = re.compile(r"^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} ){4})\s*bl\s+([0-9a-f]+)\s+<([^>+]+)")
WORD = re.compile(r"^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} ){4})")


def tool(name):
    if os.environ.get(name.upper()):
        return os.environ[name.upper()]
    nm = os.environ.get("NM", "powerpc-eabi-nm")
    return nm[: -len("nm")] + name if nm.endswith("nm") else name


def decode_anchor(words):
    """The same reading as codeanchor.h's decodeAnchor."""
    high_register, high = -1, 0
    for word in words:
        opcode, target, base = word >> 26, (word >> 21) & 31, (word >> 16) & 31
        low = word & 0xFFFF
        if low & 0x8000:
            low -= 0x10000
        if opcode == 15 and not base:
            high_register, high = target, (word << 16) & 0xFFFFFFFF
            continue
        if high_register < 0 or base != high_register:
            continue
        if opcode == 14 or 32 <= opcode <= 45:
            return (high + low) & 0xFFFFFFFF
    return 0


def symbols(elf):
    out = subprocess.run([tool("nm"), "-S", elf], check=True, capture_output=True, text=True).stdout
    table = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 4:
            table[parts[3]] = (int(parts[0], 16), int(parts[1], 16))
        elif len(parts) == 3 and parts[1] not in "Uw":
            table[parts[2]] = (int(parts[0], 16), 0)
    return table


def disassemble(elf, start, size):
    out = subprocess.run([tool("objdump"), "-d", f"--start-address={start:#x}", f"--stop-address={start + size:#x}", elf],
        check=True, capture_output=True, text=True).stdout
    return out.splitlines()


def words(lines):
    return [int(m.group(2).replace(" ", ""), 16) for m in map(WORD.match, lines) if m]


def check(elf):
    table = symbols(elf)
    problems = []
    if not any("hangwatch" in name for name in table):
        print(f"{elf}: no watchdog")
        return []
    # Internal linkage puts an L in front of the length.
    local = {name.split("_GLOBAL__N_1")[-1].lstrip("L"): name for name in table if "hangwatch" in name and "_GLOBAL__N_1" in name}
    roots = [name for suffix, name in local.items() if suffix.startswith(ROOTS)]
    if len(roots) != len(ROOTS):
        problems.append(f"found {len(roots)} of the watchdog's {len(ROOTS)} entry functions")

    for function, variable in ANCHORS.items():
        if function not in table or variable not in table:
            problems.append(f"{function} or {variable} not in the ELF")
            continue
        start, size = table[function]
        got = decode_anchor(words(disassemble(elf, start, size or 4 * ANCHOR_INSTRUCTIONS))[:ANCHOR_INSTRUCTIONS])
        want = table[variable][0]
        line = f"{variable} at {want:08x}, read from {function} as {got:08x}"
        print(line)
        if got != want:
            problems.append(line)

    by_address = {address: name for name, (address, _) in table.items()}
    seen, todo, external = set(), list(roots), set()
    while todo:
        name = todo.pop()
        if name in seen:
            continue
        seen.add(name)
        start, size = table[name]
        for m in map(CALL.match, disassemble(elf, start, size)):
            if not m:
                continue
            target = int(m.group(3), 16)
            callee = by_address.get(target)
            if not callee:
                # The linker's veneer for a far call: lis r12, addi r12, mtctr, bctr.
                far = decode_anchor(words(disassemble(elf, target, 16)))
                callee = by_address.get(far, f"{m.group(4)} at {target:08x}")
            if "hangwatch" in callee:
                todo.append(callee)
            else:
                external.add(callee)
    print(f"watchdog report path: {len(seen)} functions, calls {', '.join(sorted(external)) or 'nothing'} outside them")
    for callee in sorted(external - ALLOWED):
        problems.append(f"the watchdog's report path calls {callee}")

    linked = [name for name in GENERIC_ATOMICS if name in table]
    print(f"genericLock: taken by {', '.join(linked)}" if linked else "genericLock: no generic atomic in the link, so nothing takes it")
    return problems


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 1:
        print(__doc__.strip().splitlines()[2].strip(), file=sys.stderr)
        return 2
    problems = check(argv[0])
    for problem in problems:
        print(f"{argv[0]}: {problem}", file=sys.stderr)
    if problems:
        os.remove(argv[0])
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

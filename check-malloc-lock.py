#!/usr/bin/env python3
"""Fails when wut's malloc spin lock shares a 32-byte granule with a symbol another core could store to.

Every malloc and free on every core takes sMallocSpinLock (16 bytes in wut's .bss). A store to
a neighbor in its granule from the other core breaks the reservation, so the lock stays alone
except for words written once at startup.

  check-malloc-lock.py file.elf

Runs powerpc-eabi-nm on the ELF. crt-order.ld's .bss rule starts a granule with the lock and pads
the rest, so a lock that doesn't start one means the rule didn't apply, and that fails. Then it
lists every symbol whose range overlaps the lock's granule. Allowed neighbors:
- sHeapHandle, sHeapBase and sHeapMaxSize, wut's sbrk heap. __init_wut_sbrk_heap sets them once
  at startup and __fini_wut_sbrk_heap clears them at exit. __wut_sbrk_r only reads them.
  sHeapSize is not allowed: sbrk updates it atomically at runtime.
sSyncSpinLock, wut's second spin lock, is not allowed. It is the next 16 bytes of wut_thread.o's .bss,
and the syscall lock and cond paths write it from any core. The .bss rule keeps it out.
An ELF without the lock passes. Anything else exits 1 with its name and address.
"""
import os
import subprocess
import sys

GRANULE = 32
LOCK = "sMallocSpinLock"
ALLOWED = {"sHeapHandle", "sHeapBase", "sHeapMaxSize"}


def parse(text):
    """Returns [(address, size, name)] from `nm -n -S` output. Symbols with no size get 1.
    Undefined, text and absolute symbols are left out. Weak and unique ones with an address are data
    like any other."""
    syms = []
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 4:
            addr, size, kind, name = parts
        elif len(parts) == 3:
            addr, kind, name = parts
            size = "1"
        else:
            continue
        if kind in "Uwv" or kind.lower() in "at":
            continue
        try:
            syms.append((int(addr, 16), max(int(size, 16), 1), name))
        except ValueError:
            pass
    return syms


def aligned(lock):
    """True when the lock starts its granule, where crt-order.ld's .bss rule puts it."""
    return lock[0] % GRANULE == 0


def neighbors(syms):
    """Returns (lock, [offenders]), or (None, []) when the lock isn't there."""
    lock = next((s for s in syms if s[2] == LOCK), None)
    if lock is None:
        return None, []
    lo = lock[0] & ~(GRANULE - 1)
    hi = lo + GRANULE
    bad = [s for s in syms
           if s is not lock and s[0] < hi and s[0] + s[1] > lo and s[2] not in ALLOWED]
    return lock, bad


def main(argv):
    if len(argv) != 2:
        print(__doc__)
        return 2
    nm = os.environ.get("NM") or "powerpc-eabi-nm"
    out = subprocess.run([nm, "-n", "-S", argv[1]], capture_output=True, text=True)
    if out.returncode != 0:
        print("check-malloc-lock: nm failed: " + out.stderr.strip())
        return 1
    lock, bad = neighbors(parse(out.stdout))
    if lock is None:
        print("malloc lock: %s isn't in this link, nothing to check" % LOCK)
        return 0
    if not aligned(lock):
        print("check-malloc-lock: %s at 0x%08x doesn't start a %d-byte granule, so crt-order.ld's .bss rule"
              " didn't apply" % (LOCK, lock[0], GRANULE))
    for addr, size, name in bad:
        print("check-malloc-lock: %s at 0x%08x shares a %d-byte granule with %s at 0x%08x"
              % (name, addr, GRANULE, LOCK, lock[0]))
    if bad or not aligned(lock):
        return 1
    print("malloc lock: %s at 0x%08x has no written neighbor in its %d-byte granule" % (LOCK, lock[0], GRANULE))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

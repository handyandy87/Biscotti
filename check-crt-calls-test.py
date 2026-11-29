#!/usr/bin/env python3
# Tests check-crt-calls.py and check-savres-calls.py against tiny hand-built big-endian ELFs: a clean
# one passes and keeps its file, a stub inside __init or __fini, a missing symbol and a stub to a
# save helper fail and delete the ELF.

import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CRT = os.path.join(HERE, 'check-crt-calls.py')
SAVRES = os.path.join(HERE, 'check-savres-calls.py')

BLR = 0x4E800020
BASE = 0x02000000
failures = 0


def expect(label, ok):
    global failures
    print(('ok   ' if ok else 'FAIL ') + label)
    failures += 0 if ok else 1


def bl(displacement):
    return 0x48000001 | (displacement & 0x03FFFFFC)


def words(*insns):
    return b''.join(struct.pack('>I', i) for i in insns)


def build(path, text, symbols):
    # Sections: null, .text (alloc, exec), .symtab, .strtab. symbols maps a name to an address.
    strtab = b'\0'
    names = {}
    for name in symbols:
        names[name] = len(strtab)
        strtab += name.encode() + b'\0'
    symtab = b'\0' * 16
    for name, addr in symbols.items():
        symtab += struct.pack('>IIIBBH', names[name], addr, 0, 0x12, 0, 1)
    ehsize, shentsize = 52, 40
    text_off = ehsize
    sym_off = text_off + len(text)
    str_off = sym_off + len(symtab)
    shoff = (str_off + len(strtab) + 3) & ~3
    header = b'\x7fELF' + bytes([1, 2, 1]) + b'\0' * 9
    header += struct.pack('>HHIIIIIHHHHHH', 2, 20, 1, 0, 0, shoff, 0, ehsize, 0, 0, shentsize, 4, 0)
    sections = [
        (0,) * 10,
        (0, 1, 0x6, BASE, text_off, len(text), 0, 0, 4, 0),
        (0, 2, 0, 0, sym_off, len(symtab), 3, 0, 4, 16),
        (0, 3, 0, 0, str_off, len(strtab), 0, 0, 1, 0),
    ]
    with open(path, 'wb') as f:
        f.write(header + text + symtab + strtab)
        f.write(b'\0' * (shoff - f.tell()))
        for s in sections:
            f.write(struct.pack('>IIIIIIIIII', *s))


def run(script, path):
    p = subprocess.run([sys.executable, script, path], capture_output=True, text=True)
    return p.returncode, p.stderr


def case(script, label, text, symbols, code, gone):
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, 'app.elf')
        build(path, text, symbols)
        rc, err = run(script, path)
        expect(f'{label}: exit {code}', rc == code)
        expect(f'{label}: ELF {"deleted" if gone else "kept"}', os.path.exists(path) != gone)
    return err


# __init at BASE, __fini at BASE + 8, each a bl to a runner far past its blr, then blr.
good = words(bl(0x1000), BLR, bl(0x1000), BLR)
both = {'__init': BASE, '__fini': BASE + 8}
case(CRT, 'crt, runners called directly', good, both, 0, False)

stub_in_init = words(bl(4), BLR, bl(0x1000), BLR)
err = case(CRT, 'crt, stub inside __init', stub_in_init, both, 1, True)
expect('crt names __init in the message', '__init' in err and 'stub' in err)

stub_in_fini = words(bl(0x1000), BLR, bl(4), BLR)
err = case(CRT, 'crt, stub inside __fini', stub_in_fini, both, 1, True)
expect('crt names __fini in the message', '__fini' in err)

err = case(CRT, 'crt, no __fini', good, {'__init': BASE}, 1, True)
expect('crt says which symbol is missing', 'no __fini' in err)

with tempfile.TemporaryDirectory() as tmp:
    path = os.path.join(tmp, 'junk.elf')
    with open(path, 'wb') as f:
        f.write(b'not an elf at all')
    rc, err = run(CRT, path)
    expect('crt refuses a file that is not a big-endian ELF', rc != 0 and 'not a 32-bit big-endian ELF' in err)

# A long-branch stub is lis r12 / addi r12,r12 / mtctr r12 / bctr. The helper sits at 0x01000000.
helper_addr = 0x01000000
stub = words(0x3D800000 | (helper_addr >> 16), 0x398C0000 | (helper_addr & 0xFFFF), 0x7D8903A6, 0x4E800420)
func = words(0x38600000, BLR)
syms = {'_savegpr_14': helper_addr}
case(SAVRES, 'savres, no stub to a helper', func, syms, 0, False)
case(SAVRES, 'savres, no helpers in the ELF', stub, {'main': BASE}, 0, False)
err = case(SAVRES, 'savres, stub to _savegpr_14', func + stub, syms, 1, True)
expect('savres names the helper', '_savegpr_14' in err)
other = words(0x3D800000 | (0x03000000 >> 16), 0x398C0000, 0x7D8903A6, 0x4E800420)
case(SAVRES, 'savres, stub to something else', func + other, syms, 0, False)

sys.exit(1 if failures else 0)

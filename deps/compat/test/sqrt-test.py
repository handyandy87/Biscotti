#!/usr/bin/env python3
"""Runs libwiiucompat's __ieee754_sqrt for PPC under Unicorn's 750CL model against the host's sqrt
and against newlib's own __ieee754_sqrt, linked into the same elf as newlibSqrt.

usage: sqrt-test.py ELF MUTANT_ELF

Every input gives the same bits as the host's correctly rounded sqrt (any NaN for a NaN), over:
  - edge values: +-0, +-inf, NaNs, the smallest and largest subnormals and normals, powers of two
    and their neighbors, squares of doubles and their neighbors, and every exponent
  - a seeded sweep of 2,000,000 doubles: random bits, random normals near 1, random subnormals,
    and squares of random doubles plus or minus an ulp
  - 500,000 inputs whose root lies close to a midpoint between two doubles, where rounding is
    hardest
Unicorn's frsqrte gives 1/sqrt exactly, where the 750 only promises 1 part in 32, so each input
runs with the estimate as Unicorn gives it, scaled by 1 - 1/32 and 1 + 1/32, and moved by a random
amount up to 1/32 either way. The edges run all four ways and with FPSCR NI set and clear, and the
sweep with the random estimate.

Unicorn doesn't flush with NI set, so a hook stands in for it: on the edges, every operand and
result of every FPU instruction both routines run has to be zero, normal, inf or NaN, never
subnormal. Then NI can't change either result. A negative subnormal x is the one exception: the
(x - x) / (x - x) both routines return for x < 0 reads it, and gives NaN with or without NI.

MUTANT_ELF is built from sqrt.c with the last step, the exact test against y's neighbors, taken
out; it has to give wrong answers.
"""
import math
import random
from fractions import Fraction
import struct
import sys

from unicorn import Uc, UC_ARCH_PPC, UC_MODE_PPC32, UC_MODE_BIG_ENDIAN, UC_HOOK_CODE
import unicorn.ppc_const as P

TEXT_PAGE = 0x1000
DATA = 0x20000000
DATA_SIZE = 0x2000000
STACK = 0x30000000
STACK_SIZE = 0x100000
RET = 0x7f000000
BATCH = 100000

EXACT, LOW, HIGH, RANDOM = 'exact', 'low', 'high', 'random'


def bits(d):
    return struct.unpack('>Q', struct.pack('>d', d))[0]


def double(b):
    return struct.unpack('>d', struct.pack('>Q', b))[0]


def subnormal(b):
    return (b >> 52) & 0x7ff == 0 and b & 0x000fffffffffffff != 0


class Elf:
    def __init__(self, path):
        data = open(path, 'rb').read()
        assert data[:4] == b'\x7fELF' and data[4] == 1 and data[5] == 2
        phoff, shoff = struct.unpack('>II', data[28:36])
        phentsize, phnum, shentsize, shnum = struct.unpack('>HHHH', data[42:50])
        self.segments = []
        for i in range(phnum):
            kind, offset, vaddr, _, filesz, memsz, _, _ = struct.unpack('>8I', data[phoff + i * phentsize:][:32])
            if kind == 1:
                self.segments.append((vaddr, data[offset:offset + filesz], memsz))
        sections = [struct.unpack('>10I', data[shoff + i * shentsize:][:40]) for i in range(shnum)]
        self.symbols, self.sizes = {}, {}
        for _, kind, _, _, offset, size, link, _, _, entsize in sections:
            if kind != 2:
                continue
            strtab = sections[link]
            for j in range(size // entsize):
                name, value, symsize, _, _, _ = struct.unpack('>IIIBBH', data[offset + j * entsize:][:16])
                start = strtab[4] + name
                self.symbols[data[start:data.index(b'\0', start)].decode()] = value
                self.sizes[value] = max(self.sizes.get(value, 0), symsize)


class Machine:
    def __init__(self, elf):
        self.elf = elf
        uc = self.uc = Uc(UC_ARCH_PPC, UC_MODE_PPC32 | UC_MODE_BIG_ENDIAN)
        uc.ctl_set_cpu_model(P.UC_CPU_PPC32_750CL_V2_0)
        for vaddr, blob, memsz in elf.segments:
            start = vaddr & ~(TEXT_PAGE - 1)
            end = (vaddr + memsz + TEXT_PAGE - 1) & ~(TEXT_PAGE - 1)
            for page in range(start, end, TEXT_PAGE):
                try:
                    uc.mem_map(page, TEXT_PAGE)
                except Exception:
                    pass
            uc.mem_write(vaddr, blob)
        uc.mem_map(DATA, DATA_SIZE)
        uc.mem_map(STACK, STACK_SIZE)
        uc.mem_map(RET, TEXT_PAGE)
        uc.mem_write(RET, b'\x48\x00\x00\x00' * (TEXT_PAGE // 4))
        self.estimate = EXACT
        self.rng = random.Random(1)
        self.fpu_errors = []
        self.estimates = []
        self.watching = None
        for name in ('__ieee754_sqrt', 'newlibSqrt'):
            start = elf.symbols[name]
            for address in range(start, start + elf.sizes[start], 4):
                word = struct.unpack('>I', uc.mem_read(address, 4))[0]
                if word >> 26 == 63 and (word >> 1) & 0x1f == 26:
                    self.estimates.append(address)
                    uc.hook_add(UC_HOOK_CODE, self.after_estimate, begin=address + 4, end=address + 4,
                                user_data=(word >> 21) & 31)
        self.fpu_hook = None

    def after_estimate(self, uc, address, size, rd):
        if self.estimate == EXACT:
            return
        r = double(uc.reg_read(P.UC_PPC_REG_FPR0 + rd))
        if self.estimate == LOW:
            r *= 1 - 1 / 32
        elif self.estimate == HIGH:
            r *= 1 + 1 / 32
        else:
            r *= 1 + self.rng.uniform(-1, 1) / 32
        uc.reg_write(P.UC_PPC_REG_FPR0 + rd, bits(r))

    def watch_fpu(self, on):
        """Checks every FPU operand and result in both routines for subnormals."""
        if self.fpu_hook is not None:
            self.uc.hook_del(self.fpu_hook)
            self.fpu_hook = None
        if not on:
            return
        self.pending = None
        ranges = [(s, s + self.elf.sizes[s]) for s in (self.elf.symbols['__ieee754_sqrt'], self.elf.symbols['newlibSqrt'])]
        lo, hi = min(r[0] for r in ranges), max(r[1] for r in ranges)
        self.fpu_hook = self.uc.hook_add(UC_HOOK_CODE, self.fpu_step, begin=lo, end=hi - 1)

    def fpr(self, n):
        return self.uc.reg_read(P.UC_PPC_REG_FPR0 + n)

    def fpu_step(self, uc, address, size, data):
        if self.pending is not None:
            where, rd = self.pending
            if subnormal(self.fpr(rd)):
                self.fpu_errors.append('%s: subnormal result %r for input %r' % (where, double(self.fpr(rd)), self.input))
            self.pending = None
        word = struct.unpack('>I', uc.mem_read(address, 4))[0]
        primary = word >> 26
        if primary not in (59, 63):
            return
        ra, rb, rc, rd = (word >> 16) & 31, (word >> 11) & 31, (word >> 6) & 31, (word >> 21) & 31
        xo5 = (word >> 1) & 0x1f
        # A-form: fdiv, fsub, fadd, fsqrt, fsel, fres, fmul, frsqrte, then the four fused forms.
        a_form = {18: (ra, rb), 20: (ra, rb), 21: (ra, rb), 22: (rb,), 23: (ra, rb, rc), 24: (rb,), 25: (ra, rc),
                  26: (rb,), 28: (ra, rb, rc), 29: (ra, rb, rc), 30: (ra, rb, rc), 31: (ra, rb, rc)}
        if xo5 in a_form:
            sources, dest = a_form[xo5], rd
        # fcmpu, fcmpo, frsp.
        elif primary == 63 and (word >> 1) & 0x3ff in (0, 32):
            sources, dest = (ra, rb), None
        elif primary == 63 and (word >> 1) & 0x3ff == 12:
            sources, dest = (rb,), rd
        else:
            return
        where = '0x%08x' % address
        if self.input_negative and self.input_subnormal:
            return
        for n in sources:
            if subnormal(self.fpr(n)):
                self.fpu_errors.append('%s: subnormal operand %r for input %r' % (where, double(self.fpr(n)), self.input))
        if dest is not None:
            self.pending = (where, dest)

    def run(self, values, routine, non_ieee=False):
        """Runs routine (0 ours, 1 newlib's, 2 sqrt) over values. Returns the result bits."""
        uc = self.uc
        out = []
        for start in range(0, len(values), BATCH):
            chunk = values[start:start + BATCH]
            if self.fpu_hook is not None:
                for v in chunk:
                    out += self.run_one_watched(v, routine, non_ieee)
                continue
            out += self.call(chunk, routine, non_ieee)
        return out

    def run_one_watched(self, value, routine, non_ieee):
        self.input = double(value)
        self.input_negative = value >> 63 == 1
        self.input_subnormal = subnormal(value)
        result = self.call([value], routine, non_ieee)
        if self.pending is not None and subnormal(self.fpr(self.pending[1])):
            self.fpu_errors.append('%s: subnormal result for input %r' % (self.pending[0], self.input))
        self.pending = None
        return result

    def call(self, chunk, routine, non_ieee):
        uc = self.uc
        uc.mem_write(DATA, struct.pack('>%dQ' % len(chunk), *chunk))
        out = DATA + 8 * len(chunk)
        for n, v in ((3, DATA), (4, out), (5, len(chunk)), (6, routine), (7, 1 if non_ieee else 0)):
            uc.reg_write(P.UC_PPC_REG_0 + n, v)
        uc.reg_write(P.UC_PPC_REG_1, STACK + STACK_SIZE - 64)
        uc.reg_write(P.UC_PPC_REG_LR, RET)
        uc.reg_write(P.UC_PPC_REG_MSR, uc.reg_read(P.UC_PPC_REG_MSR) | 0x2000)
        uc.emu_start(self.elf.symbols['sqrtRun'], RET)
        return list(struct.unpack('>%dQ' % len(chunk), uc.mem_read(out, 8 * len(chunk))))

    def mul_non_ieee(self, a, b):
        uc = self.uc
        uc.reg_write(P.UC_PPC_REG_FPR1, bits(a))
        uc.reg_write(P.UC_PPC_REG_FPR2, bits(b))
        uc.reg_write(P.UC_PPC_REG_1, STACK + STACK_SIZE - 64)
        uc.reg_write(P.UC_PPC_REG_LR, RET)
        uc.reg_write(P.UC_PPC_REG_MSR, uc.reg_read(P.UC_PPC_REG_MSR) | 0x2000)
        uc.emu_start(self.elf.symbols['sqrtMulNonIEEE'], RET)
        return double(self.fpr(1))


def host(b):
    x = double(b)
    if math.isnan(x):
        return None
    if x < 0:
        return None
    if math.isinf(x):
        return bits(x)
    return bits(math.sqrt(x))


def edges():
    out = set()
    for b in (0, 1, 2, 3, 0x000fffffffffffff, 0x0010000000000000, 0x0010000000000001, 0x7fefffffffffffff,
              0x7ff0000000000000, 0x7ff0000000000001, 0x7ff8000000000000, 0x7fffffffffffffff, 0x3ff0000000000000,
              0x3fefffffffffffff, 0x3ff0000000000001, 0x4010000000000000, 0x400fffffffffffff, 0x0008000000000000,
              0x0000000080000000, 0x0000000100000000):
        out.update((b, b | 1 << 63))
    for e in range(-1074, 1024):
        p = bits(math.ldexp(1.0, e))
        for d in (-2, -1, 0, 1, 2):
            if 0 < p + d < 0x7ff0000000000000:
                out.add(p + d)
                out.add((p + d) | 1 << 63)
    rng = random.Random(2)
    for _ in range(4000):
        y = double(rng.randrange(0x0010000000000000, 0x7fefffffffffffff))
        sq = y * y
        if 0 < sq < float('inf'):
            b = bits(sq)
            out.update((b - 1, b, b + 1))
    for n in range(1, 2000):
        b = bits(float(n * n))
        out.update((b - 1, b, b + 1))
    return sorted(out)


def sweep(count):
    rng = random.Random(880)
    out = []
    while len(out) < count:
        kind = len(out) % 4
        if kind == 0:
            out.append(rng.getrandbits(64))
        elif kind == 1:
            out.append(bits(rng.uniform(0.25, 4.0)))
        elif kind == 2:
            out.append(rng.randrange(1, 0x0010000000000000))
        else:
            y = double(rng.randrange(0x2000000000000000, 0x5fefffffffffffff))
            out.append(bits(y * y) + rng.choice((-1, 0, 1)))
    return out


def hard(count):
    """Inputs whose root lies close to a midpoint between two doubles: the doubles nearest the
    square of y + ulp/2 for random y, and their neighbors, at random even exponents."""
    rng = random.Random(3)
    out = []
    while len(out) < count:
        y = Fraction(rng.randrange(1 << 52, 1 << 53), 1 << 52)
        x = bits(float((y + Fraction(1, 1 << 53)) ** 2 * Fraction(4) ** rng.randint(-500, 500)))
        out += [x + d for d in (-2, -1, 0, 1, 2)]
    return out[:count]


def compare(label, values, got, reference):
    """Counts results that differ from reference; NaN matches any NaN."""
    bad = []
    for v, g, r in zip(values, got, reference):
        if r is None:
            if not math.isnan(double(g)):
                bad.append((v, g, r))
        elif g != r:
            bad.append((v, g, r))
    print('%-60s %8d inputs, %d mismatches' % (label, len(values), len(bad)))
    for v, g, r in bad[:4]:
        print('     sqrt(%r) gave %r (%016x), wanted %s' % (double(v), double(g), g,
                                                       'NaN' if r is None else '%r (%016x)' % (double(r), r)))
    return len(bad)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    m = Machine(Elf(sys.argv[1]))
    failed = 0
    if len(m.estimates) != 1:
        print('FAIL want one frsqrte in __ieee754_sqrt and none in newlib\'s, found %d' % len(m.estimates))
        return 1

    flushed = m.mul_non_ieee(math.ldexp(1.0, -1022), 0.5)
    print('Unicorn with NI set: 2^-1022 * 0.5 = %r (%s)' % (flushed, 'flushed' if flushed == 0 else 'not flushed'))

    e = edges()
    want = [host(v) for v in e]
    for estimate in (EXACT, LOW, HIGH, RANDOM):
        m.estimate = estimate
        for non_ieee in (False, True):
            failed += compare('edges, estimate %s, NI %d' % (estimate, non_ieee), e, m.run(e, 0, non_ieee), want)
    m.estimate = EXACT
    newlib = m.run(e, 1, True)
    failed += compare('edges, newlib\'s __ieee754_sqrt with NI set, against host', e, newlib, want)
    failed += compare('edges, sqrt with NI set, against newlib\'s with NI set', e, m.run(e, 2, True),
                      [None if math.isnan(double(n)) else n for n in newlib])

    m.watch_fpu(True)
    m.estimate = RANDOM
    m.run(e, 0, True)
    m.run(e, 1, True)
    m.watch_fpu(False)
    print('%-60s %8d inputs, %d subnormal operands or results' % ('edges, FPU operands of both routines', len(e), len(m.fpu_errors)))
    for line in m.fpu_errors[:4]:
        print('     %s' % line)
    failed += len(m.fpu_errors)

    s = sweep(2000000)
    want = [host(v) for v in s]
    m.estimate = RANDOM
    failed += compare('sweep, estimate random within 1/32, NI 1', s, m.run(s, 0, True), want)
    m.estimate = EXACT
    failed += compare('sweep, estimate exact, NI 0', s, m.run(s, 0, False), want)
    part = s[:200000]
    for estimate in (LOW, HIGH):
        m.estimate = estimate
        failed += compare('sweep, first 200,000, estimate %s' % estimate, part, m.run(part, 0, True), want[:200000])

    h = hard(500000)
    want = [host(v) for v in h]
    for estimate in (RANDOM, EXACT):
        m.estimate = estimate
        failed += compare('near midpoints, estimate %s, NI 1' % estimate, h, m.run(h, 0, True), want)

    mutant = Machine(Elf(sys.argv[2]))
    mutant.estimate = RANDOM
    wrong = compare('mutant without the exact last step, near midpoints', h, mutant.run(h, 0, True), want)
    if wrong:
        print('ok   the mutant gives %d wrong answers' % wrong)
    else:
        print('FAIL the mutant gave no wrong answers')
        failed += 1

    print('FAIL' if failed else 'PASS')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())

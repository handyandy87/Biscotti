#!/usr/bin/env python3
# Checks powexp.c with Python's Decimal, which shares nothing with it: the fast path's pair against
# exp and pow at 60 digits (the error bound the fast path's test relies on), and the rounding of
# the finished results, including the cases where the host's libm answers differently.
# usage: powexp-ref.py <powexp-test binary> <powexp-test output> [count]

import math
import struct
import subprocess
import sys
from decimal import Decimal, getcontext
from fractions import Fraction

getcontext().prec = 70
getcontext().Emax = 100000
getcontext().Emin = -100000

EXP_BOUND = 2.0 ** -92
POW_BOUND = (2.0 ** -92, 2.0 ** -97)


def run(binary, *args):
    return subprocess.run([binary, *args], check=True, capture_output=True, text=True).stdout.splitlines()


def hexf(s):
    return float.fromhex(s)


def exact_exp(x):
    return Decimal(x).exp()


def exact_pow(x, y):
    # An integer power is exact as a fraction, so a result that sits on a midpoint between two doubles
    # shows as one; anything else goes through Decimal's ln and exp, which are only good to 70 digits.
    if y == math.floor(y) and abs(y) <= 1100 and x != 0 and math.isfinite(x):
        return Fraction(x) ** int(y)
    return (Decimal(x).ln() * Decimal(y)).exp()


def decimal_of(v):
    return Decimal(v.numerator) / Decimal(v.denominator) if isinstance(v, Fraction) else v


def is_even(d):
    return struct.unpack('<Q', struct.pack('<d', d))[0] & 1 == 0


def rounds_to(value, result):
    # True when result is the nearest double to value (positive). The midpoints on both sides are
    # compared exactly; a value on a midpoint is nearest to the even neighbor only.
    value = Fraction(value)
    if math.isinf(result):
        return value >= Fraction(2) ** 1024 - Fraction(2) ** 970
    if result == 0.0:
        return value <= Fraction(2) ** -1075
    lower = math.nextafter(result, 0.0)
    upper = math.nextafter(result, math.inf)
    low = (Fraction(result) + Fraction(lower)) / 2
    if math.isinf(upper):
        high = Fraction(result) + (Fraction(result) - Fraction(lower)) / 2
    else:
        high = (Fraction(result) + Fraction(upper)) / 2
    if value == low or value == high:
        return is_even(result)
    return low < value < high


def probe(binary, which, count):
    worst = 0.0
    worstOver = 0.0
    n = 0
    for line in run(binary, 'probe', which, str(count)):
        f = line.split()
        if which == 'exp':
            x, k, hi, lo = hexf(f[0]), int(f[1]), hexf(f[2]), hexf(f[3])
            bound = EXP_BOUND
            ref = exact_exp(x)
        else:
            x, y, k, hi, lo, t = hexf(f[0]), hexf(f[1]), int(f[2]), hexf(f[3]), hexf(f[4]), hexf(f[5])
            bound = POW_BOUND[0] + abs(t) * POW_BOUND[1]
            ref = decimal_of(exact_pow(x, y))
        got = (Decimal(hi) + Decimal(lo)) * Decimal(2) ** k
        rel = float(abs(got - ref) / ref)
        worst = max(worst, rel / bound)
        worstOver = max(worstOver, rel)
        n += 1
    print(f'{which} fast path: {n} inputs, worst error {worstOver:.3g} ({math.log2(worstOver):.1f} bits), '
          f'{worst:.3f} of the bound the rounding test uses')
    return worst < 0.25


def rounding(binary, which, count):
    bad = 0
    appleWrong = 0
    n = 0
    for line in run(binary, 'dump', which, str(count)):
        f = line.split()
        if which == 'exp':
            x = hexf(f[0])
            mine, apple = hexf(f[1]), hexf(f[2])
            ref = exact_exp(x) if abs(x) < 800 else None
            args = (x,)
        else:
            x, y = hexf(f[0]), hexf(f[1])
            mine, apple = hexf(f[2]), hexf(f[3])
            if x <= 0 or math.isinf(x) or x == 1.0 or math.isinf(mine) or math.isnan(mine):
                continue
            ref = exact_pow(x, y)
            args = (x, y)
        if ref is None:
            continue
        n += 1
        if not rounds_to(ref, mine):
            bad += 1
            print('NOT CORRECTLY ROUNDED', args, mine.hex())
        if mine != apple:
            if rounds_to(ref, apple):
                print('apple ties?', args)
            appleWrong += 1
    print(f'{which} rounding: {n} inputs checked against Decimal, {bad} of mine wrong, host libm differs on {appleWrong} (all of them not the nearest double unless listed above)')
    return bad == 0


def differences(path):
    # The DIFF lines of powexp-test's output: each one has to be the host's libm being off, not mine.
    mineWrong = 0
    appleRight = 0
    total = 0
    shown = 0
    for line in open(path):
        f = line.split()
        if not f or f[0] != 'DIFF':
            continue
        which = f[1]
        x, y, mine, apple = hexf(f[2]), hexf(f[3]), hexf(f[4]), hexf(f[5])
        if not math.isfinite(x) or (which == 'pow' and (x <= 0 or x == 1.0)):
            continue
        ref = exact_exp(x) if which == 'exp' else exact_pow(x, y)
        total += 1
        if not rounds_to(ref, mine):
            mineWrong += 1
            print('MINE NOT NEAREST', which, f[2], f[3], f[4], f[5])
        if rounds_to(ref, apple):
            appleRight += 1
            print('apple also nearest (a tie?)', which, f[2], f[3], f[4], f[5])
        elif shown < 6:
            shown += 1
            print(f'  host libm off: {which}({x!r}{", " + repr(y) if which == "pow" else ""}) = {apple!r}, nearest is {mine!r}')
    print(f'{total} answers differ from the host libm: mine is the nearest double in {total - mineWrong}, '
          f'the host\'s is not in {total - appleRight}')
    return mineWrong == 0


def selftest():
    # Exact ties: pow(10, 23) and pow(3, 34) each sit halfway between two doubles. Only the neighbor
    # with the even mantissa is the nearest; the odd one has to be refused.
    ok = True
    for x, y in ((10.0, 23.0), (3.0, 34.0)):
        value = exact_pow(x, y)
        if not isinstance(value, Fraction):
            print('selftest: not exact', x, y)
            ok = False
            continue
        below = float(value)
        if Fraction(below) > value:
            below = math.nextafter(below, 0.0)
        above = math.nextafter(below, math.inf)
        if Fraction(below) + Fraction(above) != 2 * value:
            print('selftest: not a tie', x, y)
            ok = False
            continue
        even, odd = (below, above) if is_even(below) else (above, below)
        if not rounds_to(value, even) or rounds_to(value, odd):
            print('selftest: tie settled wrong', x, y, even.hex(), odd.hex())
            ok = False
    print('selftest ok' if ok else 'selftest FAILED')
    return ok


def main():
    if len(sys.argv) == 2 and sys.argv[1] == 'selftest':
        return 0 if selftest() else 1
    binary = sys.argv[1]
    ok = differences(sys.argv[2])
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 20000
    ok = probe(binary, 'exp', count) and ok
    ok = probe(binary, 'pow', count) and ok
    ok = rounding(binary, 'exp', count) and ok
    ok = rounding(binary, 'pow', count) and ok
    print('ok' if ok else 'FAILED')
    return 0 if ok else 1


sys.exit(main())

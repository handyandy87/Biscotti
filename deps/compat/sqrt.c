/*
 * sqrt and __ieee754_sqrt, in place of newlib's, which works the root out one bit at a time (about
 * 865 instructions) since the 750 has no fsqrt. JavaScriptCore's Math.sqrt, the JIT's and the DFG's
 * sqrt calls and every other caller in an app reach libm's sqrt, and newlib's asin, acos, pow, hypot
 * and acosh call __ieee754_sqrt. This library comes before libm in the link, so once anything pulls
 * this file in, libm's e_sqrt.o and w_sqrt.o stay out; if one of them got in first, the link fails
 * on the duplicate name rather than mixing the two.
 *
 * The result is correctly rounded (round to nearest even) for every double. x is split into a
 * mantissa m in [1, 4) and 2^(2k), with integer operations only, subnormals included. frsqrte's
 * estimate of 1/sqrt(m) (the 750 promises 1 part in 32) gets three Newton-Raphson steps, then
 * sqrt(m) one step with fmadd, which leaves it within an ulp. The last step decides between y and
 * its neighbors exactly: m - y * (y + ulp) and m - y * (y - ulp), each from one fused fnmsub, are
 * multiples of 2^-104 and only their signs matter, so rounding can't change the answer.
 *
 * Every floating point operation works on numbers near 1, so the console's non-IEEE mode (FPSCR NI,
 * which flushes subnormal operands and results to zero) changes nothing: subnormal inputs never
 * reach an FPU instruction except as a negative x in (x - x) / (x - x), which is NaN either way.
 * Special cases return what newlib's does: x for +-0, x * x + x for inf and NaN (inf, -inf gives
 * NaN, a NaN comes back quieted) and (x - x) / (x - x), the default NaN, for x < 0.
 */
#include <errno.h>
#include <stdint.h>
#include <string.h>

static double fromBits(uint64_t bits)
{
    double d;
    memcpy(&d, &bits, sizeof d);
    return d;
}

static uint64_t toBits(double d)
{
    uint64_t bits;
    memcpy(&bits, &d, sizeof bits);
    return bits;
}

static double reciprocalSqrtEstimate(double x)
{
    double r;
    __asm__("frsqrte %0,%1" : "=f"(r) : "f"(x));
    return r;
}

double __ieee754_sqrt(double x)
{
    uint64_t bits = toBits(x);
    int exponent = (bits >> 52) & 0x7ff;
    uint64_t fraction = bits & 0x000fffffffffffffULL;
    if (exponent == 0x7ff)
        return x * x + x;
    if (!(bits << 1))
        return x;
    if (bits >> 63)
        return (x - x) / (x - x);
    int e = exponent - 1023;
    if (!exponent) {
        int shift = __builtin_clzll(fraction) - 11;
        fraction = (fraction << shift) & 0x000fffffffffffffULL;
        e = -1022 - shift;
    }
    // x = m * 2^(2k), m in [1, 4).
    int k = e >> 1;
    double m = fromBits((uint64_t)(1023 + e - 2 * k) << 52 | fraction);

    double half = 0.5 * m;
    double r = reciprocalSqrtEstimate(m);
    r = r * (1.5 - half * (r * r));
    r = r * (1.5 - half * (r * r));
    r = r * (1.5 - half * (r * r));
    double y = m * r;
    y = __builtin_fma(0.5 * r, __builtin_fma(-y, y, m), y);

    const double ulp = 0x1p-52;
    if (y < 1.0)
        y = 1.0;
    else if (y > 2.0 - ulp)
        y = 2.0 - ulp;
    if (__builtin_fma(-y, y + ulp, m) > 0.0)
        y += ulp;
    else if (__builtin_fma(-y, y - ulp, m) <= 0.0)
        y -= ulp;
    return fromBits(toBits(y) + ((uint64_t)(int64_t)k << 52));
}

double sqrt(double x)
{
    double z = __ieee754_sqrt(x);
    if (x < 0.0)
        errno = EDOM;
    return z;
}

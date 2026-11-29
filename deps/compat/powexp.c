/*
 * exp and pow, correctly rounded (round to nearest even) for every double, with C99's special
 * values. newlib's are within an ulp and not always the right one: exp(1) and 10 ** -5 each come
 * out one ulp from Apple's. Portable C with no long double (Espresso does it in software) and no
 * __int128, so the Mac test compiles this file unchanged, with pow, exp and the __ieee754 names
 * renamed on the command line. Nothing here may be named pow or exp. When this file is linked in
 * ahead of libm, libm's e_exp.o, w_exp.o, e_pow.o and w_pow.o stay out, as with sqrt.c.
 *
 * Two paths. The fast one works in double-double (a pair of doubles, about 104 bits) with fma for
 * the products. exp reduces x by k * ln2 (ln2 in three pieces so k * the first is exact), scales
 * the remainder by 1/64, sums the Taylor series for exp - 1, and squares that six times as
 * 2e + e^2. pow takes log(x) as e * ln2 + a table entry for 1 / c near the mantissa + 2 atanh(z),
 * multiplies by y, and hands the product to the same exp. Both stop when the result's bits are
 * settled: hi + (lo + err) and hi + (lo - err) round to the same double, with err a bound on the
 * path's error that the Mac test measures against a high-precision reference.
 *
 * The slow path runs when that test fails (the bound makes that roughly one input in 2^38), when the result is subnormal
 * or within 24 binades of overflow, and for exact ties. It's fixed point with 96 integer bits and
 * 320 fraction bits, in 32-bit limbs: log by the atanh series on (m - 1) / (m + 1) taken as an
 * exact integer ratio, exp by 256-fold argument halving, a Taylor series and eight squarings.
 * Its error is below 2^-290, and a fraction within 2^-160 of one half counts as the tie, which
 * rounds to even. Exact ties are real (x = M * 2^-26 with odd M near 2^26.5, squared, has 54
 * bits). A non-tie that close to the middle would be a hard case with over 200 bits of agreement,
 * and none is known for binary64.
 *
 * The slow path builds its result from integer bits, so a subnormal result is right under the
 * console's non-IEEE mode too. Nothing else reaches a subnormal operand: x is normalized with
 * integer operations and a subnormal y only gets to the FPU as y * log(x), where it can't change
 * the rounding.
 */
#include <errno.h>
#include <stdint.h>
#include <string.h>

#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

#define SIGN_BIT 0x8000000000000000ULL
#define INF_BITS 0x7ff0000000000000ULL
#define ONE_BITS 0x3ff0000000000000ULL

typedef struct {
    double hi, lo;
} dd;

static unsigned long slowCalls;

unsigned long wiiu_exactmath_slow_calls(void)
{
    return slowCalls;
}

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

static double absOf(double d)
{
    return fromBits(toBits(d) & ~SIGN_BIT);
}

static dd twoSum(double a, double b)
{
    double s = a + b;
    double bb = s - a;
    dd r = { s, (a - (s - bb)) + (b - bb) };
    return r;
}

static dd quickTwoSum(double a, double b)
{
    double s = a + b;
    dd r = { s, b - (s - a) };
    return r;
}

static dd twoProd(double a, double b)
{
    double p = a * b;
    dd r = { p, __builtin_fma(a, b, -p) };
    return r;
}

static dd ddNeg(dd a)
{
    dd r = { -a.hi, -a.lo };
    return r;
}

static dd ddAdd(dd a, dd b)
{
    dd s = twoSum(a.hi, b.hi);
    dd t = twoSum(a.lo, b.lo);
    s.lo += t.hi;
    s = quickTwoSum(s.hi, s.lo);
    s.lo += t.lo;
    return quickTwoSum(s.hi, s.lo);
}

static dd ddAddD(dd a, double b)
{
    dd s = twoSum(a.hi, b);
    s.lo += a.lo;
    return quickTwoSum(s.hi, s.lo);
}

static dd ddMul(dd a, dd b)
{
    dd p = twoProd(a.hi, b.hi);
    p.lo += a.hi * b.lo + a.lo * b.hi;
    return quickTwoSum(p.hi, p.lo);
}

static dd ddMulD(dd a, double b)
{
    dd p = twoProd(a.hi, b);
    p.lo += a.lo * b;
    return quickTwoSum(p.hi, p.lo);
}

static dd ddDiv(dd a, dd b)
{
    double q1 = a.hi / b.hi;
    dd r = ddAdd(a, ddNeg(ddMulD(b, q1)));
    double q2 = r.hi / b.hi;
    r = ddAdd(r, ddNeg(ddMulD(b, q2)));
    double q3 = r.hi / b.hi;
    return ddAddD(quickTwoSum(q1, q2), q3);
}

static const double LN2_1 = 0x1.62e42fefa4000p-1;
static const double LN2_2 = -0x1.8432a1b0e2634p-43;
static const double LN2_3 = 0x1.f97b57a079a19p-103;
static const double INV_LN2 = 0x1.71547652b82fep+0;

// 1 / n! for the exp series and 1 / (2n + 1) for the atanh one, in the pairs and doubles the
// accuracy of each term calls for.
static const dd EXP_C3 = { 0x1.5555555555555p-3, 0x1.5555555555555p-57 };
static const dd EXP_C4 = { 0x1.5555555555555p-5, 0x1.5555555555555p-59 };
static const dd EXP_C5 = { 0x1.1111111111111p-7, 0x1.1111111111111p-63 };
static const double EXP_TAIL[6] = {
    0x1.6c16c16c16c17p-10, 0x1.a01a01a01a01ap-13, 0x1.a01a01a01a01ap-16,
    0x1.71de3a556c734p-19, 0x1.27e4fb7789f5cp-22, 0x1.ae64567f544e4p-26,
};
static const dd LOG_C3 = { 0x1.5555555555555p-2, 0x1.5555555555555p-56 };
static const dd LOG_C5 = { 0x1.999999999999ap-3, -0x1.999999999999ap-57 };
static const dd LOG_C7 = { 0x1.2492492492492p-3, 0x1.2492492492492p-57 };
static const dd LOG_C9 = { 0x1.c71c71c71c71cp-4, 0x1.c71c71c71c71cp-58 };
static const double LOG_TAIL[4] = {
    0x1.745d1745d1746p-4, 0x1.3b13b13b13b14p-4, 0x1.1111111111111p-4, 0x1.e1e1e1e1e1e1ep-5,
};

// For i = 45..91: c = 64 / i rounded to 11 bits, and -log(c) as a pair.
static const struct {
    double c;
    dd negLog;
} LOG_TABLE[47] = {
    { 0x1.6c00000000000p+0, { -0x1.686c81e9b14afp-2, 0x1.ddea0f7f58e3dp-57 } },
    { 0x1.6440000000000p+0, { -0x1.5262deeb98879p-2, -0x1.823ddad7fcfa1p-58 } },
    { 0x1.5c80000000000p+0, { -0x1.3bdd24eb14b6ap-2, -0x1.2da3c6449a7d0p-58 } },
    { 0x1.5540000000000p+0, { -0x1.26561f133862dp-2, -0x1.10cdf548bd15cp-57 } },
    { 0x1.4e40000000000p+0, { -0x1.111ce4003ee4dp-2, 0x1.1b84b5a5b5b2ap-57 } },
    { 0x1.47c0000000000p+0, { -0x1.fa01c3bb57cbcp-3, -0x1.1c0a3c50f47adp-59 } },
    { 0x1.4140000000000p+0, { -0x1.d0fb7f2255e51p-3, 0x1.4ac818ceca4c4p-57 } },
    { 0x1.3b00000000000p+0, { -0x1.a8becfc882f19p-3, 0x1.e8c37918c39ebp-58 } },
    { 0x1.3540000000000p+0, { -0x1.83040c91bcf2ep-3, 0x1.1c7233219bcc5p-57 } },
    { 0x1.2f80000000000p+0, { -0x1.5c940075972b9p-3, -0x1.adccb73379cc5p-58 } },
    { 0x1.2a00000000000p+0, { -0x1.371fc201e8f74p-3, -0x1.de6cb62af18a0p-58 } },
    { 0x1.2480000000000p+0, { -0x1.10f8e422539b1p-3, -0x1.8f798d39f1b7dp-58 } },
    { 0x1.1f80000000000p+0, { -0x1.db5270187d927p-4, -0x1.e15ab8607d2acp-58 } },
    { 0x1.1a80000000000p+0, { -0x1.9375e55595edep-4, 0x1.e463f9e4dd920p-59 } },
    { 0x1.15c0000000000p+0, { -0x1.4e01108a35ae6p-4, 0x1.81069d28db75bp-59 } },
    { 0x1.1100000000000p+0, { -0x1.075983598e471p-4, -0x1.80da5333c45b8p-59 } },
    { 0x1.0c80000000000p+0, { -0x1.868a83083f6cfp-5, 0x1.d09a5634943dbp-61 } },
    { 0x1.0840000000000p+0, { -0x1.03d5d85e73eefp-5, -0x1.2c1da539d60edp-61 } },
    { 0x1.0400000000000p+0, { -0x1.fc0a8b0fc03e4p-7, 0x1.83092c59642a1p-62 } },
    { 0x1.0000000000000p+0, { 0x0.0p+0, 0x0.0p+0 } },
    { 0x1.f800000000000p-1, { 0x1.0205658935847p-6, 0x1.27c8e8416e71fp-60 } },
    { 0x1.f080000000000p-1, { 0x1.f7a9b16782856p-6, -0x1.36c720c147756p-60 } },
    { 0x1.e900000000000p-1, { 0x1.788595a3577bap-5, 0x1.e5ef898b67923p-59 } },
    { 0x1.e200000000000p-1, { 0x1.eea31c006b87cp-5, -0x1.3e4fc93b7b66cp-59 } },
    { 0x1.db00000000000p-1, { 0x1.333d7f8183f4bp-4, 0x1.a92afc8ef70b1p-58 } },
    { 0x1.d400000000000p-1, { 0x1.700d30aeac0e1p-4, -0x1.72566212cdd05p-61 } },
    { 0x1.cd80000000000p-1, { 0x1.a956d3ecade63p-4, 0x1.e5300b12bd55ep-58 } },
    { 0x1.c700000000000p-1, { 0x1.e3707ee30487bp-4, 0x1.09ccecd579d99p-58 } },
    { 0x1.c100000000000p-1, { 0x1.0ce7ecdccc28dp-3, -0x1.692a0055dc959p-57 } },
    { 0x1.bb00000000000p-1, { 0x1.28753bc11aba5p-3, -0x1.6394d9fa33311p-57 } },
    { 0x1.b500000000000p-1, { 0x1.4462b9dc9b3dcp-3, -0x1.629c46c186385p-58 } },
    { 0x1.af00000000000p-1, { 0x1.60b3100b09476p-3, -0x1.5b2623e05016bp-58 } },
    { 0x1.a980000000000p-1, { 0x1.7b0091651528cp-3, 0x1.4069f303518c8p-57 } },
    { 0x1.a400000000000p-1, { 0x1.95a5adcf7017fp-3, 0x1.142c507fb7a3dp-58 } },
    { 0x1.9f00000000000p-1, { 0x1.ae2ca6f672bd4p-3, 0x1.ab5ca9eaa088ap-57 } },
    { 0x1.9980000000000p-1, { 0x1.c97f8079d44ecp-3, 0x1.61a8c6e6c4ee7p-57 } },
    { 0x1.9480000000000p-1, { 0x1.e2a877a6b2c12p-3, -0x1.fa21e3df99430p-58 } },
    { 0x1.8f80000000000p-1, { 0x1.fc218be620a5ep-3, -0x1.6e438c258187fp-58 } },
    { 0x1.8b00000000000p-1, { 0x1.09aa572e6c6d4p-2, 0x1.43c2e68684d53p-57 } },
    { 0x1.8600000000000p-1, { 0x1.16b5ccbacfb73p-2, 0x1.66fbd28b40935p-56 } },
    { 0x1.8180000000000p-1, { 0x1.22981fbef797bp-2, -0x1.0b04ac06cebe0p-59 } },
    { 0x1.7d00000000000p-1, { 0x1.2e9e2bce12286p-2, 0x1.8251a3b83d97ap-62 } },
    { 0x1.7880000000000p-1, { 0x1.3ac8ca38e5c5fp-2, -0x1.f7de015f253eep-56 } },
    { 0x1.7480000000000p-1, { 0x1.45b8c0a17df13p-2, 0x1.dbe305eaf5a20p-56 } },
    { 0x1.7000000000000p-1, { 0x1.522ae0738a3d8p-2, -0x1.8f7e9b38a6979p-57 } },
    { 0x1.6c00000000000p-1, { 0x1.5d5bddf595f30p-2, -0x1.6541148cbb8a2p-56 } },
    { 0x1.6800000000000p-1, { 0x1.68ac83e9c6a14p-2, 0x1.a64eadd740178p-58 } },
};

/*
 * exp of the pair t, as R * 2^k with R in about [0.7, 1.42] returned as a pair, error below
 * 2^-100 of R. t.hi stays under 2^11 in size. The line that forms a is the exp reduction.
 */
static dd expFastCore(dd t, int* k)
{
    dd one = { 1.0, 0.0 };
    if (absOf(t.hi) < 0x1p-60) {
        *k = 0;
        return one;
    }
    double kd = (t.hi * INV_LN2 + 0x1.8p52) - 0x1.8p52;
    *k = (int)kd;
    double a = t.hi - kd * LN2_1;
    dd r = twoSum(a, t.lo);
    dd p = twoProd(kd, LN2_2);
    r = ddAdd(r, ddNeg(p));
    r = ddAddD(r, -kd * LN2_3);

    dd s = { r.hi * 0x1p-6, r.lo * 0x1p-6 };
    double sh = s.hi;
    double w = EXP_TAIL[0] + sh * (EXP_TAIL[1] + sh * (EXP_TAIL[2] + sh * (EXP_TAIL[3] + sh * (EXP_TAIL[4] + sh * EXP_TAIL[5]))));
    dd h = ddMulD(s, w);
    h = ddAdd(EXP_C5, h);
    h = ddAdd(EXP_C4, ddMul(s, h));
    h = ddAdd(EXP_C3, ddMul(s, h));
    dd half = { 0.5, 0.0 };
    h = ddAdd(half, ddMul(s, h));
    h = ddAdd(one, ddMul(s, h));
    dd e = ddMul(s, h);
    for (int i = 0; i < 6; ++i) {
        dd sq = ddMul(e, e);
        dd twice = { e.hi * 2.0, e.lo * 2.0 };
        e = ddAdd(twice, sq);
    }
    dd res = twoSum(1.0, e.hi);
    res.lo += e.lo;
    return quickTwoSum(res.hi, res.lo);
}

// R * 2^k rounded, when the pair's bits are settled and the scale is a normal double; else 0.
static int expFastRound(dd t, double errRel, double* result)
{
    int k;
    dd r = expFastCore(t, &k);
    if (k < -1000 || k > 1000)
        return 0;
    double err = r.hi * errRel;
    double up = r.hi + (r.lo + err);
    double down = r.hi + (r.lo - err);
    if (up != down)
        return 0;
    *result = up * fromBits((uint64_t)(k + 1023) << 52);
    return 1;
}

// x = M * 2^(e - 52) with M in [2^52, 2^53), from a positive finite double's bits.
static void splitDouble(uint64_t bits, uint64_t* mantissa, int* e)
{
    int exponent = (int)(bits >> 52);
    uint64_t fraction = bits & 0x000fffffffffffffULL;
    if (exponent) {
        *mantissa = fraction | 0x0010000000000000ULL;
        *e = exponent - 1023;
        return;
    }
    int shift = __builtin_clzll(fraction) - 11;
    *mantissa = fraction << shift;
    *e = -1022 - shift;
}

// x = 2^e * M / denominator with the ratio in [0.7071, 1.4142).
static void centerMantissa(uint64_t mantissa, int* e, uint64_t* denominator)
{
    if (mantissa > 0x16a09e667f3bcdULL) {
        *denominator = 0x20000000000000ULL;
        *e += 1;
    } else
        *denominator = 0x10000000000000ULL;
}

static dd logFast(uint64_t mantissa, uint64_t denominator, int e)
{
    double m = (double)mantissa / (double)denominator;
    int index = (int)(m * 64.0 + 0.5);
    if (index < 45)
        index = 45;
    if (index > 91)
        index = 91;
    double c = LOG_TABLE[index - 45].c;
    dd p = twoProd(m, c);
    dd r = twoSum(p.hi - 1.0, p.lo);
    dd z = ddDiv(r, ddAddD(r, 2.0));
    dd w = ddMul(z, z);
    double wh = w.hi;
    double tail = LOG_TAIL[0] + wh * (LOG_TAIL[1] + wh * (LOG_TAIL[2] + wh * LOG_TAIL[3]));
    dd s = ddMulD(w, tail);
    s = ddAdd(LOG_C9, s);
    s = ddAdd(LOG_C7, ddMul(w, s));
    s = ddAdd(LOG_C5, ddMul(w, s));
    s = ddAdd(LOG_C3, ddMul(w, s));
    s = ddAddD(ddMul(w, s), 1.0);
    dd atanh = ddMul(z, s);
    dd log1p = { atanh.hi * 2.0, atanh.lo * 2.0 };
    dd result = ddAdd(LOG_TABLE[index - 45].negLog, log1p);
    if (e) {
        double ed = (double)e;
        dd a = { ed * LN2_1, 0.0 };
        dd b = twoProd(ed, LN2_2);
        dd c3 = { ed * LN2_3, 0.0 };
        result = ddAdd(result, ddAdd(a, ddAdd(b, c3)));
    }
    return result;
}

/*
 * Fixed point: 13 limbs of 32 bits, least significant first, two's complement, value = integer /
 * 2^320. Limbs 0 to 9 are the fraction. Nothing here overflows for the ranges the callers keep.
 */
#define FX_LIMBS 13
#define FX_FRACTION 10

typedef struct {
    uint32_t w[FX_LIMBS];
} fx;

static const fx FX_LN2 = { { 0x6debac98, 0xe7b87620, 0x8baafa2b, 0x8a0d175b, 0x7298b62d, 0x40f34326, 0x3f2f6af, 0xc9e3b398, 0xd1cf79ab, 0xb17217f7, 0x0, 0x0, 0x0 } };

static fx fxZero(void)
{
    fx r;
    memset(&r, 0, sizeof r);
    return r;
}

static int fxIsNeg(const fx* a)
{
    return (int)(a->w[FX_LIMBS - 1] >> 31);
}

static fx fxNeg(fx a)
{
    uint64_t carry = 1;
    for (int i = 0; i < FX_LIMBS; ++i) {
        uint64_t v = (uint64_t)(uint32_t)~a.w[i] + carry;
        a.w[i] = (uint32_t)v;
        carry = v >> 32;
    }
    return a;
}

static fx fxAdd(fx a, fx b)
{
    uint64_t carry = 0;
    for (int i = 0; i < FX_LIMBS; ++i) {
        uint64_t v = (uint64_t)a.w[i] + b.w[i] + carry;
        a.w[i] = (uint32_t)v;
        carry = v >> 32;
    }
    return a;
}

static fx fxSub(fx a, fx b)
{
    return fxAdd(a, fxNeg(b));
}

static fx fxShl(fx a, int n)
{
    int limbs = n >> 5, bits = n & 31;
    fx r = fxZero();
    for (int i = FX_LIMBS - 1; i >= limbs; --i) {
        uint64_t v = (uint64_t)a.w[i - limbs] << bits;
        if (bits && i - limbs - 1 >= 0)
            v |= (uint64_t)a.w[i - limbs - 1] >> (32 - bits);
        r.w[i] = (uint32_t)v;
    }
    return r;
}

// Right shift of the magnitude, so a negative value rounds toward zero.
static fx fxShrMagnitude(fx a, int n)
{
    int neg = fxIsNeg(&a);
    if (neg)
        a = fxNeg(a);
    int limbs = n >> 5, bits = n & 31;
    fx r = fxZero();
    for (int i = 0; i + limbs < FX_LIMBS; ++i) {
        uint64_t v = a.w[i + limbs] >> bits;
        if (bits && i + limbs + 1 < FX_LIMBS)
            v |= (uint64_t)a.w[i + limbs + 1] << (32 - bits);
        r.w[i] = (uint32_t)v;
    }
    return neg ? fxNeg(r) : r;
}

static fx fxMul(fx a, fx b)
{
    int neg = fxIsNeg(&a) ^ fxIsNeg(&b);
    if (fxIsNeg(&a))
        a = fxNeg(a);
    if (fxIsNeg(&b))
        b = fxNeg(b);
    uint32_t p[2 * FX_LIMBS];
    memset(p, 0, sizeof p);
    for (int i = 0; i < FX_LIMBS; ++i) {
        uint64_t carry = 0;
        for (int j = 0; j < FX_LIMBS; ++j) {
            uint64_t v = (uint64_t)a.w[i] * b.w[j] + p[i + j] + carry;
            p[i + j] = (uint32_t)v;
            carry = v >> 32;
        }
        p[i + FX_LIMBS] = (uint32_t)carry;
    }
    fx r;
    for (int i = 0; i < FX_LIMBS; ++i)
        r.w[i] = p[i + FX_FRACTION];
    return neg ? fxNeg(r) : r;
}

// a * u as an integer multiple, u unsigned.
static fx fxMulU64(fx a, uint64_t u)
{
    int neg = fxIsNeg(&a);
    if (neg)
        a = fxNeg(a);
    uint32_t lo = (uint32_t)u, hi = (uint32_t)(u >> 32);
    uint32_t p[FX_LIMBS + 2];
    memset(p, 0, sizeof p);
    uint64_t carry = 0;
    for (int i = 0; i < FX_LIMBS; ++i) {
        uint64_t v = (uint64_t)a.w[i] * lo + carry;
        p[i] = (uint32_t)v;
        carry = v >> 32;
    }
    p[FX_LIMBS] = (uint32_t)carry;
    carry = 0;
    for (int i = 0; i < FX_LIMBS; ++i) {
        uint64_t v = (uint64_t)a.w[i] * hi + p[i + 1] + carry;
        p[i + 1] = (uint32_t)v;
        carry = v >> 32;
    }
    p[FX_LIMBS + 1] = (uint32_t)carry;
    fx r;
    for (int i = 0; i < FX_LIMBS; ++i)
        r.w[i] = p[i];
    return neg ? fxNeg(r) : r;
}

static fx fxMulI64(fx a, int64_t v)
{
    fx r = fxMulU64(a, v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v);
    return v < 0 ? fxNeg(r) : r;
}

// a / d, d below 2^31, rounding toward zero.
static fx fxDivSmall(fx a, uint32_t d)
{
    int neg = fxIsNeg(&a);
    if (neg)
        a = fxNeg(a);
    uint64_t rem = 0;
    for (int i = FX_LIMBS - 1; i >= 0; --i) {
        uint64_t cur = (rem << 32) | a.w[i];
        a.w[i] = (uint32_t)(cur / d);
        rem = cur % d;
    }
    return neg ? fxNeg(a) : a;
}

static int fxIsZero(const fx* a)
{
    for (int i = 0; i < FX_LIMBS; ++i)
        if (a->w[i])
            return 0;
    return 1;
}

// n / d for n < d < 2^55, as a fraction, then signed.
static fx fxRatio(uint64_t n, uint64_t d, int neg)
{
    uint8_t digits[4 * FX_FRACTION];
    uint64_t rem = n;
    for (int j = 4 * FX_FRACTION - 1; j >= 0; --j) {
        rem <<= 8;
        digits[j] = (uint8_t)(rem / d);
        rem %= d;
    }
    fx r = fxZero();
    for (int i = 0; i < FX_FRACTION; ++i)
        r.w[i] = (uint32_t)digits[4 * i] | (uint32_t)digits[4 * i + 1] << 8 | (uint32_t)digits[4 * i + 2] << 16
            | (uint32_t)digits[4 * i + 3] << 24;
    return neg ? fxNeg(r) : r;
}

// A double estimate of a, for choosing k.
static double fxEstimate(fx a)
{
    int neg = fxIsNeg(&a);
    if (neg)
        a = fxNeg(a);
    double v = 0.0;
    for (int i = FX_LIMBS - 1; i >= 0; --i)
        v = v * 4294967296.0 + (double)a.w[i];
    v *= 0x1p-320;
    return neg ? -v : v;
}

static fx fxOne(void)
{
    fx r = fxZero();
    r.w[FX_FRACTION] = 1;
    return r;
}

// exp(t) as R * 2^k, R in about [0.7, 1.42].
static fx fxExp(fx t, int* k)
{
    double est = fxEstimate(t);
    double kd = (est * INV_LN2 + 0x1.8p52) - 0x1.8p52;
    *k = (int)kd;
    fx r = fxSub(t, fxMulI64(FX_LN2, *k));
    r = fxShrMagnitude(r, 8);
    fx power = r, sum = r;
    for (uint32_t n = 2; n < 64 && !fxIsZero(&power); ++n) {
        power = fxDivSmall(fxMul(power, r), n);
        sum = fxAdd(sum, power);
    }
    for (int i = 0; i < 8; ++i)
        sum = fxAdd(fxShl(sum, 1), fxMul(sum, sum));
    return fxAdd(fxOne(), sum);
}

// log(M / denominator) + e * log(2), the ratio in [0.7071, 1.4142).
static fx fxLog(uint64_t mantissa, uint64_t denominator, int e)
{
    int neg = mantissa < denominator;
    uint64_t diff = neg ? denominator - mantissa : mantissa - denominator;
    fx z = fxRatio(diff, mantissa + denominator, neg);
    fx zz = fxMul(z, z);
    fx power = z, sum = fxZero();
    for (uint32_t n = 1; n < 400 && !fxIsZero(&power); n += 2) {
        sum = fxAdd(sum, fxDivSmall(power, n));
        power = fxMul(power, zz);
    }
    sum = fxShl(sum, 1);
    return fxAdd(sum, fxMulI64(FX_LN2, e));
}

/*
 * R * 2^k as the nearest double, from integer bits. Q is R * 2^(k - u) where 2^u is the spacing
 * of doubles at the result; the fraction left decides the last bit, and a fraction within 2^-160
 * of one half is a tie.
 */
static double fxRound(fx r, int k, int negative)
{
    int top = FX_LIMBS - 1;
    while (top >= 0 && !r.w[top])
        --top;
    if (top < 0)
        return fromBits(negative ? SIGN_BIT : 0);
    int msb = 32 * top + 31 - __builtin_clz(r.w[top]);
    int binade = msb - 32 * FX_FRACTION + k;
    int u = binade - 52;
    if (u < -1074)
        u = -1074;
    int shift = k - u;
    uint64_t q = 0;
    fx frac = fxZero();
    if (shift >= 0) {
        fx s = fxShl(r, shift);
        q = (uint64_t)s.w[FX_FRACTION] | (uint64_t)s.w[FX_FRACTION + 1] << 32;
        for (int i = 0; i < FX_FRACTION; ++i)
            frac.w[i] = s.w[i];
    } else if (shift > -32 * FX_LIMBS) {
        fx s = fxShrMagnitude(r, -shift);
        q = (uint64_t)s.w[FX_FRACTION] | (uint64_t)s.w[FX_FRACTION + 1] << 32;
        for (int i = 0; i < FX_FRACTION; ++i)
            frac.w[i] = s.w[i];
    }
    fx half = fxZero();
    half.w[FX_FRACTION - 1] = 0x80000000u;
    fx diff = fxSub(frac, half);
    int above = !fxIsNeg(&diff);
    if (!above)
        diff = fxNeg(diff);
    int tie = 1;
    for (int i = 5; i < FX_LIMBS; ++i)
        if (diff.w[i])
            tie = 0;
    if (tie ? (int)(q & 1) : above)
        ++q;
    uint64_t bits;
    if (u + 1074 > 2046)
        bits = INF_BITS;
    else {
        bits = ((uint64_t)(u + 1074) << 52) + q;
        if (bits >= INF_BITS)
            bits = INF_BITS;
    }
    return fromBits(bits | (negative ? SIGN_BIT : 0));
}

static double expSlow(double x)
{
    ++slowCalls;
    uint64_t bits = toBits(x);
    int negative = (int)(bits >> 63);
    uint64_t mantissa;
    int e;
    splitDouble(bits & ~SIGN_BIT, &mantissa, &e);
    fx t = fxMulU64(fxOne(), mantissa);
    int shift = e - 52;
    t = shift >= 0 ? fxShl(t, shift) : fxShrMagnitude(t, -shift);
    if (negative)
        t = fxNeg(t);
    int k;
    fx r = fxExp(t, &k);
    return fxRound(r, k, 0);
}

static double powSlow(uint64_t mantissa, uint64_t denominator, int e, double y, int negative)
{
    ++slowCalls;
    fx l = fxLog(mantissa, denominator, e);
    uint64_t yBits = toBits(y);
    uint64_t yMantissa;
    int ye;
    splitDouble(yBits & ~SIGN_BIT, &yMantissa, &ye);
    fx t = fxMulU64(l, yMantissa);
    int shift = ye - 52;
    t = shift >= 0 ? fxShl(t, shift) : fxShrMagnitude(t, -shift);
    if (yBits >> 63)
        t = fxNeg(t);
    int k;
    fx r = fxExp(t, &k);
    return fxRound(r, k, negative);
}

double __ieee754_exp(double x)
{
    uint64_t bits = toBits(x);
    if ((bits & ~SIGN_BIT) > INF_BITS)
        return x + x;
    if (bits == INF_BITS)
        return x;
    if (bits == (INF_BITS | SIGN_BIT))
        return 0.0;
    if (absOf(x) < 0x1p-60)
        return 1.0;
    if (x > 710.0)
        return fromBits(INF_BITS);
    if (x < -746.0)
        return 0.0;
    dd t = { x, 0.0 };
    double result;
    if (expFastRound(t, 0x1p-92, &result))
        return result;
    return expSlow(x);
}

// The fast path's pair before the final rounding, for the Mac test's error measurement. Returns k.
int wiiu_exp_probe(double x, double* hi, double* lo)
{
    int k;
    dd t = { x, 0.0 };
    dd r = expFastCore(t, &k);
    *hi = r.hi;
    *lo = r.lo;
    return k;
}

double wiiu_exp_slow(double x)
{
    if (!(absOf(x) >= 0x1p-60 && x < 710.0 && x > -746.0))
        return __ieee754_exp(x);
    return expSlow(x);
}

// 0 for a non-integer, 1 for an odd integer, 2 for an even one. y is finite.
static int integerClass(uint64_t bits)
{
    int e = (int)((bits >> 52) & 0x7ff) - 1023;
    if (e < 0)
        return 0;
    if (e >= 53)
        return 2;
    uint64_t m = (bits & 0x000fffffffffffffULL) | 0x0010000000000000ULL;
    int below = 52 - e;
    if (m & ((1ULL << below) - 1))
        return 0;
    return (m >> below) & 1 ? 1 : 2;
}

static double powPositive(uint64_t xBits, double y, int negative, int forceSlow)
{
    uint64_t mantissa, denominator;
    int e;
    splitDouble(xBits, &mantissa, &e);
    centerMantissa(mantissa, &e, &denominator);
    dd l = logFast(mantissa, denominator, e);
    double estimate = l.hi * y;
    if (!(absOf(estimate) <= 800.0))
        return fromBits((estimate > 0 ? INF_BITS : 0) | (negative ? SIGN_BIT : 0));
    dd t = ddMulD(l, y);
    if (t.hi > 710.0)
        return fromBits(INF_BITS | (negative ? SIGN_BIT : 0));
    if (t.hi < -746.0)
        return fromBits(negative ? SIGN_BIT : 0);
    double result;
    if (!forceSlow && expFastRound(t, 0x1p-92 + absOf(t.hi) * 0x1p-97, &result))
        return negative ? -result : result;
    return powSlow(mantissa, denominator, e, y, negative);
}

double __ieee754_pow(double x, double y)
{
    uint64_t xBits = toBits(x), yBits = toBits(y);
    uint64_t ax = xBits & ~SIGN_BIT, ay = yBits & ~SIGN_BIT;
    int xNeg = (int)(xBits >> 63), yNeg = (int)(yBits >> 63);
    if (!ay || xBits == ONE_BITS)
        return 1.0;
    if (ax > INF_BITS || ay > INF_BITS)
        return x + y;
    if (ay == INF_BITS) {
        if (ax == ONE_BITS)
            return 1.0;
        int bigger = ax > ONE_BITS;
        return fromBits(bigger != yNeg ? INF_BITS : 0);
    }
    int yClass = xNeg ? integerClass(yBits) : 2;
    if (ax == INF_BITS) {
        int odd = xNeg && yClass == 1;
        return fromBits((yNeg ? 0 : INF_BITS) | (odd ? SIGN_BIT : 0));
    }
    if (!ax) {
        int odd = xNeg && integerClass(yBits) == 1;
        return fromBits((yNeg ? INF_BITS : 0) | (odd ? SIGN_BIT : 0));
    }
    if (xNeg && !yClass)
        return (x - x) / (x - x);
    return powPositive(ax, y, xNeg && yClass == 1, 0);
}

// The same for pow, x positive, finite and not 1. t is y * log(x) as the fast path forms it.
int wiiu_pow_probe(double x, double y, double* hi, double* lo, double* t)
{
    uint64_t mantissa, denominator;
    int e, k;
    splitDouble(toBits(x), &mantissa, &e);
    centerMantissa(mantissa, &e, &denominator);
    dd p = ddMulD(logFast(mantissa, denominator, e), y);
    dd r = expFastCore(p, &k);
    *hi = r.hi;
    *lo = r.lo;
    *t = p.hi;
    return k;
}

double wiiu_pow_slow(double x, double y)
{
    uint64_t xBits = toBits(x);
    uint64_t ax = xBits & ~SIGN_BIT;
    int xNeg = (int)(xBits >> 63);
    uint64_t ay = toBits(y) & ~SIGN_BIT;
    if (!ax || ax >= INF_BITS || !ay || ay >= INF_BITS || xBits == ONE_BITS || (xNeg && !integerClass(toBits(y))))
        return __ieee754_pow(x, y);
    return powPositive(ax, y, xNeg && integerClass(toBits(y)) == 1, 1);
}

double exp(double x)
{
    double z = __ieee754_exp(x);
    uint64_t bits = toBits(z);
    uint64_t xa = toBits(x) & ~SIGN_BIT;
    if (xa < INF_BITS && (bits == INF_BITS || !bits))
        errno = ERANGE;
    return z;
}

double pow(double x, double y)
{
    double z = __ieee754_pow(x, y);
    uint64_t zBits = toBits(z) & ~SIGN_BIT;
    uint64_t xa = toBits(x) & ~SIGN_BIT, ya = toBits(y) & ~SIGN_BIT;
    if (xa > INF_BITS || ya > INF_BITS)
        return z;
    if (zBits > INF_BITS) {
        errno = EDOM;
        return z;
    }
    if (xa < INF_BITS && ya < INF_BITS && ((zBits == INF_BITS) || (!zBits && xa)))
        errno = ERANGE;
    return z;
}

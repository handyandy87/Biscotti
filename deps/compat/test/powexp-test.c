// powexp.c against the host's libm on the Mac. The Makefile compiles powexp.c with pow, exp and the
// __ieee754 names renamed to exactPow, exactExp, exactIeeePow and exactIeeeExp, so both sets link.
//   powexp-test [count]        random inputs, the special table, ties and the known bad inputs; a line
//                              "DIFF exp|pow x y mine apple" for each answer the host's libm gives differently
//   powexp-test dump exp|pow N  one line a case for powexp-ref.py: inputs and both libm's answers
//   powexp-test probe exp|pow N the fast path's pair for powexp-ref.py's error bound
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

double exactPow(double, double);
double exactExp(double);
double wiiu_exp_slow(double);
double wiiu_pow_slow(double, double);
int wiiu_exp_probe(double, double*, double*);
int wiiu_pow_probe(double, double, double*, double*, double*);
unsigned long wiiu_exactmath_slow_calls(void);

static uint64_t rngState = 0x9e3779b97f4a7c15ULL;

static uint64_t rng(void)
{
    rngState ^= rngState >> 12;
    rngState ^= rngState << 25;
    rngState ^= rngState >> 27;
    return rngState * 0x2545f4914f6cdd1dULL;
}

static double uniform(double lo, double hi)
{
    return lo + (hi - lo) * ((double)(rng() >> 11) / 9007199254740992.0);
}

static double fromBits(uint64_t b)
{
    double d;
    memcpy(&d, &b, sizeof d);
    return d;
}

static uint64_t toBits(double d)
{
    uint64_t b;
    memcpy(&b, &d, sizeof b);
    return b;
}

static int same(double a, double b)
{
    if (isnan(a) && isnan(b))
        return 1;
    return toBits(a) == toBits(b);
}

static int failures;

// Apple's libm is within an ulp but not always the nearest double, so a difference is listed for
// powexp-ref.py, which settles who is right with Decimal, instead of counted as a failure.
static long differences;

static void difference(const char* which, double x, double y, double got, double apple)
{
    ++differences;
    printf("DIFF %s %a %a %a %a\n", which, x, y, got, apple);
}

static void fail(const char* what, double x, double y, double got, double want)
{
    ++failures;
    if (failures <= 30)
        printf("FAIL %s x=%a y=%a got=%a want=%a\n", what, x, y, got, want);
}

static double randomExpInput(void)
{
    switch (rng() % 11) {
    case 8:
        return 709.782712893384 + (double)((int)(rng() % 4001) - 2000) * 0x1p-43;
    case 9:
        return -745.1332191019411 + (double)((int)(rng() % 4001) - 2000) * 0x1p-43;
    case 10:
        return uniform(-746, -700);
    case 0:
        return uniform(-745.2, 709.8);
    case 1:
        return uniform(-1, 1);
    case 2:
        return uniform(-40, 40);
    case 3:
        return (double)((int)(rng() % 1500) - 745);
    case 4:
        return (double)((int)(rng() % 1500) - 745) * 0.6931471805599453 + uniform(-1e-9, 1e-9);
    case 5:
        return ldexp(uniform(-1, 1), -(int)(rng() % 70));
    case 6: {
        double x = fromBits(rng());
        return isfinite(x) && fabs(x) < 800 ? x : uniform(-5, 5);
    }
    default:
        return uniform(-709, 709);
    }
}

static void randomPowInputs(double* x, double* y)
{
    switch (rng() % 14) {
    case 10:
        *x = uniform(1.0001, 40);
        *y = (709.782712893384 + (double)((int)(rng() % 4001) - 2000) * 0x1p-43) / log(*x);
        break;
    case 11:
        *x = uniform(1.0001, 40);
        *y = uniform(-746, -700) / log(*x);
        break;
    case 12:
        *x = fromBits(rng() & 0x000fffffffffffffULL);
        *y = uniform(-0.2, 0.2);
        break;
    case 13:
        *x = ldexp(uniform(1, 2), (int)(rng() % 2000) - 1000);
        *y = uniform(-745, 709) / log(*x);
        break;
    case 0:
        *x = uniform(0, 30);
        *y = uniform(-30, 30);
        break;
    case 1:
        *x = fromBits(rng() & 0x7fffffffffffffffULL);
        *y = uniform(-1, 1);
        break;
    case 2:
        *x = uniform(-50, 50);
        *y = (double)((int)(rng() % 41) - 20);
        break;
    case 3:
        *x = 1.0 + (double)((int)(rng() % 2001) - 1000) * 0x1p-52;
        *y = ldexp(uniform(-1, 1), (int)(rng() % 64));
        break;
    case 4:
        *x = uniform(0, 1);
        *y = uniform(0, 4000);
        break;
    case 5:
        *x = (double)(rng() % 1000) / 8.0;
        *y = uniform(-6, 6);
        break;
    case 6:
        *x = ldexp(uniform(1, 2), (int)(rng() % 400) - 200);
        *y = (double)((int)(rng() % 17) - 8) / 4.0 + 0.5 * (rng() % 2);
        break;
    case 7:
        *x = (double)(rng() % 100000);
        *y = uniform(-3, 3);
        break;
    case 8:
        *x = uniform(0.5, 2.0);
        *y = uniform(-2000, 2000);
        break;
    default:
        *x = fromBits(rng() & 0x7fffffffffffffffULL);
        *y = ldexp(uniform(-1, 1), -(int)(rng() % 12));
        break;
    }
}

static void dumpCases(const char* which, long count)
{
    for (long i = 0; i < count; ++i) {
        if (!strcmp(which, "exp")) {
            double x = randomExpInput();
            printf("%a %a %a\n", x, exactExp(x), exp(x));
        } else {
            double x, y;
            randomPowInputs(&x, &y);
            printf("%a %a %a %a\n", x, y, exactPow(x, y), pow(x, y));
        }
    }
}

static void probeCases(const char* which, long count)
{
    for (long i = 0; i < count; ++i) {
        double hi, lo;
        if (!strcmp(which, "exp")) {
            double x = randomExpInput();
            if (fabs(x) < 0x1p-60 || x > 709 || x < -745)
                continue;
            int k = wiiu_exp_probe(x, &hi, &lo);
            printf("%a %d %a %a\n", x, k, hi, lo);
        } else {
            double x, y, t;
            randomPowInputs(&x, &y);
            if (!(x > 0) || !isfinite(x) || x == 1.0)
                continue;
            double estimate = log(x) * y;
            if (!(fabs(estimate) < 700) || fabs(estimate) < 0x1p-60)
                continue;
            int k = wiiu_pow_probe(x, y, &hi, &lo, &t);
            printf("%a %a %d %a %a %a\n", x, y, k, hi, lo, t);
        }
    }
}

typedef struct {
    double x, y;
    double want;
    int err;
} Special;

#define NaN NAN
#define PINF INFINITY
#define NINF (-INFINITY)
#define NZ (-0.0)

static const Special powTable[] = {
    { 0.0, -3, PINF, ERANGE }, { NZ, -3, NINF, ERANGE }, { 0.0, -2, PINF, ERANGE }, { NZ, -2, PINF, ERANGE },
    { NZ, -0.5, PINF, ERANGE }, { 0.0, NINF, PINF, 0 }, { NZ, NINF, PINF, 0 }, { 0.0, 3, 0.0, 0 },
    { NZ, 3, NZ, 0 }, { NZ, 2, 0.0, 0 }, { NZ, 0.5, 0.0, 0 }, { 0.0, PINF, 0.0, 0 }, { NZ, PINF, 0.0, 0 },
    { -1, PINF, 1.0, 0 }, { -1, NINF, 1.0, 0 }, { 1, NaN, 1.0, 0 }, { 1, PINF, 1.0, 0 }, { 1, NINF, 1.0, 0 },
    { NaN, 0, 1.0, 0 }, { NaN, NZ, 1.0, 0 }, { NaN, 1, NaN, 0 }, { 2, NaN, NaN, 0 }, { NaN, NaN, NaN, 0 },
    { -2, 0.5, NaN, EDOM }, { -8, 1.0 / 3.0, NaN, EDOM }, { -2.5, 1e300, PINF, ERANGE },
    { 0.5, NINF, PINF, 0 }, { 2, NINF, 0.0, 0 }, { 0.5, PINF, 0.0, 0 }, { 2, PINF, PINF, 0 },
    { -0.5, NINF, PINF, 0 }, { -2, PINF, PINF, 0 }, { -0.5, PINF, 0.0, 0 },
    { NINF, 3, NINF, 0 }, { NINF, -3, NZ, 0 }, { NINF, 2, PINF, 0 }, { NINF, -2, 0.0, 0 },
    { NINF, 0.5, PINF, 0 }, { NINF, -0.5, 0.0, 0 }, { PINF, -1, 0.0, 0 }, { PINF, 1, PINF, 0 },
    { PINF, 0, 1.0, 0 }, { NINF, 0, 1.0, 0 }, { NINF, 1e300, PINF, 0 }, { NINF, 9007199254740993.0, PINF, 0 },
    { -2, 3, -8.0, 0 }, { -2, 2, 4.0, 0 }, { -2, -3, -0.125, 0 }, { 2, 10, 1024.0, 0 },
    { 2, 0.5, 0x1.6a09e667f3bcdp0, 0 }, { 2, -1074, 0x1p-1074, 0 }, { 2, -1075, 0.0, ERANGE },
    { 2, -1076, 0.0, ERANGE }, { 2, 1023, 0x1p1023, 0 }, { 2, 1024, PINF, ERANGE },
    { -2, 1024, PINF, ERANGE }, { -2, 1023, -0x1p1023, 0 }, { -2, -1075, NZ, ERANGE },
    { 10, 22, 1e22, 0 }, { 10, 15, 1e15, 0 }, { 10, 309, PINF, ERANGE }, { 10, -400, 0.0, ERANGE },
    { 3, 2, 9.0, 0 }, { 9, 0.5, 3.0, 0 }, { 8, 1.0 / 3.0, 2.0, 0 }, { 0.25, 0.5, 0.5, 0 },
    { 5, 1, 5.0, 0 }, { 0x1p-1074, 1, 0x1p-1074, 0 }, { 0x1p-1074, 0.5, 0x1p-537, 0 },
    { 0x1.fffffffffffffp1023, 1, 0x1.fffffffffffffp1023, 0 }, { 0x1.fffffffffffffp1023, 1.0000000000000002, PINF, ERANGE },
    { 1e-300, 2, 0.0, ERANGE }, { 0x1p-1074, 0x1p-1074, 1.0, 0 }, { -1, 1e300, 1.0, 0 }, { -1, 9007199254740991.0, -1.0, 0 },
    { 1.5, 0x1p-1074, 1.0, 0 }, { 0.999999999999, 1e308, 0.0, ERANGE }, { 1.0000000000000002, 1e308, PINF, ERANGE },
};

static const Special expTable[] = {
    { 0.0, 0, 1.0, 0 }, { NZ, 0, 1.0, 0 }, { PINF, 0, PINF, 0 }, { NINF, 0, 0.0, 0 }, { NaN, 0, NaN, 0 },
    { 1.0, 0, 0x1.5bf0a8b145769p1, 0 }, { 710, 0, PINF, ERANGE }, { 1e300, 0, PINF, ERANGE },
    { -746, 0, 0.0, ERANGE }, { -1e300, 0, 0.0, ERANGE }, { 0x1p-61, 0, 1.0, 0 }, { -0x1p-61, 0, 1.0, 0 },
    { 0x1p-53, 0, 0x1.0000000000001p0, 0 }, { -0x1p-53, 0, 0x1.fffffffffffffp-1, 0 },
    { 1e-320, 0, 1.0, 0 }, { -745.0, 0, 0x1p-1074, 0 },
    { -745.2, 0, 0.0, ERANGE },
};

static void checkTable(void)
{
    for (size_t i = 0; i < sizeof powTable / sizeof powTable[0]; ++i) {
        errno = 0;
        double got = exactPow(powTable[i].x, powTable[i].y);
        if (!same(got, powTable[i].want) || errno != powTable[i].err) {
            ++failures;
            printf("FAIL pow table %zu x=%a y=%a got=%a (errno %d) want=%a (errno %d)\n", i, powTable[i].x, powTable[i].y, got,
                errno, powTable[i].want, powTable[i].err);
        }
    }
    for (size_t i = 0; i < sizeof expTable / sizeof expTable[0]; ++i) {
        errno = 0;
        double got = exactExp(expTable[i].x);
        if (!same(got, expTable[i].want) || errno != expTable[i].err) {
            ++failures;
            printf("FAIL exp table %zu x=%a got=%a (errno %d) want=%a (errno %d)\n", i, expTable[i].x, got, errno, expTable[i].want,
                expTable[i].err);
        }
    }
}

// x = M * 2^-26, M odd and M * M in [2^53, 2^54): x * x has 54 bits and is a tie between two doubles.
// Round half to even by hand: the value is M * M * 2^-52.
static void checkSquareTies(long count)
{
    for (long i = 0; i < count; ++i) {
        uint64_t m = 94906267ULL + 2 * (rng() % 20000000ULL);
        uint64_t sq = m * m;
        if (sq < (1ULL << 53) || sq >= (1ULL << 54))
            continue;
        uint64_t q = sq >> 1;
        if (q & 1)
            ++q;
        double want = ldexp((double)q, -51);
        double x = ldexp((double)m, -26);
        double got = exactPow(x, 2.0);
        if (!same(got, want))
            fail("square tie", x, 2.0, got, want);
        got = wiiu_pow_slow(x, 2.0);
        if (!same(got, want))
            fail("square tie slow", x, 2.0, got, want);
    }
}

// x = M * 2^-27 with M of 28 bits: x * x has 55 or 56 bits, so the middle is a few eighths of an ulp
// away or exactly on it, and integer arithmetic gives the answer.
static void checkNearTies(long count)
{
    for (long i = 0; i < count; ++i) {
        uint64_t m = (1ULL << 27) | (rng() & ((1ULL << 27) - 1));
        uint64_t sq = m * m;
        int bits = 64 - __builtin_clzll(sq);
        int shift = bits - 53;
        uint64_t q = sq >> shift, rem = sq & ((1ULL << shift) - 1), half = 1ULL << (shift - 1);
        if (rem > half || (rem == half && (q & 1)))
            ++q;
        double want = ldexp((double)q, shift - 54);
        double x = ldexp((double)m, -27);
        double got = exactPow(x, 2.0);
        if (!same(got, want))
            fail("near tie", x, 2.0, got, want);
        got = wiiu_pow_slow(x, 2.0);
        if (!same(got, want))
            fail("near tie slow", x, 2.0, got, want);
    }
}

// x = w * w, y = 1.5: w * w * w has 54 bits for odd w in [208065, 262143].
static void checkCubeTies(long count)
{
    for (long i = 0; i < count; ++i) {
        uint64_t w = 208065ULL + 2 * (rng() % 27000ULL);
        uint64_t cube = w * w * w;
        if (cube < (1ULL << 53) || cube >= (1ULL << 54))
            continue;
        uint64_t q = cube >> 1;
        if (q & 1)
            ++q;
        double want = ldexp((double)q, 1);
        double x = (double)(w * w);
        double got = exactPow(x, 1.5);
        if (!same(got, want))
            fail("cube tie", x, 1.5, got, want);
        got = exactPow((double)w, 3.0);
        if (!same(got, want))
            fail("cube tie", (double)w, 3.0, got, want);
        got = exactPow(-(double)w, 3.0);
        if (!same(got, -want))
            fail("cube tie", -(double)w, 3.0, got, -want);
    }
}

typedef struct {
    double x, y;
} Known;

// Inputs where newlib's pow or exp was off, and ones Apple's libm answers differently from some others.
static const Known knownPow[] = {
    { 10, -5 }, { 10, -3 }, { 10, -7 }, { 10, -10 }, { 10, -15 }, { 10, -22 }, { 10, -23 }, { 10, -100 }, { 10, 23 }, { 10, 100 },
    { 2, 0.5 }, { 3, -2 }, { 7, -5 }, { 0.1, 3 }, { 0.1, -3 }, { 1.1, 10 }, { 5.714537152089178e-06, 1 }, { 6.672305660322308e-06, 1 },
    { 1.0000000000000002, 4503599627370496.0 }, { 0.9999999999999999, 9007199254740992.0 }, { 2, 0.3 }, { M_E, 2 }, { M_PI, M_PI },
    { 1e-5, 0.5 }, { 123456789, -1.5 }, { 0.5, 1074 }, { 0.5, 1075 }, { 3, 677 }, { 3, 678 },
};

static void checkKnown(void)
{
    for (size_t i = 0; i < sizeof knownPow / sizeof knownPow[0]; ++i) {
        double x = knownPow[i].x, y = knownPow[i].y;
        double got = exactPow(x, y), want = pow(x, y);
        if (!same(got, want))
            difference("pow", x, y, got, want);
    }
    double got = exactExp(1.0);
    if (toBits(got) != 0x4005bf0a8b145769ULL)
        fail("exp(1)", 1.0, 0, got, fromBits(0x4005bf0a8b145769ULL));
    got = exactPow(10, -5);
    if (toBits(got) != toBits(1e-5))
        fail("pow(10,-5)", 10, -5, got, 1e-5);
}

int main(int argc, char** argv)
{
    if (argc >= 4 && !strcmp(argv[1], "dump")) {
        dumpCases(argv[2], atol(argv[3]));
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "probe")) {
        probeCases(argv[2], atol(argv[3]));
        return 0;
    }
    long count = argc > 1 ? atol(argv[1]) : 4000000;

    checkTable();
    checkKnown();
    checkSquareTies(200000);
    checkCubeTies(200000);
    checkNearTies(300000);
    printf("special table, known inputs and ties: %d failures\n", failures);

    int before = failures;
    unsigned long slowBefore = wiiu_exactmath_slow_calls();
    for (long i = 0; i < count; ++i) {
        double x = randomExpInput();
        double got = exactExp(x), want = exp(x);
        if (!same(got, want))
            difference("exp", x, 0, got, want);
    }
    printf("exp: %ld random inputs, the host's libm answers differently %ld times, the slow path ran %lu times\n", count,
        differences, wiiu_exactmath_slow_calls() - slowBefore);
    long expDifferences = differences;
    slowBefore = wiiu_exactmath_slow_calls();

    before = failures;
    for (long i = 0; i < count; ++i) {
        double x, y;
        randomPowInputs(&x, &y);
        double got = exactPow(x, y), want = pow(x, y);
        if (!same(got, want))
            difference("pow", x, y, got, want);
    }
    printf("pow: %ld random inputs, the host's libm answers differently %ld times, the slow path ran %lu times\n", count,
        differences - expDifferences, wiiu_exactmath_slow_calls() - slowBefore);

    before = failures;
    long slow = count / 20 > 200000 ? 200000 : count / 20;
    for (long i = 0; i < slow; ++i) {
        double x = randomExpInput();
        double got = wiiu_exp_slow(x), want = exactExp(x);
        if (!same(got, want))
            fail("exp slow", x, 0, got, want);
        double px, py;
        randomPowInputs(&px, &py);
        got = wiiu_pow_slow(px, py);
        want = exactPow(px, py);
        if (!same(got, want))
            fail("pow slow", px, py, got, want);
    }
    printf("slow path alone: %ld exp and %ld pow inputs, %d differ from the fast path\n", slow, slow, failures - before);
    printf(failures ? "FAILED: %d\n" : "ok\n", failures);
    return failures ? 1 : 0;
}

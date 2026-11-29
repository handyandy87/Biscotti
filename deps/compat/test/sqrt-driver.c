// The PPC side of sqrt-test.py: runs one of the routines over an array with FPSCR's NI bit set or
// clear. newlibSqrt is libm's own __ieee754_sqrt, renamed when the test links it in.
#include <errno.h>

double __ieee754_sqrt(double);
double newlibSqrt(double);
double sqrt(double);

static int errnoValue;

int* __errno(void)
{
    return &errnoValue;
}

void sqrtRun(const double* in, double* out, int count, int routine, int nonIEEE)
{
    if (nonIEEE)
        __asm__ volatile("mtfsb1 29");
    else
        __asm__ volatile("mtfsb0 29");
    for (int i = 0; i < count; ++i) {
        if (routine == 0)
            out[i] = __ieee754_sqrt(in[i]);
        else if (routine == 1)
            out[i] = newlibSqrt(in[i]);
        else
            out[i] = sqrt(in[i]);
    }
}

// a * b with NI set, to see whether the emulator flushes a subnormal product.
double sqrtMulNonIEEE(double a, double b)
{
    double c;
    __asm__ volatile("mtfsb1 29\n\tfmul %0,%1,%2\n\tmtfsb0 29" : "=f"(c) : "f"(a), "f"(b));
    return c;
}

int sqrtErrno(void)
{
    int e = errnoValue;
    errnoValue = 0;
    return e;
}

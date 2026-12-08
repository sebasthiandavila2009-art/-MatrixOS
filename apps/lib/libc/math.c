/*
 * Maths for MatrixOS apps, done by the x87 maths unit: it has square root,
 * sine, cosine, tangent, arctangent, log2 and 2^x built in, and works in
 * 80-bit precision, so the results round well to a double.
 */
#include <math.h>
#include <stdint.h>

typedef long double ld;

static inline ld x87_log2(ld x) { ld r; __asm__("fld1; fxch; fyl2x" : "=t"(r) : "0"(x)); return r; }
static inline ld x87_scale(ld x, ld e) { ld r; __asm__("fscale" : "=t"(r) : "0"(x), "u"(e)); return r; }
static inline ld x87_round(ld x) { ld r; __asm__("frndint" : "=t"(r) : "0"(x)); return r; }

/* 2^x for any x: whole part by scaling, the rest with f2xm1 (|f| <= 1). */
static ld x87_exp2(ld x)
{
    ld i, f, r;

    if (x != x)
        return x;
    if (x > 16384)
        return HUGE_VAL;
    if (x < -16500)
        return 0;
    i = x87_round(x);
    f = x - i;
    __asm__("f2xm1" : "=t"(r) : "0"(f));
    return x87_scale(r + 1, i);
}

static uint64_t bits(double d) { union { double d; uint64_t u; } v = { d }; return v.u; }
static double from_bits(uint64_t u) { union { uint64_t u; double d; } v = { u }; return v.d; }

double fabs(double x) { return from_bits(bits(x) & ~(1ULL << 63)); }
float fabsf(float x) { return x < 0 ? -x : x; }
double copysign(double x, double y) { return from_bits((bits(x) & ~(1ULL << 63)) | (bits(y) & (1ULL << 63))); }

double sqrt(double x) { double r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
float sqrtf(float x) { return (float)sqrt(x); }

/* Rounding with the control word set the way each one needs. */
static double round_mode(double x, unsigned short mode)
{
    unsigned short cw, ncw;
    double r;

    if (x != x || fabs(x) >= 4503599627370496.0)
        return x;                       /* already whole */
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    ncw = (unsigned short)((cw & ~0xC00) | mode);
    __asm__ volatile("fldcw %0" : : "m"(ncw));
    __asm__ volatile("frndint" : "=t"(r) : "0"(x));
    __asm__ volatile("fldcw %0" : : "m"(cw));
    return r == 0 ? copysign(0.0, x) : r;
}

double floor(double x) { return round_mode(x, 0x400); }
double ceil(double x) { return round_mode(x, 0x800); }
double trunc(double x) { return round_mode(x, 0xC00); }
double rint(double x) { return round_mode(x, 0x000); }
double nearbyint(double x) { return rint(x); }
float floorf(float x) { return (float)floor(x); }
float ceilf(float x) { return (float)ceil(x); }

double round(double x)
{
    double t = trunc(x);
    if (fabs(x - t) >= 0.5)
        t += x > 0 ? 1 : -1;
    return t;
}
float roundf(float x) { return (float)round(x); }

long lrint(double x) { return (long)rint(x); }
long long llrint(double x) { return (long long)rint(x); }

double fmod(double x, double y)
{
    ld r = x;
    unsigned short sw;

    if (y == 0 || x != x || y != y || isinf(x))
        return NAN;
    if (isinf(y))
        return x;
    do
    {
        __asm__("fprem; fnstsw %%ax" : "=t"(r), "=a"(sw) : "0"(r), "u"((ld)y));
    } while (sw & 0x400);
    return (double)r;
}

double remainder(double x, double y)
{
    ld r = x;
    unsigned short sw;

    if (y == 0 || x != x || y != y || isinf(x))
        return NAN;
    do
    {
        __asm__("fprem1; fnstsw %%ax" : "=t"(r), "=a"(sw) : "0"(r), "u"((ld)y));
    } while (sw & 0x400);
    return (double)r;
}

double frexp(double x, int *e)
{
    uint64_t u = bits(x);
    int ex = (int)(u >> 52) & 0x7FF;

    if (ex == 0)
    {
        if (x == 0)
        {
            *e = 0;
            return x;
        }
        x *= 18446744073709551616.0;    /* 2^64: make it normal */
        x = frexp(x, e);
        *e -= 64;
        return x;
    }
    if (ex == 0x7FF)
    {
        *e = 0;
        return x;
    }
    *e = ex - 1022;
    return from_bits((u & ~(0x7FFULL << 52)) | (1022ULL << 52));
}

double ldexp(double x, int e) { return (double)x87_scale(x, e); }
double scalbn(double x, int e) { return ldexp(x, e); }

double modf(double x, double *ip)
{
    double t = trunc(x);
    *ip = t;
    return isinf(x) ? copysign(0.0, x) : x - t;
}

double fmin(double a, double b) { return a != a ? b : b != b ? a : a < b ? a : b; }
double fmax(double a, double b) { return a != a ? b : b != b ? a : a > b ? a : b; }

double nextafter(double x, double y)
{
    uint64_t u;

    if (x != x || y != y)
        return x + y;
    if (x == y)
        return y;
    if (x == 0)
        return copysign(from_bits(1), y);
    u = bits(x);
    if ((y > x) == (x > 0))
        u++;
    else
        u--;
    return from_bits(u);
}


/* ---------- exponentials and logarithms ---------- */

#define LOG2E  1.4426950408889634073599246810018921L
#define LN2    0.6931471805599453094172321214581766L
#define LOG10_2 0.3010299956639811952137388947244930L

double exp(double x) { return (double)x87_exp2(x * LOG2E); }
double exp2(double x) { return (double)x87_exp2(x); }

double expm1(double x)
{
    if (fabs(x) < 1e-5)
        return x + x * x / 2 + x * x * x / 6;
    return (double)(x87_exp2(x * LOG2E) - 1);
}

double log(double x)
{
    if (x < 0 || x != x) return NAN;
    if (x == 0) return -HUGE_VAL;
    return (double)(x87_log2(x) * LN2);
}

double log2(double x)
{
    if (x < 0 || x != x) return NAN;
    if (x == 0) return -HUGE_VAL;
    return (double)x87_log2(x);
}

double log10(double x)
{
    if (x < 0 || x != x) return NAN;
    if (x == 0) return -HUGE_VAL;
    /* Exact for powers of ten. */
    double r = (double)(x87_log2(x) * LOG10_2);
    double rr = round(r);
    if (fabs(r - rr) < 1e-12 && rr >= 0 && rr <= 22)
    {
        double p = 1;
        for (int i = 0; i < (int)rr; i++)
            p *= 10;
        if (p == x)
            return rr;
    }
    return r;
}

double log1p(double x)
{
    if (x < -1 || x != x) return NAN;
    if (x == -1) return -HUGE_VAL;
    if (fabs(x) < 0.29)
    {
        ld r;
        __asm__("fldln2; fxch; fyl2xp1" : "=t"(r) : "0"((ld)x));
        return (double)r;
    }
    return log(1 + x);
}

double pow(double x, double y)
{
    if (y == 0)
        return 1;
    if (x != x || y != y)
        return NAN;
    if (x == 1)
        return 1;

    /* Whole powers: multiply (exact when the answer is). */
    if (y == trunc(y) && fabs(y) <= 1024)
    {
        ld r = 1, b = x;
        long long n = (long long)fabs(y);
        while (n)
        {
            if (n & 1)
                r *= b;
            b *= b;
            n >>= 1;
        }
        return y < 0 ? (double)(1 / r) : (double)r;
    }

    if (isinf(y))
    {
        double ax = fabs(x);
        if (ax == 1) return NAN;        /* JavaScript: (+-1) ** +-Infinity is NaN */
        return (ax > 1) == (y > 0) ? HUGE_VAL : 0;
    }
    if (x == 0)
    {
        int odd = y == trunc(y) && fmod(y, 2) != 0;
        if (y < 0) return odd ? copysign(HUGE_VAL, x) : HUGE_VAL;
        return odd ? x : 0;
    }
    if (isinf(x))
    {
        int odd = y == trunc(y) && fmod(y, 2) != 0;
        if (x > 0) return y > 0 ? HUGE_VAL : 0;
        return y > 0 ? (odd ? -HUGE_VAL : HUGE_VAL) : (odd ? -0.0 : 0);
    }
    if (x < 0)
    {
        if (y != trunc(y))
            return NAN;
        double r = (double)x87_exp2(y * x87_log2(-x));
        return fmod(y, 2) != 0 ? -r : r;
    }
    return (double)x87_exp2(y * x87_log2(x));
}

double cbrt(double x)
{
    if (x == 0 || x != x || isinf(x))
        return x;
    double r = (double)x87_exp2(x87_log2(fabs(x)) / 3);
    r = r - (r * r * r - fabs(x)) / (3 * r * r);    /* one Newton step */
    return x < 0 ? -r : r;
}

double hypot(double x, double y)
{
    if (isinf(x) || isinf(y))
        return HUGE_VAL;
    ld a = x, b = y;
    ld r;
    __asm__("fsqrt" : "=t"(r) : "0"(a * a + b * b));
    return (double)r;
}


/* ---------- trigonometry ---------- */

/* fsin / fcos / fptan want |x| < 2^63: bring it into range first. */
static ld reduce(ld x)
{
    if (fabs((double)x) < 1e15)
        return x;
    ld twopi = 6.283185307179586476925286766559L;
    ld r = x;
    unsigned short sw;
    do
    {
        __asm__("fprem1; fnstsw %%ax" : "=t"(r), "=a"(sw) : "0"(r), "u"(twopi));
    } while (sw & 0x400);
    return r;
}

double sin(double x)
{
    ld r;
    if (isinf(x) || x != x) return NAN;
    __asm__("fsin" : "=t"(r) : "0"(reduce(x)));
    return (double)r;
}

double cos(double x)
{
    ld r;
    if (isinf(x) || x != x) return NAN;
    __asm__("fcos" : "=t"(r) : "0"(reduce(x)));
    return (double)r;
}

double tan(double x)
{
    ld r, one;
    if (isinf(x) || x != x) return NAN;
    __asm__("fptan" : "=t"(one), "=u"(r) : "0"(reduce(x)));
    return (double)r;
}

double atan2(double y, double x)
{
    ld r;
    if (x != x || y != y) return NAN;
    __asm__("fpatan" : "=t"(r) : "0"((ld)x), "u"((ld)y) : "st(1)");
    return (double)r;
}

double atan(double x) { return atan2(x, 1.0); }

double asin(double x)
{
    if (x < -1 || x > 1 || x != x) return NAN;
    ld r;
    __asm__("fsqrt" : "=t"(r) : "0"((ld)1 - (ld)x * x));
    return atan2(x, (double)r);
}

double acos(double x)
{
    if (x < -1 || x > 1 || x != x) return NAN;
    ld r;
    __asm__("fsqrt" : "=t"(r) : "0"((ld)1 - (ld)x * x));
    return atan2((double)r, x);
}

double sinh(double x)
{
    if (fabs(x) < 1e-5) return x;
    ld e = x87_exp2(x * LOG2E);
    return (double)((e - 1 / e) / 2);
}

double cosh(double x)
{
    ld e = x87_exp2(x * LOG2E);
    return (double)((e + 1 / e) / 2);
}

double tanh(double x)
{
    if (x > 22) return 1;
    if (x < -22) return -1;
    if (fabs(x) < 1e-5) return x;
    ld e = x87_exp2(2 * x * LOG2E);
    return (double)((e - 1) / (e + 1));
}

double asinh(double x)
{
    if (fabs(x) < 1e-5 || isinf(x) || x != x) return x;
    double a = fabs(x);
    double r = log(a + sqrt(a * a + 1));
    return x < 0 ? -r : r;
}

double acosh(double x)
{
    if (x < 1) return NAN;
    return log(x + sqrt(x * x - 1));
}

double atanh(double x)
{
    if (x < -1 || x > 1) return NAN;
    if (fabs(x) < 1e-5) return x;
    return 0.5 * log((1 + x) / (1 - x));
}

/*
 * The C library for MatrixOS apps that need one (JavaScript, ports of
 * C programs): strings, number parsing, printf, sorting, time, setjmp.
 * memcpy & co are in ../mem.c and malloc & co in ../malloc.c.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <sys/time.h>
#include <fenv.h>
#include "../../../include/matrix_abi.h"

int errno;

static inline int sys(int n, unsigned a, unsigned b, unsigned c)
{
    int r;
    __asm__ volatile("int $0x30" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(0), "D"(0) : "memory");
    return r;
}


/* ---------- strings ---------- */

void *memchr(const void *s, int c, size_t n)
{
    const unsigned char *p = s;
    for (size_t i = 0; i < n; i++)
        if (p[i] == (unsigned char)c)
            return (void *)(p + i);
    return 0;
}

size_t strlen(const char *s)
{
    const char *p = s;
    while (*p)
        p++;
    return (size_t)(p - s);
}

size_t strnlen(const char *s, size_t n)
{
    size_t i = 0;
    while (i < n && s[i])
        i++;
    return i;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++)
    {
        if (*a != *b)
            return (unsigned char)*a - (unsigned char)*b;
        if (!*a)
            return 0;
    }
    return 0;
}

int strcasecmp(const char *a, const char *b)
{
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b))
        a++, b++;
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

int strncasecmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++)
    {
        int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y)
            return x - y;
        if (!x)
            return 0;
    }
    return 0;
}

char *strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++))
        ;
    return r;
}

char *strncpy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++)
        d[i] = s[i];
    for (; i < n; i++)
        d[i] = 0;
    return d;
}

size_t strlcpy(char *d, const char *s, size_t n)
{
    size_t len = strlen(s);
    if (n)
    {
        size_t k = len < n - 1 ? len : n - 1;
        memcpy(d, s, k);
        d[k] = 0;
    }
    return len;
}

char *strcat(char *d, const char *s)
{
    strcpy(d + strlen(d), s);
    return d;
}

char *strncat(char *d, const char *s, size_t n)
{
    char *p = d + strlen(d);
    size_t i = 0;
    for (; i < n && s[i]; i++)
        p[i] = s[i];
    p[i] = 0;
    return d;
}

char *strchr(const char *s, int c)
{
    for (;; s++)
    {
        if (*s == (char)c)
            return (char *)s;
        if (!*s)
            return 0;
    }
}

char *strrchr(const char *s, int c)
{
    const char *last = 0;
    for (;; s++)
    {
        if (*s == (char)c)
            last = s;
        if (!*s)
            return (char *)last;
    }
}

char *strstr(const char *h, const char *n)
{
    size_t k = strlen(n);
    if (!k)
        return (char *)h;
    for (; *h; h++)
        if (*h == *n && !strncmp(h, n, k))
            return (char *)h;
    return 0;
}

char *strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d)
        memcpy(d, s, n);
    return d;
}

char *strndup(const char *s, size_t n)
{
    size_t k = strnlen(s, n);
    char *d = malloc(k + 1);
    if (d)
    {
        memcpy(d, s, k);
        d[k] = 0;
    }
    return d;
}

size_t strspn(const char *s, const char *accept)
{
    size_t i = 0;
    while (s[i] && strchr(accept, s[i]))
        i++;
    return i;
}

size_t strcspn(const char *s, const char *reject)
{
    size_t i = 0;
    while (s[i] && !strchr(reject, s[i]))
        i++;
    return i;
}

char *strerror(int e)
{
    switch (e)
    {
    case ENOMEM: return "Out of memory";
    case EINVAL: return "Invalid argument";
    case ENOENT: return "No such file";
    case ERANGE: return "Out of range";
    }
    return "Error";
}


/* ---------- 64-bit division (the compiler calls these on i386) ---------- */

static unsigned long long udivmod64(unsigned long long n, unsigned long long d, unsigned long long *rem)
{
    unsigned long long q = 0, r = 0;

    if (d == 0)
    {
        if (rem)
            *rem = 0;
        return ~0ULL;
    }
    if ((d >> 32) == 0 && (n >> 32) < d)
    {
        /* Fits one hardware divide. */
        unsigned int hi = (unsigned int)(n >> 32), lo = (unsigned int)n, dd = (unsigned int)d, qq, rr;
        __asm__("divl %4" : "=a"(qq), "=d"(rr) : "a"(lo), "d"(hi), "rm"(dd));
        if (rem)
            *rem = rr;
        return qq;
    }
    if ((d >> 32) == 0)
    {
        unsigned int dd = (unsigned int)d, hi = (unsigned int)(n >> 32), lo = (unsigned int)n;
        unsigned int qh = hi / dd, rh = hi % dd, ql, rl;
        __asm__("divl %4" : "=a"(ql), "=d"(rl) : "a"(lo), "d"(rh), "rm"(dd));
        if (rem)
            *rem = rl;
        return ((unsigned long long)qh << 32) | ql;
    }
    for (int i = 63; i >= 0; i--)
    {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d)
        {
            r -= d;
            q |= 1ULL << i;
        }
    }
    if (rem)
        *rem = r;
    return q;
}

unsigned long long __udivdi3(unsigned long long n, unsigned long long d) { return udivmod64(n, d, 0); }

unsigned long long __umoddi3(unsigned long long n, unsigned long long d)
{
    unsigned long long r;
    udivmod64(n, d, &r);
    return r;
}

long long __divdi3(long long n, long long d)
{
    int neg = (n < 0) ^ (d < 0);
    unsigned long long q = udivmod64(n < 0 ? -(unsigned long long)n : (unsigned long long)n,
                                     d < 0 ? -(unsigned long long)d : (unsigned long long)d, 0);
    return neg ? -(long long)q : (long long)q;
}

long long __moddi3(long long n, long long d)
{
    unsigned long long r;
    udivmod64(n < 0 ? -(unsigned long long)n : (unsigned long long)n,
              d < 0 ? -(unsigned long long)d : (unsigned long long)d, &r);
    return n < 0 ? -(long long)r : (long long)r;
}

unsigned long long __udivmoddi4(unsigned long long n, unsigned long long d, unsigned long long *rem)
{
    return udivmod64(n, d, rem);
}

long long __divmoddi4(long long n, long long d, long long *rem)
{
    long long q = __divdi3(n, d);
    if (rem)
        *rem = n - q * d;
    return q;
}

/* Bit counting (when the compiler doesn't inline them). */
int __popcountsi2(unsigned int x)
{
    int n = 0;
    while (x)
    {
        x &= x - 1;
        n++;
    }
    return n;
}

int __popcountdi2(unsigned long long x)
{
    return __popcountsi2((unsigned int)x) + __popcountsi2((unsigned int)(x >> 32));
}

int __clzsi2(unsigned int x)
{
    int n = 0;
    if (!x)
        return 32;
    while (!(x & 0x80000000u))
    {
        x <<= 1;
        n++;
    }
    return n;
}

int __clzdi2(unsigned long long x)
{
    return (x >> 32) ? __clzsi2((unsigned int)(x >> 32)) : 32 + __clzsi2((unsigned int)x);
}

int __ctzsi2(unsigned int x)
{
    int n = 0;
    if (!x)
        return 32;
    while (!(x & 1))
    {
        x >>= 1;
        n++;
    }
    return n;
}

int __ctzdi2(unsigned long long x)
{
    return (unsigned int)x ? __ctzsi2((unsigned int)x) : 32 + __ctzsi2((unsigned int)(x >> 32));
}

/* double <-> unsigned 64-bit (the x87 only knows signed). */
unsigned long long __fixunsdfdi(double d)
{
    if (!(d > 0))
        return 0;
    if (d >= 18446744073709551616.0)
        return ~0ULL;
    if (d < 9223372036854775808.0)
        return (unsigned long long)(long long)d;
    return (unsigned long long)(long long)(d - 9223372036854775808.0) + (1ULL << 63);
}

double __floatundidf(unsigned long long x)
{
    if ((long long)x >= 0)
        return (double)(long long)x;
    return (double)(long long)(x >> 1 | (x & 1)) * 2.0;
}

long long __fixdfdi(double d)
{
    long long r;
    unsigned short cw, trunc_cw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    trunc_cw = cw | 0x0C00;
    __asm__ volatile("fldcw %0" : : "m"(trunc_cw));
    __asm__ volatile("fistpll %0" : "=m"(r) : "t"(d) : "st");
    __asm__ volatile("fldcw %0" : : "m"(cw));
    return r;
}

double __floatdidf(long long x)
{
    double r;
    __asm__ volatile("fildll %1" : "=t"(r) : "m"(x));
    return r;
}

unsigned int __fixunsdfsi(double d)
{
    if (!(d > 0))
        return 0;
    if (d >= 4294967296.0)
        return ~0u;
    return (unsigned int)(long long)d;
}

/* Rounding mode (the x87 control word). */
int fegetround(void)
{
    unsigned short cw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    return cw & 0xC00;
}

int fesetround(int mode)
{
    unsigned short cw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    cw = (unsigned short)((cw & ~0xC00) | (mode & 0xC00));
    __asm__ volatile("fldcw %0" : : "m"(cw));
    return 0;
}


/* ---------- numbers from text ---------- */

static unsigned long long parse_unsigned(const char *s, char **end, int base, int *neg)
{
    const char *p = s;
    unsigned long long v = 0;
    int any = 0;

    while (isspace((unsigned char)*p))
        p++;
    *neg = 0;
    if (*p == '-' || *p == '+')
        *neg = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && isxdigit((unsigned char)p[2]))
    {
        p += 2;
        base = 16;
    }
    else if (base == 0)
        base = *p == '0' ? 8 : 10;

    for (;; p++)
    {
        int d;
        if (isdigit((unsigned char)*p)) d = *p - '0';
        else if (isalpha((unsigned char)*p)) d = tolower((unsigned char)*p) - 'a' + 10;
        else break;
        if (d >= base)
            break;
        v = v * (unsigned)base + (unsigned)d;
        any = 1;
    }
    if (end)
        *end = (char *)(any ? p : s);
    return v;
}

long strtol(const char *s, char **end, int base)
{
    int neg;
    unsigned long long v = parse_unsigned(s, end, base, &neg);
    return neg ? -(long)v : (long)v;
}

unsigned long strtoul(const char *s, char **end, int base)
{
    int neg;
    unsigned long long v = parse_unsigned(s, end, base, &neg);
    return neg ? -(unsigned long)v : (unsigned long)v;
}

long long strtoll(const char *s, char **end, int base)
{
    int neg;
    unsigned long long v = parse_unsigned(s, end, base, &neg);
    return neg ? -(long long)v : (long long)v;
}

unsigned long long strtoull(const char *s, char **end, int base)
{
    int neg;
    unsigned long long v = parse_unsigned(s, end, base, &neg);
    return neg ? -v : v;
}

int atoi(const char *s) { return (int)strtol(s, 0, 10); }
long atol(const char *s) { return strtol(s, 0, 10); }

/* Good enough for config text (JavaScript has its own exact parser). */
double strtod(const char *s, char **end)
{
    const char *p = s;
    double v = 0, scale = 1;
    int neg = 0, any = 0;

    while (isspace((unsigned char)*p))
        p++;
    if (*p == '-' || *p == '+')
        neg = *p++ == '-';
    while (isdigit((unsigned char)*p))
    {
        v = v * 10 + (*p++ - '0');
        any = 1;
    }
    if (*p == '.')
    {
        p++;
        while (isdigit((unsigned char)*p))
        {
            scale /= 10;
            v += (*p++ - '0') * scale;
            any = 1;
        }
    }
    if (any && (*p == 'e' || *p == 'E'))
    {
        char *e;
        long x = strtol(p + 1, &e, 10);
        if (e != p + 1)
        {
            p = e;
            while (x > 0) { v *= 10; x--; }
            while (x < 0) { v /= 10; x++; }
        }
    }
    if (end)
        *end = (char *)(any ? p : s);
    return neg ? -v : v;
}

double atof(const char *s) { return strtod(s, 0); }

int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }
long long llabs(long long x) { return x < 0 ? -x : x; }

char *getenv(const char *name) { (void)name; return 0; }

static unsigned int rand_state = 1;
int rand(void)
{
    rand_state = rand_state * 1103515245u + 12345u;
    return (int)((rand_state >> 1) & RAND_MAX);
}
void srand(unsigned int seed) { rand_state = seed; }


/* ---------- sorting ---------- */

static void swap_bytes(unsigned char *a, unsigned char *b, size_t n)
{
    while (n--)
    {
        unsigned char t = *a;
        *a++ = *b;
        *b++ = t;
    }
}

/* Heapsort: no recursion, no extra memory. */
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    unsigned char *b = base;

    if (n < 2)
        return;
    for (size_t start = n / 2; start-- > 0;)
    {
        size_t root = start;
        while (root * 2 + 1 < n)
        {
            size_t child = root * 2 + 1;
            if (child + 1 < n && cmp(b + child * size, b + (child + 1) * size) < 0)
                child++;
            if (cmp(b + root * size, b + child * size) >= 0)
                break;
            swap_bytes(b + root * size, b + child * size, size);
            root = child;
        }
    }
    for (size_t last = n - 1; last > 0; last--)
    {
        swap_bytes(b, b + last * size, size);
        size_t root = 0;
        while (root * 2 + 1 < last)
        {
            size_t child = root * 2 + 1;
            if (child + 1 < last && cmp(b + child * size, b + (child + 1) * size) < 0)
                child++;
            if (cmp(b + root * size, b + child * size) >= 0)
                break;
            swap_bytes(b + root * size, b + child * size, size);
            root = child;
        }
    }
}

void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    const unsigned char *b = base;
    size_t lo = 0, hi = n;

    while (lo < hi)
    {
        size_t mid = (lo + hi) / 2;
        int c = cmp(key, b + mid * size);
        if (c == 0)
            return (void *)(b + mid * size);
        if (c < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return 0;
}


/* ---------- printf ---------- */

struct out
{
    char *buf;
    size_t size, len;
};

static void put(struct out *o, char c)
{
    if (o->len + 1 < o->size)
        o->buf[o->len] = c;
    o->len++;
}

static void put_number(struct out *o, unsigned long long v, int base, int upper, int neg,
                       int width, int zero, int left, int precision, int plus)
{
    char tmp[24];
    int n = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";

    if (v == 0 && precision != 0)
        tmp[n++] = '0';
    while (v)
    {
        tmp[n++] = digits[v % (unsigned)base];
        v /= (unsigned)base;
    }
    while (n < precision && n < 23)
        tmp[n++] = '0';
    int sign = neg || plus;
    int pad = width - n - sign;

    if (!left && !zero)
        while (pad-- > 0)
            put(o, ' ');
    if (neg)
        put(o, '-');
    else if (plus)
        put(o, '+');
    if (!left && zero)
        while (pad-- > 0)
            put(o, '0');
    while (n)
        put(o, tmp[--n]);
    if (left)
        while (pad-- > 0)
            put(o, ' ');
}

/* Floating point for %f %e %g: plain, not exact to the last digit. */
static void put_double(struct out *o, double d, char kind, int precision, int width, int left)
{
    char tmp[64];
    int n = 0;

    if (precision < 0)
        precision = 6;
    if (precision > 17)
        precision = 17;
    if (d != d)
    {
        tmp[n++] = 'n'; tmp[n++] = 'a'; tmp[n++] = 'n';
    }
    else
    {
        if (d < 0)
        {
            tmp[n++] = '-';
            d = -d;
        }
        if (d > 1e300 * 1e10)
        {
            tmp[n++] = 'i'; tmp[n++] = 'n'; tmp[n++] = 'f';
        }
        else
        {
            int exp10 = 0;
            if (kind == 'e' || (kind == 'g' && d != 0 && (d >= 1e15 || d < 1e-4)))
            {
                while (d >= 10) { d /= 10; exp10++; }
                while (d != 0 && d < 1) { d *= 10; exp10--; }
                kind = 'e';
            }
            double r = 0.5;
            for (int i = 0; i < precision; i++)
                r /= 10;
            d += r;
            unsigned long long whole = (unsigned long long)d;
            double frac = d - (double)whole;
            char w[24];
            int wn = 0;
            do { w[wn++] = (char)('0' + whole % 10); whole /= 10; } while (whole && wn < 20);
            while (wn)
                tmp[n++] = w[--wn];
            if (precision > 0)
            {
                int start = n;
                tmp[n++] = '.';
                for (int i = 0; i < precision && n < 50; i++)
                {
                    frac *= 10;
                    int digit = (int)frac;
                    tmp[n++] = (char)('0' + digit);
                    frac -= digit;
                }
                if (kind == 'g')
                {
                    while (n > start + 1 && tmp[n - 1] == '0')
                        n--;
                    if (n == start + 1)
                        n = start;
                }
            }
            if (kind == 'e')
            {
                tmp[n++] = 'e';
                tmp[n++] = exp10 < 0 ? '-' : '+';
                if (exp10 < 0) exp10 = -exp10;
                if (exp10 >= 100) tmp[n++] = (char)('0' + exp10 / 100);
                tmp[n++] = (char)('0' + exp10 / 10 % 10);
                tmp[n++] = (char)('0' + exp10 % 10);
            }
        }
    }
    int pad = width - n;
    if (!left)
        while (pad-- > 0)
            put(o, ' ');
    for (int i = 0; i < n; i++)
        put(o, tmp[i]);
    if (left)
        while (pad-- > 0)
            put(o, ' ');
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct out o = { buf, size, 0 };

    for (const char *p = fmt; *p; p++)
    {
        if (*p != '%')
        {
            put(&o, *p);
            continue;
        }
        p++;

        int left = 0, zero = 0, plus = 0, width = 0, precision = -1, longs = 0;
        for (;; p++)
        {
            if (*p == '-') left = 1;
            else if (*p == '0') zero = 1;
            else if (*p == '+') plus = 1;
            else if (*p == ' ' || *p == '#') ;
            else break;
        }
        if (*p == '*')
        {
            width = va_arg(ap, int);
            p++;
        }
        else
            while (isdigit((unsigned char)*p))
                width = width * 10 + (*p++ - '0');
        if (*p == '.')
        {
            p++;
            precision = 0;
            if (*p == '*')
            {
                precision = va_arg(ap, int);
                p++;
            }
            else
                while (isdigit((unsigned char)*p))
                    precision = precision * 10 + (*p++ - '0');
        }
        while (*p == 'l' || *p == 'h' || *p == 'z' || *p == 'j' || *p == 't' || *p == 'L')
        {
            if (*p == 'l' || *p == 'j')
                longs++;
            p++;
        }

        switch (*p)
        {
        case 'd':
        case 'i':
        {
            long long v = longs >= 2 ? va_arg(ap, long long) : (long long)va_arg(ap, int);
            put_number(&o, v < 0 ? -(unsigned long long)v : (unsigned long long)v, 10, 0, v < 0,
                       width, zero, left, precision, plus);
            break;
        }
        case 'u':
        case 'x':
        case 'X':
        case 'o':
        {
            unsigned long long v = longs >= 2 ? va_arg(ap, unsigned long long) : (unsigned long long)va_arg(ap, unsigned int);
            put_number(&o, v, *p == 'o' ? 8 : *p == 'u' ? 10 : 16, *p == 'X', 0, width, zero, left, precision, 0);
            break;
        }
        case 'p':
            put(&o, '0');
            put(&o, 'x');
            put_number(&o, (unsigned int)va_arg(ap, void *), 16, 0, 0, 8, 1, 0, -1, 0);
            break;
        case 'c':
            put(&o, (char)va_arg(ap, int));
            break;
        case 's':
        {
            const char *s = va_arg(ap, const char *);
            if (!s)
                s = "(null)";
            int n = (int)strlen(s);
            if (precision >= 0 && n > precision)
                n = precision;
            int pad = width - n;
            if (!left)
                while (pad-- > 0)
                    put(&o, ' ');
            for (int i = 0; i < n; i++)
                put(&o, s[i]);
            if (left)
                while (pad-- > 0)
                    put(&o, ' ');
            break;
        }
        case 'f':
        case 'F':
        case 'e':
        case 'E':
        case 'g':
        case 'G':
            put_double(&o, va_arg(ap, double), (char)tolower((unsigned char)*p), precision, width, left);
            break;
        case '%':
            put(&o, '%');
            break;
        case 0:
            p--;
            break;
        default:
            put(&o, '%');
            put(&o, *p);
        }
    }

    if (size)
        buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}

int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int sprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, 0x7FFFFFFF, fmt, ap);
    va_end(ap);
    return n;
}

/* Output: to whatever the app set up (the Web console), else nowhere. */
struct _FILE { int fd; };
static struct _FILE files[3] = { { 0 }, { 1 }, { 2 } };
FILE *stdin = &files[0], *stdout = &files[1], *stderr = &files[2];
void (*stdio_sink)(const char *s, int length);

static void emit(const char *s, int n)
{
    if (stdio_sink && n > 0)
        stdio_sink(s, n);
}

int vfprintf(FILE *f, const char *fmt, va_list ap)
{
    char buf[512];
    (void)f;
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    emit(buf, n < (int)sizeof(buf) ? n : (int)sizeof(buf) - 1);
    return n;
}

int vprintf(const char *fmt, va_list ap) { return vfprintf(stdout, fmt, ap); }

int printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return n;
}

int fprintf(FILE *f, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(f, fmt, ap);
    va_end(ap);
    return n;
}

int fputs(const char *s, FILE *f) { (void)f; emit(s, (int)strlen(s)); return 0; }
int puts(const char *s) { emit(s, (int)strlen(s)); emit("\n", 1); return 0; }
int fputc(int c, FILE *f) { char ch = (char)c; (void)f; emit(&ch, 1); return c; }
int putc(int c, FILE *f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, stdout); }
size_t fwrite(const void *p, size_t size, size_t n, FILE *f) { (void)f; emit(p, (int)(size * n)); return n; }
int fflush(FILE *f) { (void)f; return 0; }


/* ---------- stopping ---------- */

void abort(void)
{
    emit("abort\n", 6);
    for (;;)
        sys(SYS_EXIT, 0, 0, 0);
}

void exit(int code)
{
    (void)code;
    for (;;)
        sys(SYS_EXIT, 0, 0, 0);
}

void __assert_fail(const char *expr, const char *file, int line)
{
    printf("assertion failed: %s (%s:%d)\n", expr, file, line);
    abort();
}


/* ---------- time ---------- */

static long long days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (long long)era * 146097 + doe - 719468;
}

time_t timegm(struct tm *tm)
{
    long long days = days_from_civil(tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
    return days * 86400 + tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec;
}

time_t mktime(struct tm *tm) { return timegm(tm); }

struct tm *gmtime_r(const time_t *t, struct tm *out)
{
    long long secs = *t, days = secs / 86400;
    long long rem = secs % 86400;

    if (rem < 0)
    {
        rem += 86400;
        days--;
    }
    out->tm_hour = (int)(rem / 3600);
    out->tm_min = (int)(rem / 60 % 60);
    out->tm_sec = (int)(rem % 60);
    out->tm_wday = (int)((days % 7 + 11) % 7);      /* 1970-01-01 was a Thursday */

    long long z = days + 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097;
    long long doe = z - era * 146097;
    long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = yoe + era * 400;
    long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long long mp = (5 * doy + 2) / 153;
    int d = (int)(doy - (153 * mp + 2) / 5 + 1);
    int m = (int)(mp < 10 ? mp + 3 : mp - 9);

    y += m <= 2;
    out->tm_year = (int)(y - 1900);
    out->tm_mon = m - 1;
    out->tm_mday = d;
    out->tm_yday = (int)(days - days_from_civil((int)y, 1, 1));
    out->tm_isdst = 0;
    out->tm_gmtoff = 0;
    out->tm_zone = "UTC";
    return out;
}

/* MatrixOS keeps local time and doesn't know the zone: local = UTC. */
struct tm *localtime_r(const time_t *t, struct tm *out) { return gmtime_r(t, out); }

static struct tm shared_tm;
struct tm *gmtime(const time_t *t) { return gmtime_r(t, &shared_tm); }
struct tm *localtime(const time_t *t) { return gmtime_r(t, &shared_tm); }

/* Milliseconds since 1970: the clock's second, plus the timer for the rest. */
static long long now_ms(void)
{
    static long long base_ms = 0;
    static unsigned int base_ticks = 0;
    unsigned int t = (unsigned int)sys(SYS_TICKS, 0, 0, 0);

    if (!base_ms || t - base_ticks > 100 * 600)
    {
        struct app_time at;
        sys(SYS_TIME, (unsigned)&at, 0, 0);
        long long days = days_from_civil(at.year, at.month, at.day);
        base_ms = (days * 86400 + at.hour * 3600 + at.minute * 60 + at.second) * 1000LL;
        base_ticks = t;
    }
    return base_ms + (long long)(t - base_ticks) * 10;
}

time_t time(time_t *t)
{
    time_t v = now_ms() / 1000;
    if (t)
        *t = v;
    return v;
}

int gettimeofday(struct timeval *tv, void *tz)
{
    long long ms = now_ms();
    (void)tz;
    tv->tv_sec = ms / 1000;
    tv->tv_usec = (long)(ms % 1000) * 1000;
    return 0;
}

int clock_gettime(int clock, struct timespec *ts)
{
    long long ms = clock == CLOCK_MONOTONIC ? (long long)(unsigned int)sys(SYS_TICKS, 0, 0, 0) * 10 : now_ms();
    ts->tv_sec = ms / 1000;
    ts->tv_nsec = (long)(ms % 1000) * 1000000;
    return 0;
}

clock_t clock(void)
{
    return (clock_t)((unsigned int)sys(SYS_TICKS, 0, 0, 0) * 10);
}


/* ---------- setjmp / longjmp ---------- */

__asm__(
    ".globl setjmp\n"
    "setjmp:\n"
    "    movl 4(%esp), %eax\n"
    "    movl %ebx, 0(%eax)\n"
    "    movl %esi, 4(%eax)\n"
    "    movl %edi, 8(%eax)\n"
    "    movl %ebp, 12(%eax)\n"
    "    leal 4(%esp), %ecx\n"
    "    movl %ecx, 16(%eax)\n"
    "    movl (%esp), %ecx\n"
    "    movl %ecx, 20(%eax)\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    ".globl longjmp\n"
    "longjmp:\n"
    "    movl 4(%esp), %edx\n"
    "    movl 8(%esp), %eax\n"
    "    testl %eax, %eax\n"
    "    jnz 1f\n"
    "    incl %eax\n"
    "1:  movl 0(%edx), %ebx\n"
    "    movl 4(%edx), %esi\n"
    "    movl 8(%edx), %edi\n"
    "    movl 12(%edx), %ebp\n"
    "    movl 16(%edx), %esp\n"
    "    jmp *20(%edx)\n"
);

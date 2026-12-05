/*
 * MatrixOS minimal C runtime
 *
 * The compiler is allowed to turn loops and struct copies into calls
 * to memset/memcpy/memmove even in freestanding mode, so the kernel
 * must provide them itself.
 */

typedef unsigned int size_t;

void *memset(void *dest, int value, size_t count)
{
    unsigned char *d = dest;

    while (count--)
        *d++ = (unsigned char)value;

    return dest;
}

void *memcpy(void *dest, const void *src, size_t count)
{
    unsigned char *d = dest;
    const unsigned char *s = src;

    while (count--)
        *d++ = *s++;

    return dest;
}

void *memmove(void *dest, const void *src, size_t count)
{
    unsigned char *d = dest;
    const unsigned char *s = src;

    if (d < s)
    {
        while (count--)
            *d++ = *s++;
    }
    else
    {
        d += count;
        s += count;

        while (count--)
            *--d = *--s;
    }

    return dest;
}

int memcmp(const void *a, const void *b, size_t count)
{
    const unsigned char *x = a;
    const unsigned char *y = b;

    for (; count; count--, x++, y++)
    {
        if (*x != *y)
            return *x - *y;
    }

    return 0;
}


/*
 * 64-bit division helpers. The compiler calls these for "long long"
 * division on a 32-bit CPU; without a C library we provide them.
 */
unsigned long long __udivmoddi4(unsigned long long n, unsigned long long d,
                                unsigned long long *rem)
{
    unsigned long long q = 0, r = 0;

    if (d == 0)
    {
        if (rem)
            *rem = 0;
        return ~0ULL;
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

unsigned long long __udivdi3(unsigned long long n, unsigned long long d)
{
    return __udivmoddi4(n, d, 0);
}

unsigned long long __umoddi3(unsigned long long n, unsigned long long d)
{
    unsigned long long r;
    __udivmoddi4(n, d, &r);
    return r;
}

long long __divdi3(long long n, long long d)
{
    int negative = (n < 0) != (d < 0);
    unsigned long long q = __udivmoddi4(n < 0 ? -(unsigned long long)n : (unsigned long long)n,
                                        d < 0 ? -(unsigned long long)d : (unsigned long long)d, 0);
    return negative ? -(long long)q : (long long)q;
}

long long __moddi3(long long n, long long d)
{
    unsigned long long r;
    __udivmoddi4(n < 0 ? -(unsigned long long)n : (unsigned long long)n,
                 d < 0 ? -(unsigned long long)d : (unsigned long long)d, &r);
    return n < 0 ? -(long long)r : (long long)r;
}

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

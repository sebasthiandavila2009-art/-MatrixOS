/*
 * MP3 decoding for apps: minimp3 (lieff/minimp3, CC0 public domain; see
 * apps/lib/minimp3/LICENSE), built for MatrixOS. It uses floating point,
 * so this file is compiled with the x87 maths unit on (the kernel gives
 * each app its own maths registers).
 */
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#define MINIMP3_ONLY_MP3
#include "minimp3/minimp3.h"
#include "mp3.h"

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    while (n--)
        *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d < s)
        while (n--)
            *d++ = *s++;
    else
        while (n--)
            d[n] = s[n];
    return dst;
}

void *memset(void *dst, int value, size_t n)
{
    unsigned char *d = dst;
    while (n--)
        *d++ = (unsigned char)value;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

static mp3dec_t decoder;

void mp3_reset(void)
{
    mp3dec_init(&decoder);
}

int mp3_frame(const unsigned char *data, int length, short *pcm, int *frame_bytes, int *rate, int *channels)
{
    mp3dec_frame_info_t info;
    int samples = mp3dec_decode_frame(&decoder, data, length, pcm, &info);

    *frame_bytes = info.frame_bytes;
    *rate = info.hz;
    *channels = info.channels;
    return samples;
}

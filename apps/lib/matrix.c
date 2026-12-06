/* MatrixOS app SDK helpers - see matrix.h */
#include "../matrix.h"

void text_centered(int cx, int y, const char *s, u32 rgb, int font)
{
    text(cx - text_width(s, font) / 2, y, s, rgb, font);
}

void text_right(int right_x, int y, const char *s, u32 rgb, int font)
{
    text(right_x - text_width(s, font), y, s, rgb, font);
}

u32 mix(u32 a, u32 b, int t)
{
    u32 r = (((a >> 16) & 255) * (255 - t) + ((b >> 16) & 255) * t) / 255;
    u32 g = (((a >> 8) & 255) * (255 - t) + ((b >> 8) & 255) * t) / 255;
    u32 bl = ((a & 255) * (255 - t) + (b & 255) * t) / 255;
    return (r << 16) | (g << 8) | bl;
}

int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b)
    {
        a++;
        b++;
    }
    return *a == *b;
}

void str_number(char *out, int value)
{
    char tmp[12];
    int n = 0, i = 0;
    unsigned int v = value < 0 ? (unsigned int)-value : (unsigned int)value;

    do
    {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);

    if (value < 0)
        out[i++] = '-';
    while (n)
        out[i++] = tmp[--n];
    out[i] = 0;
}

void str_two(char *out, int value)
{
    out[0] = (char)('0' + value / 10 % 10);
    out[1] = (char)('0' + value % 10);
    out[2] = 0;
}

/* sin(0, 6, 12 ... 90 degrees) * 1000 */
static const short quarter[16] = {
    0, 105, 208, 309, 407, 500, 588, 669, 743, 809, 866, 914, 951, 978, 995, 1000
};

int sin1000(int step)
{
    step = ((step % 60) + 60) % 60;

    if (step <= 15) return quarter[step];
    if (step <= 30) return quarter[30 - step];
    if (step <= 45) return -quarter[step - 30];
    return -quarter[60 - step];
}

int cos1000(int step)
{
    return sin1000(step + 15);
}

int inside(int px, int py, int x, int y, int w, int h)
{
    return px >= x && py >= y && px < x + w && py < y + h;
}

void button(int x, int y, int w, int h, const char *label, u32 fill, u32 ink, int hover)
{
    round_rect(x, y, w, h, h / 2 < 12 ? h / 2 : 12, hover ? mix(fill, 0xFFFFFF, 30) : fill, 255);
    text_centered(x + w / 2, y + (h - font_height(FONT_UI_BOLD)) / 2, label, ink, FONT_UI_BOLD);
}

int str_len(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

void str_copy(char *dst, const char *src, int max)
{
    int i = 0;
    while (src[i] && i < max - 1)
    {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

void str_append(char *dst, const char *src, int max)
{
    int n = str_len(dst);
    str_copy(dst + n, src, max - n);
}

/* ---------- 128-bit maths ---------- */

struct u128 { u64 hi, lo; };

static struct u128 mul_64x64(u64 a, u64 b)
{
    u64 a_lo = (u32)a, a_hi = a >> 32;
    u64 b_lo = (u32)b, b_hi = b >> 32;
    u64 p0 = a_lo * b_lo;
    u64 p1 = a_lo * b_hi;
    u64 p2 = a_hi * b_lo;
    u64 p3 = a_hi * b_hi;
    u64 middle = (p0 >> 32) + (u32)p1 + (u32)p2;
    struct u128 r;

    r.lo = (middle << 32) | (u32)p0;
    r.hi = p3 + (p1 >> 32) + (p2 >> 32) + (middle >> 32);
    return r;
}

static struct u128 add_128(struct u128 a, u64 b)
{
    struct u128 r = { a.hi, a.lo + b };
    if (r.lo < a.lo)
        r.hi++;
    return r;
}

/* Long division, one bit at a time (slow but exact and tiny). */
static u64 div_128(struct u128 n, u64 d, int *overflow)
{
    struct u128 rem = { 0, 0 };
    u64 q = 0;

    if (d == 0 || n.hi >= d)
    {
        *overflow = 1;          /* quotient wouldn't fit in 64 bits */
        return 0;
    }

    for (int i = 127; i >= 0; i--)
    {
        u64 bit = i >= 64 ? (n.hi >> (i - 64)) & 1 : (n.lo >> i) & 1;

        rem.hi = (rem.hi << 1) | (rem.lo >> 63);
        rem.lo = (rem.lo << 1) | bit;

        if (rem.hi || rem.lo >= d)
        {
            rem.lo -= d;        /* rem < 2d fits after subtracting */
            rem.hi = 0;
            if (i < 64)
                q |= (u64)1 << i;
        }
    }

    return q;
}

u64 mul_div_u64(u64 a, u64 b, u64 d, int *overflow)
{
    struct u128 product = add_128(mul_64x64(a, b), d / 2);   /* round */

    return div_128(product, d, overflow);
}

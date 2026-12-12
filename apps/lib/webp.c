/*
 * MatrixOS app library: WebP pictures (included by image.c).
 *
 * Both kinds: lossless (VP8L) and lossy (VP8, with or without an ALPH
 * transparency chunk). Written from the WebP / VP8 specifications
 * (RFC 9649, RFC 6386). Animated WebP shows its first frame.
 */

#include "vp8tables.h"

/* ---------- lossless (VP8L) ---------- */

struct lbits
{
    const u8 *p, *end;
    u32 buf;
    int n, eos;
};

static u32 lread(struct lbits *b, int n)
{
    if (!n)
        return 0;
    while (b->n < n)
    {
        u32 c = 0;
        if (b->p < b->end)
            c = *b->p++;
        else
            b->eos++;
        b->buf |= c << b->n;
        b->n += 8;
    }
    u32 v = b->buf & ((1u << n) - 1);
    b->buf >>= n;
    b->n -= n;
    return v;
}

/* A prefix code: canonical, read a bit at a time (like deflate). */
struct lcode
{
    u16 count[16];
    u16 *sym;
    int single;             /* only one symbol: it takes no bits (-1 = a real code) */
};

static int lcode_build(struct lcode *h, const u8 *len, int n)
{
    u16 offs[16];
    int used = 0, last = 0;

    for (int i = 0; i < 16; i++)
        h->count[i] = 0;
    for (int i = 0; i < n; i++)
        if (len[i])
        {
            h->count[len[i]]++;
            used++;
            last = i;
        }
    h->sym = mem_alloc((u32)(used ? used : 1) * 2);
    if (!h->sym)
        return 0;
    h->single = -1;
    if (used == 0)
    {
        h->single = 0;
        return 1;
    }
    if (used == 1)
    {
        h->single = last;
        return 1;
    }

    /* Must be a complete code. */
    int left = 1;
    for (int i = 1; i < 16; i++)
    {
        left <<= 1;
        left -= h->count[i];
        if (left < 0)
            return 0;
    }
    if (left)
        return 0;

    offs[1] = 0;
    for (int i = 1; i < 15; i++)
        offs[i + 1] = (u16)(offs[i] + h->count[i]);
    for (int i = 0; i < n; i++)
        if (len[i])
            h->sym[offs[len[i]]++] = (u16)i;
    return 1;
}

static int lcode_read(struct lbits *b, const struct lcode *h)
{
    if (h->single >= 0)
        return h->single;
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++)
    {
        code |= (int)lread(b, 1);
        int count = h->count[len];
        if (code - count < first)
            return h->sym[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    b->eos++;
    return 0;
}

static int lcode_read_lengths(struct lbits *b, struct lcode *h, int alphabet)
{
    u32 mark = mem_mark();
    u8 *len = zalloc((u32)alphabet);
    if (!len)
        return 0;

    if (lread(b, 1))
    {
        /* Simple: one or two symbols. */
        int two = (int)lread(b, 1);
        int first = (int)lread(b, lread(b, 1) ? 8 : 1);
        if (first >= alphabet)
            return 0;
        len[first] = 1;
        if (two)
        {
            int second = (int)lread(b, 8);
            if (second >= alphabet)
                return 0;
            len[second] = 1;
        }
    }
    else
    {
        static const u8 order[19] = { 17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
        u8 cl[19];
        struct lcode clc;
        int n = 4 + (int)lread(b, 4);

        for (int i = 0; i < 19; i++)
            cl[i] = 0;
        for (int i = 0; i < n; i++)
            cl[order[i]] = (u8)lread(b, 3);
        if (!lcode_build(&clc, cl, 19))
            return 0;

        int max_symbol = alphabet;
        if (lread(b, 1))
        {
            int bits = 2 + 2 * (int)lread(b, 3);
            max_symbol = 2 + (int)lread(b, bits);
            if (max_symbol > alphabet)
                return 0;
        }

        int prev = 8, sym = 0;
        while (sym < alphabet)
        {
            if (max_symbol-- == 0)
                break;
            int c = lcode_read(b, &clc);
            if (c < 16)
            {
                len[sym++] = (u8)c;
                if (c)
                    prev = c;
            }
            else
            {
                int rep, val = 0;
                if (c == 16) { rep = 3 + (int)lread(b, 2); val = prev; }
                else if (c == 17) rep = 3 + (int)lread(b, 3);
                else rep = 11 + (int)lread(b, 7);
                if (sym + rep > alphabet)
                    return 0;
                while (rep--)
                    len[sym++] = (u8)val;
            }
            if (b->eos > 8)
                return 0;
        }
    }

    /* Build above the lengths, then move the symbols down over them. */
    if (!lcode_build(h, len, alphabet))
        return 0;
    int used = 0;
    for (int i = 1; i < 16; i++)
        used += h->count[i];
    if (h->single >= 0)
        used = 1;
    u16 *to = (u16 *)mark;
    for (int i = 0; i < used; i++)
        to[i] = h->sym[i];
    h->sym = to;
    mem_release(mark + ((u32)used * 2 + 15) / 16 * 16);
    return 1;
}

static int lprefix(struct lbits *b, int prefix)
{
    if (prefix < 4)
        return prefix + 1;
    int extra = (prefix - 2) >> 1;
    int offset = (2 + (prefix & 1)) << extra;
    return offset + (int)lread(b, extra) + 1;
}

/* One image of ARGB pixels: the main picture (level0) or a small helper image. */
static int lstream(struct lbits *b, int w, int h, int level0, u32 *out)
{
    int cache_bits = 0;
    if (lread(b, 1))
    {
        cache_bits = (int)lread(b, 4);
        if (cache_bits < 1 || cache_bits > 11)
            return 0;
    }

    int meta_bits = 0, mw = 0, groups = 1;
    u32 *meta = 0;
    if (level0 && lread(b, 1))
    {
        meta_bits = (int)lread(b, 3) + 2;
        mw = (w + (1 << meta_bits) - 1) >> meta_bits;
        int mh = (h + (1 << meta_bits) - 1) >> meta_bits;
        meta = mem_alloc((u32)mw * (u32)mh * 4);
        if (!meta || !lstream(b, mw, mh, 0, meta))
            return 0;
        for (int i = 0; i < mw * mh; i++)
        {
            int g = (int)((meta[i] >> 8) & 0xFFFF);
            if (g + 1 > groups)
                groups = g + 1;
        }
    }

    int cache_size = cache_bits ? 1 << cache_bits : 0;
    struct lcode *codes = mem_alloc((u32)groups * 5 * sizeof(struct lcode));
    if (!codes)
        return 0;
    for (int g = 0; g < groups; g++)
    {
        static const int sizes[5] = { 256 + 24, 256, 256, 256, 40 };
        for (int k = 0; k < 5; k++)
            if (!lcode_read_lengths(b, &codes[g * 5 + k], sizes[k] + (k == 0 ? cache_size : 0)))
                return 0;
        if (b->eos > 8)
            return 0;
    }

    u32 *cache = cache_size ? zalloc((u32)cache_size * 4) : 0;
    if (cache_size && !cache)
        return 0;

    int total = w * h, pos = 0, x = 0, y = 0;
    const struct lcode *gc = codes;
    #define CACHE_ADD(px) do { if (cache) cache[(0x1e35a7bdu * (px)) >> (32 - cache_bits)] = (px); } while (0)

    while (pos < total)
    {
        if (meta && !(x & ((1 << meta_bits) - 1)))
            gc = &codes[((meta[(y >> meta_bits) * mw + (x >> meta_bits)] >> 8) & 0xFFFF) * 5];

        int s = lcode_read(b, &gc[0]);
        if (s < 256)
        {
            int r = lcode_read(b, &gc[1]);
            int bl = lcode_read(b, &gc[2]);
            int a = lcode_read(b, &gc[3]);
            u32 px = ((u32)a << 24) | ((u32)r << 16) | ((u32)s << 8) | (u32)bl;
            out[pos++] = px;
            CACHE_ADD(px);
            if (++x == w) { x = 0; y++; }
        }
        else if (s < 256 + 24)
        {
            int length = lprefix(b, s - 256);
            int dsym = lcode_read(b, &gc[4]);
            int code = lprefix(b, dsym);
            int dist;
            if (code > 120)
                dist = code - 120;
            else
            {
                int c = vp8l_code_to_plane[code - 1];
                dist = (c >> 4) * w + 8 - (c & 15);
                if (dist < 1)
                    dist = 1;
            }
            if (dist > pos || pos + length > total)
                return 0;
            for (int i = 0; i < length; i++)
            {
                u32 px = out[pos - dist];
                out[pos++] = px;
                CACHE_ADD(px);
                if (++x == w)
                {
                    x = 0;
                    y++;
                }
            }
            if (meta)
                gc = &codes[((meta[(y >> meta_bits) * mw + (x >> meta_bits)] >> 8) & 0xFFFF) * 5];
        }
        else
        {
            int k = s - 280;
            if (!cache || k >= cache_size)
                return 0;
            u32 px = cache[k];
            out[pos++] = px;
            if (++x == w) { x = 0; y++; }
        }
        if (b->eos > 8)
            return 0;
    }
    #undef CACHE_ADD
    return 1;
}

static u32 avg2(u32 a, u32 b)
{
    return (((a ^ b) & 0xFEFEFEFEu) >> 1) + (a & b);
}

static int clampb(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

static u32 lpredict(int mode, u32 L, u32 T, u32 TR, u32 TL)
{
    switch (mode)
    {
    case 0: return 0xFF000000u;
    case 1: return L;
    case 2: return T;
    case 3: return TR;
    case 4: return TL;
    case 5: return avg2(avg2(L, TR), T);
    case 6: return avg2(L, TL);
    case 7: return avg2(L, T);
    case 8: return avg2(TL, T);
    case 9: return avg2(T, TR);
    case 10: return avg2(avg2(L, TL), avg2(T, TR));
    case 11:
    {
        int pl = 0, pt = 0;
        for (int sh = 0; sh < 32; sh += 8)
        {
            int l = (int)(L >> sh) & 255, t = (int)(T >> sh) & 255, tl = (int)(TL >> sh) & 255;
            pl += t > tl ? t - tl : tl - t;     /* |p - L| where p = L + T - TL */
            pt += l > tl ? l - tl : tl - l;
        }
        return pl < pt ? L : T;
    }
    case 12:
    {
        u32 r = 0;
        for (int sh = 0; sh < 32; sh += 8)
            r |= (u32)clampb((int)((L >> sh) & 255) + (int)((T >> sh) & 255) - (int)((TL >> sh) & 255)) << sh;
        return r;
    }
    case 13:
    {
        u32 a = avg2(L, T), r = 0;
        for (int sh = 0; sh < 32; sh += 8)
        {
            int av = (int)(a >> sh) & 255, tl = (int)(TL >> sh) & 255;
            r |= (u32)clampb(av + (av - tl) / 2) << sh;
        }
        return r;
    }
    }
    return 0xFF000000u;
}

static u32 add_px(u32 a, u32 b)
{
    return (((a & 0xFF00FF00u) + (b & 0xFF00FF00u)) & 0xFF00FF00u) |
           (((a & 0x00FF00FFu) + (b & 0x00FF00FFu)) & 0x00FF00FFu);
}

static int ctdelta(int t, int c)
{
    return ((int)(signed char)t * (int)(signed char)c) >> 5;
}

struct ltransform
{
    int type, bits, w;      /* w: the picture's width when this was read */
    u32 *data;              /* helper image, or the colour table (256 entries) */
};

/* A lossless image stream from its transforms on (no 5-byte header): ARGB into out (w x h). */
static int vp8l_body(struct lbits *b, int w, int h, u32 *out)
{
    struct ltransform t[4];
    int nt = 0, cw = w, seen = 0;

    while (lread(b, 1))
    {
        int type = (int)lread(b, 2);
        if (nt >= 4 || (seen & (1 << type)))
            return 0;
        seen |= 1 << type;
        struct ltransform *tr = &t[nt++];
        tr->type = type;
        tr->w = cw;
        tr->data = 0;
        tr->bits = 0;
        if (type == 0 || type == 1)
        {
            tr->bits = (int)lread(b, 3) + 2;
            int bw = (cw + (1 << tr->bits) - 1) >> tr->bits, bh = (h + (1 << tr->bits) - 1) >> tr->bits;
            tr->data = mem_alloc((u32)bw * (u32)bh * 4);
            if (!tr->data || !lstream(b, bw, bh, 0, tr->data))
                return 0;
        }
        else if (type == 3)
        {
            int size = (int)lread(b, 8) + 1;
            tr->data = zalloc(256 * 4);
            if (!tr->data || !lstream(b, size, 1, 0, tr->data))
                return 0;
            for (int i = 1; i < size; i++)
                tr->data[i] = add_px(tr->data[i], tr->data[i - 1]);
            tr->bits = size <= 2 ? 3 : size <= 4 ? 2 : size <= 16 ? 1 : 0;
            cw = (cw + (1 << tr->bits) - 1) >> tr->bits;
        }
        if (b->eos > 8)
            return 0;
    }

    if (!lstream(b, cw, h, 1, out))
        return 0;

    for (int k = nt - 1; k >= 0; k--)
    {
        struct ltransform *tr = &t[k];
        int tw = tr->w;
        if (tr->type == 0)
        {
            int bw = (tw + (1 << tr->bits) - 1) >> tr->bits;
            for (int y = 0; y < h; y++)
                for (int x = 0; x < tw; x++)
                {
                    u32 *p = &out[y * tw + x];
                    u32 pred;
                    if (y == 0)
                        pred = x == 0 ? 0xFF000000u : p[-1];
                    else if (x == 0)
                        pred = p[-tw];
                    else
                    {
                        int mode = (int)(tr->data[(y >> tr->bits) * bw + (x >> tr->bits)] >> 8) & 15;
                        pred = lpredict(mode, p[-1], p[-tw], p[-tw + 1], p[-tw - 1]);
                    }
                    *p = add_px(*p, pred);
                }
        }
        else if (tr->type == 1)
        {
            int bw = (tw + (1 << tr->bits) - 1) >> tr->bits;
            for (int y = 0; y < h; y++)
                for (int x = 0; x < tw; x++)
                {
                    u32 m = tr->data[(y >> tr->bits) * bw + (x >> tr->bits)];
                    int g2r = (int)(m & 255), g2b = (int)((m >> 8) & 255), r2b = (int)((m >> 16) & 255);
                    u32 *p = &out[y * tw + x];
                    int a = (int)(*p >> 24), r = (int)((*p >> 16) & 255), g = (int)((*p >> 8) & 255), bl = (int)(*p & 255);
                    r = (r + ctdelta(g2r, g)) & 255;
                    bl = (bl + ctdelta(g2b, g) + ctdelta(r2b, r)) & 255;
                    *p = ((u32)a << 24) | ((u32)r << 16) | ((u32)g << 8) | (u32)bl;
                }
        }
        else if (tr->type == 2)
        {
            for (int i = 0; i < tw * h; i++)
            {
                u32 g = (out[i] >> 8) & 255;
                out[i] = (out[i] & 0xFF00FF00u) | ((((out[i] >> 16) + g) & 255) << 16) | (((out[i] & 255) + g) & 255);
            }
        }
        else
        {
            /* Colour indexing: expand the packed rows (from the bottom, in place). */
            int pw = (tw + (1 << tr->bits) - 1) >> tr->bits;
            int per = 1 << tr->bits, bpp = 8 >> tr->bits, mask = (1 << bpp) - 1;
            for (int y = h - 1; y >= 0; y--)
                for (int x = tw - 1; x >= 0; x--)
                {
                    u32 packed = out[y * pw + (x >> tr->bits)];
                    int idx = (int)((packed >> 8) >> ((x & (per - 1)) * bpp)) & mask;
                    out[y * tw + x] = tr->data[idx];
                }
        }
    }
    return 1;
}

/* ---------- lossy (VP8) ---------- */

struct bdec
{
    const u8 *p, *end;
    u32 value;
    int range, bits;
};

static void bdec_init(struct bdec *d, const u8 *p, u32 n)
{
    d->p = p;
    d->end = p + n;
    d->value = 0;
    for (int i = 0; i < 2; i++)
        d->value = (d->value << 8) | (d->p < d->end ? *d->p++ : 0);
    d->range = 255;
    d->bits = 0;
}

static int bget(struct bdec *d, int prob)
{
    u32 split = 1 + (((u32)(d->range - 1) * (u32)prob) >> 8);
    u32 big = split << 8;
    int bit;
    if (d->value >= big)
    {
        bit = 1;
        d->range -= (int)split;
        d->value -= big;
    }
    else
    {
        bit = 0;
        d->range = (int)split;
    }
    while (d->range < 128)
    {
        d->value <<= 1;
        d->range <<= 1;
        if (++d->bits == 8)
        {
            d->bits = 0;
            d->value |= d->p < d->end ? *d->p++ : 0;
        }
    }
    return bit;
}

static int blit(struct bdec *d, int n)
{
    int v = 0;
    while (n--)
        v = (v << 1) | bget(d, 128);
    return v;
}

static int bsigned(struct bdec *d, int n)
{
    int v = blit(d, n);
    return bget(d, 128) ? -v : v;
}

static int bopt_signed(struct bdec *d, int n)
{
    return bget(d, 128) ? bsigned(d, n) : 0;
}

static const u8 vp8_bands[17] = { 0, 1, 2, 3, 6, 4, 5, 6, 6, 6, 6, 6, 6, 6, 6, 7, 0 };
static const u8 vp8_zigzag[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };
static const u8 cat3[] = { 173, 148, 140, 0 }, cat4[] = { 176, 155, 140, 135, 0 };
static const u8 cat5[] = { 180, 157, 141, 134, 130, 0 };
static const u8 cat6[] = { 254, 254, 243, 230, 196, 177, 153, 140, 133, 130, 129, 0 };
static const u8 *const cats[4] = { cat3, cat4, cat5, cat6 };

/* Coefficients of one 4x4 block. Returns where they ended (0 = none). */
static int vp8_coeffs(struct bdec *d, const u8 *probs /* [8][3][11] */, int ctx, const int *dq, int n, short *out)
{
    const u8 *p = probs + (vp8_bands[n] * 3 + ctx) * 11;
    for (; n < 16; n++)
    {
        if (!bget(d, p[0]))
            return n;
        while (!bget(d, p[1]))
        {
            if (++n == 16)
                return 16;
            p = probs + (vp8_bands[n] * 3 + 0) * 11;
        }
        const u8 *pn = probs + vp8_bands[n + 1] * 3 * 11;
        int v;
        if (!bget(d, p[2]))
        {
            v = 1;
            p = pn + 11;
        }
        else
        {
            if (!bget(d, p[3]))
            {
                if (!bget(d, p[4]))
                    v = 2;
                else
                    v = 3 + bget(d, p[5]);
            }
            else if (!bget(d, p[6]))
            {
                if (!bget(d, p[7]))
                    v = 5 + bget(d, 159);
                else
                {
                    v = 7 + 2 * bget(d, 165);
                    v += bget(d, 145);
                }
            }
            else
            {
                int b1 = bget(d, p[8]);
                int b0 = bget(d, p[9 + b1]);
                int cat = 2 * b1 + b0;
                v = 0;
                for (const u8 *t = cats[cat]; *t; t++)
                    v += v + bget(d, *t);
                v += 3 + (8 << cat);
            }
            p = pn + 22;
        }
        if (bget(d, 128))
            v = -v;
        out[vp8_zigzag[n]] = (short)(v * dq[n > 0]);
    }
    return 16;
}

#define MUL1(a) ((((a) * 20091) >> 16) + (a))
#define MUL2(a) (((a) * 35468) >> 16)

static u8 clip255(int v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }

static void vp8_idct_add(const short *in, u8 *dst, int stride)
{
    int tmp[16];
    for (int i = 0; i < 4; i++)
    {
        int a = in[i] + in[8 + i];
        int b = in[i] - in[8 + i];
        int c = MUL2(in[4 + i]) - MUL1(in[12 + i]);
        int d = MUL1(in[4 + i]) + MUL2(in[12 + i]);
        tmp[i * 4 + 0] = a + d;
        tmp[i * 4 + 1] = b + c;
        tmp[i * 4 + 2] = b - c;
        tmp[i * 4 + 3] = a - d;
    }
    for (int i = 0; i < 4; i++)
    {
        int dc = tmp[i] + 4;
        int a = dc + tmp[8 + i];
        int b = dc - tmp[8 + i];
        int c = MUL2(tmp[4 + i]) - MUL1(tmp[12 + i]);
        int d = MUL1(tmp[4 + i]) + MUL2(tmp[12 + i]);
        u8 *row = dst + i * stride;
        row[0] = clip255(row[0] + ((a + d) >> 3));
        row[1] = clip255(row[1] + ((b + c) >> 3));
        row[2] = clip255(row[2] + ((b - c) >> 3));
        row[3] = clip255(row[3] + ((a - d) >> 3));
    }
}

static void vp8_iwht(const short *in, short *out /* 16 blocks x 16 */)
{
    int tmp[16];
    for (int i = 0; i < 4; i++)
    {
        int a0 = in[i] + in[12 + i];
        int a1 = in[4 + i] + in[8 + i];
        int a2 = in[4 + i] - in[8 + i];
        int a3 = in[i] - in[12 + i];
        tmp[i] = a0 + a1;
        tmp[8 + i] = a0 - a1;
        tmp[4 + i] = a3 + a2;
        tmp[12 + i] = a3 - a2;
    }
    for (int i = 0; i < 4; i++)
    {
        int dc = tmp[i * 4] + 3;
        int a0 = dc + tmp[i * 4 + 3];
        int a1 = tmp[i * 4 + 1] + tmp[i * 4 + 2];
        int a2 = tmp[i * 4 + 1] - tmp[i * 4 + 2];
        int a3 = dc - tmp[i * 4 + 3];
        out[(i * 4 + 0) * 16] = (short)((a0 + a1) >> 3);
        out[(i * 4 + 1) * 16] = (short)((a3 + a2) >> 3);
        out[(i * 4 + 2) * 16] = (short)((a0 - a1) >> 3);
        out[(i * 4 + 3) * 16] = (short)((a3 - a2) >> 3);
    }
}

#define AVG3(a, b, c) ((u8)(((a) + 2 * (b) + (c) + 2) >> 2))
#define AVG2(a, b) ((u8)(((a) + (b) + 1) >> 1))

/* 4x4 prediction. top[-1] is the corner, top[0..7] above (and above-right), left[0..3]. */
static void vp8_pred4(int mode, u8 *dst, int stride, const u8 *top, const u8 *left)
{
    int X = top[-1], A = top[0], B = top[1], C = top[2], D = top[3], E = top[4], F = top[5], G = top[6], H = top[7];
    int I = left[0], J = left[1], K = left[2], L = left[3];
    #define P(x, y) dst[(y) * stride + (x)]
    switch (mode)
    {
    case 0:
    {
        int dc = 4;
        for (int i = 0; i < 4; i++) dc += top[i] + left[i];
        dc >>= 3;
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) P(x, y) = (u8)dc;
        break;
    }
    case 1:
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) P(x, y) = clip255(left[y] + top[x] - X);
        break;
    case 2:
    {
        u8 v[4] = { AVG3(X, A, B), AVG3(A, B, C), AVG3(B, C, D), AVG3(C, D, E) };
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) P(x, y) = v[x];
        break;
    }
    case 3:
    {
        u8 v[4] = { AVG3(X, I, J), AVG3(I, J, K), AVG3(J, K, L), AVG3(K, L, L) };
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) P(x, y) = v[y];
        break;
    }
    case 4:     /* down-right */
        P(0, 3) = AVG3(J, K, L);
        P(1, 3) = P(0, 2) = AVG3(I, J, K);
        P(2, 3) = P(1, 2) = P(0, 1) = AVG3(X, I, J);
        P(3, 3) = P(2, 2) = P(1, 1) = P(0, 0) = AVG3(A, X, I);
        P(3, 2) = P(2, 1) = P(1, 0) = AVG3(B, A, X);
        P(3, 1) = P(2, 0) = AVG3(C, B, A);
        P(3, 0) = AVG3(D, C, B);
        break;
    case 5:     /* vertical-right */
        P(0, 0) = P(1, 2) = AVG2(X, A);
        P(1, 0) = P(2, 2) = AVG2(A, B);
        P(2, 0) = P(3, 2) = AVG2(B, C);
        P(3, 0) = AVG2(C, D);
        P(0, 3) = AVG3(K, J, I);
        P(0, 2) = AVG3(J, I, X);
        P(0, 1) = P(1, 3) = AVG3(I, X, A);
        P(1, 1) = P(2, 3) = AVG3(X, A, B);
        P(2, 1) = P(3, 3) = AVG3(A, B, C);
        P(3, 1) = AVG3(B, C, D);
        break;
    case 6:     /* down-left */
        P(0, 0) = AVG3(A, B, C);
        P(1, 0) = P(0, 1) = AVG3(B, C, D);
        P(2, 0) = P(1, 1) = P(0, 2) = AVG3(C, D, E);
        P(3, 0) = P(2, 1) = P(1, 2) = P(0, 3) = AVG3(D, E, F);
        P(3, 1) = P(2, 2) = P(1, 3) = AVG3(E, F, G);
        P(3, 2) = P(2, 3) = AVG3(F, G, H);
        P(3, 3) = AVG3(G, H, H);
        break;
    case 7:     /* vertical-left */
        P(0, 0) = AVG2(A, B);
        P(1, 0) = P(0, 2) = AVG2(B, C);
        P(2, 0) = P(1, 2) = AVG2(C, D);
        P(3, 0) = P(2, 2) = AVG2(D, E);
        P(0, 1) = AVG3(A, B, C);
        P(1, 1) = P(0, 3) = AVG3(B, C, D);
        P(2, 1) = P(1, 3) = AVG3(C, D, E);
        P(3, 1) = P(2, 3) = AVG3(D, E, F);
        P(3, 2) = AVG3(E, F, G);
        P(3, 3) = AVG3(F, G, H);
        break;
    case 8:     /* horizontal-down */
        P(0, 0) = P(2, 1) = AVG2(I, X);
        P(0, 1) = P(2, 2) = AVG2(J, I);
        P(0, 2) = P(2, 3) = AVG2(K, J);
        P(0, 3) = AVG2(L, K);
        P(3, 0) = AVG3(A, B, C);
        P(2, 0) = AVG3(X, A, B);
        P(1, 0) = P(3, 1) = AVG3(I, X, A);
        P(1, 1) = P(3, 2) = AVG3(J, I, X);
        P(1, 2) = P(3, 3) = AVG3(K, J, I);
        P(1, 3) = AVG3(L, K, J);
        break;
    default:    /* 9: horizontal-up */
        P(0, 0) = AVG2(I, J);
        P(2, 0) = P(0, 1) = AVG2(J, K);
        P(2, 1) = P(0, 2) = AVG2(K, L);
        P(1, 0) = AVG3(I, J, K);
        P(3, 0) = P(1, 1) = AVG3(J, K, L);
        P(3, 1) = P(1, 2) = AVG3(K, L, L);
        P(3, 2) = P(2, 2) = P(0, 3) = P(1, 3) = P(2, 3) = P(3, 3) = (u8)L;
        break;
    }
    #undef P
}

/* 16x16 / 8x8 prediction (modes: 0 DC, 1 TM, 2 V, 3 H). */
static void vp8_pred_big(int mode, u8 *dst, int stride, int size, const u8 *top, const u8 *left,
                         int has_top, int has_left)
{
    int shift = size == 16 ? 4 : 3;
    if (mode == 0)
    {
        int dc;
        if (has_top && has_left)
        {
            dc = size;
            for (int i = 0; i < size; i++) dc += top[i] + left[i];
            dc >>= shift + 1;
        }
        else if (has_top || has_left)
        {
            const u8 *e = has_top ? top : left;
            dc = size / 2;
            for (int i = 0; i < size; i++) dc += e[i];
            dc >>= shift;
        }
        else
            dc = 128;
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
                dst[y * stride + x] = (u8)dc;
    }
    else
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
                dst[y * stride + x] = mode == 2 ? top[x] : mode == 3 ? left[y] :
                                      clip255(left[y] + top[x] - top[-1]);
}

/* ---- loop filter ---- */

static int sclip1(int v) { return v < -128 ? -128 : v > 127 ? 127 : v; }
static int sclip2(int v) { return v < -16 ? -16 : v > 15 ? 15 : v; }
static int iabs(int v) { return v < 0 ? -v : v; }

static void lf_filter2(u8 *p, int s)
{
    int p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s];
    int a = 3 * (q0 - p0) + sclip1(p1 - q1);
    int a1 = sclip2((a + 4) >> 3), a2 = sclip2((a + 3) >> 3);
    p[-s] = clip255(p0 + a2);
    p[0] = clip255(q0 - a1);
}

static void lf_filter4(u8 *p, int s)
{
    int p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s];
    int a = 3 * (q0 - p0);
    int a1 = sclip2((a + 4) >> 3), a2 = sclip2((a + 3) >> 3), a3 = (a1 + 1) >> 1;
    p[-2 * s] = clip255(p1 + a3);
    p[-s] = clip255(p0 + a2);
    p[0] = clip255(q0 - a1);
    p[s] = clip255(q1 - a3);
}

static void lf_filter6(u8 *p, int s)
{
    int p2 = p[-3 * s], p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s], q2 = p[2 * s];
    int a = sclip1(3 * (q0 - p0) + sclip1(p1 - q1));
    int a1 = (27 * a + 63) >> 7, a2 = (18 * a + 63) >> 7, a3 = (9 * a + 63) >> 7;
    p[-3 * s] = clip255(p2 + a3);
    p[-2 * s] = clip255(p1 + a2);
    p[-s] = clip255(p0 + a1);
    p[0] = clip255(q0 - a1);
    p[s] = clip255(q1 - a2);
    p[2 * s] = clip255(q2 - a3);
}

static int lf_hev(const u8 *p, int s, int t)
{
    return iabs(p[-2 * s] - p[-s]) > t || iabs(p[s] - p[0]) > t;
}

static int lf_needs(const u8 *p, int s, int t)
{
    return 4 * iabs(p[-s] - p[0]) + iabs(p[-2 * s] - p[s]) <= t;
}

static int lf_needs2(const u8 *p, int s, int t, int it)
{
    int p3 = p[-4 * s], p2 = p[-3 * s], p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s], q2 = p[2 * s], q3 = p[3 * s];
    if (4 * iabs(p0 - q0) + iabs(p1 - q1) > t)
        return 0;
    return iabs(p3 - p2) <= it && iabs(p2 - p1) <= it && iabs(p1 - p0) <= it &&
           iabs(q3 - q2) <= it && iabs(q2 - q1) <= it && iabs(q1 - q0) <= it;
}

/* hs: across the edge, vs: along it. */
static void lf_loop(u8 *p, int hs, int vs, int size, int t, int it, int hev, int inner)
{
    int t2 = 2 * t + 1;
    while (size-- > 0)
    {
        if (lf_needs2(p, hs, t2, it))
        {
            if (lf_hev(p, hs, hev))
                lf_filter2(p, hs);
            else if (inner)
                lf_filter4(p, hs);
            else
                lf_filter6(p, hs);
        }
        p += vs;
    }
}

static void lf_simple(u8 *p, int hs, int vs, int t)
{
    int t2 = 2 * t + 1;
    for (int i = 0; i < 16; i++, p += vs)
        if (lf_needs(p, hs, t2))
            lf_filter2(p, hs);
}

struct vp8mb
{
    u8 limit, ilevel, hev, inner;
};

static int vp8_decode(const u8 *data, u32 length, const u8 *alpha, struct sink *s, int max_w, int max_h)
{
    if (length < 10)
        return 0;
    u32 tag = data[0] | data[1] << 8 | (u32)data[2] << 16;
    if (tag & 1)
        return 0;                           /* not a key frame */
    u32 part0 = tag >> 5;
    if (data[3] != 0x9D || data[4] != 0x01 || data[5] != 0x2A)
        return 0;
    int w = (data[6] | data[7] << 8) & 0x3FFF, h = (data[8] | data[9] << 8) & 0x3FFF;
    if (!w || !h || 10 + part0 > length)
        return 0;
    const u8 *p = data + 10;
    u32 left = length - 10;

    struct bdec br;
    bdec_init(&br, p, part0);
    blit(&br, 1);                           /* colour space */
    blit(&br, 1);                           /* clamping */

    int seg_on = blit(&br, 1), seg_map = 0, seg_abs = 0;
    int seg_q[4] = { 0, 0, 0, 0 }, seg_lf[4] = { 0, 0, 0, 0 };
    u8 seg_prob[3] = { 255, 255, 255 };
    if (seg_on)
    {
        seg_map = blit(&br, 1);
        if (blit(&br, 1))
        {
            seg_abs = blit(&br, 1);
            for (int i = 0; i < 4; i++) seg_q[i] = bopt_signed(&br, 7);
            for (int i = 0; i < 4; i++) seg_lf[i] = bopt_signed(&br, 6);
        }
        if (seg_map)
            for (int i = 0; i < 3; i++)
                seg_prob[i] = (u8)(blit(&br, 1) ? blit(&br, 8) : 255);
    }

    int simple = blit(&br, 1), level = blit(&br, 6), sharp = blit(&br, 3);
    int use_delta = blit(&br, 1), ref_delta0 = 0, mode_delta0 = 0;
    if (use_delta && blit(&br, 1))
    {
        for (int i = 0; i < 4; i++) { int v = bopt_signed(&br, 6); if (i == 0) ref_delta0 = v; }
        for (int i = 0; i < 4; i++) { int v = bopt_signed(&br, 6); if (i == 0) mode_delta0 = v; }
    }

    int nparts = 1 << blit(&br, 2);
    const u8 *pp = p + part0;
    u32 rest = left - part0;
    if (rest < (u32)(3 * (nparts - 1)))
        return 0;
    struct bdec parts[8];
    const u8 *sizes = pp;
    const u8 *pd = pp + 3 * (nparts - 1);
    u32 avail = rest - (u32)(3 * (nparts - 1));
    for (int i = 0; i < nparts; i++)
    {
        u32 sz = i < nparts - 1 ? (u32)(sizes[i * 3] | sizes[i * 3 + 1] << 8 | sizes[i * 3 + 2] << 16) : avail;
        if (sz > avail) sz = avail;
        bdec_init(&parts[i], pd, sz);
        pd += sz;
        avail -= sz;
    }

    int qi = blit(&br, 7);
    int dq_y1dc = bopt_signed(&br, 4), dq_y2dc = bopt_signed(&br, 4), dq_y2ac = bopt_signed(&br, 4);
    int dq_uvdc = bopt_signed(&br, 4), dq_uvac = bopt_signed(&br, 4);
    blit(&br, 1);                           /* refresh entropy probs */

    u8 *coef = mem_alloc(4 * 8 * 3 * 11);
    if (!coef)
        return 0;
    for (int i = 0; i < 4 * 8 * 3 * 11; i++)
        coef[i] = bget(&br, vp8_coeff_update[i]) ? (u8)blit(&br, 8) : vp8_coeff_default[i];
    int skip_on = blit(&br, 1), skip_prob = skip_on ? blit(&br, 8) : 0;

    /* Quantizers per segment: y1 dc/ac, y2 dc/ac, uv dc/ac. */
    int dq[4][6];
    for (int sg = 0; sg < 4; sg++)
    {
        int q = qi;
        if (seg_on)
            q = seg_abs ? seg_q[sg] : qi + seg_q[sg];
        #define QC(v) ((v) < 0 ? 0 : (v) > 127 ? 127 : (v))
        dq[sg][0] = vp8_dc_q[QC(q + dq_y1dc)];
        dq[sg][1] = vp8_ac_q[QC(q)];
        dq[sg][2] = vp8_dc_q[QC(q + dq_y2dc)] * 2;
        dq[sg][3] = vp8_ac_q[QC(q + dq_y2ac)] * 155 / 100;
        if (dq[sg][3] < 8) dq[sg][3] = 8;
        dq[sg][4] = vp8_dc_q[QC(q + dq_uvdc)];
        if (dq[sg][4] > 132) dq[sg][4] = 132;
        dq[sg][5] = vp8_ac_q[QC(q + dq_uvac)];
        #undef QC
    }

    /* Filter strengths per segment and kind (16x16 / 4x4). */
    struct vp8mb fs[4][2];
    for (int sg = 0; sg < 4; sg++)
        for (int i4 = 0; i4 < 2; i4++)
        {
            int lv = level;
            if (seg_on)
                lv = seg_abs ? seg_lf[sg] : level + seg_lf[sg];
            if (use_delta)
            {
                lv += ref_delta0;
                if (i4) lv += mode_delta0;
            }
            lv = lv < 0 ? 0 : lv > 63 ? 63 : lv;
            struct vp8mb *f = &fs[sg][i4];
            f->limit = 0;
            f->inner = (u8)i4;
            if (lv > 0)
            {
                int il = lv;
                if (sharp > 0)
                {
                    il >>= sharp > 4 ? 2 : 1;
                    if (il > 9 - sharp) il = 9 - sharp;
                }
                if (il < 1) il = 1;
                f->ilevel = (u8)il;
                f->limit = (u8)(2 * lv + il);
                f->hev = (u8)(lv >= 40 ? 2 : lv >= 15 ? 1 : 0);
            }
        }

    int mbw = (w + 15) >> 4, mbh = (h + 15) >> 4;
    int ys = mbw * 16, uvs = mbw * 8;
    u8 *Y = mem_alloc((u32)ys * (u32)mbh * 16);
    u8 *U = mem_alloc((u32)uvs * (u32)mbh * 8);
    u8 *V = mem_alloc((u32)uvs * (u32)mbh * 8);
    struct vp8mb *mbf = mem_alloc((u32)mbw * (u32)mbh * sizeof(struct vp8mb));
    u8 *top_modes = mem_alloc((u32)mbw * 4);
    u8 *top_nz = zalloc((u32)mbw * 9);
    short *co = mem_alloc(25 * 16 * 2);
    if (!Y || !U || !V || !mbf || !top_modes || !top_nz || !co)
        return 0;
    for (int i = 0; i < mbw * 4; i++)
        top_modes[i] = 0;

    for (int my = 0; my < mbh; my++)
    {
        struct bdec *tb = &parts[my & (nparts - 1)];
        u8 left_modes[4] = { 0, 0, 0, 0 };
        u8 left_nz[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };

        for (int mx = 0; mx < mbw; mx++)
        {
            int seg = 0;
            if (seg_map)
                seg = bget(&br, seg_prob[0]) ? 2 + bget(&br, seg_prob[2]) : bget(&br, seg_prob[1]);
            int skip = skip_on ? bget(&br, skip_prob) : 0;

            u8 bmodes[16];
            int i4 = !bget(&br, 145), ymode = 0;
            u8 *tm = &top_modes[mx * 4];
            if (!i4)
            {
                ymode = bget(&br, 156) ? (bget(&br, 128) ? 1 : 3) : (bget(&br, 163) ? 2 : 0);
                for (int k = 0; k < 4; k++) tm[k] = left_modes[k] = (u8)ymode;
            }
            else
            {
                static const signed char tree[18] = { 0, 1, -1, 2, -2, 3, 4, 6, -3, 5, -4, -5, -6, 7, -7, 8, -8, -9 };
                for (int by = 0; by < 4; by++)
                {
                    int lm = left_modes[by];
                    for (int bx = 0; bx < 4; bx++)
                    {
                        const u8 *pr = vp8_bmode_probs + (tm[bx] * 10 + lm) * 9;
                        int i = tree[bget(&br, pr[0])];
                        while (i > 0)
                            i = tree[2 * i + bget(&br, pr[i])];
                        lm = -i;
                        tm[bx] = (u8)lm;
                        bmodes[by * 4 + bx] = (u8)lm;
                    }
                    left_modes[by] = (u8)lm;
                }
            }
            int uvmode = !bget(&br, 142) ? 0 : !bget(&br, 114) ? 2 : bget(&br, 183) ? 1 : 3;

            /* Coefficients. */
            for (int i = 0; i < 25 * 16; i++)
                co[i] = 0;
            u8 *tnz = &top_nz[mx * 9];
            int any = 0;
            if (!skip)
            {
                const int *q = dq[seg];
                int first;
                const u8 *yprobs;
                if (!i4)
                {
                    short y2[16];
                    int y2q[2] = { q[2], q[3] };
                    for (int i = 0; i < 16; i++) y2[i] = 0;
                    int nz = vp8_coeffs(tb, coef + 1 * 264, tnz[8] + left_nz[8], y2q, 0, y2);
                    tnz[8] = left_nz[8] = (u8)(nz > 0);
                    vp8_iwht(y2, co);
                    first = 1;
                    yprobs = coef + 0 * 264;
                }
                else
                {
                    first = 0;
                    yprobs = coef + 3 * 264;
                }
                int yq[2] = { q[0], q[1] };
                for (int by = 0; by < 4; by++)
                    for (int bx = 0; bx < 4; bx++)
                    {
                        int nz = vp8_coeffs(tb, yprobs, tnz[bx] + left_nz[by], yq, first, co + (by * 4 + bx) * 16);
                        int f = nz > first;
                        tnz[bx] = left_nz[by] = (u8)f;
                        if (nz > 1 || co[(by * 4 + bx) * 16] != 0) any = 1;
                    }
                int uq[2] = { q[4], q[5] };
                for (int c = 0; c < 2; c++)
                    for (int by = 0; by < 2; by++)
                        for (int bx = 0; bx < 2; bx++)
                        {
                            int nz = vp8_coeffs(tb, coef + 2 * 264, tnz[4 + c * 2 + bx] + left_nz[4 + c * 2 + by], uq, 0,
                                                co + (16 + c * 4 + by * 2 + bx) * 16);
                            tnz[4 + c * 2 + bx] = left_nz[4 + c * 2 + by] = (u8)(nz > 0);
                            if (nz > 1 || co[(16 + c * 4 + by * 2 + bx) * 16] != 0) any = 1;
                        }
            }
            else
            {
                for (int k = 0; k < 8; k++) tnz[k] = left_nz[k] = 0;
                if (!i4) tnz[8] = left_nz[8] = 0;
                if (!i4)
                {
                    /* skipped: nothing (y2 included) */
                }
            }

            struct vp8mb *f = &mbf[my * mbw + mx];
            *f = fs[seg][i4];
            if (any) f->inner = 1;

            /* Prediction and the transforms. */
            u8 *yd = Y + (u32)my * 16 * ys + mx * 16;
            u8 top[21], lft[16];
            u8 *tp = top + 1;               /* tp[-1] corner, tp[0..15], tp[16..19] above-right */
            if (my == 0)
                for (int i = 0; i < 21; i++) top[i] = 127;
            else
            {
                for (int i = 0; i < 16; i++) tp[i] = yd[-ys + i];
                tp[-1] = mx == 0 ? 129 : yd[-ys - 1];
                for (int i = 0; i < 4; i++)
                    tp[16 + i] = mx < mbw - 1 ? yd[-ys + 16 + i] : yd[-ys + 15];
            }
            for (int i = 0; i < 16; i++) lft[i] = mx == 0 ? 129 : yd[i * ys - 1];

            if (!i4)
            {
                vp8_pred_big(ymode, yd, ys, 16, tp, lft, my > 0, mx > 0);
                for (int b = 0; b < 16; b++)
                    vp8_idct_add(co + b * 16, yd + (b >> 2) * 4 * ys + (b & 3) * 4, ys);
            }
            else
            {
                for (int b = 0; b < 16; b++)
                {
                    int bx = b & 3, by = b >> 2;
                    u8 *d = yd + by * 4 * ys + bx * 4;
                    u8 t8[9], l4[4];
                    u8 *t = t8 + 1;
                    if (by == 0)
                    {
                        for (int i = -1; i < 8; i++) t[i] = tp[bx * 4 + i];
                    }
                    else
                    {
                        t[-1] = bx == 0 ? lft[by * 4 - 1] : d[-ys - 1];
                        for (int i = 0; i < 4; i++) t[i] = d[-ys + i];
                        for (int i = 4; i < 8; i++)
                            t[i] = bx < 3 ? d[-ys + i] : tp[16 + i - 4];
                    }
                    for (int i = 0; i < 4; i++)
                        l4[i] = bx == 0 ? lft[by * 4 + i] : d[i * ys - 1];
                    vp8_pred4(bmodes[b], d, ys, t, l4);
                    vp8_idct_add(co + b * 16, d, ys);
                }
            }

            for (int c = 0; c < 2; c++)
            {
                u8 *P = c ? V : U;
                u8 *ud = P + (u32)my * 8 * uvs + mx * 8;
                u8 ct[9], cl[8];
                u8 *ctp = ct + 1;
                if (my == 0)
                    for (int i = 0; i < 9; i++) ct[i] = 127;
                else
                {
                    for (int i = 0; i < 8; i++) ctp[i] = ud[-uvs + i];
                    ctp[-1] = mx == 0 ? 129 : ud[-uvs - 1];
                }
                for (int i = 0; i < 8; i++) cl[i] = mx == 0 ? 129 : ud[i * uvs - 1];
                vp8_pred_big(uvmode, ud, uvs, 8, ctp, cl, my > 0, mx > 0);
                for (int b = 0; b < 4; b++)
                    vp8_idct_add(co + (16 + c * 4 + b) * 16, ud + (b >> 1) * 4 * uvs + (b & 1) * 4, uvs);
            }
        }
    }

    /* The loop filter, over the finished picture. */
    if (level)
        for (int my = 0; my < mbh; my++)
            for (int mx = 0; mx < mbw; mx++)
            {
                struct vp8mb *f = &mbf[my * mbw + mx];
                int lim = f->limit;
                if (!lim)
                    continue;
                u8 *yd = Y + (u32)my * 16 * ys + mx * 16;
                if (simple)
                {
                    if (mx > 0) lf_simple(yd, 1, ys, lim + 4);
                    if (f->inner) for (int k = 4; k < 16; k += 4) lf_simple(yd + k, 1, ys, lim);
                    if (my > 0) lf_simple(yd, ys, 1, lim + 4);
                    if (f->inner) for (int k = 4; k < 16; k += 4) lf_simple(yd + k * ys, ys, 1, lim);
                    continue;
                }
                u8 *ud = U + (u32)my * 8 * uvs + mx * 8, *vd = V + (u32)my * 8 * uvs + mx * 8;
                int il = f->ilevel, hv = f->hev;
                if (mx > 0)
                {
                    lf_loop(yd, 1, ys, 16, lim + 4, il, hv, 0);
                    lf_loop(ud, 1, uvs, 8, lim + 4, il, hv, 0);
                    lf_loop(vd, 1, uvs, 8, lim + 4, il, hv, 0);
                }
                if (f->inner)
                {
                    for (int k = 4; k < 16; k += 4) lf_loop(yd + k, 1, ys, 16, lim, il, hv, 1);
                    lf_loop(ud + 4, 1, uvs, 8, lim, il, hv, 1);
                    lf_loop(vd + 4, 1, uvs, 8, lim, il, hv, 1);
                }
                if (my > 0)
                {
                    lf_loop(yd, ys, 1, 16, lim + 4, il, hv, 0);
                    lf_loop(ud, uvs, 1, 8, lim + 4, il, hv, 0);
                    lf_loop(vd, uvs, 1, 8, lim + 4, il, hv, 0);
                }
                if (f->inner)
                {
                    for (int k = 4; k < 16; k += 4) lf_loop(yd + k * ys, ys, 1, 16, lim, il, hv, 1);
                    lf_loop(ud + 4 * uvs, uvs, 1, 8, lim, il, hv, 1);
                    lf_loop(vd + 4 * uvs, uvs, 1, 8, lim, il, hv, 1);
                }
            }

    /* YUV -> RGBA rows (chroma: bilinear between the samples). */
    if (!sink_init(s, w, h, max_w, max_h))
        return 0;
    u8 *rgba = mem_alloc((u32)w * 4);
    if (!rgba)
        return 0;
    int cw = (w + 1) >> 1, ch = (h + 1) >> 1;
    for (int y = 0; y < h; y++)
    {
        /* Chroma row positions: sample centres at (2k + 0.5). */
        int cy0 = (y - 1) >> 1, cy1 = cy0 + 1, fy = (y & 1) ? 1 : 3;   /* weight of cy1 out of 4 */
        if (cy0 < 0) cy0 = 0;
        if (cy1 >= ch) cy1 = ch - 1;
        for (int x = 0; x < w; x++)
        {
            int cx0 = (x - 1) >> 1, cx1 = cx0 + 1, fx = (x & 1) ? 1 : 3;
            if (cx0 < 0) cx0 = 0;
            if (cx1 >= cw) cx1 = cw - 1;
            int uu = (U[cy0 * uvs + cx0] * (4 - fx) + U[cy0 * uvs + cx1] * fx) * (4 - fy) +
                     (U[cy1 * uvs + cx0] * (4 - fx) + U[cy1 * uvs + cx1] * fx) * fy;
            int vv = (V[cy0 * uvs + cx0] * (4 - fx) + V[cy0 * uvs + cx1] * fx) * (4 - fy) +
                     (V[cy1 * uvs + cx0] * (4 - fx) + V[cy1 * uvs + cx1] * fx) * fy;
            uu = (uu + 8) >> 4;
            vv = (vv + 8) >> 4;
            int yy = Y[y * ys + x];
            int yc = (yy * 19077) >> 8;
            int r = yc + ((vv * 26149) >> 8) - 14234;
            int g = yc - ((uu * 6419) >> 8) - ((vv * 13320) >> 8) + 8708;
            int b = yc + ((uu * 33050) >> 8) - 17685;
            u8 *o = rgba + x * 4;
            o[0] = (u8)(r < 0 ? 0 : r > 16383 ? 255 : r >> 6);
            o[1] = (u8)(g < 0 ? 0 : g > 16383 ? 255 : g >> 6);
            o[2] = (u8)(b < 0 ? 0 : b > 16383 ? 255 : b >> 6);
            o[3] = alpha ? alpha[y * w + x] : 255;
        }
        sink_row(s, rgba);
    }
    return 1;
}

/* ---------- the container ---------- */

static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static int is_tag(const u8 *p, const char *t)
{
    return p[0] == t[0] && p[1] == t[1] && p[2] == t[2] && p[3] == t[3];
}

/* The transparency of a lossy picture (ALPH chunk) -> w*h bytes. */
static u8 *webp_alpha(const u8 *d, u32 n, int w, int h)
{
    if (n < 1)
        return 0;
    int method = d[0] & 3, filter = (d[0] >> 2) & 3;
    u8 *a = mem_alloc((u32)w * (u32)h);
    if (!a)
        return 0;
    if (method == 0)
    {
        if (n - 1 < (u32)w * (u32)h)
            return 0;
        copy_bytes(a, d + 1, (u32)w * (u32)h);
    }
    else if (method == 1)
    {
        u32 mark = mem_mark();
        u32 *argb = mem_alloc((u32)w * (u32)h * 4);
        struct lbits b = { d + 1, d + n, 0, 0, 0 };
        if (!argb || !vp8l_body(&b, w, h, argb))
            return 0;
        for (int i = 0; i < w * h; i++)
            a[i] = (u8)(argb[i] >> 8);
        mem_release(mark);
    }
    else
        return 0;

    for (int y = 0; y < h && filter; y++)
        for (int x = 0; x < w; x++)
        {
            int pred;
            u8 *p = a + y * w + x;
            if (x == 0 && y == 0) continue;
            if (y == 0) pred = p[-1];
            else if (x == 0) pred = p[-w];
            else if (filter == 1) pred = p[-1];
            else if (filter == 2) pred = p[-w];
            else pred = clampb(p[-1] + p[-w] - p[-w - 1]);
            *p = (u8)(*p + pred);
        }
    return a;
}

static int webp_size(const u8 *d, u32 n, int *w, int *h)
{
    if (n < 30 || !is_tag(d, "RIFF") || !is_tag(d + 8, "WEBP"))
        return 0;
    const u8 *c = d + 12;
    if (is_tag(c, "VP8X"))
    {
        *w = 1 + (int)(c[12] | c[13] << 8 | (u32)c[14] << 16);
        *h = 1 + (int)(c[15] | c[16] << 8 | (u32)c[17] << 16);
        return 1;
    }
    if (is_tag(c, "VP8L") && c[8] == 0x2F)
    {
        u32 v = le32(c + 9);
        *w = 1 + (int)(v & 0x3FFF);
        *h = 1 + (int)((v >> 14) & 0x3FFF);
        return 1;
    }
    if (is_tag(c, "VP8 "))
    {
        *w = (c[14] | c[15] << 8) & 0x3FFF;
        *h = (c[16] | c[17] << 8) & 0x3FFF;
        return 1;
    }
    return 0;
}

static int webp_decode(const u8 *d, u32 n, struct sink *s, int max_w, int max_h)
{
    int cw, chh;
    if (!webp_size(d, n, &cw, &chh))
        return 0;
    u32 end = 8 + le32(d + 4);
    if (end > n) end = n;

    const u8 *alph = 0;
    u32 alph_n = 0;
    u32 pos = 12;
    while (pos + 8 <= end)
    {
        const u8 *c = d + pos;
        u32 sz = le32(c + 4);
        const u8 *body = c + 8;
        if (pos + 8 + sz > end)
            sz = end - pos - 8;
        if (is_tag(c, "ANMF"))
        {
            /* Animated: the first frame's chunks (16 bytes of frame header first). */
            if (sz < 16)
                return 0;
            pos += 8 + 16;
            end = pos + sz - 16;
            continue;
        }
        if (is_tag(c, "ALPH"))
        {
            alph = body;
            alph_n = sz;
        }
        else if (is_tag(c, "VP8L"))
        {
            if (sz < 5 || body[0] != 0x2F)
                return 0;
            struct lbits b = { body + 1, body + sz, 0, 0, 0 };
            int w = (int)lread(&b, 14) + 1, h = (int)lread(&b, 14) + 1;
            lread(&b, 1);
            if (lread(&b, 3) != 0)
                return 0;
            u32 *argb = mem_alloc((u32)w * (u32)h * 4);
            if (!argb || !vp8l_body(&b, w, h, argb))
                return 0;
            if (!sink_init(s, w, h, max_w, max_h))
                return 0;
            u8 *row = mem_alloc((u32)w * 4);
            if (!row)
                return 0;
            for (int y = 0; y < h; y++)
            {
                for (int x = 0; x < w; x++)
                {
                    u32 px = argb[y * w + x];
                    row[x * 4] = (u8)(px >> 16);
                    row[x * 4 + 1] = (u8)(px >> 8);
                    row[x * 4 + 2] = (u8)px;
                    row[x * 4 + 3] = (u8)(px >> 24);
                }
                sink_row(s, row);
            }
            return 1;
        }
        else if (is_tag(c, "VP8 "))
        {
            int w = (body[6] | body[7] << 8) & 0x3FFF, h = (body[8] | body[9] << 8) & 0x3FFF;
            const u8 *a = alph ? webp_alpha(alph, alph_n, w, h) : 0;
            return vp8_decode(body, sz, a, s, max_w, max_h);
        }
        pos += 8 + ((sz + 1) & ~1u);
    }
    return 0;
}

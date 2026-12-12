/*
 * MatrixOS app library: pictures.
 *
 * Decoders for PNG, JPEG (baseline and progressive), GIF and BMP, written
 * from scratch. Every decoder hands finished rows of RGBA pixels to a "sink"
 * that shrinks them (averaging) to the size the app asked for, so a big
 * photo never needs all of its pixels in memory at once (except PNG and
 * progressive JPEG, which need their whole compressed data unpacked).
 *
 * Memory comes from mem_alloc(): a simple stack. pic_decode() keeps only
 * the finished picture and gives everything else back.
 */
#ifdef HOST_TEST
#include "host_matrix.h"
#else
#include "../matrix.h"
#endif

typedef unsigned char u8;
typedef unsigned short u16;

/* ---------- memory: a stack inside the app's memory ---------- */

#ifndef HOST_TEST
extern char __memory_end[];
static u32 mem_top = 0, mem_limit = 0;

static void mem_setup(void)
{
    if (!mem_top)
    {
        mem_top = ((u32)__memory_end + 15) & ~15u;
        /* Leave 256KB at the top for the stack. */
        mem_limit = APP_BASE + memory_size() - 256 * 1024;
    }
}

void *mem_alloc(u32 bytes)
{
    mem_setup();
    bytes = (bytes + 15) & ~15u;
    if (bytes > mem_limit - mem_top)
        return 0;
    void *p = (void *)mem_top;
    mem_top += bytes;
    return p;
}

u32 mem_mark(void) { mem_setup(); return mem_top; }
void mem_release(u32 mark) { mem_setup(); if (mark >= ((u32)__memory_end) && mark <= mem_top) mem_top = mark; }
u32 mem_free(void) { mem_setup(); return mem_limit - mem_top; }
#endif

static void *zalloc(u32 bytes)
{
    u8 *p = mem_alloc(bytes);
    if (p)
    {
        u32 *w = (u32 *)p;
        for (u32 i = 0; i < (bytes + 3) / 4; i++)
            w[i] = 0;
    }
    return p;
}

static void copy_bytes(void *dst, const void *src, u32 n)
{
    u8 *d = dst;
    const u8 *s = src;
    while (n--)
        *d++ = *s++;
}


/* ---------- the sink: rows in, shrunk picture out ---------- */

struct sink
{
    int sw, sh;             /* source size */
    int dw, dh;             /* picture size */
    u32 *out;
    u32 *acc;               /* dw * 4 sums: a, r*a, g*a, b*a */
    u16 *col_of;            /* source column -> picture column */
    u16 *col_count;         /* source columns in each picture column */
    int rows_in;            /* source rows added to acc */
    int y;                  /* next source row */
    int out_y;              /* picture row being built */
};

static int sink_init(struct sink *s, int sw, int sh, int max_w, int max_h)
{
    s->sw = sw;
    s->sh = sh;
    s->dw = sw;
    s->dh = sh;

    if (max_w > 0 && s->dw > max_w)
    {
        s->dh = (int)((u32)s->dh * (u32)max_w / (u32)s->dw);
        s->dw = max_w;
    }
    if (max_h > 0 && s->dh > max_h)
    {
        s->dw = (int)((u32)s->dw * (u32)max_h / (u32)s->dh);
        s->dh = max_h;
    }
    if (s->dw < 1) s->dw = 1;
    if (s->dh < 1) s->dh = 1;

    s->out = mem_alloc((u32)s->dw * (u32)s->dh * 4);
    if (!s->out)
        return 0;

    s->y = s->out_y = s->rows_in = 0;
    s->acc = 0;

    if (s->dw != s->sw || s->dh != s->sh)
    {
        s->acc = zalloc((u32)s->dw * 16);
        s->col_of = mem_alloc((u32)s->sw * 2);
        s->col_count = zalloc((u32)s->dw * 2);
        if (!s->acc || !s->col_of || !s->col_count)
            return 0;
        for (int x = 0; x < sw; x++)
        {
            int ox = (int)((u32)x * (u32)s->dw / (u32)sw);
            s->col_of[x] = (u16)ox;
            s->col_count[ox]++;
        }
    }
    return 1;
}

static void sink_flush(struct sink *s)
{
    u32 *row = s->out + (u32)s->out_y * (u32)s->dw;

    for (int ox = 0; ox < s->dw; ox++)
    {
        u32 *a = &s->acc[ox * 4];
        u32 n = (u32)s->col_count[ox] * (u32)s->rows_in;

        if (!n || !a[0])
            row[ox] = 0;
        else
        {
            u32 alpha = a[0] / n;
            row[ox] = (alpha << 24) | ((a[1] / a[0]) << 16) | ((a[2] / a[0]) << 8) | (a[3] / a[0]);
        }
        a[0] = a[1] = a[2] = a[3] = 0;
    }
    s->rows_in = 0;
    s->out_y++;
}

/* One source row of RGBA bytes. */
static void sink_row(struct sink *s, const u8 *rgba)
{
    if (s->y >= s->sh)
        return;

    if (!s->acc)
    {
        u32 *row = s->out + (u32)s->y * (u32)s->dw;
        for (int x = 0; x < s->sw; x++, rgba += 4)
            row[x] = ((u32)rgba[3] << 24) | ((u32)rgba[0] << 16) | ((u32)rgba[1] << 8) | rgba[2];
        s->y++;
        return;
    }

    int oy = (int)((u32)s->y * (u32)s->dh / (u32)s->sh);
    while (s->out_y < oy)
        sink_flush(s);

    for (int x = 0; x < s->sw; x++, rgba += 4)
    {
        u32 *a = &s->acc[s->col_of[x] * 4];
        u32 al = rgba[3];
        a[0] += al;
        a[1] += rgba[0] * al;
        a[2] += rgba[1] * al;
        a[3] += rgba[2] * al;
    }
    s->rows_in++;
    s->y++;

    if (s->y == s->sh)
        while (s->out_y < s->dh)
            sink_flush(s);
}


/* ---------- inflate (zlib / deflate) ---------- */

struct bits
{
    const u8 *data;
    u32 length, pos;
    u32 bitbuf;
    int bitcnt;
    int error;
};

static int getbit(struct bits *b)
{
    if (!b->bitcnt)
    {
        if (b->pos >= b->length)
        {
            b->error = 1;
            return 0;
        }
        b->bitbuf = b->data[b->pos++];
        b->bitcnt = 8;
    }
    int v = b->bitbuf & 1;
    b->bitbuf >>= 1;
    b->bitcnt--;
    return v;
}

static u32 getbits(struct bits *b, int n)
{
    u32 v = b->bitbuf;

    while (b->bitcnt < n)
    {
        if (b->pos >= b->length)
        {
            b->error = 1;
            return 0;
        }
        v |= (u32)b->data[b->pos++] << b->bitcnt;
        b->bitcnt += 8;
    }
    b->bitbuf = v >> n;
    b->bitcnt -= n;
    return v & ((1u << n) - 1);
}

#define MAXBITS 15

struct huff
{
    u16 count[MAXBITS + 1];
    u16 symbol[320];
    u16 fast[512];          /* 9-bit lookup: symbol | length << 12, 0 = slow path */
};

static int huff_build(struct huff *h, const u8 *lengths, int n)
{
    u16 offs[MAXBITS + 1];

    for (int i = 0; i <= MAXBITS; i++)
        h->count[i] = 0;
    for (int i = 0; i < n; i++)
        h->count[lengths[i]]++;
    h->count[0] = 0;

    offs[1] = 0;
    for (int i = 1; i < MAXBITS; i++)
        offs[i + 1] = offs[i] + h->count[i];
    for (int i = 0; i < n; i++)
        if (lengths[i])
            h->symbol[offs[lengths[i]]++] = (u16)i;

    /* The fast table: codes up to 9 bits, read LSB-first (so reversed). */
    for (int i = 0; i < 512; i++)
        h->fast[i] = 0;

    int code = 0, index = 0;
    for (int len = 1; len <= 9; len++)
    {
        for (int k = 0; k < h->count[len]; k++)
        {
            int rev = 0;
            for (int j = 0; j < len; j++)
                rev |= ((code >> j) & 1) << (len - 1 - j);
            for (int fill = rev; fill < 512; fill += 1 << len)
                h->fast[fill] = (u16)(h->symbol[index] | (len << 12));
            code++;
            index++;
        }
        code <<= 1;
    }
    return 1;
}

static int huff_decode(struct bits *b, const struct huff *h)
{
    /* Try the 9-bit table first. */
    while (b->bitcnt < 9 && b->pos < b->length)
    {
        b->bitbuf |= (u32)b->data[b->pos++] << b->bitcnt;
        b->bitcnt += 8;
    }
    if (b->bitcnt >= 9 || b->bitcnt > 0)
    {
        u16 e = h->fast[b->bitbuf & 511];
        int len = e >> 12;
        if (len && len <= b->bitcnt)
        {
            b->bitbuf >>= len;
            b->bitcnt -= len;
            return e & 0xFFF;
        }
    }

    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= MAXBITS; len++)
    {
        code |= getbit(b);
        int count = h->count[len];
        if (code - count < first)
            return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
        if (b->error)
            return -1;
    }
    b->error = 1;
    return -1;
}

static const u16 len_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                  35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const u8 len_extra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                  3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const u16 dist_base[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                   257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
                                   8193, 12289, 16385, 24577 };
static const u8 dist_extra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                   7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

/* Inflate a deflate stream into out (max bytes). Returns bytes, -1 on error. */
static int inflate(const u8 *data, u32 length, u8 *out, u32 max)
{
    struct bits b = { data, length, 0, 0, 0, 0 };
    struct huff *lit = mem_alloc(sizeof(struct huff)), *dist = mem_alloc(sizeof(struct huff));
    u32 o = 0;
    int last;

    if (!lit || !dist)
        return -1;

    do
    {
        last = getbit(&b);
        int type = (int)getbits(&b, 2);

        if (type == 0)
        {
            /* Stored: byte aligned (give back whole bytes read ahead). */
            b.pos -= (u32)(b.bitcnt >> 3);
            b.bitbuf = 0;
            b.bitcnt = 0;
            if (b.pos + 4 > b.length)
                return -1;
            u32 len = b.data[b.pos] | (u32)b.data[b.pos + 1] << 8;
            b.pos += 4;
            if (b.pos + len > b.length || o + len > max)
                return -1;
            copy_bytes(out + o, b.data + b.pos, len);
            b.pos += len;
            o += len;
            continue;
        }

        u8 lengths[320];

        if (type == 1)
        {
            int i = 0;
            for (; i < 144; i++) lengths[i] = 8;
            for (; i < 256; i++) lengths[i] = 9;
            for (; i < 280; i++) lengths[i] = 7;
            for (; i < 288; i++) lengths[i] = 8;
            huff_build(lit, lengths, 288);
            for (i = 0; i < 30; i++) lengths[i] = 5;
            huff_build(dist, lengths, 30);
        }
        else if (type == 2)
        {
            static const u8 order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
            int nlen = (int)getbits(&b, 5) + 257, ndist = (int)getbits(&b, 5) + 1, ncode = (int)getbits(&b, 4) + 4;

            if (nlen > 286 || ndist > 30)
                return -1;
            for (int i = 0; i < 19; i++)
                lengths[order[i]] = i < ncode ? (u8)getbits(&b, 3) : 0;
            huff_build(lit, lengths, 19);

            int i = 0;
            while (i < nlen + ndist)
            {
                int sym = huff_decode(&b, lit);
                if (sym < 0)
                    return -1;
                if (sym < 16)
                    lengths[i++] = (u8)sym;
                else
                {
                    int len = 0, rep;
                    if (sym == 16)
                    {
                        if (!i)
                            return -1;
                        len = lengths[i - 1];
                        rep = 3 + (int)getbits(&b, 2);
                    }
                    else if (sym == 17)
                        rep = 3 + (int)getbits(&b, 3);
                    else
                        rep = 11 + (int)getbits(&b, 7);
                    if (i + rep > nlen + ndist)
                        return -1;
                    while (rep--)
                        lengths[i++] = (u8)len;
                }
            }
            huff_build(lit, lengths, nlen);
            huff_build(dist, lengths + nlen, ndist);
        }
        else
            return -1;

        for (;;)
        {
            int sym = huff_decode(&b, lit);

            if (sym < 0 || b.error)
                return -1;
            if (sym < 256)
            {
                if (o >= max)
                    return -1;
                out[o++] = (u8)sym;
            }
            else if (sym == 256)
                break;
            else
            {
                sym -= 257;
                if (sym >= 29)
                    return -1;
                u32 len = len_base[sym] + getbits(&b, len_extra[sym]);
                int ds = huff_decode(&b, dist);
                if (ds < 0 || ds >= 30)
                    return -1;
                u32 d = dist_base[ds] + getbits(&b, dist_extra[ds]);
                if (d > o || o + len > max)
                    return -1;
                u8 *dst = out + o, *src = out + o - d;
                for (u32 k = 0; k < len; k++)
                    dst[k] = src[k];
                o += len;
            }
        }
    } while (!last && !b.error);

    return b.error ? -1 : (int)o;
}


/* ---------- PNG ---------- */

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

static int paeth(int a, int b, int c)
{
    int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

static void unfilter(u8 *row, const u8 *prev, int bytes, int bpp, int filter)
{
    for (int i = 0; i < bytes; i++)
    {
        int a = i >= bpp ? row[i - bpp] : 0, b = prev ? prev[i] : 0, c = (i >= bpp && prev) ? prev[i - bpp] : 0;
        switch (filter)
        {
        case 1: row[i] = (u8)(row[i] + a); break;
        case 2: row[i] = (u8)(row[i] + b); break;
        case 3: row[i] = (u8)(row[i] + ((a + b) >> 1)); break;
        case 4: row[i] = (u8)(row[i] + paeth(a, b, c)); break;
        }
    }
}

struct png
{
    int w, h, depth, ctype, channels;
    u8 palette[256 * 4];
    int trns_gray, trns_r, trns_g, trns_b, has_trns;
};

/* One unfiltered row (w pixels) -> RGBA. */
static void png_convert(const struct png *p, const u8 *row, int w, u8 *rgba)
{
    int depth = p->depth;

    for (int x = 0; x < w; x++, rgba += 4)
    {
        int r, g, b, a = 255;

        #define SAMPLE(i) (depth == 16 ? row[(i) * 2] : depth == 8 ? row[i] : \
            ((row[((i) * depth) >> 3] >> (8 - depth - (((i) * depth) & 7))) & ((1 << depth) - 1)))
        #define SAMPLE16(i) (depth == 16 ? (row[(i) * 2] << 8 | row[(i) * 2 + 1]) : SAMPLE(i))

        switch (p->ctype)
        {
        case 0:
        {
            int v = SAMPLE(x);
            if (p->has_trns && SAMPLE16(x) == p->trns_gray)
                a = 0;
            if (depth < 8)
                v = v * 255 / ((1 << depth) - 1);
            r = g = b = v;
            break;
        }
        case 2:
            r = SAMPLE(x * 3);
            g = SAMPLE(x * 3 + 1);
            b = SAMPLE(x * 3 + 2);
            if (p->has_trns && SAMPLE16(x * 3) == p->trns_r && SAMPLE16(x * 3 + 1) == p->trns_g &&
                SAMPLE16(x * 3 + 2) == p->trns_b)
                a = 0;
            break;
        case 3:
        {
            int i = SAMPLE(x);
            r = p->palette[i * 4];
            g = p->palette[i * 4 + 1];
            b = p->palette[i * 4 + 2];
            a = p->palette[i * 4 + 3];
            break;
        }
        case 4:
            r = g = b = SAMPLE(x * 2);
            a = SAMPLE(x * 2 + 1);
            break;
        default:
            r = SAMPLE(x * 4);
            g = SAMPLE(x * 4 + 1);
            b = SAMPLE(x * 4 + 2);
            a = SAMPLE(x * 4 + 3);
            break;
        }
        #undef SAMPLE
        #undef SAMPLE16

        rgba[0] = (u8)r;
        rgba[1] = (u8)g;
        rgba[2] = (u8)b;
        rgba[3] = (u8)a;
    }
}

static int png_decode(const u8 *data, u32 length, struct sink *s, int max_w, int max_h)
{
    struct png *p = zalloc(sizeof(struct png));
    u32 idat_total = 0, pos = 8;
    int interlace = 0;

    if (!p)
        return 0;
    for (int i = 0; i < 256; i++)
        p->palette[i * 4 + 3] = 255;

    /* First pass: header, palette, transparency, and how much image data. */
    while (pos + 12 <= length)
    {
        u32 len = be32(data + pos);
        const u8 *type = data + pos + 4, *body = data + pos + 8;

        if (len > length - pos - 12)
            break;

        if (type[0] == 'I' && type[1] == 'H' && type[2] == 'D' && type[3] == 'R' && len >= 13)
        {
            p->w = (int)be32(body);
            p->h = (int)be32(body + 4);
            p->depth = body[8];
            p->ctype = body[9];
            interlace = body[12];
        }
        else if (type[0] == 'P' && type[1] == 'L' && type[2] == 'T' && type[3] == 'E')
        {
            for (u32 i = 0; i < len / 3 && i < 256; i++)
            {
                p->palette[i * 4] = body[i * 3];
                p->palette[i * 4 + 1] = body[i * 3 + 1];
                p->palette[i * 4 + 2] = body[i * 3 + 2];
            }
        }
        else if (type[0] == 't' && type[1] == 'R' && type[2] == 'N' && type[3] == 'S')
        {
            p->has_trns = 1;
            if (p->ctype == 3)
                for (u32 i = 0; i < len && i < 256; i++)
                    p->palette[i * 4 + 3] = body[i];
            else if (p->ctype == 0 && len >= 2)
                p->trns_gray = body[0] << 8 | body[1];
            else if (len >= 6)
            {
                p->trns_r = body[0] << 8 | body[1];
                p->trns_g = body[2] << 8 | body[3];
                p->trns_b = body[4] << 8 | body[5];
            }
        }
        else if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T')
            idat_total += len;
        else if (type[0] == 'I' && type[1] == 'E' && type[2] == 'N' && type[3] == 'D')
            break;

        pos += len + 12;
    }

    static const u8 channels[7] = { 1, 0, 3, 1, 2, 0, 4 };
    if (p->w <= 0 || p->h <= 0 || p->w > 16384 || p->h > 16384 || p->ctype > 6 ||
        !channels[p->ctype] || !idat_total)
        return 0;
    if (p->depth != 1 && p->depth != 2 && p->depth != 4 && p->depth != 8 && p->depth != 16)
        return 0;
    if (p->has_trns && p->depth == 8 && p->ctype != 3)
    {
        /* Compare 8-bit samples with the low byte. */
        p->trns_gray &= 255; p->trns_r &= 255; p->trns_g &= 255; p->trns_b &= 255;
    }
    p->channels = channels[p->ctype];

    int bits_pp = p->channels * p->depth, bpp = (bits_pp + 7) / 8;

    /* The final picture first (it stays), then the temporary buffers. */
    if (!sink_init(s, p->w, p->h, max_w, max_h))
        return 0;

    u8 *idat = mem_alloc(idat_total);
    if (!idat)
        return 0;
    u32 got = 0;
    pos = 8;
    while (pos + 12 <= length)
    {
        u32 len = be32(data + pos);
        const u8 *type = data + pos + 4;
        if (len > length - pos - 12)
            break;
        if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T')
        {
            copy_bytes(idat + got, data + pos + 8, len);
            got += len;
        }
        pos += len + 12;
    }

    /* How big the unpacked data is. */
    u32 raw_size = 0;
    static const int ax[7] = { 0, 4, 0, 2, 0, 1, 0 }, ay[7] = { 0, 0, 4, 0, 2, 0, 1 };
    static const int dx[7] = { 8, 8, 4, 4, 2, 2, 1 }, dy[7] = { 8, 8, 8, 4, 4, 2, 2 };

    if (!interlace)
        raw_size = (u32)p->h * (1 + ((u32)p->w * bits_pp + 7) / 8);
    else
        for (int pass = 0; pass < 7; pass++)
        {
            int pw = (p->w - ax[pass] + dx[pass] - 1) / dx[pass], ph = (p->h - ay[pass] + dy[pass] - 1) / dy[pass];
            if (pw > 0 && ph > 0)
                raw_size += (u32)ph * (1 + ((u32)pw * bits_pp + 7) / 8);
        }

    u8 *raw = mem_alloc(raw_size + 16);
    u8 *rgba = mem_alloc((u32)p->w * 4);
    if (!raw || !rgba || got < 2)
        return 0;

    if (inflate(idat + 2, got - 2, raw, raw_size) < 0)
        return 0;

    if (!interlace)
    {
        u32 stride = 1 + ((u32)p->w * bits_pp + 7) / 8;
        for (int y = 0; y < p->h; y++)
        {
            u8 *row = raw + (u32)y * stride;
            if (row[0] > 4)
                return 0;
            unfilter(row + 1, y ? row + 1 - stride : 0, (int)stride - 1, bpp, row[0]);
            png_convert(p, row + 1, p->w, rgba);
            sink_row(s, rgba);
        }
        return 1;
    }

    /* Interlaced (Adam7): put the passes together in a full picture first. */
    u8 *full = mem_alloc((u32)p->w * (u32)p->h * 4);
    u8 *pass_rgba = mem_alloc((u32)p->w * 4);
    if (!full || !pass_rgba)
        return 0;

    u8 *at = raw;
    for (int pass = 0; pass < 7; pass++)
    {
        int pw = (p->w - ax[pass] + dx[pass] - 1) / dx[pass], ph = (p->h - ay[pass] + dy[pass] - 1) / dy[pass];
        if (pw <= 0 || ph <= 0)
            continue;
        u32 stride = 1 + ((u32)pw * bits_pp + 7) / 8;
        for (int y = 0; y < ph; y++)
        {
            u8 *row = at + (u32)y * stride;
            if (row[0] > 4)
                return 0;
            unfilter(row + 1, y ? row + 1 - stride : 0, (int)stride - 1, bpp, row[0]);
            png_convert(p, row + 1, pw, pass_rgba);
            int fy = ay[pass] + y * dy[pass];
            for (int x = 0; x < pw; x++)
                copy_bytes(full + ((u32)fy * p->w + ax[pass] + x * dx[pass]) * 4, pass_rgba + x * 4, 4);
        }
        at += (u32)ph * stride;
    }

    for (int y = 0; y < p->h; y++)
        sink_row(s, full + (u32)y * p->w * 4);
    return 1;
}


/* ---------- JPEG ---------- */

struct jhuff
{
    u8 size[257];
    u16 code[256];
    u8 values[256];
    int maxcode[18];
    int delta[17];
    u8 fast[512];           /* 9-bit lookup: index + 1, 0 = slow */
};

struct jcomp
{
    int id, h, v, tq;
    int hd, ha;             /* huffman tables */
    int dc_pred;
    int bw, bh;             /* blocks across / down (whole MCUs) */
    short *coeffs;          /* progressive: every block's coefficients */
    u8 *plane;              /* 3 MCU rows of samples (bw*8 x v*8 each), used in turn */
    int stride;
};

struct jpeg
{
    const u8 *data;
    u32 length, pos;
    u32 bitbuf;
    int bitcnt;
    int marker;             /* a marker found while reading bits */
    int eof;

    u16 quant[4][64];
    struct jhuff hdc[4], hac[4];
    struct jcomp comp[4];
    int ncomp;
    int w, h;
    int hmax, vmax, mcux, mcuy;
    int progressive;
    int restart;
    int adobe, transform;

    /* the scan */
    int scan_n, scan_comp[4];
    int ss, se, ah, al;
    int eobrun;
};

static const u8 zigzag[64 + 15] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27,
    20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
    63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63 };

static void jhuff_build(struct jhuff *h, const u8 *counts)
{
    int k = 0, code = 0;

    for (int i = 0; i < 16; i++)
        for (int j = 0; j < counts[i]; j++)
            h->size[k++] = (u8)(i + 1);
    h->size[k] = 0;

    k = 0;
    for (int j = 1; j <= 16; j++)
    {
        h->delta[j] = k - code;
        while (h->size[k] == j)
            h->code[k++] = (u16)code++;
        h->maxcode[j] = code << (16 - j);
        code <<= 1;
    }
    h->maxcode[17] = 0x7FFFFFFF;

    for (int i = 0; i < 512; i++)
        h->fast[i] = 0;
    for (int i = 0; i < k; i++)
        if (h->size[i] <= 9)
        {
            int c = h->code[i] << (9 - h->size[i]), m = 1 << (9 - h->size[i]);
            for (int j = 0; j < m; j++)
                h->fast[c + j] = (u8)(i + 1);
        }
}

static void jfill(struct jpeg *j)
{
    while (j->bitcnt <= 24)
    {
        int c = 0;
        if (!j->marker && j->pos < j->length)
        {
            c = j->data[j->pos++];
            if (c == 0xFF)
            {
                int c2 = j->pos < j->length ? j->data[j->pos] : 0;
                while (c2 == 0xFF && j->pos + 1 < j->length)
                    c2 = j->data[++j->pos];
                if (c2 == 0)
                    j->pos++;
                else
                {
                    j->marker = c2;
                    j->pos++;
                    c = 0;
                }
            }
        }
        else if (j->pos >= j->length)
            j->eof = 1;
        j->bitbuf |= (u32)c << (24 - j->bitcnt);
        j->bitcnt += 8;
    }
}

static int jdecode(struct jpeg *j, const struct jhuff *h)
{
    if (j->bitcnt < 16)
        jfill(j);

    int f = h->fast[j->bitbuf >> 23];
    if (f)
    {
        int s = h->size[f - 1];
        j->bitbuf <<= s;
        j->bitcnt -= s;
        return h->values[f - 1];
    }

    u32 t = j->bitbuf >> 16;
    int k;
    for (k = 10; k <= 16; k++)
        if ((int)t < h->maxcode[k])
            break;
    if (k > 16)
    {
        j->bitcnt = 0;
        return -1;
    }
    int c = (int)((j->bitbuf >> (32 - k)) & ((1u << k) - 1)) + h->delta[k];
    j->bitbuf <<= k;
    j->bitcnt -= k;
    return c >= 0 && c < 256 ? h->values[c] : -1;
}

static int jbits(struct jpeg *j, int n)
{
    if (!n)
        return 0;
    if (j->bitcnt < n)
        jfill(j);
    u32 v = j->bitbuf >> (32 - n);
    j->bitbuf <<= n;
    j->bitcnt -= n;
    return (int)v;
}

static int jextend(int v, int n)
{
    return n && v < (1 << (n - 1)) ? v - (1 << n) + 1 : v;
}

static int jbit(struct jpeg *j)
{
    return jbits(j, 1);
}

/* Restart marker: start the bits and predictions over. */
static void jreset(struct jpeg *j)
{
    /* Reading bits stops at the RSTn marker; if it wasn't reached, look for it. */
    if (!(j->marker >= 0xD0 && j->marker <= 0xD7))
        while (j->pos + 1 < j->length)
        {
            if (j->data[j->pos] == 0xFF && j->data[j->pos + 1] >= 0xD0 && j->data[j->pos + 1] <= 0xD7)
            {
                j->pos += 2;
                break;
            }
            if (j->data[j->pos] == 0xFF && j->data[j->pos + 1] != 0 && j->data[j->pos + 1] != 0xFF)
                break;
            j->pos++;
        }

    j->bitbuf = 0;
    j->bitcnt = 0;
    j->marker = 0;
    for (int i = 0; i < j->ncomp; i++)
        j->comp[i].dc_pred = 0;
    j->eobrun = 0;
}

/* ---- inverse DCT (integer, like the IJG "islow" one) ---- */

#define F2F(x) ((int)((x) * 4096 + 0.5))
#define FSH(x) ((x) * 4096)

#define IDCT_1D(s0, s1, s2, s3, s4, s5, s6, s7)                           \
    int t0, t1, t2, t3, p1, p2, p3, p4, p5, x0, x1, x2, x3;               \
    p2 = s2; p3 = s6;                                                      \
    p1 = (p2 + p3) * F2F(0.5411961f);                                      \
    t2 = p1 + p3 * F2F(-1.847759065f);                                     \
    t3 = p1 + p2 * F2F(0.765366865f);                                      \
    p2 = s0; p3 = s4;                                                      \
    t0 = FSH(p2 + p3);                                                     \
    t1 = FSH(p2 - p3);                                                     \
    x0 = t0 + t3; x3 = t0 - t3; x1 = t1 + t2; x2 = t1 - t2;                \
    t0 = s7; t1 = s5; t2 = s3; t3 = s1;                                    \
    p3 = t0 + t2; p4 = t1 + t3; p1 = t0 + t3; p2 = t1 + t2;                \
    p5 = (p3 + p4) * F2F(1.175875602f);                                    \
    t0 = t0 * F2F(0.298631336f); t1 = t1 * F2F(2.053119869f);              \
    t2 = t2 * F2F(3.072711026f); t3 = t3 * F2F(1.501321110f);              \
    p1 = p5 + p1 * F2F(-0.899976223f); p2 = p5 + p2 * F2F(-2.562915447f);  \
    p3 = p3 * F2F(-1.961570560f); p4 = p4 * F2F(-0.390180644f);            \
    t3 += p1 + p4; t2 += p2 + p3; t1 += p2 + p4; t0 += p1 + p3;

static u8 clamp8(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : (u8)v;
}

static void idct_block(u8 *out, int stride, const short *in)
{
    int tmp[64], *v = tmp;

    for (int i = 0; i < 8; i++, in++, v++)
    {
        if (!in[8] && !in[16] && !in[24] && !in[32] && !in[40] && !in[48] && !in[56])
        {
            int dc = in[0] * 4;
            v[0] = v[8] = v[16] = v[24] = v[32] = v[40] = v[48] = v[56] = dc;
        }
        else
        {
            IDCT_1D(in[0], in[8], in[16], in[24], in[32], in[40], in[48], in[56])
            x0 += 512; x1 += 512; x2 += 512; x3 += 512;
            v[0] = (x0 + t3) >> 10; v[56] = (x0 - t3) >> 10;
            v[8] = (x1 + t2) >> 10; v[48] = (x1 - t2) >> 10;
            v[16] = (x2 + t1) >> 10; v[40] = (x2 - t1) >> 10;
            v[24] = (x3 + t0) >> 10; v[32] = (x3 - t0) >> 10;
        }
    }

    v = tmp;
    for (int i = 0; i < 8; i++, v += 8, out += stride)
    {
        IDCT_1D(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7])
        x0 += 65536 + (128 << 17); x1 += 65536 + (128 << 17);
        x2 += 65536 + (128 << 17); x3 += 65536 + (128 << 17);
        out[0] = clamp8((x0 + t3) >> 17); out[7] = clamp8((x0 - t3) >> 17);
        out[1] = clamp8((x1 + t2) >> 17); out[6] = clamp8((x1 - t2) >> 17);
        out[2] = clamp8((x2 + t1) >> 17); out[5] = clamp8((x2 - t1) >> 17);
        out[3] = clamp8((x3 + t0) >> 17); out[4] = clamp8((x3 - t0) >> 17);
    }
}

/* ---- decoding blocks ---- */

/* Baseline: one whole block. */
static int jblock(struct jpeg *j, struct jcomp *c, short *blk)
{
    for (int i = 0; i < 64; i++)
        blk[i] = 0;

    int t = jdecode(j, &j->hdc[c->hd]);
    if (t < 0 || t > 16)
        return 0;
    int diff = t ? jextend(jbits(j, t), t) : 0;
    c->dc_pred += diff;
    blk[0] = (short)(c->dc_pred * j->quant[c->tq][0]);

    for (int k = 1; k < 64;)
    {
        int rs = jdecode(j, &j->hac[c->ha]);
        if (rs < 0)
            return 0;
        int r = rs >> 4, s = rs & 15;
        if (!s)
        {
            if (r != 15)
                break;
            k += 16;
            continue;
        }
        k += r;
        if (k > 63)
            return 0;
        blk[zigzag[k]] = (short)(jextend(jbits(j, s), s) * j->quant[c->tq][k]);
        k++;
    }
    return 1;
}

/* Progressive: DC scans. */
static int jprog_dc(struct jpeg *j, struct jcomp *c, short *blk)
{
    if (!j->ah)
    {
        int t = jdecode(j, &j->hdc[c->hd]);
        if (t < 0 || t > 16)
            return 0;
        int diff = t ? jextend(jbits(j, t), t) : 0;
        c->dc_pred += diff;
        blk[0] = (short)(c->dc_pred * (1 << j->al));
    }
    else if (jbit(j))
        blk[0] = (short)(blk[0] | (1 << j->al));
    return 1;
}

/* Progressive: AC scans (stored unscaled, in zigzag order). */
static int jprog_ac(struct jpeg *j, struct jcomp *c, short *blk)
{
    if (!j->ah)
    {
        if (j->eobrun)
        {
            j->eobrun--;
            return 1;
        }
        for (int k = j->ss; k <= j->se;)
        {
            int rs = jdecode(j, &j->hac[c->ha]);
            if (rs < 0)
                return 0;
            int r = rs >> 4, s = rs & 15;
            if (!s)
            {
                if (r < 15)
                {
                    j->eobrun = (1 << r) - 1;
                    if (r)
                        j->eobrun += jbits(j, r);
                    break;
                }
                k += 16;
                continue;
            }
            k += r;
            if (k > 63)
                return 0;
            blk[k] = (short)(jextend(jbits(j, s), s) * (1 << j->al));
            k++;
        }
        return 1;
    }

    /* Refinement. */
    int bit = 1 << j->al, k = j->ss;

    if (!j->eobrun)
    {
        for (; k <= j->se;)
        {
            int rs = jdecode(j, &j->hac[c->ha]);
            if (rs < 0)
                return 0;
            int r = rs >> 4, s = rs & 15, value = 0;

            if (!s)
            {
                if (r < 15)
                {
                    j->eobrun = (1 << r);
                    if (r)
                        j->eobrun += jbits(j, r);
                    break;
                }
            }
            else
                value = jbit(j) ? bit : -bit;

            while (k <= j->se)
            {
                short *z = &blk[k];
                if (*z)
                {
                    if (jbit(j) && !(*z & bit))
                        *z = (short)(*z >= 0 ? *z + bit : *z - bit);
                }
                else
                {
                    if (r == 0)
                    {
                        if (value)
                            *z = (short)value;
                        k++;
                        break;
                    }
                    r--;
                }
                k++;
            }
        }
    }

    if (j->eobrun)
    {
        for (; k <= j->se; k++)
        {
            short *z = &blk[k];
            if (*z && jbit(j) && !(*z & bit))
                *z = (short)(*z >= 0 ? *z + bit : *z - bit);
        }
        j->eobrun--;
    }
    return 1;
}

/* Where MCU row `band` of a component's samples is kept. */
static u8 *jband(struct jcomp *c, int band)
{
    return c->plane + (u32)(band % 3) * (u32)c->stride * (u32)(c->v * 8);
}

/* Row gy (counted from the top of the picture) of a component's samples. */
static const u8 *jrow(struct jpeg *j, struct jcomp *c, int gy)
{
    int rows = c->v * 8;
    if (gy < 0) gy = 0;
    if (gy > j->mcuy * rows - 1) gy = j->mcuy * rows - 1;
    return jband(c, gy / rows) + (gy % rows) * c->stride;
}

/* Samples of one MCU row -> RGBA rows for the sink (the bands before and
   after it must be there too, for smooth colour). */
static void jemit_rows(struct jpeg *j, struct sink *s, int mcu_row, u8 *rgba)
{
    int rows = j->vmax * 8;

    for (int r = 0; r < rows; r++)
    {
        int y = mcu_row * rows + r;
        if (y >= j->h)
            break;

        u8 *o = rgba;
        for (int x = 0; x < j->w; x++, o += 4)
        {
            int v[4];
            for (int i = 0; i < j->ncomp; i++)
            {
                struct jcomp *c = &j->comp[i];

                if (c->h == j->hmax && c->v == j->vmax)
                {
                    v[i] = jband(c, mcu_row)[r * c->stride + x];
                    continue;
                }

                /* Smaller (subsampled) colour: blend the 4 nearest samples. */
                int fx = ((2 * x + 1) * c->h * 128) / j->hmax - 128;
                int fy = ((2 * y + 1) * c->v * 128) / j->vmax - 128;
                int maxx = (c->stride - 1) * 256;
                if (fx < 0) fx = 0;
                if (fx > maxx) fx = maxx;
                if (fy < 0) fy = 0;

                int x0 = fx >> 8, y0 = fy >> 8, wx = fx & 255, wy = fy & 255;
                int x1 = x0 + 1 < c->stride ? x0 + 1 : x0;
                const u8 *r0 = jrow(j, c, y0), *r1 = jrow(j, c, y0 + 1);
                int top = r0[x0] * (256 - wx) + r0[x1] * wx, bottom = r1[x0] * (256 - wx) + r1[x1] * wx;
                v[i] = (top * (256 - wy) + bottom * wy + 32768) >> 16;
            }

            if (j->ncomp == 1)
                o[0] = o[1] = o[2] = (u8)v[0];
            else
            {
                int yy = v[0], cb = v[1] - 128, cr = v[2] - 128;
                int R, G, B;

                if (j->ncomp == 3 && j->adobe && j->transform == 0)
                {
                    R = v[0]; G = v[1]; B = v[2];       /* already RGB */
                }
                else
                {
                    R = yy + ((91881 * cr + 32768) >> 16);
                    G = yy - ((22554 * cb + 46802 * cr - 32768) >> 16);
                    B = yy + ((116130 * cb + 32768) >> 16);
                }

                if (j->ncomp == 4)
                {
                    /* CMYK (Adobe stores it inverted). */
                    int k = v[3];
                    if (j->transform == 0)
                    {
                        R = v[0]; G = v[1]; B = v[2];
                    }
                    R = clamp8(R) * k / 255;
                    G = clamp8(G) * k / 255;
                    B = clamp8(B) * k / 255;
                }
                o[0] = clamp8(R);
                o[1] = clamp8(G);
                o[2] = clamp8(B);
            }
            o[3] = 255;
        }
        sink_row(s, rgba);
    }
}

static u16 be16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }

static int jpeg_decode(const u8 *data, u32 length, struct sink *s, int max_w, int max_h)
{
    struct jpeg *j = zalloc(sizeof(struct jpeg));
    if (!j)
        return 0;

    j->data = data;
    j->length = length;
    j->pos = 2;

    int frame = 0, done = 0;
    u8 *rgba = 0;
    short blk[64];
    int mcu_row_done = 0;

    while (!done && j->pos + 4 <= length)
    {
        if (data[j->pos] != 0xFF)
        {
            j->pos++;
            continue;
        }
        int m = data[j->pos + 1];
        j->pos += 2;
        if (m == 0xFF || m == 0x01 || (m >= 0xD0 && m <= 0xD7))
        {
            if (m == 0xFF)
                j->pos--;
            continue;
        }
        if (m == 0xD9)
            break;

        u32 len = be16(data + j->pos);
        const u8 *b = data + j->pos + 2;
        if (len < 2 || j->pos + len > length)
            return 0;
        u32 end = j->pos + len;

        if (m == 0xDB)                              /* quantization tables */
        {
            const u8 *q = b;
            while (q < data + end)
            {
                int pq = q[0] >> 4, tq = q[0] & 3;
                q++;
                for (int i = 0; i < 64; i++)
                {
                    j->quant[tq][i] = pq ? be16(q + i * 2) : q[i];
                }
                q += pq ? 128 : 64;
            }
        }
        else if (m == 0xC4)                         /* huffman tables */
        {
            const u8 *q = b;
            while (q + 17 <= data + end)
            {
                int tc = q[0] >> 4, th = q[0] & 3, total = 0;
                struct jhuff *h = tc ? &j->hac[th] : &j->hdc[th];
                for (int i = 0; i < 16; i++)
                    total += q[1 + i];
                if (total > 256 || q + 17 + total > data + end)
                    return 0;
                jhuff_build(h, q + 1);
                for (int i = 0; i < total; i++)
                    h->values[i] = q[17 + i];
                q += 17 + total;
            }
        }
        else if (m == 0xDD)
            j->restart = be16(b);
        else if (m == 0xEE && len >= 14 && b[0] == 'A' && b[1] == 'd' && b[2] == 'o' && b[3] == 'b' && b[4] == 'e')
        {
            j->adobe = 1;
            j->transform = b[11];
        }
        else if (m == 0xC0 || m == 0xC1 || m == 0xC2)  /* frame */
        {
            j->progressive = m == 0xC2;
            j->h = be16(b + 1);
            j->w = be16(b + 3);
            j->ncomp = b[5];
            if (b[0] != 8 || !j->w || !j->h || (j->ncomp != 1 && j->ncomp != 3 && j->ncomp != 4))
                return 0;

            j->hmax = j->vmax = 1;
            for (int i = 0; i < j->ncomp; i++)
            {
                struct jcomp *c = &j->comp[i];
                c->id = b[6 + i * 3];
                c->h = b[7 + i * 3] >> 4;
                c->v = b[7 + i * 3] & 15;
                c->tq = b[8 + i * 3] & 3;
                if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4)
                    return 0;
                if (c->h > j->hmax) j->hmax = c->h;
                if (c->v > j->vmax) j->vmax = c->v;
            }
            if (j->ncomp == 1)
                j->comp[0].h = j->comp[0].v = j->hmax = j->vmax = 1;
            j->mcux = (j->w + j->hmax * 8 - 1) / (j->hmax * 8);
            j->mcuy = (j->h + j->vmax * 8 - 1) / (j->vmax * 8);

            /* The picture first; then the working buffers. */
            if (!sink_init(s, j->w, j->h, max_w, max_h))
                return 0;
            rgba = mem_alloc((u32)j->w * 4);
            if (!rgba)
                return 0;

            for (int i = 0; i < j->ncomp; i++)
            {
                struct jcomp *c = &j->comp[i];
                c->bw = j->mcux * c->h;
                c->bh = j->mcuy * c->v;
                c->stride = c->bw * 8;
                c->plane = mem_alloc((u32)c->stride * c->v * 8 * 3);   /* 3 bands: before, now, after */
                if (!c->plane)
                    return 0;
                if (j->progressive)
                {
                    c->coeffs = zalloc((u32)c->bw * c->bh * 64 * 2);
                    if (!c->coeffs)
                        return 0;
                }
            }
            frame = 1;
        }
        else if (m >= 0xC3 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC)
            return 0;                               /* lossless / arithmetic: not supported */
        else if (m == 0xDA && frame)                /* a scan */
        {
            j->scan_n = b[0];
            if (j->scan_n < 1 || j->scan_n > j->ncomp)
                return 0;
            for (int i = 0; i < j->scan_n; i++)
            {
                int id = b[1 + i * 2], k = -1;
                for (int c = 0; c < j->ncomp; c++)
                    if (j->comp[c].id == id)
                        k = c;
                if (k < 0)
                    return 0;
                j->scan_comp[i] = k;
                j->comp[k].hd = b[2 + i * 2] >> 4 & 3;
                j->comp[k].ha = b[2 + i * 2] & 3;
            }
            const u8 *t = b + 1 + j->scan_n * 2;
            j->ss = t[0];
            j->se = t[1];
            j->ah = t[2] >> 4;
            j->al = t[2] & 15;

            j->pos = end;
            j->bitbuf = 0;
            j->bitcnt = 0;
            j->marker = 0;
            j->eobrun = 0;
            for (int i = 0; i < j->ncomp; i++)
                j->comp[i].dc_pred = 0;

            int todo = j->restart;

            if (!j->progressive)
            {
                if (j->scan_n != j->ncomp)
                    return 0;           /* baseline with separate scans: rare, not supported */

                /* Baseline: decode, IDCT and hand over one MCU row at a time. */
                for (int my = 0; my < j->mcuy; my++)
                {
                    for (int mx = 0; mx < j->mcux; mx++)
                    {
                        if (j->restart && !todo--)
                        {
                            jreset(j);
                            todo = j->restart - 1;
                        }
                        for (int i = 0; i < j->scan_n; i++)
                        {
                            struct jcomp *c = &j->comp[j->scan_comp[i]];
                            int n = j->scan_n == 1 ? 1 : c->h * c->v;
                            for (int k = 0; k < n; k++)
                            {
                                int bx = j->scan_n == 1 ? 0 : k % c->h, by = j->scan_n == 1 ? 0 : k / c->h;
                                if (!jblock(j, c, blk) || j->eof)
                                {
                                    /* Damaged or cut off: keep the rows that decoded. */
                                    if (my < 2)
                                        return 0;
                                    jemit_rows(j, s, my - 1, rgba);
                                    goto partial;
                                }
                                idct_block(jband(c, my) + by * 8 * c->stride + (mx * c->h + bx) * 8, c->stride, blk);
                            }
                        }
                    }
                    if (my)
                        jemit_rows(j, s, my - 1, rgba);
                    mcu_row_done = my + 1;
                }
                jemit_rows(j, s, j->mcuy - 1, rgba);
                done = 1;
                continue;
            }

            /* Progressive: add this scan's bits to the stored coefficients. */
            if (j->scan_n == 1)
            {
                /* One component: blocks in its own order (only the ones inside the picture). */
                struct jcomp *c = &j->comp[j->scan_comp[0]];
                int cw = (j->w * c->h + j->hmax - 1) / j->hmax, ch = (j->h * c->v + j->vmax - 1) / j->vmax;
                int bw = (cw + 7) / 8, bh = (ch + 7) / 8;
                for (int by = 0; by < bh; by++)
                    for (int bx = 0; bx < bw; bx++)
                    {
                        if (j->restart && !todo--)
                        {
                            jreset(j);
                            todo = j->restart - 1;
                        }
                        short *cb = c->coeffs + ((u32)by * c->bw + bx) * 64;
                        if (!(j->ss == 0 ? jprog_dc(j, c, cb) : jprog_ac(j, c, cb)))
                            return 0;
                    }
            }
            else
            {
                for (int my = 0; my < j->mcuy; my++)
                    for (int mx = 0; mx < j->mcux; mx++)
                    {
                        if (j->restart && !todo--)
                        {
                            jreset(j);
                            todo = j->restart - 1;
                        }
                        for (int i = 0; i < j->scan_n; i++)
                        {
                            struct jcomp *c = &j->comp[j->scan_comp[i]];
                            for (int k = 0; k < c->h * c->v; k++)
                            {
                                int bx = mx * c->h + k % c->h, by = my * c->v + k / c->h;
                                short *cb = c->coeffs + ((u32)by * c->bw + bx) * 64;
                                if (!jprog_dc(j, c, cb))
                                    return 0;
                            }
                        }
                    }
            }

            /* Carry on after the scan's data (the next marker). */
            if (j->marker)
                j->pos -= 2;
            continue;
        }

        j->pos = end;
    }

    if (!frame)
        return 0;

    if (j->progressive)
    {
        /* All scans are in: dequantize, IDCT and hand over the rows. */
        for (int my = 0; my < j->mcuy; my++)
        {
            for (int i = 0; i < j->ncomp; i++)
            {
                struct jcomp *c = &j->comp[i];
                for (int by = 0; by < c->v; by++)
                    for (int bx = 0; bx < c->bw; bx++)
                    {
                        short *cb = c->coeffs + ((u32)(my * c->v + by) * c->bw + bx) * 64;
                        for (int k = 0; k < 64; k++)
                            blk[zigzag[k]] = (short)(cb[k] * j->quant[c->tq][k]);
                        idct_block(jband(c, my) + by * 8 * c->stride + bx * 8, c->stride, blk);
                    }
            }
            if (my)
                jemit_rows(j, s, my - 1, rgba);
        }
        jemit_rows(j, s, j->mcuy - 1, rgba);
        return 1;
    }

    /* A cut-off baseline file: show what arrived, grey below. */
partial:
    if (mcu_row_done < j->mcuy && rgba)
    {
        for (int x = 0; x < j->w * 4; x++)
            rgba[x] = (x & 3) == 3 ? 255 : 128;
        while (s->y < s->sh)
            sink_row(s, rgba);
    }
    return mcu_row_done > 0;
}


/* ---------- GIF (the first frame) ---------- */

static int gif_decode(const u8 *data, u32 length, struct sink *s, int max_w, int max_h)
{
    if (length < 13)
        return 0;

    int w = data[6] | data[7] << 8, h = data[8] | data[9] << 8, flags = data[10];
    u32 pos = 13;
    u8 global[768];
    int global_n = 0, transparent = -1;

    if (!w || !h)
        return 0;
    if (flags & 0x80)
    {
        global_n = 2 << (flags & 7);
        if (pos + (u32)global_n * 3 > length)
            return 0;
        copy_bytes(global, data + pos, (u32)global_n * 3);
        pos += (u32)global_n * 3;
    }

    if (!sink_init(s, w, h, max_w, max_h))
        return 0;
    u8 *canvas = zalloc((u32)w * h * 4);        /* starts see-through */
    u16 *prefix = mem_alloc(4096 * 2);
    u8 *suffix = mem_alloc(4096), *stack = mem_alloc(4097);
    if (!canvas || !prefix || !suffix || !stack)
        return 0;

    while (pos < length)
    {
        int block = data[pos++];

        if (block == 0x21)                          /* extension */
        {
            if (pos >= length)
                break;
            int label = data[pos++];
            if (label == 0xF9 && pos + 5 < length && data[pos] >= 4)
                transparent = (data[pos + 1] & 1) ? data[pos + 4] : -1;
            while (pos < length && data[pos])
                pos += data[pos] + 1u;
            pos++;
        }
        else if (block == 0x2C)                     /* the image */
        {
            if (pos + 9 > length)
                break;
            int fx = data[pos] | data[pos + 1] << 8, fy = data[pos + 2] | data[pos + 3] << 8;
            int fw = data[pos + 4] | data[pos + 5] << 8, fh = data[pos + 6] | data[pos + 7] << 8;
            int f = data[pos + 8];
            pos += 9;

            const u8 *table = global;
            int table_n = global_n;
            if (f & 0x80)
            {
                table_n = 2 << (f & 7);
                table = data + pos;
                pos += (u32)table_n * 3;
                if (pos > length)
                    break;
            }
            int interlaced = f & 0x40;
            if (pos >= length)
                break;

            /* Gather the data blocks into one run. */
            int min_code = data[pos++];
            u32 total = 0, p2 = pos;
            while (p2 < length && data[p2])
            {
                total += data[p2];
                p2 += data[p2] + 1u;
            }
            u8 *lzw = mem_alloc(total + 4);
            if (!lzw)
                return 0;
            u32 n = 0;
            while (pos < length && data[pos])
            {
                u32 k = data[pos];
                if (pos + 1 + k > length)
                    k = length - pos - 1;
                copy_bytes(lzw + n, data + pos + 1, k);
                n += k;
                pos += data[pos] + 1u;
            }
            lzw[n] = lzw[n + 1] = lzw[n + 2] = 0;

            if (min_code < 2 || min_code > 11)
                return 0;

            /* LZW. */
            int clear = 1 << min_code, eoi = clear + 1, size = min_code + 1, next = clear + 2, old = -1;
            int first = 0, pixel = 0, total_px = fw * fh;
            u32 bitpos = 0;
            int pass = 0, row = 0;
            static const int pass_start[4] = { 0, 4, 2, 1 }, pass_step[4] = { 8, 8, 4, 2 };

            for (int i = 0; i < clear; i++)
            {
                prefix[i] = 0xFFFF;
                suffix[i] = (u8)i;
            }

            while (pixel < total_px && (bitpos + size) <= n * 8)
            {
                u32 at = bitpos >> 3;
                u32 v = lzw[at] | (u32)lzw[at + 1] << 8 | (u32)lzw[at + 2] << 16;
                int code = (int)((v >> (bitpos & 7)) & ((1u << size) - 1));
                bitpos += (u32)size;

                if (code == clear)
                {
                    size = min_code + 1;
                    next = clear + 2;
                    old = -1;
                    continue;
                }
                if (code == eoi)
                    break;

                int sp = 0, c = code;
                if (old < 0)
                {
                    if (code >= clear)
                        break;
                    stack[sp++] = (u8)code;
                    first = code;
                }
                else
                {
                    if (code >= next)
                    {
                        if (code > next)
                            break;
                        stack[sp++] = (u8)first;
                        c = old;
                    }
                    while (c >= clear && sp < 4096)
                    {
                        stack[sp++] = suffix[c];
                        c = prefix[c];
                    }
                    stack[sp++] = (u8)c;
                    first = c;
                    if (next < 4096)
                    {
                        prefix[next] = (u16)old;
                        suffix[next] = (u8)first;
                        next++;
                        if (next == (1 << size) && size < 12)
                            size++;
                    }
                }
                old = code;

                while (sp && pixel < total_px)
                {
                    int index = stack[--sp];
                    int px = pixel % fw, py = pixel / fw;
                    int y = py;
                    if (interlaced)
                        y = row;
                    int cx = fx + px, cy = fy + y;
                    if (index != transparent && index < table_n && cx < w && cy < h)
                    {
                        u8 *o = canvas + ((u32)cy * w + cx) * 4;
                        o[0] = table[index * 3];
                        o[1] = table[index * 3 + 1];
                        o[2] = table[index * 3 + 2];
                        o[3] = 255;
                    }
                    pixel++;
                    if (interlaced && pixel % fw == 0)
                    {
                        row += pass_step[pass];
                        while (row >= fh && pass < 3)
                        {
                            pass++;
                            row = pass_start[pass];
                        }
                    }
                }
            }
            break;                                  /* the first frame is enough */
        }
        else
            break;
    }

    for (int y = 0; y < h; y++)
        sink_row(s, canvas + (u32)y * w * 4);
    return 1;
}


/* ---------- BMP ---------- */

static int bmp_decode(const u8 *data, u32 length, struct sink *s, int max_w, int max_h)
{
    if (length < 54)
        return 0;

    u32 offset = data[10] | data[11] << 8 | (u32)data[12] << 16 | (u32)data[13] << 24;
    int w = (int)(data[18] | data[19] << 8 | (u32)data[20] << 16 | (u32)data[21] << 24);
    int h = (int)(data[22] | data[23] << 8 | (u32)data[24] << 16 | (u32)data[25] << 24);
    int bpp = data[28] | data[29] << 8, compression = data[30];
    int top_down = h < 0;

    if (top_down)
        h = -h;
    if (w <= 0 || h <= 0 || (bpp != 24 && bpp != 32) || (compression != 0 && compression != 3))
        return 0;

    u32 stride = ((u32)w * (bpp / 8) + 3) & ~3u;
    if (offset + stride * (u32)h > length)
        return 0;

    if (!sink_init(s, w, h, max_w, max_h))
        return 0;
    u8 *rgba = mem_alloc((u32)w * 4);
    if (!rgba)
        return 0;

    for (int y = 0; y < h; y++)
    {
        const u8 *row = data + offset + stride * (u32)(top_down ? y : h - 1 - y);
        for (int x = 0; x < w; x++)
        {
            const u8 *px = row + x * (bpp / 8);
            rgba[x * 4] = px[2];
            rgba[x * 4 + 1] = px[1];
            rgba[x * 4 + 2] = px[0];
            rgba[x * 4 + 3] = 255;              /* BMP alpha is often junk */
        }
        sink_row(s, rgba);
    }
    return 1;
}


#include "webp.c"

/* zlib data (2-byte header, deflate) -> bytes made, or -1. For other parts of the library. */
int pic_inflate(const u8 *data, u32 length, u8 *out, u32 max)
{
    if (length < 2)
        return -1;
    u32 mark = mem_mark();
    int n = inflate(data + 2, length - 2, out, max);
    mem_release(mark);
    return n;
}

int svg_is(const u8 *d, u32 n);
int svg_size(const u8 *d, u32 n, int *w, int *h);
int svg_render(const u8 *d, u32 n, u32 *out, int w, int h);

/* ---------- the public part ---------- */

int pic_kind(const u8 *d, u32 n)
{
    if (n >= 8 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G')
        return PIC_PNG;
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF)
        return PIC_JPEG;
    if (n >= 6 && d[0] == 'G' && d[1] == 'I' && d[2] == 'F')
        return PIC_GIF;
    if (n >= 2 && d[0] == 'B' && d[1] == 'M')
        return PIC_BMP;
    if (n >= 16 && d[0] == 'R' && d[1] == 'I' && d[2] == 'F' && d[3] == 'F' && d[8] == 'W' && d[9] == 'E' && d[10] == 'B' && d[11] == 'P')
        return PIC_WEBP;
    if (svg_is(d, n))
        return PIC_SVG;
    return PIC_UNKNOWN;
}

int pic_decode(const void *file, u32 length, struct pic *out, int max_w, int max_h)
{
    const u8 *d = file;
    u32 mark = mem_mark();
    struct sink s;
    int ok = 0;

    out->w = out->h = 0;
    out->pixels = 0;
    s.out = 0;

    if (pic_kind(d, length) == PIC_SVG)
    {
        /* Drawn straight at the size wanted (it may grow: it's not made of pixels). */
        int nw, nh;
        if (!svg_size(d, length, &nw, &nh))
            return 0;
        int dw = nw, dh = nh;
        if (max_w > 0 && max_h > 0)
        {
            dw = max_w;
            dh = (int)((u32)nh * (u32)max_w / (u32)nw);
            if (dh > max_h)
            {
                dh = max_h;
                dw = (int)((u32)nw * (u32)max_h / (u32)nh);
            }
        }
        else if (max_w > 0 && dw > max_w) { dh = (int)((u32)dh * (u32)max_w / (u32)dw); dw = max_w; }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        u32 *px = mem_alloc((u32)dw * (u32)dh * 4);
        if (!px || !svg_render(d, length, px, dw, dh))
        {
            mem_release(mark);
            return 0;
        }
        out->w = dw;
        out->h = dh;
        out->pixels = px;
        mem_release((u32)px + (u32)dw * (u32)dh * 4);
        return 1;
    }

    switch (pic_kind(d, length))
    {
    case PIC_PNG: ok = png_decode(d, length, &s, max_w, max_h); break;
    case PIC_JPEG: ok = jpeg_decode(d, length, &s, max_w, max_h); break;
    case PIC_GIF: ok = gif_decode(d, length, &s, max_w, max_h); break;
    case PIC_BMP: ok = bmp_decode(d, length, &s, max_w, max_h); break;
    case PIC_WEBP: ok = webp_decode(d, length, &s, max_w, max_h); break;
    }

    if (!ok || !s.out)
    {
        mem_release(mark);
        return 0;
    }

    /* Keep just the picture: move it down to `mark` and give back the rest. */
    u32 count = (u32)s.dw * (u32)s.dh, *to = (u32 *)mark;
    if (to != s.out)
        for (u32 i = 0; i < count; i++)
            to[i] = s.out[i];

    out->w = s.dw;
    out->h = s.dh;
    out->pixels = to;
    mem_release(mark + count * 4);
    return 1;
}

/* Just the size, without decoding. 0 if it isn't a picture we know. */
int pic_info(const void *file, u32 length, int *w, int *h)
{
    const u8 *d = file;

    switch (pic_kind(d, length))
    {
    case PIC_PNG:
        if (length < 24)
            return 0;
        *w = (int)be32(d + 16);
        *h = (int)be32(d + 20);
        return 1;
    case PIC_GIF:
        *w = d[6] | d[7] << 8;
        *h = d[8] | d[9] << 8;
        return 1;
    case PIC_BMP:
        if (length < 26)
            return 0;
        *w = d[18] | d[19] << 8;
        *h = d[22] | d[23] << 8;
        if (*h > 32767) *h = 65536 - *h;
        return 1;
    case PIC_WEBP:
        return webp_size(d, length, w, h);
    case PIC_SVG:
        return svg_size(d, length, w, h);
    case PIC_JPEG:
        for (u32 p = 2; p + 9 < length;)
        {
            if (d[p] != 0xFF) { p++; continue; }
            int m = d[p + 1];
            if (m == 0xFF) { p++; continue; }
            if (m >= 0xC0 && m <= 0xC2)
            {
                *h = be16(d + p + 5);
                *w = be16(d + p + 7);
                return 1;
            }
            if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7)) { p += 2; continue; }
            p += 2 + be16(d + p + 2);
        }
        return 0;
    }
    return 0;
}

#ifndef HOST_TEST
/* Read a picture file and decode it (shrunk to fit max_w x max_h). Only the
   picture stays in memory. */
int pic_load(const char *path, struct pic *out, int max_w, int max_h)
{
    u32 mark = mem_mark();
    int size = file_info(path);

    out->w = out->h = 0;
    out->pixels = 0;
    if (size <= 0)
        return 0;

    u8 *buf = mem_alloc((u32)size);
    if (!buf || file_read(path, buf, size) != size)
    {
        mem_release(mark);
        return 0;
    }

    struct pic p;
    if (!pic_decode(buf, (u32)size, &p, max_w, max_h))
    {
        mem_release(mark);
        return 0;
    }

    /* The picture comes after the file in memory: move it down over the file. */
    u32 count = (u32)p.w * (u32)p.h, *to = (u32 *)mark;
    for (u32 i = 0; i < count; i++)
        to[i] = p.pixels[i];
    mem_release(mark + count * 4);

    out->w = p.w;
    out->h = p.h;
    out->pixels = to;
    return 1;
}
#endif

/* Is this file name a picture we can open? */
int pic_name(const char *name)
{
    int n = 0;
    while (name[n])
        n++;

    static const char *const ext[] = { ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".webp", ".svg" };
    for (unsigned int e = 0; e < sizeof(ext) / sizeof(ext[0]); e++)
    {
        int k = 0;
        while (ext[e][k])
            k++;
        if (n < k)
            continue;
        int same = 1;
        for (int i = 0; i < k; i++)
        {
            char c = name[n - k + i];
            if (c >= 'A' && c <= 'Z')
                c = (char)(c + 32);
            if (c != ext[e][i])
                same = 0;
        }
        if (same)
            return 1;
    }
    return 0;
}

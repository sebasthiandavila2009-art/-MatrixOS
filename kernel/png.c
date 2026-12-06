/*
 * MatrixOS PNG writer (for screenshots)
 *
 * 0xRRGGBB pixels -> a PNG file: each row gets the "Up" filter (good for
 * screens, where rows repeat a lot), then it's compressed with deflate:
 * LZ77 (a hash of every 3 bytes, the last few places it was seen) and the
 * fixed Huffman codes.
 */
#include "../include/matrixos.h"

typedef unsigned char u8;
typedef unsigned int u32;

/* ---------- checksums ---------- */

static u32 crc_table[256];

static u32 crc32(u32 crc, const u8 *p, u32 n)
{
    if (!crc_table[1])
        for (u32 i = 0; i < 256; i++)
        {
            u32 c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            crc_table[i] = c;
        }

    crc = ~crc;
    while (n--)
        crc = crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

static u32 adler32(const u8 *p, u32 n)
{
    u32 a = 1, b = 0;
    while (n)
    {
        u32 take = n > 5000 ? 5000 : n;
        n -= take;
        while (take--)
        {
            a += *p++;
            b += a;
        }
        a %= 65521;
        b %= 65521;
    }
    return b << 16 | a;
}

/* ---------- deflate (fixed Huffman codes) ---------- */

struct bitout
{
    u8 *out;
    u32 pos, max;
    u32 bits;
    int count;
};

static void put_bits(struct bitout *b, u32 value, int n)
{
    b->bits |= value << b->count;
    b->count += n;
    while (b->count >= 8)
    {
        if (b->pos < b->max)
            b->out[b->pos] = (u8)b->bits;
        b->pos++;
        b->bits >>= 8;
        b->count -= 8;
    }
}

/* Huffman codes go most significant bit first. */
static void put_code(struct bitout *b, u32 code, int n)
{
    u32 rev = 0;
    for (int i = 0; i < n; i++)
        rev |= ((code >> i) & 1) << (n - 1 - i);
    put_bits(b, rev, n);
}

static void put_symbol(struct bitout *b, int sym)
{
    if (sym < 144) put_code(b, 0x30 + (u32)sym, 8);
    else if (sym < 256) put_code(b, 0x190 + (u32)(sym - 144), 9);
    else if (sym < 280) put_code(b, (u32)(sym - 256), 7);
    else put_code(b, 0xC0 + (u32)(sym - 280), 8);
}

static const unsigned short len_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                             35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const u8 len_extra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4,
                                  5, 5, 5, 5, 0 };
static const unsigned short dist_base[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                              257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
                                              8193, 12289, 16385, 24577 };
static const u8 dist_extra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9,
                                   10, 10, 11, 11, 12, 12, 13, 13 };

#define HASH_SIZE 32768
#define WINDOW    32768
#define DEPTH     12

/* Compress data into out (as one deflate block). Returns the length, 0 if it didn't fit. */
static u32 deflate(const u8 *data, u32 n, u8 *out, u32 max)
{
    int *head = kmalloc(HASH_SIZE * sizeof(int));
    int *prev = kmalloc(WINDOW * sizeof(int));
    struct bitout b = { out, 0, max, 0, 0 };

    if (!head || !prev)
    {
        kfree(head);
        kfree(prev);
        return 0;
    }
    for (int i = 0; i < HASH_SIZE; i++)
        head[i] = -1;

    put_bits(&b, 1, 1);                 /* the last block */
    put_bits(&b, 1, 2);                 /* fixed codes */

    #define HASH(p) ((((u32)data[p] << 10) ^ ((u32)data[(p) + 1] << 5) ^ data[(p) + 2]) & (HASH_SIZE - 1))

    u32 i = 0;
    while (i < n)
    {
        int best_len = 0, best_dist = 0;

        if (i + 3 <= n)
        {
            u32 h = HASH(i);
            int cand = head[h];
            u32 limit = n - i < 258 ? n - i : 258;

            for (int depth = 0; cand >= 0 && depth < DEPTH && i - (u32)cand <= WINDOW - 1; depth++)
            {
                u32 l = 0;
                while (l < limit && data[(u32)cand + l] == data[i + l])
                    l++;
                if ((int)l > best_len)
                {
                    best_len = (int)l;
                    best_dist = (int)(i - (u32)cand);
                    if (l == limit)
                        break;
                }
                cand = prev[cand & (WINDOW - 1)];
            }
        }

        if (best_len >= 3)
        {
            int code = 0;
            while (code < 28 && len_base[code + 1] <= best_len)
                code++;
            put_symbol(&b, 257 + code);
            put_bits(&b, (u32)(best_len - len_base[code]), len_extra[code]);

            int dc = 0;
            while (dc < 29 && dist_base[dc + 1] <= best_dist)
                dc++;
            put_code(&b, (u32)dc, 5);
            put_bits(&b, (u32)(best_dist - dist_base[dc]), dist_extra[dc]);

            /* Remember the positions inside the match too. */
            for (int k = 0; k < best_len; k++, i++)
                if (i + 3 <= n)
                {
                    u32 h = HASH(i);
                    prev[i & (WINDOW - 1)] = head[h];
                    head[h] = (int)i;
                }
        }
        else
        {
            put_symbol(&b, data[i]);
            if (i + 3 <= n)
            {
                u32 h = HASH(i);
                prev[i & (WINDOW - 1)] = head[h];
                head[h] = (int)i;
            }
            i++;
        }
    }
    #undef HASH

    put_symbol(&b, 256);                /* end of block */
    put_bits(&b, 0, 7);                 /* flush */

    kfree(head);
    kfree(prev);
    return b.pos <= max ? b.pos : 0;
}

/* ---------- PNG ---------- */

static void put32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

static u32 chunk(u8 *out, const char *type, const u8 *data, u32 n)
{
    put32(out, n);
    for (int i = 0; i < 4; i++)
        out[4 + i] = (u8)type[i];
    for (u32 i = 0; i < n; i++)
        out[8 + i] = data[i];
    put32(out + 8 + n, crc32(0, out + 4, n + 4));
    return n + 12;
}

/* Make a PNG of w x h pixels (0xRRGGBB). *out is kmalloc'ed; returns its length (0 = failed). */
u32 png_encode(const unsigned int *pixels, int w, int h, unsigned char **out)
{
    u32 stride = 1 + (u32)w * 3, raw_len = stride * (u32)h;
    u8 *raw = kmalloc(raw_len);

    *out = 0;
    if (!raw)
        return 0;

    /* Rows with the "Up" filter: each byte minus the one above it. */
    for (int y = 0; y < h; y++)
    {
        u8 *r = raw + (u32)y * stride;
        const unsigned int *p = pixels + (u32)y * (u32)w;
        const unsigned int *above = y ? p - w : 0;

        r[0] = 2;
        for (int x = 0; x < w; x++)
        {
            u32 c = p[x], a = above ? above[x] : 0;
            r[1 + x * 3] = (u8)((c >> 16) - (a >> 16));
            r[2 + x * 3] = (u8)((c >> 8) - (a >> 8));
            r[3 + x * 3] = (u8)(c - a);
        }
    }

    u32 max = raw_len + raw_len / 8 + 1024;
    u8 *file = kmalloc(max + 128);
    if (!file)
    {
        kfree(raw);
        return 0;
    }

    /* The zlib stream goes straight into the IDAT chunk's place. */
    u8 *z = file + 8 + 25 + 8;
    z[0] = 0x78;
    z[1] = 0x01;
    u32 zlen = deflate(raw, raw_len, z + 2, max - 8);
    if (!zlen)
    {
        kfree(raw);
        kfree(file);
        return 0;
    }
    put32(z + 2 + zlen, adler32(raw, raw_len));
    zlen += 6;
    kfree(raw);

    static const u8 sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    u8 ihdr[13];
    put32(ihdr, (u32)w);
    put32(ihdr + 4, (u32)h);
    ihdr[8] = 8;                        /* 8 bits per channel */
    ihdr[9] = 2;                        /* RGB */
    ihdr[10] = ihdr[11] = ihdr[12] = 0;

    for (int i = 0; i < 8; i++)
        file[i] = sig[i];
    u32 o = 8 + chunk(file + 8, "IHDR", ihdr, 13);

    /* IDAT: the data is already in place; add the length, type and CRC around it. */
    put32(file + o, zlen);
    file[o + 4] = 'I'; file[o + 5] = 'D'; file[o + 6] = 'A'; file[o + 7] = 'T';
    put32(file + o + 8 + zlen, crc32(0, file + o + 4, zlen + 4));
    o += zlen + 12;

    o += chunk(file + o, "IEND", 0, 0);
    *out = file;
    return o;
}

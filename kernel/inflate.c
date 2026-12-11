/*
 * MatrixOS inflate: unpacking gzip/deflate (RFC 1950, 1951, 1952).
 *
 * Web servers send pages, style sheets and scripts packed with gzip when
 * the browser says it can take it ("Accept-Encoding: gzip, deflate"):
 * text shrinks to a quarter or less, so pages arrive much faster.
 *
 * A small, plain decoder: stored, fixed-Huffman and dynamic-Huffman
 * blocks, into one growing buffer.
 */
#include "../include/matrixos.h"

struct bits
{
    const unsigned char *in;
    int length, pos;
    unsigned int buffer;
    int count;
    int error;
};

struct huffman
{
    unsigned short counts[16];      /* codes of each length */
    unsigned short symbols[320];    /* symbols, by code */
};

struct output
{
    unsigned char *data;
    int length, capacity, limit;
    int error;
};

static int get_bit(struct bits *b)
{
    if (!b->count)
    {
        if (b->pos >= b->length)
        {
            b->error = 1;
            return 0;
        }
        b->buffer = b->in[b->pos++];
        b->count = 8;
    }
    int bit = (int)(b->buffer & 1);
    b->buffer >>= 1;
    b->count--;
    return bit;
}

static int get_bits(struct bits *b, int n)
{
    int v = 0;
    for (int i = 0; i < n; i++)
        v |= get_bit(b) << i;
    return v;
}

/* Build a decoding table from code lengths. */
static void build(struct huffman *h, const unsigned char *lengths, int n)
{
    unsigned short offsets[16];

    for (int i = 0; i < 16; i++)
        h->counts[i] = 0;
    for (int i = 0; i < n; i++)
        h->counts[lengths[i]]++;
    h->counts[0] = 0;

    offsets[1] = 0;
    for (int i = 1; i < 15; i++)
        offsets[i + 1] = (unsigned short)(offsets[i] + h->counts[i]);
    for (int i = 0; i < n; i++)
        if (lengths[i])
            h->symbols[offsets[lengths[i]]++] = (unsigned short)i;
}

static int decode(struct bits *b, const struct huffman *h)
{
    int code = 0, first = 0, index = 0;

    for (int len = 1; len < 16; len++)
    {
        code |= get_bit(b);
        int count = h->counts[len];
        if (code - first < count)
            return h->symbols[index + code - first];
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

static void put(struct output *o, unsigned char c)
{
    if (o->length >= o->capacity)
    {
        if (o->capacity >= o->limit)
        {
            o->error = 1;
            return;
        }
        int cap = o->capacity * 2;
        if (cap > o->limit)
            cap = o->limit;
        unsigned char *bigger = kmalloc((unsigned int)cap + 1);
        if (!bigger)
        {
            o->error = 1;
            return;
        }
        for (int i = 0; i < o->length; i++)
            bigger[i] = o->data[i];
        kfree(o->data);
        o->data = bigger;
        o->capacity = cap;
    }
    o->data[o->length++] = c;
}

static const unsigned short length_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
    67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const unsigned char length_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const unsigned short dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
    1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const unsigned char dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static void codes(struct bits *b, struct output *o, const struct huffman *lit, const struct huffman *dist)
{
    for (;;)
    {
        int sym = decode(b, lit);

        if (b->error || o->error || sym < 0)
            return;
        if (sym < 256)
            put(o, (unsigned char)sym);
        else if (sym == 256)
            return;
        else
        {
            sym -= 257;
            if (sym >= 29)
            {
                b->error = 1;
                return;
            }
            int len = length_base[sym] + get_bits(b, length_extra[sym]);
            int ds = decode(b, dist);
            if (ds < 0 || ds >= 30)
            {
                b->error = 1;
                return;
            }
            int d = dist_base[ds] + get_bits(b, dist_extra[ds]);
            if (d > o->length)
            {
                b->error = 1;
                return;
            }
            for (int i = 0; i < len && !o->error; i++)
                put(o, o->data[o->length - d]);
        }
    }
}

static void fixed_tables(struct huffman *lit, struct huffman *dist)
{
    unsigned char l[288];
    for (int i = 0; i < 144; i++) l[i] = 8;
    for (int i = 144; i < 256; i++) l[i] = 9;
    for (int i = 256; i < 280; i++) l[i] = 7;
    for (int i = 280; i < 288; i++) l[i] = 8;
    build(lit, l, 288);
    for (int i = 0; i < 30; i++) l[i] = 5;
    build(dist, l, 30);
}

static int dynamic_tables(struct bits *b, struct huffman *lit, struct huffman *dist)
{
    static const unsigned char order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    unsigned char lengths[320];
    struct huffman code;

    int hlit = get_bits(b, 5) + 257, hdist = get_bits(b, 5) + 1, hclen = get_bits(b, 4) + 4;
    if (hlit > 286 || hdist > 30)
        return 0;

    for (int i = 0; i < 19; i++)
        lengths[order[i]] = 0;
    for (int i = 0; i < hclen; i++)
        lengths[order[i]] = (unsigned char)get_bits(b, 3);
    build(&code, lengths, 19);

    int n = 0;
    while (n < hlit + hdist)
    {
        int sym = decode(b, &code);
        if (sym < 0 || b->error)
            return 0;
        if (sym < 16)
            lengths[n++] = (unsigned char)sym;
        else
        {
            int repeat, value = 0;
            if (sym == 16)
            {
                if (!n)
                    return 0;
                value = lengths[n - 1];
                repeat = 3 + get_bits(b, 2);
            }
            else if (sym == 17)
                repeat = 3 + get_bits(b, 3);
            else
                repeat = 11 + get_bits(b, 7);
            if (n + repeat > hlit + hdist)
                return 0;
            while (repeat--)
                lengths[n++] = (unsigned char)value;
        }
    }

    build(lit, lengths, hlit);
    build(dist, lengths + hlit, hdist);
    return 1;
}

/* Raw deflate data -> o. 1 = fine. */
static int inflate_raw(const unsigned char *in, int length, struct output *o)
{
    struct bits b = { in, length, 0, 0, 0, 0 };
    static struct huffman lit, dist;
    int last;

    do
    {
        last = get_bit(&b);
        int type = get_bits(&b, 2);

        if (type == 0)
        {
            b.count = 0;                                    /* to the next byte */
            if (b.pos + 4 > b.length)
                return 0;
            int len = b.in[b.pos] | b.in[b.pos + 1] << 8;
            b.pos += 4;
            if (b.pos + len > b.length)
                return 0;
            for (int i = 0; i < len && !o->error; i++)
                put(o, b.in[b.pos + i]);
            b.pos += len;
        }
        else if (type == 1)
        {
            fixed_tables(&lit, &dist);
            codes(&b, o, &lit, &dist);
        }
        else if (type == 2)
        {
            if (!dynamic_tables(&b, &lit, &dist))
                return 0;
            codes(&b, o, &lit, &dist);
        }
        else
            return 0;

        if (b.error || o->error)
            return 0;
    } while (!last);

    return 1;
}

/*
 * gzip, zlib or raw deflate data -> a new buffer (kmalloc'd, with a 0
 * after the end). Its length, or -1 if the data was broken or too big.
 */
int inflate_any(const unsigned char *in, int length, unsigned char **out, int limit)
{
    struct output o = { 0, 0, 0, limit, 0 };
    int start = 0;

    if (length >= 18 && in[0] == 0x1F && in[1] == 0x8B && in[2] == 8)
    {
        /* gzip header: skip the optional parts. */
        int flags = in[3];
        start = 10;
        if (flags & 4)
            start += 2 + (in[start] | in[start + 1] << 8);
        if (flags & 8)
            while (start < length && in[start++])
                ;
        if (flags & 16)
            while (start < length && in[start++])
                ;
        if (flags & 2)
            start += 2;
    }
    else if (length >= 2 && (in[0] & 0x0F) == 8 && ((in[0] << 8) | in[1]) % 31 == 0)
        start = 2;                                          /* zlib header */

    if (start >= length)
        return -1;

    o.capacity = length * 4 + 1024;
    if (o.capacity > limit)
        o.capacity = limit;
    o.data = kmalloc((unsigned int)o.capacity + 1);
    if (!o.data)
        return -1;

    if (!inflate_raw(in + start, length - start, &o))
    {
        kfree(o.data);
        return -1;
    }

    o.data[o.length] = 0;
    *out = o.data;
    return o.length;
}

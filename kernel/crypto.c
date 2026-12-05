/*
 * MatrixOS cryptography, for TLS 1.3 (HTTPS)
 *
 *   HMAC-SHA256 and HKDF       turning secrets into keys
 *   X25519                     agreeing on a secret with a website
 *   ChaCha20-Poly1305          encrypting + checking data (RFC 8439)
 *   AES-128-GCM                the other common way to do the same
 *
 * Everything is plain C with no tables bigger than the AES S-box.
 */
#include "../include/matrixos.h"

typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef long long i64;

static void wipe(void *p, int n)
{
    volatile u8 *b = p;
    while (n-- > 0)
        *b++ = 0;
}

static void mcopy(void *dst, const void *src, int n)
{
    u8 *d = dst;
    const u8 *s = src;
    while (n-- > 0)
        *d++ = *s++;
}


/* ========================================
   HMAC-SHA256 and HKDF (RFC 2104, 5869, 8446)
   ======================================== */

void hmac_sha256(const u8 *key, int key_len, const u8 *data, int len, u8 out[32])
{
    u8 k[64], pad[64], inner[32];
    struct sha256_context ctx;

    for (int i = 0; i < 64; i++)
        k[i] = 0;

    if (key_len > 64)
    {
        sha256_init(&ctx);
        sha256_update(&ctx, key, (unsigned int)key_len);
        sha256_final(&ctx, k);
    }
    else
        mcopy(k, key, key_len);

    for (int i = 0; i < 64; i++)
        pad[i] = k[i] ^ 0x36;
    sha256_init(&ctx);
    sha256_update(&ctx, pad, 64);
    sha256_update(&ctx, data, (unsigned int)len);
    sha256_final(&ctx, inner);

    for (int i = 0; i < 64; i++)
        pad[i] = k[i] ^ 0x5c;
    sha256_init(&ctx);
    sha256_update(&ctx, pad, 64);
    sha256_update(&ctx, inner, 32);
    sha256_final(&ctx, out);

    wipe(k, 64);
}

void hkdf_extract(const u8 *salt, int salt_len, const u8 *ikm, int ikm_len, u8 out[32])
{
    hmac_sha256(salt, salt_len, ikm, ikm_len, out);
}

/* TLS 1.3's HKDF-Expand-Label (at most 255 bytes out). */
void hkdf_expand_label(const u8 secret[32], const char *label, const u8 *context, int context_len,
                       u8 *out, int length)
{
    u8 info[300], t[32], block[340];
    int n = 0, label_len = 0;

    while (label[label_len])
        label_len++;

    info[n++] = (u8)(length >> 8);
    info[n++] = (u8)length;
    info[n++] = (u8)(6 + label_len);
    mcopy(info + n, "tls13 ", 6);
    n += 6;
    mcopy(info + n, label, label_len);
    n += label_len;
    info[n++] = (u8)context_len;
    mcopy(info + n, context, context_len);
    n += context_len;

    /* T(i) = HMAC(secret, T(i-1) | info | i) */
    int done = 0, t_len = 0;

    for (u8 i = 1; done < length; i++)
    {
        int b = 0;

        mcopy(block, t, t_len);
        b += t_len;
        mcopy(block + b, info, n);
        b += n;
        block[b++] = i;

        hmac_sha256(secret, 32, block, b, t);
        t_len = 32;

        int take = length - done < 32 ? length - done : 32;
        mcopy(out + done, t, take);
        done += take;
    }
}


/* ========================================
   X25519 (RFC 7748), in the style of TweetNaCl
   ======================================== */

typedef i64 gf[16];

static const gf _121665 = { 0xDB41, 1 };

static void car25519(gf o)
{
    for (int i = 0; i < 16; i++)
    {
        o[i] += (i64)1 << 16;
        i64 c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}

static void sel25519(gf p, gf q, int b)
{
    i64 c = ~((i64)b - 1);

    for (int i = 0; i < 16; i++)
    {
        i64 t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

static void pack25519(u8 *o, const gf n)
{
    gf m, t;

    for (int i = 0; i < 16; i++)
        t[i] = n[i];

    car25519(t);
    car25519(t);
    car25519(t);

    for (int j = 0; j < 2; j++)
    {
        m[0] = t[0] - 0xffed;

        for (int i = 1; i < 15; i++)
        {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }

        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }

    for (int i = 0; i < 16; i++)
    {
        o[2 * i] = (u8)(t[i] & 0xff);
        o[2 * i + 1] = (u8)(t[i] >> 8);
    }
}

static void unpack25519(gf o, const u8 *n)
{
    for (int i = 0; i < 16; i++)
        o[i] = n[2 * i] + ((i64)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}

static void fe_add(gf o, const gf a, const gf b)
{
    for (int i = 0; i < 16; i++)
        o[i] = a[i] + b[i];
}

static void fe_sub(gf o, const gf a, const gf b)
{
    for (int i = 0; i < 16; i++)
        o[i] = a[i] - b[i];
}

static void fe_mul(gf o, const gf a, const gf b)
{
    i64 t[31];

    for (int i = 0; i < 31; i++)
        t[i] = 0;

    for (int i = 0; i < 16; i++)
        for (int j = 0; j < 16; j++)
            t[i + j] += a[i] * b[j];

    for (int i = 0; i < 15; i++)
        t[i] += 38 * t[i + 16];

    for (int i = 0; i < 16; i++)
        o[i] = t[i];

    car25519(o);
    car25519(o);
}

static void fe_sq(gf o, const gf a)
{
    fe_mul(o, a, a);
}

static void inv25519(gf o, const gf in)
{
    gf c;

    for (int a = 0; a < 16; a++)
        c[a] = in[a];

    for (int a = 253; a >= 0; a--)
    {
        fe_sq(c, c);
        if (a != 2 && a != 4)
            fe_mul(c, c, in);
    }

    for (int a = 0; a < 16; a++)
        o[a] = c[a];
}

/* out = scalar * point (both 32 bytes). */
void x25519(u8 out[32], const u8 scalar[32], const u8 point[32])
{
    u8 z[32];
    gf x, a, b, c, d, e, f;

    for (int i = 0; i < 31; i++)
        z[i] = scalar[i];
    z[31] = (u8)((scalar[31] & 127) | 64);
    z[0] &= 248;

    unpack25519(x, point);

    for (int i = 0; i < 16; i++)
    {
        b[i] = x[i];
        d[i] = a[i] = c[i] = 0;
    }
    a[0] = d[0] = 1;

    for (int i = 254; i >= 0; --i)
    {
        int r = (z[i >> 3] >> (i & 7)) & 1;

        sel25519(a, b, r);
        sel25519(c, d, r);
        fe_add(e, a, c);
        fe_sub(a, a, c);
        fe_add(c, b, d);
        fe_sub(b, b, d);
        fe_sq(d, e);
        fe_sq(f, a);
        fe_mul(a, c, a);
        fe_mul(c, b, e);
        fe_add(e, a, c);
        fe_sub(a, a, c);
        fe_sq(b, a);
        fe_sub(c, d, f);
        fe_mul(a, c, _121665);
        fe_add(a, a, d);
        fe_mul(c, c, a);
        fe_mul(a, d, f);
        fe_mul(d, b, x);
        fe_sq(b, e);
        sel25519(a, b, r);
        sel25519(c, d, r);
    }

    inv25519(c, c);
    fe_mul(a, a, c);
    pack25519(out, a);
    wipe(z, 32);
}

void x25519_public(u8 out[32], const u8 secret[32])
{
    static const u8 base[32] = { 9 };
    x25519(out, secret, base);
}


/* ========================================
   ChaCha20 and Poly1305 (RFC 8439)
   ======================================== */

static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static void put_le32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static u32 rotl(u32 x, int n) { return (x << n) | (x >> (32 - n)); }

#define QR(a, b, c, d) \
    a += b; d ^= a; d = rotl(d, 16); \
    c += d; b ^= c; b = rotl(b, 12); \
    a += b; d ^= a; d = rotl(d, 8);  \
    c += d; b ^= c; b = rotl(b, 7);

static void chacha20_block(const u8 key[32], u32 counter, const u8 nonce[12], u8 out[64])
{
    u32 s[16], x[16];

    s[0] = 0x61707865; s[1] = 0x3320646e; s[2] = 0x79622d32; s[3] = 0x6b206574;
    for (int i = 0; i < 8; i++)
        s[4 + i] = le32(key + 4 * i);
    s[12] = counter;
    s[13] = le32(nonce);
    s[14] = le32(nonce + 4);
    s[15] = le32(nonce + 8);

    for (int i = 0; i < 16; i++)
        x[i] = s[i];

    for (int i = 0; i < 10; i++)
    {
        QR(x[0], x[4], x[8], x[12]);
        QR(x[1], x[5], x[9], x[13]);
        QR(x[2], x[6], x[10], x[14]);
        QR(x[3], x[7], x[11], x[15]);
        QR(x[0], x[5], x[10], x[15]);
        QR(x[1], x[6], x[11], x[12]);
        QR(x[2], x[7], x[8], x[13]);
        QR(x[3], x[4], x[9], x[14]);
    }

    for (int i = 0; i < 16; i++)
        put_le32(out + 4 * i, x[i] + s[i]);
}

static void chacha20_xor(const u8 key[32], u32 counter, const u8 nonce[12], u8 *data, int length)
{
    u8 block[64];

    for (int done = 0; done < length; done += 64, counter++)
    {
        chacha20_block(key, counter, nonce, block);

        int n = length - done < 64 ? length - done : 64;
        for (int i = 0; i < n; i++)
            data[done + i] ^= block[i];
    }
}

struct poly1305
{
    u32 r[5], h[5], pad[4];
    u8 buffer[16];
    int used;
};

static void poly_init(struct poly1305 *p, const u8 key[32])
{
    p->r[0] = (le32(key + 0)) & 0x3ffffff;
    p->r[1] = (le32(key + 3) >> 2) & 0x3ffff03;
    p->r[2] = (le32(key + 6) >> 4) & 0x3ffc0ff;
    p->r[3] = (le32(key + 9) >> 6) & 0x3f03fff;
    p->r[4] = (le32(key + 12) >> 8) & 0x00fffff;

    for (int i = 0; i < 5; i++)
        p->h[i] = 0;
    for (int i = 0; i < 4; i++)
        p->pad[i] = le32(key + 16 + 4 * i);

    p->used = 0;
}

static void poly_block(struct poly1305 *p, const u8 *m, u32 hibit)
{
    u32 r0 = p->r[0], r1 = p->r[1], r2 = p->r[2], r3 = p->r[3], r4 = p->r[4];
    u32 s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    u32 h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4];

    h0 += (le32(m + 0)) & 0x3ffffff;
    h1 += (le32(m + 3) >> 2) & 0x3ffffff;
    h2 += (le32(m + 6) >> 4) & 0x3ffffff;
    h3 += (le32(m + 9) >> 6) & 0x3ffffff;
    h4 += (le32(m + 12) >> 8) | hibit;

    u64 d0 = (u64)h0 * r0 + (u64)h1 * s4 + (u64)h2 * s3 + (u64)h3 * s2 + (u64)h4 * s1;
    u64 d1 = (u64)h0 * r1 + (u64)h1 * r0 + (u64)h2 * s4 + (u64)h3 * s3 + (u64)h4 * s2;
    u64 d2 = (u64)h0 * r2 + (u64)h1 * r1 + (u64)h2 * r0 + (u64)h3 * s4 + (u64)h4 * s3;
    u64 d3 = (u64)h0 * r3 + (u64)h1 * r2 + (u64)h2 * r1 + (u64)h3 * r0 + (u64)h4 * s4;
    u64 d4 = (u64)h0 * r4 + (u64)h1 * r3 + (u64)h2 * r2 + (u64)h3 * r1 + (u64)h4 * r0;

    u32 c;
    c = (u32)(d0 >> 26); h0 = (u32)d0 & 0x3ffffff; d1 += c;
    c = (u32)(d1 >> 26); h1 = (u32)d1 & 0x3ffffff; d2 += c;
    c = (u32)(d2 >> 26); h2 = (u32)d2 & 0x3ffffff; d3 += c;
    c = (u32)(d3 >> 26); h3 = (u32)d3 & 0x3ffffff; d4 += c;
    c = (u32)(d4 >> 26); h4 = (u32)d4 & 0x3ffffff;
    h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffff;
    h1 += c;

    p->h[0] = h0; p->h[1] = h1; p->h[2] = h2; p->h[3] = h3; p->h[4] = h4;
}

static void poly_update(struct poly1305 *p, const u8 *m, int n)
{
    while (n > 0)
    {
        if (p->used == 0 && n >= 16)
        {
            poly_block(p, m, 1 << 24);
            m += 16;
            n -= 16;
            continue;
        }

        p->buffer[p->used++] = *m++;
        n--;

        if (p->used == 16)
        {
            poly_block(p, p->buffer, 1 << 24);
            p->used = 0;
        }
    }
}

static void poly_finish(struct poly1305 *p, u8 mac[16])
{
    if (p->used)
    {
        p->buffer[p->used++] = 1;
        while (p->used < 16)
            p->buffer[p->used++] = 0;
        poly_block(p, p->buffer, 0);
    }

    u32 h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4], c;

    c = h1 >> 26; h1 &= 0x3ffffff; h2 += c;
    c = h2 >> 26; h2 &= 0x3ffffff; h3 += c;
    c = h3 >> 26; h3 &= 0x3ffffff; h4 += c;
    c = h4 >> 26; h4 &= 0x3ffffff; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;

    u32 g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
    u32 g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
    u32 g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
    u32 g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
    u32 g4 = h4 + c - (1u << 26);

    u32 mask = (g4 >> 31) - 1;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0;
    h1 = (h1 & mask) | g1;
    h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3;
    h4 = (h4 & mask) | g4;

    h0 = (h0 | (h1 << 26));
    h1 = ((h1 >> 6) | (h2 << 20));
    h2 = ((h2 >> 12) | (h3 << 14));
    h3 = ((h3 >> 18) | (h4 << 8));

    u64 f;
    f = (u64)h0 + p->pad[0]; h0 = (u32)f;
    f = (u64)h1 + p->pad[1] + (f >> 32); h1 = (u32)f;
    f = (u64)h2 + p->pad[2] + (f >> 32); h2 = (u32)f;
    f = (u64)h3 + p->pad[3] + (f >> 32); h3 = (u32)f;

    put_le32(mac + 0, h0);
    put_le32(mac + 4, h1);
    put_le32(mac + 8, h2);
    put_le32(mac + 12, h3);
}

static void poly_pad16(struct poly1305 *p, int n)
{
    static const u8 zero[16] = { 0 };
    if (n % 16)
        poly_update(p, zero, 16 - n % 16);
}

static void chacha_poly_tag(const u8 key[32], const u8 nonce[12], const u8 *aad, int aad_len,
                            const u8 *ct, int ct_len, u8 tag[16])
{
    u8 block[64], lens[16];
    struct poly1305 p;

    chacha20_block(key, 0, nonce, block);
    poly_init(&p, block);
    poly_update(&p, aad, aad_len);
    poly_pad16(&p, aad_len);
    poly_update(&p, ct, ct_len);
    poly_pad16(&p, ct_len);

    for (int i = 0; i < 16; i++)
        lens[i] = 0;
    put_le32(lens, (u32)aad_len);
    put_le32(lens + 8, (u32)ct_len);
    poly_update(&p, lens, 16);
    poly_finish(&p, tag);
    wipe(block, 64);
}

/* Encrypt in place and write the 16-byte tag after the data. */
void chacha20_poly1305_seal(const u8 key[32], const u8 nonce[12], const u8 *aad, int aad_len,
                            u8 *data, int length)
{
    chacha20_xor(key, 1, nonce, data, length);
    chacha_poly_tag(key, nonce, aad, aad_len, data, length, data + length);
}

/* Check the tag and decrypt in place. 1 = genuine. */
int chacha20_poly1305_open(const u8 key[32], const u8 nonce[12], const u8 *aad, int aad_len,
                           u8 *data, int length)
{
    u8 tag[16];
    int diff = 0;

    if (length < 16)
        return 0;

    length -= 16;
    chacha_poly_tag(key, nonce, aad, aad_len, data, length, tag);

    for (int i = 0; i < 16; i++)
        diff |= tag[i] ^ data[length + i];

    if (diff)
        return 0;

    chacha20_xor(key, 1, nonce, data, length);
    return 1;
}


/* ========================================
   AES-128 and GCM
   ======================================== */

static const u8 sbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
};

static u8 xtime(u8 x) { return (u8)((x << 1) ^ ((x >> 7) * 0x1b)); }

static void aes_expand(const u8 key[16], u8 rk[176])
{
    static const u8 rcon[10] = { 1, 2, 4, 8, 16, 32, 64, 128, 0x1b, 0x36 };

    mcopy(rk, key, 16);

    for (int i = 4; i < 44; i++)
    {
        u8 t[4];
        mcopy(t, rk + 4 * (i - 1), 4);

        if (i % 4 == 0)
        {
            u8 a = t[0];
            t[0] = (u8)(sbox[t[1]] ^ rcon[i / 4 - 1]);
            t[1] = sbox[t[2]];
            t[2] = sbox[t[3]];
            t[3] = sbox[a];
        }

        for (int j = 0; j < 4; j++)
            rk[4 * i + j] = rk[4 * (i - 4) + j] ^ t[j];
    }
}

static void aes_encrypt(const u8 rk[176], const u8 in[16], u8 out[16])
{
    u8 s[16];

    for (int i = 0; i < 16; i++)
        s[i] = in[i] ^ rk[i];

    for (int round = 1; round <= 10; round++)
    {
        u8 t[16];

        /* SubBytes + ShiftRows */
        for (int c = 0; c < 4; c++)
            for (int r = 0; r < 4; r++)
                t[4 * c + r] = sbox[s[4 * ((c + r) % 4) + r]];

        /* MixColumns (not in the last round) */
        if (round < 10)
        {
            for (int c = 0; c < 4; c++)
            {
                u8 *col = t + 4 * c;
                u8 a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
                u8 all = a0 ^ a1 ^ a2 ^ a3;

                col[0] ^= all ^ xtime(a0 ^ a1);
                col[1] ^= all ^ xtime(a1 ^ a2);
                col[2] ^= all ^ xtime(a2 ^ a3);
                col[3] ^= all ^ xtime(a3 ^ a0);
            }
        }

        for (int i = 0; i < 16; i++)
            s[i] = t[i] ^ rk[16 * round + i];
    }

    mcopy(out, s, 16);
}

/* GHASH multiply: x = x * h in GF(2^128). */
static void gf_mul(u8 x[16], const u8 h[16])
{
    u8 z[16], v[16];

    for (int i = 0; i < 16; i++)
    {
        z[i] = 0;
        v[i] = h[i];
    }

    for (int i = 0; i < 128; i++)
    {
        if (x[i / 8] & (0x80 >> (i % 8)))
            for (int j = 0; j < 16; j++)
                z[j] ^= v[j];

        int lsb = v[15] & 1;
        for (int j = 15; j > 0; j--)
            v[j] = (u8)((v[j] >> 1) | (v[j - 1] << 7));
        v[0] >>= 1;
        if (lsb)
            v[0] ^= 0xe1;
    }

    mcopy(x, z, 16);
}

static void ghash_update(u8 y[16], const u8 h[16], const u8 *data, int n)
{
    for (int i = 0; i < n; i += 16)
    {
        int k = n - i < 16 ? n - i : 16;
        for (int j = 0; j < k; j++)
            y[j] ^= data[i + j];
        gf_mul(y, h);
    }
}

static void gcm_ctr(const u8 rk[176], const u8 iv[12], u32 counter, u8 *data, int n)
{
    u8 block[16], stream[16];

    mcopy(block, iv, 12);

    for (int i = 0; i < n; i += 16, counter++)
    {
        block[12] = (u8)(counter >> 24);
        block[13] = (u8)(counter >> 16);
        block[14] = (u8)(counter >> 8);
        block[15] = (u8)counter;
        aes_encrypt(rk, block, stream);

        int k = n - i < 16 ? n - i : 16;
        for (int j = 0; j < k; j++)
            data[i + j] ^= stream[j];
    }
}

static void gcm_tag(const u8 rk[176], const u8 iv[12], const u8 *aad, int aad_len,
                    const u8 *ct, int ct_len, u8 tag[16])
{
    u8 h[16] = { 0 }, y[16] = { 0 }, lens[16] = { 0 };

    aes_encrypt(rk, h, h);
    ghash_update(y, h, aad, aad_len);
    ghash_update(y, h, ct, ct_len);

    u64 a = (u64)aad_len * 8, c = (u64)ct_len * 8;
    for (int i = 0; i < 8; i++)
    {
        lens[7 - i] = (u8)(a >> (8 * i));
        lens[15 - i] = (u8)(c >> (8 * i));
    }
    ghash_update(y, h, lens, 16);

    u8 j0[16];
    mcopy(j0, iv, 12);
    j0[12] = j0[13] = j0[14] = 0;
    j0[15] = 1;
    aes_encrypt(rk, j0, j0);

    for (int i = 0; i < 16; i++)
        tag[i] = y[i] ^ j0[i];
}

void aes128_gcm_seal(const u8 key[16], const u8 iv[12], const u8 *aad, int aad_len, u8 *data, int length)
{
    u8 rk[176];

    aes_expand(key, rk);
    gcm_ctr(rk, iv, 2, data, length);
    gcm_tag(rk, iv, aad, aad_len, data, length, data + length);
    wipe(rk, 176);
}

int aes128_gcm_open(const u8 key[16], const u8 iv[12], const u8 *aad, int aad_len, u8 *data, int length)
{
    u8 rk[176], tag[16];
    int diff = 0;

    if (length < 16)
        return 0;

    length -= 16;
    aes_expand(key, rk);
    gcm_tag(rk, iv, aad, aad_len, data, length, tag);

    for (int i = 0; i < 16; i++)
        diff |= tag[i] ^ data[length + i];

    if (!diff)
        gcm_ctr(rk, iv, 2, data, length);

    wipe(rk, 176);
    return !diff;
}

/*
 * MatrixOS certificate checking (for https)
 *
 * Everything needed to decide whether a site's certificate is real:
 *
 *   - SHA-384 / SHA-512
 *   - big numbers (Montgomery multiplication) for RSA, PKCS#1 v1.5 and PSS
 *   - elliptic curves P-256 and P-384 for ECDSA
 *   - a DER / X.509 reader
 *   - the chain: site -> intermediates -> one of the roots MatrixOS trusts
 *     (assets/roots.bin, Mozilla's list, kept on the disk), dates, and the
 *     site's name
 */
#ifdef PKI_HOST
#include "pki_host.h"
#else
#include "../include/tls.h"
#endif

typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;

static void pcopy(void *d, const void *s, int n) { u8 *a = d; const u8 *b = s; while (n-- > 0) *a++ = *b++; }
static void pzero(void *d, int n) { u8 *a = d; while (n-- > 0) *a++ = 0; }
static int pdiff(const void *x, const void *y, int n)
{
    const u8 *a = x, *b = y;
    int d = 0;
    while (n-- > 0)
        d |= *a++ ^ *b++;
    return d;
}

static void reason_set(char *out, int max, const char *text)
{
    int i = 0;
    if (!out || max <= 0)
        return;
    for (; text[i] && i < max - 1; i++)
        out[i] = text[i];
    out[i] = 0;
}


/* ==================== SHA-512 and SHA-384 ==================== */

struct sha512
{
    u64 h[8];
    u64 length;
    u8 buf[128];
    int used;
};

static const u64 K512[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL,
};

static u64 ror64(u64 x, int n) { return (x >> n) | (x << (64 - n)); }

static void sha512_block(struct sha512 *s, const u8 *p)
{
    u64 w[80], a, b, c, d, e, f, g, h;

    for (int i = 0; i < 16; i++)
    {
        w[i] = 0;
        for (int k = 0; k < 8; k++)
            w[i] = (w[i] << 8) | p[i * 8 + k];
    }
    for (int i = 16; i < 80; i++)
    {
        u64 s0 = ror64(w[i - 15], 1) ^ ror64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        u64 s1 = ror64(w[i - 2], 19) ^ ror64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3];
    e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];

    for (int i = 0; i < 80; i++)
    {
        u64 t1 = h + (ror64(e, 14) ^ ror64(e, 18) ^ ror64(e, 41)) + ((e & f) ^ (~e & g)) + K512[i] + w[i];
        u64 t2 = (ror64(a, 28) ^ ror64(a, 34) ^ ror64(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }

    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha512_init(struct sha512 *s, int bits384)
{
    static const u64 iv512[8] = {
        0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
        0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL };
    static const u64 iv384[8] = {
        0xcbbb9d5dc1059ed8ULL, 0x629a292a367cd507ULL, 0x9159015a3070dd17ULL, 0x152fecd8f70e5939ULL,
        0x67332667ffc00b31ULL, 0x8eb44a8768581511ULL, 0xdb0c2e0d64f98fa7ULL, 0x47b5481dbefa4fa4ULL };

    for (int i = 0; i < 8; i++)
        s->h[i] = bits384 ? iv384[i] : iv512[i];
    s->length = 0;
    s->used = 0;
}

static void sha512_update(struct sha512 *s, const u8 *p, int n)
{
    s->length += (u64)n;
    while (n > 0)
    {
        int take = 128 - s->used < n ? 128 - s->used : n;
        pcopy(s->buf + s->used, p, take);
        s->used += take;
        p += take;
        n -= take;
        if (s->used == 128)
        {
            sha512_block(s, s->buf);
            s->used = 0;
        }
    }
}

static void sha512_final(struct sha512 *s, u8 *out, int out_len)
{
    u64 bits = s->length * 8;
    u8 pad = 0x80;

    sha512_update(s, &pad, 1);
    pad = 0;
    while (s->used != 112)
        sha512_update(s, &pad, 1);
    u8 len[16] = { 0 };
    for (int i = 0; i < 8; i++)
        len[15 - i] = (u8)(bits >> (i * 8));
    sha512_update(s, len, 16);

    for (int i = 0; i < out_len; i++)
        out[i] = (u8)(s->h[i / 8] >> (56 - 8 * (i % 8)));
}

/* hash: 1 = SHA-256, 2 = SHA-384, 3 = SHA-512. Returns the length. */
static int digest(int hash, const u8 *data, int n, u8 *out)
{
    if (hash == 1)
    {
        struct sha256_context c;
        sha256_init(&c);
        sha256_update(&c, data, (unsigned int)n);
        sha256_final(&c, out);
        return 32;
    }

    struct sha512 s;
    sha512_init(&s, hash == 2);
    sha512_update(&s, data, n);
    sha512_final(&s, out, hash == 2 ? 48 : 64);
    return hash == 2 ? 48 : 64;
}

int pki_sha384_test(const u8 *data, int n, u8 out[48]) { return digest(2, data, n, out); }
int pki_sha512_test(const u8 *data, int n, u8 out[64]) { return digest(3, data, n, out); }


/* ==================== big numbers ==================== */

#define LIMBS 130                       /* up to 4160 bits (RSA-4096) */

struct mont
{
    int n;                              /* limbs */
    u32 m[LIMBS];                       /* the modulus (odd) */
    u32 minv;                           /* -m^-1 mod 2^32 */
    u32 rr[LIMBS];                      /* R^2 mod m */
};

/* Big-endian bytes -> n limbs (little-endian). */
static void bn_from(u32 *a, int n, const u8 *b, int len)
{
    for (int i = 0; i < n; i++)
        a[i] = 0;
    for (int i = 0; i < len; i++)
    {
        int bit = (len - 1 - i) * 8;
        if (bit / 32 < n)
            a[bit / 32] |= (u32)b[i] << (bit % 32);
    }
}

static void bn_to(u8 *b, int len, const u32 *a, int n)
{
    for (int i = 0; i < len; i++)
    {
        int bit = (len - 1 - i) * 8;
        b[i] = bit / 32 < n ? (u8)(a[bit / 32] >> (bit % 32)) : 0;
    }
}

static int bn_cmp(const u32 *a, const u32 *b, int n)
{
    for (int i = n - 1; i >= 0; i--)
        if (a[i] != b[i])
            return a[i] > b[i] ? 1 : -1;
    return 0;
}

static int bn_is_zero(const u32 *a, int n)
{
    u32 x = 0;
    for (int i = 0; i < n; i++)
        x |= a[i];
    return x == 0;
}

static u32 bn_sub(u32 *r, const u32 *a, const u32 *b, int n)
{
    u64 borrow = 0;
    for (int i = 0; i < n; i++)
    {
        u64 d = (u64)a[i] - b[i] - borrow;
        r[i] = (u32)d;
        borrow = (d >> 32) & 1;
    }
    return (u32)borrow;
}

static u32 bn_add(u32 *r, const u32 *a, const u32 *b, int n)
{
    u64 carry = 0;
    for (int i = 0; i < n; i++)
    {
        u64 s = (u64)a[i] + b[i] + carry;
        r[i] = (u32)s;
        carry = s >> 32;
    }
    return (u32)carry;
}

static void mont_mul(const struct mont *M, u32 *out, const u32 *a, const u32 *b)
{
    int n = M->n;
    u32 t[LIMBS + 2];

    for (int i = 0; i < n + 2; i++)
        t[i] = 0;

    for (int i = 0; i < n; i++)
    {
        u64 c = 0, s;
        for (int j = 0; j < n; j++)
        {
            s = (u64)t[j] + (u64)a[j] * b[i] + c;
            t[j] = (u32)s;
            c = s >> 32;
        }
        s = (u64)t[n] + c;
        t[n] = (u32)s;
        t[n + 1] = (u32)(s >> 32);

        u32 m = t[0] * M->minv;
        s = (u64)t[0] + (u64)m * M->m[0];
        c = s >> 32;
        for (int j = 1; j < n; j++)
        {
            s = (u64)t[j] + (u64)m * M->m[j] + c;
            t[j - 1] = (u32)s;
            c = s >> 32;
        }
        s = (u64)t[n] + c;
        t[n - 1] = (u32)s;
        t[n] = t[n + 1] + (u32)(s >> 32);
    }

    if (t[n] || bn_cmp(t, M->m, n) >= 0)
        bn_sub(t, t, M->m, n);
    for (int i = 0; i < n; i++)
        out[i] = t[i];
}

/* Set up for modulus m (big-endian bytes, odd). n limbs. */
static int mont_init(struct mont *M, const u8 *m, int len, int n)
{
    if (n > LIMBS || len <= 0 || !(m[len - 1] & 1))
        return 0;

    M->n = n;
    bn_from(M->m, n, m, len);

    u32 x = 1, m0 = M->m[0];
    for (int i = 0; i < 5; i++)
        x *= 2 - m0 * x;
    M->minv = (u32)0 - x;

    /* R^2 mod m: double 1 again and again (2 * 32 * n times). */
    u32 *r = M->rr;
    for (int i = 0; i < n; i++)
        r[i] = 0;
    r[0] = 1;
    for (int k = 0; k < 64 * n; k++)
    {
        u32 top = r[n - 1] >> 31;
        for (int i = n - 1; i > 0; i--)
            r[i] = (r[i] << 1) | (r[i - 1] >> 31);
        r[0] <<= 1;
        if (top || bn_cmp(r, M->m, n) >= 0)
            bn_sub(r, r, M->m, n);
    }
    return 1;
}

static void to_mont(const struct mont *M, u32 *out, const u32 *a) { mont_mul(M, out, a, M->rr); }

static void from_mont(const struct mont *M, u32 *out, const u32 *a)
{
    u32 one[LIMBS];
    for (int i = 0; i < M->n; i++)
        one[i] = 0;
    one[0] = 1;
    mont_mul(M, out, a, one);
}

/* out = base^exp (Montgomery form in and out). */
static void mont_pow(const struct mont *M, u32 *out, const u32 *base, const u8 *exp, int exp_len)
{
    u32 acc[LIMBS], one[LIMBS];
    int started = 0;

    for (int i = 0; i < M->n; i++)
        one[i] = 0;
    one[0] = 1;
    to_mont(M, acc, one);

    for (int i = 0; i < exp_len; i++)
        for (int bit = 7; bit >= 0; bit--)
        {
            if (started)
                mont_mul(M, acc, acc, acc);
            if (exp[i] >> bit & 1)
            {
                mont_mul(M, acc, acc, base);
                started = 1;
            }
        }

    for (int i = 0; i < M->n; i++)
        out[i] = acc[i];
}


/* ==================== DER ==================== */

struct der
{
    const u8 *p, *end;
};

/* Read one element: its tag and contents. 0 at the end or on bad data. */
static int der_next(struct der *d, int *tag, const u8 **content, int *len)
{
    if (d->p + 2 > d->end)
        return 0;

    *tag = *d->p++;
    int l = *d->p++;

    if (l & 0x80)
    {
        int k = l & 0x7F;
        if (k < 1 || k > 3 || d->p + k > d->end)
            return 0;
        l = 0;
        while (k--)
            l = (l << 8) | *d->p++;
    }
    if (l < 0 || d->p + l > d->end)
        return 0;

    *content = d->p;
    *len = l;
    d->p += l;
    return 1;
}

/* Expect an element with this tag; its contents become `inner`. */
static int der_expect(struct der *d, int want, struct der *inner)
{
    int tag, len;
    const u8 *c;

    if (!der_next(d, &tag, &c, &len) || tag != want)
        return 0;
    if (inner)
    {
        inner->p = c;
        inner->end = c + len;
    }
    return 1;
}

static int same_oid(const u8 *c, int len, const u8 *oid, int oid_len)
{
    return len == oid_len && !pdiff(c, oid, len);
}

static const u8 OID_RSA[] = { 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01 };
static const u8 OID_RSA_SHA256[] = { 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0B };
static const u8 OID_RSA_SHA384[] = { 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0C };
static const u8 OID_RSA_SHA512[] = { 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x0D };
static const u8 OID_EC_KEY[] = { 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01 };
static const u8 OID_ECDSA_SHA256[] = { 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02 };
static const u8 OID_ECDSA_SHA384[] = { 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x03 };
static const u8 OID_ECDSA_SHA512[] = { 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x04 };
static const u8 OID_P256[] = { 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07 };
static const u8 OID_P384[] = { 0x2B, 0x81, 0x04, 0x00, 0x22 };
static const u8 OID_SAN[] = { 0x55, 0x1D, 0x11 };
static const u8 OID_BASIC[] = { 0x55, 0x1D, 0x13 };
static const u8 OID_CN[] = { 0x55, 0x04, 0x03 };

#define OID_IS(c, l, o) same_oid(c, l, o, (int)sizeof(o))


/* ==================== public keys ==================== */

enum { KEY_NONE, KEY_RSA, KEY_P256, KEY_P384 };

struct pubkey
{
    int type;
    const u8 *n, *e;                    /* RSA: modulus and exponent (big-endian, no leading 0) */
    int n_len, e_len;
    const u8 *point;                    /* EC: 04 || X || Y */
    int point_len;
};

/* SubjectPublicKeyInfo (DER) -> key (pointing into the DER). */
static int parse_spki(const u8 *spki, int len, struct pubkey *k)
{
    struct der d = { spki, spki + len }, seq, alg, bits;
    int tag, l;
    const u8 *c;

    pzero(k, sizeof(*k));
    if (!der_expect(&d, 0x30, &seq) || !der_expect(&seq, 0x30, &alg))
        return 0;
    if (!der_next(&alg, &tag, &c, &l) || tag != 0x06)
        return 0;

    if (OID_IS(c, l, OID_RSA))
    {
        if (!der_expect(&seq, 0x03, &bits) || bits.p >= bits.end || *bits.p != 0)
            return 0;
        bits.p++;
        struct der rsa;
        if (!der_expect(&bits, 0x30, &rsa))
            return 0;
        if (!der_next(&rsa, &tag, &c, &l) || tag != 0x02)
            return 0;
        while (l > 0 && *c == 0) { c++; l--; }
        k->n = c;
        k->n_len = l;
        if (!der_next(&rsa, &tag, &c, &l) || tag != 0x02)
            return 0;
        while (l > 0 && *c == 0) { c++; l--; }
        k->e = c;
        k->e_len = l;
        if (k->n_len < 128 || k->n_len > 512 || k->e_len < 1 || k->e_len > 8)
            return 0;               /* RSA under 1024 bits isn't trusted */
        k->type = KEY_RSA;
        return 1;
    }

    if (OID_IS(c, l, OID_EC_KEY))
    {
        if (!der_next(&alg, &tag, &c, &l) || tag != 0x06)
            return 0;
        int type = OID_IS(c, l, OID_P256) ? KEY_P256 : OID_IS(c, l, OID_P384) ? KEY_P384 : 0;
        if (!type || !der_expect(&seq, 0x03, &bits) || bits.p >= bits.end || *bits.p != 0)
            return 0;
        bits.p++;
        int size = type == KEY_P256 ? 32 : 48;
        if (bits.end - bits.p != 1 + 2 * size || bits.p[0] != 4)
            return 0;
        k->type = type;
        k->point = bits.p;
        k->point_len = 1 + 2 * size;
        return 1;
    }

    return 0;
}


/* ==================== RSA ==================== */

/* s^e mod n -> em (n_len bytes). */
static int rsa_public(const struct pubkey *k, const u8 *sig, int sig_len, u8 *em)
{
    static struct mont M;
    int n = (k->n_len + 3) / 4;

    if (sig_len != k->n_len || !mont_init(&M, k->n, k->n_len, n))
        return 0;

    u32 s[LIMBS], x[LIMBS], r[LIMBS];
    bn_from(s, n, sig, sig_len);
    if (bn_cmp(s, M.m, n) >= 0)
        return 0;

    to_mont(&M, x, s);
    mont_pow(&M, r, x, k->e, k->e_len);
    from_mont(&M, r, r);
    bn_to(em, k->n_len, r, n);
    return 1;
}

static const u8 DI_SHA256[] = { 0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20 };
static const u8 DI_SHA384[] = { 0x30, 0x41, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30 };
static const u8 DI_SHA512[] = { 0x30, 0x51, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x03, 0x05, 0x00, 0x04, 0x40 };

/* RSA PKCS#1 v1.5 with SHA-256/384/512 (hash = 1, 2, 3). */
static int rsa_pkcs1_verify(const struct pubkey *k, int hash, const u8 *msg, int len, const u8 *sig, int sig_len)
{
    static u8 em[512];
    u8 h[64];
    int hl = digest(hash, msg, len, h);
    const u8 *di = hash == 1 ? DI_SHA256 : hash == 2 ? DI_SHA384 : DI_SHA512;
    int dil = 19;

    if (!rsa_public(k, sig, sig_len, em))
        return 0;

    int kl = k->n_len, ps = kl - 3 - dil - hl;
    if (ps < 8 || em[0] != 0 || em[1] != 1 || em[2 + ps] != 0)
        return 0;
    for (int i = 0; i < ps; i++)
        if (em[2 + i] != 0xFF)
            return 0;
    return !pdiff(em + 3 + ps, di, dil) && !pdiff(em + 3 + ps + dil, h, hl);
}

/* RSA-PSS with MGF1, salt as long as the hash. */
static int rsa_pss_verify(const struct pubkey *k, int hash, const u8 *msg, int len, const u8 *sig, int sig_len)
{
    static u8 em[512], db[512];
    u8 mh[64], h2[64];
    int hl = digest(hash, msg, len, mh);

    if (!rsa_public(k, sig, sig_len, em))
        return 0;

    /* The modulus's bit length decides emLen. */
    int bits = k->n_len * 8;
    u8 top = k->n[0];
    while (!(top & 0x80)) { top <<= 1; bits--; }
    int embits = bits - 1, emlen = (embits + 7) / 8;
    const u8 *e = em + (k->n_len - emlen);
    if (k->n_len - emlen == 1 && em[0] != 0)
        return 0;

    if (emlen < hl * 2 + 2 || e[emlen - 1] != 0xBC)
        return 0;
    int dblen = emlen - hl - 1;
    const u8 *H = e + dblen;
    if (e[0] & (u8)(0xFF << (8 - (8 * emlen - embits))) && 8 * emlen != embits)
        return 0;

    /* db = maskedDB xor MGF1(H) */
    u8 block[64 + 4], mask[64];
    for (int done = 0, counter = 0; done < dblen; counter++)
    {
        pcopy(block, H, hl);
        block[hl] = (u8)(counter >> 24); block[hl + 1] = (u8)(counter >> 16);
        block[hl + 2] = (u8)(counter >> 8); block[hl + 3] = (u8)counter;
        digest(hash, block, hl + 4, mask);
        for (int i = 0; i < hl && done < dblen; i++, done++)
            db[done] = e[done] ^ mask[i];
    }
    db[0] &= (u8)(0xFF >> (8 * emlen - embits));

    int ps = dblen - hl - 1;
    for (int i = 0; i < ps; i++)
        if (db[i])
            return 0;
    if (db[ps] != 1)
        return 0;

    /* M' = 8 zeros || mHash || salt */
    u8 mp[8 + 64 + 64];
    pzero(mp, 8);
    pcopy(mp + 8, mh, hl);
    pcopy(mp + 8 + hl, db + ps + 1, hl);
    digest(hash, mp, 8 + 2 * hl, h2);
    return !pdiff(h2, H, hl);
}


/* ==================== elliptic curves (P-256, P-384) ==================== */

struct curve
{
    int size, limbs;
    struct mont p, n;                   /* field and group order */
    u32 b[12], gx[12], gy[12];          /* in Montgomery form (mod p) */
    u32 three[12];
    int ready;
};

static struct curve p256, p384;

static const u8 P256_P[] = {
    0xff,0xff,0xff,0xff,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff };
static const u8 P256_N[] = {
    0xff,0xff,0xff,0xff,0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xbc,0xe6,0xfa,0xad,0xa7,0x17,0x9e,0x84,0xf3,0xb9,0xca,0xc2,0xfc,0x63,0x25,0x51 };
static const u8 P256_B[] = {
    0x5a,0xc6,0x35,0xd8,0xaa,0x3a,0x93,0xe7,0xb3,0xeb,0xbd,0x55,0x76,0x98,0x86,0xbc,
    0x65,0x1d,0x06,0xb0,0xcc,0x53,0xb0,0xf6,0x3b,0xce,0x3c,0x3e,0x27,0xd2,0x60,0x4b };
static const u8 P256_GX[] = {
    0x6b,0x17,0xd1,0xf2,0xe1,0x2c,0x42,0x47,0xf8,0xbc,0xe6,0xe5,0x63,0xa4,0x40,0xf2,
    0x77,0x03,0x7d,0x81,0x2d,0xeb,0x33,0xa0,0xf4,0xa1,0x39,0x45,0xd8,0x98,0xc2,0x96 };
static const u8 P256_GY[] = {
    0x4f,0xe3,0x42,0xe2,0xfe,0x1a,0x7f,0x9b,0x8e,0xe7,0xeb,0x4a,0x7c,0x0f,0x9e,0x16,
    0x2b,0xce,0x33,0x57,0x6b,0x31,0x5e,0xce,0xcb,0xb6,0x40,0x68,0x37,0xbf,0x51,0xf5 };

static const u8 P384_P[] = {
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xfe,
    0xff,0xff,0xff,0xff,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff };
static const u8 P384_N[] = {
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xc7,0x63,0x4d,0x81,0xf4,0x37,0x2d,0xdf,
    0x58,0x1a,0x0d,0xb2,0x48,0xb0,0xa7,0x7a,0xec,0xec,0x19,0x6a,0xcc,0xc5,0x29,0x73 };
static const u8 P384_B[] = {
    0xb3,0x31,0x2f,0xa7,0xe2,0x3e,0xe7,0xe4,0x98,0x8e,0x05,0x6b,0xe3,0xf8,0x2d,0x19,
    0x18,0x1d,0x9c,0x6e,0xfe,0x81,0x41,0x12,0x03,0x14,0x08,0x8f,0x50,0x13,0x87,0x5a,
    0xc6,0x56,0x39,0x8d,0x8a,0x2e,0xd1,0x9d,0x2a,0x85,0xc8,0xed,0xd3,0xec,0x2a,0xef };
static const u8 P384_GX[] = {
    0xaa,0x87,0xca,0x22,0xbe,0x8b,0x05,0x37,0x8e,0xb1,0xc7,0x1e,0xf3,0x20,0xad,0x74,
    0x6e,0x1d,0x3b,0x62,0x8b,0xa7,0x9b,0x98,0x59,0xf7,0x41,0xe0,0x82,0x54,0x2a,0x38,
    0x55,0x02,0xf2,0x5d,0xbf,0x55,0x29,0x6c,0x3a,0x54,0x5e,0x38,0x72,0x76,0x0a,0xb7 };
static const u8 P384_GY[] = {
    0x36,0x17,0xde,0x4a,0x96,0x26,0x2c,0x6f,0x5d,0x9e,0x98,0xbf,0x92,0x92,0xdc,0x29,
    0xf8,0xf4,0x1d,0xbd,0x28,0x9a,0x14,0x7c,0xe9,0xda,0x31,0x13,0xb5,0xf0,0xb8,0xc0,
    0x0a,0x60,0xb1,0xce,0x1d,0x7e,0x81,0x9d,0x7a,0x43,0x1d,0x7c,0x90,0xea,0x0e,0x5f };

static struct curve *get_curve(int type)
{
    struct curve *c = type == KEY_P256 ? &p256 : &p384;

    if (!c->ready)
    {
        int size = type == KEY_P256 ? 32 : 48, n = size / 4;
        u32 t[12];

        c->size = size;
        c->limbs = n;
        mont_init(&c->p, type == KEY_P256 ? P256_P : P384_P, size, n);
        mont_init(&c->n, type == KEY_P256 ? P256_N : P384_N, size, n);
        bn_from(t, n, type == KEY_P256 ? P256_B : P384_B, size);
        to_mont(&c->p, c->b, t);
        bn_from(t, n, type == KEY_P256 ? P256_GX : P384_GX, size);
        to_mont(&c->p, c->gx, t);
        bn_from(t, n, type == KEY_P256 ? P256_GY : P384_GY, size);
        to_mont(&c->p, c->gy, t);
        pzero(t, sizeof(t));
        t[0] = 3;
        to_mont(&c->p, c->three, t);
        c->ready = 1;
    }
    return c;
}

/* Field: a + b, a - b (mod p), on Montgomery-form numbers. */
static void f_add(const struct curve *c, u32 *r, const u32 *a, const u32 *b)
{
    int n = c->limbs;
    u32 carry = bn_add(r, a, b, n);
    if (carry || bn_cmp(r, c->p.m, n) >= 0)
        bn_sub(r, r, c->p.m, n);
}

static void f_sub(const struct curve *c, u32 *r, const u32 *a, const u32 *b)
{
    int n = c->limbs;
    if (bn_sub(r, a, b, n))
        bn_add(r, r, c->p.m, n);
}

static void f_mul(const struct curve *c, u32 *r, const u32 *a, const u32 *b) { mont_mul(&c->p, r, a, b); }

struct point
{
    u32 x[12], y[12], z[12];
    int inf;
};

static void p_double(const struct curve *c, struct point *r, const struct point *p)
{
    u32 delta[12], gamma[12], beta[12], alpha[12], t1[12], t2[12];

    if (p->inf || bn_is_zero(p->y, c->limbs))
    {
        r->inf = 1;
        return;
    }

    f_mul(c, delta, p->z, p->z);
    f_mul(c, gamma, p->y, p->y);
    f_mul(c, beta, p->x, gamma);
    f_sub(c, t1, p->x, delta);
    f_add(c, t2, p->x, delta);
    f_mul(c, alpha, t1, t2);
    f_mul(c, alpha, alpha, c->three);

    struct point o;
    u32 b4[12], b8[12];
    f_add(c, b4, beta, beta);
    f_add(c, b4, b4, b4);
    f_add(c, b8, b4, b4);

    f_mul(c, o.x, alpha, alpha);
    f_sub(c, o.x, o.x, b8);

    f_add(c, t1, p->y, p->z);
    f_mul(c, t1, t1, t1);
    f_sub(c, t1, t1, gamma);
    f_sub(c, o.z, t1, delta);

    f_sub(c, t1, b4, o.x);
    f_mul(c, t1, alpha, t1);
    f_mul(c, t2, gamma, gamma);
    f_add(c, t2, t2, t2);
    f_add(c, t2, t2, t2);
    f_add(c, t2, t2, t2);
    f_sub(c, o.y, t1, t2);
    o.inf = 0;
    *r = o;
}

static void p_add(const struct curve *c, struct point *r, const struct point *p, const struct point *q)
{
    if (p->inf)
    {
        *r = *q;
        return;
    }
    if (q->inf)
    {
        *r = *p;
        return;
    }

    u32 z1z1[12], z2z2[12], u1[12], u2[12], s1[12], s2[12], h[12], i[12], j[12], rr[12], v[12], t[12];

    f_mul(c, z1z1, p->z, p->z);
    f_mul(c, z2z2, q->z, q->z);
    f_mul(c, u1, p->x, z2z2);
    f_mul(c, u2, q->x, z1z1);
    f_mul(c, s1, p->y, q->z);
    f_mul(c, s1, s1, z2z2);
    f_mul(c, s2, q->y, p->z);
    f_mul(c, s2, s2, z1z1);
    f_sub(c, h, u2, u1);
    f_sub(c, rr, s2, s1);

    if (bn_is_zero(h, c->limbs))
    {
        if (bn_is_zero(rr, c->limbs))
            p_double(c, r, p);
        else
            r->inf = 1;
        return;
    }

    f_add(c, rr, rr, rr);
    f_add(c, i, h, h);
    f_mul(c, i, i, i);
    f_mul(c, j, h, i);
    f_mul(c, v, u1, i);

    struct point o;
    f_mul(c, o.x, rr, rr);
    f_sub(c, o.x, o.x, j);
    f_sub(c, o.x, o.x, v);
    f_sub(c, o.x, o.x, v);

    f_sub(c, t, v, o.x);
    f_mul(c, o.y, rr, t);
    f_mul(c, t, s1, j);
    f_add(c, t, t, t);
    f_sub(c, o.y, o.y, t);

    f_add(c, t, p->z, q->z);
    f_mul(c, t, t, t);
    f_sub(c, t, t, z1z1);
    f_sub(c, t, t, z2z2);
    f_mul(c, o.z, t, h);
    o.inf = 0;
    *r = o;
}

/* k * P, k as big-endian bytes. */
static void p_mul(const struct curve *c, struct point *r, const struct point *p, const u8 *k, int len)
{
    struct point acc;
    acc.inf = 1;

    for (int i = 0; i < len; i++)
        for (int bit = 7; bit >= 0; bit--)
        {
            p_double(c, &acc, &acc);
            if (k[i] >> bit & 1)
                p_add(c, &acc, &acc, p);
        }
    *r = acc;
}

static int ecdsa_verify(int type, const u8 *point, const u8 *hash, int hash_len, const u8 *r_be, int r_len,
                        const u8 *s_be, int s_len)
{
    struct curve *c = get_curve(type);
    int n = c->limbs, size = c->size;
    u32 r[12], s[12], e[12], t[12];

    while (r_len > 0 && *r_be == 0) { r_be++; r_len--; }
    while (s_len > 0 && *s_be == 0) { s_be++; s_len--; }
    if (r_len > size || s_len > size || !r_len || !s_len)
        return 0;

    bn_from(r, n, r_be, r_len);
    bn_from(s, n, s_be, s_len);
    if (bn_cmp(r, c->n.m, n) >= 0 || bn_cmp(s, c->n.m, n) >= 0)
        return 0;

    /* e: the leftmost bits of the hash (both curves' orders are whole bytes long). */
    bn_from(e, n, hash, hash_len < size ? hash_len : size);
    if (bn_cmp(e, c->n.m, n) >= 0)
        bn_sub(e, e, c->n.m, n);

    /* w = s^-1 = s^(n-2) mod n */
    u8 nm2[48];
    u32 two[12] = { 2 }, nm2l[12];
    bn_sub(nm2l, c->n.m, two, n);
    bn_to(nm2, size, nm2l, n);

    u32 sm[12], w[12], em[12], rm[12], u1[12], u2[12];
    to_mont(&c->n, sm, s);
    mont_pow(&c->n, w, sm, nm2, size);
    to_mont(&c->n, em, e);
    to_mont(&c->n, rm, r);
    mont_mul(&c->n, u1, em, w);
    mont_mul(&c->n, u2, rm, w);
    from_mont(&c->n, u1, u1);
    from_mont(&c->n, u2, u2);

    u8 u1b[48], u2b[48];
    bn_to(u1b, size, u1, n);
    bn_to(u2b, size, u2, n);

    /* Q from the key; it must be on the curve. */
    struct point g, q, a, b;
    pcopy(g.x, c->gx, sizeof(g.x));
    pcopy(g.y, c->gy, sizeof(g.y));
    pzero(g.z, sizeof(g.z));
    g.z[0] = 1;
    to_mont(&c->p, g.z, g.z);
    g.inf = 0;

    bn_from(t, n, point + 1, size);
    if (bn_cmp(t, c->p.m, n) >= 0)
        return 0;
    to_mont(&c->p, q.x, t);
    bn_from(t, n, point + 1 + size, size);
    if (bn_cmp(t, c->p.m, n) >= 0)
        return 0;
    to_mont(&c->p, q.y, t);
    pcopy(q.z, g.z, sizeof(q.z));
    q.inf = 0;

    u32 lhs[12], rhs[12];
    f_mul(c, lhs, q.y, q.y);
    f_mul(c, rhs, q.x, q.x);
    f_mul(c, rhs, rhs, q.x);
    f_mul(c, t, q.x, c->three);
    f_sub(c, rhs, rhs, t);
    f_add(c, rhs, rhs, c->b);
    if (bn_cmp(lhs, rhs, n))
        return 0;

    p_mul(c, &a, &g, u1b, size);
    p_mul(c, &b, &q, u2b, size);
    p_add(c, &a, &a, &b);
    if (a.inf)
        return 0;

    /* x = X / Z^2 */
    u32 zi[12], z2[12], x[12];
    u8 pm2[48];
    bn_sub(nm2l, c->p.m, two, n);
    bn_to(pm2, size, nm2l, n);
    f_mul(c, z2, a.z, a.z);
    mont_pow(&c->p, zi, z2, pm2, size);
    f_mul(c, x, a.x, zi);
    from_mont(&c->p, x, x);
    if (bn_cmp(x, c->n.m, n) >= 0)
        bn_sub(x, x, c->n.m, n);

    return bn_cmp(x, r, n) == 0;
}

/* DER ECDSA-Sig-Value { r, s } */
static int ecdsa_verify_der(const struct pubkey *k, int hash, const u8 *msg, int len, const u8 *sig, int sig_len)
{
    struct der d = { sig, sig + sig_len }, seq;
    int tag, rl, sl;
    const u8 *r, *s;
    u8 h[64];

    if (!der_expect(&d, 0x30, &seq) || !der_next(&seq, &tag, &r, &rl) || tag != 2 ||
        !der_next(&seq, &tag, &s, &sl) || tag != 2)
        return 0;

    int hl = digest(hash, msg, len, h);
    return ecdsa_verify(k->type, k->point, h, hl, r, rl, s, sl);
}



/* ---------- P-256 key exchange (ECDHE), for TLS ---------- */

/* Jacobian point -> affine x, y (big-endian, 32 bytes each). 0 if infinity. */
static int p256_affine(const struct curve *c, const struct point *a, u8 x_out[32], u8 y_out[32])
{
    u32 two[12] = { 2 }, pm2l[12], zi[12], z2[12], z3[12], x[12], y[12];
    u8 pm2[32];

    if (a->inf)
        return 0;
    bn_sub(pm2l, c->p.m, two, c->limbs);
    bn_to(pm2, 32, pm2l, c->limbs);
    mont_pow(&c->p, zi, a->z, pm2, 32);                 /* 1/Z */
    f_mul(c, z2, zi, zi);
    f_mul(c, z3, z2, zi);
    f_mul(c, x, a->x, z2);
    f_mul(c, y, a->y, z3);
    from_mont(&c->p, x, x);
    from_mont(&c->p, y, y);
    bn_to(x_out, 32, x, c->limbs);
    if (y_out)
        bn_to(y_out, 32, y, c->limbs);
    return 1;
}

/*
 * Our public point (04 || X || Y) for secret, and the shared X with
 * their point. their_point may be 0 (just the public one). 1 = fine.
 */
int p256_ecdh(const u8 secret[32], const u8 *their_point, int their_len, u8 our_public[65], u8 shared_x[32])
{
    struct curve *c = get_curve(KEY_P256);
    struct point g, q, r;
    u32 t[12], lhs[12], rhs[12];
    int n = c->limbs;

    pcopy(g.x, c->gx, sizeof(g.x));
    pcopy(g.y, c->gy, sizeof(g.y));
    pzero(g.z, sizeof(g.z));
    g.z[0] = 1;
    to_mont(&c->p, g.z, g.z);
    g.inf = 0;

    if (our_public)
    {
        p_mul(c, &r, &g, secret, 32);
        our_public[0] = 4;
        if (!p256_affine(c, &r, our_public + 1, our_public + 33))
            return 0;
    }

    if (!their_point)
        return 1;
    if (their_len != 65 || their_point[0] != 4)
        return 0;

    /* Their point must be on the curve. */
    bn_from(t, n, their_point + 1, 32);
    if (bn_cmp(t, c->p.m, n) >= 0)
        return 0;
    to_mont(&c->p, q.x, t);
    bn_from(t, n, their_point + 33, 32);
    if (bn_cmp(t, c->p.m, n) >= 0)
        return 0;
    to_mont(&c->p, q.y, t);
    pcopy(q.z, g.z, sizeof(q.z));
    q.inf = 0;

    f_mul(c, lhs, q.y, q.y);
    f_mul(c, rhs, q.x, q.x);
    f_mul(c, rhs, rhs, q.x);
    f_mul(c, t, q.x, c->three);
    f_sub(c, rhs, rhs, t);
    f_add(c, rhs, rhs, c->b);
    if (bn_cmp(lhs, rhs, n))
        return 0;

    p_mul(c, &r, &q, secret, 32);
    return p256_affine(c, &r, shared_x, 0);
}

/* ==================== certificates ==================== */

struct cert
{
    const u8 *tbs;              /* the signed part */
    int tbs_len;
    int sig_kind, sig_hash;     /* KEY_RSA / KEY_P256 (any EC), hash 1..3 */
    const u8 *sig;
    int sig_len;
    const u8 *issuer, *subject; /* DER Names (with their header) */
    int issuer_len, subject_len;
    const u8 *spki;
    int spki_len;
    char not_before[16], not_after[16];     /* YYYYMMDDHHMMSS */
    const u8 *san;              /* subjectAltName contents */
    int san_len;
    int is_ca;
};

static int parse_time(int tag, const u8 *c, int len, char out[16])
{
    int o = 0;

    if (tag == 0x17 && len >= 12)           /* UTCTime YYMMDDHHMMSSZ */
    {
        int yy = (c[0] - '0') * 10 + (c[1] - '0');
        out[o++] = yy < 50 ? '2' : '1';
        out[o++] = yy < 50 ? '0' : '9';
        for (int i = 0; i < 12; i++)
            out[o++] = (char)c[i];
    }
    else if (tag == 0x18 && len >= 14)      /* GeneralizedTime YYYYMMDDHHMMSSZ */
        for (int i = 0; i < 14; i++)
            out[o++] = (char)c[i];
    else
        return 0;
    out[o] = 0;
    return 1;
}

static int sig_alg(struct der *d, int *kind, int *hash)
{
    struct der alg;
    int tag, l;
    const u8 *c;

    if (!der_expect(d, 0x30, &alg) || !der_next(&alg, &tag, &c, &l) || tag != 6)
        return 0;
    *kind = KEY_NONE;
    if (OID_IS(c, l, OID_RSA_SHA256)) { *kind = KEY_RSA; *hash = 1; }
    else if (OID_IS(c, l, OID_RSA_SHA384)) { *kind = KEY_RSA; *hash = 2; }
    else if (OID_IS(c, l, OID_RSA_SHA512)) { *kind = KEY_RSA; *hash = 3; }
    else if (OID_IS(c, l, OID_ECDSA_SHA256)) { *kind = KEY_P256; *hash = 1; }
    else if (OID_IS(c, l, OID_ECDSA_SHA384)) { *kind = KEY_P256; *hash = 2; }
    else if (OID_IS(c, l, OID_ECDSA_SHA512)) { *kind = KEY_P256; *hash = 3; }
    return 1;
}

static int parse_cert(const u8 *der, int len, struct cert *x)
{
    struct der d = { der, der + len }, certificate, tbs;
    int tag, l;
    const u8 *c;

    pzero(x, sizeof(*x));
    if (!der_expect(&d, 0x30, &certificate))
        return 0;

    /* The signed part, with its header. */
    const u8 *tbs_start = certificate.p;
    if (!der_expect(&certificate, 0x30, &tbs))
        return 0;
    x->tbs = tbs_start;
    x->tbs_len = (int)(tbs.end - tbs_start);

    if (!sig_alg(&certificate, &x->sig_kind, &x->sig_hash))
        return 0;
    if (!der_next(&certificate, &tag, &c, &l) || tag != 0x03 || l < 2 || c[0] != 0)
        return 0;
    x->sig = c + 1;
    x->sig_len = l - 1;

    /* tbsCertificate */
    if (tbs.p < tbs.end && *tbs.p == 0xA0)
        der_next(&tbs, &tag, &c, &l);               /* version */
    if (!der_next(&tbs, &tag, &c, &l) || tag != 0x02)   /* serial */
        return 0;
    int k1, h1;
    if (!sig_alg(&tbs, &k1, &h1))
        return 0;

    x->issuer = tbs.p;
    if (!der_next(&tbs, &tag, &c, &l) || tag != 0x30)
        return 0;
    x->issuer_len = (int)(tbs.p - x->issuer);

    struct der validity;
    if (!der_expect(&tbs, 0x30, &validity))
        return 0;
    if (!der_next(&validity, &tag, &c, &l) || !parse_time(tag, c, l, x->not_before))
        return 0;
    if (!der_next(&validity, &tag, &c, &l) || !parse_time(tag, c, l, x->not_after))
        return 0;

    x->subject = tbs.p;
    if (!der_next(&tbs, &tag, &c, &l) || tag != 0x30)
        return 0;
    x->subject_len = (int)(tbs.p - x->subject);

    x->spki = tbs.p;
    if (!der_next(&tbs, &tag, &c, &l) || tag != 0x30)
        return 0;
    x->spki_len = (int)(tbs.p - x->spki);

    /* Extensions: [3] { SEQUENCE OF Extension } */
    while (der_next(&tbs, &tag, &c, &l))
    {
        if (tag != 0xA3)
            continue;
        struct der outer = { c, c + l }, list, ext;
        if (!der_expect(&outer, 0x30, &list))
            break;
        while (der_expect(&list, 0x30, &ext))
        {
            const u8 *oid, *val;
            int ol, vl;
            if (!der_next(&ext, &tag, &oid, &ol) || tag != 6)
                continue;
            if (!der_next(&ext, &tag, &val, &vl))
                continue;
            if (tag == 0x01 && !der_next(&ext, &tag, &val, &vl))    /* "critical" */
                continue;
            if (tag != 0x04)
                continue;

            if (OID_IS(oid, ol, OID_SAN))
            {
                struct der v = { val, val + vl }, names;
                if (der_expect(&v, 0x30, &names))
                {
                    x->san = names.p;
                    x->san_len = (int)(names.end - names.p);
                }
            }
            else if (OID_IS(oid, ol, OID_BASIC))
            {
                struct der v = { val, val + vl }, bc;
                if (der_expect(&v, 0x30, &bc) && der_next(&bc, &tag, &c, &l) && tag == 0x01 && l == 1 && c[0])
                    x->is_ca = 1;
            }
        }
    }
    return 1;
}

/* Was `x` signed by the key in `spki`? */
static int signed_by(const struct cert *x, const u8 *spki, int spki_len)
{
    struct pubkey k;

    if (!parse_spki(spki, spki_len, &k) || x->sig_kind == KEY_NONE)
        return 0;
    if (x->sig_kind == KEY_RSA)
        return k.type == KEY_RSA && rsa_pkcs1_verify(&k, x->sig_hash, x->tbs, x->tbs_len, x->sig, x->sig_len);
    return (k.type == KEY_P256 || k.type == KEY_P384) &&
           ecdsa_verify_der(&k, x->sig_hash, x->tbs, x->tbs_len, x->sig, x->sig_len);
}


/* ==================== the site's name ==================== */

static int lower_c(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* Does pattern (maybe "*.example.com") match host? */
static int name_matches(const u8 *pat, int plen, const char *host)
{
    int hlen = 0;
    while (host[hlen])
        hlen++;
    if (plen > 0 && pat[plen - 1] == '.')
        plen--;

    if (plen > 2 && pat[0] == '*' && pat[1] == '.')
    {
        /* One label: "a.example.com" matches, "example.com" and "a.b.example.com" don't. */
        int dot = 0;
        while (dot < hlen && host[dot] != '.')
            dot++;
        if (dot == 0 || dot >= hlen)
            return 0;
        pat += 1;
        plen -= 1;
        host += dot;
        hlen -= dot;
    }

    if (plen != hlen)
        return 0;
    for (int i = 0; i < plen; i++)
        if (lower_c(pat[i]) != lower_c(host[i]))
            return 0;
    return 1;
}

static int host_matches(const struct cert *x, const char *host)
{
    if (x->san)
    {
        struct der d = { x->san, x->san + x->san_len };
        int tag, l;
        const u8 *c;
        while (der_next(&d, &tag, &c, &l))
            if (tag == 0x82 && name_matches(c, l, host))        /* dNSName */
                return 1;
        return 0;
    }

    /* Old certificates: the common name. */
    struct der d = { x->subject, x->subject + x->subject_len }, name, set, atv;
    int tag, l;
    const u8 *c;
    if (!der_expect(&d, 0x30, &name))
        return 0;
    while (der_expect(&name, 0x31, &set))
        while (der_expect(&set, 0x30, &atv))
            if (der_next(&atv, &tag, &c, &l) && tag == 6 && OID_IS(c, l, OID_CN) &&
                der_next(&atv, &tag, &c, &l) && name_matches(c, l, host))
                return 1;
    return 0;
}


/* ==================== the roots ==================== */

static u8 *roots = 0;
static int roots_len = 0;

void pki_set_roots(const unsigned char *data, int length)
{
    roots = (u8 *)data;
    roots_len = length;
}

/* Find roots named `name` and try each: 1 if one of them signed x. */
static int signed_by_root(const struct cert *x, char *root_name, int name_max)
{
    if (!roots || roots_len < 8 || pdiff(roots, "MXCA", 4))
        return 0;

    int count = roots[4] | roots[5] << 8, o = 8;

    for (int i = 0; i < count && o + 4 < roots_len; i++)
    {
        int sl = roots[o] | roots[o + 1] << 8;
        const u8 *subject = roots + o + 2;
        o += 2 + sl;
        int kl = roots[o] | roots[o + 1] << 8;
        const u8 *spki = roots + o + 2;
        o += 2 + kl;
        int ll = roots[o];
        const u8 *label = roots + o + 1;
        o += 1 + ll;
        if (o > roots_len)
            return 0;

        if (sl == x->issuer_len && !pdiff(subject, x->issuer, sl) && signed_by(x, spki, kl))
        {
            int n = ll < name_max - 1 ? ll : name_max - 1;
            pcopy(root_name, label, n);
            root_name[n] = 0;
            return 1;
        }
    }
    return 0;
}


/* ==================== checking a site ==================== */

static struct pubkey leaf_key;
static u8 leaf_spki[1200];

static int date_ok(const struct cert *x, const char *now)
{
    /* Compare dates only (YYYYMMDD), with a day either way for clocks set to local time. */
    int nb = 0, na = 0, nw = 0;
    for (int i = 0; i < 8; i++)
    {
        nb = nb * 10 + (x->not_before[i] - '0');
        na = na * 10 + (x->not_after[i] - '0');
        nw = nw * 10 + (now[i] - '0');
    }
    /* YYYYMMDD as a day count (good enough for comparing). */
    #define DAYS(v) ((v) / 10000 * 372 + (v) / 100 % 100 * 31 + (v) % 100)
    return DAYS(nw) + 1 >= DAYS(nb) && DAYS(nw) - 1 <= DAYS(na);
    #undef DAYS
}

/*
 * The certificates the site sent (its own first), its name, and today's date
 * (YYYYMMDD...). 1 = trusted. reason says why not, or which root vouched for it.
 */
/* About the site's own certificate (from the last pki_check): for the lock's details. */
static char leaf_subject[64], leaf_issuer[96], leaf_expires[16];

/* One attribute (2.5.4.x: 3 common name, 10 organisation) of a DER Name. */
static void name_attr(const u8 *name, int len, int which, char *out, int max)
{
    out[0] = 0;
    for (int i = 0; i + 6 < len; i++)
        if (name[i] == 0x06 && name[i + 1] == 0x03 && name[i + 2] == 0x55 && name[i + 3] == 0x04 && name[i + 4] == which)
        {
            int tag = name[i + 5], l = name[i + 6];
            if ((tag != 0x0C && tag != 0x13 && tag != 0x16 && tag != 0x14) || l >= 128 || i + 7 + l > len)
                return;
            int k = 0;
            for (; k < l && k < max - 1; k++)
                out[k] = (char)(name[i + 7 + k] >= 32 && name[i + 7 + k] < 127 ? name[i + 7 + k] : '?');
            out[k] = 0;
            return;
        }
}

void pki_leaf_info(char *subject, char *issuer, char *expires)
{
    for (int i = 0; i < 64; i++) subject[i] = leaf_subject[i];
    for (int i = 0; i < 96; i++) issuer[i] = leaf_issuer[i];
    for (int i = 0; i < 16; i++) expires[i] = leaf_expires[i];
}

int pki_check(const unsigned char *const *der, const int *lengths, int count, const char *host,
              const char *now, char *reason, int reason_max)
{
    static struct cert chain[8];

    leaf_key.type = KEY_NONE;
    leaf_subject[0] = leaf_issuer[0] = leaf_expires[0] = 0;
    if (count < 1)
    {
        reason_set(reason, reason_max, "the site didn't send a certificate");
        return 0;
    }
    if (count > 8)
        count = 8;

    for (int i = 0; i < count; i++)
        if (!parse_cert(der[i], lengths[i], &chain[i]))
        {
            reason_set(reason, reason_max, "its certificate couldn't be read");
            return 0;
        }

    /* Who it's for, who issued it, until when. */
    {
        char o[48], cn[48];
        name_attr(chain[0].subject, chain[0].subject_len, 3, leaf_subject, sizeof(leaf_subject));
        name_attr(chain[0].issuer, chain[0].issuer_len, 10, o, sizeof(o));
        name_attr(chain[0].issuer, chain[0].issuer_len, 3, cn, sizeof(cn));
        int k = 0;
        for (int i = 0; o[i] && k < 90; i++) leaf_issuer[k++] = o[i];
        if (cn[0])
        {
            if (k) { leaf_issuer[k++] = ' '; leaf_issuer[k++] = '('; }
            for (int i = 0; cn[i] && k < 92; i++) leaf_issuer[k++] = cn[i];
            if (o[0]) leaf_issuer[k++] = ')';
        }
        leaf_issuer[k] = 0;
        for (int i = 0; i < 16; i++) leaf_expires[i] = chain[0].not_after[i];
    }

    /* Keep the site's key for the handshake's signature. */
    if (chain[0].spki_len <= (int)sizeof(leaf_spki))
    {
        pcopy(leaf_spki, chain[0].spki, chain[0].spki_len);
        if (!parse_spki(leaf_spki, chain[0].spki_len, &leaf_key))
            leaf_key.type = KEY_NONE;
    }
    if (leaf_key.type == KEY_NONE)
    {
        reason_set(reason, reason_max, "its key is a kind MatrixOS can't check");
        return 0;
    }

    if (!host_matches(&chain[0], host))
    {
        reason_set(reason, reason_max, "the certificate is for a different site");
        return 0;
    }

    if (!roots)
    {
        reason_set(reason, reason_max, "MatrixOS's list of trusted certificates is missing");
        return 0;
    }

    /* Walk up: each certificate must be signed by the next one, ending at a root. */
    const struct cert *cur = &chain[0];
    int used = 1 << 0;

    for (int depth = 0; depth < 8; depth++)
    {
        if (!date_ok(cur, now))
        {
            reason_set(reason, reason_max, depth == 0 ? "the certificate has expired (or the clock is wrong)"
                                                      : "a certificate in the chain has expired");
            return 0;
        }

        char root_name[64];
        if (signed_by_root(cur, root_name, sizeof(root_name)))
        {
            reason_set(reason, reason_max, root_name);
            return 1;
        }

        int next = -1;
        for (int i = 1; i < count && next < 0; i++)
            if (!(used >> i & 1) && chain[i].subject_len == cur->issuer_len &&
                !pdiff(chain[i].subject, cur->issuer, cur->issuer_len) && chain[i].is_ca &&
                signed_by(cur, chain[i].spki, chain[i].spki_len))
                next = i;

        if (next < 0)
        {
            reason_set(reason, reason_max, "it isn't signed by an authority MatrixOS trusts");
            return 0;
        }
        used |= 1 << next;
        cur = &chain[next];
    }

    reason_set(reason, reason_max, "its chain of certificates is too long");
    return 0;
}

/*
 * The handshake's CertificateVerify: the site proves it has the key.
 * scheme is the TLS SignatureScheme (0x0403 ecdsa_secp256r1_sha256, 0x0804 rsa_pss_rsae_sha256 ...).
 */
/* TLS 1.2 ServerKeyExchange: also PKCS#1 v1.5, and ECDSA with any curve and hash. */
int pki_check_signature12(int scheme, const unsigned char *msg, int len, const unsigned char *sig, int sig_len)
{
    int hash = (scheme >> 8) - 3;                       /* 4 -> SHA-256 (1), 5 -> 384 (2), 6 -> 512 (3) */
    int ec = leaf_key.type == KEY_P256 || leaf_key.type == KEY_P384;

    switch (scheme)
    {
    case 0x0401: case 0x0501: case 0x0601:
        return leaf_key.type == KEY_RSA && rsa_pkcs1_verify(&leaf_key, hash, msg, len, sig, sig_len);
    case 0x0403: case 0x0503: case 0x0603:
        return ec && ecdsa_verify_der(&leaf_key, hash, msg, len, sig, sig_len);
    }
    return pki_check_handshake(scheme, msg, len, sig, sig_len);
}

int pki_check_handshake(int scheme, const unsigned char *msg, int len, const unsigned char *sig, int sig_len)
{
    switch (scheme)
    {
    case 0x0403: return leaf_key.type == KEY_P256 && ecdsa_verify_der(&leaf_key, 1, msg, len, sig, sig_len);
    case 0x0503: return leaf_key.type == KEY_P384 && ecdsa_verify_der(&leaf_key, 2, msg, len, sig, sig_len);
    case 0x0603: return (leaf_key.type == KEY_P256 || leaf_key.type == KEY_P384) &&
                        ecdsa_verify_der(&leaf_key, 3, msg, len, sig, sig_len);
    case 0x0804: return leaf_key.type == KEY_RSA && rsa_pss_verify(&leaf_key, 1, msg, len, sig, sig_len);
    case 0x0805: return leaf_key.type == KEY_RSA && rsa_pss_verify(&leaf_key, 2, msg, len, sig, sig_len);
    case 0x0806: return leaf_key.type == KEY_RSA && rsa_pss_verify(&leaf_key, 3, msg, len, sig, sig_len);
    }
    return 0;
}

#ifdef PKI_HOST
/* Test hooks. */
int pki_test_ecdsa(int type, const u8 *point, int hash, const u8 *msg, int len, const u8 *sig, int sig_len)
{
    struct pubkey k = { type, 0, 0, 0, 0, point, type == KEY_P256 ? 65 : 97 };
    return ecdsa_verify_der(&k, hash, msg, len, sig, sig_len);
}
int pki_test_spki_verify(const u8 *spki, int spki_len, int scheme, const u8 *msg, int len, const u8 *sig, int sig_len)
{
    if (!parse_spki(spki, spki_len, &leaf_key))
        return -1;
    return pki_check_handshake(scheme, msg, len, sig, sig_len);
}
#endif
#ifdef PKI_HOST
int pki_test_selfsigned(const u8 *der, int len)
{
    struct cert x;
    if (!parse_cert(der, len, &x))
        return -1;
    if (x.sig_kind == KEY_NONE)
        return -2;
    return signed_by(&x, x.spki, x.spki_len);
}
#endif

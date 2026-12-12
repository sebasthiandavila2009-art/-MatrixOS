/*
 * MatrixOS TLS client - the "S" in HTTPS
 *
 * TLS 1.3 (RFC 8446), and TLS 1.2 (RFC 5246) for sites that don't speak
 * 1.3 yet: ECDHE key exchange (X25519 or P-256), AES-128-GCM or
 * ChaCha20-Poly1305, the extended master secret (RFC 7627), and the
 * server's signature checked against its certificate.
 *
 * TLS 1.3:
 *   1. We send a ClientHello with a fresh X25519 public key.
 *   2. The server answers with its own key; both sides now share a
 *      secret, and everything after that is encrypted.
 *   3. The server sends its certificate and a Finished message; we check
 *      Finished (proof that nobody changed the handshake on the way)
 *      and send ours.
 *   4. From then on, web pages travel encrypted (ChaCha20-Poly1305 or
 *      AES-128-GCM, whichever the server picks).
 *
 * The certificate chain is checked in pki.c (against Mozilla's roots).
 */
#include "../include/tls.h"

typedef unsigned char u8;

static void tcopy(void *dst, const void *src, int n)
{
    u8 *d = dst;
    const u8 *s = src;
    while (n-- > 0)
        *d++ = *s++;
}

static void tmove(u8 *dst, const u8 *src, int n)
{
    for (int i = 0; i < n; i++)
        dst[i] = src[i];
}

static int tlen(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

static void fail(struct tls *t, const char *why)
{
    if (t->state == TLS_FAILED)
        return;

    int i = 0;
    while (why[i] && i < (int)sizeof(t->error) - 1)
    {
        t->error[i] = why[i];
        i++;
    }
    t->error[i] = 0;
    t->state = TLS_FAILED;
}

static void transcript_hash(struct tls *t, u8 out[32])
{
    struct sha256_context copy = t->transcript;
    sha256_final(&copy, out);
}

static int suite_chacha(int suite) { return suite == 0x1303 || suite == 0xCCA8 || suite == 0xCCA9; }

static void key_iv(struct tls *t, const u8 secret[32], u8 *key, u8 *iv)
{
    int key_len = t->suite == 0x1301 ? 16 : 32;

    hkdf_expand_label(secret, "key", 0, 0, key, key_len);
    hkdf_expand_label(secret, "iv", 0, 0, iv, 12);
}

static void nonce_for(const u8 iv[12], unsigned long long seq, u8 out[12])
{
    for (int i = 0; i < 12; i++)
        out[i] = iv[i];
    for (int i = 0; i < 8; i++)
        out[11 - i] ^= (u8)(seq >> (8 * i));
}


/* ---------- sending ---------- */

static void send_record(struct tls *t, int type, const u8 *data, int length)
{
    u8 rec[5 + 8 + 1024 + 1 + 16];

    while (length > 0 || type != 23)
    {
        int n = length > 1024 ? 1024 : length;

        if (!t->enc_send)
        {
            rec[0] = (u8)type;
            rec[1] = 3;
            rec[2] = t->v12 ? 3 : 1;
            rec[3] = (u8)(n >> 8);
            rec[4] = (u8)n;
            tcopy(rec + 5, data, n);
            t->send(t->ctx, rec, 5 + n);
        }
        else if (t->v12)
        {
            /* TLS 1.2: the type stays outside; AES-GCM sends 8 bytes of its nonce. */
            u8 nonce[12], aad[13];
            unsigned long long seq = t->c_seq++;
            int explicit_len = suite_chacha(t->suite) ? 0 : 8, total = explicit_len + n + 16;

            for (int i = 0; i < 8; i++)
                aad[i] = (u8)(seq >> (56 - 8 * i));
            aad[8] = (u8)type;
            aad[9] = 3;
            aad[10] = 3;
            aad[11] = (u8)(n >> 8);
            aad[12] = (u8)n;

            rec[0] = (u8)type;
            rec[1] = 3;
            rec[2] = 3;
            rec[3] = (u8)(total >> 8);
            rec[4] = (u8)total;

            if (explicit_len)
            {
                tcopy(nonce, t->c_iv, 4);
                tcopy(nonce + 4, aad, 8);                   /* the sequence number */
                tcopy(rec + 5, aad, 8);
                tcopy(rec + 13, data, n);
                aes128_gcm_seal(t->c_key, nonce, aad, 13, rec + 13, n);
            }
            else
            {
                nonce_for(t->c_iv, seq, nonce);
                tcopy(rec + 5, data, n);
                chacha20_poly1305_seal(t->c_key, nonce, aad, 13, rec + 5, n);
            }
            t->send(t->ctx, rec, 5 + total);
        }
        else
        {
            /* Encrypted: the real type goes inside, the outside says "data". */
            int inner = n + 1, total = inner + 16;
            u8 nonce[12];

            rec[0] = 23;
            rec[1] = 3;
            rec[2] = 3;
            rec[3] = (u8)(total >> 8);
            rec[4] = (u8)total;
            tcopy(rec + 5, data, n);
            rec[5 + n] = (u8)type;

            nonce_for(t->c_iv, t->c_seq++, nonce);
            if (t->suite == 0x1301)
                aes128_gcm_seal(t->c_key, nonce, rec, 5, rec + 5, inner);
            else
                chacha20_poly1305_seal(t->c_key, nonce, rec, 5, rec + 5, inner);

            t->send(t->ctx, rec, 5 + total);
        }

        data += n;
        length -= n;

        if (type != 23)
            break;
    }
}

static void put16(u8 *p, int v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }

void tls_start(struct tls *t, const char *host, u8 *rec_buf, u8 *hs_buf)
{
    u8 hello[700];
    int n = 0;

    t->state = TLS_HANDSHAKE;
    t->error[0] = 0;
    t->rec = rec_buf;
    t->hs = hs_buf;
    t->rec_len = t->hs_len = 0;
    t->got_server_hello = t->encrypted = t->cert_requested = 0;
    t->cert_state = TLS_CERT_UNKNOWN;
    t->verified_handshake = 0;
    t->cert_reason[0] = 0;
    t->cert_subject[0] = t->cert_issuer[0] = t->cert_expires[0] = 0;
    t->c_seq = t->s_seq = 0;
    t->suite = 0;
    t->v12 = t->ems = t->enc_send = t->enc_recv = 0;
    t->group = 0;
    t->have_pre_master = 0;

    int host_len = tlen(host);
    if (host_len > 127)
        host_len = 127;
    tcopy(t->host, host, host_len);
    t->host[host_len] = 0;

    tls_random(t->secret, 32);
    x25519_public(t->public_key, t->secret);

    /* Handshake header filled in at the end. */
    n = 4;
    hello[n++] = 3; hello[n++] = 3;                     /* legacy version 1.2 */
    tls_random(t->client_random, 32);                    /* random */
    tcopy(hello + n, t->client_random, 32); n += 32;
    hello[n++] = 32;                                     /* session id (for middleboxes) */
    tls_random(hello + n, 32); n += 32;
    put16(hello + n, 12); n += 2;                        /* cipher suites */
    put16(hello + n, 0x1303); n += 2;                    /* 1.3 ChaCha20-Poly1305 */
    put16(hello + n, 0x1301); n += 2;                    /* 1.3 AES-128-GCM */
    put16(hello + n, 0xC02B); n += 2;                    /* 1.2 ECDHE-ECDSA-AES128-GCM-SHA256 */
    put16(hello + n, 0xC02F); n += 2;                    /* 1.2 ECDHE-RSA-AES128-GCM-SHA256 */
    put16(hello + n, 0xCCA9); n += 2;                    /* 1.2 ECDHE-ECDSA-CHACHA20-POLY1305 */
    put16(hello + n, 0xCCA8); n += 2;                    /* 1.2 ECDHE-RSA-CHACHA20-POLY1305 */
    hello[n++] = 1; hello[n++] = 0;                      /* no compression */

    int ext_start = n;
    n += 2;

    /* server_name */
    put16(hello + n, 0); n += 2;
    put16(hello + n, host_len + 5); n += 2;
    put16(hello + n, host_len + 3); n += 2;
    hello[n++] = 0;
    put16(hello + n, host_len); n += 2;
    tcopy(hello + n, host, host_len); n += host_len;

    /* supported_groups: x25519, P-256 (P-256 for TLS 1.2 sites) */
    put16(hello + n, 10); n += 2;
    put16(hello + n, 6); n += 2;
    put16(hello + n, 4); n += 2;
    put16(hello + n, 0x001d); n += 2;
    put16(hello + n, 0x0017); n += 2;

    /* ec_point_formats: uncompressed (TLS 1.2) */
    put16(hello + n, 11); n += 2;
    put16(hello + n, 2); n += 2;
    hello[n++] = 1;
    hello[n++] = 0;

    /* extended_master_secret, renegotiation_info (TLS 1.2) */
    put16(hello + n, 23); n += 2;
    put16(hello + n, 0); n += 2;
    put16(hello + n, 0xFF01); n += 2;
    put16(hello + n, 1); n += 2;
    hello[n++] = 0;

    /* signature_algorithms */
    static const unsigned short sigs[] = {
        0x0403, 0x0804, 0x0401, 0x0503, 0x0805, 0x0501, 0x0806, 0x0601,
    };
    int ns = sizeof(sigs) / sizeof(sigs[0]);
    put16(hello + n, 13); n += 2;
    put16(hello + n, 2 + 2 * ns); n += 2;
    put16(hello + n, 2 * ns); n += 2;
    for (int i = 0; i < ns; i++)
    {
        put16(hello + n, sigs[i]);
        n += 2;
    }

    /* application_layer_protocol_negotiation: http/1.1 */
    put16(hello + n, 16); n += 2;
    put16(hello + n, 11); n += 2;
    put16(hello + n, 9); n += 2;
    hello[n++] = 8;
    tcopy(hello + n, "http/1.1", 8); n += 8;

    /* supported_versions: TLS 1.3, then 1.2 */
    put16(hello + n, 43); n += 2;
    put16(hello + n, 5); n += 2;
    hello[n++] = 4;
    put16(hello + n, 0x0304); n += 2;
    put16(hello + n, 0x0303); n += 2;

    /* psk_key_exchange_modes: psk_dhe_ke */
    put16(hello + n, 45); n += 2;
    put16(hello + n, 2); n += 2;
    hello[n++] = 1;
    hello[n++] = 1;

    /* key_share: our X25519 key */
    put16(hello + n, 51); n += 2;
    put16(hello + n, 38); n += 2;
    put16(hello + n, 36); n += 2;
    put16(hello + n, 0x001d); n += 2;
    put16(hello + n, 32); n += 2;
    tcopy(hello + n, t->public_key, 32); n += 32;

    put16(hello + ext_start, n - ext_start - 2);

    hello[0] = 1;                                        /* ClientHello */
    hello[1] = 0;
    put16(hello + 2, n - 4);

    sha256_init(&t->transcript);
    sha256_update(&t->transcript, hello, (unsigned int)n);
    send_record(t, 22, hello, n);
}


/* ---------- the handshake ---------- */

static void derive_handshake_keys(struct tls *t, const u8 shared[32])
{
    u8 zeros[32] = { 0 }, early[32], derived[32], empty_hash[32], hash[32];
    struct sha256_context e;

    sha256_init(&e);
    sha256_final(&e, empty_hash);

    hkdf_extract(zeros, 32, zeros, 32, early);
    hkdf_expand_label(early, "derived", empty_hash, 32, derived, 32);
    hkdf_extract(derived, 32, shared, 32, t->handshake_secret);

    transcript_hash(t, hash);
    hkdf_expand_label(t->handshake_secret, "c hs traffic", hash, 32, t->c_hs, 32);
    hkdf_expand_label(t->handshake_secret, "s hs traffic", hash, 32, t->s_hs, 32);

    key_iv(t, t->c_hs, t->c_key, t->c_iv);
    key_iv(t, t->s_hs, t->s_key, t->s_iv);
    t->c_seq = t->s_seq = 0;
    t->encrypted = 1;
    t->enc_send = t->enc_recv = 1;
}

static void server_hello(struct tls *t, const u8 *m, int n)
{
    static const u8 retry_random[32] = {
        0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C, 0x02, 0x1E, 0x65, 0xB8, 0x91,
        0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB, 0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C,
    };
    int o = 2 + 32;

    if (n < 38)
    {
        fail(t, "The site sent a broken greeting.");
        return;
    }

    int same = 1;
    for (int i = 0; i < 32; i++)
        if (m[2 + i] != retry_random[i])
            same = 0;
    if (same)
    {
        fail(t, "The site wants a kind of key MatrixOS doesn't have yet.");
        return;
    }

    tcopy(t->server_random, m + 2, 32);
    o += 1 + m[o];                                       /* session id */
    if (o + 3 > n)
        return fail(t, "The site sent a broken greeting.");

    t->suite = m[o] << 8 | m[o + 1];
    o += 3;                                              /* suite + compression */

    int version = m[0] << 8 | m[1];
    const u8 *their_key = 0;
    int ems = 0;

    int ext_end = o + 2 <= n ? o + 2 + (m[o] << 8 | m[o + 1]) : o;
    o += 2;

    while (o + 4 <= ext_end && ext_end <= n)
    {
        int type = m[o] << 8 | m[o + 1], len = m[o + 2] << 8 | m[o + 3];
        const u8 *v = m + o + 4;

        if (type == 43 && len >= 2)
            version = v[0] << 8 | v[1];
        if (type == 51 && len >= 4 && (v[0] << 8 | v[1]) == 0x001d && (v[2] << 8 | v[3]) == 32 && len >= 36)
            their_key = v + 4;
        if (type == 23)
            ems = 1;

        o += 4 + len;
    }

    if (version == 0x0303)
    {
        /* TLS 1.2. A 1.3 server must not pick it: "DOWNGRD" at the end of
           its random means someone in the middle removed 1.3. */
        static const u8 downgrade[7] = { 'D', 'O', 'W', 'N', 'G', 'R', 'D' };
        int forced = 1;
        for (int i = 0; i < 7; i++)
            if (t->server_random[24 + i] != downgrade[i])
                forced = 0;
        if (forced)
            return fail(t, "Someone tried to weaken this connection (downgrade attack).");

        if (t->suite != 0xC02B && t->suite != 0xC02F && t->suite != 0xCCA8 && t->suite != 0xCCA9)
            return fail(t, "The site picked encryption MatrixOS doesn't have.");

        t->v12 = 1;
        t->ems = ems;
        t->got_server_hello = 1;
        return;
    }

    if (t->suite != 0x1301 && t->suite != 0x1303)
        return fail(t, "The site picked encryption MatrixOS doesn't have.");
    if (version != 0x0304)
        return fail(t, "This site only speaks a very old kind of encryption (TLS 1.1 or older).");
    if (!their_key)
        return fail(t, "The site didn't send a key MatrixOS can use.");

    u8 shared[32];
    x25519(shared, t->secret, their_key);

    int zero = 1;
    for (int i = 0; i < 32; i++)
        if (shared[i])
            zero = 0;
    if (zero)
        return fail(t, "The site sent a bad key.");

    derive_handshake_keys(t, shared);
    t->got_server_hello = 1;
}

static void untrusted(struct tls *t, const char *why)
{
    int i = 0;
    t->cert_state = TLS_CERT_UNTRUSTED;
    for (; why[i] && i < (int)sizeof(t->cert_reason) - 1; i++)
        t->cert_reason[i] = why[i];
    t->cert_reason[i] = 0;
}

/* The site's certificates: check them against the roots MatrixOS trusts. */
static void certificate(struct tls *t, const u8 *m, int n)
{
    const u8 *certs[8];
    int lengths[8], count = 0;

    if (n < 4 || 1 + m[0] + 3 > n)
        return untrusted(t, "its certificate message was damaged");

    int o = 1 + m[0];
    int total = m[o] << 16 | m[o + 1] << 8 | m[o + 2];
    o += 3;
    if (o + total > n)
        return untrusted(t, "its certificate message was damaged");

    while (o + 3 <= n && count < 8)
    {
        int len = m[o] << 16 | m[o + 1] << 8 | m[o + 2];
        o += 3;
        if (o + len + 2 > n)
            break;
        certs[count] = m + o;
        lengths[count++] = len;
        o += len;
        o += 2 + (m[o] << 8 | m[o + 1]);            /* its extensions */
    }

    char now[16];
    tls_now(now);
    t->cert_state = pki_check(certs, lengths, count, t->host, now, t->cert_reason, sizeof(t->cert_reason))
                  ? TLS_CERT_TRUSTED : TLS_CERT_UNTRUSTED;
    pki_leaf_info(t->cert_subject, t->cert_issuer, t->cert_expires);
}

/* The site signs the handshake so far with its certificate's key. */
static void certificate_verify(struct tls *t, const u8 *m, int n, const u8 hash_before[32])
{
    static const char label[] = "TLS 1.3, server CertificateVerify";
    u8 content[64 + sizeof(label) + 32];

    if (t->cert_state != TLS_CERT_TRUSTED)
        return;
    if (n < 4 || 4 + (m[2] << 8 | m[3]) > n)
        return untrusted(t, "its signature was damaged");

    for (int i = 0; i < 64; i++)
        content[i] = ' ';
    tcopy(content + 64, label, sizeof(label));          /* with the 0 at the end */
    tcopy(content + 64 + sizeof(label), hash_before, 32);

    if (!pki_check_handshake(m[0] << 8 | m[1], content, (int)sizeof(content), m + 4, m[2] << 8 | m[3]))
        untrusted(t, "the site couldn't prove the certificate is its own");
    else
        t->verified_handshake = 1;
}

static void finished(struct tls *t, const u8 *m, int n, const u8 hash_before[32])
{
    if (t->cert_state == TLS_CERT_TRUSTED && !t->verified_handshake)
        untrusted(t, "the site didn't sign the connection");

    u8 key[32], expected[32];
    int diff = 0;

    hkdf_expand_label(t->s_hs, "finished", 0, 0, key, 32);
    hmac_sha256(key, 32, hash_before, 32, expected);

    if (n != 32)
        diff = 1;
    else
        for (int i = 0; i < 32; i++)
            diff |= expected[i] ^ m[i];

    if (diff)
        return fail(t, "The secure connection was tampered with (Finished didn't match).");
}

/* After the server's Finished: our Finished, then switch to the page keys. */
static void complete_handshake(struct tls *t)
{
    u8 hash[32], derived[32], empty_hash[32], zeros[32] = { 0 }, master[32];
    struct sha256_context e;

    /* Page secrets come from the transcript up to the server's Finished. */
    transcript_hash(t, hash);

    sha256_init(&e);
    sha256_final(&e, empty_hash);
    hkdf_expand_label(t->handshake_secret, "derived", empty_hash, 32, derived, 32);
    hkdf_extract(derived, 32, zeros, 32, master);
    hkdf_expand_label(master, "c ap traffic", hash, 32, t->c_ap, 32);
    hkdf_expand_label(master, "s ap traffic", hash, 32, t->s_ap, 32);

    /* If the server asked who we are: an empty Certificate (nobody). */
    if (t->cert_requested)
    {
        u8 cert[8] = { 11, 0, 0, 4, 0, 0, 0, 0 };
        sha256_update(&t->transcript, cert, 8);
        send_record(t, 22, cert, 8);
    }

    u8 key[32], fin[4 + 32];

    transcript_hash(t, hash);
    hkdf_expand_label(t->c_hs, "finished", 0, 0, key, 32);
    fin[0] = 20;
    fin[1] = 0;
    fin[2] = 0;
    fin[3] = 32;
    hmac_sha256(key, 32, hash, 32, fin + 4);
    send_record(t, 22, fin, 36);

    key_iv(t, t->c_ap, t->c_key, t->c_iv);
    key_iv(t, t->s_ap, t->s_key, t->s_iv);
    t->c_seq = t->s_seq = 0;
    t->state = TLS_CONNECTED;
}

/* ---------- TLS 1.2 ---------- */

/* PRF with SHA-256 (RFC 5246 section 5). */
static void prf(const u8 *secret, int secret_len, const char *label, const u8 *seed, int seed_len,
                u8 *out, int out_len)
{
    u8 ls[13 + 64 + 32], a[32], block[32], input[32 + sizeof(ls)];
    int label_len = tlen(label), ls_len = label_len + seed_len;

    tcopy(ls, label, label_len);
    tcopy(ls + label_len, seed, seed_len);
    hmac_sha256(secret, secret_len, ls, ls_len, a);        /* A(1) */

    while (out_len > 0)
    {
        tcopy(input, a, 32);
        tcopy(input + 32, ls, ls_len);
        hmac_sha256(secret, secret_len, input, 32 + ls_len, block);
        int n = out_len < 32 ? out_len : 32;
        tcopy(out, block, n);
        out += n;
        out_len -= n;
        hmac_sha256(secret, secret_len, a, 32, a);         /* A(i+1) */
    }
}

/* Certificate in TLS 1.2: no request context, no extensions per certificate. */
static void certificate12(struct tls *t, const u8 *m, int n)
{
    const u8 *certs[8];
    int lengths[8], count = 0;

    if (n < 3)
        return untrusted(t, "its certificate message was damaged");

    int total = m[0] << 16 | m[1] << 8 | m[2], o = 3;
    if (3 + total > n)
        return untrusted(t, "its certificate message was damaged");

    while (o + 3 <= 3 + total && count < 8)
    {
        int len = m[o] << 16 | m[o + 1] << 8 | m[o + 2];
        o += 3;
        if (o + len > n)
            break;
        certs[count] = m + o;
        lengths[count++] = len;
        o += len;
    }

    char now[16];
    tls_now(now);
    t->cert_state = pki_check(certs, lengths, count, t->host, now, t->cert_reason, sizeof(t->cert_reason))
                  ? TLS_CERT_TRUSTED : TLS_CERT_UNTRUSTED;
    pki_leaf_info(t->cert_subject, t->cert_issuer, t->cert_expires);
}

/* ServerKeyExchange: the site's ECDHE key, signed with its certificate. */
static void server_key_exchange(struct tls *t, const u8 *m, int n)
{
    if (n < 4 || m[0] != 3)
        return fail(t, "The site wants a key exchange MatrixOS doesn't have.");

    int group = m[1] << 8 | m[2], key_len = m[3];
    const u8 *key = m + 4;
    int params_len = 4 + key_len;

    if (params_len + 4 > n)
        return fail(t, "The site sent a broken key.");

    if (group == 0x001d && key_len == 32)
    {
        u8 zero = 0;
        x25519(t->pre_master, t->secret, key);
        for (int i = 0; i < 32; i++)
            zero |= t->pre_master[i];
        if (!zero)
            return fail(t, "The site sent a bad key.");
    }
    else if (group == 0x0017 && key_len == 65)
    {
        u8 mine[65];
        t->secret[0] &= 0x7F;                           /* below the curve's order */
        if (!p256_ecdh(t->secret, key, key_len, mine, t->pre_master))
            return fail(t, "The site sent a bad key.");
        tcopy(t->public_key, mine, 32);                 /* (not used for P-256) */
    }
    else
        return fail(t, "The site wants a kind of key MatrixOS doesn't have yet.");

    t->group = group;
    t->have_pre_master = 1;

    /* The signature covers both randoms and the parameters. */
    if (t->cert_state != TLS_CERT_TRUSTED)
        return;

    int scheme = m[params_len] << 8 | m[params_len + 1];
    int sig_len = m[params_len + 2] << 8 | m[params_len + 3];
    if (params_len + 4 + sig_len > n || params_len > 4 + 65)
        return untrusted(t, "its signature was damaged");

    u8 content[64 + 4 + 65];
    tcopy(content, t->client_random, 32);
    tcopy(content + 32, t->server_random, 32);
    tcopy(content + 64, m, params_len);

    if (pki_check_signature12(scheme, content, 64 + params_len, m + params_len + 4, sig_len))
        t->verified_handshake = 1;
    else
        untrusted(t, "the site couldn't prove the certificate is its own");
}

static void finished_hash(struct tls *t, u8 out[32]) { transcript_hash(t, out); }

/* ServerHelloDone: our key, the switch to encryption, our Finished. */
static void server_hello_done(struct tls *t)
{
    if (!t->have_pre_master)
        return fail(t, "The site didn't send a key.");

    if (t->cert_requested)
    {
        u8 cert[7] = { 11, 0, 0, 3, 0, 0, 0 };             /* an empty Certificate */
        sha256_update(&t->transcript, cert, 7);
        send_record(t, 22, cert, 7);
    }

    /* ClientKeyExchange: our public key. */
    u8 cke[4 + 1 + 65];
    int key_len;

    if (t->group == 0x0017)
    {
        u8 mine[65];
        p256_ecdh(t->secret, 0, 0, mine, 0);
        key_len = 65;
        tcopy(cke + 5, mine, 65);
    }
    else
    {
        key_len = 32;
        tcopy(cke + 5, t->public_key, 32);
    }
    cke[0] = 16;
    cke[1] = 0;
    cke[2] = 0;
    cke[3] = (u8)(1 + key_len);
    cke[4] = (u8)key_len;
    sha256_update(&t->transcript, cke, (unsigned int)(5 + key_len));
    send_record(t, 22, cke, 5 + key_len);

    /* The master secret, then the keys. */
    int secret_len = t->group == 0x0017 ? 32 : 32;
    if (t->ems)
    {
        u8 session_hash[32];
        transcript_hash(t, session_hash);
        prf(t->pre_master, secret_len, "extended master secret", session_hash, 32, t->master, 48);
    }
    else
    {
        u8 seed[64];
        tcopy(seed, t->client_random, 32);
        tcopy(seed + 32, t->server_random, 32);
        prf(t->pre_master, secret_len, "master secret", seed, 64, t->master, 48);
    }

    u8 seed[64], block[2 * 32 + 2 * 12];
    tcopy(seed, t->server_random, 32);
    tcopy(seed + 32, t->client_random, 32);

    int chacha = suite_chacha(t->suite), key_size = chacha ? 32 : 16, iv_size = chacha ? 12 : 4;
    prf(t->master, 48, "key expansion", seed, 64, block, 2 * key_size + 2 * iv_size);
    tcopy(t->c_key, block, key_size);
    tcopy(t->s_key, block + key_size, key_size);
    tcopy(t->c_iv, block + 2 * key_size, iv_size);
    tcopy(t->s_iv, block + 2 * key_size + iv_size, iv_size);

    u8 ccs = 1;
    send_record(t, 20, &ccs, 1);
    t->enc_send = 1;
    t->c_seq = 0;

    u8 hash[32], fin[4 + 12];
    finished_hash(t, hash);
    fin[0] = 20;
    fin[1] = 0;
    fin[2] = 0;
    fin[3] = 12;
    prf(t->master, 48, "client finished", hash, 32, fin + 4, 12);
    sha256_update(&t->transcript, fin, 16);
    send_record(t, 22, fin, 16);
}

static void finished12(struct tls *t, const u8 *m, int n, const u8 hash_before[32])
{
    u8 expected[12];
    int diff = n != 12;

    if (t->cert_state == TLS_CERT_TRUSTED && !t->verified_handshake)
        untrusted(t, "the site didn't sign the connection");

    prf(t->master, 48, "server finished", hash_before, 32, expected, 12);
    for (int i = 0; i < 12 && !diff; i++)
        diff |= expected[i] ^ m[i];

    if (diff)
        return fail(t, "The secure connection was tampered with (Finished didn't match).");
    t->state = TLS_CONNECTED;
}

static void handshake_messages(struct tls *t)
{
    int o = 0;

    while (t->state != TLS_FAILED && o + 4 <= t->hs_len)
    {
        int type = t->hs[o];
        int n = t->hs[o + 1] << 16 | t->hs[o + 2] << 8 | t->hs[o + 3];

        if (n > TLS_HS_BUF - 4)
            return fail(t, "The site's certificate is too big for MatrixOS.");
        if (o + 4 + n > t->hs_len)
            break;                                      /* wait for the rest */

        const u8 *m = t->hs + o + 4;
        u8 before[32];

        transcript_hash(t, before);

        if (t->state == TLS_HANDSHAKE)
            sha256_update(&t->transcript, t->hs + o, (unsigned int)(4 + n));

        switch (type)
        {
        case 2:                                         /* ServerHello */
            if (t->got_server_hello)
                return fail(t, "The site sent two greetings.");
            server_hello(t, m, n);
            break;
        case 8:                                         /* EncryptedExtensions */
            break;
        case 11:                                        /* Certificate */
            if (t->v12)
                certificate12(t, m, n);
            else
                certificate(t, m, n);
            break;
        case 12:                                        /* ServerKeyExchange (1.2) */
            if (!t->v12)
                return fail(t, "The site sent a handshake message MatrixOS doesn't understand.");
            server_key_exchange(t, m, n);
            break;
        case 14:                                        /* ServerHelloDone (1.2) */
            if (!t->v12)
                return fail(t, "The site sent a handshake message MatrixOS doesn't understand.");
            server_hello_done(t);
            break;
        case 15:                                        /* CertificateVerify */
            certificate_verify(t, m, n, before);
            break;
        case 13:                                        /* CertificateRequest */
            t->cert_requested = 1;
            break;
        case 20:                                        /* Finished */
            if (t->v12)
            {
                finished12(t, m, n, before);
                break;
            }
            finished(t, m, n, before);
            if (t->state != TLS_FAILED)
                complete_handshake(t);
            break;
        case 4:                                         /* NewSessionTicket: not used */
            break;
        case 0:                                         /* HelloRequest (1.2): ignored */
            break;
        case 24:                                        /* KeyUpdate */
            hkdf_expand_label(t->s_ap, "traffic upd", 0, 0, t->s_ap, 32);
            key_iv(t, t->s_ap, t->s_key, t->s_iv);
            t->s_seq = 0;
            if (n >= 1 && m[0] == 1)
            {
                u8 reply[5] = { 24, 0, 0, 1, 0 };
                send_record(t, 22, reply, 5);
                hkdf_expand_label(t->c_ap, "traffic upd", 0, 0, t->c_ap, 32);
                key_iv(t, t->c_ap, t->c_key, t->c_iv);
                t->c_seq = 0;
            }
            break;
        default:
            return fail(t, "The site sent a handshake message MatrixOS doesn't understand.");
        }

        o += 4 + n;
    }

    tmove(t->hs, t->hs + o, t->hs_len - o);
    t->hs_len -= o;
}

static void add_handshake(struct tls *t, const u8 *data, int n)
{
    if (t->hs_len + n > TLS_HS_BUF)
        return fail(t, "The site's handshake is too big for MatrixOS.");

    tcopy(t->hs + t->hs_len, data, n);
    t->hs_len += n;
    handshake_messages(t);
}

static void alert(struct tls *t, const u8 *a, int n)
{
    if (n >= 2 && a[1] == 0)
    {
        t->state = TLS_CLOSED;                          /* close_notify: a normal goodbye */
        return;
    }

    static const struct { int code; const char *text; } alerts[] = {
        { 40, "The site and MatrixOS couldn't agree on encryption (handshake failure)." },
        { 70, "This site only speaks a very old kind of encryption (TLS 1.1 or older)." },
        { 112, "The site doesn't know that name (unrecognized name)." },
        { 50, "The site couldn't read MatrixOS's message (decode error)." },
        { 47, "The site didn't like a value MatrixOS sent (illegal parameter)." },
    };

    for (unsigned int i = 0; i < sizeof(alerts) / sizeof(alerts[0]); i++)
        if (n >= 2 && a[1] == alerts[i].code)
            return fail(t, alerts[i].text);

    fail(t, "The site ended the secure connection with an error.");
}

/* A TLS 1.2 record: decrypt it (once the site has switched), then use it. */
static void record12(struct tls *t, u8 *r, int length)
{
    int type = r[0];
    u8 *body = r + 5;

    if (type == 20)
    {
        /* ChangeCipherSpec: from here on, the site encrypts. */
        if (!t->enc_send || t->enc_recv)
            return fail(t, "The site switched to encryption at the wrong time.");
        t->enc_recv = 1;
        t->s_seq = 0;
        return;
    }

    if (t->enc_recv)
    {
        u8 nonce[12], aad[13];
        unsigned long long seq = t->s_seq++;
        int chacha = suite_chacha(t->suite), explicit_len = chacha ? 0 : 8;
        int n = length - explicit_len - 16;
        int ok;

        if (n < 0)
            return fail(t, "A secure message from the site was too short.");

        for (int i = 0; i < 8; i++)
            aad[i] = (u8)(seq >> (56 - 8 * i));
        aad[8] = (u8)type;
        aad[9] = 3;
        aad[10] = 3;
        aad[11] = (u8)(n >> 8);
        aad[12] = (u8)n;

        if (chacha)
        {
            nonce_for(t->s_iv, seq, nonce);
            ok = chacha20_poly1305_open(t->s_key, nonce, aad, 13, body, n + 16);
        }
        else
        {
            tcopy(nonce, t->s_iv, 4);
            tcopy(nonce + 4, body, 8);
            body += 8;
            ok = aes128_gcm_open(t->s_key, nonce, aad, 13, body, n + 16);
        }

        if (!ok)
            return fail(t, "A secure message from the site didn't check out.");
        length = n;
    }

    if (type == 21)
        alert(t, body, length);
    else if (type == 22)
        add_handshake(t, body, length);
    else if (type == 23 && t->state == TLS_CONNECTED)
        t->deliver(t->ctx, body, length);
    else
        fail(t, "The site sent something unexpected.");
}

static void record(struct tls *t, u8 *r, int length)
{
    int type = r[0];
    u8 *body = r + 5;

    if (t->v12)
        return record12(t, r, length);

    if (type == 20)
        return;                                         /* ChangeCipherSpec: just for old boxes */

    if (type == 21 && !t->encrypted)
        return alert(t, body, length);

    if (type == 22 && !t->encrypted)
        return add_handshake(t, body, length);

    if (type != 23 || !t->encrypted)
        return fail(t, "The site sent something unexpected.");

    u8 nonce[12];
    int ok;

    nonce_for(t->s_iv, t->s_seq++, nonce);
    if (t->suite == 0x1301)
        ok = aes128_gcm_open(t->s_key, nonce, r, 5, body, length);
    else
        ok = chacha20_poly1305_open(t->s_key, nonce, r, 5, body, length);

    if (!ok)
        return fail(t, "A secure message from the site didn't check out.");

    /* Inner type is the last non-zero byte. */
    int n = length - 16;
    while (n > 0 && body[n - 1] == 0)
        n--;
    if (n == 0)
        return fail(t, "The site sent an empty secure message.");

    int inner = body[--n];

    if (inner == 22)
        add_handshake(t, body, n);
    else if (inner == 23 && t->state == TLS_CONNECTED)
        t->deliver(t->ctx, body, n);
    else if (inner == 21)
        alert(t, body, n);
    else
        fail(t, "The site sent something unexpected.");
}

void tls_receive(struct tls *t, const u8 *data, int length)
{
    while (length > 0 && t->state != TLS_FAILED && t->state != TLS_CLOSED)
    {
        int take = TLS_RECORD_BUF - t->rec_len;
        if (take > length)
            take = length;

        tcopy(t->rec + t->rec_len, data, take);
        t->rec_len += take;
        data += take;
        length -= take;

        /* Handle every complete record. */
        int o = 0;

        while (t->state != TLS_FAILED && t->state != TLS_CLOSED && o + 5 <= t->rec_len)
        {
            int n = t->rec[o + 3] << 8 | t->rec[o + 4];

            if (n > 16384 + 256)
                return fail(t, "The site sent a record that's too big.");
            if (o + 5 + n > t->rec_len)
                break;

            record(t, t->rec + o, n);
            o += 5 + n;
        }

        tmove(t->rec, t->rec + o, t->rec_len - o);
        t->rec_len -= o;
    }
}

void tls_write(struct tls *t, const u8 *data, int length)
{
    if (t->state == TLS_CONNECTED)
        send_record(t, 23, data, length);
}

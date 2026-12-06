/*
 * MatrixOS TLS 1.3 client (RFC 8446) - the "S" in HTTPS
 *
 *   1. We send a ClientHello with a fresh X25519 public key.
 *   2. The server answers with its own key; both sides now share a
 *      secret, and everything after that is encrypted.
 *   3. The server sends its certificate and a Finished message; we check
 *      Finished (proof that nobody changed the handshake on the way)
 *      and send ours.
 *   4. From then on, web pages travel encrypted (ChaCha20-Poly1305 or
 *      AES-128-GCM, whichever the server picks).
 *
 * Not done yet: checking the certificate itself (that the key really
 * belongs to the site). The connection is private from anyone watching,
 * but a determined attacker in the middle could pretend to be the site.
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
    u8 rec[5 + 1024 + 1 + 16];

    while (length > 0 || type != 23)
    {
        int n = length > 1024 ? 1024 : length;

        if (!t->encrypted)
        {
            rec[0] = (u8)type;
            rec[1] = 3;
            rec[2] = 1;
            rec[3] = (u8)(n >> 8);
            rec[4] = (u8)n;
            tcopy(rec + 5, data, n);
            t->send(t->ctx, rec, 5 + n);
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
    u8 hello[600];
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
    t->c_seq = t->s_seq = 0;
    t->suite = 0;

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
    tls_random(hello + n, 32); n += 32;                  /* random */
    hello[n++] = 32;                                     /* session id (for middleboxes) */
    tls_random(hello + n, 32); n += 32;
    put16(hello + n, 4); n += 2;                         /* cipher suites */
    put16(hello + n, 0x1303); n += 2;                    /* ChaCha20-Poly1305 */
    put16(hello + n, 0x1301); n += 2;                    /* AES-128-GCM */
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

    /* supported_groups: x25519 */
    put16(hello + n, 10); n += 2;
    put16(hello + n, 4); n += 2;
    put16(hello + n, 2); n += 2;
    put16(hello + n, 0x001d); n += 2;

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

    /* supported_versions: TLS 1.3 */
    put16(hello + n, 43); n += 2;
    put16(hello + n, 3); n += 2;
    hello[n++] = 2;
    put16(hello + n, 0x0304); n += 2;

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

    o += 1 + m[o];                                       /* session id */
    if (o + 3 > n)
        return fail(t, "The site sent a broken greeting.");

    t->suite = m[o] << 8 | m[o + 1];
    o += 3;                                              /* suite + compression */

    if (t->suite != 0x1301 && t->suite != 0x1303)
        return fail(t, "The site picked encryption MatrixOS doesn't have.");

    int version = 0x0303;
    const u8 *their_key = 0;

    if (o + 2 > n)
        return fail(t, "This site only speaks an older kind of encryption (TLS 1.2).");

    int ext_end = o + 2 + (m[o] << 8 | m[o + 1]);
    o += 2;

    while (o + 4 <= ext_end && ext_end <= n)
    {
        int type = m[o] << 8 | m[o + 1], len = m[o + 2] << 8 | m[o + 3];
        const u8 *v = m + o + 4;

        if (type == 43 && len >= 2)
            version = v[0] << 8 | v[1];
        if (type == 51 && len >= 4 && (v[0] << 8 | v[1]) == 0x001d && (v[2] << 8 | v[3]) == 32 && len >= 36)
            their_key = v + 4;

        o += 4 + len;
    }

    if (version != 0x0304)
        return fail(t, "This site only speaks an older kind of encryption (TLS 1.2).");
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
            certificate(t, m, n);
            break;
        case 15:                                        /* CertificateVerify */
            certificate_verify(t, m, n, before);
            break;
        case 13:                                        /* CertificateRequest */
            t->cert_requested = 1;
            break;
        case 20:                                        /* Finished */
            finished(t, m, n, before);
            if (t->state != TLS_FAILED)
                complete_handshake(t);
            break;
        case 4:                                         /* NewSessionTicket: not used */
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
        { 70, "This site only speaks an older kind of encryption (TLS 1.2)." },
        { 112, "The site doesn't know that name (unrecognized name)." },
        { 50, "The site couldn't read MatrixOS's message (decode error)." },
        { 47, "The site didn't like a value MatrixOS sent (illegal parameter)." },
    };

    for (unsigned int i = 0; i < sizeof(alerts) / sizeof(alerts[0]); i++)
        if (n >= 2 && a[1] == alerts[i].code)
            return fail(t, alerts[i].text);

    fail(t, "The site ended the secure connection with an error.");
}

static void record(struct tls *t, u8 *r, int length)
{
    int type = r[0];
    u8 *body = r + 5;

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

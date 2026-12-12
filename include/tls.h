/*
 * MatrixOS TLS 1.3 / 1.2 client (kernel/tls.c) and the crypto under it
 * (kernel/crypto.c). The TLS code doesn't know about TCP: it's handed
 * the bytes that arrive and calls send() with the bytes to send.
 */
#ifndef MATRIXOS_TLS_H
#define MATRIXOS_TLS_H

#include "matrixos.h"

/* crypto.c */
void hmac_sha256(const unsigned char *key, int key_len, const unsigned char *data, int len,
                 unsigned char out[32]);
void hkdf_extract(const unsigned char *salt, int salt_len, const unsigned char *ikm, int ikm_len,
                  unsigned char out[32]);
void hkdf_expand_label(const unsigned char secret[32], const char *label, const unsigned char *context,
                       int context_len, unsigned char *out, int length);
void x25519(unsigned char out[32], const unsigned char scalar[32], const unsigned char point[32]);
void x25519_public(unsigned char out[32], const unsigned char secret[32]);
void chacha20_poly1305_seal(const unsigned char key[32], const unsigned char nonce[12],
                            const unsigned char *aad, int aad_len, unsigned char *data, int length);
int chacha20_poly1305_open(const unsigned char key[32], const unsigned char nonce[12],
                           const unsigned char *aad, int aad_len, unsigned char *data, int length);
void aes128_gcm_seal(const unsigned char key[16], const unsigned char iv[12],
                     const unsigned char *aad, int aad_len, unsigned char *data, int length);
int aes128_gcm_open(const unsigned char key[16], const unsigned char iv[12],
                    const unsigned char *aad, int aad_len, unsigned char *data, int length);

/* pki.c: certificate checking */
void pki_set_roots(const unsigned char *data, int length);
int pki_check(const unsigned char *const *der, const int *lengths, int count, const char *host,
              const char *now, char *reason, int reason_max);
void pki_leaf_info(char *subject, char *issuer, char *expires);
int pki_check_handshake(int scheme, const unsigned char *msg, int len, const unsigned char *sig, int sig_len);
int pki_check_signature12(int scheme, const unsigned char *msg, int len, const unsigned char *sig, int sig_len);
int p256_ecdh(const unsigned char secret[32], const unsigned char *their_point, int their_len,
              unsigned char our_public[65], unsigned char shared_x[32]);

/* tls.c */
enum { TLS_IDLE, TLS_HANDSHAKE, TLS_CONNECTED, TLS_CLOSED, TLS_FAILED };
enum { TLS_CERT_UNKNOWN, TLS_CERT_TRUSTED, TLS_CERT_UNTRUSTED };

#define TLS_RECORD_BUF  (18 * 1024)
#define TLS_HS_BUF      (64 * 1024)

struct tls
{
    int state;
    char error[96];
    char host[128];

    /* where bytes go */
    void (*send)(void *ctx, const unsigned char *data, int length);
    void (*deliver)(void *ctx, const unsigned char *data, int length);
    void *ctx;

    /* handshake */
    unsigned char secret[32], public_key[32];
    struct sha256_context transcript;
    int suite;                          /* 0x1301 AES-128-GCM, 0x1303 ChaCha20-Poly1305 */
    int got_server_hello, encrypted, cert_requested;
    int cert_state;                     /* TLS_CERT_* */
    int verified_handshake;             /* CertificateVerify checked out */
    char cert_reason[96];               /* why not trusted, or the root that vouched for it */
    char cert_subject[64], cert_issuer[96], cert_expires[16];  /* the site's certificate */
    unsigned char handshake_secret[32], c_hs[32], s_hs[32], c_ap[32], s_ap[32];

    /* traffic keys */
    unsigned char c_key[32], c_iv[12], s_key[32], s_iv[12];
    unsigned long long c_seq, s_seq;

    /* TLS 1.2 (when the site doesn't speak 1.3) */
    int v12;                            /* 1: this connection is TLS 1.2 */
    int ems;                            /* extended master secret (RFC 7627) */
    int enc_send, enc_recv;             /* 1.2 switches each direction on its own */
    int group;                          /* 1.2 key exchange: 0x001d X25519, 0x0017 P-256 */
    unsigned char client_random[32], server_random[32], master[48];
    unsigned char pre_master[32];
    int have_pre_master;

    /* incoming */
    unsigned char *rec;
    int rec_len;
    unsigned char *hs;
    int hs_len;
};

/* Buffers: rec >= TLS_RECORD_BUF bytes, hs >= TLS_HS_BUF bytes. */
void tls_start(struct tls *t, const char *host, unsigned char *rec_buf, unsigned char *hs_buf);
void tls_receive(struct tls *t, const unsigned char *data, int length);
void tls_write(struct tls *t, const unsigned char *data, int length);
void tls_random(unsigned char *out, int length);       /* provided by the system */
void tls_now(char out[16]);                             /* YYYYMMDDHHMMSS, provided by the system */

#endif

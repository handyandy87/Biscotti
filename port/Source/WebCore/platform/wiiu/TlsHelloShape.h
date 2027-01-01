// Sets up an OpenSSL client SSL_CTX so its ClientHello carries what Safari 26.6.1's does: the same
// 20 cipher suites in Safari's order, X25519, P-256, P-384 and P-521 with a key share for X25519
// only, Safari's signature algorithms with 0805 twice, status_request, signed_certificate_timestamp,
// zlib certificate compression and padding, and no encrypt_then_mac or post_handshake_auth.
// Plain C, so tlstest builds the same code on the Mac.
//
// Call it on a fresh SSL_CTX after anything else that sets ciphers, groups or signature
// algorithms, and before SSL_new, which copies them. OpenSSL has to be built with
// enable-weak-ssl-ciphers for the three 3DES suites and with zlib for compress_certificate;
// without them those items are left out and the rest still applies. The cipher list names only
// the three DES-CBC3 suites from that weak set, so RC4 never goes on the wire. The minimum TLS
// version stays whatever the caller set.

#pragma once

#include <openssl/ssl.h>

#define TLS_HELLO_SAFARI_CIPHERS \
    "ECDHE-ECDSA-AES256-GCM-SHA384:" \
    "ECDHE-ECDSA-AES128-GCM-SHA256:" \
    "ECDHE-ECDSA-CHACHA20-POLY1305:" \
    "ECDHE-RSA-AES256-GCM-SHA384:" \
    "ECDHE-RSA-AES128-GCM-SHA256:" \
    "ECDHE-RSA-CHACHA20-POLY1305:" \
    "ECDHE-ECDSA-AES256-SHA:" \
    "ECDHE-ECDSA-AES128-SHA:" \
    "ECDHE-RSA-AES256-SHA:" \
    "ECDHE-RSA-AES128-SHA:" \
    "AES256-GCM-SHA384:" \
    "AES128-GCM-SHA256:" \
    "AES256-SHA:" \
    "AES128-SHA:" \
    "ECDHE-ECDSA-DES-CBC3-SHA:" \
    "ECDHE-RSA-DES-CBC3-SHA:" \
    "DES-CBC3-SHA"

#define TLS_HELLO_SAFARI_CIPHERS_TLS1_3 \
    "TLS_AES_128_GCM_SHA256:" \
    "TLS_AES_256_GCM_SHA384:" \
    "TLS_CHACHA20_POLY1305_SHA256"

// Without a * in the list, only the first group gets a key share.
#define TLS_HELLO_SAFARI_GROUPS "X25519:P-256:P-384:P-521"

typedef int (*TlsHelloSecurityCallback)(const SSL*, const SSL_CTX*, int, int, int, void*, void*);

static TlsHelloSecurityCallback tlsHelloDefaultSecurity;

// Lets rsa_pkcs1_sha1 (0201) into the list the hello offers and asks OpenSSL's own callback about
// everything else. A server that signs with SHA-1 is still refused, since that check is a
// different op.
static inline int tlsHelloSecurity(const SSL* ssl, const SSL_CTX* ctx, int op, int bits, int nid, void* other, void* ex)
{
    if (op == SSL_SECOP_SIGALG_SUPPORTED && nid == NID_sha1)
        return 1;
    return tlsHelloDefaultSecurity(ssl, ctx, op, bits, nid, other, ex);
}

// OpenSSL only asks for SCTs when a CT callback is set. This one takes whatever comes back.
static inline int tlsHelloAcceptScts(const CT_POLICY_EVAL_CTX* ctx, const STACK_OF(SCT)* scts, void* arg)
{
    (void)ctx;
    (void)scts;
    (void)arg;
    return 1;
}

// Returns 1 when every call took, 0 when one didn't, which leaves that item as it was.
static inline int tlsHelloShapeSafari(SSL_CTX* ctx)
{
    // Hash and key type pairs in Safari's order. SSL_CTX_set1_sigalgs keeps a repeated pair where
    // the string form drops it.
    static const int sigalgs[] = {
        NID_sha256, EVP_PKEY_EC,
        NID_sha256, EVP_PKEY_RSA_PSS,
        NID_sha256, EVP_PKEY_RSA,
        NID_sha384, EVP_PKEY_EC,
        NID_sha384, EVP_PKEY_RSA_PSS,
        NID_sha384, EVP_PKEY_RSA_PSS,
        NID_sha384, EVP_PKEY_RSA,
        NID_sha512, EVP_PKEY_RSA_PSS,
        NID_sha512, EVP_PKEY_RSA,
        NID_sha1, EVP_PKEY_RSA,
    };
    int certCompression[] = { TLSEXT_comp_cert_zlib };
    int ok = 1;

    ok &= SSL_CTX_set_cipher_list(ctx, TLS_HELLO_SAFARI_CIPHERS) == 1;
    ok &= SSL_CTX_set_ciphersuites(ctx, TLS_HELLO_SAFARI_CIPHERS_TLS1_3) == 1;
    ok &= SSL_CTX_set1_groups_list(ctx, TLS_HELLO_SAFARI_GROUPS) == 1;
    ok &= SSL_CTX_set1_sigalgs(ctx, sigalgs, sizeof(sigalgs) / sizeof(sigalgs[0])) == 1;

    if (SSL_CTX_get_security_callback(ctx) != tlsHelloSecurity) {
        tlsHelloDefaultSecurity = SSL_CTX_get_security_callback(ctx);
        SSL_CTX_set_security_callback(ctx, tlsHelloSecurity);
    }

    SSL_CTX_set_options(ctx, SSL_OP_NO_ENCRYPT_THEN_MAC | SSL_OP_TLSEXT_PADDING);
    SSL_CTX_set_post_handshake_auth(ctx, 0);
    ok &= SSL_CTX_set_tlsext_status_type(ctx, TLSEXT_STATUSTYPE_ocsp) == 1;
    ok &= SSL_CTX_set_ct_validation_callback(ctx, tlsHelloAcceptScts, NULL) == 1;
    ok &= SSL_CTX_set1_cert_comp_preference(ctx, certCompression, 1) == 1;
    return ok;
}

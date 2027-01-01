// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Adapter for internal k27 registration tests with the May 2026 source provider.
// Only the provider's call site is redirected. Publish through XNU exactly once.
#include <kern/debug.h>
#include <libkern/crypto/register_crypto.h>
#include <corecrypto/ccmd5.h>
#include <corecrypto/ccsha1.h>
#include <corecrypto/ccsha2.h>

static const struct ccdigest_info *
descriptor(crypto_digest_alg_t alg)
{
    switch (alg) {
    case CRYPTO_DIGEST_ALG_MD5:    return ccmd5_di();
    case CRYPTO_DIGEST_ALG_SHA1:   return ccsha1_di();
    case CRYPTO_DIGEST_ALG_SHA256: return ccsha256_di();
    case CRYPTO_DIGEST_ALG_SHA384: return ccsha384_di();
    case CRYPTO_DIGEST_ALG_SHA512: return ccsha512_di();
    default: panic("Surface M2 invalid digest algorithm");
    }
}

static size_t digest_size(crypto_digest_alg_t alg) { return ccdigest_di_size(descriptor(alg)); }
static size_t mac_size(crypto_digest_alg_t alg) { return cchmac_di_size(descriptor(alg)); }

static void
check_buffer(const void *p, size_t size, size_t required, size_t alignment)
{
    if (!p || (uintptr_t)p % alignment || size < required) {
        panic("Surface M2 invalid crypto buffer");
    }
}

static void
digest_init(crypto_digest_alg_t alg, void *ctx, size_t n)
{
    check_buffer(ctx, n, digest_size(alg), _Alignof(struct ccdigest_ctx));
    ccdigest_init(descriptor(alg), ctx);
}

static void
digest_update(crypto_digest_alg_t alg, void *ctx, size_t n, const void *data, size_t len)
{
    check_buffer(ctx, n, digest_size(alg), _Alignof(struct ccdigest_ctx));
    ccdigest_update(descriptor(alg), ctx, len, data);
}

static void
legacy_final(const struct ccdigest_info *di, ccdigest_ctx_t ctx, void *out)
{
    ccdigest_final(di, ctx, out);
}

static void
digest_final(crypto_digest_alg_t alg, void *ctx, size_t n, void *out, size_t size)
{
    const struct ccdigest_info *di = descriptor(alg);
    check_buffer(ctx, n, ccdigest_di_size(di), _Alignof(struct ccdigest_ctx));
    check_buffer(out, size, di->output_size, 1);
    ccdigest_final(di, ctx, out);
    ccdigest_di_clear(di, ctx);
}

static void
digest_one(crypto_digest_alg_t alg, const void *data, size_t len, void *out, size_t size)
{
    const struct ccdigest_info *di = descriptor(alg);
    check_buffer(out, size, di->output_size, 1);
    ccdigest(di, len, data, out);
}

static void
mac_init(crypto_digest_alg_t alg, void *ctx, size_t n, const void *key, size_t keylen)
{
    check_buffer(ctx, n, mac_size(alg), _Alignof(struct cchmac_ctx));
    cchmac_init(descriptor(alg), ctx, keylen, key);
}

static void
mac_update(crypto_digest_alg_t alg, void *ctx, size_t n, const void *data, size_t len)
{
    check_buffer(ctx, n, mac_size(alg), _Alignof(struct cchmac_ctx));
    cchmac_update(descriptor(alg), ctx, len, data);
}

static void
mac_final(crypto_digest_alg_t alg, void *ctx, size_t n, void *tag, size_t size)
{
    const struct ccdigest_info *di = descriptor(alg);
    check_buffer(ctx, n, cchmac_di_size(di), _Alignof(struct cchmac_ctx));
    check_buffer(tag, size, di->output_size, 1);
    cchmac_final(di, ctx, tag);
    cchmac_di_clear(di, ctx);
}

static bool
mac_final_verify(crypto_digest_alg_t alg, void *ctx, size_t n, const void *tag, size_t size)
{
    unsigned char expected[CCSHA512_OUTPUT_SIZE];
    mac_final(alg, ctx, n, expected, sizeof(expected));
    bool ok = tag && size == descriptor(alg)->output_size && cc_cmp_safe(size, expected, tag) == 0;
    cc_clear(sizeof(expected), expected);
    return ok;
}

static void
mac_one(crypto_digest_alg_t alg, const void *key, size_t keylen,
    const void *data, size_t len, void *out, size_t size)
{
    const struct ccdigest_info *di = descriptor(alg);
    check_buffer(out, size, di->output_size, 1);
    cchmac(di, keylen, key, len, data, out);
}

static bool
mac_verify(crypto_digest_alg_t alg, const void *key, size_t keylen,
    const void *data, size_t len, const void *tag, size_t size)
{
    unsigned char expected[CCSHA512_OUTPUT_SIZE];
    if (!tag || size != descriptor(alg)->output_size) {
        return false;
    }
    mac_one(alg, key, keylen, data, len, expected, sizeof(expected));
    bool ok = cc_cmp_safe(size, expected, tag) == 0;
    cc_clear(sizeof(expected), expected);
    return ok;
}

int
surface_m2_register_provider(const crypto_functions_t table)
{
    if (!table || !table->ccrng_fn || !table->random_generate_fn || !table->random_uniform_fn ||
        !table->random_kmem_ctx_size_fn || !table->random_kmem_init_fn ||
        table->digest_fn || table->hmac_generate_fn || table->hmac_verify_fn) {
        panic("Surface M2 incompatible provider registration");
    }
    table->ccdigest_final_fn = legacy_final;
    table->digest_ctx_size_fn = digest_size;
    table->digest_init_fn = digest_init;
    table->digest_update_fn = digest_update;
    table->digest_final_fn = digest_final;
    table->digest_fn = digest_one;
    table->hmac_ctx_size_fn = mac_size;
    table->hmac_init_fn = mac_init;
    table->hmac_update_fn = mac_update;
    table->hmac_final_generate_fn = mac_final;
    table->hmac_final_verify_fn = mac_final_verify;
    table->hmac_generate_fn = mac_one;
    table->hmac_verify_fn = mac_verify;
    if (register_crypto_functions(table)) {
        panic("Surface M2 duplicate crypto registration");
    }
    return 0;
}

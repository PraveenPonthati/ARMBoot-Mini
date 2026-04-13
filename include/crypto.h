#ifndef CRYPTO_H
#define CRYPTO_H

#include <stdint.h>
#include <stddef.h>

/*
 * crypto.h — Pure-C SHA-256 and HMAC-SHA256
 *
 * No dynamic allocation, no stdlib (freestanding).
 * HMAC key length is fixed at 32 bytes for simplicity.
 */

#define SHA256_BLOCK_SIZE  64U   /* bytes per compression block  */
#define SHA256_DIGEST_SIZE 32U   /* bytes in output hash          */
#define HMAC_KEY_SIZE      32U   /* expected key length           */

/* -----------------------------------------------------------------------
 * SHA-256 context
 * ----------------------------------------------------------------------- */
typedef struct {
    uint32_t state[8];           /* running hash state H0..H7     */
    uint8_t  buf[SHA256_BLOCK_SIZE]; /* partial block buffer       */
    uint64_t bit_count;          /* total bits processed so far   */
    uint32_t buf_len;            /* bytes currently in buf[]      */
} sha256_ctx_t;

/* Initialise a fresh SHA-256 context. */
void sha256_init(sha256_ctx_t *ctx);

/* Feed len bytes of data into an ongoing SHA-256 computation. */
void sha256_update(sha256_ctx_t *ctx, const uint8_t *data, size_t len);

/* Finalise and write the 32-byte digest into out[]. */
void sha256_final(sha256_ctx_t *ctx, uint8_t out[SHA256_DIGEST_SIZE]);

/* One-shot convenience wrapper. */
void sha256(const uint8_t *data, size_t len, uint8_t out[SHA256_DIGEST_SIZE]);

/* -----------------------------------------------------------------------
 * HMAC-SHA256
 * ----------------------------------------------------------------------- */
typedef struct {
    sha256_ctx_t inner;          /* inner hash context  */
    sha256_ctx_t outer;          /* outer hash context  */
} hmac_sha256_ctx_t;

/* Initialise HMAC-SHA256 with a key of key_len bytes.
 * key_len must be <= SHA256_BLOCK_SIZE (64). */
void hmac_sha256_init(hmac_sha256_ctx_t *ctx,
                      const uint8_t *key, size_t key_len);

/* Feed data into an ongoing HMAC computation. */
void hmac_sha256_update(hmac_sha256_ctx_t *ctx,
                        const uint8_t *data, size_t len);

/* Finalise and write the 32-byte MAC tag into out[]. */
void hmac_sha256_final(hmac_sha256_ctx_t *ctx,
                       uint8_t out[SHA256_DIGEST_SIZE]);

/* One-shot HMAC-SHA256. */
void hmac_sha256(const uint8_t *key,  size_t key_len,
                 const uint8_t *data, size_t data_len,
                 uint8_t out[SHA256_DIGEST_SIZE]);

/* -----------------------------------------------------------------------
 * Constant-time comparison (avoids timing side-channels)
 * Returns 0 if equal, non-zero if not equal.
 * ----------------------------------------------------------------------- */
int crypto_memcmp(const void *a, const void *b, size_t n);

/* -----------------------------------------------------------------------
 * CRC-32 (IEEE 802.3 polynomial, same as zlib/binutils)
 * ----------------------------------------------------------------------- */
uint32_t crc32(const uint8_t *data, size_t len);

/* Update a running CRC (pass 0xFFFFFFFF as initial value,
 * then XOR result with 0xFFFFFFFF to finalise). */
uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len);

#endif /* CRYPTO_H */

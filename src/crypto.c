/*
 * crypto.c — Pure-C SHA-256, HMAC-SHA256, and CRC-32
 *
 * SHA-256 reference: FIPS 180-4
 * No dynamic memory, no standard library (freestanding).
 *
 * Performance note: this is a correctness-first implementation
 * targeting bootloaders where code size matters more than speed.
 */

#include "crypto.h"

/* -----------------------------------------------------------------------
 * Internal helpers
 * ----------------------------------------------------------------------- */

/* Rotate right (circular shift) of a 32-bit value */
static inline uint32_t rotr32(uint32_t x, uint32_t n)
{
    return (x >> n) | (x << (32U - n));
}

/* Big-endian 32-bit load */
static inline uint32_t be32_load(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24)
         | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] <<  8)
         | ((uint32_t)p[3]);
}

/* Big-endian 32-bit store */
static inline void be32_store(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >>  8);
    p[3] = (uint8_t)(v);
}

/* Big-endian 64-bit store */
static inline void be64_store(uint8_t *p, uint64_t v)
{
    be32_store(p,     (uint32_t)(v >> 32));
    be32_store(p + 4, (uint32_t)(v));
}

/* -----------------------------------------------------------------------
 * SHA-256 constants: first 32 bits of the fractional parts of the
 * cube roots of the first 64 primes (FIPS 180-4 §4.2.2).
 * ----------------------------------------------------------------------- */
static const uint32_t K[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
    0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
    0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
    0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
    0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
    0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
    0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
    0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
};

/* Initial hash values: first 32 bits of fractional parts of
 * the square roots of the first 8 primes (FIPS 180-4 §5.3.3). */
static const uint32_t H0[8] = {
    0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
    0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U,
};

/* -----------------------------------------------------------------------
 * SHA-256 — compress one 512-bit (64-byte) block
 * ----------------------------------------------------------------------- */
static void sha256_compress(uint32_t state[8], const uint8_t block[64])
{
    uint32_t W[64];
    uint32_t a, b, c, d, e, f, g, h;
    uint32_t T1, T2;
    uint32_t i;

    /* Prepare message schedule */
    for (i = 0; i < 16U; i++) {
        W[i] = be32_load(block + i * 4U);
    }
    for (i = 16U; i < 64U; i++) {
        uint32_t s0 = rotr32(W[i-15], 7)  ^ rotr32(W[i-15], 18) ^ (W[i-15] >> 3);
        uint32_t s1 = rotr32(W[i-2],  17) ^ rotr32(W[i-2],  19) ^ (W[i-2]  >> 10);
        W[i] = W[i-16] + s0 + W[i-7] + s1;
    }

    /* Initialise working variables */
    a = state[0]; b = state[1]; c = state[2]; d = state[3];
    e = state[4]; f = state[5]; g = state[6]; h = state[7];

    /* 64 rounds */
    for (i = 0; i < 64U; i++) {
        uint32_t S1   = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch   = (e & f) ^ (~e & g);
        uint32_t S0   = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj  = (a & b) ^ (a & c) ^ (b & c);

        T1 = h + S1 + ch + K[i] + W[i];
        T2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + T1;
        d = c;
        c = b;
        b = a;
        a = T1 + T2;
    }

    /* Add compressed chunk to current hash value */
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

/* -----------------------------------------------------------------------
 * sha256_init
 * ----------------------------------------------------------------------- */
void sha256_init(sha256_ctx_t *ctx)
{
    for (int i = 0; i < 8; i++) {
        ctx->state[i] = H0[i];
    }
    ctx->bit_count = 0U;
    ctx->buf_len   = 0U;
}

/* -----------------------------------------------------------------------
 * sha256_update
 * ----------------------------------------------------------------------- */
void sha256_update(sha256_ctx_t *ctx, const uint8_t *data, size_t len)
{
    ctx->bit_count += (uint64_t)len * 8U;

    size_t remaining = len;
    size_t offset    = 0U;

    /* Fill partial block buffer first */
    if (ctx->buf_len > 0U) {
        uint32_t space = SHA256_BLOCK_SIZE - ctx->buf_len;
        uint32_t take  = (remaining < space) ? (uint32_t)remaining : space;
        for (uint32_t i = 0; i < take; i++) {
            ctx->buf[ctx->buf_len + i] = data[i];
        }
        ctx->buf_len += take;
        offset       += take;
        remaining    -= take;

        if (ctx->buf_len == SHA256_BLOCK_SIZE) {
            sha256_compress(ctx->state, ctx->buf);
            ctx->buf_len = 0U;
        }
    }

    /* Compress full blocks directly from data */
    while (remaining >= SHA256_BLOCK_SIZE) {
        sha256_compress(ctx->state, data + offset);
        offset    += SHA256_BLOCK_SIZE;
        remaining -= SHA256_BLOCK_SIZE;
    }

    /* Copy leftover into partial block buffer */
    for (size_t i = 0; i < remaining; i++) {
        ctx->buf[i] = data[offset + i];
    }
    ctx->buf_len = (uint32_t)remaining;
}

/* -----------------------------------------------------------------------
 * sha256_final
 * ----------------------------------------------------------------------- */
void sha256_final(sha256_ctx_t *ctx, uint8_t out[SHA256_DIGEST_SIZE])
{
    /* Append 0x80 padding byte */
    ctx->buf[ctx->buf_len++] = 0x80U;

    /* If no room for 8-byte length field, compress and start a new block */
    if (ctx->buf_len > (SHA256_BLOCK_SIZE - 8U)) {
        /* Zero-pad remainder of this block */
        while (ctx->buf_len < SHA256_BLOCK_SIZE) {
            ctx->buf[ctx->buf_len++] = 0x00U;
        }
        sha256_compress(ctx->state, ctx->buf);
        ctx->buf_len = 0U;
    }

    /* Zero-pad up to the length field position */
    while (ctx->buf_len < (SHA256_BLOCK_SIZE - 8U)) {
        ctx->buf[ctx->buf_len++] = 0x00U;
    }

    /* Append message length in bits as a 64-bit big-endian integer */
    be64_store(ctx->buf + SHA256_BLOCK_SIZE - 8U, ctx->bit_count);

    sha256_compress(ctx->state, ctx->buf);

    /* Write digest (big-endian) */
    for (int i = 0; i < 8; i++) {
        be32_store(out + i * 4, ctx->state[i]);
    }
}

/* -----------------------------------------------------------------------
 * sha256 — one-shot
 * ----------------------------------------------------------------------- */
void sha256(const uint8_t *data, size_t len, uint8_t out[SHA256_DIGEST_SIZE])
{
    sha256_ctx_t ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, data, len);
    sha256_final(&ctx, out);
}

/* -----------------------------------------------------------------------
 * HMAC-SHA256 (RFC 2104)
 *
 * ipad = 0x36 repeated 64 times
 * opad = 0x5C repeated 64 times
 *
 * HMAC(K, m) = H( (K XOR opad) || H( (K XOR ipad) || m ) )
 * ----------------------------------------------------------------------- */
void hmac_sha256_init(hmac_sha256_ctx_t *ctx,
                      const uint8_t *key, size_t key_len)
{
    uint8_t k_ipad[SHA256_BLOCK_SIZE];
    uint8_t k_opad[SHA256_BLOCK_SIZE];
    uint8_t k_hash[SHA256_DIGEST_SIZE];

    /* If key longer than block size, hash it first */
    if (key_len > SHA256_BLOCK_SIZE) {
        sha256(key, key_len, k_hash);
        key     = k_hash;
        key_len = SHA256_DIGEST_SIZE;
    }

    /* Build ipad and opad */
    for (size_t i = 0; i < SHA256_BLOCK_SIZE; i++) {
        uint8_t k = (i < key_len) ? key[i] : 0U;
        k_ipad[i] = k ^ 0x36U;
        k_opad[i] = k ^ 0x5CU;
    }

    /* Inner hash: H(K XOR ipad || ...) */
    sha256_init(&ctx->inner);
    sha256_update(&ctx->inner, k_ipad, SHA256_BLOCK_SIZE);

    /* Outer hash: H(K XOR opad || ...) — message added in final */
    sha256_init(&ctx->outer);
    sha256_update(&ctx->outer, k_opad, SHA256_BLOCK_SIZE);
}

void hmac_sha256_update(hmac_sha256_ctx_t *ctx,
                        const uint8_t *data, size_t len)
{
    sha256_update(&ctx->inner, data, len);
}

void hmac_sha256_final(hmac_sha256_ctx_t *ctx,
                       uint8_t out[SHA256_DIGEST_SIZE])
{
    uint8_t inner_hash[SHA256_DIGEST_SIZE];
    sha256_final(&ctx->inner, inner_hash);

    /* Feed inner hash into outer */
    sha256_update(&ctx->outer, inner_hash, SHA256_DIGEST_SIZE);
    sha256_final(&ctx->outer, out);
}

void hmac_sha256(const uint8_t *key,  size_t key_len,
                 const uint8_t *data, size_t data_len,
                 uint8_t out[SHA256_DIGEST_SIZE])
{
    hmac_sha256_ctx_t ctx;
    hmac_sha256_init(&ctx, key, key_len);
    hmac_sha256_update(&ctx, data, data_len);
    hmac_sha256_final(&ctx, out);
}

/* -----------------------------------------------------------------------
 * crypto_memcmp — constant-time compare (no early exit)
 * ----------------------------------------------------------------------- */
int crypto_memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    uint8_t diff = 0U;
    for (size_t i = 0; i < n; i++) {
        diff |= pa[i] ^ pb[i];
    }
    return (int)diff;  /* 0 = equal */
}

/* -----------------------------------------------------------------------
 * CRC-32 (IEEE 802.3 / zlib polynomial 0xEDB88320 reflected)
 *
 * Using a small 16-entry lookup table (nibble-based) to save code space.
 * A full 256-entry table would be faster but uses 1KB of flash.
 * ----------------------------------------------------------------------- */
static const uint32_t crc32_table[16] = {
    0x00000000U, 0x1DB71064U, 0x3B6E20C8U, 0x26D930ACU,
    0x76DC4190U, 0x6B6B51F4U, 0x4DB26158U, 0x5005713CU,
    0xEDB88320U, 0xF00F9344U, 0xD6D6A3E8U, 0xCB61B38CU,
    0x9B64C2B0U, 0x86D3D2D4U, 0xA00AE278U, 0xBDBDF21CU,
};

uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        crc = crc32_table[(crc ^ data[i]) & 0x0FU] ^ (crc >> 4);
        crc = crc32_table[(crc ^ (data[i] >> 4)) & 0x0FU] ^ (crc >> 4);
    }
    return crc;
}

uint32_t crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFU;
    crc = crc32_update(crc, data, len);
    return crc ^ 0xFFFFFFFFU;
}

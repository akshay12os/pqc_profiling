/**
 * @file gf2x.c
 * @brief Constant-time multiplication of two polynomials over GF(2) mod X^n - 1,
 *        for 32-bit cores without a carry-less multiply instruction
 *        (e.g. ESP32-P4, RV32IMAFC). Drop-in replacement for the HQC reference gf2x.c.
 *
 * @details
 * Differences from the reference implementation (paper revision):
 *  - Word products: a 32x32 -> 64-bit carry-less product is computed from 16 ordinary
 *    integer multiplications on operands masked to every 4th bit ("multiplication with
 *    holes", as in BearSSL's constant-time GHASH). With 32-bit operands at most 8 partial
 *    products land on any result bit, so the counts never carry into the next kept bit.
 *    No secret-dependent branches or table lookups.
 *  - 64x64 -> 128-bit products use one Karatsuba step on 32-bit halves (3 bmul32).
 *  - Recursive Karatsuba on 64-bit words down to KARATSUBA_THRESHOLD words, schoolbook
 *    below. The low and high half-products are written directly into the result, so each
 *    level only needs 4*ceil(n/2) temporary words (reference: 8*n). The total temporary
 *    buffer is below 4*n + 64 words instead of 16*n.
 *  - reduce() is unchanged.
 */

#include "gf2x.h"
#include <stdint.h>
#include <string.h>
#include "parameters.h"

/** @def KARATSUBA_THRESHOLD
 *  @brief Input size (in 64-bit words) at or below which schoolbook multiplication is used.
 */
#ifndef KARATSUBA_THRESHOLD
#define KARATSUBA_THRESHOLD 1
#endif

/** @def TMP_BUFFER_WORDS
 *  @brief Temporary buffer for the recursive Karatsuba (64-bit words); < 4n + 64 suffices.
 */
#define TMP_BUFFER_WORDS (4 * VEC_N_SIZE_64 + 64)

/**
 * @brief Constant-time carry-less product of two 32-bit words (64-bit result).
 */
static inline uint64_t bmul32(uint32_t x, uint32_t y) {
    uint32_t x0 = x & 0x11111111u, x1 = x & 0x22222222u, x2 = x & 0x44444444u, x3 = x & 0x88888888u;
    uint32_t y0 = y & 0x11111111u, y1 = y & 0x22222222u, y2 = y & 0x44444444u, y3 = y & 0x88888888u;

    uint64_t z0 = ((uint64_t)x0 * y0) ^ ((uint64_t)x1 * y3) ^ ((uint64_t)x2 * y2) ^ ((uint64_t)x3 * y1);
    uint64_t z1 = ((uint64_t)x0 * y1) ^ ((uint64_t)x1 * y0) ^ ((uint64_t)x2 * y3) ^ ((uint64_t)x3 * y2);
    uint64_t z2 = ((uint64_t)x0 * y2) ^ ((uint64_t)x1 * y1) ^ ((uint64_t)x2 * y0) ^ ((uint64_t)x3 * y3);
    uint64_t z3 = ((uint64_t)x0 * y3) ^ ((uint64_t)x1 * y2) ^ ((uint64_t)x2 * y1) ^ ((uint64_t)x3 * y0);

    z0 &= 0x1111111111111111ULL;
    z1 &= 0x2222222222222222ULL;
    z2 &= 0x4444444444444444ULL;
    z3 &= 0x8888888888888888ULL;
    return z0 | z1 | z2 | z3;
}

/**
 * @brief Carry-less product of two 64-bit words: (hi:lo) = a * b. One Karatsuba step.
 */
static inline void bmul64(uint64_t *lo, uint64_t *hi, uint64_t a, uint64_t b) {
    uint32_t a0 = (uint32_t)a, a1 = (uint32_t)(a >> 32);
    uint32_t b0 = (uint32_t)b, b1 = (uint32_t)(b >> 32);
    uint64_t p0 = bmul32(a0, b0);
    uint64_t p2 = bmul32(a1, b1);
    uint64_t p1 = bmul32(a0 ^ a1, b0 ^ b1) ^ p0 ^ p2;
    *lo = p0 ^ (p1 << 32);
    *hi = p2 ^ (p1 >> 32);
}

/**
 * @brief Schoolbook multiplication over GF(2): r (2n words) = a * b (n words each).
 */
static void schoolbook_mul(uint64_t *r, const uint64_t *a, const uint64_t *b, size_t n) {
    memset(r, 0, 2 * n * sizeof(uint64_t));
    for (size_t i = 0; i < n; i++) {
        for (size_t j = 0; j < n; j++) {
            uint64_t lo, hi;
            bmul64(&lo, &hi, a[i], b[j]);
            r[i + j] ^= lo;
            r[i + j + 1] ^= hi;
        }
    }
}

/**
 * @brief Karatsuba multiplication: r (2n words) = a * b (n words each).
 *
 * a0*b0 goes to r[0 .. 2*n0), a1*b1 to r[2m .. 2n); only the middle product and the
 * operand sums use tmp (4*n1 words), children use the rest of tmp.
 */
static void karatsuba_mul(uint64_t *r, const uint64_t *a, const uint64_t *b, size_t n, uint64_t *tmp) {
    if (n <= KARATSUBA_THRESHOLD) {
        schoolbook_mul(r, a, b, n);
        return;
    }

    size_t m = n >> 1;
    size_t n0 = m;      /* low half length  */
    size_t n1 = n - m;  /* high half length (n1 >= n0) */

    uint64_t *ta = tmp;            /* a0 + a1, n1 words */
    uint64_t *tb = ta + n1;        /* b0 + b1, n1 words */
    uint64_t *zmid = tb + n1;      /* (a0+a1)(b0+b1), 2*n1 words */
    uint64_t *child = zmid + 2 * n1;

    karatsuba_mul(r, a, b, n0, child);                  /* z0 -> r[0 .. 2n0)       */
    karatsuba_mul(r + 2 * m, a + m, b + m, n1, child);  /* z2 -> r[2m .. 2m+2n1)   */

    for (size_t i = 0; i < n1; i++) {
        uint64_t loa = (i < n0 ? a[i] : 0);
        uint64_t lob = (i < n0 ? b[i] : 0);
        ta[i] = loa ^ a[m + i];
        tb[i] = lob ^ b[m + i];
    }
    karatsuba_mul(zmid, ta, tb, n1, child);

    /* middle term = zmid ^ z0 ^ z2, then add it at offset m */
    for (size_t i = 0; i < 2 * n0; i++) zmid[i] ^= r[i];
    for (size_t i = 0; i < 2 * n1; i++) zmid[i] ^= r[2 * m + i];
    for (size_t i = 0; i < 2 * n1; i++) r[m + i] ^= zmid[i];
}

/**
 * @brief Modular reduction of a degree < 2*n polynomial mod (X^n - 1). Unchanged.
 */
static void reduce(uint64_t *o, const uint64_t *a) {
    for (size_t i = 0; i < VEC_N_SIZE_64; i++) {
        uint64_t r = a[i + VEC_N_SIZE_64 - 1] >> (PARAM_N & 0x3F);
        uint64_t carry = a[i + VEC_N_SIZE_64] << (64 - (PARAM_N & 0x3F));
        o[i] = a[i] ^ r ^ carry;
    }
    o[VEC_N_SIZE_64 - 1] &= BITMASK(PARAM_N, 64);
}

/**
 * @brief Carry-less multiplication mod (X^PARAM_N - 1).
 *
 * @param[out] o   Result buffer, size VEC_N_SIZE_64 words.
 * @param[in]  a1  Operand polynomial a(x).
 * @param[in]  a2  Operand polynomial b(x).
 */
void vect_mul(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {
    uint64_t unreduced[2 * VEC_N_SIZE_64];
    uint64_t tmp_buffer[TMP_BUFFER_WORDS];

    karatsuba_mul(unreduced, a1, a2, VEC_N_SIZE_64, tmp_buffer);
    reduce(o, unreduced);
}

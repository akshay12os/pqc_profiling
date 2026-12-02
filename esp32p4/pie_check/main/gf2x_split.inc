/*
 * Timing-split variant of the new HQC multiplication (same code as hqc_mul/gf2x.c,
 * threshold 1). Included three times per HQC level:
 *   LEAF_STUB=0 NO_XOR=0 : real code
 *   LEAF_STUB=1 NO_XOR=0 : 64x64 carry-less leaf replaced by 2 cheap ops (result wrong, timing only)
 *   LEAF_STUB=1 NO_XOR=1 : also skip the Karatsuba XOR/combine loops (only recursion + reduce left)
 * leaf time = real - stub, combine XOR time = stub - nox, rest = nox.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "parameters.h"

#define TMP_BUFFER_WORDS (4 * VEC_N_SIZE_64 + 64)

static inline uint64_t bmul32(uint32_t x, uint32_t y) {
    uint32_t x0 = x & 0x11111111u, x1 = x & 0x22222222u, x2 = x & 0x44444444u, x3 = x & 0x88888888u;
    uint32_t y0 = y & 0x11111111u, y1 = y & 0x22222222u, y2 = y & 0x44444444u, y3 = y & 0x88888888u;
    uint64_t z0 = ((uint64_t)x0 * y0) ^ ((uint64_t)x1 * y3) ^ ((uint64_t)x2 * y2) ^ ((uint64_t)x3 * y1);
    uint64_t z1 = ((uint64_t)x0 * y1) ^ ((uint64_t)x1 * y0) ^ ((uint64_t)x2 * y3) ^ ((uint64_t)x3 * y2);
    uint64_t z2 = ((uint64_t)x0 * y2) ^ ((uint64_t)x1 * y1) ^ ((uint64_t)x2 * y0) ^ ((uint64_t)x3 * y3);
    uint64_t z3 = ((uint64_t)x0 * y3) ^ ((uint64_t)x1 * y2) ^ ((uint64_t)x2 * y1) ^ ((uint64_t)x3 * y0);
    z0 &= 0x1111111111111111ULL; z1 &= 0x2222222222222222ULL;
    z2 &= 0x4444444444444444ULL; z3 &= 0x8888888888888888ULL;
    return z0 | z1 | z2 | z3;
}

static inline void bmul64(uint64_t *lo, uint64_t *hi, uint64_t a, uint64_t b) {
    uint32_t a0 = (uint32_t)a, a1 = (uint32_t)(a >> 32);
    uint32_t b0 = (uint32_t)b, b1 = (uint32_t)(b >> 32);
    uint64_t p0 = bmul32(a0, b0);
    uint64_t p2 = bmul32(a1, b1);
    uint64_t p1 = bmul32(a0 ^ a1, b0 ^ b1) ^ p0 ^ p2;
    *lo = p0 ^ (p1 << 32);
    *hi = p2 ^ (p1 >> 32);
}

static void leaf_mul(uint64_t *r, const uint64_t *a, const uint64_t *b) {
#if LEAF_STUB
    r[0] = a[0] ^ b[0];
    r[1] = a[0] & b[0];
#else
    bmul64(&r[0], &r[1], a[0], b[0]);
#endif
}

static void karatsuba_mul(uint64_t *r, const uint64_t *a, const uint64_t *b, size_t n, uint64_t *tmp) {
    if (n <= 1) { leaf_mul(r, a, b); return; }
    size_t m = n >> 1, n0 = m, n1 = n - m;
    uint64_t *ta = tmp, *tb = ta + n1, *zmid = tb + n1, *child = zmid + 2 * n1;

    karatsuba_mul(r, a, b, n0, child);
    karatsuba_mul(r + 2 * m, a + m, b + m, n1, child);
#if !NO_XOR
    for (size_t i = 0; i < n1; i++) {
        uint64_t loa = (i < n0 ? a[i] : 0), lob = (i < n0 ? b[i] : 0);
        ta[i] = loa ^ a[m + i];
        tb[i] = lob ^ b[m + i];
    }
#endif
    karatsuba_mul(zmid, ta, tb, n1, child);
#if !NO_XOR
    for (size_t i = 0; i < 2 * n0; i++) zmid[i] ^= r[i];
    for (size_t i = 0; i < 2 * n1; i++) zmid[i] ^= r[2 * m + i];
    for (size_t i = 0; i < 2 * n1; i++) r[m + i] ^= zmid[i];
#endif
}

static void reduce(uint64_t *o, const uint64_t *a) {
    for (size_t i = 0; i < VEC_N_SIZE_64; i++) {
        uint64_t r = a[i + VEC_N_SIZE_64 - 1] >> (PARAM_N & 0x3F);
        uint64_t carry = a[i + VEC_N_SIZE_64] << (64 - (PARAM_N & 0x3F));
        o[i] = a[i] ^ r ^ carry;
    }
    o[VEC_N_SIZE_64 - 1] &= BITMASK(PARAM_N, 64);
}

void NS(vect_mul)(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {
    uint64_t unreduced[2 * VEC_N_SIZE_64];
    uint64_t tmp_buffer[TMP_BUFFER_WORDS];
    memset(unreduced, 0, sizeof unreduced);   /* stub variants may leave words unwritten */
    karatsuba_mul(unreduced, a1, a2, VEC_N_SIZE_64, tmp_buffer);
    reduce(o, unreduced);
}

size_t NS(words)(void) { return VEC_N_SIZE_64; }

/* Isolated leaf timing: iters dependent 64x64 carry-less multiplies. */
uint64_t NS(leaf_chain)(uint32_t iters, uint64_t x) {
    uint64_t lo = x, hi = ~x;
    for (uint32_t i = 0; i < iters; i++) {
        uint64_t l, h;
        bmul64(&l, &h, lo, hi | 1);
        lo = l ^ i; hi = h ^ lo;
    }
    return lo ^ hi;
}

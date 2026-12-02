/**
 * @file gf2x_ablation.c
 * @brief Ablation build of HQC vect_mul: separates the two changes of the proposed gf2x.c.
 *
 *   GF2X_BASE   0 = reference bit-by-bit schoolbook base case
 *               1 = word-level base case (bmul32 "holes" + bmul64 Karatsuba)
 *   GF2X_LAYOUT 0 = reference Karatsuba layout (z0, z2, zmid in tmp; 16n-word buffer)
 *               1 = proposed layout (z0, z2 written into r; < 4n+64-word buffer)
 *   KARATSUBA_THRESHOLD  leaf size in 64-bit words (reference 16, proposed 1)
 *
 *   BASE=0 LAYOUT=0 THR=16  -> reference gf2x.c
 *   BASE=1 LAYOUT=1 THR=1   -> proposed gf2x.c
 *   BASE=1 LAYOUT=0 THR=1   -> word-level base case only  (speed effect of the base case)
 *   BASE=0 LAYOUT=1 THR=16  -> memory layout only          (memory effect, speed should not change)
 */
#include "gf2x.h"
#include <stdint.h>
#include <string.h>
#include "parameters.h"

#ifndef GF2X_BASE
#define GF2X_BASE 1
#endif
#ifndef GF2X_LAYOUT
#define GF2X_LAYOUT 1
#endif
#ifndef KARATSUBA_THRESHOLD
#define KARATSUBA_THRESHOLD 1
#endif

#if GF2X_LAYOUT
#define TMP_BUFFER_WORDS (4 * VEC_N_SIZE_64 + 64)
#else
#define TMP_BUFFER_WORDS (16 * VEC_N_SIZE_64 + 128) /* reference bound 16n holds only for threshold 16 */
#endif

#if GF2X_BASE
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
    uint32_t a0 = (uint32_t)a, a1 = (uint32_t)(a >> 32), b0 = (uint32_t)b, b1 = (uint32_t)(b >> 32);
    uint64_t p0 = bmul32(a0, b0), p2 = bmul32(a1, b1);
    uint64_t p1 = bmul32(a0 ^ a1, b0 ^ b1) ^ p0 ^ p2;
    *lo = p0 ^ (p1 << 32);
    *hi = p2 ^ (p1 >> 32);
}
static void schoolbook_mul(uint64_t *r, const uint64_t *a, const uint64_t *b, size_t n) {
    memset(r, 0, 2 * n * sizeof(uint64_t));
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < n; j++) {
            uint64_t lo, hi;
            bmul64(&lo, &hi, a[i], b[j]);
            r[i + j] ^= lo;
            r[i + j + 1] ^= hi;
        }
}
#else
static void schoolbook_mul(uint64_t *r, const uint64_t *a, const uint64_t *b, size_t n) {
    memset(r, 0, 2 * n * sizeof(uint64_t));
    for (size_t i = 0; i < n; i++) {
        uint64_t ai = a[i];
        for (int bit = 0; bit < 64; bit++) {
            uint64_t mask = -((ai >> bit) & 1ULL);
            int sh = bit, inv = 64 - sh;
            if (sh == 0) {
                for (size_t j = 0; j < n; j++) r[i + j] ^= b[j] & mask;
            } else {
                for (size_t j = 0; j < n; j++) {
                    r[i + j] ^= (b[j] << sh) & mask;
                    r[i + j + 1] ^= (b[j] >> inv) & mask;
                }
            }
        }
    }
}
#endif

static void karatsuba_mul(uint64_t *r, const uint64_t *a, const uint64_t *b, size_t n, uint64_t *tmp) {
    if (n <= KARATSUBA_THRESHOLD) { schoolbook_mul(r, a, b, n); return; }
    size_t m = n >> 1, n0 = m, n1 = n - m;
#if GF2X_LAYOUT
    uint64_t *ta = tmp, *tb = ta + n1, *zmid = tb + n1, *child = zmid + 2 * n1;
    karatsuba_mul(r, a, b, n0, child);
    karatsuba_mul(r + 2 * m, a + m, b + m, n1, child);
    for (size_t i = 0; i < n1; i++) {
        ta[i] = (i < n0 ? a[i] : 0) ^ a[m + i];
        tb[i] = (i < n0 ? b[i] : 0) ^ b[m + i];
    }
    karatsuba_mul(zmid, ta, tb, n1, child);
    for (size_t i = 0; i < 2 * n0; i++) zmid[i] ^= r[i];
    for (size_t i = 0; i < 2 * n1; i++) zmid[i] ^= r[2 * m + i];
    for (size_t i = 0; i < 2 * n1; i++) r[m + i] ^= zmid[i];
#else
    uint64_t *z0 = tmp, *z2 = z0 + 2 * n, *zmid = z2 + 2 * n, *ta = zmid + 2 * n, *tb = ta + n;
    uint64_t *child = tmp + 8 * n;
    karatsuba_mul(z0, a, b, n0, child);
    karatsuba_mul(z2, a + m, b + m, n1, child);
    for (size_t i = 0; i < n1; i++) {
        ta[i] = (i < n0 ? a[i] : 0) ^ a[m + i];
        tb[i] = (i < n0 ? b[i] : 0) ^ b[m + i];
    }
    karatsuba_mul(zmid, ta, tb, n1, child);
    memset(r, 0, 2 * n * sizeof(uint64_t));
    for (size_t i = 0; i < 2 * n0; i++) r[i] ^= z0[i];
    for (size_t i = 0; i < 2 * n1; i++) r[2 * m + i] ^= z2[i];
    for (size_t i = 0; i < 2 * n1; i++) {
        uint64_t z0i = (i < 2 * n0 ? z0[i] : 0);
        r[m + i] ^= zmid[i] ^ z0i ^ z2[i];
    }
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

void vect_mul(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {
    uint64_t unreduced[2 * VEC_N_SIZE_64];
    uint64_t tmp_buffer[TMP_BUFFER_WORDS];
    karatsuba_mul(unreduced, a1, a2, VEC_N_SIZE_64, tmp_buffer);
    reduce(o, unreduced);
}

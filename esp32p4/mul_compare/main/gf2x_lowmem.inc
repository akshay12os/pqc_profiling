/**
 * @file gf2x_lowmem.c
 * @brief Low-memory constant-time multiplication over GF(2)[X]/(X^n - 1) for HQC on
 *        32-bit cores without a carry-less multiply instruction. Drop-in replacement for
 *        the HQC reference gf2x.c (same vect_mul interface and results).
 *
 * Compared with the first proposed version (gf2x.c, buffers of 6n + 64 words):
 *  1. Fused reduction: the double-length product is never stored. Every partial product
 *     is folded into the n-word result as soon as it is computed (add_folded), using the
 *     same word mapping as the reference reduce().
 *  2. Lower-temporary Karatsuba (kmul): the operand sums of each level are kept in the
 *     output area of that level, so a level needs only 2*ceil(n/2) temporary words
 *     (instead of 4*ceil(n/2)).
 *  3. Top level: Karatsuba (TOP_SPLIT 0, default, about 2.5n words), or a k-way schoolbook
 *     split (TOP_SPLIT k >= 3, about 6n/k words, k^0.415 times more work) for an even
 *     smaller footprint.
 * Word products: bmul32 ("multiplication with holes", BearSSL) and one Karatsuba step
 * for 64x64. All branches and memory addresses depend only on the public length n.
 * The output o must not overlap a1 or a2 (true for all four vect_mul calls in HQC).
 */
#include "gf2x.h"
#include <stdint.h>
#include <string.h>
#include "parameters.h"

#ifndef KARATSUBA_THRESHOLD
#define KARATSUBA_THRESHOLD 1
#endif
#ifndef TOP_SPLIT
#define TOP_SPLIT 0
#endif

#define NW   VEC_N_SIZE_64
#define SHFT (PARAM_N & 0x3F)
/* Temporary words used by kmul for length x: T(x) = 2*ceil(x/2) + T(ceil(x/2)) <= 2x + 2*log2(x) */
#define KTMP(x) (2 * (x) + 32)

/* ------------------------------------------------------------------ word products */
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

/* ------------------------------------------------------------------ full product
 * r (2n words) = a * b (n words each). tmp: KTMP(n) words. a, b must not overlap r or tmp.
 * Layout per level: the operand sums go into r[0 .. 2*n1) (free until the half products
 * are written), the middle product into tmp[0 .. 2*n1), children use tmp + 2*n1. */
static void kmul(uint64_t *r, const uint64_t *a, const uint64_t *b, size_t n, uint64_t *tmp) {
    if (n <= KARATSUBA_THRESHOLD) {
        schoolbook_mul(r, a, b, n);
        return;
    }
    size_t m = n >> 1, n0 = m, n1 = n - m;
    uint64_t *ta = r, *tb = r + n1, *zm = tmp, *child = tmp + 2 * n1;

    for (size_t i = 0; i < n1; i++) {
        ta[i] = (i < n0 ? a[i] : 0) ^ a[m + i];
        tb[i] = (i < n0 ? b[i] : 0) ^ b[m + i];
    }
    kmul(zm, ta, tb, n1, child);              /* (a0+a1)(b0+b1)   -> tmp            */
    kmul(r, a, b, n0, child);                 /* a0 b0            -> r[0 .. 2m)      */
    kmul(r + 2 * m, a + m, b + m, n1, child); /* a1 b1            -> r[2m .. 2n)     */

    for (size_t i = 0; i < 2 * n0; i++) zm[i] ^= r[i];
    for (size_t i = 0; i < 2 * n1; i++) zm[i] ^= r[2 * m + i];
    for (size_t i = 0; i < 2 * n1; i++) r[m + i] ^= zm[i];
}

/* ------------------------------------------------------------------ fused reduction
 * o ^= (p * X^(64*off)) mod (X^PARAM_N - 1), for p of len words, where off + len <= 2n
 * (words at positions >= 2n must be zero). Word k of the unreduced product reaches o
 * exactly as in the reference reduce():  o[k] ^= w,  o[k-n+1] ^= w >> s,  o[k-n] ^= w << (64-s). */
static void add_folded(uint64_t *o, const uint64_t *p, size_t len, size_t off) {
    for (size_t j = 0; j < len; j++) {
        size_t k = off + j;
        uint64_t w = p[j];
        if (k < NW) o[k] ^= w;
        if (k + 1 >= NW && k + 1 < 2 * NW) o[k + 1 - NW] ^= w >> SHFT;
        if (k >= NW && k < 2 * NW) o[k - NW] ^= w << (64 - SHFT);
    }
}

/* ------------------------------------------------------------------ top level */
#if TOP_SPLIT == 0
/* a*b = a0b0 (1 + X^m) + a1b1 (X^m + X^2m) + X^m (a0+a1)(b0+b1); each product is computed
 * once into P and folded into o at its offsets. ta lives in o before o is used. */
#define N1 (NW - (NW >> 1))
static void lowmem_mul(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {
    uint64_t P[2 * N1];
    uint64_t tb[N1];
    uint64_t tmp[KTMP(N1)];
    const size_t m = NW >> 1, n0 = m, n1 = NW - m;
    uint64_t *ta = o;                                   /* o is free until the first fold */

    for (size_t i = 0; i < n1; i++) {
        ta[i] = (i < n0 ? a1[i] : 0) ^ a1[m + i];
        tb[i] = (i < n0 ? a2[i] : 0) ^ a2[m + i];
    }
    kmul(P, ta, tb, n1, tmp);
    memset(o, 0, NW * sizeof(uint64_t));
    add_folded(o, P, 2 * n1, m);

    kmul(P, a1, a2, n0, tmp);
    add_folded(o, P, 2 * n0, 0);
    add_folded(o, P, 2 * n0, m);

    kmul(P, a1 + m, a2 + m, n1, tmp);
    add_folded(o, P, 2 * n1, m);
    add_folded(o, P, 2 * n1, 2 * m);

    o[NW - 1] &= BITMASK(PARAM_N, 64);
}
#else
/* k-way schoolbook top: k*k products of q-word pieces. The short last piece is zero-padded. */
#define Q  ((NW + TOP_SPLIT - 1) / TOP_SPLIT)
#define LASTLEN (NW - (TOP_SPLIT - 1) * Q)
#if LASTLEN < 1
#error "TOP_SPLIT too large for this PARAM_N"
#endif
static void lowmem_mul(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {
    uint64_t P[2 * Q];
    uint64_t al[Q], bl[Q];
    uint64_t tmp[KTMP(Q)];

    memset(al, 0, sizeof al); memset(bl, 0, sizeof bl);
    memcpy(al, a1 + (TOP_SPLIT - 1) * Q, LASTLEN * sizeof(uint64_t));
    memcpy(bl, a2 + (TOP_SPLIT - 1) * Q, LASTLEN * sizeof(uint64_t));
    memset(o, 0, NW * sizeof(uint64_t));

    for (size_t i = 0; i < TOP_SPLIT; i++) {
        const uint64_t *ai = (i == TOP_SPLIT - 1) ? al : a1 + i * Q;
        for (size_t j = 0; j < TOP_SPLIT; j++) {
            const uint64_t *bj = (j == TOP_SPLIT - 1) ? bl : a2 + j * Q;
            kmul(P, ai, bj, Q, tmp);
            size_t off = (i + j) * Q, len = 2 * Q;
            if (off + len > 2 * NW) len = 2 * NW - off;   /* the dropped words are zero */
            add_folded(o, P, len, off);
        }
    }
    o[NW - 1] &= BITMASK(PARAM_N, 64);
}
#endif

/* Single public entry point (one definition, so profiling scripts can wrap it). */
void vect_mul(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {
    lowmem_mul(o, a1, a2);
}

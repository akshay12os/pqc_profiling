/*
 * Alternative software-only carry-less multiplications for HQC-1 on 32-bit cores,
 * all with the same Karatsuba recursion (fast layout, threshold 1 word) so that only
 * the 64x64-bit word product differs:
 *   bitser : bit-by-bit shift-and-mask (as in the reference base case), constant time
 *   win4ct : 4-bit window (comb) with a 16-entry table, constant-time masked table scan
 *   win4lu : 4-bit window with direct table lookup (NOT constant time: secret-indexed load)
 *   holes  : integer multiplication with holes (the proposed word product)
 * plus a word-level schoolbook with the holes product and no Karatsuba (holesSB).
 */
#define PARAM_N 17669
#include <stdint.h>
#include <string.h>
#include "parameters.h"

#define NW VEC_N_SIZE_64
#define TMPW (4 * NW + 64)

/* ---------------- word products (64 x 64 -> 128) ---------------- */
static inline void w_bitser(uint64_t *lo, uint64_t *hi, uint64_t a, uint64_t b) {
    uint64_t l = a & (0 - (b & 1)), h = 0;
    for (int i = 1; i < 64; i++) {
        uint64_t m = 0 - ((b >> i) & 1);
        l ^= (a << i) & m;
        h ^= (a >> (64 - i)) & m;
    }
    *lo = l; *hi = h;
}

static inline uint64_t m32_win4ct(uint32_t x, uint32_t y) {
    uint64_t T[16];
    T[0] = 0; T[1] = x;
    for (int k = 2; k < 16; k += 2) { T[k] = T[k >> 1] << 1; T[k + 1] = T[k] ^ x; }
    uint64_t r = 0;
    for (int w = 7; w >= 0; w--) {
        uint32_t idx = (y >> (4 * w)) & 15;
        uint64_t s = 0;
        for (uint32_t k = 0; k < 16; k++) {
            uint64_t m = 0 - (uint64_t)(((k ^ idx) - 1) >> 31);   /* all ones iff k == idx */
            s ^= T[k] & m;
        }
        r = (r << 4) ^ s;
    }
    return r;
}
static inline uint64_t m32_win4lu(uint32_t x, uint32_t y) {
    uint64_t T[16];
    T[0] = 0; T[1] = x;
    for (int k = 2; k < 16; k += 2) { T[k] = T[k >> 1] << 1; T[k + 1] = T[k] ^ x; }
    uint64_t r = 0;
    for (int w = 7; w >= 0; w--) r = (r << 4) ^ T[(y >> (4 * w)) & 15];
    return r;
}
static inline uint64_t m32_holes(uint32_t x, uint32_t y) {
    uint32_t x0 = x & 0x11111111u, x1 = x & 0x22222222u, x2 = x & 0x44444444u, x3 = x & 0x88888888u;
    uint32_t y0 = y & 0x11111111u, y1 = y & 0x22222222u, y2 = y & 0x44444444u, y3 = y & 0x88888888u;
    uint64_t z0 = ((uint64_t)x0 * y0) ^ ((uint64_t)x1 * y3) ^ ((uint64_t)x2 * y2) ^ ((uint64_t)x3 * y1);
    uint64_t z1 = ((uint64_t)x0 * y1) ^ ((uint64_t)x1 * y0) ^ ((uint64_t)x2 * y3) ^ ((uint64_t)x3 * y2);
    uint64_t z2 = ((uint64_t)x0 * y2) ^ ((uint64_t)x1 * y1) ^ ((uint64_t)x2 * y0) ^ ((uint64_t)x3 * y3);
    uint64_t z3 = ((uint64_t)x0 * y3) ^ ((uint64_t)x1 * y2) ^ ((uint64_t)x2 * y1) ^ ((uint64_t)x3 * y0);
    return (z0 & 0x1111111111111111ULL) | (z1 & 0x2222222222222222ULL) |
           (z2 & 0x4444444444444444ULL) | (z3 & 0x8888888888888888ULL);
}
#define K64(NAME, M32)                                                                    \
    static inline void NAME(uint64_t *lo, uint64_t *hi, uint64_t a, uint64_t b) {        \
        uint32_t a0 = (uint32_t)a, a1 = (uint32_t)(a >> 32), b0 = (uint32_t)b, b1 = (uint32_t)(b >> 32); \
        uint64_t p0 = M32(a0, b0), p2 = M32(a1, b1);                                      \
        uint64_t p1 = M32(a0 ^ a1, b0 ^ b1) ^ p0 ^ p2;                                    \
        *lo = p0 ^ (p1 << 32); *hi = p2 ^ (p1 >> 32);                                     \
    }
K64(w_win4ct, m32_win4ct)
K64(w_win4lu, m32_win4lu)
K64(w_holes, m32_holes)

/* exported word products for the micro-benchmark */
__attribute__((noinline)) void leaf_bitser(uint64_t *l, uint64_t *h, uint64_t a, uint64_t b) { w_bitser(l, h, a, b); }
__attribute__((noinline)) void leaf_win4ct(uint64_t *l, uint64_t *h, uint64_t a, uint64_t b) { w_win4ct(l, h, a, b); }
__attribute__((noinline)) void leaf_win4lu(uint64_t *l, uint64_t *h, uint64_t a, uint64_t b) { w_win4lu(l, h, a, b); }
__attribute__((noinline)) void leaf_holes(uint64_t *l, uint64_t *h, uint64_t a, uint64_t b) { w_holes(l, h, a, b); }

/* ---------------- Karatsuba (fast layout, threshold 1) per word product ---------------- */
static void reduce(uint64_t *o, const uint64_t *a) {
    for (size_t i = 0; i < NW; i++) {
        uint64_t r = a[i + NW - 1] >> (PARAM_N & 0x3F);
        uint64_t carry = a[i + NW] << (64 - (PARAM_N & 0x3F));
        o[i] = a[i] ^ r ^ carry;
    }
    o[NW - 1] &= BITMASK(PARAM_N, 64);
}

#define KARA(SUFFIX, WMUL)                                                                \
    static void kara_##SUFFIX(uint64_t *r, const uint64_t *a, const uint64_t *b, size_t n, uint64_t *tmp) { \
        if (n == 1) { WMUL(&r[0], &r[1], a[0], b[0]); return; }                           \
        size_t m = n >> 1, n0 = m, n1 = n - m;                                            \
        uint64_t *ta = tmp, *tb = ta + n1, *zm = tb + n1, *child = zm + 2 * n1;           \
        kara_##SUFFIX(r, a, b, n0, child);                                                \
        kara_##SUFFIX(r + 2 * m, a + m, b + m, n1, child);                                \
        for (size_t i = 0; i < n1; i++) {                                                 \
            ta[i] = (i < n0 ? a[i] : 0) ^ a[m + i];                                       \
            tb[i] = (i < n0 ? b[i] : 0) ^ b[m + i];                                       \
        }                                                                                 \
        kara_##SUFFIX(zm, ta, tb, n1, child);                                             \
        for (size_t i = 0; i < 2 * n0; i++) zm[i] ^= r[i];                                \
        for (size_t i = 0; i < 2 * n1; i++) zm[i] ^= r[2 * m + i];                        \
        for (size_t i = 0; i < 2 * n1; i++) r[m + i] ^= zm[i];                            \
    }                                                                                     \
    void SUFFIX##_vect_mul(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {         \
        uint64_t u[2 * NW], tmp[TMPW];                                                    \
        kara_##SUFFIX(u, a1, a2, NW, tmp);                                                \
        reduce(o, u);                                                                     \
    }
KARA(bitser, w_bitser)
KARA(win4ct, w_win4ct)
KARA(win4lu, w_win4lu)

/* word-level schoolbook with the holes product, no Karatsuba */
void holesSB_vect_mul(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {
    uint64_t u[2 * NW];
    memset(u, 0, sizeof u);
    for (size_t i = 0; i < NW; i++)
        for (size_t j = 0; j < NW; j++) {
            uint64_t lo, hi;
            w_holes(&lo, &hi, a1[i], a2[j]);
            u[i + j] ^= lo; u[i + j + 1] ^= hi;
        }
    reduce(o, u);
}

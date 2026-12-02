/* Correctness + speed test: new gf2x.c vs HQC reference, for one PARAM_N. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "parameters.h"

void ref_vect_mul(uint64_t *o, const uint64_t *a, const uint64_t *b);
void new_vect_mul(uint64_t *o, const uint64_t *a, const uint64_t *b);

static uint64_t s = 0x9E3779B97F4A7C15ULL;
static uint64_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }

static void fill(uint64_t *v, int mode) {
    for (int i = 0; i < VEC_N_SIZE_64; i++) {
        switch (mode) {
            case 0: v[i] = rnd(); break;
            case 1: v[i] = ~0ULL; break;
            case 2: v[i] = 0; break;
            case 3: v[i] = rnd() & rnd() & rnd(); break;   /* sparse-ish */
        }
    }
    if (mode == 4) { memset(v, 0, VEC_N_SIZE_64 * 8); int b = rnd() % PARAM_N; v[b / 64] = 1ULL << (b % 64); }
    v[VEC_N_SIZE_64 - 1] &= BITMASK(PARAM_N, 64);
}

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

int main(int argc, char **argv) {
    int trials = argc > 1 ? atoi(argv[1]) : 200;
    static uint64_t a[VEC_N_SIZE_64], b[VEC_N_SIZE_64], o1[VEC_N_SIZE_64], o2[VEC_N_SIZE_64];
    int bad = 0;
    for (int t = 0; t < trials; t++) {
        fill(a, t < 5 ? (t % 5) : (t % 7 == 0 ? 3 : (t % 11 == 0 ? 4 : 0)));
        fill(b, t < 5 ? ((t + 1) % 5) : (t % 13 == 0 ? 1 : 0));
        ref_vect_mul(o1, a, b);
        new_vect_mul(o2, a, b);
        if (memcmp(o1, o2, sizeof o1) != 0) { bad++; if (bad < 4) printf("MISMATCH trial %d\n", t); }
    }
    /* timing */
    int reps = 20;
    fill(a, 0); fill(b, 0);
    double t0 = now(); for (int i = 0; i < reps; i++) ref_vect_mul(o1, a, b); double tr = (now() - t0) / reps;
    t0 = now(); for (int i = 0; i < reps; i++) new_vect_mul(o2, a, b); double tn = (now() - t0) / reps;
    printf("PARAM_N=%d words=%d trials=%d mismatches=%d | ref %.1f us  new %.1f us  speedup %.1fx\n",
           PARAM_N, VEC_N_SIZE_64, trials, bad, tr * 1e6, tn * 1e6, tr / tn);
    return bad != 0;
}

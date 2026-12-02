/*
 * PIE feasibility check for the HQC multiplication on ESP32-P4.
 *  Part A: where the time goes inside the new multiplication (leaf / XOR combine / rest)
 *  Part B: scalar vs PIE 128-bit XOR speed, and whether misaligned (8-byte offset) PIE loads work
 *  Part C: what esp.vmul.s16 / esp.vmul.u16 actually return (needed for a SIMD carry-less leaf)
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_cpu.h"
#include "esp_random.h"

#define DECL(L) \
    void hqc##L##_real_vect_mul(uint64_t*, const uint64_t*, const uint64_t*); \
    void hqc##L##_stub_vect_mul(uint64_t*, const uint64_t*, const uint64_t*); \
    void hqc##L##_nox_vect_mul(uint64_t*, const uint64_t*, const uint64_t*);  \
    size_t hqc##L##_real_words(void);
DECL(1) DECL(3) DECL(5)
uint64_t hqc1_real_leaf_chain(uint32_t iters, uint64_t x);

void pie_xor_blocks(void *dst, const void *a, const void *b, uint32_t nblk);
void pie_xor_blocks2(void *dst, const void *a, const void *b, uint32_t nblk);

/* Fallbacks: used only if a pie_mul_*.S file was removed because it did not assemble. */
static int s16_missing, u16_missing;
__attribute__((weak)) void pie_vmul_s16(void *o, const void *x, const void *y, uint32_t s) { (void)o; (void)x; (void)y; (void)s; s16_missing = 1; }
__attribute__((weak)) void pie_vmul_u16(void *o, const void *x, const void *y, uint32_t s) { (void)o; (void)x; (void)y; (void)s; u16_missing = 1; }

typedef void (*mul_fn)(uint64_t*, const uint64_t*, const uint64_t*);

static uint64_t A[904] __attribute__((aligned(16)));
static uint64_t B[904] __attribute__((aligned(16)));
static uint64_t O[904] __attribute__((aligned(16)));

static uint64_t time_mul(mul_fn f, int iters) {
    uint64_t total = 0;
    f(O, A, B); /* warm-up (caches) */
    for (int i = 0; i < iters; i++) {
        uint32_t t0 = esp_cpu_get_cycle_count();
        f(O, A, B);
        uint32_t t1 = esp_cpu_get_cycle_count();
        total += (uint32_t)(t1 - t0);
    }
    return total / iters;
}

/* Analytic counts for the threshold-1 Karatsuba recursion. */
static void count_k(size_t n, uint64_t *leaves, uint64_t *xorw) {
    if (n <= 1) { (*leaves)++; return; }
    size_t m = n >> 1, n0 = m, n1 = n - m;
    *xorw += 2 * n1 + 2 * n0 + 2 * n1 + 2 * n1;
    count_k(n0, leaves, xorw); count_k(n1, leaves, xorw); count_k(n1, leaves, xorw);
}

static void part_a(void) {
    struct { const char *name; mul_fn r, s, x; size_t (*w)(void); int it; } L[3] = {
        {"HQC-1", hqc1_real_vect_mul, hqc1_stub_vect_mul, hqc1_nox_vect_mul, hqc1_real_words, 10},
        {"HQC-3", hqc3_real_vect_mul, hqc3_stub_vect_mul, hqc3_nox_vect_mul, NULL, 6},
        {"HQC-5", hqc5_real_vect_mul, hqc5_stub_vect_mul, hqc5_nox_vect_mul, NULL, 4},
    };
    extern size_t hqc3_real_words(void), hqc5_real_words(void);
    L[1].w = hqc3_real_words; L[2].w = hqc5_real_words;

    /* isolated leaf cost */
    const uint32_t LI = 20000;
    uint32_t t0 = esp_cpu_get_cycle_count();
    volatile uint64_t sink = hqc1_real_leaf_chain(LI, 0x0123456789abcdefULL);
    uint32_t t1 = esp_cpu_get_cycle_count();
    (void)sink;
    double cpl = (double)(uint32_t)(t1 - t0) / LI;
    printf("LEAF cycles_per_64x64_clmul=%.1f\n", cpl);

    for (int l = 0; l < 3; l++) {
        size_t n = L[l].w();
        esp_fill_random(A, n * 8); esp_fill_random(B, n * 8);
        uint64_t leaves = 0, xorw = 0;
        count_k(n, &leaves, &xorw);
        uint64_t cr = time_mul(L[l].r, L[l].it); vTaskDelay(1);
        uint64_t cs = time_mul(L[l].s, L[l].it); vTaskDelay(1);
        uint64_t cx = time_mul(L[l].x, L[l].it); vTaskDelay(1);
        printf("SPLIT %s words=%u leaves=%" PRIu64 " xor_words=%" PRIu64
               " real=%" PRIu64 " stub=%" PRIu64 " nox=%" PRIu64
               " leaf%%=%.1f xor%%=%.1f rest%%=%.1f leaf_est%%=%.1f\n",
               L[l].name, (unsigned)n, leaves, xorw, cr, cs, cx,
               100.0 * (double)(cr - cs) / cr, 100.0 * (double)(cs - cx) / cr,
               100.0 * (double)cx / cr, 100.0 * leaves * cpl / cr);
    }
}

#define XW 1024 /* 64-bit words = 8 KB */
static uint64_t XD[XW + 2] __attribute__((aligned(16)));
static uint64_t XS[XW + 2] __attribute__((aligned(16)));
static uint64_t XR[XW + 2] __attribute__((aligned(16)));

__attribute__((noinline)) static void scalar_xor(uint64_t *d, const uint64_t *s, size_t n) {
    for (size_t i = 0; i < n; i++) d[i] ^= s[i];
}

static void part_b(void) {
    esp_fill_random(XS, sizeof XS);
    uint32_t t0, t1, c_sc = 0, c_p1 = 0, c_p2 = 0;
    const int R = 20;
    for (int r = 0; r < R; r++) {
        t0 = esp_cpu_get_cycle_count(); scalar_xor(XD, XS, XW); t1 = esp_cpu_get_cycle_count(); c_sc += t1 - t0;
        t0 = esp_cpu_get_cycle_count(); pie_xor_blocks(XD, XD, XS, XW / 2); t1 = esp_cpu_get_cycle_count(); c_p1 += t1 - t0;
        t0 = esp_cpu_get_cycle_count(); pie_xor_blocks2(XD, XD, XS, XW / 2); t1 = esp_cpu_get_cycle_count(); c_p2 += t1 - t0;
    }
    printf("XOR scalar_cpw=%.2f pie_cpw=%.2f pie_unroll2_cpw=%.2f (cycles per 64-bit word, in-place)\n",
           (double)c_sc / R / XW, (double)c_p1 / R / XW, (double)c_p2 / R / XW);

    /* correctness, aligned */
    esp_fill_random(XD, sizeof XD); memcpy(XR, XD, sizeof XD);
    scalar_xor(XR, XS, XW); pie_xor_blocks(XD, XD, XS, XW / 2);
    printf("XOR aligned_correct=%s\n", memcmp(XD, XR, XW * 8) == 0 ? "yes" : "NO");

    /* misaligned by 8 bytes: Karatsuba offsets (r + m) are often only 8-byte aligned */
    esp_fill_random(XD, sizeof XD); memcpy(XR, XD, sizeof XD);
    scalar_xor(XR + 1, XS + 1, XW - 2);
    pie_xor_blocks(XD + 1, XD + 1, XS + 1, (XW - 2) / 2);
    printf("XOR offset8_correct=%s (no = PIE ignores the low address bits; needs realignment code)\n",
           memcmp(XD, XR, (XW + 2) * 8) == 0 ? "yes" : "no");
}

static void part_c(void) {
    static int16_t x[8] __attribute__((aligned(16))) = {3, -3, 0x7fff, 0x4000, 0x1111, (int16_t)0x8888, 0x1234, -1};
    static int16_t y[8] __attribute__((aligned(16))) = {5, 7, 0x7fff, 0x4000, 0x1111, 0x1111, 0x5678, -1};
    static int16_t o[8] __attribute__((aligned(16)));
    const uint32_t sars[4] = {0, 8, 15, 16};
    for (int t = 0; t < 2; t++) {
        const char *nm = t ? "u16" : "s16";
        for (int k = 0; k < 4; k++) {
            memset(o, 0, sizeof o);
            if (t) pie_vmul_u16(o, x, y, sars[k]); else pie_vmul_s16(o, x, y, sars[k]);
            if ((t ? u16_missing : s16_missing)) { printf("VMUL %s skipped (not assembled)\n", nm); break; }
            printf("VMUL %s sar=%2" PRIu32 " :", nm, sars[k]);
            for (int i = 0; i < 8; i++) printf(" %04x", (uint16_t)o[i]);
            printf("\n");
        }
        printf("VMUL %s exact     :", nm);
        for (int i = 0; i < 8; i++) {
            uint32_t p = t ? (uint32_t)((uint32_t)(uint16_t)x[i] * (uint16_t)y[i])
                           : (uint32_t)((int32_t)x[i] * (int32_t)y[i]);
            printf(" %08" PRIx32, p);
        }
        printf("\n");
    }
}

static void run(void *arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(500));
    printf("\n=== PIE feasibility check (ESP32-P4) ===\n");
    part_c();
    part_b();
    part_a();
    printf("=== done ===\n");
    vTaskDelete(NULL);
}

void app_main(void) {
    xTaskCreatePinnedToCore(run, "pie", 96 * 1024, NULL, 5, NULL, 0);
}

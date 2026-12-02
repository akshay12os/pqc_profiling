/*
 * Constant-time check on the ESP32-P4.
 *
 * Part A: does the multiply instruction (mul / mulhu) take the same number of cycles
 *         for every operand value?  The "holes" multiplication is constant-time only if so.
 * Part B: dudect-style fixed-vs-random test (Welch t-test) on
 *           bmul32, the fast and low-memory vect_mul (HQC-1) and, for comparison, the reference.
 *         |t| < 4.5 : no timing difference detected.   |t| > 4.5 : timing depends on the input.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_cpu.h"
#include "esp_random.h"

#define PARAM_N 17669
#include "parameters.h"
#define W VEC_N_SIZE_64

uint64_t new_bmul32(uint32_t x, uint32_t y);
void new_vect_mul(uint64_t *o, const uint64_t *a, const uint64_t *b);
void ref_vect_mul(uint64_t *o, const uint64_t *a, const uint64_t *b);
void low_vect_mul(uint64_t *o, const uint64_t *a, const uint64_t *b);

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static inline uint32_t cyc(void) { return esp_cpu_get_cycle_count(); }

/* ---------------- Part A: multiply instruction timing ---------------- */
static uint32_t t_mul(uint32_t a, uint32_t b) {
    uint32_t t0, t1;
    portENTER_CRITICAL(&mux);
    t0 = cyc();
    __asm__ volatile(".rept 64\n mul t0, %0, %1\n mul t1, %0, %1\n .endr" :: "r"(a), "r"(b) : "t0", "t1");
    t1 = cyc();
    portEXIT_CRITICAL(&mux);
    return t1 - t0;
}
static uint32_t t_mulhu(uint32_t a, uint32_t b) {
    uint32_t t0, t1;
    portENTER_CRITICAL(&mux);
    t0 = cyc();
    __asm__ volatile(".rept 64\n mulhu t0, %0, %1\n mulhu t1, %0, %1\n .endr" :: "r"(a), "r"(b) : "t0", "t1");
    t1 = cyc();
    portEXIT_CRITICAL(&mux);
    return t1 - t0;
}
static void part_a(void) {
    printf("\n== Part A: cycles for 128 multiply instructions (min / max over 2000 runs)\n");
    const char *nm[] = {"0 x 0", "1 x 1", "0x11111111 x 0x11111111", "0xFFFFFFFF x 0xFFFFFFFF", "random x random"};
    for (int op = 0; op < 2; op++) {
        for (int c = 0; c < 5; c++) {
            uint32_t mn = UINT32_MAX, mx = 0;
            for (int r = 0; r < 2000; r++) {
                uint32_t a, b;
                switch (c) {
                    case 0: a = b = 0; break;
                    case 1: a = b = 1; break;
                    case 2: a = b = 0x11111111u; break;
                    case 3: a = b = 0xFFFFFFFFu; break;
                    default: a = esp_random(); b = esp_random();
                }
                uint32_t t = op ? t_mulhu(a, b) : t_mul(a, b);
                if (r < 10) continue;            /* warm-up */
                if (t < mn) mn = t;
                if (t > mx) mx = t;
            }
            printf("  %-5s %-26s min %5lu  max %5lu\n", op ? "mulhu" : "mul", nm[c], (unsigned long)mn, (unsigned long)mx);
        }
    }
    printf("  -> constant-time multiplier if the min values are equal for all operands.\n");
}

/* ---------------- Part B: fixed-vs-random Welch t-test ---------------- */
typedef struct { double n, mean, m2; } acc_t;
static void acc_add(acc_t *a, double x) { a->n++; double d = x - a->mean; a->mean += d / a->n; a->m2 += d * (x - a->mean); }
static double welch_t(const acc_t *a, const acc_t *b) {
    double va = a->m2 / (a->n - 1), vb = b->m2 / (b->n - 1);
    return (a->mean - b->mean) / sqrt(va / a->n + vb / b->n);
}

static uint64_t A[W], B[W], O[W];
static uint64_t FA[W], FB[W];      /* the fixed input */

static void fill_rand(uint64_t *v) {
    for (int i = 0; i < W; i++) v[i] = ((uint64_t)esp_random() << 32) | esp_random();
    v[W - 1] &= BITMASK(PARAM_N, 64);
}

typedef uint32_t (*meas_fn)(int cls);

static uint32_t m_bmul32_x, m_bmul32_y;
static volatile uint64_t sink;
static uint32_t meas_bmul32(int cls) {
    /* both classes do the same work before timing; only the chosen values differ */
    uint32_t rx = esp_random(), ry = esp_random();
    uint32_t m = 0u - (uint32_t)cls;                    /* branch-free selection */
    uint32_t x = (rx & m) | (m_bmul32_x & ~m), y = (ry & m) | (m_bmul32_y & ~m);
    portENTER_CRITICAL(&mux);
    uint32_t t0 = cyc();
    for (int k = 0; k < 8; k++) sink ^= new_bmul32(x, y);   /* 8 calls per measurement */
    uint32_t t1 = cyc();
    portEXIT_CRITICAL(&mux);
    return t1 - t0;
}
static void (*vm)(uint64_t *, const uint64_t *, const uint64_t *);
static uint32_t meas_vect(int cls) {
    fill_rand(A); fill_rand(B);                        /* same work for both classes */
    if (!cls) { memcpy(A, FA, sizeof A); memcpy(B, FB, sizeof B); }
    portENTER_CRITICAL(&mux);
    uint32_t t0 = cyc();
    vm(O, A, B);
    uint32_t t1 = cyc();
    portEXIT_CRITICAL(&mux);
    return t1 - t0;
}

static void run_test(const char *name, meas_fn f, int n) {
    /* warm-up, and a cropping threshold (90th percentile of a pilot run) against interrupt noise */
    enum { PILOT = 200 };
    static uint32_t pilot[PILOT];
    for (int i = 0; i < PILOT; i++) pilot[i] = f(i & 1);
    for (int i = 1; i < PILOT; i++) { uint32_t k = pilot[i]; int j = i - 1; while (j >= 0 && pilot[j] > k) { pilot[j + 1] = pilot[j]; j--; } pilot[j + 1] = k; }
    uint32_t crop = pilot[PILOT * 9 / 10];

    acc_t all[2] = {0}, cr[2] = {0};
    for (int i = 0; i < n; i++) {
        int cls = esp_random() & 1;                     /* classes interleaved at random */
        uint32_t t = f(cls);
        acc_add(&all[cls], t);
        if (t <= crop) acc_add(&cr[cls], t);
        if ((i + 1) % (n / 4) == 0) vTaskDelay(1);     /* let the idle task run */
    }
    double t1 = welch_t(&all[0], &all[1]), t2 = welch_t(&cr[0], &cr[1]);
    printf("  %-42s n=%6d  mean fixed %.1f  random %.1f cycles  |t| all=%.2f cropped=%.2f  -> %s\n",
           name, n, all[0].mean, all[1].mean, fabs(t1), fabs(t2),
           (fabs(t1) > 4.5 || fabs(t2) > 4.5) ? "TIMING DEPENDS ON INPUT" : "no leak detected");
}

static void part_b(void) {
    printf("\n== Part B: fixed-vs-random t-test (|t| > 4.5 means a timing difference)\n");
    /* fixed input 1: all zero (the classic worst case for early-terminating multipliers) */
    m_bmul32_x = m_bmul32_y = 0;
    run_test("bmul32, fixed = 0", meas_bmul32, 200000);
    m_bmul32_x = esp_random(); m_bmul32_y = esp_random();
    run_test("bmul32, fixed = random constant", meas_bmul32, 200000);

    memset(FA, 0, sizeof FA); memset(FB, 0, sizeof FB);
    vm = new_vect_mul; run_test("fast vect_mul HQC-1, fixed = 0", meas_vect, 3000);
    vm = low_vect_mul; run_test("low-memory vect_mul HQC-1, fixed = 0", meas_vect, 3000);
    vm = ref_vect_mul; run_test("reference vect_mul HQC-1, fixed = 0", meas_vect, 1000);
    fill_rand(FA); fill_rand(FB);
    vm = new_vect_mul; run_test("fast vect_mul HQC-1, fixed = random", meas_vect, 3000);
    vm = low_vect_mul; run_test("low-memory vect_mul HQC-1, fixed = random", meas_vect, 3000);
    vm = ref_vect_mul; run_test("reference vect_mul HQC-1, fixed = random", meas_vect, 1000);
}

static void ct_task(void *arg) {
    printf("\nConstant-time check, ESP32-P4\n");
    part_a();
    part_b();
    printf("\nDone.\n");
    vTaskDelete(NULL);
}

void app_main(void) {
    xTaskCreatePinnedToCore(ct_task, "ct", 96 * 1024, NULL, 5, NULL, 0);
}

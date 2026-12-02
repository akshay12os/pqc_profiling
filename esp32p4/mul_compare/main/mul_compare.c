/*
 * Software-only carry-less multiplication on the ESP32-P4 (HQC-1, n = 17,669 bits).
 * Same chip, compiler and flags for every variant.
 *  1. correctness of every variant against the HQC reference (random and edge-case inputs)
 *  2. cycles per 64x64-bit word product (micro-benchmark)
 *  3. cycles per HQC-1 multiplication (mean, sd, min over repeated runs, interrupts off)
 *  4. peak stack of one multiplication (fresh task, FreeRTOS high-water mark)
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_cpu.h"
#include "esp_random.h"

#define PARAM_N 17669
#include "parameters.h"
#define W VEC_N_SIZE_64

typedef void (*vm_t)(uint64_t *, const uint64_t *, const uint64_t *);
typedef void (*leaf_t)(uint64_t *, uint64_t *, uint64_t, uint64_t);
void ref_vect_mul(uint64_t *, const uint64_t *, const uint64_t *);
void new_vect_mul(uint64_t *, const uint64_t *, const uint64_t *);
void low_vect_mul(uint64_t *, const uint64_t *, const uint64_t *);
void bitser_vect_mul(uint64_t *, const uint64_t *, const uint64_t *);
void win4ct_vect_mul(uint64_t *, const uint64_t *, const uint64_t *);
void win4lu_vect_mul(uint64_t *, const uint64_t *, const uint64_t *);
void holesSB_vect_mul(uint64_t *, const uint64_t *, const uint64_t *);
void leaf_bitser(uint64_t *, uint64_t *, uint64_t, uint64_t);
void leaf_win4ct(uint64_t *, uint64_t *, uint64_t, uint64_t);
void leaf_win4lu(uint64_t *, uint64_t *, uint64_t, uint64_t);
void leaf_holes(uint64_t *, uint64_t *, uint64_t, uint64_t);

static const struct { const char *name; vm_t f; int reps; const char *ct; } V[] = {
    {"reference (bit-by-bit, Karatsuba to 16 words)", ref_vect_mul,     5,  "yes"},
    {"bit-by-bit word product + Karatsuba to 1 word", bitser_vect_mul,  5,  "yes"},
    {"4-bit window, masked table scan + Karatsuba",   win4ct_vect_mul,  10, "yes"},
    {"4-bit window, table lookup + Karatsuba",        win4lu_vect_mul,  10, "NO (secret index)"},
    {"holes, word schoolbook (no Karatsuba)",         holesSB_vect_mul, 5,  "yes"},
    {"holes + Karatsuba, fast variant (proposed)",    new_vect_mul,     20, "yes"},
    {"holes + Karatsuba, low-memory variant (prop.)", low_vect_mul,     20, "yes"},
};
#define NV (sizeof V / sizeof V[0])
static const struct { const char *name; leaf_t f; } L[] = {
    {"bit-by-bit", leaf_bitser}, {"4-bit window, masked scan", leaf_win4ct},
    {"4-bit window, table lookup", leaf_win4lu}, {"holes (proposed)", leaf_holes},
};

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static uint64_t A[W], B[W], R0[W], R1[W];

static void fill(uint64_t *v, int kind) {
    for (int i = 0; i < W; i++) {
        uint64_t x = ((uint64_t)esp_random() << 32) | esp_random();
        v[i] = kind == 0 ? x : kind == 1 ? ~0ULL : kind == 2 ? 0 : (i == W / 2 ? 1ULL << 37 : 0);
    }
    v[W - 1] &= BITMASK(PARAM_N, 64);
}

/* ---------- 1. correctness ---------- */
static void check(void) {
    printf("\n== 1. Correctness against the HQC reference (40 random + 3 edge-case pairs)\n");
    for (int v = 1; v < (int)NV; v++) {
        int bad = 0;
        for (int t = 0; t < 43; t++) {
            int kind = t < 40 ? 0 : t - 39;
            fill(A, kind); fill(B, t < 40 ? 0 : (kind == 3 ? 0 : kind));
            ref_vect_mul(R0, A, B);
            V[v].f(R1, A, B);
            bad += memcmp(R0, R1, sizeof R0) != 0;
        }
        printf("  %-48s %s\n", V[v].name, bad ? "MISMATCH" : "identical");
    }
}

/* ---------- 2. word products ---------- */
static void leaves(void) {
    printf("\n== 2. Cycles per 64x64-bit word product (1,000 products, min of 5 runs)\n");
    static uint64_t xa[1000], xb[1000];
    for (int i = 0; i < 1000; i++) { xa[i] = ((uint64_t)esp_random() << 32) | esp_random(); xb[i] = ((uint64_t)esp_random() << 32) | esp_random(); }
    for (int l = 0; l < 4; l++) {
        uint32_t best = UINT32_MAX; volatile uint64_t s = 0;
        for (int r = 0; r < 5; r++) {
            uint64_t lo, hi, acc = 0;
            portENTER_CRITICAL(&mux);
            uint32_t t0 = esp_cpu_get_cycle_count();
            for (int i = 0; i < 1000; i++) { L[l].f(&lo, &hi, xa[i], xb[i]); acc ^= lo ^ hi; }
            uint32_t t1 = esp_cpu_get_cycle_count();
            portEXIT_CRITICAL(&mux);
            s ^= acc;
            if (t1 - t0 < best) best = t1 - t0;
        }
        printf("  %-30s %8.1f cycles\n", L[l].name, best / 1000.0);
    }
}

/* ---------- 3. full multiplications ---------- */
static void timing(void) {
    printf("\n== 3. Cycles per HQC-1 multiplication (interrupts off, random inputs)\n");
    printf("  %-48s %12s %10s %12s  %s\n", "variant", "mean", "sd %", "min", "constant time");
    for (int v = 0; v < (int)NV; v++) {
        double sum = 0, sq = 0; uint32_t mn = UINT32_MAX;
        fill(A, 0); fill(B, 0); V[v].f(R1, A, B);            /* warm-up */
        for (int r = 0; r < V[v].reps; r++) {
            fill(A, 0); fill(B, 0);
            portENTER_CRITICAL(&mux);
            uint32_t t0 = esp_cpu_get_cycle_count();
            V[v].f(R1, A, B);
            uint32_t t1 = esp_cpu_get_cycle_count();
            portEXIT_CRITICAL(&mux);
            double t = (double)(t1 - t0); sum += t; sq += t * t;
            if (t1 - t0 < mn) mn = t1 - t0;
            vTaskDelay(1);
        }
        double mean = sum / V[v].reps, sd = sqrt(fmax(0, sq / V[v].reps - mean * mean));
        printf("  %-48s %12.0f %10.3f %12lu  %s\n", V[v].name, mean, 100 * sd / mean, (unsigned long)mn, V[v].ct);
    }
}

/* ---------- 4. stack ---------- */
static SemaphoreHandle_t done;
static volatile int cur;
static void stack_task(void *arg) {
    static uint64_t a[W], b[W], o[W];
    fill(a, 0); fill(b, 0);
    V[cur].f(o, a, b);
    xSemaphoreGive(done);
    vTaskSuspend(NULL);
}
static void stack(void) {
    printf("\n== 4. Peak stack of one HQC-1 multiplication (bytes, fresh task)\n");
    done = xSemaphoreCreateBinary();
    const uint32_t SZ = 64 * 1024;
    for (int v = 0; v < (int)NV; v++) {
        TaskHandle_t h; cur = v;
        xTaskCreatePinnedToCore(stack_task, "st", SZ, NULL, 4, &h, 0);
        xSemaphoreTake(done, portMAX_DELAY);
        UBaseType_t hwm = uxTaskGetStackHighWaterMark(h);    /* bytes on ESP-IDF */
        vTaskDelete(h);
        printf("  %-48s %8lu\n", V[v].name, (unsigned long)(SZ - hwm));
    }
}

static void main_task(void *arg) {
    printf("\nSoftware carry-less multiplication comparison, ESP32-P4, HQC-1\n");
    check(); leaves(); timing(); stack();
    printf("\nDone.\n");
    vTaskDelete(NULL);
}
void app_main(void) { xTaskCreatePinnedToCore(main_task, "cmp", 96 * 1024, NULL, 5, NULL, 0); }

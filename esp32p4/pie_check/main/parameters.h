#ifndef HQC_PARAMETERS_H
#define HQC_PARAMETERS_H
#include <stdint.h>
#define CEIL_DIVIDE(a, b) (((a) / (b)) + ((a) % (b) == 0 ? 0 : 1))
#define BITMASK(a, size)  ((((uint64_t) 1UL) << (a % size)) - 1)
/* PARAM_N set with -DPARAM_N=... (17669 / 35851 / 57637) */
#define VEC_N_SIZE_BYTES CEIL_DIVIDE(PARAM_N, 8)
#define VEC_N_SIZE_64    CEIL_DIVIDE(PARAM_N, 64)
#endif

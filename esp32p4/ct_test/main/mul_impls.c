/* The three HQC-1 multiplications (fast, low-memory, reference), with distinct names. */
#define PARAM_N 17669
#include <stdint.h>
#include <stddef.h>

/* fast variant */
#define vect_mul new_vect_mul
#define karatsuba_mul new_karatsuba_mul
#define schoolbook_mul new_schoolbook_mul
#define reduce new_reduce
#define KARATSUBA_THRESHOLD 1
#include "gf2x_new.inc"
#undef vect_mul
#undef karatsuba_mul
#undef schoolbook_mul
#undef reduce
#undef KARATSUBA_THRESHOLD
#undef TMP_BUFFER_WORDS

__attribute__((noinline)) uint64_t new_bmul32(uint32_t x, uint32_t y) { return bmul32(x, y); }

/* reference */
#define vect_mul ref_vect_mul
#define karatsuba_mul ref_karatsuba_mul
#define schoolbook_mul ref_schoolbook_mul
#define reduce ref_reduce
#include "gf2x_ref.inc"
#undef vect_mul
#undef karatsuba_mul
#undef schoolbook_mul
#undef reduce
#undef KARATSUBA_THRESHOLD
#undef TMP_BUFFER_WORDS

/* low-memory variant (default TOP_SPLIT 0, threshold 1) */
#define vect_mul low_vect_mul
#define bmul32 low_bmul32
#define bmul64 low_bmul64
#define schoolbook_mul low_schoolbook_mul
#define kmul low_kmul
#define add_folded low_add_folded
#define lowmem_mul low_lowmem_mul
#include "gf2x_lowmem.inc"

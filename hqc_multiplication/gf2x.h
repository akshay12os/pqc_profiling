#ifndef HQC_GF2X_H
#define HQC_GF2X_H
#include <stdint.h>
#include "namespace.h"
#define vect_mul PQCHQC_NAMESPACE(vect_mul)
void vect_mul(uint64_t *o, const uint64_t *v1, const uint64_t *v2);
#endif

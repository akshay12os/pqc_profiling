#!/usr/bin/env bash
# Ablation build: reference HQC with ONLY the polynomial multiplication (vect_mul)
# replaced by the upstream x86_64 carry-less-multiply (PCLMULQDQ/AVX2) version.
# Everything else (sampling, Reed-Muller/Reed-Solomon, vector ops, Keccak) stays reference code.
#
# Run from the upstream HQC source folder (hqc-161cd4fd...).
# Creates ../hqc-clmul-1, ../hqc-clmul-3, ../hqc-clmul-5; the original folder is not changed.
# Compiler flags match build-ref-native (-march=native -flto) so the only difference is vect_mul.
set -euo pipefail

SRC=$(pwd)
if [ ! -f src/ref/gf2x.c ] || [ ! -d src/x86_64/common/hqc-1 ]; then
  echo "Run this from the HQC source folder"; exit 1
fi

guard() { grep -m1 -E '^#ifndef +[A-Za-z0-9_]+' "$1" | awk '{print $2}'; }
REF_GUARD=$(guard src/ref/gf2x.h)
X86_GUARD=$(guard src/x86_64/common/gf2x.h)
echo "Header guards: ref gf2x.h = $REF_GUARD, x86_64 gf2x.h = $X86_GUARD"

AR=$(command -v gcc-ar); RANLIB=$(command -v gcc-ranlib)
CORE=${CORE:-2}

for L in 1 3 5; do
  DST=$(cd "$SRC/.." && pwd)/hqc-clmul-$L
  echo; echo "===== HQC-$L: building in $DST ====="
  rm -rf "$DST"; mkdir -p "$DST"
  tar -C "$SRC" --exclude='./build*' -cf - . | tar -C "$DST" -xf -

  # keep the original reference multiplication for reference, but out of the build (.txt)
  mv "$DST/src/ref/gf2x.c" "$DST/src/ref/gf2x_ref_original.c.txt"

  # If both headers share one guard name, including the x86_64 header first hides the
  # reference one. Otherwise define the reference guard so its prototype is skipped.
  if [ "$REF_GUARD" = "$X86_GUARD" ]; then HIDE_REF=""; else HIDE_REF="#define $REF_GUARD 1"; fi

  cat > "$DST/src/ref/gf2x.c" <<EOF
/* Adapter for the ablation study: reference HQC-$L, with only vect_mul replaced
 * by the upstream x86_64 carry-less multiplication. */
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wcast-align"
#pragma GCC diagnostic ignored "-Wpedantic"
#include <immintrin.h>
#include <stdint.h>
#include <string.h>
$HIDE_REF
#define vect_mul vect_mul_clmul
#include "$DST/src/x86_64/common/gf2x.h"
#include "$DST/src/x86_64/common/hqc-$L/gf2x.c"
#undef vect_mul

/* Reference interface: o, a1, a2 are VEC_N_SIZE_64 64-bit words.
 * Copy into zero-padded, 32-byte-aligned buffers of the size the x86_64 code expects. */
void vect_mul(uint64_t *o, const uint64_t *a1, const uint64_t *a2);
void vect_mul(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {
    static __m256i A[VEC_N_256_SIZE_64 / 4], B[VEC_N_256_SIZE_64 / 4], O[VEC_N_256_SIZE_64 / 4];
    memset(A, 0, sizeof A);
    memset(B, 0, sizeof B);
    memcpy(A, a1, VEC_N_SIZE_64 * sizeof(uint64_t));
    memcpy(B, a2, VEC_N_SIZE_64 * sizeof(uint64_t));
    vect_mul_clmul(O, A, B);
    memset(o, 0, VEC_N_SIZE_64 * sizeof(uint64_t));
    memcpy(o, O, VEC_N_SIZE_BYTES);
}
EOF

  cmake -S "$DST" -B "$DST/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DHQC_ARCH=ref -DHQC_ENABLE_NTL_TESTS=OFF \
        -DCMAKE_C_FLAGS="-march=native -flto" \
        -DCMAKE_AR="$AR" -DCMAKE_RANLIB="$RANLIB" > "$DST/cmake.log" 2>&1
  ninja -C "$DST/build" "tests/bench/benchmark_kem_hqc_$L" "tests/kats/test_kat_hqc_$L" \
        > "$DST/build.log" 2>&1 || { echo "BUILD FAILED: see $DST/build.log"; tail -20 "$DST/build.log"; exit 1; }

  echo "--- known-answer test (must pass) ---"
  ctest --test-dir "$DST/build" -R "kat.*$L" --output-on-failure 2>&1 | grep -E "Test +#|tests passed|Failed|Not Run" || true

  echo "--- benchmark ---"
  taskset -c "$CORE" "$DST/build/tests/bench/benchmark_kem_hqc_$L"
done

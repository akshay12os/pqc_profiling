#!/usr/bin/env bash
# Experiment: upstream AVX2 HQC, with its portable-C Keccak (lib/fips202) replaced by
# liboqs's SHA-3 API, which on this Xeon dispatches to the AVX512VL Keccak.
# Everything else is the unchanged upstream AVX2 HQC (same flags as build-avx).
#
# Run from the upstream HQC source folder (hqc-161cd4fd...).
# Creates ../hqc-oqskeccak; the original folder is not changed.
set -euo pipefail

SRC=$(pwd)
DST=$(cd "$SRC/.." && pwd)/hqc-oqskeccak
OQS=${OQS:-$HOME/PQC-LEO-main/lib/liboqs/build}
OSSL=${OSSL:-$HOME/PQC-LEO-main/lib/openssl_3.6.1}
CORE=${CORE:-2}
AR=$(command -v gcc-ar); RANLIB=$(command -v gcc-ranlib)

[ -f lib/fips202/fips202.h ] || { echo "Run this from the HQC source folder"; exit 1; }
LIBOQS=$(ls "$OQS"/lib/liboqs.a 2>/dev/null || ls "$HOME"/PQC-LEO-main/lib/liboqs/build-prof/lib/liboqs.a)
[ -f "$OQS/include/oqs/sha3.h" ] || { echo "liboqs headers not found in $OQS/include"; exit 1; }
OSSL_LIB=$( [ -d "$OSSL/lib64" ] && echo "$OSSL/lib64" || echo "$OSSL/lib" )
echo "liboqs: $LIBOQS"
echo "OpenSSL: $OSSL_LIB"

rm -rf "$DST"; mkdir -p "$DST"
tar -C "$SRC" --exclude='./build*' -cf - . | tar -C "$DST" -xf -
mv "$DST/lib/fips202/fips202.c" "$DST/lib/fips202/fips202_original.c.txt"
mv "$DST/lib/fips202/fips202.h" "$DST/lib/fips202/fips202_original.h.txt"

cat > "$DST/lib/fips202/fips202.h" <<'EOF'
/* Adapter: HQC's FIPS 202 interface implemented with liboqs's SHA-3 API
 * (which selects AVX512VL / AVX2 / C Keccak at run time).
 * Only the functions HQC's KEM uses are provided. */
#ifndef HQC_FIPS202_OQS_ADAPTER_H
#define HQC_FIPS202_OQS_ADAPTER_H
#include <stddef.h>
#include <stdint.h>
#include <oqs/sha3.h>

typedef OQS_SHA3_shake256_inc_ctx shake256incctx;
typedef OQS_SHA3_sha3_256_inc_ctx sha3_256incctx;
typedef OQS_SHA3_sha3_512_inc_ctx sha3_512incctx;

void shake256_inc_init(shake256incctx *state);
void shake256_inc_absorb(shake256incctx *state, const uint8_t *input, size_t inlen);
void shake256_inc_finalize(shake256incctx *state);
void shake256_inc_squeeze(uint8_t *output, size_t outlen, shake256incctx *state);

void sha3_256_inc_init(sha3_256incctx *state);
void sha3_256_inc_absorb(sha3_256incctx *state, const uint8_t *input, size_t inlen);
void sha3_256_inc_finalize(uint8_t *output, sha3_256incctx *state);

void sha3_512_inc_init(sha3_512incctx *state);
void sha3_512_inc_absorb(sha3_512incctx *state, const uint8_t *input, size_t inlen);
void sha3_512_inc_finalize(uint8_t *output, sha3_512incctx *state);
#endif
EOF

cat > "$DST/lib/fips202/fips202.c" <<'EOF'
/* Adapter: forwards HQC's FIPS 202 calls to liboqs.
 * liboqs heap-allocates each context. HQC never frees its contexts, so:
 *  - SHA3-256/512 contexts are released right after finalize (HQC never reuses them);
 *  - SHAKE256 contexts are not released (a few hundred bytes per HQC operation;
 *    acceptable for benchmarking, a production integration would add release calls). */
#include "fips202.h"

void shake256_inc_init(shake256incctx *s) { OQS_SHA3_shake256_inc_init(s); }
void shake256_inc_absorb(shake256incctx *s, const uint8_t *in, size_t n) { OQS_SHA3_shake256_inc_absorb(s, in, n); }
void shake256_inc_finalize(shake256incctx *s) { OQS_SHA3_shake256_inc_finalize(s); }
void shake256_inc_squeeze(uint8_t *out, size_t n, shake256incctx *s) { OQS_SHA3_shake256_inc_squeeze(out, n, s); }

void sha3_256_inc_init(sha3_256incctx *s) { OQS_SHA3_sha3_256_inc_init(s); }
void sha3_256_inc_absorb(sha3_256incctx *s, const uint8_t *in, size_t n) { OQS_SHA3_sha3_256_inc_absorb(s, in, n); }
void sha3_256_inc_finalize(uint8_t *out, sha3_256incctx *s) {
    OQS_SHA3_sha3_256_inc_finalize(out, s);
    OQS_SHA3_sha3_256_inc_ctx_release(s);
}

void sha3_512_inc_init(sha3_512incctx *s) { OQS_SHA3_sha3_512_inc_init(s); }
void sha3_512_inc_absorb(sha3_512incctx *s, const uint8_t *in, size_t n) { OQS_SHA3_sha3_512_inc_absorb(s, in, n); }
void sha3_512_inc_finalize(uint8_t *out, sha3_512incctx *s) {
    OQS_SHA3_sha3_512_inc_finalize(out, s);
    OQS_SHA3_sha3_512_inc_ctx_release(s);
}
EOF

# Same configuration as build-avx, plus liboqs headers and library.
cmake -S "$DST" -B "$DST/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DHQC_ARCH=x86_64 -DHQC_X86_IMPL=avx256 -DHQC_ENABLE_NTL_TESTS=OFF \
      -DCMAKE_AR="$AR" -DCMAKE_RANLIB="$RANLIB" \
      -DCMAKE_C_FLAGS="-I$OQS/include" \
      -DCMAKE_C_STANDARD_LIBRARIES="$LIBOQS -L$OSSL_LIB -lcrypto -lpthread -ldl" \
      > "$DST/cmake.log" 2>&1

TARGETS=""
for L in 1 3 5; do TARGETS="$TARGETS tests/bench/benchmark_kem_hqc_$L tests/kats/test_kat_hqc_$L"; done
ninja -C "$DST/build" $TARGETS > "$DST/build.log" 2>&1 \
  || { echo "BUILD FAILED: see $DST/build.log"; grep -m20 -E "error|undefined" "$DST/build.log"; exit 1; }

export LD_LIBRARY_PATH=$OSSL_LIB:${LD_LIBRARY_PATH:-}

echo; echo "--- known-answer tests (must all pass) ---"
ctest --test-dir "$DST/build" -R "kat" --output-on-failure 2>&1 | grep -E "Test +#|tests passed|Failed|Not Run" || true

for L in 1 3 5; do
  echo; echo "===== HQC-$L: upstream AVX2 (portable-C Keccak) ====="
  taskset -c "$CORE" "$SRC/build-avx/tests/bench/benchmark_kem_hqc_$L"
  echo "===== HQC-$L: upstream AVX2 + liboqs Keccak ====="
  taskset -c "$CORE" "$DST/build/tests/bench/benchmark_kem_hqc_$L"
done

#!/usr/bin/env bash
# Profile liboqs KEM and signature schemes with perf and save the top hotspots.
# Run from liboqs/build-prof after building with debug symbols.
# Usage: ./profile_pqc.sh            (results go to ./profile_results/)
#
# Run only one copy at a time: two perf sessions at once can fail.

set -u
CORE=2                 # CPU core to pin to (keep away from core 0)
DURATION=10            # seconds per operation
OUT=profile_results
mkdir -p "$OUT"
# Use the same OpenSSL that PQC-LEO benchmarks with (found relative to this build dir)
# Override with: OSSL=/path/to/openssl_3.6.1 ./profile_pqc.sh
OSSL=${OSSL:-$(cd ../../openssl_3.6.1 2>/dev/null && pwd)}
for d in "$OSSL/lib64" "$OSSL/lib"; do
  [ -d "$d" ] && export LD_LIBRARY_PATH=$d:${LD_LIBRARY_PATH:-}
done
# perf binary. Debian's plain "perf" wrapper may refuse on a newer kernel;
# then run with PERF=/usr/bin/perf_6.1 ./profile_pqc.sh
PERF=${PERF:-$(ls /usr/bin/perf_* 2>/dev/null | head -1)}
PERF=${PERF:-$(command -v perf)}

KEMS=("ML-KEM-512" "ML-KEM-768" "ML-KEM-1024" "HQC-1" "HQC-3" "HQC-5")
SIGS=("ML-DSA-44" "ML-DSA-65" "ML-DSA-87" "Falcon-512" "Falcon-1024"
      "SLH_DSA_PURE_SHA2_128F" "SLH_DSA_PURE_SHA2_256F")

profile() {   # $1 = speed binary, $2 = algorithm
  local bin=$1 alg=$2 name=${2//\//_}
  echo ">>> $alg"
  "$PERF" record -q -e cycles:u -F 999 -g -o "$OUT/$name.data" -- \
      taskset -c "$CORE" "./tests/$bin" --duration "$DURATION" "$alg" \
      > "$OUT/$name.speed.txt" 2>&1 || { echo "    failed (check name)"; return; }
  "$PERF" report -i "$OUT/$name.data" --stdio --no-children -g none --sort dso,symbol \
      2>/dev/null | grep -v '^#' | grep -v '^$' | head -40 > "$OUT/$name.top.txt"
  head -8 "$OUT/$name.top.txt"
}

for a in "${KEMS[@]}"; do profile speed_kem "$a"; done
for a in "${SIGS[@]}"; do profile speed_sig "$a"; done

echo
echo "Done. Top functions per algorithm: $OUT/*.top.txt"
echo "Platform: $(uname -m), $(lscpu | grep 'Model name' | sed 's/.*: *//')"

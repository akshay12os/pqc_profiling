#!/usr/bin/env bash
# Prints the official HQC test-vector fingerprints (count = 0) in the same format as the
# ESP32-P4 hqc_kat app: first 8 bytes of SHA-256 of pk, sk, ct and ss.
# Run on the Xeon:  bash kat_fingerprints.sh
set -euo pipefail
LEO=${LEO:-$HOME/PQC-LEO-main}
KAT=$LEO/lib/liboqs/build/tests/kat_kem
export LD_LIBRARY_PATH=$LEO/lib/openssl_3.6.1/lib64:${LD_LIBRARY_PATH:-}

for alg in HQC-1 HQC-3 HQC-5; do
  "$KAT" "$alg" | python3 -c '
import sys, hashlib
alg = sys.argv[1]
f = {}
for line in sys.stdin:
    if "=" in line:
        k, v = [x.strip() for x in line.split("=", 1)]
        if k not in f:            # first entry only (count = 0)
            f[k] = v
print(alg)
print("  seed =", f["seed"])
for k in ("pk", "sk", "ct", "ss"):
    b = bytes.fromhex(f[k])
    print(f"  {k} sha256 = {hashlib.sha256(b).hexdigest()[:16]}  ({len(b)} bytes)")
' "$alg"
done

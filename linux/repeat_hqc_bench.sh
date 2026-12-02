#!/usr/bin/env bash
# Repeat the HQC benchmarks for all five builds and report mean and standard deviation.
# Rounds are interleaved (every variant once per round) so slow drift affects all variants equally.
#
# Run from the upstream HQC source folder (hqc-161cd4fd...), in the background:
#   nohup ./repeat_hqc_bench.sh > repeat.log 2>&1 &
# Options:  REPS=5 (default)   CORE=2   VARIANTS="ref native clmul avx oqs"
# Output:   hqc_repeats.csv (every run)   hqc_summary.csv + printed table (mean, sd, n)
set -uo pipefail

SRC=$(pwd)
UP=$(cd "$SRC/.." && pwd)
REPS=${REPS:-5}
CORE=${CORE:-2}
VARIANTS=${VARIANTS:-"ref native clmul avx oqs"}
OSSL=${OSSL:-$HOME/PQC-LEO-main/lib/openssl_3.6.1}
export LD_LIBRARY_PATH=$OSSL/lib64:$OSSL/lib:${LD_LIBRARY_PATH:-}

bin() {   # $1 = variant, $2 = level
  case $1 in
    ref)    echo "$SRC/build-ref/tests/bench/benchmark_kem_hqc_$2" ;;
    native) echo "$SRC/build-ref-native/tests/bench/benchmark_kem_hqc_$2" ;;
    clmul)  echo "$UP/hqc-clmul-$2/build/tests/bench/benchmark_kem_hqc_$2" ;;
    avx)    echo "$SRC/build-avx/tests/bench/benchmark_kem_hqc_$2" ;;
    oqs)    echo "$UP/hqc-oqskeccak/build/tests/bench/benchmark_kem_hqc_$2" ;;
  esac
}

# check every binary exists before spending an hour
missing=0
for v in $VARIANTS; do for L in 1 3 5; do
  b=$(bin "$v" "$L"); [ -x "$b" ] || { echo "MISSING: $b"; missing=1; }
done; done
[ $missing -eq 0 ] || { echo "Build the missing binaries first."; exit 1; }

CSV=hqc_repeats.csv
echo "variant,level,rep,op,cycles" > "$CSV"
echo "Start: $(date)   reps=$REPS   core=$CORE   variants: $VARIANTS"

for r in $(seq 1 "$REPS"); do
  for L in 1 3 5; do
    for v in $VARIANTS; do
      out=$(taskset -c "$CORE" "$(bin "$v" "$L")" 2>&1)
      for op in Keygen Encaps Decaps; do
        c=$(echo "$out" | awk -v op="$op" '$1==op {print $3}')
        echo "$v,$L,$r,$op,$c" >> "$CSV"
      done
      echo "$(date +%H:%M:%S)  round $r/$REPS  HQC-$L  $v  done"
    done
  done
done

# mean and sample standard deviation per variant/level/op
awk -F, 'NR>1 && $5!="" { k=$1","$2","$4; n[k]++; s[k]+=$5; q[k]+=$5*$5 }
  END { print "variant,level,op,mean_cycles,sd_cycles,cv_percent,n";
        for (k in n) { m=s[k]/n[k]; v=(n[k]>1)?(q[k]-n[k]*m*m)/(n[k]-1):0; if(v<0)v=0; sd=sqrt(v);
                       printf "%s,%.0f,%.0f,%.2f,%d\n", k, m, sd, 100*sd/m, n[k] } }' "$CSV" \
  | sort -t, -k2,2n -k3,3 -k1,1 > hqc_summary.csv

echo; echo "End: $(date)"; echo
column -s, -t hqc_summary.csv

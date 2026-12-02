#!/usr/bin/env bash
# Repeat the Xeon experiments on the Core i9.
#
#   ./i9_run.sh check     ~1 min   CPU features, P-cores, perf, turbo, paths  (run first, send me the output)
#   ./i9_run.sh profile   ~30 min  perf profile of all algorithms (Table III, i9 column)
#   ./i9_run.sh hqc       ~1-2 h   HQC hardware-support ablation (5 builds x 3 levels, 5 repeats)
#
# Put this script, profile_pqc.sh, build_clmul_only.sh, build_oqs_keccak.sh and
# repeat_hqc_bench.sh in one folder (e.g. ~/i9_scripts) and run from there.
# Paths can be overridden:  LEO=~/PQC-LEO-main  HQC_SRC=~/hqc-161cd4fd...  CORE=4
set -uo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
LEO=${LEO:-$HOME/PQC-LEO-main}
OQS_SRC=${OQS_SRC:-$LEO/lib/liboqs}
OSSL=${OSSL:-$LEO/lib/openssl_3.6.1}
HQC_SRC=${HQC_SRC:-$(ls -d "$HOME"/hqc-161cd4fd* 2>/dev/null | head -1)}

# Pick a performance core (not core 0). On hybrid Intel CPUs the kernel lists P-cores here.
pick_core() {
  local list
  list=$(cat /sys/devices/cpu_core/cpus 2>/dev/null || echo "0-$(($(nproc)-1))")
  # expand "0-15" to the 3rd logical CPU of the list (skips core 0 and its sibling)
  python3 -c "
s='$list'; c=[]
for p in s.split(','):
    a,_,b=p.partition('-'); c+=range(int(a),int(b or a)+1)
print(c[2] if len(c)>2 else c[-1])"
}
CORE=${CORE:-$(pick_core)}
export CORE

need_noturbo() {
  local f=/sys/devices/system/cpu/intel_pstate/no_turbo
  if [ -f $f ] && [ "$(cat $f)" != "1" ]; then
    echo "Turbo is ON. The other i9 results were measured with turbo off. Run:"
    echo "  echo 1 | sudo tee $f"
    echo "and start again (turn it back on later with: echo 0 | sudo tee $f)"
    exit 1
  fi
}

case "${1:-}" in
check)
  echo "== CPU";        lscpu | grep -E 'Model name|^CPU\(s\)|Thread|Core\(s\)|Socket|MHz'
  echo "== P-cores (cpu_core): $(cat /sys/devices/cpu_core/cpus 2>/dev/null || echo 'not hybrid / not listed')"
  echo "== E-cores (cpu_atom): $(cat /sys/devices/cpu_atom/cpus 2>/dev/null || echo '-')"
  echo "== Core chosen for pinning: $CORE"
  echo "== Features (Table I)"
  for f in pclmulqdq vpclmulqdq avx2 avx512f avx512vl sha_ni bmi2 adx; do
    grep -qw $f /proc/cpuinfo && echo "  $f: yes" || echo "  $f: no"; done
  echo "== OS";         uname -r; grep PRETTY_NAME /etc/os-release
  grep -qi microsoft /proc/version && echo "  WSL2: perf uses timer sampling; pinning is to virtual CPUs (see notes)"
  echo "== Turbo (no_turbo=1 means off): $(cat /sys/devices/system/cpu/intel_pstate/no_turbo 2>/dev/null || echo '?')"
  echo "== Governor: $(cat /sys/devices/system/cpu/cpu$CORE/cpufreq/scaling_governor 2>/dev/null || echo '?')"
  echo "== perf"
  P=$(ls /usr/bin/perf_* /usr/lib/linux-tools/*/perf 2>/dev/null | head -1); P=${P:-$(command -v perf)}
  echo "  binary: ${P:-NOT INSTALLED}"; [ -n "$P" ] && $P --version 2>&1 | head -1
  echo "  perf_event_paranoid: $(cat /proc/sys/kernel/perf_event_paranoid) (need <= 2)"
  echo "== Tools"; for t in gcc cmake ninja python3 gcc-ar; do printf "  %-8s %s\n" $t "$(command -v $t || echo MISSING)"; done
  gcc --version | head -1
  echo "== Paths"
  for d in "$OQS_SRC" "$OQS_SRC/build" "$OSSL" "$HQC_SRC"; do
    [ -e "$d" ] && echo "  ok      $d" || echo "  MISSING $d"; done
  ;;

profile)
  need_noturbo
  [ -f "$OQS_SRC/build/CMakeCache.txt" ] || { echo "No liboqs build in $OQS_SRC/build"; exit 1; }
  # Same liboqs options as PQC-LEO's build, plus debug symbols for perf.
  OPTS=$(grep -E '^(OQS_[A-Z0-9_]+|OPENSSL_ROOT_DIR):' "$OQS_SRC/build/CMakeCache.txt" \
         | sed -E 's/^([^:]+):[A-Z]+=(.*)$/-D\1=\2/')
  cmake -S "$OQS_SRC" -B "$OQS_SRC/build-prof" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DCMAKE_C_FLAGS="-fno-omit-frame-pointer" -DBUILD_SHARED_LIBS=OFF $OPTS > /tmp/i9_prof_cmake.log 2>&1 \
    || { tail -20 /tmp/i9_prof_cmake.log; exit 1; }
  ninja -C "$OQS_SRC/build-prof" speed_kem speed_sig > /tmp/i9_prof_build.log 2>&1 \
    || { tail -20 /tmp/i9_prof_build.log; exit 1; }
  cp "$HERE/profile_pqc.sh" "$OQS_SRC/build-prof/"
  cd "$OQS_SRC/build-prof" && sed -i "s/^CORE=.*/CORE=$CORE/" profile_pqc.sh && OSSL=$OSSL ./profile_pqc.sh
  tar czf "$HOME/i9_profile_results.tgz" -C "$OQS_SRC/build-prof" profile_results
  echo "Send me: $HOME/i9_profile_results.tgz  (or paste the *.top.txt files)"
  ;;

hqc)
  need_noturbo
  [ -d "$HQC_SRC/src/ref" ] || { echo "HQC source not found. Copy the hqc-161cd4fd... folder from the Xeon and set HQC_SRC=..."; exit 1; }
  cd "$HQC_SRC"
  AR=$(command -v gcc-ar); RANLIB=$(command -v gcc-ranlib)
  common=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DHQC_ENABLE_NTL_TESTS=OFF -DCMAKE_AR="$AR" -DCMAKE_RANLIB="$RANLIB")
  echo "== 1/5 reference";              cmake -S . -B build-ref        "${common[@]}" -DHQC_ARCH=ref > /dev/null
  echo "== 2/5 reference, -march=native -flto"
                                        cmake -S . -B build-ref-native "${common[@]}" -DHQC_ARCH=ref \
                                              -DCMAKE_C_FLAGS="-march=native -flto" > /dev/null
  echo "== 4/5 upstream AVX2";          cmake -S . -B build-avx        "${common[@]}" -DHQC_ARCH=x86_64 \
                                              -DHQC_X86_IMPL=avx256 > /dev/null
  for b in build-ref build-ref-native build-avx; do
    T=""; for L in 1 3 5; do T="$T tests/bench/benchmark_kem_hqc_$L tests/kats/test_kat_hqc_$L"; done
    ninja -C $b $T > $b.log 2>&1 || { echo "BUILD FAILED: $b (see $HQC_SRC/$b.log)"; exit 1; }
    ctest --test-dir $b -R kat 2>&1 | grep -E "tests passed|Failed"
  done
  echo "== 3/5 reference + PCLMULQDQ multiplication only"
  "$HERE/build_clmul_only.sh" > clmul.log 2>&1 || { tail -20 clmul.log; exit 1; }; grep -E "tests passed|Failed" clmul.log
  echo "== 5/5 AVX2 + liboqs Keccak"
  OQS=$OQS_SRC/build OSSL=$OSSL "$HERE/build_oqs_keccak.sh" > oqskeccak.log 2>&1 || { tail -20 oqskeccak.log; exit 1; }
  grep -E "tests passed|Failed" oqskeccak.log
  echo "== Benchmarks (5 interleaved repeats, core $CORE)"
  OSSL=$OSSL "$HERE/repeat_hqc_bench.sh" | tee "$HOME/i9_hqc_repeat.log"
  echo "Send me: $HQC_SRC/hqc_summary.csv"
  ;;

*) sed -n 2,12p "$0" ;;
esac

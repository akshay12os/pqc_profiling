#!/usr/bin/env bash
# Checks both proposed multiplications against the HQC reference on a PC (gcc).
#   bash test.sh            # 3,000 random/edge-case products per parameter set
set -e
cd "$(dirname "$0")"
T=${1:-3000}
for N in 17669 35851 57637; do
  gcc -O2 -c -DPARAM_N=$N -DPREFIX=ref_ gf2x_ref.c -o /tmp/ref.o
  for V in gf2x_fast.c gf2x_lowmem.c; do
    gcc -O2 -c -DPARAM_N=$N -DPREFIX=new_ $V -o /tmp/new.o
    gcc -O2 -DPARAM_N=$N test_mul.c /tmp/ref.o /tmp/new.o -o /tmp/test_mul
    printf "%-14s N=%-6s " "$V" "$N"; /tmp/test_mul $T | sed 's/ |.*//'
  done
done

# Max temporary words used by the new karatsuba_mul for each HQC size and threshold.
def T(n, thr):
    if n <= thr: return 0
    m = n >> 1; n1 = n - m
    return 4 * n1 + T(n1, thr)          # n0 <= n1, all three children reuse the same child area
for N in (17669, 35851, 57637):
    w = -(-N // 64)
    for thr in (1, 2, 4, 8, 16):
        t = T(w, thr)
        assert t <= 4 * w + 64, (N, thr, t)
    ref = 16 * w
    print(f"N={N} words={w}: worst tmp={max(T(w,t) for t in (1,2,4,8,16))} <= alloc {4*w+64};"
          f"  stack for vect_mul buffers: ref {(2*w+16*w)*8/1024:.1f} KB -> new {(2*w+4*w+64)*8/1024:.1f} KB")

# Low-memory variant (gf2x_lowmem.c, TOP_SPLIT 0): buffers P[2*n1] + tb[n1] + tmp[2*n1+32], no 2n product
def ktmp_used(x):
    return 0 if x <= 1 else 2 * (x - (x >> 1)) + ktmp_used(x - (x >> 1))
print()
for N in (17669, 35851, 57637):
    n = -(-N // 64); n1 = n - (n >> 1)
    fast = (2 * n + 4 * n + 64) * 8
    low = (2 * n1 + n1 + 2 * n1 + 32) * 8
    assert ktmp_used(n1) <= 2 * n1 + 32
    print(f"N={N} words={n}: low-memory buffers {low/1024:.1f} KB (fast {fast/1024:.1f} KB) -> predicted extra saving {(fast-low)/1024:.1f} KB")

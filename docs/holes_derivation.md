# Why multiplication with holes gives the exact carry-less product

This note explains `bmul32` in `gf2x.c` (and `gf2x_lowmem.c`) step by step, with a worked 16-bit example. The 32-bit case is identical with 8 bits per mask instead of 4.

## 1. Masks

For r = 0..3, the mask M_r keeps every fourth bit, starting at bit r. For 32-bit words: M_0 = 0x11111111, M_1 = 0x22222222, M_2 = 0x44444444, M_3 = 0x88888888. Each mask has 8 set bits, and the four masks together cover every bit exactly once, so x = x_0 | x_1 | x_2 | x_3 with x_r = x & M_r.

## 2. One partial product has no carries between its digits

x_r has bits only at positions r + 4i and y_s only at s + 4j (i, j = 0..7). In the ordinary integer product x_r * y_s, every pair of set bits adds 1 at position r + s + 4(i + j). Group the positions into 4-bit digits starting at r + s:

    x_r * y_s = sum_t c_t * 16^t * 2^(r+s),   c_t = #{(i, j) : i + j = t, bit i of x_r and bit j of y_s set}

At most 8 pairs (i, j) have i + j = t, so **c_t <= 8 < 16**. Every digit fits in its 4 bits, so **no carry ever leaves a digit**. The lowest bit of digit t, at position r + s + 4t, is therefore c_t mod 2, which is exactly the coefficient of the carry-less product x_r (x) y_s at that position. The other three bits of the digit hold the rest of c_t and are discarded later.

This holds for **every** 32-bit input: the bound c_t <= 8 depends only on each mask having 8 bits, not on the values.

## 3. Combining the 16 partial products

The carry-less product is bilinear: x (x) y = XOR over all r, s of x_r (x) y_s. The partial product x_r (x) y_s has coefficients only at positions congruent to r + s (mod 4). So the coefficients of x (x) y at positions congruent to u (mod 4) come exactly from the four pairs with r + s = u (mod 4):

    z_0 = x_0*y_0 ^ x_1*y_3 ^ x_2*y_2 ^ x_3*y_1
    z_1 = x_0*y_1 ^ x_1*y_0 ^ x_2*y_3 ^ x_3*y_2
    z_2 = x_0*y_2 ^ x_1*y_1 ^ x_2*y_0 ^ x_3*y_3
    z_3 = x_0*y_3 ^ x_1*y_2 ^ x_2*y_1 ^ x_3*y_0

At a position p = u (mod 4), each of the four products contributes its digit parity (step 2), and XOR adds parities mod 2, giving the coefficient of x (x) y at p.

## 4. Final masking

z_u is correct at positions congruent to u (mod 4) and contains digit remainders elsewhere. Masking keeps only the correct positions (64-bit masks 0x1111...1 << u):

    x (x) y = (z_0 & M_0) | (z_1 & M_1) | (z_2 & M_2) | (z_3 & M_3)

The four masked words have disjoint bits, so OR and XOR are the same here. Cost: 16 integer multiplications of 32 x 32 -> 64 bits, 12 XORs, 4 ANDs, 3 ORs; no branches and no table lookups.

## 5. Worked 16-bit example

x = 0xB5C3, y = 0x6E29, masks 0x1111 << r (4 bits each, so c_t <= 4 < 16).

| r | x_r | y_r |
|---|---|---|
| 0 | 0x1101 | 0x0001 |
| 1 | 0x2002 | 0x2220 |
| 2 | 0x0440 | 0x4400 |
| 3 | 0x8080 | 0x0808 |

| u | z_u (XOR of 4 integer products) | z_u & (0x11111111 << u) |
|---|---|---|
| 0 | 0x11011111 | 0x11011111 |
| 1 | 0x20444022 | 0x20000022 |
| 2 | 0x04C80000 | 0x04400000 |
| 3 | 0x08999088 | 0x08888088 |

OR of the masked words: **0x3DC991BB**. Carry-less product computed bit by bit: **0x3DC991BB**. They are equal.

## 6. Checks

- Python: the construction above equals the bit-by-bit carry-less product for 200,000 random 32-bit pairs.
- C: `bmul32` inside the full HQC multiplication matches the reference implementation on 3,000 random products per parameter set, and HQC-1/3/5 reproduce the official liboqs test vectors on the ESP32-P4.

Technique: T. Pornin, *BearSSL: Constant-Time Crypto*, section on constant-time GHASH (https://www.bearssl.org/constanttime.html).

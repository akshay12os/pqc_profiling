/* ESP32-P4 PIE: dst[i] = a[i] ^ b[i] over nblk 16-byte blocks.
 * void pie_xor_blocks(void *dst, const void *a, const void *b, uint32_t nblk)
 * Only a0..a3 are used (PIE encodes scalar registers with 4 bits). */
    .text
    .align 4
    .global pie_xor_blocks
    .type   pie_xor_blocks, @function
pie_xor_blocks:
    beqz    a3, 2f
1:
    esp.vld.128.ip  q0, a1, 16
    esp.vld.128.ip  q1, a2, 16
    esp.xorq        q2, q0, q1
    esp.vst.128.ip  q2, a0, 16
    addi    a3, a3, -1
    bnez    a3, 1b
2:
    ret
    .size pie_xor_blocks, .-pie_xor_blocks

/* Same, unrolled x2 (two independent chains). nblk must be even. */
    .align 4
    .global pie_xor_blocks2
    .type   pie_xor_blocks2, @function
pie_xor_blocks2:
    beqz    a3, 2f
1:
    esp.vld.128.ip  q0, a1, 16
    esp.vld.128.ip  q1, a2, 16
    esp.vld.128.ip  q3, a1, 16
    esp.vld.128.ip  q4, a2, 16
    esp.xorq        q2, q0, q1
    esp.xorq        q5, q3, q4
    esp.vst.128.ip  q2, a0, 16
    esp.vst.128.ip  q5, a0, 16
    addi    a3, a3, -2
    bnez    a3, 1b
2:
    ret
    .size pie_xor_blocks2, .-pie_xor_blocks2

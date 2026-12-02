/* Probe of esp.vmul.s16 semantics: out[8] = vmul.s16(x[8], y[8]) with SAR = sar.
 * void pie_vmul_s16(void *out, const void *x, const void *y, uint32_t sar)
 * All buffers 16-byte aligned. */
    .text
    .align 4
    .global pie_vmul_s16
    .type   pie_vmul_s16, @function
pie_vmul_s16:
    esp.movx.w.sar  a3
    esp.vld.128.ip  q0, a1, 0
    esp.vld.128.ip  q1, a2, 0
    esp.vmul.s16     q2, q0, q1
    esp.vst.128.ip  q2, a0, 0
    ret
    .size pie_vmul_s16, .-pie_vmul_s16

/* Probe of esp.vmul.u16 semantics: out[8] = vmul.u16(x[8], y[8]) with SAR = sar.
 * void pie_vmul_u16(void *out, const void *x, const void *y, uint32_t sar)
 * All buffers 16-byte aligned. */
    .text
    .align 4
    .global pie_vmul_u16
    .type   pie_vmul_u16, @function
pie_vmul_u16:
    esp.movx.w.sar  a3
    esp.vld.128.ip  q0, a1, 0
    esp.vld.128.ip  q1, a2, 0
    esp.vmul.u16     q2, q0, q1
    esp.vst.128.ip  q2, a0, 0
    ret
    .size pie_vmul_u16, .-pie_vmul_u16

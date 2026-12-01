// Measure FPSR inside streaming mode. Mode switches can alter its value.
.text
.global kp950_sme_fused
.type kp950_sme_fused,%function
kp950_sme_fused:
    stp d8, d9, [sp, #-64]!
    stp d10, d11, [sp, #16]
    stp d12, d13, [sp, #32]
    stp d14, d15, [sp, #48]
    smstart
    mov x3, #2
    msr fpsr, x3
    ptrue p0.d, vl1
    mov w12, #0
    ld1rd {z0.d}, p0/z, [x0]
    ld1rd {z1.d}, p0/z, [x0, #8]
    ld1rd {z2.d}, p0/z, [x0, #16]
    mov za0h.d[w12, 0], p0/m, z2.d
    fmopa za0.d, p0/m, p0/m, z0.d, z1.d
    mov z2.d, p0/m, za0h.d[w12, 0]
    st1d {z2.d}, p0, [x1]

    ld1rd {z2.d}, p0/z, [x0, #24]
    mov za0h.d[w12, 0], p0/m, z2.d
    fmops za0.d, p0/m, p0/m, z0.d, z1.d
    mov z2.d, p0/m, za0h.d[w12, 0]
    add x1, x1, #8
    st1d {z2.d}, p0, [x1]

    ld1rd {z0.d}, p0/z, [x0, #32]
    fmopa za0.d, p0/m, p0/m, z0.d, z1.d
    mov z2.d, p0/m, za0h.d[w12, 0]
    add x1, x1, #8
    st1d {z2.d}, p0, [x1]
    mrs x0, fpsr
    smstop
    ldp d14, d15, [sp, #48]
    ldp d12, d13, [sp, #32]
    ldp d10, d11, [sp, #16]
    ldp d8, d9, [sp], #64
    ret
.size kp950_sme_fused, .-kp950_sme_fused
.section .note.GNU-stack,"",%progbits

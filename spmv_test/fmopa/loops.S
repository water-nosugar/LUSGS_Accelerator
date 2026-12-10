// FP64 SME microbenchmarks. x0: number of 64-FMOPA groups.
// Return ZA0[0,0] so the caller can verify the executed arithmetic.
.text
.macro BENCH name, practice
.p2align 6
.global \name
.type \name,%function
\name:
    sub sp,sp,#64
    stp d8,d9,[sp]
    stp d10,d11,[sp,#16]
    stp d12,d13,[sp,#32]
    stp d14,d15,[sp,#48]
    // x1=0 for 8x8, 1 for 8x1
    smstart
    ptrue p0.d,vl8
    ptrue p1.d,vl1
    cbnz x1,1f
    ptrue p1.d,vl8
1:
    mov w12,wzr
    fdup z0.d,#1.0
    fdup z1.d,#1.0
.ifc \practice,readback
    movz x2,#0x3eb0,lsl #48    // 2^-20
    dup z1.d,x2
.endif
    zero {za}
.p2align 6
2:
.rept 8
.irp tile,za0.d,za1.d,za2.d,za3.d,za4.d,za5.d,za6.d,za7.d
.ifc \practice,independent
    fmopa \tile,p0/m,p1/m,z0.d,z1.d
.endif
.ifc \practice,accumulate
    fmopa za0.d,p0/m,p1/m,z0.d,z1.d
.endif
.ifc \practice,readback
    fmopa za0.d,p0/m,p1/m,z0.d,z1.d
    mov z0.d,p0/m,za0v.d[w12,0]
.endif
.endr
.endr
    subs x0,x0,#1
    b.ne 2b
    mov z0.d,p0/m,za0v.d[w12,0]
    fmov x2,d0
    smstop
    fmov d0,x2
    ldp d8,d9,[sp]
    ldp d10,d11,[sp,#16]
    ldp d12,d13,[sp,#32]
    ldp d14,d15,[sp,#48]
    add sp,sp,#64
    ret
.size \name,.-\name
.endm
BENCH one_tile,accumulate
BENCH eight_tiles,independent
BENCH with_readback,readback
.section .note.GNU-stack,"",%progbits

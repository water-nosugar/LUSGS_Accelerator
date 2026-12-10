// Phase 0 loops. x0 = groups (positive), x1 = input, x2 = output.
.text

.macro BEGIN name, streaming=1
.p2align 6
.global \name
.type \name,%function
\name:
    sub sp, sp, #64
    stp d8, d9, [sp]
    stp d10, d11, [sp, #16]
    stp d12, d13, [sp, #32]
    stp d14, d15, [sp, #48]
    .if \streaming
        smstart
    .endif
.endm

.macro END name, streaming=1
    .if \streaming
        fmov x0, d0
        smstop
        fmov d0, x0
    .endif
    ldp d8, d9, [sp]
    ldp d10, d11, [sp, #16]
    ldp d12, d13, [sp, #32]
    ldp d14, d15, [sp, #48]
    add sp, sp, #64
    ret
.size \name,.-\name
.endm

.macro ISSUE name, sme, sve
BEGIN \name
    ptrue p0.d, vl5
    ptrue p1.d, vl1
    mov w12, wzr
    fdup z0.d, #1.0
    zero {za}
    .irp v,z16.d,z17.d,z18.d,z19.d,z20.d,z21.d,z22.d,z23.d
        dup \v, #0
    .endr
.p2align 6
1:
    .rept 8
        .irp tile,za0.d,za1.d,za2.d,za3.d,za4.d,za5.d,za6.d,za7.d
            .if \sme
                fmops \tile, p0/m, p1/m, z0.d, z0.d
            .endif
            .if \sve
                .ifc \tile,za0.d
                    fmls z16.d, p0/m, z0.d, z0.d
                .endif
                .ifc \tile,za1.d
                    fmls z17.d, p0/m, z0.d, z0.d
                .endif
                .ifc \tile,za2.d
                    fmls z18.d, p0/m, z0.d, z0.d
                .endif
                .ifc \tile,za3.d
                    fmls z19.d, p0/m, z0.d, z0.d
                .endif
                .ifc \tile,za4.d
                    fmls z20.d, p0/m, z0.d, z0.d
                .endif
                .ifc \tile,za5.d
                    fmls z21.d, p0/m, z0.d, z0.d
                .endif
                .ifc \tile,za6.d
                    fmls z22.d, p0/m, z0.d, z0.d
                .endif
                .ifc \tile,za7.d
                    fmls z23.d, p0/m, z0.d, z0.d
                .endif
            .endif
        .endr
    .endr
    subs x0, x0, #1
    b.ne 1b
    dup z0.d, #0
    .if \sme
        mov z0.d, p0/m, za0v.d[w12, 0]
    .endif
    .if \sve
        fadd d0, d0, d16
    .endif
END \name
.endm
ISSUE phase0_sm, 1, 0
ISSUE phase0_sv, 0, 1
ISSUE phase0_mix, 1, 1

.macro COPY_SLICE tile, src, dst, direct, store
    .if \store
        .if \direct
            st1d {\tile\()v.d[w12, 0]}, p0, [x2, \dst, lsl #3]
        .else
            mov z0.d, p0/m, \tile\()v.d[w12, 0]
            st1d {z0.d}, p0, [x2, \dst, lsl #3]
        .endif
    .else
        .if \direct
            ld1d {\tile\()h.d[w12, 0]}, p0/z, [x1, \src, lsl #3]
        .else
            ld1d {z0.d}, p0/z, [x1, \src, lsl #3]
            mov \tile\()h.d[w12, 0], p0/m, z0.d
        .endif
    .endif
.endm

.macro ZACOPY name, direct
BEGIN \name
    ptrue p0.d, vl5
.p2align 6
1:
    .irp store,0,1
        mov x3, #0
        .irp tile,za0,za1,za2,za3,za4,za5,za6,za7
            .irp r,0,1,2,3,4
                mov w12, #\r
                COPY_SLICE \tile, x3, x3, \direct, \store
                add x3, x3, #5
            .endr
        .endr
    .endr
    subs x0, x0, #1
    b.ne 1b
    ldr d0, [x2]
END \name
.endm
ZACOPY phase0_za_direct, 1
ZACOPY phase0_za_mova, 0

.macro VEC name, stream, op
BEGIN \name, \stream
    ptrue p0.d, vl2
    fdup z0.d, #1.0
.p2align 6
1:
    .rept 8
        .irp i,d16,d17,d18,d19,d20,d21,d22,d23
            .ifc \op,max
                fmaxv \i, p0, z0.d
            .endif
            .ifc \op,sum
                faddv \i, p0, z0.d
            .endif
        .endr
        .ifc \op,load
            .irp v,z16.d,z17.d,z18.d,z19.d,z20.d,z21.d,z22.d,z23.d
                ld1rqd {\v}, p0/z, [x1]
            .endr
        .endif
    .endr
    subs x0, x0, #1
    b.ne 1b
    fmov d0, d23
END \name, \stream
.endm
VEC phase0_max_normal, 0, max
VEC phase0_max_stream, 1, max
VEC phase0_sum_normal, 0, sum
VEC phase0_sum_stream, 1, sum
VEC phase0_rqd_normal, 0, load
VEC phase0_rqd_stream, 1, load

.macro FP32 name, tiles, read
BEGIN \name
    ptrue p0.s, vl16
    mov w12, wzr
    fdup z0.s, #1.0
    fdup z1.s, #1.0
    .if \read
        ptrue p1.s, vl1
        mov w3, #0x35800000             // 2^-20
        dup z1.s, w3
    .else
        ptrue p1.s, vl16
    .endif
    zero {za}
.p2align 6
1:
    .rept 16
        .irp tile,za0.s,za1.s,za2.s,za3.s
            .if \tiles == 1
                fmops za0.s, p0/m, p1/m, z0.s, z1.s
            .else
                fmops \tile, p0/m, p1/m, z0.s, z1.s
            .endif
            .if \read
                mov z0.s, p0/m, za0v.s[w12, 0]
            .endif
        .endr
    .endr
    subs x0, x0, #1
    b.ne 1b
    mov z0.s, p0/m, za0v.s[w12, 0]
    fcvt d0, s0
END \name
.endm
FP32 phase0_s_one, 1, 0
FP32 phase0_s_four, 4, 0
FP32 phase0_s_read, 1, 1

.section .note.GNU-stack,"",%progbits

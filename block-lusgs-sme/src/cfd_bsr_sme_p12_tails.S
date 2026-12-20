// SPDX-License-Identifier: BSD-3-Clause
// Phase 12A symbolic numeric refresh. Preserve the scalar order and
// separate FP64 multiply and add, then test every narrowed FP32 word.
// x0 dst, x1 (cell,slot) pairs, x2 count, x3 dinv base, x4 src base.
.text
.global sve_p12_pack_tails
.type sve_p12_pack_tails,%function
sve_p12_pack_tails:
    ptrue p0.d, vl5
    mov x5, #200
    dup z31.d, #0
    cbz x2, .Ldone
.Lblock:
    ldp w6, w7, [x1], #8
    madd x6, x6, x5, x3
    madd x7, x7, x5, x4
    .irp a,0,1,2,3,4
        dup z\a\().d, #0
    .endr
    .rept 5
        ld1d {z5.d}, p0/z, [x6]
        ld1d {z6.d}, p0/z, [x7]
        add x6, x6, #40
        add x7, x7, #40
        dup z16.d, z6.d[0]
        dup z17.d, z6.d[1]
        dup z18.d, z6.d[2]
        dup z19.d, z6.d[3]
        dup z20.d, z6.d[4]
        fmul z16.d, z16.d, z5.d
        fmul z17.d, z17.d, z5.d
        fmul z18.d, z18.d, z5.d
        fmul z19.d, z19.d, z5.d
        fmul z20.d, z20.d, z5.d
        fadd z0.d, z0.d, z16.d
        fadd z1.d, z1.d, z17.d
        fadd z2.d, z2.d, z18.d
        fadd z3.d, z3.d, z19.d
        fadd z4.d, z4.d, z20.d
    .endr
    .irp a,0,1,2,3,4
        fcvt z\a\().s, p0/m, z\a\().d
    .endr
    .irp a,0,1,2,3,4
        st1w {z\a\().d}, p0, [x0]
        lsl z\a\().d, z\a\().d, #33
        add x0, x0, #20
        umax z31.d, p0/m, z31.d, z\a\().d
    .endr
    subs x2, x2, #1
    b.ne .Lblock
.Ldone:
    umaxv d0, p0, z31.d
    fmov x0, d0
    mov x1, #0xff00000000000000
    cmp x0, x1
    cset w0, lo
    ret
.size sve_p12_pack_tails, .-sve_p12_pack_tails
.section .note.GNU-stack,"",%progbits

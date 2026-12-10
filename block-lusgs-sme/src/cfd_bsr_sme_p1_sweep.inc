// SPDX-License-Identifier: BSD-3-Clause
// Diagonal alternatives in the Phase 1 wavefront, after the same ZA MVM.

.macro P1_LOGICAL_OFFSET
    sub x16, x21, x0
    sub x16, x16, #1
    cmp w28, #0
    csel x16, x16, x0, ne
    SME_VECTOR_OFFSET x17, x16
.endm

.macro P1_TRSV_TILE tile
    // x15 is the vector byte offset, x14 is the LU pointer after setup.
    add x16, x27, x2, lsl #1
    SME_PERMUTE_TILE \tile, x16
    add x14, x15, x15, lsl #2
    add x14, x6, x14
    add x16, x7, x15
    ld1d {z5.d}, p0/z, [x16]
    SME_TRSV1_LOWER 0, p1, \tile
    SME_TRSV1_LOWER 1, p2, \tile
    SME_TRSV1_LOWER 2, p3, \tile
    SME_TRSV1_LOWER 3, p4, \tile
    SME_TRSV1_LOWER 4, p0, \tile
    SME_TRSV1_UPPER 4, p4, \tile
    SME_TRSV1_UPPER 3, p3, \tile
    SME_TRSV1_UPPER 2, p2, \tile
    SME_TRSV1_UPPER 1, p1, \tile
    mov w12, wzr
    mov z0.d, p0/m, \tile\()v.d[w12, 0]
.endm

.macro P1_SSVE_LOWER lane, single, below, col
    fmul z0.d, \single/m, z0.d, z5.d
    dup z16.d, z0.d[\lane]
    fmls z0.d, \below/m, \col, z16.d
.endm

.macro P1_SSVE_UPPER lane, above, col
    dup z16.d, z0.d[\lane]
    fmls z0.d, \above/m, \col, z16.d
.endm

.macro P1_SSVE_TILE tile
    mov w12, wzr
    mov z0.d, p0/m, \tile\()v.d[w12, 0]
    ldrh w17, [x27, x2, lsl #1]
    cbz w17, .Lsv_unpermuted\@
    st1d {z0.d}, p0, [sp]
    mov w12, wzr
    add x16, sp, #40
.Lsv_permute\@:
    and w13, w17, #7
    ldr d1, [sp, x13, lsl #3]
    str d1, [x16, w12, uxtw #3]
    lsr w17, w17, #3
    add w12, w12, #1
    cmp w12, #5
    b.lo .Lsv_permute\@
    ld1d {z0.d}, p0/z, [x16]
.Lsv_unpermuted\@:
    add x14, x15, x15, lsl #2
    add x14, x6, x14
    add x16, x7, x15
    ld1d {z5.d}, p0/z, [x16]
    ld1d {z1.d}, p0/z, [x14]
    add x16, x14, #40
    ld1d {z2.d}, p0/z, [x16]
    add x16, x14, #80
    ld1d {z3.d}, p0/z, [x16]
    add x16, x14, #120
    ld1d {z4.d}, p0/z, [x16]
    add x16, x14, #160
    ld1d {z6.d}, p0/z, [x16]

    P1_SSVE_LOWER 0, p1, p5, z1.d
    eor p7.b, p0/z, p2.b, p1.b
    P1_SSVE_LOWER 1, p7, p6, z2.d
    eor p7.b, p0/z, p3.b, p2.b
    fmul z0.d, p7/m, z0.d, z5.d
    bic p7.b, p0/z, p0.b, p3.b
    dup z16.d, z0.d[2]
    fmls z0.d, p7/m, z3.d, z16.d
    eor p7.b, p0/z, p4.b, p3.b
    fmul z0.d, p7/m, z0.d, z5.d
    bic p7.b, p0/z, p0.b, p4.b
    dup z16.d, z0.d[3]
    fmls z0.d, p7/m, z4.d, z16.d
    fmul z0.d, p7/m, z0.d, z5.d
    P1_SSVE_UPPER 4, p4, z6.d
    P1_SSVE_UPPER 3, p3, z4.d
    P1_SSVE_UPPER 2, p2, z3.d
    P1_SSVE_UPPER 1, p1, z2.d
.endm

.macro P1_TRSV_STORE tile, byte_offset
    mov x15, \byte_offset
#if CFD_SME_PHASE1 == 3
    P1_SSVE_TILE \tile
#else
    P1_TRSV_TILE \tile
#endif
    cbz w28, .Lp1_trsv_store\@
    add x16, x25, x15
    ld1d {z1.d}, p0/z, [x16]
    fadd z0.d, p0/m, z0.d, z1.d
.Lp1_trsv_store\@:
    add x16, x26, x15
    st1d {z0.d}, p0, [x16]
.endm

.macro P1_TRSV_GROUP offset, logical, tiles:vararg
    mov x15, \offset
    mov x2, \logical
    mov x1, #1
    cmp w28, #0
    cneg x1, x1, ne
    .irp tile,\tiles
        P1_TRSV_STORE \tile, x15
        add x15, x15, x29
        add x2, x2, x1
    .endr
.endm

.macro P1_INVERSE_COLUMN tile, zrhs, ptr, lane
    ld1d {z0.d}, p0/z, [\ptr, x16, lsl #3]
    .if \lane == 0
        fmopa \tile\().d, p0/m, p1/m, z0.d, \zrhs\().d
    .else
        dup z1.d, \zrhs\().d[\lane]
        fmopa \tile\().d, p0/m, p1/m, z0.d, z1.d
    .endif
.endm

.macro P1_INVERSE_SEED tile
    ld1d {z0.d}, p0/z, [x14]
    mov \tile\()v.d[w12, 0], p0/m, z0.d
    add x14, x14, x29
.endm

.macro P1_INVERSE_GROUP offset, a, b=, c=, d=
    mov w12, wzr
#if CFD_SME_PHASE2 >= 3
    lsr x8, \offset, #6
    madd x8, x8, x23, x6
#else
    add x8, \offset, \offset, lsl #2
    add x8, x6, x8
#endif
    mov z4.d, p0/m, \a\()v.d[w12, 0]
    .ifnb \b
        add x9, x8, x30
        add x10, x9, x30
        add x11, x10, x30
        mov z5.d, p0/m, \b\()v.d[w12, 0]
        mov z6.d, p0/m, \c\()v.d[w12, 0]
        mov z7.d, p0/m, \d\()v.d[w12, 0]
    .endif
    cbz w28, .Lp1_inverse_zero\@
    add x14, x25, \offset
    P1_INVERSE_SEED \a
    .ifnb \b
        P1_INVERSE_SEED \b
        P1_INVERSE_SEED \c
        P1_INVERSE_SEED \d
    .endif
    b .Lp1_inverse_multiply\@
.Lp1_inverse_zero\@:
    .ifnb \b
        zero {\a\().d,\b\().d,\c\().d,\d\().d}
    .else
        zero {\a\().d}
    .endif
.Lp1_inverse_multiply\@:
    .irp lane,0,1,2,3,4
        mov x16, #(5*\lane)
        P1_INVERSE_COLUMN \a, z4, x8, \lane
        .ifnb \b
            P1_INVERSE_COLUMN \b, z5, x9, \lane
            P1_INVERSE_COLUMN \c, z6, x10, \lane
            P1_INVERSE_COLUMN \d, z7, x11, \lane
        .endif
    .endr
.endm

.macro P1_STORE_TILE tile
    mov z0.d, p0/m, \tile\()v.d[w12, 0]
    st1d {z0.d}, p0, [x16]
#if CFD_SME_PHASE2 >= 2
    cbz x13, .Lp2_no_update\@
    ld1d {z1.d}, p0/z, [x13]
    fadd z1.d, p0/m, z1.d, z0.d
    st1d {z1.d}, p0, [x13]
    add x13, x13, x29
.Lp2_no_update\@:
#endif
    add x16, x16, x29
.endm

.macro P1_STORE_GROUP offset, tiles:vararg
    add x16, x26, \offset
#if CFD_SME_PHASE2 >= 2
    ldr x13, [sp, #280]
    add x14, x13, \offset
    cmp x13, #0
    csel x13, x14, xzr, ne
#endif
    mov w12, wzr
    .irp tile,\tiles
        P1_STORE_TILE \tile
    .endr
.endm

.macro P1_FLUSH_B
    ldr x17, [sp, #264]
    cmn x17, #1
    b.eq .Lp1_no_pending\@
    P1_STORE_GROUP x17, za4, za5, za6, za7
    mov x17, #-1
    str x17, [sp, #264]
.Lp1_no_pending\@:
.endm

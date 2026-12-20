// SPDX-License-Identifier: BSD-3-Clause
// 9B2 is restricted to the one-shot transform_g kernel.
// x24 has advanced past this slice (implicit c0+4 under 9C1).
// z0..3 = four RHS vectors, x25 = packed g destination. x4..6,
// x14, x17, x27 and all Dinv columns must stay live.
.macro P9_LOAD_RHS offset
    .if p9_c1
    sub w7, w24, #4
    .else
    ldur w7, [x24, #-4]
    .endif
    ldp x3, x12, [sp, #\offset]
    add x12, x12, x7, lsl #2
    ldr x15, [x3, #P34A_RHS]
    ldr x25, [x3, #P34A_G]
    mov x16, #40
    madd x25, x7, x16, x25
    ldp w8, w9, [x12]
    ldp w10, w11, [x12, #8]
    madd x8, x8, x16, x15
    madd x9, x9, x16, x15
    madd x10, x10, x16, x15
    madd x11, x11, x16, x15
    ld1d {z0.d}, p0/z, [x8]
    ld1d {z1.d}, p0/z, [x9]
    ld1d {z2.d}, p0/z, [x10]
    ld1d {z3.d}, p0/z, [x11]
.endm

.macro P9_WRITE_G col, a, b, c, d
    mov w12, #\col
    mov z0.d, p0/m, \a\()v.d[w12, 0]
    mov z1.d, p0/m, \b\()v.d[w12, 0]
    mov z2.d, p0/m, \c\()v.d[w12, 0]
    mov z3.d, p0/m, \d\()v.d[w12, 0]
    st1d {z0.d}, p0, [x25]
    st1d {z1.d}, p0, [x25, x19, lsl #3]
    st1d {z2.d}, p0, [x25, x20, lsl #3]
    st1d {z3.d}, p0, [x25, x21, lsl #3]
.endm

// 9B2a: once the final matrix outer product is done, consume the
// first Dinv column and reuse its registers for RHS across checked stores.
.macro P9_G_STEP k, bank, a, b, c, d
    .if \k == 0
    mov z4.d, z0.d
    mov z5.d, z1.d
    mov z6.d, z2.d
    mov z7.d, z3.d
    .else
    dup z4.d, z8.d[\k]
    dup z5.d, z9.d[\k]
    dup z6.d, z10.d[\k]
    dup z7.d, z11.d[\k]
    .endif
    .if \bank == 0
    fmopa za4.d, p0/m, p1/m, \a\().d, z4.d
    fmopa za5.d, p0/m, p1/m, \b\().d, z5.d
    fmopa za6.d, p0/m, p1/m, \c\().d, z6.d
    fmopa za7.d, p0/m, p1/m, \d\().d, z7.d
    .else
    fmopa za0.d, p0/m, p1/m, \a\().d, z4.d
    fmopa za1.d, p0/m, p1/m, \b\().d, z5.d
    fmopa za2.d, p0/m, p1/m, \c\().d, z6.d
    fmopa za3.d, p0/m, p1/m, \d\().d, z7.d
    .endif
    .if \k == 0
    mov z8.d, z0.d
    mov z9.d, z1.d
    mov z10.d, z2.d
    mov z11.d, z3.d
    .endif
    P6_EXPORT_COLUMN \bank, \k
.endm

.macro P9_DRAIN_G bank
    .if \bank == 0
    zero {za4.d, za5.d, za6.d, za7.d}
    .else
    zero {za0.d, za1.d, za2.d, za3.d}
    .endif
    P9_G_STEP 0, \bank, z8, z9, z10, z11
    P9_G_STEP 1, \bank, z12, z13, z14, z15
    P9_G_STEP 2, \bank, z16, z17, z18, z19
    P9_G_STEP 3, \bank, z20, z21, z22, z23
    P9_G_STEP 4, \bank, z24, z25, z26, z27
    .if \bank == 0
    P9_WRITE_G 0, za4, za5, za6, za7
    .else
    P9_WRITE_G 0, za0, za1, za2, za3
    .endif
.endm

// 9B2b: read exactly five matrix elements. Splice the next RHS value
// into lane 5, including on padded rows. Only ZA columns 0..4 go to FP32.
.macro P9_SIX_STEP a, b, c, d, idx=, last=0
    P6_LOAD_INV z4, x7,  \idx
    P6_LOAD_INV z5, x8,  \idx
    P6_LOAD_INV z6, x9,  \idx
    P6_LOAD_INV z7, x10, \idx
    splice z4.d, p0, z4.d, z0.d
    splice z5.d, p0, z5.d, z1.d
    splice z6.d, p0, z6.d, z2.d
    splice z7.d, p0, z7.d, z3.d
    fmopa za0.d, p0/m, p4/m, \a\().d, z4.d
    fmopa za1.d, p0/m, p4/m, \b\().d, z5.d
    fmopa za2.d, p0/m, p4/m, \c\().d, z6.d
    fmopa za3.d, p0/m, p4/m, \d\().d, z7.d
    .if !\last
    ext z0.b, z0.b, z0.b, #8
    ext z1.b, z1.b, z1.b, #8
    ext z2.b, z2.b, z2.b, #8
    ext z3.b, z3.b, z3.b, #8
    .endif
.endm

.macro P9_FIRST_SIX side
    // L processing has pushed U's degree. U-only slices use the usual frame.
    P9_LOAD_RHS (64+16*(2-\side))
    P6_EDGE_BEGIN 0, 1
    zero {za0.d, za1.d, za2.d, za3.d}
    P9_SIX_STEP z8, z9, z10, z11
    P9_SIX_STEP z12, z13, z14, z15, x19
    P9_SIX_STEP z16, z17, z18, z19, x20
    P9_SIX_STEP z20, z21, z22, z23, x21
    P9_SIX_STEP z24, z25, z26, z27, x22, 1
    P9_WRITE_G 5, za0, za1, za2, za3
.endm

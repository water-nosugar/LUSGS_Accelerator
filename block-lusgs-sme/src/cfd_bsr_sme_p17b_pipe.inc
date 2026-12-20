// SPDX-License-Identifier: BSD-3-Clause
// Compile-time variants of lean 10066. Inactive for unscaled tables (including
// overflow fallback). No real load crosses a slice or a wavefront boundary.
#if !CFD_P17_LEAN || !P15_SHORT || !CFD_SME_P34_FP32 || P17B_COL < 0 || P17B_COL > 2 || P17B_EDGE < 0 || P17B_EDGE > 2
#error Unexpected Phase 17B configuration
#endif
.set .Lp17_pipe, 0

// Even/odd columns use z12:13 / z14:15 for packed coefficients. Advance
// on load, leaving the five hint addresses identical to the A1 kernel.
.macro P17B_LOAD ptr, lane
    .if (\lane % 2)
        P34_SELL4_LOAD_PAIR \ptr, \lane, z14, z15
    .else
        P34_SELL4_LOAD_PAIR \ptr, \lane, z12, z13
    .endif
    .if !p17_dual
        add \ptr, \ptr, #80
    .elseif \lane == 4
        add \ptr, \ptr, #400
    .endif
.endm

// The current column is already converted. Interleave the next conversion
// with the four independent ZA accumulations, never reassociating a tile.
.macro P17B_ISSUE a,b,c,d, lane, v0,v1,v2,v3, cur0,cur1,cur2,cur3, lo,hi, n0,n1,n2,n3
    .if \lane
        dup z8.d, \v0\().d[\lane]
        dup z9.d, \v1\().d[\lane]
        dup z10.d, \v2\().d[\lane]
        dup z11.d, \v3\().d[\lane]
    .endif
    .if P17B_COL && (\lane < 4)
        fcvt \n0\().d, p0/m, \lo\().s
        fcvt \n2\().d, p0/m, \hi\().s
    .endif
    .if \lane
        fmops \a\().d, p0/m, p1/m, \cur0\().d, z8.d
        fmops \b\().d, p0/m, p1/m, \cur1\().d, z9.d
    .else
        fmops \a\().d, p0/m, p1/m, \cur0\().d, \v0\().d
        fmops \b\().d, p0/m, p1/m, \cur1\().d, \v1\().d
    .endif
    .if P17B_COL && (\lane < 4)
        fcvtlt \n1\().d, p0/m, \lo\().s
        fcvtlt \n3\().d, p0/m, \hi\().s
    .endif
    .if \lane
        fmops \c\().d, p0/m, p1/m, \cur2\().d, z10.d
        fmops \d\().d, p0/m, p1/m, \cur3\().d, z11.d
    .else
        fmops \c\().d, p0/m, p1/m, \cur2\().d, \v2\().d
        fmops \d\().d, p0/m, p1/m, \cur3\().d, \v3\().d
    .endif
.endm

.macro P17B_PRODUCT a,b,c,d, col,ptr,vec, v0,v1,v2,v3, next=0, n0=z4,n1=z5,n2=z6,n3=z7
#if P17B_COL
    P17B_LOAD \ptr, 0
    P17B_LOAD \ptr, 1
    fcvt z0.d, p0/m, z12.s
    fcvt z2.d, p0/m, z13.s
    fcvtlt z1.d, p0/m, z12.s
    fcvtlt z3.d, p0/m, z13.s
#endif
    .irp lane,0,1,2,3,4
#if P17B_COL
        .if (\lane + P17B_COL <= 4) && (\lane + P17B_COL > 1)
            P17B_LOAD \ptr, (\lane + P17B_COL)
        .endif
        .if (\lane % 2)
            P17B_ISSUE \a,\b,\c,\d,\lane,\v0,\v1,\v2,\v3,z20,z21,z22,z23,z12,z13,z0,z1,z2,z3
        .else
            P17B_ISSUE \a,\b,\c,\d,\lane,\v0,\v1,\v2,\v3,z0,z1,z2,z3,z14,z15,z20,z21,z22,z23
        .endif
#else
        P34_SELL4_COLUMN \ptr, \lane
        P17B_ISSUE \a,\b,\c,\d,\lane,\v0,\v1,\v2,\v3,z0,z1,z2,z3,z14,z15,z20,z21,z22,z23
#endif
        // x12..15 remain live until the four loads. Matrix loads touch
        // only x5, x17 and constant strides. The third edge has next=0.
        .if \next && (\lane == 1)
            P34_SELL4_INDICES \col, \vec
        .endif
        .if \next && (\lane == 2)
#if P17B_EDGE == 2
            P34_SELL4_VECTORS \vec,\n0,\n1,\n2,\n3
#endif
        .endif
    .endr
#if P17B_EDGE == 1
    .if \next
        P34_SELL4_VECTORS \vec,\n0,\n1,\n2,\n3
    .endif
#endif
.endm

.macro P17B_THREE a,b,c,d, col,ptr,vec
    P34_SELL4_NEIGHBORS \col,\vec,z4,z5,z6,z7
    P17B_PRODUCT \a,\b,\c,\d,\col,\ptr,\vec,z4,z5,z6,z7,1,z16,z17,z18,z19
    P17B_PRODUCT \a,\b,\c,\d,\col,\ptr,\vec,z16,z17,z18,z19,1,z4,z5,z6,z7
    P17B_PRODUCT \a,\b,\c,\d,\col,\ptr,\vec,z4,z5,z6,z7
.endm

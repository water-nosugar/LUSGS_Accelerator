// x28 = L/U level args. z28..31 track conversion overflow across all
// levels. Use the inverse columns still in z8..27 after draining L/U.
.macro P8_RHS_STEP lane, a, b, c, d
    dup z0.d, z4.d[\lane]
    dup z1.d, z5.d[\lane]
    dup z2.d, z6.d[\lane]
    dup z3.d, z7.d[\lane]
    fmopa za0.d, p0/m, p1/m, \a\().d, z0.d
    fmopa za1.d, p0/m, p1/m, \b\().d, z1.d
    fmopa za2.d, p0/m, p1/m, \c\().d, z2.d
    fmopa za3.d, p0/m, p1/m, \d\().d, z3.d
.endm

.macro P8_FORWARD_SLICE direct
    .if p9_c1
    sub w7, w24, #4
    .else
    ldur w7, [x24, #-4]
    .endif
    ldp x3, x4, [sp, #64]
    add x4, x4, x7, lsl #2
    ldr x5, [x3, #P34A_RHS]
    ldr x26, [x3, #P34A_Y]
    mov x6, #40
    ldp w8, w9, [x4]
    ldp w10, w11, [x4, #8]
    madd x8, x8, x6, x5
    madd x9, x9, x6, x5
    madd x10, x10, x6, x5
    madd x11, x11, x6, x5
    ld1d {z4.d}, p0/z, [x8]
    ld1d {z5.d}, p0/z, [x9]
    ld1d {z6.d}, p0/z, [x10]
    ld1d {z7.d}, p0/z, [x11]
    zero {za0.d, za1.d, za2.d, za3.d}
    fmopa za0.d, p0/m, p1/m, z8.d, z4.d
    fmopa za1.d, p0/m, p1/m, z9.d, z5.d
    fmopa za2.d, p0/m, p1/m, z10.d, z6.d
    fmopa za3.d, p0/m, p1/m, z11.d, z7.d
    P8_RHS_STEP 1, z12, z13, z14, z15
    P8_RHS_STEP 2, z16, z17, z18, z19
    P8_RHS_STEP 3, z20, z21, z22, z23
    P8_RHS_STEP 4, z24, z25, z26, z27
    .if \direct == 2
    ldr x8, [x3, #P34A_G]
    P8_SAVE_G4 x8, x7, za0, za1, za2, za3
#if P22_STREAM
    .if p15_t8
    P22_FINISH
    .endif
#endif
    .elseif \direct == 1
    // Accumulate the lower product independently while g is pending.
    zero {za4.d, za5.d, za6.d, za7.d}
    ldur w16, [x1, #-4]
    ldp x4, x5, [sp, #48]
    P34_SELL4_SLICE_B1 za4, za5, za6, za7, w16, x4, x5, x26
    str x4, [sp, #48]
    ldr x8, [x3, #P34A_G]
    P8_SAVE_G4 x8, x7, za0, za1, za2, za3
    mov z4.d, p0/m, za4v.d[w12, 0]
    mov z5.d, p0/m, za5v.d[w12, 0]
    mov z6.d, p0/m, za6v.d[w12, 0]
    mov z7.d, p0/m, za7v.d[w12, 0]
    add x15, x26, x7, lsl #6
    fadd z0.d, p0/m, z0.d, z4.d
    fadd z1.d, p0/m, z1.d, z5.d
    fadd z2.d, p0/m, z2.d, z6.d
    fadd z3.d, p0/m, z3.d, z7.d
    st1d {z0.d}, p0, [x15]; add x15, x15, #64
    st1d {z1.d}, p0, [x15]; add x15, x15, #64
    st1d {z2.d}, p0, [x15]; add x15, x15, #64
    st1d {z3.d}, p0, [x15]
    .else
    ldur w16, [x1, #-4]
    ldp x4, x5, [sp, #48]
    P34_SELL4_SLICE_B1 za0, za1, za2, za3, w16, x4, x5, x26
    str x4, [sp, #48]
    // Ascending cell order: 64*(c+4) <= 200*(c+4). Only dead Dinv
    // bytes are overwritten. Slot arrays in the RHS arena stay intact.
    lsl x7, x7, #6
    P34_FWD_STORE4 za0, za1, za2, za3, x7
    .endif
.endm

// Finish the 0..3 leftover cells before advancing the wavefront, including
// levels without any full slices. Tail matrices were packed in the index pass.
.macro P8_FORWARD_TAIL direct
    ldp x3, x4, [sp, #64]
    ldr x5, [x3, #P34A_LEVEL_PTR]
    ldr x6, [sp, #32]
    add x5, x5, x6, lsl #2
    ldp w0, w1, [x5]
    sub w0, w1, w0
    and w0, w0, #3
    cbz w0, .Lp8_tail_done\@
    sub w0, w1, w0
    ldr x2, [sp, #80]
    ldr x5, [x3, #P34A_RHS]
    ldr x6, [x3, #P34A_DINV]
    ldr x26, [x3, #P34A_Y]
    ldr x25, [x3, #P34A_L_TAIL_ROW]
    ldr x27, [x3, #P34A_L_TAIL_COL]
    ldr x24, [x3, #P34A_L_TAIL_BLK]
.Lp8_tail\@:
    ldr w7, [x4, x0, lsl #2]
    mov x8, #40
    madd x7, x7, x8, x5
    ld1d {z4.d}, p0/z, [x7]
    madd x8, x0, x23, x6
    zero {za0.d}
    .if \direct == 3
    mov w12, wzr
    mov za0v.d[w12, 0], p0/m, z4.d
    .else
    P34_DINV1_FMOPA za0
    .endif
    .if (\direct == 1) || (\direct == 2)
    ldr x8, [x3, #P34A_G]
    P8_SAVE_G1 x8, x0
    .endif
    .if \direct != 2
    ldr w8, [x25, x2, lsl #2]
    add x2, x2, #1
    ldr w9, [x25, x2, lsl #2]
    P34_CSR_DRAIN_B1 za0, x8, x9, x27, x24, x26
    mov w12, wzr
    .if \direct == 3
    mov z4.d, p0/m, za0v.d[w12, 0]
    zero {za0.d}
    madd x8, x0, x23, x6
    P34_DINV1_FMOPA za0
    .endif
    mov z0.d, p0/m, za0v.d[w12, 0]
    add x16, x26, x0, lsl #6
    st1d {z0.d}, p0, [x16]
    .endif
    add x0, x0, #1
    cmp x0, x1
    b.lo .Lp8_tail\@
    str x2, [sp, #80]
    adrp x17, .Lp6_zero_block
    add x17, x17, :lo12:.Lp6_zero_block
.Lp8_tail_done\@:
.endm

// 8C: four row-major FP64 blocks -> five interleaved FP32 columns.
// The same exponent reduction covers every stored word, including padding.
.macro P8_TRANSPOSE a, b, c, d, drain
    P6_DECODE_4_SLOTS
    sub x0, x0, #1
    mov x14, x0
    P6_PREFETCH_NEXT_EDGE
    .irp row,0,1,2,3,4
        mov w12, #\row
        ld1d {z8.d}, p0/z, [x7]
        ld1d {z9.d}, p0/z, [x8]
        ld1d {z10.d}, p0/z, [x9]
        ld1d {z11.d}, p0/z, [x10]
        .if \drain == 0
            mov z0.d, p0/m, za0v.d[w12, 0]
            mov z1.d, p0/m, za1v.d[w12, 0]
            mov z2.d, p0/m, za2v.d[w12, 0]
            mov z3.d, p0/m, za3v.d[w12, 0]
        .elseif \drain == 4
            mov z0.d, p0/m, za4v.d[w12, 0]
            mov z1.d, p0/m, za5v.d[w12, 0]
            mov z2.d, p0/m, za6v.d[w12, 0]
            mov z3.d, p0/m, za7v.d[w12, 0]
        .endif
        mov \a\()h.d[w12, 0], p0/m, z8.d
        mov \b\()h.d[w12, 0], p0/m, z9.d
        mov \c\()h.d[w12, 0], p0/m, z10.d
        mov \d\()h.d[w12, 0], p0/m, z11.d
        .if \row < 4
            add x7, x7, #40
            add x8, x8, #40
            add x9, x9, #40
            add x10, x10, #40
        .endif
        .if \drain >= 0
            P6_STORE_F32_CHECKED
        .endif
    .endr
.endm
.global sme_p8_pack_raw
.type sme_p8_pack_raw,%function
sme_p8_pack_raw:
    P6_PREP_SAVE
    mov x4, x1
    mov x5, x2
    mov x6, x3
    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x23, #200
    adrp x17, .Lp6_zero_block
    add x17, x17, :lo12:.Lp6_zero_block
    dup z28.d, #0
    dup z29.d, #0
    dup z30.d, #0
    dup z31.d, #0
    cbz x0, .Lp8_pack_done
    P8_TRANSPOSE za0, za1, za2, za3, -1
.Lp8_pack:
    cbz x0, .Lp8_drain03
    P8_TRANSPOSE za4, za5, za6, za7, 0
    cbz x0, .Lp8_drain47
    P8_TRANSPOSE za0, za1, za2, za3, 4
    b .Lp8_pack
.Lp8_drain47:
    P6_DRAIN_F32_VAL 4
    b .Lp8_pack_done
.Lp8_drain03:
    P6_DRAIN_F32_VAL 0
.Lp8_pack_done:
    P6_PREP_RETURN_FINITE
.size sme_p8_pack_raw, .-sme_p8_pack_raw

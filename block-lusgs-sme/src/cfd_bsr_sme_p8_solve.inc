#include "cfd_bsr_sme_p8_direct.inc"
// P8_PASS uses direct=0 for 8C, 1 for direct SGS and 2 for the
// first forward of 8D-G (g already prepared). All use the same SELL loops.
// Late inverse, K=3. Pass 0 computes Dinv*(rhs-L*y), pass 1 computes
// Dinv*(-L*w) then replaces neg_z by w=neg_z+y. Pass 2 computes
// c=Dinv*(-U*dq), dq=y+c and the P7 solution update. No norm pass.
// direct=3 is the delayed-L recurrence. x28 points to inner_to_orig,
// x25 is the previous u in later forwards. Fetch b in original order.
#if CFD_P15
// One issue per four-cell slice. Speculative PRFM only, never load a
// dependency across a level boundary. x15 dies before the first product.
.macro P15_PREFETCH pass, cell
    .if p15_active
#if P15_VEC
    add x15, x26, \cell, lsl #6
#if CFD_P17
    .if p17_b1 != 3
#endif
    .irp line,0,64,128,192
    prfm pstl1keep, [x15, #(P15_VEC*64+\line)]
    .endr
#if CFD_P17
    .endif
#endif
#endif
#if P15_UT
    .if \pass != 0
#if CFD_P17
    .if p17_b1 >= 2
    .irp line,0,64,128,192
    prfm pldl1keep, [x15, #(P15_UT*64+\line)]
    .endr
    .elseif !p17_b1
#endif
    madd x15, \cell, x29, x25
    .irp line,0,64,128
    prfm pldl1keep, [x15, #(P15_UT*40+\line)]
    .endr
#if CFD_P17
    .endif
#endif
    .endif
    .if \pass != 2
    mov x15, #40
    madd x15, \cell, x15, x28
    .irp line,0,64,128
    prfm pldl1keep, [x15, #(P15_UT*40+\line)]
    .endr
    .endif
#endif
    .endif
.endm
#endif
.macro P8_MVM4 pass, cell, a, b, c, d, direct, loaded=0
#if CFD_P15
    P15_PREFETCH \pass, \cell
#endif
    .if (\pass == 0) || (\direct == 3)
        mov w12, wzr
        .if \direct == 3
        add x15, x28, \cell, lsl #2
        ldp w8, w9, [x15]
        ldp w10, w11, [x15, #8]
        ldr x15, [sp, #96]
        ldr x15, [x15, #P34A_RHS]
        mov x16, #40
        madd x8, x8, x16, x15
        madd x9, x9, x16, x15
        madd x10, x10, x16, x15
        madd x11, x11, x16, x15
        ld1d {z4.d}, p0/z, [x8]
        ld1d {z5.d}, p0/z, [x9]
        ld1d {z6.d}, p0/z, [x10]
        ld1d {z7.d}, p0/z, [x11]
        .elseif \direct == 2
        mov x15, #40
        madd x15, \cell, x15, x28
        ld1d {z4.d}, p0/z, [x15]
        ld1d {z5.d}, p0/z, [x15, x19, lsl #3]
        ld1d {z6.d}, p0/z, [x15, x20, lsl #3]
        ld1d {z7.d}, p0/z, [x15, x21, lsl #3]
        .else
        add x15, x25, \cell, lsl #6
        ld1d {z4.d}, p0/z, [x15]; add x15, x15, #64
        ld1d {z5.d}, p0/z, [x15]; add x15, x15, #64
        ld1d {z6.d}, p0/z, [x15]; add x15, x15, #64
        ld1d {z7.d}, p0/z, [x15]
        .endif
        .if \direct == 1
        madd x8, \cell, x23, x6
        add x9, x8, #200
        add x10, x8, #400
        add x11, x8, #600
        P34_DINV4_FMOPA \a, \b, \c, \d
        P8_SAVE_G4 x28, \cell, \a, \b, \c, \d
        .else
        mov \a\()v.d[w12, 0], p0/m, z4.d
        mov \b\()v.d[w12, 0], p0/m, z5.d
        mov \c\()v.d[w12, 0], p0/m, z6.d
        mov \d\()v.d[w12, 0], p0/m, z7.d
        .endif
    .endif
    ldr w16, [x3], #4
    .if \loaded
        P34_SELL4_PRODUCT \a, \b, \c, \d, x5, z16, z17, z18, z19
        P34_SELL4_STEP_B1 \a, \b, \c, \d, x4, x5, x26
        P34_SELL4_STEP_B1 \a, \b, \c, \d, x4, x5, x26
    .elseif (\pass == 1) && !\direct
        P34_SELL4_SLICE_B1 \a, \b, \c, \d, w16, x4, x5, x25
    .else
        P34_SELL4_SLICE_B1 \a, \b, \c, \d, w16, x4, x5, x26
    .endif
.endm

#if CFD_P10_PROBE
#include "cfd_bsr_sme_p10_inv.inc"
#endif
.macro P8_INV4 cell, a, b, c, d
#if CFD_P10_PROBE
    mov x8, #P10_R_BYTES
    madd x8, \cell, x8, x6
    add x9, x8, #P10_R_BYTES
    add x10, x9, #P10_R_BYTES
    add x11, x10, #P10_R_BYTES
#else
    madd x8, \cell, x23, x6
    add x9, x8, #200
    add x10, x8, #400
    add x11, x8, #600
#endif
    mov w12, wzr
    mov z4.d, p0/m, \a\()v.d[w12, 0]
    mov z5.d, p0/m, \b\()v.d[w12, 0]
    mov z6.d, p0/m, \c\()v.d[w12, 0]
    mov z7.d, p0/m, \d\()v.d[w12, 0]
    zero {\a\().d, \b\().d, \c\().d, \d\().d}
#if CFD_P10_PROBE
    P10_R_MUL \a, \b, \c, \d
#else
    P34_DINV4_FMOPA \a, \b, \c, \d
#endif
.endm

.macro P8_STORE4 pass, cell, a, b, c, d, direct, publish=0
    lsl x7, \cell, #6
    .if \pass == 0
        P34_FWD_STORE4 \a, \b, \c, \d, x7
    .elseif \direct == 3
        P8D_COMBINE4 2, \cell, \a, \b, \c, \d
    .elseif \direct
        P8D_COMBINE4 \pass, \cell, \a, \b, \c, \d, \publish
    .elseif \pass == 1
        P7_FWD_STORE4 \a, \b, \c, \d, \cell
    .else
        P34_BWD_STORE4 \a, \b, \c, \d, x7, 1
    .endif
.endm

// The FP32 direct-G path needs neither a 200-byte block stride nor a
// diagonal solve. Use x23 as the per-pass hint cursor in these clones.
.macro P12_HINT enabled
    .if \enabled
    ldp w8, w9, [x23], #8
    .if \enabled == 3
    ldr w10, [x23], #4
    .endif
#if P15_NO_BRANCH
    .if p15_active
    // A missing hint has offset zero, inside the same vector.
    prfm pldl1keep, [x26, x8]
    prfm pldl1keep, [x26, x9]
    prfm pldl1keep, [x26, x10]
    .else
#endif
    cbz w8, .Lnohint\@
    prfm pldl1keep, [x26, x8]
    cbz w9, .Lnohint\@
    prfm pldl1keep, [x26, x9]
    .if \enabled == 3
    cbz w10, .Lnohint\@
    prfm pldl1keep, [x26, x10]
    .endif
.Lnohint\@:
#if P15_NO_BRANCH
    .endif
#endif
    .endif
.endm

.macro P8_PASS entry, pass, direct=0, publish=0, hints=0, early=0, pipeline=0
#if CFD_P15
    .set p15_active, p13_pair && (\pipeline == 1) && (\hints != 1) && ((\pass == 0) || p13_pack)
#endif
.p2align 4
\entry:
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    str x0, [sp, #96]
    ldr x10, [x0, #P34A_LEVELS]
    str x10, [sp, #104]
    str w1, [sp, #112]
    str xzr, [sp, #120]
    ldr x2, [x0, #P34A_LEVEL_PTR]
    ldr x6, [x0, #P34A_DINV]
    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    .if \hints
    .if \pass == 2
        ldr x23, [x0, #P34A_U_HINTS]
    .else
        ldr x23, [x0, #P34A_L_HINTS]
    .endif
    .else
    mov x23, #200
    .endif
    .if \publish
    ldr x6, [x0, #P34A_OUTPUT_ORDER]
    ldr x28, [x0, #P34A_OUTPUT]
    mov x29, #40
    .else
    .if p13_pack
    mov x29, #40
    .else
    mov x29, #64
    .endif
    .endif
    .if \pass == 2
        add x2, x2, x10, lsl #2
        ldr x3, [x0, #P34A_U_SLICE_DEG]
        ldr x4, [x0, #P34A_U_SLICE_COL]
        ldr x5, [x0, #P34A_U_SLICE_BLK]
        ldr x25, [x0, #P34A_Y]
        ldr x26, [x0, #P34A_DQ]
        ldr x27, [x0, #P34A_NEG_Z]
        .if \direct
        // The first t equals h. Later t lives in the u/t vector.
        tst w1, #(1 << P34_BWD_SET_X_BIT)
        csel x25, x26, x27, ne
        .if p13_pack
        mov x8, #64
        csel x29, x8, x29, ne
        .endif
        .else
        ldr x28, [x0, #P34A_X]
        .endif
        tst w1, #2
        csel x27, xzr, x27, ne
    .else
        ldr x3, [x0, #P34A_L_SLICE_DEG]
        ldr x4, [x0, #P34A_L_SLICE_COL]
        ldr x5, [x0, #P34A_L_SLICE_BLK]
        ldr x26, [x0, #P34A_Y]
        .if \direct
        ldr x28, [x0, #P34A_G]
        ldr x27, [x0, #P34A_NEG_Z]
        .endif
        .if \pass == 0
            ldr x25, [x0, #P34A_RHS]
        .else
            ldr x25, [x0, #P34A_NEG_Z]
        .endif
    .endif
.Lp8_level\@:
    ldr x10, [sp, #104]
    cbz x10, .Lp8_done\@
    sub x10, x10, #1
    str x10, [sp, #104]
    .if \pass == 2
        ldp w0, w24, [x2, #-4]!
    .else
        ldp w0, w24, [x2], #4
    .endif
#if CFD_P10_TRACE
    .if \direct == 3
    sub x16, x24, x0
    str xzr, [sp, #128]
    cmp x16, #8
    b.hs .Lp8_groups\@
    isb
    mrs x16, cntvct_el0
    str x16, [sp, #128]
    .endif
#endif
.Lp8_groups\@:
    sub x16, x24, x0
    cmp x16, #8
    b.lo .Lp8_four\@
    .if \pipeline == 2
    // Control: split the clear, retain both original stores.
    zero {za0.d, za1.d, za2.d, za3.d}
    .else
    zero {za}
    .endif
    add x1, x0, #4
    P12_HINT \hints
    P8_MVM4 \pass, x0, za0, za1, za2, za3, \direct
.Lp8_second\@:
    .if \pipeline == 2
    zero {za4.d, za5.d, za6.d, za7.d}
    .endif
    P12_HINT \hints
    P8_MVM4 \pass, x1, za4, za5, za6, za7, \direct
    .if !\direct || (\direct == 3)
    P8_INV4 x0, za0, za1, za2, za3
    P8_INV4 x1, za4, za5, za6, za7
    .endif
    P8_STORE4 \pass, x0, za0, za1, za2, za3, \direct, \publish
    .if \pipeline == 1
    // B(x1) stays in ZA4..7 until the next A has consumed its edges.
    // No cursor advances on writeback. Drain before short slices or a new level.
    sub x17, x24, x0
    cmp x17, #16
    b.lo .Lp13_drain\@
    add x0, x0, #8
    zero {za0.d, za1.d, za2.d, za3.d}
    P12_HINT \hints
    P8_MVM4 \pass, x0, za0, za1, za2, za3, \direct
    P8_STORE4 \pass, x1, za4, za5, za6, za7, \direct, \publish
    add x1, x1, #8
    zero {za4.d, za5.d, za6.d, za7.d}
    b .Lp8_second\@
.Lp13_drain\@:
    .endif
    .if \early
    // Never load across a level boundary. The next group is independent
    // and the second store uses only z0..z11. Consume these columns once.
    sub x17, x24, x0
    cmp x17, #16
    b.lo .Lp8_noearly\@
    ldr w17, [x3]
    cmp w17, #3
    b.ne .Lp8_noearly\@
    P34_SELL4_NEIGHBORS x4, x26, z16, z17, z18, z19
    P8_STORE4 \pass, x1, za4, za5, za6, za7, \direct, \publish
    add x0, x0, #8
    add x1, x0, #4
    zero {za}
    P12_HINT \hints
    P8_MVM4 \pass, x0, za0, za1, za2, za3, \direct, 1
    b .Lp8_second\@
.Lp8_noearly\@:
    .endif
    P8_STORE4 \pass, x1, za4, za5, za6, za7, \direct, \publish
    add x0, x0, #8
    b .Lp8_groups\@
.Lp8_four\@:
    cmp x16, #4
    b.lo .Lp8_check_tail\@
    zero {za0.d, za1.d, za2.d, za3.d}
    P12_HINT \hints
    P8_MVM4 \pass, x0, za0, za1, za2, za3, \direct
    .if !\direct || (\direct == 3)
    P8_INV4 x0, za0, za1, za2, za3
    .endif
    P8_STORE4 \pass, x0, za0, za1, za2, za3, \direct, \publish
    add x0, x0, #4
.Lp8_check_tail\@:
    cmp x0, x24
#if CFD_P10_TRACE
    b.hs .Lp8_finish_level\@
#else
    b.hs .Lp8_level\@
#endif
    ldr x13, [sp, #96]
    .if \pass == 2
        ldr x1, [x13, #P34A_U_TAIL_ROW]
        ldr x10, [x13, #P34A_U_TAIL_COL]
        ldr x11, [x13, #P34A_U_TAIL_BLK]
    .else
        ldr x1, [x13, #P34A_L_TAIL_ROW]
        ldr x10, [x13, #P34A_L_TAIL_COL]
        ldr x11, [x13, #P34A_L_TAIL_BLK]
    .endif
    ldr x30, [sp, #120]
.Lp8_cell\@:
    lsl x7, x0, #6
    zero {za0.d}
    .if (\pass == 0) || (\direct == 3)
        .if \direct == 3
        ldr w8, [x28, x0, lsl #2]
        ldr x15, [sp, #96]
        ldr x15, [x15, #P34A_RHS]
        mov x16, #40
        madd x15, x8, x16, x15
        .elseif \direct == 2
        mov x15, #40
        madd x15, x0, x15, x28
        .else
        add x15, x25, x7
        .endif
        ld1d {z4.d}, p0/z, [x15]
        mov w12, wzr
        .if \direct == 1
        madd x8, x0, x23, x6
        P34_DINV1_FMOPA za0
        P8_SAVE_G1 x28, x0
        .else
        mov za0v.d[w12, 0], p0/m, z4.d
        .endif
    .endif
    ldr w8, [x1, x30, lsl #2]
    add x30, x30, #1
    ldr w9, [x1, x30, lsl #2]
    .if (\pass == 1) && !\direct
        P34_CSR_DRAIN_B1 za0, x8, x9, x10, x11, x25
    .else
        P34_CSR_DRAIN_B1 za0, x8, x9, x10, x11, x26
    .endif
    .if !\direct || (\direct == 3)
    madd x8, x0, x23, x6
    mov w12, wzr
    mov z4.d, p0/m, za0v.d[w12, 0]
    zero {za0.d}
#if CFD_P10_PROBE
    mov x8, #P10_R_BYTES
    madd x8, x0, x8, x6
    P10_R_MUL za0
#else
    P34_DINV1_FMOPA za0
#endif
    .endif
    .if \pass == 0
        // CSR drain uses x12 for the last block address.
        mov w12, wzr
        mov z4.d, p0/m, za0v.d[w12, 0]
        add x15, x26, x7
        st1d {z4.d}, p0, [x15]
    .elseif \direct == 3
        P8D_COMBINE1 2
    .elseif \direct
        P8D_COMBINE1 \pass, \publish
    .elseif \pass == 1
        P7_FWD_STORE1 za0, x0
    .else
        P34_BWD_STORE1 za0, x7, 1
    .endif
    add x0, x0, #1
    cmp x0, x24
    b.lo .Lp8_cell\@
    str x30, [sp, #120]
.Lp8_finish_level\@:
#if CFD_P10_TRACE
    .if \direct == 3
    ldr x16, [sp, #128]
    cbz x16, .Lp8_level\@
    isb
    mrs x15, cntvct_el0
    sub x15, x15, x16
    ldr x16, [sp, #96]
    ldp x7, x8, [x16, #408]
    add x7, x7, x15
    add x8, x8, #1
    stp x7, x8, [x16, #408]
    .endif
#endif
    b .Lp8_level\@
.Lp8_done\@:
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret
.endm

#if CFD_P13
// Specialize once per half-sweep. No layout branch inside a SELL slice.
.macro P13_VARIANT label, pass, direct, publish, pair, pipeline
\label:
    cbnz x12, .Lwithhint\@
    .set p13_pair, \pair
    P8_PASS .Lplain\@, \pass, \direct, \publish, 0, 0, \pipeline
    P8_PASS .Lwithhint\@, \pass, \direct, \publish, 1, 0, \pipeline
    .set p13_pair, 0
.endm
#endif

.macro P12_DIRECT_PASS entry, pass, direct, publish=0
#if CFD_P12_CD
\entry:
    .if \pass == 2
    ldr x12, [x0, #P34A_U_HINTS]
    .else
    ldr x12, [x0, #P34A_L_HINTS]
    .endif
#if CFD_P13
    ldr x11, [x0, #P34A_FIXED_FLAGS]
#if CFD_P17
    tbz x11, #P17_ACTIVE_BIT, .Lp17_skip\@
    .if \pass == 0
    b .Lp17_f1
    .elseif \pass == 1
    b .Lp17_f23
    .elseif \publish
    b .Lp17_publish
    .else
    b .Lp17_back
    .endif
.Lp17_skip\@:
#endif
#if CFD_P13_BCD
    .if \pass != 0
    tbnz x11, #P13_PACK_BIT, .Lp13_pack\@
    .endif
    tst x11, #(1 << P13_THREE_BIT)
    b.ne .Lp13_three\@
    b .Lp13_default\@
    .set p13_pair, 1
    .if \pass != 0
.Lp13_pack\@:
    .set p13_pack, 1
    tst x11, #(1 << P13_THREE_BIT)
    b.ne .Lp13_pack3\@
    cbnz x12, .Lp13_pack2\@
    P8_PASS .Lp13_pack0\@, \pass, \direct, \publish, 0, 0, 1
    P8_PASS .Lp13_pack2\@, \pass, \direct, \publish, 1, 0, 1
    P8_PASS .Lp13_pack3\@, \pass, \direct, \publish, 3, 0, 1
    .set p13_pack, 0
    .endif
    P8_PASS .Lp13_three\@, \pass, \direct, \publish, 3, 0, 1
    .set p13_pair, 0
#if CFD_P15
    .set p15_active, 0
#endif
.Lp13_default\@:
#endif
    tst x11, #(1 << P13_PAIR_BIT)
    b.ne .Lp13_paired\@
    tst x11, #(1 << P13_ROLL_BIT)
    b.ne .Lp13_roll\@
    tst x11, #(1 << P13_CLEAR_BIT)
    b.ne .Lp13_clear\@
    b .Lp13_orig\@
.Lp13_paired\@:
    tst x11, #(1 << P13_ROLL_BIT)
    b.ne .Lp13_both\@
    tst x11, #(1 << P13_CLEAR_BIT)
    b.ne .Lp13_control\@
    P13_VARIANT .Lp13_pair\@, \pass, \direct, \publish, 1, 0
    P13_VARIANT .Lp13_roll\@, \pass, \direct, \publish, 0, 1
    P13_VARIANT .Lp13_both\@, \pass, \direct, \publish, 1, 1
    P13_VARIANT .Lp13_clear\@, \pass, \direct, \publish, 0, 2
    P13_VARIANT .Lp13_control\@, \pass, \direct, \publish, 1, 2
.Lp13_orig\@:
#endif
#if CFD_P12_LOAD
    ldr x11, [x0, #P34A_FIXED_FLAGS]
    tbz w11, #P12_EARLY_NEIGHBORS_BIT, .Lp12_normal\@
    cbnz x12, .Lp12_early_hint\@
    b .Lp12_early\@
.Lp12_normal\@:
#endif
    cbnz x12, .Lp12_hint\@
    P8_PASS .Lp12_plain\@, \pass, \direct, \publish
    P8_PASS .Lp12_hint\@, \pass, \direct, \publish, 1
#if CFD_P12_LOAD
    P8_PASS .Lp12_early\@, \pass, \direct, \publish, 0, 1
    P8_PASS .Lp12_early_hint\@, \pass, \direct, \publish, 1, 1
#endif
#else
    P8_PASS \entry, \pass, \direct, \publish
#endif
.endm

P8_PASS .Lp8_first, 0
P8_PASS .Lp8_next, 1
P8_PASS .Lp8_back, 2

#if CFD_P10D
#include "cfd_bsr_sme_p10d_solve.inc"
P10D_PASS .Lp8d_first_g, 0, 2
P8_PASS .Lp8d_first, 0, 1
P10D_PASS .Lp8d_next, 1, 1
P10D_PASS .Lp8d_back, 2, 1
#else
P12_DIRECT_PASS .Lp8d_first_g, 0, 2
P8_PASS .Lp8d_first, 0, 1
#if CFD_P10 >= 5
P8_PASS .Lp10_first, 0, 3
P8_PASS .Lp8d_next, 1, 3
#else
P12_DIRECT_PASS .Lp8d_next, 1, 1
#endif
#if CFD_P12
.Lp8d_back:
    tbz w1, #1, .Lp8d_regular
    ldr x12, [x0, #P34A_OUTPUT]
    cbnz x12, .Lp8d_publish
    b .Lp8d_regular
P12_DIRECT_PASS .Lp8d_regular, 2, 1
P12_DIRECT_PASS .Lp8d_publish, 2, 1, 1
#else
P8_PASS .Lp8d_back, 2, 1
#endif
#endif

#if CFD_P13_BCD
// AAPCS entry for a whole number of forward levels. All row IDs stay global.
.global sme_p13_window_f1
.type sme_p13_window_f1,%function
sme_p13_window_f1:
    stp x29, x30, [sp, #-80]!
    stp d8, d9, [sp, #16]
    stp d10, d11, [sp, #32]
    stp d12, d13, [sp, #48]
    stp d14, d15, [sp, #64]
    smstart
    ptrue p0.d, vl5
    ptrue p1.d, vl1
    mov w1, wzr
    bl .Lp8d_first_g
    smstop
    ldp d8, d9, [sp, #16]
    ldp d10, d11, [sp, #32]
    ldp d12, d13, [sp, #48]
    ldp d14, d15, [sp, #64]
    ldp x29, x30, [sp], #80
    ret
.size sme_p13_window_f1, .-sme_p13_window_f1
#endif

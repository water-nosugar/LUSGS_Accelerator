// SPDX-License-Identifier: BSD-3-Clause
// Phase 2 residual and persistent streaming-domain driver.

.macro P2_RES_SEED tile
    ld1d {z0.d}, p0/z, [x16]
    mov \tile\()v.d[w12, 0], p0/m, z0.d
    add x16, x16, x25
.endm

.macro P2_DIAG_COLUMN tile, rhs, pointer, lane
    ld1d {z0.d}, p0/z, [\pointer]
    .if \lane == 0
        fmops \tile\().d, p0/m, p1/m, z0.d, \rhs\().d
    .else
        dup z1.d, \rhs\().d[\lane]
        fmops \tile\().d, p0/m, p1/m, z0.d, z1.d
    .endif
    add \pointer, \pointer, #40
.endm

.macro P2_RES_GROUP a, b=, c=, d=
    mov w12, wzr
    mov x16, x28
    P2_RES_SEED \a
    .ifnb \b
        P2_RES_SEED \b
        P2_RES_SEED \c
        P2_RES_SEED \d
    .endif
    cbz x6, .Lp2_sparse\@
    ld1d {z4.d}, p0/z, [x26]
    mov x8, x29
    .ifnb \b
        mov x16, #P2_STRIDE_LANES
        ld1d {z5.d}, p0/z, [x26, x16, lsl #3]
        mov x16, #(2*P2_STRIDE_LANES)
        ld1d {z6.d}, p0/z, [x26, x16, lsl #3]
        mov x16, #(3*P2_STRIDE_LANES)
        ld1d {z7.d}, p0/z, [x26, x16, lsl #3]
        add x9, x29, #200
        add x10, x29, #400
        add x11, x29, #600
    .endif
    .irp lane,0,1,2,3,4
        P2_DIAG_COLUMN \a, z4, x8, \lane
        .ifnb \b
            P2_DIAG_COLUMN \b, z5, x9, \lane
            P2_DIAG_COLUMN \c, z6, x10, \lane
            P2_DIAG_COLUMN \d, z7, x11, \lane
        .endif
    .endr
.Lp2_sparse\@:
    add x19, x1, x24, lsl #2
    ldp w8, w9, [x19]
    .ifnb \b
        ldp w10, w11, [x19, #8]
        ldr w30, [x19, #16]
        sub x12, x9, x8
        sub x13, x10, x9
        sub x14, x11, x10
        sub x15, x30, x11
        cmp x13, x12
        csel x12, x13, x12, lo
        cmp x14, x12
        csel x12, x14, x12, lo
        cmp x15, x12
        csel x30, x15, x12, lo
        cbz x30, .Lp2_drain\@
.Lp2_lock\@:
        SME_MVM4_STEP \a, \b, \c, \d, x2, x3, x4
        subs x30, x30, #1
        b.ne .Lp2_lock\@
.Lp2_drain\@:
        ldr w30, [x19, #4]
        SME_DRAIN_EDGES \a, x8, x30, x2, x3, x4
        ldr w30, [x19, #8]
        SME_DRAIN_EDGES \b, x9, x30, x2, x3, x4
        ldr w30, [x19, #12]
        SME_DRAIN_EDGES \c, x10, x30, x2, x3, x4
        ldr w30, [x19, #16]
        SME_DRAIN_EDGES \d, x11, x30, x2, x3, x4
        add x24, x24, #4
        add x28, x28, x25, lsl #2
        add x26, x26, #(4*P2_STRIDE)
        add x29, x29, #800
    .else
        SME_DRAIN_EDGES \a, x8, x9, x2, x3, x4
        add x24, x24, #1
        add x28, x28, x25
        add x26, x26, #P2_STRIDE
        add x29, x29, #200
    .endif
.endm

.macro P2_RES_ACCUMULATE z
    fabs z4.d, p0/m, \z\().d
    fmax z24.d, p0/m, z24.d, z4.d
    fmla z25.d, p0/m, \z\().d, \z\().d
.endm

.macro P2_RES_STORE a, b=, c=, d=
    mov w12, wzr
    mov z0.d, p0/m, \a\()v.d[w12, 0]
    .ifnb \b
        mov z1.d, p0/m, \b\()v.d[w12, 0]
        mov z2.d, p0/m, \c\()v.d[w12, 0]
        mov z3.d, p0/m, \d\()v.d[w12, 0]
    .endif
    st1d {z0.d}, p0, [x27]
    add x27, x27, x25
    .ifnb \b
        st1d {z1.d}, p0, [x27]
        add x27, x27, x25
        st1d {z2.d}, p0, [x27]
        add x27, x27, x25
        st1d {z3.d}, p0, [x27]
        add x27, x27, x25
    .endif
    cbnz x6, .Lp2_no_norm\@
    P2_RES_ACCUMULATE z0
    .ifnb \b
        P2_RES_ACCUMULATE z1
        P2_RES_ACCUMULATE z2
        P2_RES_ACCUMULATE z3
    .endif
.Lp2_no_norm\@:
.endm

.macro P2_SAVE_FP
    stp d8, d9, [sp, #-64]!
    stp d10, d11, [sp, #16]
    stp d12, d13, [sp, #32]
    stp d14, d15, [sp, #48]
.endm

.macro P2_RESTORE_FP
    ldp d10, d11, [sp, #16]
    ldp d12, d13, [sp, #32]
    ldp d14, d15, [sp, #48]
    ldp d8, d9, [sp], #64
.endm

// n, row, col, blocks, x, r, rhs, D (D+L); rhs=NULL and x7=norm
// destination for U. This entry wraps one residual pass for the pp8 control.
#if CFD_SME_PHASE2 == 1
.global sme_phase2_residual_pass
.type sme_phase2_residual_pass,%function
sme_phase2_residual_pass:
    stp x29, x30, [sp, #-16]!
    P2_SAVE_FP
    smstart
    bl .Lp2_res_streaming
    smstop
    P2_RESTORE_FP
    ldp x29, x30, [sp], #16
    ret
.size sme_phase2_residual_pass, .-sme_phase2_residual_pass
#endif

.Lp2_res_streaming:
    sub sp, sp, #288
    stp x19, x20, [sp]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
#if CFD_SME_PHASE2 >= 4
    ldr w16, [x1, x0, lsl #2]
    str x16, [sp, #272]
#endif
    ptrue p0.d, vl5
    ptrue p1.d, vl1
    mov x23, #200
    mov x24, #0
    mov x25, #P2_STRIDE
    mov x26, x4
    mov x27, x5
    mov x28, x6
    mov x29, x7
    cbnz x6, .Lp2_group_enter
    dup z24.d, #0
    dup z25.d, #0
    mov x25, #-P2_STRIDE
    sub x16, x0, #1
    SME_VECTOR_ADDRESS x27, x5, x16
    mov x28, x27

.Lp2_group_enter:
    cmp x0, #4
    b.lo .Lp2_res_tail
    sub x22, x0, #4
    P2_RES_GROUP za0, za1, za2, za3
.Lp2_res_a_ready:
    cmp x24, x22
    b.hi .Lp2_res_flush_a
    P2_RES_GROUP za4, za5, za6, za7
    P2_RES_STORE za0, za1, za2, za3
    cmp x24, x22
    b.hi .Lp2_res_flush_b
    P2_RES_GROUP za0, za1, za2, za3
    P2_RES_STORE za4, za5, za6, za7
    b .Lp2_res_a_ready
.Lp2_res_flush_a:
    P2_RES_STORE za0, za1, za2, za3
    b .Lp2_res_tail
.Lp2_res_flush_b:
    P2_RES_STORE za4, za5, za6, za7
.Lp2_res_tail:
    cmp x24, x0
    b.hs .Lp2_res_done
    P2_RES_GROUP za0
    P2_RES_STORE za0
    b .Lp2_res_tail
.Lp2_res_done:
    cbnz x6, .Lp2_res_return
    fmaxv d0, p0, z24.d
    faddv d1, p0, z25.d
    stp d0, d1, [x7]
.Lp2_res_return:
    ldp x19, x20, [sp]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    add sp, sp, #288
    ret

#if CFD_SME_PHASE2 >= 2
.macro P2_SWEEP backward
    ldp x2, x0, [x19, #P2_CELLS]
    ldr x1, [x19, #P2_LEVEL_PTR]
    .if \backward
        ldp x3, x4, [x19, #P2_UPPER_ROW]
        ldr x5, [x19, #P2_UPPER]
        ldr x7, [x19, #P2_X]
        ldp x8, x9, [x19, #P2_FORWARD]
    .else
        ldp x3, x4, [x19, #P2_LOWER_ROW]
        ldr x5, [x19, #P2_LOWER]
        mov x7, xzr
        ldr x8, [x19, #P2_RESIDUAL]
        ldr x9, [x19, #P2_FORWARD]
    .endif
    ldr x6, [x19, #P2_INVERSE]
    stp x8, x9, [sp]
    str xzr, [sp, #16]
    mov w8, #\backward
    str w8, [sp, #24]
    bl sme_phase2_pass_streaming
.endm

.macro P2_TICK output
    isb
    mrs \output, cntvct_el0
    isb
.endm

.macro P2_ADD_TICKS offset, start, end
    ldr x16, [x20, #\offset]
    sub x17, \end, \start
    add x16, x16, x17
    str x16, [x20, #\offset]
.endm

// x0=private arguments, x1=zeroed solve report (phase fields in counter ticks).
// This function calls only streaming assembly and returns in normal mode.
.global sme_phase2_solve
.type sme_phase2_solve,%function
sme_phase2_solve:
    stp x29, x30, [sp, #-16]!
    stp x19, x20, [sp, #-16]!
    stp x21, x22, [sp, #-16]!
    stp x23, x24, [sp, #-16]!
    stp x25, x26, [sp, #-16]!
    P2_SAVE_FP
    sub sp, sp, #48                    // outgoing sweep args and residual norm
    mov x19, x0
    mov x20, x1
    ldr x21, [x19, #P2_MAX_SWEEPS]
    mov x22, #0
    smstart
    cbz x21, .Lp2_max_iterations
.Lp2_iterate:
    P2_TICK x23
    P2_SWEEP 0
    P2_SWEEP 1
    P2_TICK x24

    ldr x0, [x19, #P2_CELLS]
    ldp x1, x2, [x19, #P2_LOWER_ROW]
    ldr x3, [x19, #P2_LOWER]
    ldr x4, [x19, #P2_X]
    ldr x5, [x19, #P2_RESIDUAL]
    ldr x6, [x19, #P2_RHS]
    ldr x7, [x19, #P2_DIAGONAL]
    bl .Lp2_res_streaming

    ldr x0, [x19, #P2_CELLS]
    ldp x1, x2, [x19, #P2_UPPER_ROW]
    ldr x3, [x19, #P2_UPPER]
    ldr x4, [x19, #P2_X]
    ldr x5, [x19, #P2_RESIDUAL]
    mov x6, xzr
    add x7, sp, #32
    bl .Lp2_res_streaming
    P2_TICK x25

    ldp d0, d1, [sp, #32]
    fcmp d0, #0.0
    b.eq .Lp2_norm_ready
    fmov x16, d0
    mov x17, #0x7ff0000000000000
    cmp x16, x17
    b.hs .Lp2_norm_ready
    ldp d2, d3, [x19, #P2_NORM_LOW]
    fcmp d0, d2
    b.lo .Lp2_norm_scaled
    fcmp d0, d3
    b.hi .Lp2_norm_scaled
    fsqrt d0, d1
    b .Lp2_norm_ready

.Lp2_norm_scaled:
    // Scale each residual lane before squaring. This also handles solutions
    // whose residual is too small for a finite reciprocal of its maximum.
    dup z2.d, z0.d[0]
    dup z3.d, #0
    ldr x0, [x19, #P2_CELLS]
    ldr x5, [x19, #P2_RESIDUAL]
    ptrue p0.d, vl5
.Lp2_norm_scaled_loop:
    ld1d {z1.d}, p0/z, [x5]
    fdiv z1.d, p0/m, z1.d, z2.d
    fmla z3.d, p0/m, z1.d, z1.d
    add x5, x5, #P2_STRIDE
    subs x0, x0, #1
    b.ne .Lp2_norm_scaled_loop
    faddv d1, p0, z3.d
    fsqrt d1, d1
    fmul d0, d0, d1

.Lp2_norm_ready:
    ldr d1, [x19, #P2_RHS_NORM]
    fdiv d0, d0, d1
    cbnz x22, .Lp2_record
    str d0, [x20, #P2_REPORT_FIRST]
.Lp2_record:
    add x22, x22, #1
    str x22, [x20, #P2_REPORT_SWEEPS]
    str d0, [x20, #P2_REPORT_RELATIVE]
    P2_TICK x26
    P2_ADD_TICKS P2_REPORT_SWEEP, x23, x24
    P2_ADD_TICKS P2_REPORT_RESIDUAL, x24, x25
    P2_ADD_TICKS P2_REPORT_NORM, x25, x26
    fmov x16, d0
    and x16, x16, #0x7fffffffffffffff
    mov x17, #0x7ff0000000000000
    cmp x16, x17
    b.hs .Lp2_nonfinite
    ldr d1, [x19, #P2_TOLERANCE]
    fcmp d0, d1
    b.ls .Lp2_converged
    cmp x22, x21
    b.lo .Lp2_iterate
.Lp2_max_iterations:
    mov w0, #P2_MAX_ITERATIONS
    b .Lp2_solve_done
.Lp2_nonfinite:
    mov w0, #P2_NONFINITE
    b .Lp2_solve_done
.Lp2_converged:
    mov w0, #P2_CONVERGED
.Lp2_solve_done:
    smstop
    add sp, sp, #48
    P2_RESTORE_FP
    ldp x25, x26, [sp], #16
    ldp x23, x24, [sp], #16
    ldp x21, x22, [sp], #16
    ldp x19, x20, [sp], #16
    ldp x29, x30, [sp], #16
    ret
.size sme_phase2_solve, .-sme_phase2_solve
#endif

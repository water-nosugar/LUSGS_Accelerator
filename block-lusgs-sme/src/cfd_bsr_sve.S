// SPDX-License-Identifier: BSD-3-Clause
// Non-streaming Arm SVE backend for 5x5 FP64 Block LU-SGS.
// Zero smstart/smstop, zero ZA access: runs entirely in PSTATE.SM = 0.
#include "step2_pivot_asm.inc"

.text

.global cfd_bsr_sve_lanes
.type cfd_bsr_sve_lanes,%function
cfd_bsr_sve_lanes:
    cntd x0
    ret
.size cfd_bsr_sve_lanes, .-cfd_bsr_sve_lanes

// Subtract column-major 5x5 block at [blk_ptr] * vec_z7 from accumulator z0.d.
// Uses x19=5, x20=10, x21=15, x22=20; clobbers z1-z4, z6, z16-z20.
.macro SVE_MVM_SUB blk_ptr
    ld1d {z1.d}, p0/z, [\blk_ptr]
    ld1d {z2.d}, p0/z, [\blk_ptr, x19, lsl #3]
    ld1d {z3.d}, p0/z, [\blk_ptr, x20, lsl #3]
    ld1d {z4.d}, p0/z, [\blk_ptr, x21, lsl #3]
    ld1d {z6.d}, p0/z, [\blk_ptr, x22, lsl #3]
    dup z16.d, z7.d[0]
    dup z17.d, z7.d[1]
    dup z18.d, z7.d[2]
    dup z19.d, z7.d[3]
    dup z20.d, z7.d[4]
    fmls z0.d, p0/m, z1.d, z16.d
    fmls z0.d, p0/m, z2.d, z17.d
    fmls z0.d, p0/m, z3.d, z18.d
    fmls z0.d, p0/m, z4.d, z19.d
    fmls z0.d, p0/m, z6.d, z20.d
.endm

// Helper macro for column-major 5x5 unpivoted LU step k.
// col_reg holds column k; p_gt holds rows k+1..4; lane is k.
// Checks fabs(pivot) >= 0.5 * max_{i>k} fabs(lu[i][k]) and valid pivot floor,
// stores reciprocal in [x3, #(8*lane)], leaves reciprocal in d16.
.macro SVE_LU_PIVOT col_reg, lane, p_gt, fail
    dup z17.d, \col_reg\().d[\lane]
    fabs z18.d, \p_gt/m, \col_reg\().d
    fmaxv d18, \p_gt, z18.d
    fmul d18, d18, d30
    fabs d19, d17
    fcmp d19, d18
    b.lt \fail
    CFD_PIVOT_RECIPROCAL d17, \fail
    str d16, [x3, #(8*\lane)]
.endm

// Update one trailing column col_j at step k:
//   lu[k][j] *= recip (d16), stored at lane k of col_j using p_eq;
//   lu[i][j] -= lu[i][k] * lu[k][j] for i in p_gt using col_k.
.macro SVE_LU_UPDATE_COL col_k, col_j, lane, p_eq, p_gt
    dup z19.d, \col_j\().d[\lane]
    fmul d19, d19, d16
    dup z20.d, z19.d[0]
    mov \col_j\().d, \p_eq/m, z20.d
    fmls \col_j\().d, \p_gt/m, \col_k\().d, z20.d
.endm

// size_t sve_bsr_factor_colmajor(size_t cells, const double *d_col,
//                                double *lu_col, double *recip, double pivot_floor);
// Returns number of consecutive cells factored before any pivot failure.
.global sve_bsr_factor_colmajor
.type sve_bsr_factor_colmajor,%function
sve_bsr_factor_colmajor:
    fmov x17, d0
    mov x4, #0
    mov x5, #5
    mov x6, #10
    mov x7, #15
    mov x9, #20
    fmov d31, #1.0
    fmov d30, #0.5
    mov x14, #0x7ff0
    lsl x14, x14, #48

    ptrue p0.d, vl5
    ptrue p1.d, vl1
    ptrue p2.d, vl2
    ptrue p3.d, vl3
    ptrue p4.d, vl4
    bic p5.b, p0/z, p0.b, p1.b          // {1,2,3,4}
    bic p6.b, p0/z, p0.b, p2.b          // {2,3,4}

.Lfac_loop:
    cmp x4, x0
    b.hs .Lfac_done

    ld1d {z21.d}, p0/z, [x1]
    ld1d {z22.d}, p0/z, [x1, x5, lsl #3]
    ld1d {z23.d}, p0/z, [x1, x6, lsl #3]
    ld1d {z24.d}, p0/z, [x1, x7, lsl #3]
    ld1d {z25.d}, p0/z, [x1, x9, lsl #3]

    // k = 0: p_eq = p1 ({0}), p_gt = p5 ({1,2,3,4})
    SVE_LU_PIVOT z21, 0, p5, .Lfac_done
    SVE_LU_UPDATE_COL z21, z22, 0, p1, p5
    SVE_LU_UPDATE_COL z21, z23, 0, p1, p5
    SVE_LU_UPDATE_COL z21, z24, 0, p1, p5
    SVE_LU_UPDATE_COL z21, z25, 0, p1, p5

    // k = 1: p_eq = p7 ({1}), p_gt = p6 ({2,3,4})
    SVE_LU_PIVOT z22, 1, p6, .Lfac_done
    eor p7.b, p0/z, p2.b, p1.b
    SVE_LU_UPDATE_COL z22, z23, 1, p7, p6
    SVE_LU_UPDATE_COL z22, z24, 1, p7, p6
    SVE_LU_UPDATE_COL z22, z25, 1, p7, p6

    // k = 2: p_gt = p7 ({3,4}), then p_eq = p7 ({2})
    bic p7.b, p0/z, p0.b, p3.b
    SVE_LU_PIVOT z23, 2, p7, .Lfac_done
    dup z19.d, z24.d[2]
    fmul d19, d19, d16
    dup z20.d, z19.d[0]
    dup z17.d, z25.d[2]
    fmul d17, d17, d16
    dup z18.d, z17.d[0]
    fmls z24.d, p7/m, z23.d, z20.d
    fmls z25.d, p7/m, z23.d, z18.d
    eor p7.b, p0/z, p3.b, p2.b
    mov z24.d, p7/m, z20.d
    mov z25.d, p7/m, z18.d

    // k = 3: p_gt = p7 ({4}), then p_eq = p7 ({3})
    bic p7.b, p0/z, p0.b, p4.b
    SVE_LU_PIVOT z24, 3, p7, .Lfac_done
    dup z19.d, z25.d[3]
    fmul d19, d19, d16
    dup z20.d, z19.d[0]
    fmls z25.d, p7/m, z24.d, z20.d
    eor p7.b, p0/z, p4.b, p3.b
    mov z25.d, p7/m, z20.d

    // k = 4: pivot only
    dup z17.d, z25.d[4]
    CFD_PIVOT_RECIPROCAL d17, .Lfac_done
    str d16, [x3, #32]

    st1d {z21.d}, p0, [x2]
    st1d {z22.d}, p0, [x2, x5, lsl #3]
    st1d {z23.d}, p0, [x2, x6, lsl #3]
    st1d {z24.d}, p0, [x2, x7, lsl #3]
    st1d {z25.d}, p0, [x2, x9, lsl #3]

    add x1, x1, #200
    add x2, x2, #200
    add x3, x3, #40
    add x4, x4, #1
    b .Lfac_loop

.Lfac_done:
    mov x0, x4
    ret
.size sve_bsr_factor_colmajor, .-sve_bsr_factor_colmajor

// x0: cells, x1/x2/x3: CSR row/col/column-major blocks, x4/x5: LU/recip.
// x6: RHS (forward) or y (backward); x7: output. Stack: permutations, backward.
.global cfd_bsr_sve_pass
.type cfd_bsr_sve_pass,%function
cfd_bsr_sve_pass:
    ldr x8, [sp]
    ldr w9, [sp, #8]
    sub sp, sp, #112
    stp x19, x20, [sp, #80]
    stp x21, x22, [sp, #96]

    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20

    ptrue p0.d, vl5
    ptrue p1.d, vl1
    ptrue p2.d, vl2
    ptrue p3.d, vl3
    ptrue p4.d, vl4
    bic p5.b, p0/z, p0.b, p1.b          // {1,2,3,4}
    bic p6.b, p0/z, p0.b, p2.b          // {2,3,4}

    mov x10, #0
.Lsve_row:
    cmp x10, x0
    b.hs .Lsve_return

    sub x14, x0, x10
    sub x14, x14, #1
    cmp w9, #0
    csel x14, x14, x10, ne
    add x15, x14, x14, lsl #2
    lsl x15, x15, #3                    // 40 * logical_cell

    cbnz w9, .Lsve_zero
    add x16, x6, x15
    ld1d {z0.d}, p0/z, [x16]
    b .Lsve_init
.Lsve_zero:
    dup z0.d, #0
.Lsve_init:
    ldr w11, [x1, x10, lsl #2]
    add x16, x10, #1
    ldr w13, [x1, x16, lsl #2]

.Lsve_edge:
    cmp w11, w13
    b.hs .Lsve_trsv
    ldr w17, [x2, x11, lsl #2]
    add x17, x17, x17, lsl #2
    add x17, x7, x17, lsl #3
    ld1d {z7.d}, p0/z, [x17]
    mov x17, #200
    madd x16, x11, x17, x3
    SVE_MVM_SUB x16
    add x11, x11, #1
    b .Lsve_edge

.Lsve_trsv:
    ldrh w17, [x8, x14, lsl #1]
    cbz w17, .Lsve_factor
    st1d {z0.d}, p0, [sp]
    mov w12, wzr
    add x16, sp, #40
.Lsve_permute:
    and x13, x17, #7
    ldr d1, [sp, x13, lsl #3]
    str d1, [x16, x12, lsl #3]
    lsr x17, x17, #3
    add w12, w12, #1
    cmp w12, #5
    b.lo .Lsve_permute
    ld1d {z0.d}, p0/z, [x16]

.Lsve_factor:
    add x14, x15, x15, lsl #2
    add x14, x4, x14                    // lu_col + 200 * logical_cell
    add x16, x5, x15                    // recip + 40 * logical_cell
    ld1d {z5.d}, p0/z, [x16]
    ld1d {z1.d}, p0/z, [x14]
    ld1d {z2.d}, p0/z, [x14, x19, lsl #3]
    ld1d {z3.d}, p0/z, [x14, x20, lsl #3]
    ld1d {z4.d}, p0/z, [x14, x21, lsl #3]
    ld1d {z6.d}, p0/z, [x14, x22, lsl #3]

    // LOWER solve: L y = r
    // k = 0
    fmul z0.d, p1/m, z0.d, z5.d
    dup z16.d, z0.d[0]
    fmls z0.d, p5/m, z1.d, z16.d
    // k = 1
    eor p7.b, p0/z, p2.b, p1.b
    fmul z0.d, p7/m, z0.d, z5.d
    dup z16.d, z0.d[1]
    fmls z0.d, p6/m, z2.d, z16.d
    // k = 2
    eor p7.b, p0/z, p3.b, p2.b
    fmul z0.d, p7/m, z0.d, z5.d
    bic p7.b, p0/z, p0.b, p3.b
    dup z16.d, z0.d[2]
    fmls z0.d, p7/m, z3.d, z16.d
    // k = 3
    eor p7.b, p0/z, p4.b, p3.b
    fmul z0.d, p7/m, z0.d, z5.d
    bic p7.b, p0/z, p0.b, p4.b
    dup z16.d, z0.d[3]
    fmls z0.d, p7/m, z4.d, z16.d
    // k = 4 (p7 is already {4})
    fmul z0.d, p7/m, z0.d, z5.d

    // UPPER solve: U x = y (reusing z6, z4, z3, z2 already in registers)
    dup z16.d, z0.d[4]
    fmls z0.d, p4/m, z6.d, z16.d
    dup z16.d, z0.d[3]
    fmls z0.d, p3/m, z4.d, z16.d
    dup z16.d, z0.d[2]
    fmls z0.d, p2/m, z3.d, z16.d
    dup z16.d, z0.d[1]
    fmls z0.d, p1/m, z2.d, z16.d

    cbz w9, .Lsve_store
    add x16, x6, x15
    ld1d {z1.d}, p0/z, [x16]
    fadd z0.d, p0/m, z0.d, z1.d
.Lsve_store:
    add x16, x7, x15
    st1d {z0.d}, p0, [x16]
    add x10, x10, #1
    b .Lsve_row

.Lsve_return:
    ldp x19, x20, [sp, #80]
    ldp x21, x22, [sp, #96]
    add sp, sp, #112
    ret
.size cfd_bsr_sve_pass, .-cfd_bsr_sve_pass

// Subtract one packed column-major block stream from r.
// Null row_ptr selects D; otherwise physical row j maps to logical j (L) or n-1-j (U).
// Mirrors residual.S (SME) 1-to-1 using non-streaming SVE (PSTATE.SM = 0).
// x0: n, x1: row_ptr, x2: col, x3: blocks, x4: solution, x5: r, w6: reverse.
.global sve_subtract_stream
.type sve_subtract_stream,%function
sve_subtract_stream:
    sub sp, sp, #48
    stp x19, x20, [sp]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]

    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200

    ptrue p0.d, vl5
    mov x7, #0
.Lres_row:
    cmp x7, x0
    b.hs .Lres_done

    sub x8, x0, x7
    sub x8, x8, #1
    cmp w6, #0
    csel x8, x8, x7, ne
    add x8, x8, x8, lsl #2
    add x8, x5, x8, lsl #3
    ld1d {z0.d}, p0/z, [x8]

    mov x9, x7
    add x10, x7, #1
    cbz x1, .Lres_edge
    ldr w10, [x1, x10, lsl #2]
    ldr w9, [x1, x7, lsl #2]
.Lres_edge:
    cmp x9, x10
    b.hs .Lres_store
    mov x11, x9
    cbz x2, .Lres_column
    ldr w11, [x2, x9, lsl #2]
.Lres_column:
    add x11, x11, x11, lsl #2
    add x11, x4, x11, lsl #3
    ld1d {z7.d}, p0/z, [x11]
    madd x16, x9, x23, x3
    SVE_MVM_SUB x16
    add x9, x9, #1
    b .Lres_edge

.Lres_store:
    st1d {z0.d}, p0, [x8]
    add x7, x7, #1
    b .Lres_row

.Lres_done:
    ldp x19, x20, [sp]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    add sp, sp, #48
    ret
.size sve_subtract_stream, .-sve_subtract_stream

.section .note.GNU-stack,"",%progbits

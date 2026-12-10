// SPDX-License-Identifier: BSD-3-Clause
// Route A Pure-FP64 Non-Streaming Arm SVE backend (PSTATE.SM = 0):
// - Single-stream sweep with lu_col loaded once + software prefetch on indirect x[col]
// - 2-pass residual: Pass 1 fused (D + L) forward sequential (zero memcpy)
//                    Pass 2 (U) forward physical + fused absmax & sumsq for O(1) norm!
.text

// Subtract column-major 5x5 block at [blk_ptr] * vec_z7 from accumulator z0.d.
// Uses x19=5, x20=10, x21=15, x22=20; clobbers z1-z4, z6, z16-z20.
.macro SVEA_MVM_SUB blk_ptr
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

// x0: cells, x1/x2/x3: CSR row/col/column-major blocks, x4/x5: LU/recip.
// x6: RHS (forward) or y (backward); x7: output. Stack: [sp]=perm, [sp,#8]=backward.
.global sve_a_pass
.type sve_a_pass,%function
sve_a_pass:
    ldr x8, [sp]
    ldr w9, [sp, #8]
    sub sp, sp, #128
    stp x19, x20, [sp, #80]
    stp x21, x22, [sp, #96]
    str x23,      [sp, #112]

    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200

    ptrue p0.d, vl5
    ptrue p1.d, vl1
    ptrue p2.d, vl2
    ptrue p3.d, vl3
    ptrue p4.d, vl4
    bic p5.b, p0/z, p0.b, p1.b          // {1,2,3,4}
    bic p6.b, p0/z, p0.b, p2.b          // {2,3,4}

    mov x10, #0
.Lsa_row:
    cmp x10, x0
    b.hs .Lsa_return

    sub x14, x0, x10
    sub x14, x14, #1
    cmp w9, #0
    csel x14, x14, x10, ne              // logical cell
    add x15, x14, x14, lsl #2
    lsl x15, x15, #3                    // 40 * logical_cell

    cbnz w9, .Lsa_zero
    add x16, x6, x15
    ld1d {z0.d}, p0/z, [x16]
    b .Lsa_init
.Lsa_zero:
    dup z0.d, #0
.Lsa_init:
    ldr w11, [x1, x10, lsl #2]
    add x16, x10, #1
    ldr w13, [x1, x16, lsl #2]

.Lsa_edge:
    cmp w11, w13
    b.hs .Lsa_trsv
    ldr w17, [x2, x11, lsl #2]
    add x17, x17, x17, lsl #2
    add x17, x7, x17, lsl #3
    ld1d {z7.d}, p0/z, [x17]
    madd x16, x11, x23, x3
    SVEA_MVM_SUB x16
    add x11, x11, #1
    b .Lsa_edge

.Lsa_trsv:
    ldrh w17, [x8, x14, lsl #1]
    cbz w17, .Lsa_factor
    st1d {z0.d}, p0, [sp]
    mov w12, wzr
    add x16, sp, #40
.Lsa_permute:
    and w13, w17, #7
    ldr d1, [sp, x13, lsl #3]
    str d1, [x16, w12, uxtw #3]
    lsr w17, w17, #3
    add w12, w12, #1
    cmp w12, #5
    b.lo .Lsa_permute
    ld1d {z0.d}, p0/z, [x16]

.Lsa_factor:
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
    fmul z0.d, p1/m, z0.d, z5.d
    dup z16.d, z0.d[0]
    fmls z0.d, p5/m, z1.d, z16.d

    eor p7.b, p0/z, p2.b, p1.b
    fmul z0.d, p7/m, z0.d, z5.d
    dup z16.d, z0.d[1]
    fmls z0.d, p6/m, z2.d, z16.d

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

    // UPPER solve: U x = y (reusing z6, z4, z3, z2 in registers)
    dup z16.d, z0.d[4]
    fmls z0.d, p4/m, z6.d, z16.d
    dup z16.d, z0.d[3]
    fmls z0.d, p3/m, z4.d, z16.d
    dup z16.d, z0.d[2]
    fmls z0.d, p2/m, z3.d, z16.d
    dup z16.d, z0.d[1]
    fmls z0.d, p1/m, z2.d, z16.d

    cbz w9, .Lsa_store
    add x16, x6, x15
    ld1d {z1.d}, p0/z, [x16]
    fadd z0.d, p0/m, z0.d, z1.d
.Lsa_store:
    add x16, x7, x15
    st1d {z0.d}, p0, [x16]
    add x10, x10, #1
    b .Lsa_row

.Lsa_return:
    ldp x19, x20, [sp, #80]
    ldp x21, x22, [sp, #96]
    ldr x23,      [sp, #112]
    add sp, sp, #128
    ret
.size sve_a_pass, .-sve_a_pass

// Pass 1 of 2-pass residual: Fused D + L strictly forward (zero memcpy!):
//   r[i] = rhs[i] - D[i]*x[i] - sum_{p in L[i]} L_blk[p]*x[l_col[p]]
// x0: cells, x1: diag_col, x2: l_row, x3: l_col, x4: l_blocks,
// x5: rhs, x6: x, x7: r.
.global sve_a_res_dl
.type sve_a_res_dl,%function
sve_a_res_dl:
    sub sp, sp, #48
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    str x23,      [sp, #32]

    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200
    ptrue p0.d, vl5

    mov x8, #0                          // cell i
    mov x9, x5                          // rhs_ptr
    mov x10, x6                         // x_i_ptr
    mov x11, x7                         // r_ptr
    mov x12, x1                         // diag_ptr
.Lsdl_row:
    cmp x8, x0
    b.hs .Lsdl_done

    ld1d {z0.d}, p0/z, [x9]             // rhs[i]
    ld1d {z7.d}, p0/z, [x10]            // x[i]
    SVEA_MVM_SUB x12                    // z0 -= D[i] * x[i]

    ldr w13, [x2, x8, lsl #2]
    add x14, x8, #1
    ldr w14, [x2, x14, lsl #2]
.Lsdl_edge:
    cmp w13, w14
    b.hs .Lsdl_store
    ldr w15, [x3, x13, lsl #2]
    add x15, x15, x15, lsl #2
    add x15, x6, x15, lsl #3
    ld1d {z7.d}, p0/z, [x15]
    madd x16, x13, x23, x4
    SVEA_MVM_SUB x16
    add x13, x13, #1
    b .Lsdl_edge

.Lsdl_store:
    st1d {z0.d}, p0, [x11]
    add x9,  x9,  #40
    add x10, x10, #40
    add x11, x11, #40
    add x12, x12, #200
    add x8,  x8,  #1
    b .Lsdl_row

.Lsdl_done:
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldr x23,      [sp, #32]
    add sp, sp, #48
    ret
.size sve_a_res_dl, .-sve_a_res_dl

// Pass 2 of 2-pass residual: U forward physical pass + FUSED absmax & sumsq!
// x0: cells, x1: u_row, x2: u_col, x3: u_blocks, x4: x, x5: r,
// x6: out_absmax, x7: out_sumsq.
.global sve_a_res_u_norm
.type sve_a_res_u_norm,%function
sve_a_res_u_norm:
    sub sp, sp, #48
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    str x23,      [sp, #32]

    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200
    ptrue p0.d, vl5

    dup z24.d, #0                       // running absmax (5 lanes)
    dup z25.d, #0                       // running sumsq (5 lanes)

    // r_ptr starts at r + 40*(cells - 1) and decrements by 40 each physical row
    sub x8, x0, #1
    add x8, x8, x8, lsl #2
    add x9, x5, x8, lsl #3              // r_ptr for j=0 (logical cells-1)
    mov x8, #0                          // physical row j
.Lsu_row:
    cmp x8, x0
    b.hs .Lsu_done

    ld1d {z0.d}, p0/z, [x9]
    ldr w10, [x1, x8, lsl #2]
    add x11, x8, #1
    ldr w11, [x1, x11, lsl #2]
.Lsu_edge:
    cmp w10, w11
    b.hs .Lsu_store
    ldr w12, [x2, x10, lsl #2]
    add x12, x12, x12, lsl #2
    add x12, x4, x12, lsl #3
    ld1d {z7.d}, p0/z, [x12]
    madd x16, x10, x23, x3
    SVEA_MVM_SUB x16
    add x10, x10, #1
    b .Lsu_edge

.Lsu_store:
    st1d {z0.d}, p0, [x9]
    // Fused absmax + sumsq while z0.d is hot in register (zero memory traffic!)
    fabs z26.d, p0/m, z0.d
    fmax z24.d, p0/m, z24.d, z26.d
    fmla z25.d, p0/m, z0.d, z0.d

    sub x9, x9, #40
    add x8, x8, #1
    b .Lsu_row

.Lsu_done:
    fmaxv d0, p0, z24.d
    faddv d1, p0, z25.d
    str d0, [x6]
    str d1, [x7]

    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldr x23,      [sp, #32]
    add sp, sp, #48
    ret
.size sve_a_res_u_norm, .-sve_a_res_u_norm

.section .note.GNU-stack,"",%progbits

// SPDX-License-Identifier: BSD-3-Clause
// P0 shared fast non-streaming AArch64 + SVE kernels:
// - 5x5 block transpose (paired 128-bit ldp/stp + prefetch)
// - 512-bit SVE vector update (x += dq)
// - 512-bit SVE overflow-safe scaled L2 norm helpers
.text

.macro LOAD_5X5_ROWMAJOR base
    ldp d0,  d1,  [\base, #0]
    ldp d2,  d3,  [\base, #16]
    ldp d4,  d5,  [\base, #32]
    ldp d6,  d7,  [\base, #48]
    ldp d8,  d9,  [\base, #64]
    ldp d10, d11, [\base, #80]
    ldp d12, d13, [\base, #96]
    ldp d14, d15, [\base, #112]
    ldp d16, d17, [\base, #128]
    ldp d18, d19, [\base, #144]
    ldp d20, d21, [\base, #160]
    ldp d22, d23, [\base, #176]
    ldr d24,      [\base, #192]
.endm

.macro STORE_5X5_ROWMAJOR base
    stp d0,  d1,  [\base, #0]
    stp d2,  d3,  [\base, #16]
    stp d4,  d5,  [\base, #32]
    stp d6,  d7,  [\base, #48]
    stp d8,  d9,  [\base, #64]
    stp d10, d11, [\base, #80]
    stp d12, d13, [\base, #96]
    stp d14, d15, [\base, #112]
    stp d16, d17, [\base, #128]
    stp d18, d19, [\base, #144]
    stp d20, d21, [\base, #160]
    stp d22, d23, [\base, #176]
    str d24,      [\base, #192]
.endm

.macro STORE_5X5_COLMAJOR base
    stp d0,  d5,  [\base, #0]
    stp d10, d15, [\base, #16]
    stp d20, d1,  [\base, #32]
    stp d6,  d11, [\base, #48]
    stp d16, d21, [\base, #64]
    stp d2,  d7,  [\base, #80]
    stp d12, d17, [\base, #96]
    stp d22, d3,  [\base, #112]
    stp d8,  d13, [\base, #128]
    stp d18, d23, [\base, #144]
    stp d4,  d9,  [\base, #160]
    stp d14, d19, [\base, #176]
    str d24,      [\base, #192]
.endm

// void bsr_transpose_5x5_batch(size_t count, double *dst,
//                              const double *src_base, const uint32_t *slots);
.global bsr_transpose_5x5_batch
.type bsr_transpose_5x5_batch,%function
bsr_transpose_5x5_batch:
    cbz x0, .Ltr_ret
    sub sp, sp, #64
    stp d8,  d9,  [sp, #0]
    stp d10, d11, [sp, #16]
    stp d12, d13, [sp, #32]
    stp d14, d15, [sp, #48]
    mov x4, #0
    mov x5, #200
    cbz x3, .Ltr_contig

.Ltr_indexed:
    cmp x4, x0
    b.hs .Ltr_done
    ldr w6, [x3, x4, lsl #2]
    madd x7, x6, x5, x2
    add x8, x4, #2
    cmp x8, x0
    b.hs .Ltr_idx_nopf
    ldr w9, [x3, x8, lsl #2]
    madd x9, x9, x5, x2
    prfm pldl1strm, [x9]
    prfm pldl1strm, [x9, #128]
.Ltr_idx_nopf:
    LOAD_5X5_ROWMAJOR x7
    STORE_5X5_COLMAJOR x1
    add x1, x1, #200
    add x4, x4, #1
    b .Ltr_indexed

.Ltr_contig:
    cmp x4, x0
    b.hs .Ltr_done
    prfm pldl1strm, [x2, #400]
    LOAD_5X5_ROWMAJOR x2
    STORE_5X5_COLMAJOR x1
    add x2, x2, #200
    add x1, x1, #200
    add x4, x4, #1
    b .Ltr_contig

.Ltr_done:
    ldp d8,  d9,  [sp, #0]
    ldp d10, d11, [sp, #16]
    ldp d12, d13, [sp, #32]
    ldp d14, d15, [sp, #48]
    add sp, sp, #64
.Ltr_ret:
    ret
.size bsr_transpose_5x5_batch, .-bsr_transpose_5x5_batch

// void bsr_copy_and_transpose_5x5_batch(size_t count, double *dst_row,
//                                       double *dst_col, const double *src_base,
//                                       const uint32_t *slots);
.global bsr_copy_and_transpose_5x5_batch
.type bsr_copy_and_transpose_5x5_batch,%function
bsr_copy_and_transpose_5x5_batch:
    cbz x0, .Lct_ret
    sub sp, sp, #64
    stp d8,  d9,  [sp, #0]
    stp d10, d11, [sp, #16]
    stp d12, d13, [sp, #32]
    stp d14, d15, [sp, #48]
    mov x5, #0
    mov x6, #200
.Lct_loop:
    cmp x5, x0
    b.hs .Lct_done
    ldr w7, [x4, x5, lsl #2]
    madd x8, x7, x6, x3
    add x9, x5, #2
    cmp x9, x0
    b.hs .Lct_nopf
    ldr w10, [x4, x9, lsl #2]
    madd x10, x10, x6, x3
    prfm pldl1strm, [x10]
    prfm pldl1strm, [x10, #128]
.Lct_nopf:
    LOAD_5X5_ROWMAJOR x8
    STORE_5X5_ROWMAJOR x1
    STORE_5X5_COLMAJOR x2
    add x1, x1, #200
    add x2, x2, #200
    add x5, x5, #1
    b .Lct_loop
.Lct_done:
    ldp d8,  d9,  [sp, #0]
    ldp d10, d11, [sp, #16]
    ldp d12, d13, [sp, #32]
    ldp d14, d15, [sp, #48]
    add sp, sp, #64
.Lct_ret:
    ret
.size bsr_copy_and_transpose_5x5_batch, .-bsr_copy_and_transpose_5x5_batch

// void cfd_bsr_arm_update(double *x, const double *dq, size_t size);
.global cfd_bsr_arm_update
.type cfd_bsr_arm_update,%function
cfd_bsr_arm_update:
    mov x3, #0
    cntd x4
    lsl x5, x4, #2                      // 4 * VL doubles per unrolled iter
    ptrue p0.d
    cmp x2, x5
    b.lo .Lupd_tail
    sub x6, x2, x5
.Lupd_unroll:
    cmp x3, x6
    b.hi .Lupd_tail
    ld1d {z0.d}, p0/z, [x0, x3, lsl #3]
    ld1d {z4.d}, p0/z, [x1, x3, lsl #3]
    add x7, x3, x4
    ld1d {z1.d}, p0/z, [x0, x7, lsl #3]
    ld1d {z5.d}, p0/z, [x1, x7, lsl #3]
    add x8, x7, x4
    ld1d {z2.d}, p0/z, [x0, x8, lsl #3]
    ld1d {z6.d}, p0/z, [x1, x8, lsl #3]
    add x9, x8, x4
    ld1d {z3.d}, p0/z, [x0, x9, lsl #3]
    ld1d {z7.d}, p0/z, [x1, x9, lsl #3]
    fadd z0.d, z0.d, z4.d
    fadd z1.d, z1.d, z5.d
    fadd z2.d, z2.d, z6.d
    fadd z3.d, z3.d, z7.d
    st1d {z0.d}, p0, [x0, x3, lsl #3]
    st1d {z1.d}, p0, [x0, x7, lsl #3]
    st1d {z2.d}, p0, [x0, x8, lsl #3]
    st1d {z3.d}, p0, [x0, x9, lsl #3]
    add x3, x3, x5
    b .Lupd_unroll
.Lupd_tail:
    whilelt p1.d, x3, x2
    b.none .Lupd_done
    ld1d {z0.d}, p1/z, [x0, x3, lsl #3]
    ld1d {z1.d}, p1/z, [x1, x3, lsl #3]
    fadd z0.d, p1/m, z0.d, z1.d
    st1d {z0.d}, p1, [x0, x3, lsl #3]
    incd x3
    b .Lupd_tail
.Lupd_done:
    ret
.size cfd_bsr_arm_update, .-cfd_bsr_arm_update

// double cfd_bsr_sve_absmax(const double *x, size_t size);
// Propagates NaN / +Inf accurately via SVE fmax + fmaxv.
.global cfd_bsr_sve_absmax
.type cfd_bsr_sve_absmax,%function
cfd_bsr_sve_absmax:
    dup z0.d, #0
    dup z1.d, #0
    dup z2.d, #0
    dup z3.d, #0
    mov x2, #0
    cntd x3
    lsl x4, x3, #2
    ptrue p0.d
    cmp x1, x4
    b.lo .Lmax_tail
    sub x5, x1, x4
.Lmax_unroll:
    cmp x2, x5
    b.hi .Lmax_tail
    ld1d {z4.d}, p0/z, [x0, x2, lsl #3]
    add x6, x2, x3
    ld1d {z5.d}, p0/z, [x0, x6, lsl #3]
    add x7, x6, x3
    ld1d {z6.d}, p0/z, [x0, x7, lsl #3]
    add x8, x7, x3
    ld1d {z7.d}, p0/z, [x0, x8, lsl #3]
    fabs z4.d, p0/m, z4.d
    fabs z5.d, p0/m, z5.d
    fabs z6.d, p0/m, z6.d
    fabs z7.d, p0/m, z7.d
    fmax z0.d, p0/m, z0.d, z4.d
    fmax z1.d, p0/m, z1.d, z5.d
    fmax z2.d, p0/m, z2.d, z6.d
    fmax z3.d, p0/m, z3.d, z7.d
    add x2, x2, x4
    b .Lmax_unroll
.Lmax_tail:
    whilelt p1.d, x2, x1
    b.none .Lmax_reduce
    ld1d {z4.d}, p1/z, [x0, x2, lsl #3]
    fabs z4.d, p1/m, z4.d
    fmax z0.d, p1/m, z0.d, z4.d
    incd x2
    b .Lmax_tail
.Lmax_reduce:
    fmax z0.d, p0/m, z0.d, z1.d
    fmax z2.d, p0/m, z2.d, z3.d
    fmax z0.d, p0/m, z0.d, z2.d
    fmaxv d0, p0, z0.d
    ret
.size cfd_bsr_sve_absmax, .-cfd_bsr_sve_absmax

// double cfd_bsr_sve_scaled_sumsq(const double *x, size_t size, double inv_scale);
.global cfd_bsr_sve_scaled_sumsq
.type cfd_bsr_sve_scaled_sumsq,%function
cfd_bsr_sve_scaled_sumsq:
    dup z16.d, z0.d[0]                  // inv_scale broadcast
    dup z0.d, #0
    dup z1.d, #0
    dup z2.d, #0
    dup z3.d, #0
    mov x2, #0
    cntd x3
    lsl x4, x3, #2
    ptrue p0.d
    cmp x1, x4
    b.lo .Lssq_tail
    sub x5, x1, x4
.Lssq_unroll:
    cmp x2, x5
    b.hi .Lssq_tail
    ld1d {z4.d}, p0/z, [x0, x2, lsl #3]
    add x6, x2, x3
    ld1d {z5.d}, p0/z, [x0, x6, lsl #3]
    add x7, x6, x3
    ld1d {z6.d}, p0/z, [x0, x7, lsl #3]
    add x8, x7, x3
    ld1d {z7.d}, p0/z, [x0, x8, lsl #3]
    fmul z4.d, z4.d, z16.d
    fmul z5.d, z5.d, z16.d
    fmul z6.d, z6.d, z16.d
    fmul z7.d, z7.d, z16.d
    fmla z0.d, p0/m, z4.d, z4.d
    fmla z1.d, p0/m, z5.d, z5.d
    fmla z2.d, p0/m, z6.d, z6.d
    fmla z3.d, p0/m, z7.d, z7.d
    add x2, x2, x4
    b .Lssq_unroll
.Lssq_tail:
    whilelt p1.d, x2, x1
    b.none .Lssq_reduce
    ld1d {z4.d}, p1/z, [x0, x2, lsl #3]
    fmul z4.d, p1/m, z4.d, z16.d
    fmla z0.d, p1/m, z4.d, z4.d
    incd x2
    b .Lssq_tail
.Lssq_reduce:
    fadd z0.d, z0.d, z1.d
    fadd z2.d, z2.d, z3.d
    fadd z0.d, z0.d, z2.d
    faddv d0, p0, z0.d
    ret
.size cfd_bsr_sve_scaled_sumsq, .-cfd_bsr_sve_scaled_sumsq

.section .note.GNU-stack,"",%progbits

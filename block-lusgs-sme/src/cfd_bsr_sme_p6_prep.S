#define P22_PREP 1
// SPDX-License-Identifier: BSD-3-Clause
// Phase 6 Prepare Optimization Kernels (K=3 & tol=1e-6 compatible):
// - sve_p6_factor_inv8_gather: 8-way non-streaming 512-bit SVE 5x5 LU + inverse (gather/scatter + prfm)
// - sve_p6_factor_inv8_stack:  8-way non-streaming 512-bit SVE 5x5 LU + inverse (L1-stack transpose + prfm)
// - sme_p6_build_sell4_fused_val: 8-tile ping-pong SELL-4 FP32 transform + fused FP32 finite check + prfm
// - sme_p6_build_sell4_lu_fused:  single-pass fused L+U SELL-4 FP32 transform sharing L1 dinv + 8-tile ping-pong
#include "cfd_bsr_sme_p34.h"
#if P22_STREAM
#include "cfd_bsr_sme_p22_stream.inc"
#endif

.text

.global p6_sve_lanes
.type p6_sve_lanes,%function
p6_sve_lanes:
    cntd x0
    ret
.size p6_sve_lanes, .-p6_sve_lanes

// ============================================================================
// Shared 8-way Non-Streaming 512-bit SVE 5x5 LU + Inverse Core
// Assumes:
//   z0..z24 = row-major A[r][c] (z_{5*r+c}) for 8 cells across lanes 0..7
//   p0.d    = ptrue all (8 lanes)
//   x5      = dnorm_out (nullable; advanced by 64 by caller)
//   x6      = fb_flags  (8 x uint16_t; advanced by 16 by caller)
//   x14     = pivot_floor bits, x15 = +Inf bits
//   z30.d   = global min_unpivoted_abs accumulator
// Outputs:
//   z0..z24 = L (below diag), recip (diag), U (above diag, unit diag)
//   p1.d    = p_ok mask (active lanes passed unpivoted LU)
//   fb_flags[0..7] written, dnorm_out[0..7] written if x5 != NULL
// ============================================================================
.macro P6_PIV_CHK reg
    fabs z26.d, p0/m, \reg\().d
    fmul z26.d, p0/m, z26.d, #0.5
    fcmge p1.d, p1/z, z25.d, z26.d
.endm

.macro P6_SVE_LU_STEP k
    // Pivot register = z_{5*k+k}
    .if \k == 0
        fabs z25.d, p0/m, z0.d
    .elseif \k == 1
        fabs z25.d, p0/m, z6.d
    .elseif \k == 2
        fabs z25.d, p0/m, z12.d
    .elseif \k == 3
        fabs z25.d, p0/m, z18.d
    .else
        fabs z25.d, p0/m, z24.d
    .endif
    fcmgt p2.d, p1/z, z25.d, z27.d
    fcmlt p1.d, p2/z, z25.d, z28.d

    .if \k == 0
        P6_PIV_CHK z5
        P6_PIV_CHK z10
        P6_PIV_CHK z15
        P6_PIV_CHK z20
        fmin z29.d, p1/m, z29.d, z25.d
        fmov z26.d, #1.0
        fdiv z26.d, p1/m, z26.d, z0.d
        mov z0.d, z26.d
        fmul z1.d, p1/m, z1.d, z0.d
        fmul z2.d, p1/m, z2.d, z0.d
        fmul z3.d, p1/m, z3.d, z0.d
        fmul z4.d, p1/m, z4.d, z0.d
        fmls z6.d,  p1/m, z5.d,  z1.d; fmls z7.d,  p1/m, z5.d,  z2.d; fmls z8.d,  p1/m, z5.d,  z3.d; fmls z9.d,  p1/m, z5.d,  z4.d
        fmls z11.d, p1/m, z10.d, z1.d; fmls z12.d, p1/m, z10.d, z2.d; fmls z13.d, p1/m, z10.d, z3.d; fmls z14.d, p1/m, z10.d, z4.d
        fmls z16.d, p1/m, z15.d, z1.d; fmls z17.d, p1/m, z15.d, z2.d; fmls z18.d, p1/m, z15.d, z3.d; fmls z19.d, p1/m, z15.d, z4.d
        fmls z21.d, p1/m, z20.d, z1.d; fmls z22.d, p1/m, z20.d, z2.d; fmls z23.d, p1/m, z20.d, z3.d; fmls z24.d, p1/m, z20.d, z4.d
    .elseif \k == 1
        P6_PIV_CHK z11
        P6_PIV_CHK z16
        P6_PIV_CHK z21
        fmin z29.d, p1/m, z29.d, z25.d
        fmov z26.d, #1.0
        fdiv z26.d, p1/m, z26.d, z6.d
        mov z6.d, z26.d
        fmul z7.d, p1/m, z7.d, z6.d
        fmul z8.d, p1/m, z8.d, z6.d
        fmul z9.d, p1/m, z9.d, z6.d
        fmls z12.d, p1/m, z11.d, z7.d; fmls z13.d, p1/m, z11.d, z8.d; fmls z14.d, p1/m, z11.d, z9.d
        fmls z17.d, p1/m, z16.d, z7.d; fmls z18.d, p1/m, z16.d, z8.d; fmls z19.d, p1/m, z16.d, z9.d
        fmls z22.d, p1/m, z21.d, z7.d; fmls z23.d, p1/m, z21.d, z8.d; fmls z24.d, p1/m, z21.d, z9.d
    .elseif \k == 2
        P6_PIV_CHK z17
        P6_PIV_CHK z22
        fmin z29.d, p1/m, z29.d, z25.d
        fmov z26.d, #1.0
        fdiv z26.d, p1/m, z26.d, z12.d
        mov z12.d, z26.d
        fmul z13.d, p1/m, z13.d, z12.d
        fmul z14.d, p1/m, z14.d, z12.d
        fmls z18.d, p1/m, z17.d, z13.d; fmls z19.d, p1/m, z17.d, z14.d
        fmls z23.d, p1/m, z22.d, z13.d; fmls z24.d, p1/m, z22.d, z14.d
    .elseif \k == 3
        P6_PIV_CHK z23
        fmin z29.d, p1/m, z29.d, z25.d
        fmov z26.d, #1.0
        fdiv z26.d, p1/m, z26.d, z18.d
        mov z18.d, z26.d
        fmul z19.d, p1/m, z19.d, z18.d
        fmls z24.d, p1/m, z23.d, z19.d
    .else
        fmin z29.d, p1/m, z29.d, z25.d
        fmov z26.d, #1.0
        fdiv z26.d, p1/m, z26.d, z24.d
        mov z24.d, z26.d
    .endif
.endm

.macro P6_SVE_DNORM_AND_LU
    cbz x5, .Lp6_lu_nodnorm\@
    fmul z25.d, z0.d, z0.d
    fmul z26.d, z1.d, z1.d
    fmul z27.d, z2.d, z2.d
    fmul z28.d, z3.d, z3.d
    fmla z25.d, p0/m, z4.d,  z4.d;  fmla z26.d, p0/m, z5.d,  z5.d;  fmla z27.d, p0/m, z6.d,  z6.d;  fmla z28.d, p0/m, z7.d,  z7.d
    fmla z25.d, p0/m, z8.d,  z8.d;  fmla z26.d, p0/m, z9.d,  z9.d;  fmla z27.d, p0/m, z10.d, z10.d; fmla z28.d, p0/m, z11.d, z11.d
    fmla z25.d, p0/m, z12.d, z12.d; fmla z26.d, p0/m, z13.d, z13.d; fmla z27.d, p0/m, z14.d, z14.d; fmla z28.d, p0/m, z15.d, z15.d
    fmla z25.d, p0/m, z16.d, z16.d; fmla z26.d, p0/m, z17.d, z17.d; fmla z27.d, p0/m, z18.d, z18.d; fmla z28.d, p0/m, z19.d, z19.d
    fmla z25.d, p0/m, z20.d, z20.d; fmla z26.d, p0/m, z21.d, z21.d; fmla z27.d, p0/m, z22.d, z22.d; fmla z28.d, p0/m, z23.d, z23.d
    fmla z25.d, p0/m, z24.d, z24.d
    fadd z25.d, z25.d, z26.d
    fadd z27.d, z27.d, z28.d
    fadd z25.d, z25.d, z27.d
    fsqrt z25.d, p0/m, z25.d
    st1d {z25.d}, p0, [x5]
.Lp6_lu_nodnorm\@:
    dup z27.d, x14
    dup z28.d, x15
    mov z29.d, z28.d
    mov p1.b, p0.b
    P6_SVE_LU_STEP 0
    P6_SVE_LU_STEP 1
    P6_SVE_LU_STEP 2
    P6_SVE_LU_STEP 3
    P6_SVE_LU_STEP 4
    fmin z30.d, p1/m, z30.d, z29.d
    not p2.b, p0/z, p1.b
    mov z25.d, #0
    mov z25.d, p2/m, #1
    st1h {z25.d}, p0, [x6]
.endm

// Solve L U v = e_col into z25..z29 for all 8 cells (valid on p1 lanes).
.macro P6_SVE_TRSM_COL col, stagger=0
    .if \col == 0
        mov z25.d, z0.d
        dup z26.d, #0
        fmls z26.d, p1/m, z5.d, z25.d
        fmul z26.d, p1/m, z26.d, z6.d
        dup z27.d, #0
        fmls z27.d, p1/m, z10.d, z25.d
        fmls z27.d, p1/m, z11.d, z26.d
        fmul z27.d, p1/m, z27.d, z12.d
        dup z28.d, #0
        fmls z28.d, p1/m, z15.d, z25.d
        fmls z28.d, p1/m, z16.d, z26.d
        fmls z28.d, p1/m, z17.d, z27.d
        fmul z28.d, p1/m, z28.d, z18.d
        dup z29.d, #0
        fmls z29.d, p1/m, z20.d, z25.d
        fmls z29.d, p1/m, z21.d, z26.d
        fmls z29.d, p1/m, z22.d, z27.d
        fmls z29.d, p1/m, z23.d, z28.d
        fmul z29.d, p1/m, z29.d, z24.d
    .elseif \col == 1
        dup z25.d, #0
        mov z26.d, z6.d
        dup z27.d, #0
        fmls z27.d, p1/m, z11.d, z26.d
        fmul z27.d, p1/m, z27.d, z12.d
        dup z28.d, #0
        fmls z28.d, p1/m, z16.d, z26.d
        fmls z28.d, p1/m, z17.d, z27.d
        fmul z28.d, p1/m, z28.d, z18.d
        dup z29.d, #0
        fmls z29.d, p1/m, z21.d, z26.d
        fmls z29.d, p1/m, z22.d, z27.d
        fmls z29.d, p1/m, z23.d, z28.d
        fmul z29.d, p1/m, z29.d, z24.d
    .elseif \col == 2
        dup z25.d, #0
        dup z26.d, #0
        mov z27.d, z12.d
        dup z28.d, #0
        fmls z28.d, p1/m, z17.d, z27.d
        fmul z28.d, p1/m, z28.d, z18.d
        dup z29.d, #0
        fmls z29.d, p1/m, z22.d, z27.d
        fmls z29.d, p1/m, z23.d, z28.d
        fmul z29.d, p1/m, z29.d, z24.d
    .elseif \col == 3
        dup z25.d, #0
        dup z26.d, #0
        dup z27.d, #0
        mov z28.d, z18.d
        dup z29.d, #0
        fmls z29.d, p1/m, z23.d, z28.d
        fmul z29.d, p1/m, z29.d, z24.d
    .else
        dup z25.d, #0
        dup z26.d, #0
        dup z27.d, #0
        dup z28.d, #0
        mov z29.d, z24.d
    .endif
    // Backward solve U x = y (unit diagonal on U)
    .if \stagger
        st1d {z29.d}, p0, [x11, z31.d]
    .endif
    fmls z28.d, p1/m, z19.d, z29.d
    .if \stagger
        st1d {z28.d}, p0, [x10, z31.d]
    .endif
    fmls z27.d, p1/m, z14.d, z29.d
    fmls z27.d, p1/m, z13.d, z28.d
    .if \stagger
        st1d {z27.d}, p0, [x9, z31.d]
    .endif
    fmls z26.d, p1/m, z9.d,  z29.d
    fmls z26.d, p1/m, z8.d,  z28.d
    fmls z26.d, p1/m, z7.d,  z27.d
    .if \stagger
        st1d {z26.d}, p0, [x8, z31.d]
    .endif
    fmls z25.d, p1/m, z4.d,  z29.d
    fmls z25.d, p1/m, z3.d,  z28.d
    fmls z25.d, p1/m, z2.d,  z27.d
    fmls z25.d, p1/m, z1.d,  z26.d
.endm

.macro P6_PREFETCH_DIAG_ONE ahead_bytes, m
    cbz x3, .Lp6_pf_nm\@
    ldr w9, [x3, #(\ahead_bytes + 4*\m)]
    cbz x2, .Lp6_pf_go\@
    ldr w9, [x2, x9, lsl #2]
    b .Lp6_pf_go\@
.Lp6_pf_nm\@:
    cbz x2, .Lp6_pf_ctg\@
    ldr w9, [x2, #(\ahead_bytes + 4*\m)]
.Lp6_pf_go\@:
    madd x9, x9, x16, x1
    prfm pldl1keep, [x9]
    prfm pldl1keep, [x9, #64]
    prfm pldl1keep, [x9, #128]
    prfm pldl1keep, [x9, #192]
    b .Lp6_pf_done\@
.Lp6_pf_ctg\@:
    add x9, x1, #3200
    prfm pldl1keep, [x9, #(200*\m)]
    prfm pldl1keep, [x9, #(200*\m + 128)]
.Lp6_pf_done\@:
.endm

.macro P6_PREFETCH_DIAG_8 ahead_bytes
    cmp x0, #16
    b.le .Lp6_pf_skip\@
    P6_PREFETCH_DIAG_ONE \ahead_bytes, 0
    P6_PREFETCH_DIAG_ONE \ahead_bytes, 1
    P6_PREFETCH_DIAG_ONE \ahead_bytes, 2
    P6_PREFETCH_DIAG_ONE \ahead_bytes, 3
    P6_PREFETCH_DIAG_ONE \ahead_bytes, 4
    P6_PREFETCH_DIAG_ONE \ahead_bytes, 5
    P6_PREFETCH_DIAG_ONE \ahead_bytes, 6
    P6_PREFETCH_DIAG_ONE \ahead_bytes, 7
.Lp6_pf_skip\@:
.endm

// ============================================================================
// Variant 1: sve_p6_factor_inv8_gather (SVE 8-lane gather load + scatter store)
// double sve_p6_factor_inv8_gather(size_t n_mult8, const double *d_raw,
//     const uint32_t *d_slots, const uint32_t *cell_map, double *dinv_out,
//     double *dnorm_out, uint16_t *fb_flags, double pivot_floor);
// ============================================================================
.global sve_p6_factor_inv8_gather
.type sve_p6_factor_inv8_gather,%function
sve_p6_factor_inv8_gather:
    fmov x14, d0
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp d8,  d9,  [sp, #80]
    stp d10, d11, [sp, #96]
    stp d12, d13, [sp, #112]
    stp d14, d15, [sp, #128]

    ptrue p0.d, all
    mov x15, #0x7ff0000000000000
    mov x16, #200
    dup z30.d, x15                      // global min_unpivoted_abs = +Inf
    cbz x0, .Lp6g_done

.Lp6g_batch:
    P6_PREFETCH_DIAG_8 64

    // Build z31.d = byte offsets [slot[0]*200, ..., slot[7]*200]
    cbz x3, .Lp6g_nomap
    ld1w {z31.d}, p0/z, [x3]
    cbz x2, .Lp6g_scale
    ld1w {z31.d}, p0/z, [x2, z31.d, uxtw #2]
    b .Lp6g_scale
.Lp6g_nomap:
    cbz x2, .Lp6g_contig
    ld1w {z31.d}, p0/z, [x2]
.Lp6g_scale:
    dup z26.d, x16
    mul z31.d, p0/m, z31.d, z26.d
    b .Lp6g_load
.Lp6g_contig:
    index z31.d, xzr, x16

.Lp6g_load:
    mov x7, x1
    .irp reg,z0,z1,z2,z3,z4,z5,z6,z7,z8,z9,z10,z11,z12,z13,z14,z15,z16,z17,z18,z19,z20,z21,z22,z23,z24
        ld1d {\reg\().d}, p0/z, [x7, z31.d]
        add x7, x7, #8
    .endr

    P6_SVE_DNORM_AND_LU

    // Scatter 5 columns of D^{-1} into contiguous dinv_out[0..7] (stride 200 B)
    index z31.d, xzr, x16
    mov x7, x4
    .irp col,0,1,2,3,4
        P6_SVE_TRSM_COL \col
        st1d {z25.d}, p0, [x7, z31.d]; add x7, x7, #8
        st1d {z26.d}, p0, [x7, z31.d]; add x7, x7, #8
        st1d {z27.d}, p0, [x7, z31.d]; add x7, x7, #8
        st1d {z28.d}, p0, [x7, z31.d]; add x7, x7, #8
        st1d {z29.d}, p0, [x7, z31.d]; add x7, x7, #8
    .endr

    add x4, x4, #1600
    add x6, x6, #16
    cbz x5, .Lp6g_nodnorm
    add x5, x5, #64
.Lp6g_nodnorm:
    cbnz x3, .Lp6g_advmap
    cbnz x2, .Lp6g_advslot
    add x1, x1, #1600
    b .Lp6g_next
.Lp6g_advmap:
    add x3, x3, #32
    b .Lp6g_next
.Lp6g_advslot:
    add x2, x2, #32
.Lp6g_next:
    subs x0, x0, #8
    b.ne .Lp6g_batch

.Lp6g_done:
    fminv d0, p0, z30.d
    ldp d8,  d9,  [sp, #80]
    ldp d10, d11, [sp, #96]
    ldp d12, d13, [sp, #112]
    ldp d14, d15, [sp, #128]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret
.size sve_p6_factor_inv8_gather, .-sve_p6_factor_inv8_gather

// ============================================================================
// Variant 2: sve_p6_factor_inv8_stack (ZERO gathers/scatters: L1-hot stack transpose)
// ============================================================================
.macro P6_STACK_COPY_PAIR ptr, p
    ldp d0, d1, [\ptr, #(8*\p)]
    str d0, [x10, #(64*\p)]
    str d1, [x10, #(64*(\p + 1))]
.endm

.macro P6_STACK_LOAD_ONE m, ptr
    cbz x3, .Lp6sl_nm\@
    ldr w9, [x3, #(4*\m)]
    cbz x2, .Lp6sl_go\@
    ldr w9, [x2, x9, lsl #2]
    b .Lp6sl_go\@
.Lp6sl_nm\@:
    cbz x2, .Lp6sl_ctg\@
    ldr w9, [x2, #(4*\m)]
.Lp6sl_go\@:
    madd \ptr, x9, x16, x1
    b .Lp6sl_copy\@
.Lp6sl_ctg\@:
    add \ptr, x1, #(200*\m)
.Lp6sl_copy\@:
    add x10, sp, #(8*\m)
    P6_STACK_COPY_PAIR \ptr, 0
    P6_STACK_COPY_PAIR \ptr, 2
    P6_STACK_COPY_PAIR \ptr, 4
    P6_STACK_COPY_PAIR \ptr, 6
    P6_STACK_COPY_PAIR \ptr, 8
    P6_STACK_COPY_PAIR \ptr, 10
    P6_STACK_COPY_PAIR \ptr, 12
    P6_STACK_COPY_PAIR \ptr, 14
    P6_STACK_COPY_PAIR \ptr, 16
    P6_STACK_COPY_PAIR \ptr, 18
    P6_STACK_COPY_PAIR \ptr, 20
    P6_STACK_COPY_PAIR \ptr, 22
    ldr d0, [\ptr, #192]
    str d0, [x10, #(64*24)]
.endm

.global sve_p6_factor_inv8_stack
.type sve_p6_factor_inv8_stack,%function
sve_p6_factor_inv8_stack:
    fmov x14, d0
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp d8,  d9,  [sp, #80]
    stp d10, d11, [sp, #96]
    stp d12, d13, [sp, #112]
    stp d14, d15, [sp, #128]
    sub sp, sp, #1664                   // 25 * 64 = 1600 B L1 transpose scratch

    ptrue p0.d, all
    mov x15, #0x7ff0000000000000
    mov x16, #200
    dup z30.d, x15
    cbz x0, .Lp6s_done

.Lp6s_batch:
    P6_PREFETCH_DIAG_8 64

    // Copy 8 row-major 5x5 blocks transposed into 1600 B L1 stack buffer
    P6_STACK_LOAD_ONE 0, x19
    P6_STACK_LOAD_ONE 1, x20
    P6_STACK_LOAD_ONE 2, x21
    P6_STACK_LOAD_ONE 3, x22
    P6_STACK_LOAD_ONE 4, x23
    P6_STACK_LOAD_ONE 5, x24
    P6_STACK_LOAD_ONE 6, x25
    P6_STACK_LOAD_ONE 7, x26

    // Load 25 contiguous 64-byte vectors into z0..z24
    mov x7, sp
    .irp reg,z0,z1,z2,z3,z4,z5,z6,z7,z8,z9,z10,z11,z12,z13,z14,z15,z16,z17,z18,z19,z20,z21,z22,z23,z24
        ld1d {\reg\().d}, p0/z, [x7]
        add x7, x7, #64
    .endr

    P6_SVE_DNORM_AND_LU

    // Save z0..z4 across scalar d0..d4 clobbers? WAIT: scalar d0..d4 overlap z0..z4!
    // Use d25..d29? No, z25..z29 are ALREADY dead after st1d to sp!
    // Wait: P6_STACK_STORE_COL must NOT touch d0..d4 because z0..z4 hold row 0 of LU!
    // Use d25..d29 instead! (Fixed below via dedicated macro.)
    .irp col,0,1,2,3,4
        P6_SVE_TRSM_COL \col
        st1d {z25.d}, p0, [sp]
        st1d {z26.d}, p0, [sp, #1, mul vl]
        st1d {z27.d}, p0, [sp, #2, mul vl]
        st1d {z28.d}, p0, [sp, #3, mul vl]
        st1d {z29.d}, p0, [sp, #4, mul vl]
        .irp m,0,1,2,3,4,5,6,7
            ldr x19, [sp, #(0   + 8*\m)]
            ldr x20, [sp, #(64  + 8*\m)]
            ldr x21, [sp, #(128 + 8*\m)]
            ldr x22, [sp, #(192 + 8*\m)]
            ldr x23, [sp, #(256 + 8*\m)]
            add x10, x4, #(200*\m + 40*\col)
            stp x19, x20, [x10]
            stp x21, x22, [x10, #16]
            str x23,      [x10, #32]
        .endr
    .endr

    add x4, x4, #1600
    add x6, x6, #16
    cbz x5, .Lp6s_nodnorm
    add x5, x5, #64
.Lp6s_nodnorm:
    cbnz x3, .Lp6s_advmap
    cbnz x2, .Lp6s_advslot
    add x1, x1, #1600
    b .Lp6s_next
.Lp6s_advmap:
    add x3, x3, #32
    b .Lp6s_next
.Lp6s_advslot:
    add x2, x2, #32
.Lp6s_next:
    subs x0, x0, #8
    b.ne .Lp6s_batch

.Lp6s_done:
    fminv d0, p0, z30.d
    add sp, sp, #1664
    ldp d8,  d9,  [sp, #80]
    ldp d10, d11, [sp, #96]
    ldp d12, d13, [sp, #112]
    ldp d14, d15, [sp, #128]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret
.size sve_p6_factor_inv8_stack, .-sve_p6_factor_inv8_stack

// ============================================================================
// Phase 6 SME 8-Tile Ping-Pong SELL-4 FP32 Transform + Fused Validation + Prefetch
// ============================================================================
// Only the levels kernel uses the Phase 9 schedule. Other entry points
// (including the FP64 retry path) retain their original format.
#ifndef CFD_P9_B2
#define CFD_P9_B2 0
#endif
#ifndef CFD_P9_C1
#define CFD_P9_C1 0
#endif
.set p9_c1, CFD_P9_C1
.set p9_levels, 0
#ifndef CFD_P9
#define CFD_P9 0
#endif
.set p9_addr, (CFD_P9 & 1)
.set p9_bridge, (CFD_P9 & 2)
.set p13_format, 0
.set p9_pair, (CFD_P9 & 4)
.macro P6_PREP_SAVE
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp d8,  d9,  [sp, #80]
    stp d10, d11, [sp, #96]
    stp d12, d13, [sp, #112]
    stp d14, d15, [sp, #128]
    smstart
    ptrue p0.d, vl5
.endm

// All exponent bits set indicates Inf or NaN in a stored FP32 word.
.macro P6_PREP_RETURN_FINITE
    .if p9_levels && p9_pair
    umax z28.s, p3/m, z28.s, z29.s
    umaxv s0, p3, z28.s
    fmov w0, s0
#if P22_G == 2 || P22_STREAM
    .if p15_t8
    mrs x3, fpsr
    tst x3, #7
    csinv w0,w0,wzr,eq
    .endif
#endif
#if CFD_P10 || CFD_P10D
    // Streaming transitions invalidate FPSR on the target. Sample it
    // before SMSTOP, when directed overflow and underflow are observable.
    mrs x3, fpsr
    mov w1, #0xd
    tst w3, w1
    csinv w0, w0, wzr, eq
#endif
    smstop
    mov w1, #0xff000000
    .else
    umax z28.d, p0/m, z28.d, z29.d
    umax z30.d, p0/m, z30.d, z31.d
    umax z28.d, p0/m, z28.d, z30.d
    umaxv d0, p0, z28.d
    fmov x0, d0
    smstop
    mov x1, #0xff00000000000000
    .endif
    cmp x0, x1
    cset w0, lo
    ldp d8,  d9,  [sp, #80]
    ldp d10, d11, [sp, #96]
    ldp d12, d13, [sp, #112]
    ldp d14, d15, [sp, #128]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
#if P22_STREAM
    .if p15_t8
    add sp,sp,#16
    .endif
#endif
    ret
.endm

.macro P6_LOAD_INV dst, ptr, index=
    .ifnb \index
        ld1d {\dst\().d}, p0/z, [\ptr, \index, lsl #3]
    .else
        ld1d {\dst\().d}, p0/z, [\ptr]
    .endif
.endm

.macro P6_LOAD_4_DINV base_ptr
    add x25, \base_ptr, #200
    add x26, \base_ptr, #400
    add x27, \base_ptr, #600
    P6_LOAD_INV z8,  \base_ptr; P6_LOAD_INV z9,  x25; P6_LOAD_INV z10, x26; P6_LOAD_INV z11, x27
    P6_LOAD_INV z12, \base_ptr, x19; P6_LOAD_INV z13, x25, x19; P6_LOAD_INV z14, x26, x19; P6_LOAD_INV z15, x27, x19
    P6_LOAD_INV z16, \base_ptr, x20; P6_LOAD_INV z17, x25, x20; P6_LOAD_INV z18, x26, x20; P6_LOAD_INV z19, x27, x20
    P6_LOAD_INV z20, \base_ptr, x21; P6_LOAD_INV z21, x25, x21; P6_LOAD_INV z22, x26, x21; P6_LOAD_INV z23, x27, x21
    P6_LOAD_INV z24, \base_ptr, x22; P6_LOAD_INV z25, x25, x22; P6_LOAD_INV z26, x26, x22; P6_LOAD_INV z27, x27, x22
.endm

// Decode 4 edge slots from [x5..x5+12] -> x7, x8, x9, x10 (source pointers), advance x5 += 16.
// Uses x4 = src_blk, x17 = zero_block, x23 = 200; clobbers x11, x13, x15, x16.
.macro P6_DECODE_4_SLOTS
    ldp w11, w13, [x5]
    ldp w15, w16, [x5, #8]
    add x5, x5, #16
    madd x7,  x11, x23, x4
    madd x8,  x13, x23, x4
    madd x9,  x15, x23, x4
    madd x10, x16, x23, x4
    orr w12, w11, w13
    orr w12, w12, w15
    orr w12, w12, w16
    tbz w12, #31, .Lp6_ds_ok\@
    cmn w11, #1; csel x7,  x17, x7,  eq
    cmn w13, #1; csel x8,  x17, x8,  eq
    cmn w15, #1; csel x9,  x17, x9,  eq
    cmn w16, #1; csel x10, x17, x10, eq
.Lp6_ds_ok\@:
.endm

// Prefetch next edge's 4 source blocks (if w14 > 0) from [x5..x5+12].
.macro P6_PREFETCH_NEXT_EDGE
    cbz w14, .Lp6_pfne_skip\@
    ldp w11, w13, [x5]
    ldp w15, w16, [x5, #8]
    tbnz w11, #31, .Lp6_pfne1\@
    madd x11, x11, x23, x4
    prfm pldl1keep, [x11]
    prfm pldl1keep, [x11, #128]
.Lp6_pfne1\@:
    tbnz w13, #31, .Lp6_pfne2\@
    madd x13, x13, x23, x4
    prfm pldl1keep, [x13]
    prfm pldl1keep, [x13, #128]
.Lp6_pfne2\@:
    tbnz w15, #31, .Lp6_pfne3\@
    madd x15, x15, x23, x4
    prfm pldl1keep, [x15]
    prfm pldl1keep, [x15, #128]
.Lp6_pfne3\@:
    tbnz w16, #31, .Lp6_pfne_skip\@
    madd x16, x16, x23, x4
    prfm pldl1keep, [x16]
    prfm pldl1keep, [x16, #128]
.Lp6_pfne_skip\@:
.endm

.macro P6_PACK_ROW_03 a, b, c, d, index=
    P6_LOAD_INV z4, x7,  \index
    P6_LOAD_INV z5, x8,  \index
    P6_LOAD_INV z6, x9,  \index
    P6_LOAD_INV z7, x10, \index
    fmopa za0.d, p0/m, p0/m, \a\().d, z4.d
    fmopa za1.d, p0/m, p0/m, \b\().d, z5.d
    fmopa za2.d, p0/m, p0/m, \c\().d, z6.d
    fmopa za3.d, p0/m, p0/m, \d\().d, z7.d
.endm

#if CFD_P12
.set p12_load, 0
.set p12_delay, 0
#else
#define p12_load 0
#define p12_delay 0
#endif

// Phase 12B. In the 512-bit pair layout z28/29 own the range check,
// z30/31 hold one compacted column and z4..7 can carry the next row.
// Do not advance x6 until both halves have been checked and written.
.macro P12_COMMIT
    lsl z0.s, z30.s, #1
    lsl z1.s, z31.s, #1
    umax z28.s, p3/m, z28.s, z0.s
    umax z29.s, p3/m, z29.s, z1.s
    st1w {z30.s}, p3, [x6]
    st1w {z31.s}, p3, [x6, x20, lsl #2]
    add x6, x6, #80
.endm

.macro P6_LOAD_ROW bank, index=
    .if \bank == 0
    P6_LOAD_INV z4, x7,  \index
    P6_LOAD_INV z5, x8,  \index
    P6_LOAD_INV z6, x9,  \index
    P6_LOAD_INV z7, x10, \index
    .else
    P6_LOAD_INV z4, x11, \index
    P6_LOAD_INV z5, x13, \index
    P6_LOAD_INV z6, x15, \index
    P6_LOAD_INV z7, x16, \index
    .endif
.endm

// FCVT writes the FP32 word to the low half of each active 64-bit lane.
// Shift out the sign and upper half, then track the largest magnitude bits.
.macro P6_STORE_F32_CHECKED lane=0
#if P22_LOAD
    .if !p15_t8
#endif
    .if p13_format == 2
    // Low and high words in each D lane are adjacent cells, same row.
    fcvt z4.s, p0/m, z0.d
    fcvt z5.s, p0/m, z2.d
    fcvtnt z4.s, p0/m, z1.d
    fcvtnt z5.s, p0/m, z3.d
    .else
    fcvt z0.s, p0/m, z0.d
    fcvt z1.s, p0/m, z1.d
    fcvt z2.s, p0/m, z2.d
    fcvt z3.s, p0/m, z3.d
    .endif
#if P22_LOAD
    .endif
#endif
    .if p12_load || p12_delay
#if P22_LOAD
    .if p15_t8
    fcvt z30.s, p0/m, z0.d
    fcvt z31.s, p0/m, z2.d
    fcvtnt z30.s, p0/m, z1.d
    fcvtnt z31.s, p0/m, z3.d
    .else
#endif
    uzp1 z30.s, z0.s, z1.s
    uzp1 z31.s, z2.s, z3.s
    compact z30.s, p2, z30.s
    compact z31.s, p2, z31.s
#if P22_LOAD
    .endif
#endif
    // Drain before switching L/U output cursors, entering g or leaving a slice.
    .if !p12_delay || (\lane == 4)
    P12_COMMIT
    .endif
    .else
    .if p9_levels && p9_pair
    .if p13_format == 1
    trn1 z4.s, z0.s, z1.s
    trn1 z5.s, z2.s, z3.s
    .elseif !p13_format
    // 512-bit SVL. FCVT leaves each valid word in the even .s lanes.
    // UZP1 gives two groups of eight, with five valid words per group.
    uzp1 z4.s, z0.s, z1.s
    uzp1 z5.s, z2.s, z3.s
    compact z4.s, p2, z4.s
    compact z5.s, p2, z5.s
    .endif
#if P22_STREAM
    .if p15_t8
    P22_CONSUME \lane
    .endif
#endif
    lsl z6.s, z4.s, #1
    lsl z7.s, z5.s, #1
    umax z28.s, p3/m, z28.s, z6.s
    umax z29.s, p3/m, z29.s, z7.s
#if CFD_P14
    .if p14_write
    prfm pstl1keep, [x6, #p14_write]
    .endif
#endif
#if P22_STORE
    .if p15_t8
    splice z4.s,p3,z4.s,z5.s
    ext z5.b,z5.b,z5.b,#24
    st1w {z4.s},p4,[x6]
    st1w {z5.s},p5,[x6,#1,mul vl]
    .else
#endif
    st1w {z4.s}, p3, [x6]
    st1w {z5.s}, p3, [x6, x20, lsl #2]
#if P22_STORE
    .endif
#endif
    .else
    lsl z4.d, z0.d, #33
    umax z28.d, p0/m, z28.d, z4.d
    lsl z5.d, z1.d, #33
    umax z29.d, p0/m, z29.d, z5.d
    lsl z6.d, z2.d, #33
    umax z30.d, p0/m, z30.d, z6.d
    lsl z7.d, z3.d, #33
    umax z31.d, p0/m, z31.d, z7.d
    st1w {z0.d}, p0, [x6]
    st1w {z1.d}, p0, [x6, x19, lsl #2]
    st1w {z2.d}, p0, [x6, x20, lsl #2]
    st1w {z3.d}, p0, [x6, x21, lsl #2]
    .endif
    add x6, x6, #80
    .endif
.endm

// Overlapped step: compute one k-row into target tiles (dst_base=0 or 4)
// AND export lane `lane` from source tiles (src_base=4 or 0) with fused FP32 validation!
.macro P6_OVERLAP_STEP dst_base, src_base, lane, a, b, c, d, index=
    .if !p12_load
    .if p9_levels && p9_addr
    P6_LOAD_ROW \dst_base, \index
    .else
    P6_LOAD_ROW 0, \index
    .endif
    .endif
    .if \dst_base == 0
        fmopa za0.d, p0/m, p0/m, \a\().d, z4.d
        fmopa za1.d, p0/m, p0/m, \b\().d, z5.d
        fmopa za2.d, p0/m, p0/m, \c\().d, z6.d
        fmopa za3.d, p0/m, p0/m, \d\().d, z7.d
    .else
        fmopa za4.d, p0/m, p0/m, \a\().d, z4.d
        fmopa za5.d, p0/m, p0/m, \b\().d, z5.d
        fmopa za6.d, p0/m, p0/m, \c\().d, z6.d
        fmopa za7.d, p0/m, p0/m, \d\().d, z7.d
    .endif
    .if p12_load
    // Consume the current row before reusing z4..7. P6_EDGE_BEGIN
    // resolves the next bank (including padding) only when w14 != 0.
    .if \lane == 0
    P6_LOAD_ROW \dst_base, x19
    .elseif \lane == 1
    P6_LOAD_ROW \dst_base, x20
    .elseif \lane == 2
    P6_LOAD_ROW \dst_base, x21
    .elseif \lane == 3
    P6_LOAD_ROW \dst_base, x22
    .else
    cbz w14, .Lno_next\@
    P6_LOAD_ROW \src_base
.Lno_next\@:
    .endif
    .endif
    P6_EXPORT_COLUMN \src_base, \lane
.endm

.macro P6_EXPORT_COLUMN src_base, lane
    .if p12_delay && (\lane > 0)
    P12_COMMIT
    .endif
    mov w12, #\lane
    .if \src_base == 0
        mov z0.d, p0/m, za0v.d[w12, 0]
        mov z1.d, p0/m, za1v.d[w12, 0]
        mov z2.d, p0/m, za2v.d[w12, 0]
        mov z3.d, p0/m, za3v.d[w12, 0]
    .else
        mov z0.d, p0/m, za4v.d[w12, 0]
        mov z1.d, p0/m, za5v.d[w12, 0]
        mov z2.d, p0/m, za6v.d[w12, 0]
        mov z3.d, p0/m, za7v.d[w12, 0]
    .endif
    P6_STORE_F32_CHECKED \lane
.endm

.macro P6_DRAIN_F32_VAL src_base
    .irp lane,0,1,2,3,4
        P6_EXPORT_COLUMN \src_base, \lane
    .endr
.endm

// A1: x7..10 and x11/13/15/16 alternate with the two ZA banks.
// Resolve padding before prefetching. Only the intra-side lookahead
// advances x5. Cross-side and next-slice hints never consume a slot.
#if CFD_P14
.set p14_ahead, 0
.set p14_write, 0
#if P15_HALF
.set p15_t8, 0
#endif
#else
#define p14_ahead 0
#define p14_write 0
#endif
.macro P9_ADDR bank, hint
    .if p14_ahead > 1
    // Each side owns 32 sentinel words after its final slot. Even at a
    // level transition the lookahead stays within this side of the plan.
    .irp pos,0,4,8,12
    ldr w12, [x5, #(p14_ahead*16+\pos)]
    cmn w12, #1
#if P22_OFF
    .if p15_t8
    add x12, x12, x4
    .else
#endif
    madd x12, x12, x23, x4
#if P22_OFF
    .endif
#endif
    csel x12, x17, x12, eq
    prfm pldl1keep, [x12]
#if P15_HALF
    .if p15_t8
    // Lighter source hints; actual loads and output hints are unchanged.
    prfm pldl1keep, [x12, #128]
    .else
#endif
    prfm pldl1keep, [x12, #64]
    prfm pldl1keep, [x12, #128]
    prfm pldl1keep, [x12, #192]
#if P15_HALF
    .endif
#endif
    .endr
    .endif
    .if \bank == 0
    ldp w7, w8, [x5]
    ldp w9, w10, [x5, #8]
    .irp r,7,8,9,10
        P9_SLOT \r, \hint
    .endr
    .else
    ldp w11, w13, [x5]
    ldp w15, w16, [x5, #8]
    .irp r,11,13,15,16
        P9_SLOT \r, \hint
    .endr
    .endif
    add x5, x5, #16
.endm

.macro P9_SLOT r, hint
    cmn w\r, #1
#if P22_OFF
    .if p15_t8
    add x\r, x\r, x4
    .else
#endif
    madd x\r, x\r, x23, x4
#if P22_OFF
    .endif
#endif
    csel x\r, x17, x\r, eq
    .if \hint && ((p14_ahead == 0) || (p14_ahead == 1))
    prfm pldl1keep, [x\r]
    prfm pldl1keep, [x\r, #128]
    .if p14_ahead == 1
    prfm pldl1keep, [x\r, #64]
    prfm pldl1keep, [x\r, #192]
    .endif
    .endif
.endm

.macro P6_EDGE_BEGIN bank, first=0
    .if p9_levels && p9_addr
    .if \first
    P9_ADDR \bank, 0
    .endif
    subs w14, w14, #1
    b.eq .Lno_hint\@
    P9_ADDR (4-\bank), 1
.Lno_hint\@:
    .else
    P6_DECODE_4_SLOTS
    sub w14, w14, #1
    P6_PREFETCH_NEXT_EDGE
    .endif
.endm

// A2: w27 indicates a deferred L group (1 = ZA0..3, 2 = ZA4..7).
// U0 exports that group into L's stream before switching to its own.
.macro P9_FINISH_L side
    .if p9_bridge && (\side == 2)
    cbz w27, .Lsame_side\@
    str x6, [sp, #8]
    mov x6, x26
    mov w27, wzr
.Lsame_side\@:
    .endif
.endm

// Process w14 edges of one slice. side 1/2 denote L/U in P6_LEVELS.
.macro P6_PROCESS_SLICE_EDGES side=0, rhs=0
    cbz w14, .Lp6_pse_done\@
    .if p9_bridge && (\side == 2)
    cbz w27, .Lstart_plain\@
    mov x26, x6
    ldr x6, [sp, #8]
    .if p9_addr
    tbz w27, #0, .Lfirst_zero\@
    P9_ADDR 4, 0
    .if p12_load
    P6_LOAD_ROW 4
    .endif
    b .Lstart_four\@
.Lfirst_zero\@:
    P9_ADDR 0, 0
    .if p12_load
    P6_LOAD_ROW 0
    .endif
    .else
    tbnz w27, #0, .Lstart_four\@
    .endif
    b .Lstart_zero\@
.Lstart_plain\@:
    .endif
    .if \rhs == 2
    .if \side == 2
    ldur w3, [x1, #-4]
    cbnz w3, .Lregular_first\@
    .endif
    P9_FIRST_SIX \side
    .if \side == 2
    b .Lp6_pse_pp\@
.Lregular_first\@:
    .endif
    .endif
    .if (\rhs != 2) || (\side == 2)
    P6_EDGE_BEGIN 0, 1
    zero {za0.d, za1.d, za2.d, za3.d}
    P6_PACK_ROW_03 z8,  z9,  z10, z11
    P6_PACK_ROW_03 z12, z13, z14, z15, x19
    P6_PACK_ROW_03 z16, z17, z18, z19, x20
    P6_PACK_ROW_03 z20, z21, z22, z23, x21
    P6_PACK_ROW_03 z24, z25, z26, z27, x22
    .if p12_load
    cbz w14, .Lp6_pse_drain03\@
    P6_LOAD_ROW 4
    .endif
    .endif
.Lp6_pse_pp\@:
    cbz w14, .Lp6_pse_drain03\@
.Lstart_four\@:
    P6_EDGE_BEGIN 4
    zero {za4.d, za5.d, za6.d, za7.d}
    P6_OVERLAP_STEP 4, 0, 0, z8,  z9,  z10, z11
    P6_OVERLAP_STEP 4, 0, 1, z12, z13, z14, z15, x19
    P6_OVERLAP_STEP 4, 0, 2, z16, z17, z18, z19, x20
    P6_OVERLAP_STEP 4, 0, 3, z20, z21, z22, z23, x21
    P6_OVERLAP_STEP 4, 0, 4, z24, z25, z26, z27, x22
    P9_FINISH_L \side
    cbz w14, .Lp6_pse_drain47\@
.Lstart_zero\@:
    P6_EDGE_BEGIN 0
    zero {za0.d, za1.d, za2.d, za3.d}
    P6_OVERLAP_STEP 0, 4, 0, z8,  z9,  z10, z11
    P6_OVERLAP_STEP 0, 4, 1, z12, z13, z14, z15, x19
    P6_OVERLAP_STEP 0, 4, 2, z16, z17, z18, z19, x20
    P6_OVERLAP_STEP 0, 4, 3, z20, z21, z22, z23, x21
    P6_OVERLAP_STEP 0, 4, 4, z24, z25, z26, z27, x22
    P9_FINISH_L \side
    b .Lp6_pse_pp\@
.Lp6_pse_drain03\@:
    .if p9_bridge && (\side == 1)
    cbz w27, .Ldrain0\@
    mov w27, #1
    b .Lp6_pse_done\@
.Ldrain0\@:
    .endif
    .if \rhs == 1
    .if \side == 1
    ldur w12, [x2, #-4]
    cbnz w12, .Lplain0\@
    .endif
    // Reserve the last output group. x6 survives until the common drain.
    mov w27, #0
    add x6, x6, #400
    b .Lp6_pse_done\@
.Lplain0\@:
    .endif
    P6_DRAIN_F32_VAL 0
    b .Lp6_pse_done\@
.Lp6_pse_drain47\@:
    .if p9_bridge && (\side == 1)
    cbz w27, .Ldrain4\@
    mov w27, #2
    b .Lp6_pse_done\@
.Ldrain4\@:
    .endif
    .if \rhs == 1
    .if \side == 1
    ldur w12, [x2, #-4]
    cbnz w12, .Lplain4\@
    .endif
    // Reserve the last output group. x6 survives until the common drain.
    mov w27, #4
    add x6, x6, #400
    b .Lp6_pse_done\@
.Lplain4\@:
    .endif
    P6_DRAIN_F32_VAL 4
.Lp6_pse_done\@:
.endm

// ============================================================================
// int sme_p6_build_sell4_fused_val(const SmeP34Sell4BuildArgs *args);
// FP32 SELL-4 build with 8-tile ping-pong + prefetch + fused FP32 finite check.
// ============================================================================
.global sme_p6_build_sell4_fused_val
.type sme_p6_build_sell4_fused_val,%function
sme_p6_build_sell4_fused_val:
    P6_PREP_SAVE
    ldr x1, [x0, #P34B_SLICE_CELL]
    ldr x2, [x0, #P34B_SLICE_DEG]
    ldr x3, [x0, #P34B_DINV]
    ldr x4, [x0, #P34B_SRC_BLK]
    ldr x5, [x0, #P34B_EDGE_SLOTS]
    ldr x6, [x0, #P34B_DST_BLK]
    ldr x0, [x0, #P34B_N_SLICES]
    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200
    adrp x17, .Lp6_zero_block
    add x17, x17, :lo12:.Lp6_zero_block
    dup z28.d, #0
    dup z29.d, #0
    dup z30.d, #0
    dup z31.d, #0
    cbz x0, .Lp6fv_done
.Lp6fv_slice:
    ldr w7, [x1], #4
    ldr w14, [x2], #4
    cbz w14, .Lp6fv_next
    madd x24, x7, x23, x3
    P6_LOAD_4_DINV x24
    P6_PROCESS_SLICE_EDGES
.Lp6fv_next:
    subs x0, x0, #1
    b.ne .Lp6fv_slice
.Lp6fv_done:
    P6_PREP_RETURN_FINITE
.size sme_p6_build_sell4_fused_val, .-sme_p6_build_sell4_fused_val

// ============================================================================
// int sme_p6_build_sell4_lu_fused(const SmeP6FusedLuArgs *args);
// Single-pass L+U SELL-4 FP32 build: loads chunk-local L1 dinv ONCE per slice
// for BOTH L and U edges, with 8-tile ping-pong + prefetch + fused validation!
// ============================================================================
.global sme_p6_build_sell4_lu_fused
.type sme_p6_build_sell4_lu_fused,%function
sme_p6_build_sell4_lu_fused:
    P6_PREP_SAVE
    mov x28, x0                         // args
    ldr x0,  [x28, #P6LU_N_SLICES]
    ldr x1,  [x28, #P6LU_L_DEG]
    ldr x2,  [x28, #P6LU_U_DEG]
    ldr x24, [x28, #P6LU_DINV_CHUNK]    // contiguous chunk dinv (+800 per slice)
    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200
    adrp x17, .Lp6_zero_block
    add x17, x17, :lo12:.Lp6_zero_block
    dup z28.d, #0
    dup z29.d, #0
    dup z30.d, #0
    dup z31.d, #0
    cbz x0, .Lp6lu_done

    // Spill mutable L/U stream cursors on stack? No, keep them in [sp-32]!
    sub sp, sp, #32
    ldr x4, [x28, #P6LU_L_SLOTS]
    ldr x5, [x28, #P6LU_L_DST_BLK]
    ldr x6, [x28, #P6LU_U_SLOTS]
    ldr x7, [x28, #P6LU_U_DST_BLK]
    stp x4, x5, [sp, #0]
    stp x6, x7, [sp, #16]

.Lp6lu_slice:
    ldr w3, [x1], #4                    // l_deg
    ldr w14, [x2], #4                   // u_deg
    orr w7, w3, w14
    cbz w7, .Lp6lu_next
    // Load dinv[c0..c0+3] ONCE into z8..z27 from L1 chunk buffer!
    P6_LOAD_4_DINV x24

    // 1) Process L edges
    cbz w3, .Lp6lu_do_u
    str x14, [sp, #-16]!                // save u_deg
    mov w14, w3
    ldr x4, [x28, #P6LU_L_SRC_BLK]
    ldp x5, x6, [sp, #16]               // l_slots, l_dst
    P6_PROCESS_SLICE_EDGES
    stp x5, x6, [sp, #16]
    ldr x14, [sp], #16                  // restore u_deg

.Lp6lu_do_u:
    // 2) Immediately process U edges using the EXACT SAME z8..z27!
    cbz w14, .Lp6lu_next
    ldr x4, [x28, #P6LU_U_SRC_BLK]
    ldp x5, x6, [sp, #16]               // u_slots, u_dst
    P6_PROCESS_SLICE_EDGES
    stp x5, x6, [sp, #16]

.Lp6lu_next:
    add x24, x24, #800                  // next slice's 4 dinv blocks in L1 chunk
    subs x0, x0, #1
    b.ne .Lp6lu_slice

    add sp, sp, #32
.Lp6lu_done:
    P6_PREP_RETURN_FINITE
.size sme_p6_build_sell4_lu_fused, .-sme_p6_build_sell4_lu_fused

// ============================================================================
// sve_p6_factor_inv8_gather_v2:
// - 5 independent row base pointers (x7..x11) to break serial add chain
// - Specialized cell_map + d_slots prefetch without inner cbz chains
// - Write prefetch on cold p->dinv (+1600 B ahead)
// ============================================================================
.macro P6_PF_ROW_V2 m, distance
    .if \distance
    ldr w9, [x3, #(4*(\distance + \m))]
    add x9, x1, x9
    .else
    ldr w9, [x3, #(64 + 4*\m)]
    ldr w9, [x2, x9, lsl #2]
    madd x9, x9, x16, x1
    .endif
    prfm pldl1keep, [x9]
    prfm pldl1keep, [x9, #64]
    prfm pldl1keep, [x9, #128]
    prfm pldl1keep, [x9, #192]
.endm

// Nonzero distance: x3 points to 32-bit byte offsets for this topology.
#if CFD_P16
#include "cfd_bsr_sme_p16_io.inc"
#endif
.macro P6_GATHER_V2 name, write_prefetch, distance=0, stagger=0, io=0
.global \name
.type \name,%function
\name:
    fmov x14, d0
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp d8,  d9,  [sp, #80]
    stp d10, d11, [sp, #96]
    stp d12, d13, [sp, #112]
    stp d14, d15, [sp, #128]

    .if \io
    smstart
    ptrue p3.d, vl5
    mov w12, wzr
    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    .endif
    ptrue p0.d, all
    mov x15, #0x7ff0000000000000
    mov x16, #200
    dup z30.d, x15
    cbz x0, .Lp6g2_done\@
    .if !\distance
    cbz x3, .Lp6g2_fallback_gen\@
    cbz x2, .Lp6g2_fallback_gen\@
    .endif

#if P16_ALIGN
    .if \io
    .p2align 6
    .endif
#endif
#if P22_INV
    .if \io
    P22_NEXT_DIAG 0
    .endif
#endif
.Lp6g2_fast_batch\@:
    .if \distance
    cmp x0, #\distance
    .else
    cmp x0, #16
    .endif
    b.le .Lp6g2_nopf\@
    .irp row,0,1,2,3,4,5,6,7
        P6_PF_ROW_V2 \row, \distance
    .endr
    .if (\distance == 8) || (\distance == 24)
.Lp6g2_nopf\@:
    cmp x0, #16
    b.le .Lp6g2_nowrite\@
    .endif
    .if \write_prefetch
    prfm pstl1strm, [x4, #1600]
    prfm pstl1strm, [x4, #2048]
    prfm pstl1strm, [x4, #2560]
    prfm pstl1strm, [x4, #3072]
    .endif
    .if (\distance == 8) || (\distance == 24)
.Lp6g2_nowrite\@:
    .else
.Lp6g2_nopf\@:
    .endif
    .if \io & 1
    P16_LOAD
#if P22_INV
    cmp x0,#8
    b.ls .Lend22\@
    P22_NEXT_DIAG 32
.Lend22\@:
#endif
    .else
    ld1w {z31.d}, p0/z, [x3]
    .if !\distance
    ld1w {z31.d}, p0/z, [x2, z31.d, uxtw #2]
    dup z26.d, x16
    mul z31.d, p0/m, z31.d, z26.d
    .endif

    // 5 independent base pointers (one per row of the 5x5 block)
    mov x7,  x1
    add x8,  x1, #40
    add x9,  x1, #80
    add x10, x1, #120
    add x11, x1, #160
    ld1d {z0.d},  p0/z, [x7,  z31.d]; ld1d {z5.d},  p0/z, [x8,  z31.d]; ld1d {z10.d}, p0/z, [x9,  z31.d]; ld1d {z15.d}, p0/z, [x10, z31.d]; ld1d {z20.d}, p0/z, [x11, z31.d]
    add x7,  x7,  #8; add x8,  x8,  #8; add x9,  x9,  #8; add x10, x10, #8; add x11, x11, #8
    ld1d {z1.d},  p0/z, [x7,  z31.d]; ld1d {z6.d},  p0/z, [x8,  z31.d]; ld1d {z11.d}, p0/z, [x9,  z31.d]; ld1d {z16.d}, p0/z, [x10, z31.d]; ld1d {z21.d}, p0/z, [x11, z31.d]
    add x7,  x7,  #8; add x8,  x8,  #8; add x9,  x9,  #8; add x10, x10, #8; add x11, x11, #8
    ld1d {z2.d},  p0/z, [x7,  z31.d]; ld1d {z7.d},  p0/z, [x8,  z31.d]; ld1d {z12.d}, p0/z, [x9,  z31.d]; ld1d {z17.d}, p0/z, [x10, z31.d]; ld1d {z22.d}, p0/z, [x11, z31.d]
    add x7,  x7,  #8; add x8,  x8,  #8; add x9,  x9,  #8; add x10, x10, #8; add x11, x11, #8
    ld1d {z3.d},  p0/z, [x7,  z31.d]; ld1d {z8.d},  p0/z, [x8,  z31.d]; ld1d {z13.d}, p0/z, [x9,  z31.d]; ld1d {z18.d}, p0/z, [x10, z31.d]; ld1d {z23.d}, p0/z, [x11, z31.d]
    add x7,  x7,  #8; add x8,  x8,  #8; add x9,  x9,  #8; add x10, x10, #8; add x11, x11, #8
    ld1d {z4.d},  p0/z, [x7,  z31.d]; ld1d {z9.d},  p0/z, [x8,  z31.d]; ld1d {z14.d}, p0/z, [x9,  z31.d]; ld1d {z19.d}, p0/z, [x10, z31.d]; ld1d {z24.d}, p0/z, [x11, z31.d]

    .endif
    P6_SVE_DNORM_AND_LU

    .if \io & 2
    .irp col,0,1,2,3,4
        P6_SVE_TRSM_COL \col
        P16_WRITE_COL \col
    .endr
    P16_STORE
    .else

    index z31.d, xzr, x16
    mov x7, x4
    .irp col,0,1,2,3,4
        .if \stagger
        // Scatter each result as soon as its last arithmetic update retires.
        add x8,  x7, #8
        add x9,  x7, #16
        add x10, x7, #24
        add x11, x7, #32
        P6_SVE_TRSM_COL \col, 1
        st1d {z25.d}, p0, [x7, z31.d]
        .else
        P6_SVE_TRSM_COL \col
        add x8,  x7, #8
        add x9,  x7, #16
        add x10, x7, #24
        add x11, x7, #32
        st1d {z25.d}, p0, [x7,  z31.d]
        st1d {z26.d}, p0, [x8,  z31.d]
        st1d {z27.d}, p0, [x9,  z31.d]
        st1d {z28.d}, p0, [x10, z31.d]
        st1d {z29.d}, p0, [x11, z31.d]
        .endif
        add x7, x7, #40
    .endr

    add x4, x4, #1600
    .endif
    add x6, x6, #16
    cbz x5, .Lp6g2_nodnorm\@
    add x5, x5, #64
.Lp6g2_nodnorm\@:
    add x3, x3, #32
    subs x0, x0, #8
    b.ne .Lp6g2_fast_batch\@
    b .Lp6g2_done\@

.Lp6g2_fallback_gen\@:
    // Restore callee-saved and tail-call general gather variant
    ldp d8,  d9,  [sp, #80]
    ldp d10, d11, [sp, #96]
    ldp d12, d13, [sp, #112]
    ldp d14, d15, [sp, #128]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    fmov d0, x14
    b sve_p6_factor_inv8_gather

.Lp6g2_done\@:
    fminv d0, p0, z30.d
    .if \io
    fmov x14, d0
    smstop
    fmov d0, x14
    .endif
    ldp d8,  d9,  [sp, #80]
    ldp d10, d11, [sp, #96]
    ldp d12, d13, [sp, #112]
    ldp d14, d15, [sp, #128]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret
.size \name, .-\name
.endm

P6_GATHER_V2 sve_p6_factor_inv8_gather_v2, 1
P6_GATHER_V2 sve_p6_factor_inv8_gather_v2_nopst, 0
#if CFD_P12_CD
P6_GATHER_V2 sve_p12_d8,      1, 8
P6_GATHER_V2 sve_p12_d16,     1, 16
P6_GATHER_V2 sve_p12_d24,     1, 24
#if P16_IO && P16_NOPST
P6_GATHER_V2 sve_p12_stagger, 0, 16, 1, P16_IO
#elif P16_IO
P6_GATHER_V2 sve_p12_stagger, 1, 16, 1, P16_IO
#elif P16_NOPST
P6_GATHER_V2 sve_p12_stagger, 0, 16, 1
#else
P6_GATHER_V2 sve_p12_stagger, 1, 16, 1
#endif
#endif


// ============================================================================
// Helper: prefetch 4 blocks at [slots_ptr..+12] with base src_reg
// ============================================================================
.macro P6_PF_4_FROM slots_reg, src_reg
    .if (p14_ahead == 0) || (p14_ahead == 1)
    ldp w11, w13, [\slots_reg]
    ldp w15, w16, [\slots_reg, #8]
    tbnz w11, #31, .Lp6_pf4_1\@
    madd x11, x11, x23, \src_reg
    prfm pldl1keep, [x11]
    prfm pldl1keep, [x11, #128]
.Lp6_pf4_1\@:
    tbnz w13, #31, .Lp6_pf4_2\@
    madd x13, x13, x23, \src_reg
    prfm pldl1keep, [x13]
    prfm pldl1keep, [x13, #128]
.Lp6_pf4_2\@:
    tbnz w15, #31, .Lp6_pf4_3\@
    madd x15, x15, x23, \src_reg
    prfm pldl1keep, [x15]
    prfm pldl1keep, [x15, #128]
.Lp6_pf4_3\@:
    tbnz w16, #31, .Lp6_pf4_done\@
    madd x16, x16, x23, \src_reg
    prfm pldl1keep, [x16]
    prfm pldl1keep, [x16, #128]
.Lp6_pf4_done\@:
    .endif
.endm

// ============================================================================
// int sme_p6_build_sell4_lu_levels(const SmeP6LuLevelsArgs *args);
// ONE single smstart..smstop across ALL levels:
// - Loads dinv[c0..c0+3] ONCE into z8..z27 for BOTH L and U of each slice
// - Cross-L/U Edge-0 prefetch (~100 cycles ahead) + intra-slice edge prefetch
// - 8-tile ping-pong with the FP32 finite check integrated into writeback
// ============================================================================
#ifdef CFD_SME_P8_KERNEL
#include "cfd_bsr_sell_b1.inc"
#include "cfd_bsr_sme_p8_prep.inc"
#if CFD_P10 || CFD_P10D
#include "cfd_bsr_sme_p10_prep.inc"
#endif
#if CFD_P10D
#include "cfd_bsr_sme_p10d_prep.inc"
#endif
#include "cfd_bsr_sme_p9_rhs.inc"
#if CFD_P9_C2 > 0
#include "cfd_bsr_sme_p9_regular.inc"
#endif
#endif
.macro P6_LEVELS entry, fused, direct=0, rhs=0
.global \entry
.type \entry,%function
\entry:
#if P22_STREAM
    .if p15_t8
    stp x29,x30,[sp,#-16]!
    .endif
#endif
    P6_PREP_SAVE
#if P22_G == 2 || P22_STREAM
    .if p15_t8
    msr fpsr,xzr
    .endif
#endif
#if CFD_P10 || CFD_P10D
    msr fpsr, xzr
#endif
    mov x28, x0
    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200
    adrp x17, .Lp6_zero_block
    add x17, x17, :lo12:.Lp6_zero_block
    dup z28.d, #0
    dup z29.d, #0
    dup z30.d, #0
    dup z31.d, #0

    .if \fused
#if CFD_P10D
    sub sp, sp, #128
    stp x1, x2, [sp, #64]       // solve args, inner_to_orig
    str xzr, [sp, #80]          // tail row cursor
    ldr x3, [x28, #P6LV_L_SCELL]
    ldr x4, [x1, #P34A_P10D_DINV]
    stp x3, x4, [sp, #96]       // p_runs_cur, kept_dinv_cur
#else
    sub sp, sp, #96
    stp x1, x2, [sp, #64]       // solve args, inner_to_orig
    str xzr, [sp, #80]          // tail row cursor
#endif
    ptrue p1.d, vl1
    .else
    sub sp, sp, #64
    .endif
    .if p9_pair
    index z0.s, #0, #1
    and z0.s, z0.s, #7
    ptrue p2.s
    cmplo p2.s, p2/z, z0.s, #5
    mov x3, #10
    whilelo p3.s, xzr, x3
#if P22_STORE
    .if p15_t8
    ptrue p4.s
    ptrue p5.s,vl4
    .endif
#endif
    .endif
    .if \rhs == 2
    ptrue p4.d, vl6
    .endif
    // [sp+0]=l_slots_cur, [sp+8]=l_dst_cur, [sp+16]=u_slots_cur, [sp+24]=u_dst_cur
    // [sp+32]=lvl_idx,    [sp+40]=levels
    ldr x0, [x28, #P6LV_LEVELS]
    str xzr, [sp, #32]
    str x0,  [sp, #40]

.Lp6lv_\@_level:
    ldp x3, x4, [sp, #32]               // x3=lvl_idx, x4=levels
    cmp x3, x4
    b.hs .Lp6lv_\@_done
    ldr x5, [x28, #P6LV_LVL_NSLICES]
    ldr w0, [x5, x3, lsl #2]            // x0 = ns (slices in this level)
    cbz x0, .Lp6lv_\@_next_level

    ldr x5, [x28, #P6LV_LVL_LSLICE]
    ldr w6, [x5, x3, lsl #2]            // l_si
    ldr x5, [x28, #P6LV_LVL_USLICE]
    ldr w7, [x5, x3, lsl #2]            // u_si
    ldr x5, [x28, #P6LV_LVL_LEDGE]
    ldr w8, [x5, x3, lsl #2]            // l_ep (in blocks = 4*edges)
    ldr x5, [x28, #P6LV_LVL_UEDGE]
    ldr w9, [x5, x3, lsl #2]            // u_ep (in blocks = 4*edges)

    .if \fused
    ldr x11, [sp, #64]
    .if p9_c1
    ldr x24, [x11, #P34A_LEVEL_PTR]
    .endif
    ldr x11, [x11, #P34A_L_SLICE_COL]
    add x11, x11, x8, lsl #2
    str x11, [sp, #48]
    .endif
    .if \fused && p9_c1
    ldr w24, [x24, x3, lsl #2]
    .else
    ldr x24, [x28, #P6LV_L_SCELL]
    add x24, x24, x6, lsl #2            // l_scell_cur
    .endif
    ldr x1,  [x28, #P6LV_L_DEG]
    add x1,  x1,  x6, lsl #2            // l_deg_cur
    ldr x2,  [x28, #P6LV_U_DEG]
    add x2,  x2,  x7, lsl #2            // u_deg_cur

    mov x10, #100                       // 25 floats * 4 B = 100 B per block
    ldr x11, [x28, #P6LV_L_SLOTS]
    add x11, x11, x8, lsl #2            // l_slots_cur
    ldr x12, [x28, #P6LV_L_DST_BLK]
    madd x12, x8, x10, x12              // l_dst_cur
    stp x11, x12, [sp, #0]

    ldr x11, [x28, #P6LV_U_SLOTS]
    add x11, x11, x9, lsl #2            // u_slots_cur
    ldr x12, [x28, #P6LV_U_DST_BLK]
    madd x12, x9, x10, x12              // u_dst_cur
    stp x11, x12, [sp, #16]

#if CFD_P10D
    .if \direct == 2
.Lp10d_run\@:
    ldr x7, [sp, #96]
    ldr w8, [x7], #4
    str x7, [sp, #96]
    lsr w7, w8, #30
    and w8, w8, #0x3fffffff
    sub x0, x0, x8
    str x0, [sp, #88]
    mov x0, x8
    cbnz w7, .Lp10d_cold\@
    .endif
#endif
#if CFD_P9_C2 > 0
    .if \direct == 2
.Lsegment\@:
    ldr x7, [x28, #P6LV_L_DEG]
    sub x7, x1, x7
    ldr x8, [x28, #P6LV_L_SCELL]
    ldr w7, [x8, x7]
    and w8, w7, #0x7fffffff
    sub x0, x0, x8
    str x0, [sp, #88]
    mov x0, x8
    tbz w7, #31, .Lp6lv_\@_slice
    add x1, x1, x0, lsl #2
    add x2, x2, x0, lsl #2
.Lregular\@:
    P9_REG_SLICE
    subs x0, x0, #1
    b.ne .Lregular\@
    b .Lsegment_end\@
    .endif
#endif
#if P16_ALIGN
    .if p15_t8
    .p2align 6
    .endif
#endif
.Lp6lv_\@_slice:
#if CFD_P10
    .if \direct == 2
    P10_SLICE
    .else
#endif
    .if \fused && p9_c1
    mov w7, w24
    add w24, w24, #4
    .else
    ldr w7,  [x24], #4                  // c0
    .endif
    ldr w3,  [x1], #4                   // l_deg
    ldr w14, [x2], #4                   // u_deg
    .if \fused
    ldr x11, [sp, #8]
    str x11, [sp, #56]          // start of this slice's Lbar
    .else
    orr w8, w3, w14
    cbz w8, .Lp6lv_\@_next_slice

    .endif
#if P16_RHS
    .if p15_t8
    // Issue hints for the current four valid rows before either side.
    // No speculative reads beyond the end of a window or a short level.
    ldp x8, x9, [sp, #64]
    add x9, x9, x7, lsl #2
    ldr x8, [x8, #P34A_RHS]
    mov x10, #40
    .irp pos,0,4,8,12
        ldr w11, [x9, #\pos]
        madd x11, x11, x10, x8
        prfm pldl1keep, [x11]
        prfm pldl1keep, [x11, #32]
    .endr
    .endif
#endif
#if P22_STREAM
    .if p15_t8
    P22_BEGIN
    .endif
#endif
    // Load dinv[c0..c0+3] ONCE into z8..z27!
    ldr x8, [x28, #P6LV_DINV]
    madd x8, x7, x23, x8
    P6_LOAD_4_DINV x8

    .if \rhs
    orr w8, w3, w14
    cbz w8, .Lp6lv_\@_isolated
    .endif
    // Prefetch U Edge 0 (~100 cycles ahead) before running L edges!
    cbz w14, .Lp6lv_\@_do_l
    ldr x5, [sp, #16]                   // u_slots_cur
    ldr x4, [x28, #P6LV_U_SRC_BLK]
    P6_PF_4_FROM x5, x4

.Lp6lv_\@_do_l:
    .if p9_bridge
    mov w27, wzr
    cbz w3, .Lp6lv_\@_do_u
    mov w27, w14
    .else
    cbz w3, .Lp6lv_\@_do_u
    .endif
    str x14, [sp, #-16]!                // save u_deg
    mov w14, w3
    ldr x4, [x28, #P6LV_L_SRC_BLK]
    ldp x5, x6, [sp, #16]               // l_slots_cur, l_dst_cur
    P6_PROCESS_SLICE_EDGES 1, \rhs
    stp x5, x6, [sp, #16]
    ldr x14, [sp], #16                  // restore u_deg

.Lp6lv_\@_do_u:
    // x0 includes this slice. A more distant hint must stay in this
    // level, and each intervening edge group accounts for four slots.
#if CFD_P9_DISTANCE == 2 || CFD_P9_DISTANCE == 4
    cmp x0, #CFD_P9_DISTANCE
    b.ls .Lp6lv_\@_run_u
    ldr w3, [x1, #((CFD_P9_DISTANCE-1)*4)]
    cbz w3, .Lp6lv_\@_run_u
    ldr x5, [sp, #0]
    ldr w3, [x1]
#if CFD_P9_DISTANCE == 4
    ldp w7, w8, [x1, #4]
    add x3, x3, x7
    add x3, x3, x8
#endif
    add x5, x5, x3, lsl #4
#else
    cmp x0, #1
    b.le .Lp6lv_\@_run_u
    ldr w3, [x1]                        // next slice's l_deg
    cbz w3, .Lp6lv_\@_run_u
    ldr x5, [sp, #0]                    // l_slots_cur (already at next slice!)
#endif
    ldr x4, [x28, #P6LV_L_SRC_BLK]
    P6_PF_4_FROM x5, x4

.Lp6lv_\@_run_u:
    cbz w14, .Lp6lv_\@_next_slice
    ldr x4, [x28, #P6LV_U_SRC_BLK]
    ldp x5, x6, [sp, #16]               // u_slots_cur, u_dst_cur
    P6_PROCESS_SLICE_EDGES 2, \rhs
    stp x5, x6, [sp, #16]

.Lp6lv_\@_next_slice:
    .if \rhs == 1
    sub x6, x6, #400
    P9_LOAD_RHS 64
    cbnz w27, .Lp6lv_\@_bank4
    P9_DRAIN_G 0
    b .Lp6lv_\@_advance
.Lp6lv_\@_bank4:
    P9_DRAIN_G 4
    .endif
    .if \rhs
    b .Lp6lv_\@_advance
.Lp6lv_\@_isolated:
    .endif
    .if \fused
    P8_FORWARD_SLICE \direct
    .endif
#if CFD_P10
    .endif
#endif
.Lp6lv_\@_advance:
    subs x0, x0, #1
    b.ne .Lp6lv_\@_slice

#if CFD_P10D
    .if \direct == 2
.Lp10d_run_end\@:
    ldr x0, [sp, #88]
    cbnz x0, .Lp10d_run\@
    .endif
#endif
#if CFD_P9_C2 > 0
    .if \direct == 2
.Lsegment_end\@:
    ldr x0, [sp, #88]
    cbnz x0, .Lsegment\@
    .endif
#endif
.Lp6lv_\@_next_level:
    .if \fused
#if CFD_P10 >= 5
    .if \direct == 2
#if CFD_P10 == 6
    P8_FORWARD_TAIL 3
#endif
    .else
    P8_FORWARD_TAIL \direct
    .endif
#else
    P8_FORWARD_TAIL \direct
#endif
    .endif
    ldr x3, [sp, #32]
    add x3, x3, #1
    str x3, [sp, #32]
    b .Lp6lv_\@_level

.Lp6lv_\@_done:
    .if \fused
#if CFD_P10D
    add sp, sp, #128
#else
    add sp, sp, #96
#endif
    .else
    add sp, sp, #64
    .endif
#if P22_STREAM
    .if p15_t8
    ldp x29,x30,[sp,#144]
    .endif
#endif
    P6_PREP_RETURN_FINITE
#if CFD_P10D
    .if \direct == 2
.Lp10d_cold\@:
    cmp w7, #2
    b.eq .Lp10d_m2\@
    b.hi .Lp10d_m3\@
.Lp10d_m1\@:
    P10D_PREP_M1_SLICE
    subs x0, x0, #1
    b.ne .Lp10d_m1\@
    b .Lp10d_run_end\@
.Lp10d_m2\@:
    P10D_PREP_M2_SLICE
    subs x0, x0, #1
    b.ne .Lp10d_m2\@
    b .Lp10d_run_end\@
.Lp10d_m3\@:
    P10D_PREP_M3_SLICE
    subs x0, x0, #1
    b.ne .Lp10d_m3\@
    b .Lp10d_run_end\@
    .endif
#endif
.size \entry, .-\entry

.endm
.set p9_levels, 1
P6_LEVELS sme_p6_build_sell4_lu_levels, 0
#ifdef CFD_SME_P8_KERNEL
P6_LEVELS sme_p8_transform_forward, 1
P6_LEVELS sme_p8_transform_direct, 1, 1
P6_LEVELS sme_p8_transform_g, 1, 2, CFD_P9_B2
#if CFD_P12
#if CFD_P9 != 7 || !CFD_P9_C1 || !CFD_SME_P34_FP32
#error Phase 12 requires the paired FP32 9C1 transform
#endif
.set p12_load, 1
P6_LEVELS sme_p12_load, 1, 2
.set p12_delay, 1
P6_LEVELS sme_p12_both, 1, 2
.set p12_load, 0
P6_LEVELS sme_p12_store, 1, 2
.set p12_delay, 0
#if CFD_P13
.set p13_format, 1
P6_LEVELS sme_p13_trn, 1, 2
.set p13_format, 2
P6_LEVELS sme_p13_narrow, 1, 2
#if CFD_P14
.set p14_ahead, 1
P6_LEVELS sme_p14_t1, 1, 2
.set p14_ahead, 2
P6_LEVELS sme_p14_t2, 1, 2
.set p14_ahead, 4
P6_LEVELS sme_p14_t3, 1, 2
.set p14_ahead, 8
P6_LEVELS sme_p14_t4, 1, 2
.set p14_write, 1200
.set p14_ahead, 4
P6_LEVELS sme_p14_t5, 1, 2
.set p14_write, 0
.set p14_ahead, -1
P6_LEVELS sme_p14_t6, 1, 2
.set p14_ahead, 0
.set p14_write, 1200
P6_LEVELS sme_p14_t7, 1, 2
.set p14_ahead, 2
#if P15_HALF
.set p15_t8, 1
#endif
#if P22_LOAD
.set p12_load, 1
#if P22_DELAY
.set p12_delay, 1
#endif
#endif
#if P22_INV
.balign 16
.space 8
#endif
P6_LEVELS sme_p14_t8, 1, 2
#if P22_LOAD
.set p12_load, 0
.set p12_delay, 0
#endif
#if P15_HALF
.set p15_t8, 0
#endif
.set p14_ahead, 8
P6_LEVELS sme_p14_t9, 1, 2
.set p14_ahead, 4
.set p14_write, 400
P6_LEVELS sme_p14_t10, 1, 2
.set p14_write, 800
P6_LEVELS sme_p14_t11, 1, 2
.set p14_write, 1600
P6_LEVELS sme_p14_t12, 1, 2
.set p14_write, 2400
P6_LEVELS sme_p14_t13, 1, 2
.set p14_write, 3200
P6_LEVELS sme_p14_t14, 1, 2
.set p14_write, 4800
P6_LEVELS sme_p14_t15, 1, 2
.set p14_ahead, 0
.set p14_write, 0
#endif
.set p13_format, 0
#endif
#endif
#endif
.set p9_levels, 0

.pushsection .rodata
.balign 64
.Lp6_zero_block:
    .zero 200
.popsection

.section .note.GNU-stack,"",%progbits

.text
// Copy accessible lanes only. x3 optionally maps packed rows to original rows.
.macro P7_COPY_ONE pack, z, logical
    madd x5, \logical, x7, x8
    .if \pack
        ld1d {\z\().d}, p0/z, [x5]
        st1d {\z\().d}, p0, [x9]
    .else
        ld1d {\z\().d}, p0/z, [x9]
        st1d {\z\().d}, p0, [x5]
    .endif
    add x9, x9, #64
.endm

.macro P7_COPY_ROWS name, pack
.global \name
.type \name, %function
\name:
    ptrue p0.d, vl5
    mov x7, #40
    .if \pack
        mov x8, x1
        mov x9, x0
    .else
        mov x8, x0
        mov x9, x1
    .endif
    cbz x3, .Lp7_linear_\@
.Lp7_group_\@:
    cmp x2, #4
    b.lo .Lp7_tail_\@
    ldp w10, w11, [x3]
    ldp w12, w13, [x3, #8]
    add x3, x3, #16
    P7_COPY_ONE \pack, z0, x10
    P7_COPY_ONE \pack, z1, x11
    P7_COPY_ONE \pack, z2, x12
    P7_COPY_ONE \pack, z3, x13
    sub x2, x2, #4
    b .Lp7_group_\@
.Lp7_tail_\@:
    cbz x2, .Lp7_copy_end_\@
    ldr w10, [x3], #4
    P7_COPY_ONE \pack, z0, x10
    sub x2, x2, #1
    b .Lp7_tail_\@
.Lp7_linear_\@:
    mov x10, #0
    cbz x2, .Lp7_copy_end_\@
.Lp7_linear_loop_\@:
    P7_COPY_ONE \pack, z0, x10
    add x10, x10, #1
    cmp x10, x2
    b.lo .Lp7_linear_loop_\@
.Lp7_copy_end_\@:
    ret
.size \name, .-\name
.endm

P7_COPY_ROWS sve_p7_pack, 1
P7_COPY_ROWS sve_p7_unpack, 0

// Load source rows and form D^{-1} times one block. The same five
// inverse columns stay live across both row streams.
.macro P7CSR_MUL tile, edge
    mov x11, \edge
    cbz x6, .Lp7csr_dense_\@
    ldr w11, [x6, \edge, lsl #2]
.Lp7csr_dense_\@:
    madd x11, x11, x23, x5
    ld1d {z0.d}, p0/z, [x11]
    ld1d {z1.d}, p0/z, [x11, x19, lsl #3]
    ld1d {z2.d}, p0/z, [x11, x20, lsl #3]
    ld1d {z3.d}, p0/z, [x11, x21, lsl #3]
    ld1d {z4.d}, p0/z, [x11, x22, lsl #3]
    fmopa \tile\().d, p0/m, p0/m, z8.d, z0.d
    fmopa \tile\().d, p0/m, p0/m, z9.d, z1.d
    fmopa \tile\().d, p0/m, p0/m, z10.d, z2.d
    fmopa \tile\().d, p0/m, p0/m, z11.d, z3.d
    fmopa \tile\().d, p0/m, p0/m, z12.d, z4.d
.endm

.macro P7CSR_STORE tile, edge, acc
    madd x11, \edge, x24, x7
    mov w12, wzr
    .rept 5
        mov z0.d, p0/m, \tile\()v.d[w12, 0]
        fcvt z0.s, p0/m, z0.d
        lsl z1.d, z0.d, #33
        umax \acc\().d, p0/m, \acc\().d, z1.d
        st1w {z0.d}, p0, [x11]
        add x11, x11, #20
        add w12, w12, #1
    .endr
.endm

.macro P7CSR_SIDE side, row
    add x4, x28, #\side
    ldp x5, x6, [x4, #P7CSR_SLOTS]
    mov x7, x6
    mov x6, x5
    ldp x4, x5, [x4]
    add x4, x4, \row, lsl #2
    ldp w8, w9, [x4]
    cmp x8, x9
    b.hs .Lp7csr_side_end_\@
.Lp7csr_group_\@:
    add x13, x8, #1
    add x14, x8, #2
    add x15, x8, #3
    zero {za0.d, za1.d, za2.d, za3.d}
    P7CSR_MUL za0, x8
    cmp x13, x9
    b.hs .Lp7csr_one_\@
    P7CSR_MUL za1, x13
    cmp x14, x9
    b.hs .Lp7csr_two_\@
    P7CSR_MUL za2, x14
    cmp x15, x9
    b.hs .Lp7csr_three_\@
    P7CSR_MUL za3, x15
    P7CSR_STORE za3, x15, z31
.Lp7csr_three_\@:
    P7CSR_STORE za2, x14, z30
.Lp7csr_two_\@:
    P7CSR_STORE za1, x13, z29
.Lp7csr_one_\@:
    P7CSR_STORE za0, x8, z28
    add x8, x8, #4
    cmp x8, x9
    b.lo .Lp7csr_group_\@
.Lp7csr_side_end_\@:
.endm


// Common pairs of row degrees share inverse columns across independent tiles.
.macro P7CSR_SOURCE out, edge, base, slots, offset
    add \out, \edge, #\offset
    cbz \slots, .Lp7csr_source_\@
    ldr w12, [\slots, \out, lsl #2]
    mov \out, x12
.Lp7csr_source_\@:
    madd \out, \out, x23, \base
.endm

#ifdef CFD_SME_P7_CSR_Z_BANKS
.macro P7CSR_CHECK value, acc, dst, index=
    lsl z7.d, \value\().d, #33
    umax \acc\().d, p0/m, \acc\().d, z7.d
    .ifb \index
        st1w {\value\().d}, p0, [\dst]
    .else
        st1w {\value\().d}, p0, [\dst, \index, lsl #2]
    .endif
.endm

.macro P7CSR_FMA_PAIR ldeg, udeg, inv, index=
        P6_LOAD_INV z0, x10, \index
        P6_LOAD_INV z1, x11, \index
    .if \ldeg == 3
        P6_LOAD_INV z2, x13, \index
    .endif
        P6_LOAD_INV z3, x14, \index
        P6_LOAD_INV z4, x15, \index
    .if \udeg >= 3
        P6_LOAD_INV z5, x16, \index
    .endif
    .if \udeg == 4
        P6_LOAD_INV z6, x17, \index
    .endif
        fmopa za0.d, p0/m, p0/m, \inv\().d, z0.d
        fmopa za1.d, p0/m, p0/m, \inv\().d, z1.d
    .if \ldeg == 3
        fmopa za2.d, p0/m, p0/m, \inv\().d, z2.d
    .endif
        fmopa za3.d, p0/m, p0/m, \inv\().d, z3.d
        fmopa za4.d, p0/m, p0/m, \inv\().d, z4.d
    .if \udeg >= 3
        fmopa za5.d, p0/m, p0/m, \inv\().d, z5.d
    .endif
    .if \udeg == 4
        fmopa za6.d, p0/m, p0/m, \inv\().d, z6.d
    .endif
.endm

.macro P7CSR_SAVE_PAIR ldeg, udeg, col, index=
    mov w12, #\col
        mov z0.d, p0/m, za0v.d[w12, 0]
        mov z1.d, p0/m, za1v.d[w12, 0]
    .if \ldeg == 3
        mov z2.d, p0/m, za2v.d[w12, 0]
    .endif
        mov z3.d, p0/m, za3v.d[w12, 0]
        mov z4.d, p0/m, za4v.d[w12, 0]
    .if \udeg >= 3
        mov z5.d, p0/m, za5v.d[w12, 0]
    .endif
    .if \udeg == 4
        mov z6.d, p0/m, za6v.d[w12, 0]
    .endif
        fcvt z0.s, p0/m, z0.d
        fcvt z1.s, p0/m, z1.d
    .if \ldeg == 3
        fcvt z2.s, p0/m, z2.d
    .endif
        fcvt z3.s, p0/m, z3.d
        fcvt z4.s, p0/m, z4.d
    .if \udeg >= 3
        fcvt z5.s, p0/m, z5.d
    .endif
    .if \udeg == 4
        fcvt z6.s, p0/m, z6.d
    .endif
        P7CSR_CHECK z0, z28, x10, \index
        P7CSR_CHECK z1, z29, x11, \index
    .if \ldeg == 3
        P7CSR_CHECK z2, z30, x13, \index
    .endif
        P7CSR_CHECK z3, z31, x14, \index
        P7CSR_CHECK z4, z28, x15, \index
    .if \udeg >= 3
        P7CSR_CHECK z5, z29, x16, \index
    .endif
    .if \udeg == 4
        P7CSR_CHECK z6, z30, x17, \index
    .endif
.endm

#else
.macro P7CSR_FMA tile, src, inv, index=
    P6_LOAD_INV z0, \src, \index
    fmopa \tile\().d, p0/m, p0/m, \inv\().d, z0.d
.endm

.macro P7CSR_SAVE tile, dst, acc, index=
    mov z0.d, p0/m, \tile\()v.d[w12, 0]
    fcvt z0.s, p0/m, z0.d
    lsl z1.d, z0.d, #33
    umax \acc\().d, p0/m, \acc\().d, z1.d
    .ifb \index
        st1w {z0.d}, p0, [\dst]
    .else
        st1w {z0.d}, p0, [\dst, \index, lsl #2]
    .endif
.endm

.macro P7CSR_FMA_PAIR ldeg, udeg, inv, index=
    P7CSR_FMA za0, x10, \inv, \index
    P7CSR_FMA za1, x11, \inv, \index
    .if \ldeg == 3
        P7CSR_FMA za2, x13, \inv, \index
    .endif
    P7CSR_FMA za3, x14, \inv, \index
    P7CSR_FMA za4, x15, \inv, \index
    .if \udeg >= 3
        P7CSR_FMA za5, x16, \inv, \index
    .endif
    .if \udeg == 4
        P7CSR_FMA za6, x17, \inv, \index
    .endif
.endm

.macro P7CSR_SAVE_PAIR ldeg, udeg, col, index=
    mov w12, #\col
    P7CSR_SAVE za0, x10, z28, \index
    P7CSR_SAVE za1, x11, z29, \index
    .if \ldeg == 3
        P7CSR_SAVE za2, x13, z30, \index
    .endif
    P7CSR_SAVE za3, x14, z31, \index
    P7CSR_SAVE za4, x15, z28, \index
    .if \udeg >= 3
        P7CSR_SAVE za5, x16, z29, \index
    .endif
    .if \udeg == 4
        P7CSR_SAVE za6, x17, z30, \index
    .endif
.endm

#endif

.macro P7CSR_PAIR ldeg, udeg
    ldp x5, x6, [x28, #(P7CSR_LOWER + P7CSR_SRC)]
    P7CSR_SOURCE x10, x8, x5, x6, 0
    P7CSR_SOURCE x11, x8, x5, x6, 1
    .if \ldeg == 3
        P7CSR_SOURCE x13, x8, x5, x6, 2
    .endif
    ldp x5, x6, [x28, #(P7CSR_UPPER + P7CSR_SRC)]
    P7CSR_SOURCE x14, x9, x5, x6, 0
    P7CSR_SOURCE x15, x9, x5, x6, 1
    .if \udeg >= 3
        P7CSR_SOURCE x16, x9, x5, x6, 2
    .endif
    .if \udeg == 4
        P7CSR_SOURCE x17, x9, x5, x6, 3
    .endif
    zero {za}
    P7CSR_FMA_PAIR \ldeg, \udeg, z8
    P7CSR_FMA_PAIR \ldeg, \udeg, z9, x19
    P7CSR_FMA_PAIR \ldeg, \udeg, z10, x20
    P7CSR_FMA_PAIR \ldeg, \udeg, z11, x21
    P7CSR_FMA_PAIR \ldeg, \udeg, z12, x22
    ldr x7, [x28, #(P7CSR_LOWER + P7CSR_DST)]
    madd x10, x8, x24, x7
    add x11, x10, #100
    add x13, x10, #200
    ldr x7, [x28, #(P7CSR_UPPER + P7CSR_DST)]
    madd x14, x9, x24, x7
    add x15, x14, #100
    add x16, x14, #200
    add x17, x14, #300
    P7CSR_SAVE_PAIR \ldeg, \udeg, 0
    P7CSR_SAVE_PAIR \ldeg, \udeg, 1, x19
    P7CSR_SAVE_PAIR \ldeg, \udeg, 2, x20
    P7CSR_SAVE_PAIR \ldeg, \udeg, 3, x21
    P7CSR_SAVE_PAIR \ldeg, \udeg, 4, x22
    b .Lp7csr_next
.endm

.p2align 4
.global sme_p7_build_csr_lu
.type sme_p7_build_csr_lu, %function
sme_p7_build_csr_lu:
    P6_PREP_SAVE
    mov x28, x0
    ldr x26, [x28, #P7CSR_CELLS]
    ldr x27, [x28, #P7CSR_DINV]
    mov x19, #5; mov x20, #10; mov x21, #15; mov x22, #20
    mov x23, #200; mov x24, #100
    mov x25, #0
    dup z28.d, #0; dup z29.d, #0; dup z30.d, #0; dup z31.d, #0
.Lp7csr_cell:
    cmp x25, x26
    b.hs .Lp7csr_done
    ld1d {z8.d}, p0/z, [x27]
    ld1d {z9.d}, p0/z, [x27, x19, lsl #3]
    ld1d {z10.d}, p0/z, [x27, x20, lsl #3]
    ld1d {z11.d}, p0/z, [x27, x21, lsl #3]
    ld1d {z12.d}, p0/z, [x27, x22, lsl #3]
    ldr x4, [x28, #(P7CSR_LOWER + P7CSR_ROW)]
    add x4, x4, x25, lsl #2
    ldp w8, w10, [x4]
    sub w10, w10, w8
    sub x16, x26, x25
    sub x16, x16, #1
    ldr x4, [x28, #(P7CSR_UPPER + P7CSR_ROW)]
    add x4, x4, x16, lsl #2
    ldp w9, w11, [x4]
    sub w11, w11, w9
    cmp w10, #3
    b.ne .Lp7csr_l2
    cmp w11, #3
    b.eq .Lp7csr_33
    cmp w11, #2
    b.eq .Lp7csr_32
    b .Lp7csr_general
.Lp7csr_l2:
    cmp w10, #2
    b.ne .Lp7csr_general
    cmp w11, #4
    b.eq .Lp7csr_24
    cmp w11, #3
    b.eq .Lp7csr_23
.Lp7csr_general:
    P7CSR_SIDE P7CSR_LOWER, x25
    P7CSR_SIDE P7CSR_UPPER, x16
    b .Lp7csr_next
.p2align 4
.Lp7csr_33:
    P7CSR_PAIR 3, 3
.Lp7csr_32:
    P7CSR_PAIR 3, 2
.Lp7csr_23:
    P7CSR_PAIR 2, 3
.Lp7csr_24:
    P7CSR_PAIR 2, 4
.Lp7csr_next:
    add x25, x25, #1
    add x27, x27, #200
    b .Lp7csr_cell
.Lp7csr_done:
    P6_PREP_RETURN_FINITE
.size sme_p7_build_csr_lu, .-sme_p7_build_csr_lu

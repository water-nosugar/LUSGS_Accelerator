#ifdef CFD_SME_P7_KERNEL
#define P34_BWD_PHASE7 1
#else
#define P34_BWD_PHASE7 0
#endif
// SPDX-License-Identifier: BSD-3-Clause
// Phase 3 (S3: D^{-1}+B=2 FusedForward, S4: Pre-transformed Lbar/Ubar+B=2 FusedForward)
// and Phase 4 (S5: Degree-sorted SELL-4 AoSoA single-stream + deg==3 unrolled fast path)
// Persistent streaming-mode SME kernels (64 B vector stride, 4+4 ping-pong, zero stack spills).
#include "cfd_bsr_sme_p34.h"

#if CFD_SME_P34_FP32
#define sme_p34_apply_streaming sme_p34_apply_streaming_fp32
#define sme_p34_solve_streaming sme_p34_solve_streaming_fp32
#endif
.text

// ============================================================================
// Common CSR & SELL-4 MVM macros (64 B vector stride: idx << 3 with lsl #3)
// Invariant constants across all solve kernels:
//   p0 = vl5, p1 = vl1, p2 = vl2
//   x19 = 5, x20 = 10, x21 = 15, x22 = 20, x23 = 200
// ============================================================================

// Only the packed off-diagonal blocks are narrowed. The diagonal,
// vectors, FMOPS accumulators and exact residual always remain FP64.
#include "cfd_bsr_sell_b1.inc"

.macro P34_CSR_MVM4_B1 t0, t1, t2, t3, col_base, blk_base, vec_base
    ldr w12, [\col_base, x8,  lsl #2]
    ldr w13, [\col_base, x9,  lsl #2]
    ldr w14, [\col_base, x10, lsl #2]
    ldr w15, [\col_base, x11, lsl #2]
    lsl x12, x12, #3
    lsl x13, x13, #3
    lsl x14, x14, #3
    lsl x15, x15, #3
    ld1d {z4.d}, p0/z, [\vec_base, x12, lsl #3]
    ld1d {z5.d}, p0/z, [\vec_base, x13, lsl #3]
    ld1d {z6.d}, p0/z, [\vec_base, x14, lsl #3]
    ld1d {z7.d}, p0/z, [\vec_base, x15, lsl #3]
#if CFD_SME_P34_FP32
    mov x16, #100
    madd x12, x8,  x16, \blk_base
    madd x13, x9,  x16, \blk_base
    madd x14, x10, x16, \blk_base
    madd x15, x11, x16, \blk_base
#else
    madd x12, x8,  x23, \blk_base
    madd x13, x9,  x23, \blk_base
    madd x14, x10, x23, \blk_base
    madd x15, x11, x23, \blk_base
#endif
    // lane 0 (skip dup!)
    P34_LOAD_SELL z0, x12
    P34_LOAD_SELL z1, x13
    P34_LOAD_SELL z2, x14
    P34_LOAD_SELL z3, x15
    fmops \t0\().d, p0/m, p1/m, z0.d, z4.d
    fmops \t1\().d, p0/m, p1/m, z1.d, z5.d
    fmops \t2\().d, p0/m, p1/m, z2.d, z6.d
    fmops \t3\().d, p0/m, p1/m, z3.d, z7.d
    // lane 1..4 (4 independent z0..z3 + z8..z11, indexed addressing)
    P34_LOAD_SELL z0, x12, x19; P34_LOAD_SELL z1, x13, x19
    P34_LOAD_SELL z2, x14, x19; P34_LOAD_SELL z3, x15, x19
    dup z8.d, z4.d[1]; dup z9.d, z5.d[1]; dup z10.d, z6.d[1]; dup z11.d, z7.d[1]
    fmops \t0\().d, p0/m, p1/m, z0.d, z8.d; fmops \t1\().d, p0/m, p1/m, z1.d, z9.d
    fmops \t2\().d, p0/m, p1/m, z2.d, z10.d; fmops \t3\().d, p0/m, p1/m, z3.d, z11.d

    P34_LOAD_SELL z0, x12, x20; P34_LOAD_SELL z1, x13, x20
    P34_LOAD_SELL z2, x14, x20; P34_LOAD_SELL z3, x15, x20
    dup z8.d, z4.d[2]; dup z9.d, z5.d[2]; dup z10.d, z6.d[2]; dup z11.d, z7.d[2]
    fmops \t0\().d, p0/m, p1/m, z0.d, z8.d; fmops \t1\().d, p0/m, p1/m, z1.d, z9.d
    fmops \t2\().d, p0/m, p1/m, z2.d, z10.d; fmops \t3\().d, p0/m, p1/m, z3.d, z11.d

    P34_LOAD_SELL z0, x12, x21; P34_LOAD_SELL z1, x13, x21
    P34_LOAD_SELL z2, x14, x21; P34_LOAD_SELL z3, x15, x21
    dup z8.d, z4.d[3]; dup z9.d, z5.d[3]; dup z10.d, z6.d[3]; dup z11.d, z7.d[3]
    fmops \t0\().d, p0/m, p1/m, z0.d, z8.d; fmops \t1\().d, p0/m, p1/m, z1.d, z9.d
    fmops \t2\().d, p0/m, p1/m, z2.d, z10.d; fmops \t3\().d, p0/m, p1/m, z3.d, z11.d

    P34_LOAD_SELL z0, x12, x22; P34_LOAD_SELL z1, x13, x22
    P34_LOAD_SELL z2, x14, x22; P34_LOAD_SELL z3, x15, x22
    dup z8.d, z4.d[4]; dup z9.d, z5.d[4]; dup z10.d, z6.d[4]; dup z11.d, z7.d[4]
    fmops \t0\().d, p0/m, p1/m, z0.d, z8.d; fmops \t1\().d, p0/m, p1/m, z1.d, z9.d
    fmops \t2\().d, p0/m, p1/m, z2.d, z10.d; fmops \t3\().d, p0/m, p1/m, z3.d, z11.d

    add x8,  x8,  #1
    add x9,  x9,  #1
    add x10, x10, #1
    add x11, x11, #1
.endm

// B=2 (p2=vl2): TRN1 holds pairs 0,2,4 and TRN2 holds 1,3.
// EXT advances one pair independently of the streaming vector length.
.macro P34_CSR_MVM4_B2 t0, t1, t2, t3, col_base, blk_base, negz_base, y_base
    ldr w12, [\col_base, x8,  lsl #2]
    ldr w13, [\col_base, x9,  lsl #2]
    ldr w14, [\col_base, x10, lsl #2]
    ldr w15, [\col_base, x11, lsl #2]
    lsl x12, x12, #3
    lsl x13, x13, #3
    lsl x14, x14, #3
    lsl x15, x15, #3
    ld1d {z4.d},  p0/z, [\negz_base, x12, lsl #3]
    ld1d {z8.d},  p0/z, [\y_base,    x12, lsl #3]
    ld1d {z5.d},  p0/z, [\negz_base, x13, lsl #3]
    ld1d {z9.d},  p0/z, [\y_base,    x13, lsl #3]
    ld1d {z6.d},  p0/z, [\negz_base, x14, lsl #3]
    ld1d {z10.d}, p0/z, [\y_base,    x14, lsl #3]
    ld1d {z7.d},  p0/z, [\negz_base, x15, lsl #3]
    ld1d {z11.d}, p0/z, [\y_base,    x15, lsl #3]
    trn1 z12.d, z4.d, z8.d;  trn2 z16.d, z4.d, z8.d
    trn1 z13.d, z5.d, z9.d;  trn2 z17.d, z5.d, z9.d
    trn1 z14.d, z6.d, z10.d; trn2 z18.d, z6.d, z10.d
    trn1 z15.d, z7.d, z11.d; trn2 z19.d, z7.d, z11.d
#if CFD_SME_P34_FP32
    mov x16, #100
    madd x12, x8,  x16, \blk_base
    madd x13, x9,  x16, \blk_base
    madd x14, x10, x16, \blk_base
    madd x15, x11, x16, \blk_base
#else
    madd x12, x8,  x23, \blk_base
    madd x13, x9,  x23, \blk_base
    madd x14, x10, x23, \blk_base
    madd x15, x11, x23, \blk_base
#endif
    // lane 0
    P34_LOAD_SELL z0, x12; P34_LOAD_SELL z1, x13
    P34_LOAD_SELL z2, x14; P34_LOAD_SELL z3, x15
    fmops \t0\().d, p0/m, p2/m, z0.d, z12.d; fmops \t1\().d, p0/m, p2/m, z1.d, z13.d
    fmops \t2\().d, p0/m, p2/m, z2.d, z14.d; fmops \t3\().d, p0/m, p2/m, z3.d, z15.d
    // lane 1
    P34_LOAD_SELL z0, x12, x19; P34_LOAD_SELL z1, x13, x19
    P34_LOAD_SELL z2, x14, x19; P34_LOAD_SELL z3, x15, x19
    fmops \t0\().d, p0/m, p2/m, z0.d, z16.d; fmops \t1\().d, p0/m, p2/m, z1.d, z17.d
    fmops \t2\().d, p0/m, p2/m, z2.d, z18.d; fmops \t3\().d, p0/m, p2/m, z3.d, z19.d
    // lane 2
    P34_LOAD_SELL z0, x12, x20; P34_LOAD_SELL z1, x13, x20
    P34_LOAD_SELL z2, x14, x20; P34_LOAD_SELL z3, x15, x20
    ext z12.b, z12.b, z12.b, #16; ext z13.b, z13.b, z13.b, #16
    ext z14.b, z14.b, z14.b, #16; ext z15.b, z15.b, z15.b, #16
    fmops \t0\().d, p0/m, p2/m, z0.d, z12.d; fmops \t1\().d, p0/m, p2/m, z1.d, z13.d
    fmops \t2\().d, p0/m, p2/m, z2.d, z14.d; fmops \t3\().d, p0/m, p2/m, z3.d, z15.d
    // lane 3
    P34_LOAD_SELL z0, x12, x21; P34_LOAD_SELL z1, x13, x21
    P34_LOAD_SELL z2, x14, x21; P34_LOAD_SELL z3, x15, x21
    ext z16.b, z16.b, z16.b, #16; ext z17.b, z17.b, z17.b, #16
    ext z18.b, z18.b, z18.b, #16; ext z19.b, z19.b, z19.b, #16
    fmops \t0\().d, p0/m, p2/m, z0.d, z16.d; fmops \t1\().d, p0/m, p2/m, z1.d, z17.d
    fmops \t2\().d, p0/m, p2/m, z2.d, z18.d; fmops \t3\().d, p0/m, p2/m, z3.d, z19.d
    // lane 4
    P34_LOAD_SELL z0, x12, x22; P34_LOAD_SELL z1, x13, x22
    P34_LOAD_SELL z2, x14, x22; P34_LOAD_SELL z3, x15, x22
    ext z12.b, z12.b, z12.b, #16; ext z13.b, z13.b, z13.b, #16
    ext z14.b, z14.b, z14.b, #16; ext z15.b, z15.b, z15.b, #16
    fmops \t0\().d, p0/m, p2/m, z0.d, z12.d; fmops \t1\().d, p0/m, p2/m, z1.d, z13.d
    fmops \t2\().d, p0/m, p2/m, z2.d, z14.d; fmops \t3\().d, p0/m, p2/m, z3.d, z15.d

    add x8,  x8,  #1
    add x9,  x9,  #1
    add x10, x10, #1
    add x11, x11, #1
.endm




.macro P34_CSR_DRAIN_B2 tile, idx, end, col_base, blk_base, negz_base, y_base
.Lp34_db2_\@:
    cmp \idx, \end
    b.hs .Lp34_db2_done_\@
    ldr w17, [\col_base, \idx, lsl #2]
    lsl x17, x17, #3
    ld1d {z2.d}, p0/z, [\negz_base, x17, lsl #3]
    ld1d {z3.d}, p0/z, [\y_base,    x17, lsl #3]
    trn1 z12.d, z2.d, z3.d
    trn2 z16.d, z2.d, z3.d
    P34_TAIL_PTR \idx, \blk_base
    P34_LOAD_SELL z0, x12;              fmops \tile\().d, p0/m, p2/m, z0.d, z12.d
    P34_LOAD_SELL z0, x12, x19; fmops \tile\().d, p0/m, p2/m, z0.d, z16.d
    P34_LOAD_SELL z0, x12, x20; ext z12.b, z12.b, z12.b, #16; fmops \tile\().d, p0/m, p2/m, z0.d, z12.d
    P34_LOAD_SELL z0, x12, x21; ext z16.b, z16.b, z16.b, #16; fmops \tile\().d, p0/m, p2/m, z0.d, z16.d
    P34_LOAD_SELL z0, x12, x22; ext z12.b, z12.b, z12.b, #16; fmops \tile\().d, p0/m, p2/m, z0.d, z12.d
    add \idx, \idx, #1
    b .Lp34_db2_\@
.Lp34_db2_done_\@:
.endm

// Independent 4-tile D_inv * v (z4..z7 -> za0..za3 or za4..za7)
// Expects x8..x11 = dinv pointers for the 4 cells; tiles already zeroed!
.macro P34_DINV4_FMOPA t0, t1, t2, t3
    // lane 0 (skip dup)
    ld1d {z0.d}, p0/z, [x8];  ld1d {z1.d}, p0/z, [x9]
    ld1d {z2.d}, p0/z, [x10]; ld1d {z3.d}, p0/z, [x11]
    fmopa \t0\().d, p0/m, p1/m, z0.d, z4.d; fmopa \t1\().d, p0/m, p1/m, z1.d, z5.d
    fmopa \t2\().d, p0/m, p1/m, z2.d, z6.d; fmopa \t3\().d, p0/m, p1/m, z3.d, z7.d
    // lane 1..4
    ld1d {z0.d}, p0/z, [x8,  x19, lsl #3]; ld1d {z1.d}, p0/z, [x9,  x19, lsl #3]
    ld1d {z2.d}, p0/z, [x10, x19, lsl #3]; ld1d {z3.d}, p0/z, [x11, x19, lsl #3]
    dup z8.d, z4.d[1]; dup z9.d, z5.d[1]; dup z10.d, z6.d[1]; dup z11.d, z7.d[1]
    fmopa \t0\().d, p0/m, p1/m, z0.d, z8.d; fmopa \t1\().d, p0/m, p1/m, z1.d, z9.d
    fmopa \t2\().d, p0/m, p1/m, z2.d, z10.d; fmopa \t3\().d, p0/m, p1/m, z3.d, z11.d

    ld1d {z0.d}, p0/z, [x8,  x20, lsl #3]; ld1d {z1.d}, p0/z, [x9,  x20, lsl #3]
    ld1d {z2.d}, p0/z, [x10, x20, lsl #3]; ld1d {z3.d}, p0/z, [x11, x20, lsl #3]
    dup z8.d, z4.d[2]; dup z9.d, z5.d[2]; dup z10.d, z6.d[2]; dup z11.d, z7.d[2]
    fmopa \t0\().d, p0/m, p1/m, z0.d, z8.d; fmopa \t1\().d, p0/m, p1/m, z1.d, z9.d
    fmopa \t2\().d, p0/m, p1/m, z2.d, z10.d; fmopa \t3\().d, p0/m, p1/m, z3.d, z11.d

    ld1d {z0.d}, p0/z, [x8,  x21, lsl #3]; ld1d {z1.d}, p0/z, [x9,  x21, lsl #3]
    ld1d {z2.d}, p0/z, [x10, x21, lsl #3]; ld1d {z3.d}, p0/z, [x11, x21, lsl #3]
    dup z8.d, z4.d[3]; dup z9.d, z5.d[3]; dup z10.d, z6.d[3]; dup z11.d, z7.d[3]
    fmopa \t0\().d, p0/m, p1/m, z0.d, z8.d; fmopa \t1\().d, p0/m, p1/m, z1.d, z9.d
    fmopa \t2\().d, p0/m, p1/m, z2.d, z10.d; fmopa \t3\().d, p0/m, p1/m, z3.d, z11.d

    ld1d {z0.d}, p0/z, [x8,  x22, lsl #3]; ld1d {z1.d}, p0/z, [x9,  x22, lsl #3]
    ld1d {z2.d}, p0/z, [x10, x22, lsl #3]; ld1d {z3.d}, p0/z, [x11, x22, lsl #3]
    dup z8.d, z4.d[4]; dup z9.d, z5.d[4]; dup z10.d, z6.d[4]; dup z11.d, z7.d[4]
    fmopa \t0\().d, p0/m, p1/m, z0.d, z8.d; fmopa \t1\().d, p0/m, p1/m, z1.d, z9.d
    fmopa \t2\().d, p0/m, p1/m, z2.d, z10.d; fmopa \t3\().d, p0/m, p1/m, z3.d, z11.d
.endm


// ============================================================================
// SELL-4 AoSoA Single-Stream MVM Macros (Phase 4 S5!)
// col_ptr advances by +16, blk_ptr advances by +800 (5 * 160).
// ============================================================================

.macro P34_SELL4_STEP_B2 t0, t1, t2, t3, col_ptr, blk_ptr, negz_base, y_base
    ldp x12, x14, [\col_ptr], #16
    lsr x13, x12, #32
    mov w12, w12
    lsr x15, x14, #32
    mov w14, w14
    lsl x12, x12, #3
    lsl x13, x13, #3
    lsl x14, x14, #3
    lsl x15, x15, #3
    ld1d {z4.d},  p0/z, [\negz_base, x12, lsl #3]
    ld1d {z8.d},  p0/z, [\y_base,    x12, lsl #3]
    ld1d {z5.d},  p0/z, [\negz_base, x13, lsl #3]
    ld1d {z9.d},  p0/z, [\y_base,    x13, lsl #3]
    ld1d {z6.d},  p0/z, [\negz_base, x14, lsl #3]
    ld1d {z10.d}, p0/z, [\y_base,    x14, lsl #3]
    ld1d {z7.d},  p0/z, [\negz_base, x15, lsl #3]
    ld1d {z11.d}, p0/z, [\y_base,    x15, lsl #3]
    trn1 z12.d, z4.d, z8.d;  trn2 z16.d, z4.d, z8.d
    trn1 z13.d, z5.d, z9.d;  trn2 z17.d, z5.d, z9.d
    trn1 z14.d, z6.d, z10.d; trn2 z18.d, z6.d, z10.d
    trn1 z15.d, z7.d, z11.d; trn2 z19.d, z7.d, z11.d
    .irp lane,0,1,2,3,4
        P34_LOAD_SELL z0, \blk_ptr
        P34_LOAD_SELL z1, \blk_ptr, x19
        P34_LOAD_SELL z2, \blk_ptr, x20
        P34_LOAD_SELL z3, \blk_ptr, x21
#if CFD_SME_P34_FP32
        add \blk_ptr, \blk_ptr, #80
#else
        add \blk_ptr, \blk_ptr, #160
#endif
        .if (\lane == 2) || (\lane == 4)
            ext z12.b, z12.b, z12.b, #16
            ext z13.b, z13.b, z13.b, #16
            ext z14.b, z14.b, z14.b, #16
            ext z15.b, z15.b, z15.b, #16
        .elseif \lane == 3
            ext z16.b, z16.b, z16.b, #16
            ext z17.b, z17.b, z17.b, #16
            ext z18.b, z18.b, z18.b, #16
            ext z19.b, z19.b, z19.b, #16
        .endif
        .if \lane & 1
            fmops \t0\().d, p0/m, p2/m, z0.d, z16.d
            fmops \t1\().d, p0/m, p2/m, z1.d, z17.d
            fmops \t2\().d, p0/m, p2/m, z2.d, z18.d
            fmops \t3\().d, p0/m, p2/m, z3.d, z19.d
        .else
            fmops \t0\().d, p0/m, p2/m, z0.d, z12.d
            fmops \t1\().d, p0/m, p2/m, z1.d, z13.d
            fmops \t2\().d, p0/m, p2/m, z2.d, z14.d
            fmops \t3\().d, p0/m, p2/m, z3.d, z15.d
        .endif
    .endr
.endm

// ============================================================================
// CSR 4-cell MVM Fill Helpers (B=1 and B=2)
// Inputs: row_ptr in x3, col in x4, blk in x5, phys in phys_reg
// ============================================================================
.macro P34_CSR_RUN4_B1 t0, t1, t2, t3, phys_reg, vec_base
    add x16, x3, \phys_reg, lsl #2
    ldp w8, w9, [x16]
    ldp w10, w11, [x16, #8]
    ldr w17, [x16, #16]
    sub x12, x9,  x8
    sub x13, x10, x9
    sub x14, x11, x10
    sub x15, x17, x11
    cmp x13, x12; csel x12, x13, x12, lo
    cmp x14, x12; csel x12, x14, x12, lo
    cmp x15, x12; csel x17, x15, x12, lo
    cbz x17, .Lp34_r4b1_dr_\@
.Lp34_r4b1_lk_\@:
    P34_CSR_MVM4_B1 \t0, \t1, \t2, \t3, x4, x5, \vec_base
    subs x17, x17, #1
    b.ne .Lp34_r4b1_lk_\@
.Lp34_r4b1_dr_\@:
    add x16, x3, \phys_reg, lsl #2
    ldr w15, [x16, #4];  P34_CSR_DRAIN_B1 \t0, x8,  x15, x4, x5, \vec_base
    ldr w15, [x16, #8];  P34_CSR_DRAIN_B1 \t1, x9,  x15, x4, x5, \vec_base
    ldr w15, [x16, #12]; P34_CSR_DRAIN_B1 \t2, x10, x15, x4, x5, \vec_base
    ldr w15, [x16, #16]; P34_CSR_DRAIN_B1 \t3, x11, x15, x4, x5, \vec_base
.endm

.macro P34_CSR_RUN4_B2 t0, t1, t2, t3, phys_reg, negz_base, y_base
    add x16, x3, \phys_reg, lsl #2
    ldp w8, w9, [x16]
    ldp w10, w11, [x16, #8]
    ldr w17, [x16, #16]
    sub x12, x9,  x8
    sub x13, x10, x9
    sub x14, x11, x10
    sub x15, x17, x11
    cmp x13, x12; csel x12, x13, x12, lo
    cmp x14, x12; csel x12, x14, x12, lo
    cmp x15, x12; csel x17, x15, x12, lo
    cbz x17, .Lp34_r4b2_dr_\@
.Lp34_r4b2_lk_\@:
    P34_CSR_MVM4_B2 \t0, \t1, \t2, \t3, x4, x5, \negz_base, \y_base
    subs x17, x17, #1
    b.ne .Lp34_r4b2_lk_\@
.Lp34_r4b2_dr_\@:
    add x16, x3, \phys_reg, lsl #2
    ldr w15, [x16, #4];  P34_CSR_DRAIN_B2 \t0, x8,  x15, x4, x5, \negz_base, \y_base
    ldr w15, [x16, #8];  P34_CSR_DRAIN_B2 \t1, x9,  x15, x4, x5, \negz_base, \y_base
    ldr w15, [x16, #12]; P34_CSR_DRAIN_B2 \t2, x10, x15, x4, x5, \negz_base, \y_base
    ldr w15, [x16, #16]; P34_CSR_DRAIN_B2 \t3, x11, x15, x4, x5, \negz_base, \y_base
.endm

// Store 4 backward cells from tiles (holding corr = neg_z):
//   if neg_z_base != 0: store corr to neg_z, z26 += corr^2
//   dq = y + corr; store dq
//   if x_base != 0: x += dq; store x
// Expects: log_off = byte offset 64*l0, step = +64 or -64 (x29)
// Uses x25=y_base, x26=dq_base, x27=neg_z_base (nullable), x28=x_base (nullable)
.macro P34_BWD_STORE4 t0, t1, t2, t3, log_off, phase7=0
    mov w12, wzr
    mov z0.d, p0/m, \t0\()v.d[w12, 0]
    mov z1.d, p0/m, \t1\()v.d[w12, 0]
    mov z2.d, p0/m, \t2\()v.d[w12, 0]
    mov z3.d, p0/m, \t3\()v.d[w12, 0]
    cbz x27, .Lp34_bs4_nonz_\@
    add x16, x27, \log_off
    st1d {z0.d}, p0, [x16]; add x16, x16, x29
    st1d {z1.d}, p0, [x16]; add x16, x16, x29
    st1d {z2.d}, p0, [x16]; add x16, x16, x29
    st1d {z3.d}, p0, [x16]
.if \phase7
    ldr w16, [sp, #112]
    tbnz w16, #P34_BWD_SKIP_NORM_BIT, .Lp34_bs4_nonz_\@
.endif
    fmla z26.d, p0/m, z0.d, z0.d
    fmla z26.d, p0/m, z1.d, z1.d
    fmla z26.d, p0/m, z2.d, z2.d
    fmla z26.d, p0/m, z3.d, z3.d
.Lp34_bs4_nonz_\@:
    add x16, x25, \log_off
    ld1d {z4.d}, p0/z, [x16]; add x16, x16, x29
    ld1d {z5.d}, p0/z, [x16]; add x16, x16, x29
    ld1d {z6.d}, p0/z, [x16]; add x16, x16, x29
    ld1d {z7.d}, p0/z, [x16]
    fadd z0.d, p0/m, z0.d, z4.d
    fadd z1.d, p0/m, z1.d, z5.d
    fadd z2.d, p0/m, z2.d, z6.d
    fadd z3.d, p0/m, z3.d, z7.d
    add x16, x26, \log_off
    st1d {z0.d}, p0, [x16]; add x16, x16, x29
    st1d {z1.d}, p0, [x16]; add x16, x16, x29
    st1d {z2.d}, p0, [x16]; add x16, x16, x29
    st1d {z3.d}, p0, [x16]
    cbz x28, .Lp34_bs4_nox_\@
    add x16, x28, \log_off
.if \phase7
    ldr w15, [sp, #112]
    tbnz w15, #P34_BWD_SET_X_BIT, .Lp7_bs4_set_\@
.endif
    add x15, x16, x29
    add x14, x15, x29
    add x13, x14, x29
    ld1d {z4.d}, p0/z, [x16]; ld1d {z5.d}, p0/z, [x15]
    ld1d {z6.d}, p0/z, [x14]; ld1d {z7.d}, p0/z, [x13]
    fadd z4.d, p0/m, z4.d, z0.d
    fadd z5.d, p0/m, z5.d, z1.d
    fadd z6.d, p0/m, z6.d, z2.d
    fadd z7.d, p0/m, z7.d, z3.d
    st1d {z4.d}, p0, [x16]; st1d {z5.d}, p0, [x15]
    st1d {z6.d}, p0, [x14]; st1d {z7.d}, p0, [x13]
.if \phase7
    b .Lp34_bs4_nox_\@
.Lp7_bs4_set_\@:
    st1d {z0.d}, p0, [x16]; add x16, x16, x29
    st1d {z1.d}, p0, [x16]; add x16, x16, x29
    st1d {z2.d}, p0, [x16]; add x16, x16, x29
    st1d {z3.d}, p0, [x16]
.endif
.Lp34_bs4_nox_\@:
.endm

.macro P34_BWD_STORE1 tile, log_off, phase7=0
    mov w12, wzr
    mov z0.d, p0/m, \tile\()v.d[w12, 0]
    cbz x27, .Lp34_bs1_nonz_\@
    add x16, x27, \log_off
    st1d {z0.d}, p0, [x16]
.if \phase7
    ldr w16, [sp, #112]
    tbnz w16, #P34_BWD_SKIP_NORM_BIT, .Lp34_bs1_nonz_\@
.endif
    fmla z26.d, p0/m, z0.d, z0.d
.Lp34_bs1_nonz_\@:
    add x16, x25, \log_off
    ld1d {z4.d}, p0/z, [x16]
    fadd z0.d, p0/m, z0.d, z4.d
    add x16, x26, \log_off
    st1d {z0.d}, p0, [x16]
    cbz x28, .Lp34_bs1_nox_\@
    add x16, x28, \log_off
.if \phase7
    ldr w15, [sp, #112]
    tbnz w15, #P34_BWD_SET_X_BIT, .Lp7_bs1_set_\@
.endif
    ld1d {z4.d}, p0/z, [x16]
    fadd z4.d, p0/m, z4.d, z0.d
    st1d {z4.d}, p0, [x16]
.if \phase7
    b .Lp34_bs1_nox_\@
.Lp7_bs1_set_\@:
    st1d {z0.d}, p0, [x16]
.endif
.Lp34_bs1_nox_\@:
.endm


// ============================================================================
// S3 PASS B=1 (Forward iter 0/exact OR Backward with optional fused x+=dq & neg_z)
// Internal streaming call: x0=args, w1=backward, w2=fuse_x_and_negz
// Returns d0 = ||z||_2 if backward && fuse_x_and_negz
// ============================================================================
.p2align 4
.Lp34_s3_pass_b1:
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    // Stack frame [96..136]: [96]=args, [104]=lvl_idx, [112]=levels, [120]=cells, [128]=pending_b_off, [136]=backward
    str x0,  [sp, #96]
    str x1,  [sp, #136]
    ldr x10, [x0, #P34A_LEVELS]; str x10, [sp, #112]
    ldr x11, [x0, #P34A_CELLS];  str x11, [sp, #120]
    ldr x1,  [x0, #P34A_LEVEL_PTR]      // x1 = level_ptr (preserved across pass? No, save at [104]? Let's keep x2=level_ptr!)
    mov x2, x1                          // x2 = level_ptr!
    ldr x6,  [x0, #P34A_DINV]           // x6 = dinv
    mov x19, #5; mov x20, #10; mov x21, #15; mov x22, #20; mov x23, #200
    dup z26.d, #0                       // z_sumsq
    ldr x12, [sp, #136]
    cbnz w12, .Lp34_s3b1_bwd_setup
    // Forward setup
    ldr x3,  [x0, #P34A_LOWER_ROW]
    ldr x4,  [x0, #P34A_LOWER_COL]
    ldr x5,  [x0, #P34A_LOWER_BLK]
    ldr x25, [x0, #P34A_RHS]
    ldr x26, [x0, #P34A_Y]
    mov x27, #0
    mov x28, #0
    mov x29, #64
    mov x30, #200
    str xzr, [sp, #104]                 // lvl = 0
    b .Lp34_s3b1_lvl
.Lp34_s3b1_bwd_setup:
    ldr x3,  [x0, #P34A_UPPER_ROW]
    ldr x4,  [x0, #P34A_UPPER_COL]
    ldr x5,  [x0, #P34A_UPPER_BLK]
    ldr x25, [x0, #P34A_Y]
    ldr x26, [x0, #P34A_DQ]
    mov x27, #0
    mov x28, #0
    cbz w2, .Lp34_s3b1_bwd_nofuse
    ldr x28, [x0, #P34A_X]
    cmp w2, #2
    b.eq .Lp34_s3b1_bwd_nofuse
    ldr x27, [x0, #P34A_NEG_Z]
.Lp34_s3b1_bwd_nofuse:
    mov x29, #-64
    mov x30, #-200
    ldr x10, [sp, #112]
    str x10, [sp, #104]                 // lvl = levels

.Lp34_s3b1_lvl:
    ldr x12, [sp, #136]
    ldr x10, [sp, #104]
    cbnz w12, .Lp34_s3b1_lvl_bwd
    ldr x11, [sp, #112]
    cmp x10, x11
    b.hs .Lp34_s3b1_done
    ldr w0,  [x2, x10, lsl #2]          // phys_begin
    add x11, x10, #1
    ldr w24, [x2, x11, lsl #2]          // phys_end
    str x11, [sp, #104]
    b .Lp34_s3b1_lvl_go
.Lp34_s3b1_lvl_bwd:
    cbz x10, .Lp34_s3b1_done
    sub x10, x10, #1
    str x10, [sp, #104]
    ldr w11, [x2, x10, lsl #2]
    add x12, x10, #1
    ldr w12, [x2, x12, lsl #2]
    ldr x13, [sp, #120]                 // cells
    sub x0,  x13, x12                   // phys_begin = cells - end
    sub x24, x13, x11                   // phys_end = cells - begin

.Lp34_s3b1_lvl_go:
    mov x16, #-1
    str x16, [sp, #128]                 // pending_b_off = -1 (none)

.Lp34_s3b1_chk8:
    sub x16, x24, x0
    cmp x16, #8
    b.lo .Lp34_s3b1_flush_for_tail

    // Compute logical l0 and byte offset 64*l0
    ldr x12, [sp, #136]
    ldr x13, [sp, #120]
    sub x14, x13, x0
    sub x14, x14, #1
    cmp w12, #0
    csel x14, x14, x0, ne               // x14 = l0
    lsl x7, x14, #6                     // x7 = 64*l0 (saved in x7! safe across macros!)

    // Step 1: Fill Group A MVM (za0..za3)
    mov w12, wzr
    ldr x16, [sp, #136]
    cbnz w16, .Lp34_s3b1_a_zero
    add x15, x25, x7
    ld1d {z0.d}, p0/z, [x15]; add x15, x15, x29
    ld1d {z1.d}, p0/z, [x15]; add x15, x15, x29
    ld1d {z2.d}, p0/z, [x15]; add x15, x15, x29
    ld1d {z3.d}, p0/z, [x15]
    mov za0v.d[w12, 0], p0/m, z0.d
    mov za1v.d[w12, 0], p0/m, z1.d
    mov za2v.d[w12, 0], p0/m, z2.d
    mov za3v.d[w12, 0], p0/m, z3.d
    b .Lp34_s3b1_a_mvm
.Lp34_s3b1_a_zero:
    zero {za0.d, za1.d, za2.d, za3.d}
.Lp34_s3b1_a_mvm:
    P34_CSR_RUN4_B1 za0, za1, za2, za3, x0, x26

    // Step 2: Flush previous chunk's Group B (za4..za7) -> 0-cycle stall!
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s3b1_b_fill
    ldr x12, [sp, #136]
    cbnz w12, .Lp34_s3b1_flb_bwd
    P34_FWD_STORE4 za4, za5, za6, za7, x17
    b .Lp34_s3b1_b_fill
.Lp34_s3b1_flb_bwd:
    P34_BWD_STORE4 za4, za5, za6, za7, x17

    // Step 3: Fill Group B MVM (za4..za7) -> hides Group A MVM readback!
.Lp34_s3b1_b_fill:
    add x1, x0, #4                      // phys + 4
    add x17, x7, x29, lsl #2            // 64*l4
    str x17, [sp, #128]                 // save 64*l4 for pending flush!
    mov w12, wzr
    ldr x16, [sp, #136]
    cbnz w16, .Lp34_s3b1_b_zero
    add x15, x25, x17
    ld1d {z0.d}, p0/z, [x15]; add x15, x15, x29
    ld1d {z1.d}, p0/z, [x15]; add x15, x15, x29
    ld1d {z2.d}, p0/z, [x15]; add x15, x15, x29
    ld1d {z3.d}, p0/z, [x15]
    mov za4v.d[w12, 0], p0/m, z0.d
    mov za5v.d[w12, 0], p0/m, z1.d
    mov za6v.d[w12, 0], p0/m, z2.d
    mov za7v.d[w12, 0], p0/m, z3.d
    b .Lp34_s3b1_b_mvm
.Lp34_s3b1_b_zero:
    zero {za4.d, za5.d, za6.d, za7.d}
.Lp34_s3b1_b_mvm:
    P34_CSR_RUN4_B1 za4, za5, za6, za7, x1, x26

    // Step 4: Multiply Group A by D_inv (za0..za3) -> hides Group B MVM readback!
    mov w12, wzr
    mov z4.d, p0/m, za0v.d[w12, 0]
    mov z5.d, p0/m, za1v.d[w12, 0]
    mov z6.d, p0/m, za2v.d[w12, 0]
    mov z7.d, p0/m, za3v.d[w12, 0]
    lsr x8, x7, #6
    madd x8, x8, x23, x6
    add x9,  x8, x30
    add x10, x9, x30
    add x11, x10, x30
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_DINV4_FMOPA za0, za1, za2, za3

    // Step 5: Multiply Group B by D_inv (za4..za7) -> hides Group A D_inv readback!
    mov w12, wzr
    mov z4.d, p0/m, za4v.d[w12, 0]
    mov z5.d, p0/m, za5v.d[w12, 0]
    mov z6.d, p0/m, za6v.d[w12, 0]
    mov z7.d, p0/m, za7v.d[w12, 0]
    ldr x17, [sp, #128]
    lsr x8, x17, #6
    madd x8, x8, x23, x6
    add x9,  x8, x30
    add x10, x9, x30
    add x11, x10, x30
    zero {za4.d, za5.d, za6.d, za7.d}
    P34_DINV4_FMOPA za4, za5, za6, za7

    // Step 6: Flush Group A (za0..za3) -> 0-cycle stall! (Group B stays pending)
    ldr x12, [sp, #136]
    cbnz w12, .Lp34_s3b1_fla_bwd
    P34_FWD_STORE4 za0, za1, za2, za3, x7
    b .Lp34_s3b1_adv8
.Lp34_s3b1_fla_bwd:
    P34_BWD_STORE4 za0, za1, za2, za3, x7
.Lp34_s3b1_adv8:
    add x0, x0, #8
    b .Lp34_s3b1_chk8

.Lp34_s3b1_flush_for_tail:
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s3b1_chk4
    ldr x12, [sp, #136]
    cbnz w12, .Lp34_s3b1_flend_bwd
    P34_FWD_STORE4 za4, za5, za6, za7, x17
    b .Lp34_s3b1_chk4
.Lp34_s3b1_flend_bwd:
    P34_BWD_STORE4 za4, za5, za6, za7, x17

.Lp34_s3b1_chk4:
    sub x16, x24, x0
    cmp x16, #4
    b.lo .Lp34_s3b1_tail1
    ldr x12, [sp, #136]
    ldr x13, [sp, #120]
    sub x14, x13, x0
    sub x14, x14, #1
    cmp w12, #0
    csel x14, x14, x0, ne
    lsl x7, x14, #6
    mov w12, wzr
    ldr x16, [sp, #136]
    cbnz w16, .Lp34_s3b1_4_zero
    add x15, x25, x7
    ld1d {z0.d}, p0/z, [x15]; add x15, x15, x29
    ld1d {z1.d}, p0/z, [x15]; add x15, x15, x29
    ld1d {z2.d}, p0/z, [x15]; add x15, x15, x29
    ld1d {z3.d}, p0/z, [x15]
    mov za0v.d[w12, 0], p0/m, z0.d; mov za1v.d[w12, 0], p0/m, z1.d
    mov za2v.d[w12, 0], p0/m, z2.d; mov za3v.d[w12, 0], p0/m, z3.d
    b .Lp34_s3b1_4_mvm
.Lp34_s3b1_4_zero:
    zero {za0.d, za1.d, za2.d, za3.d}
.Lp34_s3b1_4_mvm:
    P34_CSR_RUN4_B1 za0, za1, za2, za3, x0, x26
    mov w12, wzr
    mov z4.d, p0/m, za0v.d[w12, 0]; mov z5.d, p0/m, za1v.d[w12, 0]
    mov z6.d, p0/m, za2v.d[w12, 0]; mov z7.d, p0/m, za3v.d[w12, 0]
    lsr x8, x7, #6
    madd x8, x8, x23, x6
    add x9, x8, x30; add x10, x9, x30; add x11, x10, x30
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_DINV4_FMOPA za0, za1, za2, za3
    ldr x12, [sp, #136]
    cbnz w12, .Lp34_s3b1_4_bwd
    P34_FWD_STORE4 za0, za1, za2, za3, x7
    b .Lp34_s3b1_adv4
.Lp34_s3b1_4_bwd:
    P34_BWD_STORE4 za0, za1, za2, za3, x7
.Lp34_s3b1_adv4:
    add x0, x0, #4

.Lp34_s3b1_tail1:
    cmp x0, x24
    b.hs .Lp34_s3b1_lvl
    ldr x12, [sp, #136]
    ldr x13, [sp, #120]
    sub x14, x13, x0
    sub x14, x14, #1
    cmp w12, #0
    csel x14, x14, x0, ne
    lsl x7, x14, #6
    mov w12, wzr
    ldr x16, [sp, #136]
    cbnz w16, .Lp34_s3b1_t1_z
    add x15, x25, x7
    ld1d {z0.d}, p0/z, [x15]
    mov za0v.d[w12, 0], p0/m, z0.d
    b .Lp34_s3b1_t1_mvm
.Lp34_s3b1_t1_z:
    zero {za0.d}
.Lp34_s3b1_t1_mvm:
    ldr w8, [x3, x0, lsl #2]
    add x16, x0, #1
    ldr w9, [x3, x16, lsl #2]
    P34_CSR_DRAIN_B1 za0, x8, x9, x4, x5, x26
    mov w12, wzr
    mov z4.d, p0/m, za0v.d[w12, 0]
    lsr x8, x7, #6
    madd x8, x8, x23, x6
    zero {za0.d}
    P34_DINV1_FMOPA za0
    ldr x16, [sp, #136]
    cbnz w16, .Lp34_s3b1_t1_bwd
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    add x16, x26, x7
    st1d {z0.d}, p0, [x16]
    b .Lp34_s3b1_adv1
.Lp34_s3b1_t1_bwd:
    P34_BWD_STORE1 za0, x7
.Lp34_s3b1_adv1:
    add x0, x0, #1
    b .Lp34_s3b1_tail1

.Lp34_s3b1_done:
    faddv d0, p0, z26.d
    fsqrt d0, d0
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret

// ============================================================================
// S3 FUSED FORWARD B=2 (col 0 = r = +L*z, col 1 = -L*y; D_inv*(col0+col1) -> y)
// Internal streaming call: x0=args. Returns d0 = absmax(r), d1 = sumsq(r).
// ============================================================================
.macro P34_S3_ACC_NORM_AND_ADD4 t0, t1, t2, t3
    mov w12, wzr
    // col 0 = exact r_i
    mov z20.d, p0/m, \t0\()v.d[w12, 0]
    mov z21.d, p0/m, \t1\()v.d[w12, 0]
    mov z22.d, p0/m, \t2\()v.d[w12, 0]
    mov z23.d, p0/m, \t3\()v.d[w12, 0]
    // col 1 = -L_i * y
    mov z4.d,  p0/m, \t0\()v.d[w12, 1]
    mov z5.d,  p0/m, \t1\()v.d[w12, 1]
    mov z6.d,  p0/m, \t2\()v.d[w12, 1]
    mov z7.d,  p0/m, \t3\()v.d[w12, 1]
    // Fused absmax + sumsq on exact r_i (z24=absmax, z25=sumsq)
    fabs z0.d, p0/m, z20.d; fmax z24.d, p0/m, z24.d, z0.d; fmla z25.d, p0/m, z20.d, z20.d
    fabs z1.d, p0/m, z21.d; fmax z24.d, p0/m, z24.d, z1.d; fmla z25.d, p0/m, z21.d, z21.d
    fabs z2.d, p0/m, z22.d; fmax z24.d, p0/m, z24.d, z2.d; fmla z25.d, p0/m, z22.d, z22.d
    fabs z3.d, p0/m, z23.d; fmax z24.d, p0/m, z24.d, z3.d; fmla z25.d, p0/m, z23.d, z23.d
    // z4..z7 = r_i - L_i * y
    fadd z4.d, p0/m, z4.d, z20.d
    fadd z5.d, p0/m, z5.d, z21.d
    fadd z6.d, p0/m, z6.d, z22.d
    fadd z7.d, p0/m, z7.d, z23.d
.endm

.p2align 4
.Lp34_s3_fwd_b2:
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    ldr x10, [x0, #P34A_LEVELS]; str x10, [sp, #112]
    ldr x2,  [x0, #P34A_LEVEL_PTR]
    ldr x3,  [x0, #P34A_LOWER_ROW]
    ldr x4,  [x0, #P34A_LOWER_COL]
    ldr x5,  [x0, #P34A_LOWER_BLK]
    ldr x6,  [x0, #P34A_DINV]
    ldr x25, [x0, #P34A_NEG_Z]
    ldr x26, [x0, #P34A_Y]
    mov x19, #5; mov x20, #10; mov x21, #15; mov x22, #20; mov x23, #200
    mov x30, #200
    dup z24.d, #0                       // absmax
    dup z25.d, #0                       // sumsq
    str xzr, [sp, #104]                 // lvl = 0

.Lp34_s3b2_lvl:
    ldr x10, [sp, #104]
    ldr x11, [sp, #112]
    cmp x10, x11
    b.hs .Lp34_s3b2_done
    ldr w0,  [x2, x10, lsl #2]
    add x11, x10, #1
    ldr w24, [x2, x11, lsl #2]
    str x11, [sp, #104]
    mov x16, #-1
    str x16, [sp, #128]                 // pending_b_off = -1

.Lp34_s3b2_chk8:
    sub x16, x24, x0
    cmp x16, #8
    b.lo .Lp34_s3b2_flush_tail
    lsl x7, x0, #6                      // 64*phys

    // 1. Group A B=2 MVM (za0..za3)
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_CSR_RUN4_B2 za0, za1, za2, za3, x0, x25, x26

    // 2. Flush prev Group B (za4..za7) -> 0-cycle stall!
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s3b2_b_mvm
    P34_FWD_STORE4 za4, za5, za6, za7, x17

.Lp34_s3b2_b_mvm:
    // 3. Group B B=2 MVM (za4..za7) -> hides Group A readback!
    add x1, x0, #4
    add x17, x7, #256
    str x17, [sp, #128]
    zero {za4.d, za5.d, za6.d, za7.d}
    P34_CSR_RUN4_B2 za4, za5, za6, za7, x1, x25, x26

    // 4. Group A norm + add + D_inv (za0..za3) -> hides Group B readback!
    P34_S3_ACC_NORM_AND_ADD4 za0, za1, za2, za3
    madd x8, x0, x23, x6
    add x9, x8, #200; add x10, x8, #400; add x11, x8, #600
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_DINV4_FMOPA za0, za1, za2, za3

    // 5. Group B norm + add + D_inv (za4..za7) -> hides Group A D_inv readback!
    P34_S3_ACC_NORM_AND_ADD4 za4, za5, za6, za7
    add x1, x0, #4
    madd x8, x1, x23, x6
    add x9, x8, #200; add x10, x8, #400; add x11, x8, #600
    zero {za4.d, za5.d, za6.d, za7.d}
    P34_DINV4_FMOPA za4, za5, za6, za7

    // 6. Flush Group A -> 0-cycle stall!
    P34_FWD_STORE4 za0, za1, za2, za3, x7
    add x0, x0, #8
    b .Lp34_s3b2_chk8

.Lp34_s3b2_flush_tail:
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s3b2_chk4
    P34_FWD_STORE4 za4, za5, za6, za7, x17

.Lp34_s3b2_chk4:
    sub x16, x24, x0
    cmp x16, #4
    b.lo .Lp34_s3b2_tail1
    lsl x7, x0, #6
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_CSR_RUN4_B2 za0, za1, za2, za3, x0, x25, x26
    P34_S3_ACC_NORM_AND_ADD4 za0, za1, za2, za3
    madd x8, x0, x23, x6
    add x9, x8, #200; add x10, x8, #400; add x11, x8, #600
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_DINV4_FMOPA za0, za1, za2, za3
    P34_FWD_STORE4 za0, za1, za2, za3, x7
    add x0, x0, #4

.Lp34_s3b2_tail1:
    cmp x0, x24
    b.hs .Lp34_s3b2_lvl
    lsl x7, x0, #6
    zero {za0.d}
    ldr w8, [x3, x0, lsl #2]
    add x16, x0, #1
    ldr w9, [x3, x16, lsl #2]
    P34_CSR_DRAIN_B2 za0, x8, x9, x4, x5, x25, x26
    mov w12, wzr
    mov z20.d, p0/m, za0v.d[w12, 0]
    mov z4.d,  p0/m, za0v.d[w12, 1]
    fabs z0.d, p0/m, z20.d; fmax z24.d, p0/m, z24.d, z0.d; fmla z25.d, p0/m, z20.d, z20.d
    fadd z4.d, p0/m, z4.d, z20.d
    madd x8, x0, x23, x6
    zero {za0.d}
    P34_DINV1_FMOPA za0
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    add x16, x26, x7
    st1d {z0.d}, p0, [x16]
    add x0, x0, #1
    b .Lp34_s3b2_tail1

.Lp34_s3b2_done:
    fmaxv d0, p0, z24.d
    faddv d1, p0, z25.d
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret

// ============================================================================
// S4 PRE-TRANSFORMED PASSES (ZERO diagonal multiply in fwd_b2 and bwd!)
// ============================================================================

// S4 Forward B=1 (iter 0 / exact residual): y_i = D_inv[i]*r[i] - Lbar[i]*y
.p2align 4
.Lp34_s4_fwd_b1:
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    ldr x10, [x0, #P34A_LEVELS]; str x10, [sp, #112]
    ldr x2,  [x0, #P34A_LEVEL_PTR]
    ldr x3,  [x0, #P34A_LOWER_ROW]
    ldr x4,  [x0, #P34A_LOWER_COL]
    ldr x5,  [x0, #P34A_LOWER_BLK]
    ldr x6,  [x0, #P34A_DINV]
    ldr x25, [x0, #P34A_RHS]
    ldr x26, [x0, #P34A_Y]
    mov x19, #5; mov x20, #10; mov x21, #15; mov x22, #20; mov x23, #200
    str xzr, [sp, #104]

.Lp34_s4b1_lvl:
    ldr x10, [sp, #104]
    ldr x11, [sp, #112]
    cmp x10, x11
    b.hs .Lp34_s4b1_done
    ldr w0,  [x2, x10, lsl #2]
    add x11, x10, #1
    ldr w24, [x2, x11, lsl #2]
    str x11, [sp, #104]
    mov x16, #-1
    str x16, [sp, #128]                 // pending Group B offset

.Lp34_s4b1_chk8:
    sub x16, x24, x0
    cmp x16, #8
    b.lo .Lp34_s4b1_flush_tail
    lsl x7, x0, #6
    // Group A: D_inv*rhs into za0..3, then -Lbar*y
    add x15, x25, x7
    ld1d {z4.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z5.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z6.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z7.d}, p0/z, [x15]
    madd x8, x0, x23, x6
    add x9, x8, #200; add x10, x8, #400; add x11, x8, #600
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_DINV4_FMOPA za0, za1, za2, za3
    P34_CSR_RUN4_B1 za0, za1, za2, za3, x0, x26
    // Flush prev Group B (0-cycle stall!)
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s4b1_grp_b
    P34_FWD_STORE4 za4, za5, za6, za7, x17
.Lp34_s4b1_grp_b:
    add x1, x0, #4
    add x17, x7, #256
    str x17, [sp, #128]
    add x15, x25, x17
    ld1d {z4.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z5.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z6.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z7.d}, p0/z, [x15]
    madd x8, x1, x23, x6
    add x9, x8, #200; add x10, x8, #400; add x11, x8, #600
    zero {za4.d, za5.d, za6.d, za7.d}
    P34_DINV4_FMOPA za4, za5, za6, za7
    P34_CSR_RUN4_B1 za4, za5, za6, za7, x1, x26
    // Flush Group A (0-cycle stall!)
    P34_FWD_STORE4 za0, za1, za2, za3, x7
    add x0, x0, #8
    b .Lp34_s4b1_chk8

.Lp34_s4b1_flush_tail:
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s4b1_chk4
    P34_FWD_STORE4 za4, za5, za6, za7, x17

.Lp34_s4b1_chk4:
    sub x16, x24, x0
    cmp x16, #4
    b.lo .Lp34_s4b1_tail1
    lsl x7, x0, #6
    add x15, x25, x7
    ld1d {z4.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z5.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z6.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z7.d}, p0/z, [x15]
    madd x8, x0, x23, x6
    add x9, x8, #200; add x10, x8, #400; add x11, x8, #600
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_DINV4_FMOPA za0, za1, za2, za3
    P34_CSR_RUN4_B1 za0, za1, za2, za3, x0, x26
    P34_FWD_STORE4 za0, za1, za2, za3, x7
    add x0, x0, #4

.Lp34_s4b1_tail1:
    cmp x0, x24
    b.hs .Lp34_s4b1_lvl
    lsl x7, x0, #6
    add x15, x25, x7
    ld1d {z4.d}, p0/z, [x15]
    madd x8, x0, x23, x6
    zero {za0.d}
    P34_DINV1_FMOPA za0
    ldr w8, [x3, x0, lsl #2]
    add x16, x0, #1
    ldr w9, [x3, x16, lsl #2]
    P34_CSR_DRAIN_B1 za0, x8, x9, x4, x5, x26
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    add x16, x26, x7
    st1d {z0.d}, p0, [x16]
    add x0, x0, #1
    b .Lp34_s4b1_tail1

.Lp34_s4b1_done:
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret

// S4/S5 B=2 FusedForward flush helper:
//   col 0 = rbar, scaled by dnorm[cell] into z24(absmax) / z25(sumsq)
//   y = col 0 + col 1 -> st1d to y_base[cell]
// Expects x6 = dnorm_base, x26 = y_base, cell_idx in cell_reg
.macro P34_S4_B2_FLUSH4 t0, t1, t2, t3, cell_reg
    mov w12, wzr
    mov z20.d, p0/m, \t0\()v.d[w12, 0]
    mov z21.d, p0/m, \t1\()v.d[w12, 0]
    mov z22.d, p0/m, \t2\()v.d[w12, 0]
    mov z23.d, p0/m, \t3\()v.d[w12, 0]
    mov z4.d,  p0/m, \t0\()v.d[w12, 1]
    mov z5.d,  p0/m, \t1\()v.d[w12, 1]
    mov z6.d,  p0/m, \t2\()v.d[w12, 1]
    mov z7.d,  p0/m, \t3\()v.d[w12, 1]
    // y = rbar + (-Lbar*y)
    fadd z4.d, p0/m, z4.d, z20.d
    fadd z5.d, p0/m, z5.d, z21.d
    fadd z6.d, p0/m, z6.d, z22.d
    fadd z7.d, p0/m, z7.d, z23.d
    add x16, x26, \cell_reg, lsl #6
    st1d {z4.d}, p0, [x16]; add x16, x16, #64
    st1d {z5.d}, p0, [x16]; add x16, x16, #64
    st1d {z6.d}, p0, [x16]; add x16, x16, #64
    st1d {z7.d}, p0, [x16]
    // Weighted residual upper bound: ||D_i||_F * rbar_i (skipped when dnorm == NULL in fixed-sweep mode)
    cbz x6, .Lp34_s4fl_nodn_\@
    add x16, x6, \cell_reg, lsl #3
    ld1rd {z8.d},  p0/z, [x16, #0]
    ld1rd {z9.d},  p0/z, [x16, #8]
    ld1rd {z10.d}, p0/z, [x16, #16]
    ld1rd {z11.d}, p0/z, [x16, #24]
    fmul z20.d, p0/m, z20.d, z8.d
    fmul z21.d, p0/m, z21.d, z9.d
    fmul z22.d, p0/m, z22.d, z10.d
    fmul z23.d, p0/m, z23.d, z11.d
    fabs z0.d, p0/m, z20.d; fmax z24.d, p0/m, z24.d, z0.d; fmla z25.d, p0/m, z20.d, z20.d
    fabs z1.d, p0/m, z21.d; fmax z24.d, p0/m, z24.d, z1.d; fmla z25.d, p0/m, z21.d, z21.d
    fabs z2.d, p0/m, z22.d; fmax z24.d, p0/m, z24.d, z2.d; fmla z25.d, p0/m, z22.d, z22.d
    fabs z3.d, p0/m, z23.d; fmax z24.d, p0/m, z24.d, z3.d; fmla z25.d, p0/m, z23.d, z23.d
.Lp34_s4fl_nodn_\@:
.endm

// Fixed K=3: later levels consume w = old neg_z + current y. A level
// has no internal dependencies, so these stores can replace neg_z in place.
// The following backward sweep writes the raw neg_z for the next iteration.
.macro P7_FWD_STORE4 t0, t1, t2, t3, cell_reg
    mov w12, wzr
    mov z0.d, p0/m, \t0\()v.d[w12, 0]
    mov z1.d, p0/m, \t1\()v.d[w12, 0]
    mov z2.d, p0/m, \t2\()v.d[w12, 0]
    mov z3.d, p0/m, \t3\()v.d[w12, 0]
    add x16, x26, \cell_reg, lsl #6
    st1d {z0.d}, p0, [x16]; add x16, x16, #64
    st1d {z1.d}, p0, [x16]; add x16, x16, #64
    st1d {z2.d}, p0, [x16]; add x16, x16, #64
    st1d {z3.d}, p0, [x16]
    add x16, x25, \cell_reg, lsl #6
    add x15, x16, #64
    add x14, x16, #128
    add x13, x16, #192
    ld1d {z4.d}, p0/z, [x16]; ld1d {z5.d}, p0/z, [x15]
    ld1d {z6.d}, p0/z, [x14]; ld1d {z7.d}, p0/z, [x13]
    fadd z4.d, p0/m, z4.d, z0.d
    fadd z5.d, p0/m, z5.d, z1.d
    fadd z6.d, p0/m, z6.d, z2.d
    fadd z7.d, p0/m, z7.d, z3.d
    st1d {z4.d}, p0, [x16]; st1d {z5.d}, p0, [x15]
    st1d {z6.d}, p0, [x14]; st1d {z7.d}, p0, [x13]
.endm

.macro P7_FWD_STORE1 tile, cell_reg
    mov w12, wzr
    mov z4.d, p0/m, \tile\()v.d[w12, 0]
    add x16, x26, \cell_reg, lsl #6
    st1d {z4.d}, p0, [x16]
    add x16, x25, \cell_reg, lsl #6
    ld1d {z8.d}, p0/z, [x16]
    fadd z4.d, p0/m, z4.d, z8.d
    st1d {z4.d}, p0, [x16]
.endm

// S4 Forward B=2 (ZERO diagonal read/multiply! 4+4 ping-pong!)
.p2align 4
.macro P34_S4_FWD_RECURRENT entry, single
\entry:
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    ldr x10, [x0, #P34A_LEVELS]; str x10, [sp, #112]
    ldr x2,  [x0, #P34A_LEVEL_PTR]
    ldr x3,  [x0, #P34A_LOWER_ROW]
    ldr x4,  [x0, #P34A_LOWER_COL]
    ldr x5,  [x0, #P34A_LOWER_BLK]
    .if !\single
    ldr x6,  [x0, #P34A_DNORM]
    .endif
    ldr x25, [x0, #P34A_NEG_Z]
    ldr x26, [x0, #P34A_Y]
    mov x19, #5; mov x20, #10; mov x21, #15; mov x22, #20; mov x23, #200
    .if !\single
    dup z24.d, #0
    dup z25.d, #0
    .endif
    str xzr, [sp, #104]

.Lp34_s4b2_lvl\@:
    ldr x10, [sp, #104]
    ldr x11, [sp, #112]
    cmp x10, x11
    b.hs .Lp34_s4b2_done\@
    ldr w0,  [x2, x10, lsl #2]
    add x11, x10, #1
    ldr w24, [x2, x11, lsl #2]
    str x11, [sp, #104]
    mov x16, #-1
    str x16, [sp, #128]                 // pending Group B cell index

.Lp34_s4b2_chk8\@:
    sub x16, x24, x0
    cmp x16, #8
    b.lo .Lp34_s4b2_flush_tail\@
    // 1. Group A B=2 MVM (za0..za3)
    zero {za0.d, za1.d, za2.d, za3.d}
    .if \single
    P34_CSR_RUN4_B1 za0, za1, za2, za3, x0, x25
    .else
    P34_CSR_RUN4_B2 za0, za1, za2, za3, x0, x25, x26
    .endif
    // 2. Flush prev Group B (za4..za7) -> 0-cycle stall!
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s4b2_grp_b\@
    .if \single
    P7_FWD_STORE4 za4, za5, za6, za7, x17
    .else
    P34_S4_B2_FLUSH4 za4, za5, za6, za7, x17
    .endif
.Lp34_s4b2_grp_b\@:
    // 3. Group B B=2 MVM (za4..za7) -> hides Group A readback!
    add x1, x0, #4
    str x1, [sp, #128]
    zero {za4.d, za5.d, za6.d, za7.d}
    .if \single
    P34_CSR_RUN4_B1 za4, za5, za6, za7, x1, x25
    .else
    P34_CSR_RUN4_B2 za4, za5, za6, za7, x1, x25, x26
    .endif
    // 4. Flush Group A (za0..za3) -> 0-cycle stall!
    .if \single
    P7_FWD_STORE4 za0, za1, za2, za3, x0
    .else
    P34_S4_B2_FLUSH4 za0, za1, za2, za3, x0
    .endif
    add x0, x0, #8
    b .Lp34_s4b2_chk8\@

.Lp34_s4b2_flush_tail\@:
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s4b2_chk4\@
    .if \single
    P7_FWD_STORE4 za4, za5, za6, za7, x17
    .else
    P34_S4_B2_FLUSH4 za4, za5, za6, za7, x17
    .endif

.Lp34_s4b2_chk4\@:
    sub x16, x24, x0
    cmp x16, #4
    b.lo .Lp34_s4b2_tail1\@
    zero {za0.d, za1.d, za2.d, za3.d}
    .if \single
    P34_CSR_RUN4_B1 za0, za1, za2, za3, x0, x25
    .else
    P34_CSR_RUN4_B2 za0, za1, za2, za3, x0, x25, x26
    .endif
    .if \single
    P7_FWD_STORE4 za0, za1, za2, za3, x0
    .else
    P34_S4_B2_FLUSH4 za0, za1, za2, za3, x0
    .endif
    add x0, x0, #4

.Lp34_s4b2_tail1\@:
    cmp x0, x24
    b.hs .Lp34_s4b2_lvl\@
    zero {za0.d}
    ldr w8, [x3, x0, lsl #2]
    add x16, x0, #1
    ldr w9, [x3, x16, lsl #2]
    .if \single
    P34_CSR_DRAIN_B1 za0, x8, x9, x4, x5, x25
    .else
    P34_CSR_DRAIN_B2 za0, x8, x9, x4, x5, x25, x26
    .endif
    .if \single
    P7_FWD_STORE1 za0, x0
    .else
    mov w12, wzr
    mov z20.d, p0/m, za0v.d[w12, 0]
    mov z4.d,  p0/m, za0v.d[w12, 1]
    fadd z4.d, p0/m, z4.d, z20.d
    add x16, x26, x0, lsl #6
    st1d {z4.d}, p0, [x16]
    cbz x6, .Lp34_s4b2_t1_nodn\@
    add x16, x6, x0, lsl #3
    ld1rd {z8.d}, p0/z, [x16]
    fmul z20.d, p0/m, z20.d, z8.d
    fabs z0.d, p0/m, z20.d; fmax z24.d, p0/m, z24.d, z0.d; fmla z25.d, p0/m, z20.d, z20.d
.Lp34_s4b2_t1_nodn\@:
    .endif
    add x0, x0, #1
    b .Lp34_s4b2_tail1\@

.Lp34_s4b2_done\@:
    .if !\single
    fmaxv d0, p0, z24.d
    faddv d1, p0, z25.d
    .endif
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret
.endm

P34_S4_FWD_RECURRENT .Lp34_s4_fwd_b2, 0
#ifdef CFD_SME_P7_KERNEL
.p2align 4
P34_S4_FWD_RECURRENT .Lp34_s4_fwd_single, 1
#endif


// S4 Backward (ZERO diagonal read/multiply! 4+4 ping-pong!)
// x0 = args, w1 = fuse_x_and_negz. Returns d0 = ||z||_2.
.p2align 4
.Lp34_s4_bwd:
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    ldr x10, [x0, #P34A_LEVELS]; str x10, [sp, #104]
    ldr x11, [x0, #P34A_CELLS];  str x11, [sp, #120]
    ldr x2,  [x0, #P34A_LEVEL_PTR]
    ldr x3,  [x0, #P34A_UPPER_ROW]
    ldr x4,  [x0, #P34A_UPPER_COL]
    ldr x5,  [x0, #P34A_UPPER_BLK]
    ldr x25, [x0, #P34A_Y]
    ldr x26, [x0, #P34A_DQ]
#ifdef CFD_SME_P7_KERNEL
    str w1, [sp, #112]
    and w1, w1, #3
#endif
    mov x27, #0
    mov x28, #0
    cbz w1, .Lp34_s4bw_nofuse
    ldr x28, [x0, #P34A_X]
    cmp w1, #2
    b.eq .Lp34_s4bw_nofuse
    ldr x27, [x0, #P34A_NEG_Z]
.Lp34_s4bw_nofuse:
    mov x19, #5; mov x20, #10; mov x21, #15; mov x22, #20; mov x23, #200
    mov x29, #-64
    dup z26.d, #0

.Lp34_s4bw_lvl:
    ldr x10, [sp, #104]
    cbz x10, .Lp34_s4bw_done
    sub x10, x10, #1
    str x10, [sp, #104]
    ldr w11, [x2, x10, lsl #2]
    add x12, x10, #1
    ldr w12, [x2, x12, lsl #2]
    ldr x13, [sp, #120]
    sub x0,  x13, x12                   // phys_begin
    sub x24, x13, x11                   // phys_end
    mov x16, #-1
    str x16, [sp, #128]                 // pending Group B log_off

.Lp34_s4bw_chk8:
    sub x16, x24, x0
    cmp x16, #8
    b.lo .Lp34_s4bw_flush_tail
    ldr x13, [sp, #120]
    sub x14, x13, x0
    sub x14, x14, #1
    lsl x7, x14, #6                     // 64 * l0
    // Group A (-Ubar*dq -> za0..3)
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_CSR_RUN4_B1 za0, za1, za2, za3, x0, x26
    // Flush prev Group B (0-cycle stall!)
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s4bw_grp_b
    P34_BWD_STORE4 za4, za5, za6, za7, x17, P34_BWD_PHASE7
.Lp34_s4bw_grp_b:
    add x1, x0, #4
    sub x17, x7, #256
    str x17, [sp, #128]
    zero {za4.d, za5.d, za6.d, za7.d}
    P34_CSR_RUN4_B1 za4, za5, za6, za7, x1, x26
    // Flush Group A (0-cycle stall!)
    P34_BWD_STORE4 za0, za1, za2, za3, x7, P34_BWD_PHASE7
    add x0, x0, #8
    b .Lp34_s4bw_chk8

.Lp34_s4bw_flush_tail:
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s4bw_chk4
    P34_BWD_STORE4 za4, za5, za6, za7, x17, P34_BWD_PHASE7

.Lp34_s4bw_chk4:
    sub x16, x24, x0
    cmp x16, #4
    b.lo .Lp34_s4bw_tail1
    ldr x13, [sp, #120]
    sub x14, x13, x0
    sub x14, x14, #1
    lsl x7, x14, #6
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_CSR_RUN4_B1 za0, za1, za2, za3, x0, x26
    P34_BWD_STORE4 za0, za1, za2, za3, x7, P34_BWD_PHASE7
    add x0, x0, #4

.Lp34_s4bw_tail1:
    cmp x0, x24
    b.hs .Lp34_s4bw_lvl
    ldr x13, [sp, #120]
    sub x14, x13, x0
    sub x14, x14, #1
    lsl x7, x14, #6
    zero {za0.d}
    ldr w8, [x3, x0, lsl #2]
    add x16, x0, #1
    ldr w9, [x3, x16, lsl #2]
    P34_CSR_DRAIN_B1 za0, x8, x9, x4, x5, x26
    P34_BWD_STORE1 za0, x7, P34_BWD_PHASE7
    add x0, x0, #1
    b .Lp34_s4bw_tail1

.Lp34_s4bw_done:
#ifdef CFD_SME_P7_KERNEL
    ldr w16, [sp, #112]
    tbnz w16, #P34_BWD_SKIP_NORM_BIT, .Lp7_s4bw_restore
#endif
    faddv d0, p0, z26.d
    fsqrt d0, d0
.Lp7_s4bw_restore:
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret

// ============================================================================
// Phase 4 (S5): SELL-4 AoSoA Single-Stream + deg==3 Branchless Unrolled Fast Path!
// Both Forward and Backward run FORWARD (+64 B) within each level!
// ============================================================================


// Run one SELL-4 slice (deg in w_deg) for B=2 with deg==3 unrolled fast path!
.macro P34_SELL4_SLICE_B2 t0, t1, t2, t3, deg_w, col_ptr, blk_ptr, negz_base, y_base
    cmp \deg_w, #3
    b.ne .Lp34_s5b2_gen_\@
    P34_SELL4_STEP_B2 \t0, \t1, \t2, \t3, \col_ptr, \blk_ptr, \negz_base, \y_base
    P34_SELL4_STEP_B2 \t0, \t1, \t2, \t3, \col_ptr, \blk_ptr, \negz_base, \y_base
    P34_SELL4_STEP_B2 \t0, \t1, \t2, \t3, \col_ptr, \blk_ptr, \negz_base, \y_base
    b .Lp34_s5b2_end_\@
.Lp34_s5b2_gen_\@:
    cbz \deg_w, .Lp34_s5b2_end_\@
.Lp34_s5b2_lp_\@:
    P34_SELL4_STEP_B2 \t0, \t1, \t2, \t3, \col_ptr, \blk_ptr, \negz_base, \y_base
    subs \deg_w, \deg_w, #1
    b.ne .Lp34_s5b2_lp_\@
.Lp34_s5b2_end_\@:
.endm

// S5 Forward B=1 (iter 0 / exact residual): D_inv*rhs - SELL4(Lbar)*y
.p2align 4
.Lp34_s5_fwd_b1:
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    str x0, [sp, #96]
    ldr x10, [x0, #P34A_LEVELS];      str x10, [sp, #112]
    ldr x2,  [x0, #P34A_LEVEL_PTR]
    ldr x3,  [x0, #P34A_L_SLICE_DEG]    // running slice_deg pointer!
    ldr x4,  [x0, #P34A_L_SLICE_COL]    // running col_stream pointer!
    ldr x5,  [x0, #P34A_L_SLICE_BLK]    // running blk_stream pointer!
    ldr x6,  [x0, #P34A_DINV]
    ldr x25, [x0, #P34A_RHS]
    ldr x26, [x0, #P34A_Y]
    mov x19, #5; mov x20, #10; mov x21, #15; mov x22, #20; mov x23, #200
    str xzr, [sp, #104]                 // lvl = 0
    str xzr, [sp, #136]                 // tail_cell_idx = 0

.Lp34_s5b1_lvl:
    ldr x10, [sp, #104]
    ldr x11, [sp, #112]
    cmp x10, x11
    b.hs .Lp34_s5b1_done
    ldr w0,  [x2, x10, lsl #2]
    add x11, x10, #1
    ldr w24, [x2, x11, lsl #2]
    str x11, [sp, #104]
    mov x16, #-1
    str x16, [sp, #128]                 // pending Group B byte offset

.Lp34_s5b1_chk8:
    sub x16, x24, x0
    cmp x16, #8
    b.lo .Lp34_s5b1_flush_tail
    lsl x7, x0, #6
    // Group A: D_inv*rhs + SELL-4 Lbar*y (za0..za3)
    add x15, x25, x7
    ld1d {z4.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z5.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z6.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z7.d}, p0/z, [x15]
    madd x8, x0, x23, x6
    add x9, x8, #200; add x10, x8, #400; add x11, x8, #600
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_DINV4_FMOPA za0, za1, za2, za3
    ldr w16, [x3], #4
    P34_SELL4_SLICE_B1 za0, za1, za2, za3, w16, x4, x5, x26
    // Flush prev Group B (0-cycle stall!)
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s5b1_grp_b
    P34_FWD_STORE4 za4, za5, za6, za7, x17
.Lp34_s5b1_grp_b:
    add x1, x0, #4
    add x17, x7, #256
    str x17, [sp, #128]
    add x15, x25, x17
    ld1d {z4.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z5.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z6.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z7.d}, p0/z, [x15]
    madd x8, x1, x23, x6
    add x9, x8, #200; add x10, x8, #400; add x11, x8, #600
    zero {za4.d, za5.d, za6.d, za7.d}
    P34_DINV4_FMOPA za4, za5, za6, za7
    ldr w16, [x3], #4
    P34_SELL4_SLICE_B1 za4, za5, za6, za7, w16, x4, x5, x26
    // Flush Group A (0-cycle stall!)
    P34_FWD_STORE4 za0, za1, za2, za3, x7
    add x0, x0, #8
    b .Lp34_s5b1_chk8

.Lp34_s5b1_flush_tail:
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s5b1_chk4
    P34_FWD_STORE4 za4, za5, za6, za7, x17

.Lp34_s5b1_chk4:
    sub x16, x24, x0
    cmp x16, #4
    b.lo .Lp34_s5b1_tail1
    lsl x7, x0, #6
    add x15, x25, x7
    ld1d {z4.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z5.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z6.d}, p0/z, [x15]; add x15, x15, #64
    ld1d {z7.d}, p0/z, [x15]
    madd x8, x0, x23, x6
    add x9, x8, #200; add x10, x8, #400; add x11, x8, #600
    zero {za0.d, za1.d, za2.d, za3.d}
    P34_DINV4_FMOPA za0, za1, za2, za3
    ldr w16, [x3], #4
    P34_SELL4_SLICE_B1 za0, za1, za2, za3, w16, x4, x5, x26
    P34_FWD_STORE4 za0, za1, za2, za3, x7
    add x0, x0, #4

.Lp34_s5b1_tail1:
    cmp x0, x24
    b.hs .Lp34_s5b1_lvl
    ldr x13, [sp, #96]                  // args
    ldr x27, [x13, #P34A_L_TAIL_ROW]
    ldr x28, [x13, #P34A_L_TAIL_COL]
    ldr x29, [x13, #P34A_L_TAIL_BLK]
    ldr x30, [sp, #136]                 // tail_cell_idx
.Lp34_s5b1_t1_lp:
    lsl x7, x0, #6
    add x15, x25, x7
    ld1d {z4.d}, p0/z, [x15]
    madd x8, x0, x23, x6
    zero {za0.d}
    P34_DINV1_FMOPA za0
    ldr w8, [x27, x30, lsl #2]
    add x30, x30, #1
    ldr w9, [x27, x30, lsl #2]
    P34_CSR_DRAIN_B1 za0, x8, x9, x28, x29, x26
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    add x16, x26, x7
    st1d {z0.d}, p0, [x16]
    add x0, x0, #1
    cmp x0, x24
    b.lo .Lp34_s5b1_t1_lp
    str x30, [sp, #136]
    b .Lp34_s5b1_lvl

.Lp34_s5b1_done:
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret

// S5 Forward B=2 (SELL-4 AoSoA + deg==3 unrolled + 4+4 ping-pong + ZERO diagonal!)
.p2align 4
.macro P34_S5_FWD_RECURRENT entry, single
\entry:
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    str x0, [sp, #96]
    ldr x10, [x0, #P34A_LEVELS];      str x10, [sp, #112]
    ldr x2,  [x0, #P34A_LEVEL_PTR]
    ldr x3,  [x0, #P34A_L_SLICE_DEG]
    ldr x4,  [x0, #P34A_L_SLICE_COL]
    ldr x5,  [x0, #P34A_L_SLICE_BLK]
    .if !\single
    ldr x6,  [x0, #P34A_DNORM]
    .endif
    ldr x25, [x0, #P34A_NEG_Z]
    ldr x26, [x0, #P34A_Y]
    mov x19, #5; mov x20, #10; mov x21, #15; mov x22, #20; mov x23, #200
    .if !\single
    dup z24.d, #0
    dup z25.d, #0
    .endif
    str xzr, [sp, #104]
    str xzr, [sp, #136]                 // tail_cell_idx = 0

.Lp34_s5b2_lvl\@:
    ldr x10, [sp, #104]
    ldr x11, [sp, #112]
    cmp x10, x11
    b.hs .Lp34_s5b2_done\@
    ldr w0,  [x2, x10, lsl #2]
    add x11, x10, #1
    ldr w24, [x2, x11, lsl #2]
    str x11, [sp, #104]
    mov x16, #-1
    str x16, [sp, #128]                 // pending Group B cell index

.Lp34_s5b2_chk8\@:
    sub x16, x24, x0
    cmp x16, #8
    b.lo .Lp34_s5b2_flush_tail\@
    // 1. Group A B=2 SELL-4 (za0..za3)
    zero {za0.d, za1.d, za2.d, za3.d}
    ldr w16, [x3], #4
    .if \single
    P34_SELL4_SLICE_B1 za0, za1, za2, za3, w16, x4, x5, x25
    .else
    P34_SELL4_SLICE_B2 za0, za1, za2, za3, w16, x4, x5, x25, x26
    .endif
    // 2. Flush prev Group B (0-cycle stall!)
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s5b2_grp_b\@
    .if \single
    P7_FWD_STORE4 za4, za5, za6, za7, x17
    .else
    P34_S4_B2_FLUSH4 za4, za5, za6, za7, x17
    .endif
.Lp34_s5b2_grp_b\@:
    // 3. Group B B=2 SELL-4 (za4..za7) -> hides Group A readback!
    add x1, x0, #4
    str x1, [sp, #128]
    zero {za4.d, za5.d, za6.d, za7.d}
    ldr w16, [x3], #4
    .if \single
    P34_SELL4_SLICE_B1 za4, za5, za6, za7, w16, x4, x5, x25
    .else
    P34_SELL4_SLICE_B2 za4, za5, za6, za7, w16, x4, x5, x25, x26
    .endif
    // 4. Flush Group A (0-cycle stall!)
    .if \single
    P7_FWD_STORE4 za0, za1, za2, za3, x0
    .else
    P34_S4_B2_FLUSH4 za0, za1, za2, za3, x0
    .endif
    add x0, x0, #8
    b .Lp34_s5b2_chk8\@

.Lp34_s5b2_flush_tail\@:
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s5b2_chk4\@
    .if \single
    P7_FWD_STORE4 za4, za5, za6, za7, x17
    .else
    P34_S4_B2_FLUSH4 za4, za5, za6, za7, x17
    .endif

.Lp34_s5b2_chk4\@:
    sub x16, x24, x0
    cmp x16, #4
    b.lo .Lp34_s5b2_tail1\@
    zero {za0.d, za1.d, za2.d, za3.d}
    ldr w16, [x3], #4
    .if \single
    P34_SELL4_SLICE_B1 za0, za1, za2, za3, w16, x4, x5, x25
    .else
    P34_SELL4_SLICE_B2 za0, za1, za2, za3, w16, x4, x5, x25, x26
    .endif
    .if \single
    P7_FWD_STORE4 za0, za1, za2, za3, x0
    .else
    P34_S4_B2_FLUSH4 za0, za1, za2, za3, x0
    .endif
    add x0, x0, #4

.Lp34_s5b2_tail1\@:
    cmp x0, x24
    b.hs .Lp34_s5b2_lvl\@
    ldr x13, [sp, #96]
    ldr x27, [x13, #P34A_L_TAIL_ROW]
    ldr x28, [x13, #P34A_L_TAIL_COL]
    ldr x29, [x13, #P34A_L_TAIL_BLK]
    ldr x30, [sp, #136]
.Lp34_s5b2_t1_lp\@:
    zero {za0.d}
    ldr w8, [x27, x30, lsl #2]
    add x30, x30, #1
    ldr w9, [x27, x30, lsl #2]
    .if \single
    P34_CSR_DRAIN_B1 za0, x8, x9, x28, x29, x25
    .else
    P34_CSR_DRAIN_B2 za0, x8, x9, x28, x29, x25, x26
    .endif
    .if \single
    P7_FWD_STORE1 za0, x0
    .else
    mov w12, wzr
    mov z20.d, p0/m, za0v.d[w12, 0]
    mov z4.d,  p0/m, za0v.d[w12, 1]
    fadd z4.d, p0/m, z4.d, z20.d
    add x16, x26, x0, lsl #6
    st1d {z4.d}, p0, [x16]
    cbz x6, .Lp34_s5b2_t1_nodn\@
    add x16, x6, x0, lsl #3
    ld1rd {z8.d}, p0/z, [x16]
    fmul z20.d, p0/m, z20.d, z8.d
    fabs z0.d, p0/m, z20.d; fmax z24.d, p0/m, z24.d, z0.d; fmla z25.d, p0/m, z20.d, z20.d
.Lp34_s5b2_t1_nodn\@:
    .endif
    add x0, x0, #1
    cmp x0, x24
    b.lo .Lp34_s5b2_t1_lp\@
    str x30, [sp, #136]
    b .Lp34_s5b2_lvl\@

.Lp34_s5b2_done\@:
    .if !\single
    fmaxv d0, p0, z24.d
    faddv d1, p0, z25.d
    .endif
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret
.endm

P34_S5_FWD_RECURRENT .Lp34_s5_fwd_b2, 0
#ifdef CFD_SME_P7_KERNEL
.p2align 4
P34_S5_FWD_RECURRENT .Lp34_s5_fwd_single, 1
#endif


// S5 Backward (SELL-4 AoSoA + deg==3 unrolled + 4+4 ping-pong + ZERO diagonal!)
// Levels iterate levels-1..0, cells WITHIN each level iterate FORWARD (+64 B)!
// U slices and U tail are stored in exact execution order (levels-1..0, forward within level)!
.p2align 4
.Lp34_s5_bwd:
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    str x0, [sp, #96]
    ldr x10, [x0, #P34A_LEVELS];      str x10, [sp, #104]
    ldr x2,  [x0, #P34A_LEVEL_PTR]
    ldr x3,  [x0, #P34A_U_SLICE_DEG]
    ldr x4,  [x0, #P34A_U_SLICE_COL]
    ldr x5,  [x0, #P34A_U_SLICE_BLK]
    ldr x25, [x0, #P34A_Y]
    ldr x26, [x0, #P34A_DQ]
#ifdef CFD_SME_P7_KERNEL
    str w1, [sp, #112]
    and w1, w1, #3
#endif
    mov x27, #0
    mov x28, #0
    cbz w1, .Lp34_s5bw_nofuse
    ldr x28, [x0, #P34A_X]
    cmp w1, #2
    b.eq .Lp34_s5bw_nofuse
    ldr x27, [x0, #P34A_NEG_Z]
.Lp34_s5bw_nofuse:
    mov x19, #5; mov x20, #10; mov x21, #15; mov x22, #20; mov x23, #200
    mov x29, #64                        // FORWARD +64 B stride within level!
    dup z26.d, #0
    str xzr, [sp, #136]                 // tail_cell_idx = 0

.Lp34_s5bw_lvl:
    ldr x10, [sp, #104]
    cbz x10, .Lp34_s5bw_done
    sub x10, x10, #1
    str x10, [sp, #104]
    ldr w0,  [x2, x10, lsl #2]          // begin (inner cell index)
    add x11, x10, #1
    ldr w24, [x2, x11, lsl #2]          // end
    mov x16, #-1
    str x16, [sp, #128]                 // pending Group B byte offset

.Lp34_s5bw_chk8:
    sub x16, x24, x0
    cmp x16, #8
    b.lo .Lp34_s5bw_flush_tail
    lsl x7, x0, #6
    // Group A (-Ubar*dq -> za0..za3)
    zero {za0.d, za1.d, za2.d, za3.d}
    ldr w16, [x3], #4
    P34_SELL4_SLICE_B1 za0, za1, za2, za3, w16, x4, x5, x26
    // Flush prev Group B (0-cycle stall!)
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s5bw_grp_b
    P34_BWD_STORE4 za4, za5, za6, za7, x17, P34_BWD_PHASE7
.Lp34_s5bw_grp_b:
    add x17, x7, #256
    str x17, [sp, #128]
    zero {za4.d, za5.d, za6.d, za7.d}
    ldr w16, [x3], #4
    P34_SELL4_SLICE_B1 za4, za5, za6, za7, w16, x4, x5, x26
    // Flush Group A (0-cycle stall!)
    P34_BWD_STORE4 za0, za1, za2, za3, x7, P34_BWD_PHASE7
    add x0, x0, #8
    b .Lp34_s5bw_chk8

.Lp34_s5bw_flush_tail:
    ldr x17, [sp, #128]
    cmn x17, #1
    b.eq .Lp34_s5bw_chk4
    P34_BWD_STORE4 za4, za5, za6, za7, x17, P34_BWD_PHASE7

.Lp34_s5bw_chk4:
    sub x16, x24, x0
    cmp x16, #4
    b.lo .Lp34_s5bw_tail1
    lsl x7, x0, #6
    zero {za0.d, za1.d, za2.d, za3.d}
    ldr w16, [x3], #4
    P34_SELL4_SLICE_B1 za0, za1, za2, za3, w16, x4, x5, x26
    P34_BWD_STORE4 za0, za1, za2, za3, x7, P34_BWD_PHASE7
    add x0, x0, #4

.Lp34_s5bw_tail1:
    cmp x0, x24
    b.hs .Lp34_s5bw_lvl
    // Save x27/x28 across tail? No, x27=neg_z and x28=x are needed by P34_BWD_STORE1!
    // Use x1/x6/x14/x30 for tail pointers (x1, x6, x14, x30 are FREE here!)
    ldr x13, [sp, #96]
    ldr x1,  [x13, #P34A_U_TAIL_ROW]
    ldr x6,  [x13, #P34A_U_TAIL_COL]
    ldr x14, [x13, #P34A_U_TAIL_BLK]
    ldr x30, [sp, #136]
.Lp34_s5bw_t1_lp:
    lsl x7, x0, #6
    zero {za0.d}
    ldr w8, [x1, x30, lsl #2]
    add x30, x30, #1
    ldr w9, [x1, x30, lsl #2]
    P34_CSR_DRAIN_B1 za0, x8, x9, x6, x14, x26
    P34_BWD_STORE1 za0, x7, P34_BWD_PHASE7
    add x0, x0, #1
    cmp x0, x24
    b.lo .Lp34_s5bw_t1_lp
    str x30, [sp, #136]
    b .Lp34_s5bw_lvl

.Lp34_s5bw_done:
#ifdef CFD_SME_P7_KERNEL
    ldr w16, [sp, #112]
    tbnz w16, #P34_BWD_SKIP_NORM_BIT, .Lp7_s5bw_restore
#endif
    faddv d0, p0, z26.d
    fsqrt d0, d0
.Lp7_s5bw_restore:
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #144
    ret

// ============================================================================
// C-callable: void sme_p34_apply_streaming(SmeP34SolveArgs *args);
// Single standalone sweep (Forward B=1 + Backward without x update) for oracle check.
// ============================================================================
.global sme_p34_apply_streaming
.type sme_p34_apply_streaming,%function
sme_p34_apply_streaming:
    stp x29, x30, [sp, #-144]!
    stp x19, x20, [sp, #16]
    stp x21, x22, [sp, #32]
    stp d8,  d9,  [sp, #48]
    stp d10, d11, [sp, #64]
    stp d12, d13, [sp, #80]
    stp d14, d15, [sp, #96]
    mov x19, x0
    ldr x20, [x19, #P34A_MODE]
    smstart
    ptrue p0.d, vl5
    ptrue p1.d, vl1
    ptrue p2.d, vl2
    cmp x20, #P34_MODE_S3
    b.eq .Lp34_app_s3
    cmp x20, #P34_MODE_S4
    b.eq .Lp34_app_s4
    // S5
    mov x0, x19
    bl .Lp34_s5_fwd_b1
    mov x0, x19
    mov w1, #0
    bl .Lp34_s5_bwd
    b .Lp34_app_done
.Lp34_app_s3:
    mov x0, x19
    mov w1, #0
    mov w2, #0
    bl .Lp34_s3_pass_b1
    mov x0, x19
    mov w1, #1
    mov w2, #0
    bl .Lp34_s3_pass_b1
    b .Lp34_app_done
.Lp34_app_s4:
    mov x0, x19
    bl .Lp34_s4_fwd_b1
    mov x0, x19
    mov w1, #0
    bl .Lp34_s4_bwd
.Lp34_app_done:
    smstop
    ldp d14, d15, [sp, #96]
    ldp d12, d13, [sp, #80]
    ldp d10, d11, [sp, #64]
    ldp d8,  d9,  [sp, #48]
    ldp x21, x22, [sp, #32]
    ldp x19, x20, [sp, #16]
    ldp x29, x30, [sp], #144
    ret
.size sme_p34_apply_streaming, .-sme_p34_apply_streaming

// ============================================================================
// C-callable: uint64_t sme_p34_solve_streaming(SmeP34SolveArgs *args);
// Persistent single smstart/smstop domain across all FusedForward + Backward sweeps!
// ============================================================================
.p2align 3
.Lp34_const_low:    .double 1.0e-140
.Lp34_const_high:   .double 1.0e+140
.Lp34_const_s3_mul: .double 1.15
.Lp34_const_s4_mul: .double 2.50

#ifdef CFD_SME_P8_KERNEL
#include "cfd_bsr_sme_p8_solve.inc"
#endif
.global sme_p34_solve_streaming
.type sme_p34_solve_streaming,%function
sme_p34_solve_streaming:
    stp x29, x30, [sp, #-144]!
    stp x19, x20, [sp, #16]
    stp x21, x22, [sp, #32]
    stp x23, x24, [sp, #48]
    stp d8,  d9,  [sp, #64]
    stp d10, d11, [sp, #80]
    stp d12, d13, [sp, #96]
    stp d14, d15, [sp, #112]

    mov x19, x0                         // args
    ldr x20, [x19, #P34A_MODE]          // mode (1=S3, 2=S4, 3=S5)
    ldr x21, [x19, #P34A_START_SWEEP]   // sweeps done so far
    ldr x22, [x19, #P34A_MAX_SWEEPS]    // max_sweeps
    ldr x23, [x19, #P34A_USE_FUSED]     // 0 = start with B=1 from rhs/residual, 1 = start with B=2

    smstart
    ptrue p0.d, vl5
    ptrue p1.d, vl1
    ptrue p2.d, vl2

    isb
    mrs x24, cntvct_el0                 // start tick
    isb

    // Save scalar loop state on stack [sp+128..136]: [128]=z_norm_prev (double)
    ldr d0, [x19, #P34A_OUT_Z_NORM]
    str d0, [sp, #128]

    cmp x21, x22
    b.hs .Lp34_sol_maxiter

    // Fixed-sweep mode (tolerance <= 0): run exactly max_sweeps with NO residual norm or convergence checks!
    ldr d1, [x19, #P34A_TOLERANCE]
    fcmp d1, #0.0
    b.le .Lp34_sol_fixed

    cbnz x23, .Lp34_sol_fused_loop

    // --- Non-fused iteration (iter 0 or post-refinement exact residual) ---
    cmp x20, #P34_MODE_S3
    b.eq .Lp34_sol_b1_s3
    cmp x20, #P34_MODE_S4
    b.eq .Lp34_sol_b1_s4
    mov x0, x19; bl .Lp34_s5_fwd_b1
    mov x0, x19; mov w1, #1; bl .Lp34_s5_bwd
    b .Lp34_sol_b1_after
.Lp34_sol_b1_s3:
    mov x0, x19; mov w1, #0; mov w2, #0; bl .Lp34_s3_pass_b1
    mov x0, x19; mov w1, #1; mov w2, #1; bl .Lp34_s3_pass_b1
    b .Lp34_sol_b1_after
.Lp34_sol_b1_s4:
    mov x0, x19; bl .Lp34_s4_fwd_b1
    mov x0, x19; mov w1, #1; bl .Lp34_s4_bwd

.Lp34_sol_b1_after:
    // d0 = z_norm after sweep (x21+1)
    add x21, x21, #1
    str d0, [sp, #128]                  // z_norm_prev = z_norm
    str d0, [x19, #P34A_OUT_Z_NORM]
    // If z_norm == 0 or non-finite or sweeps >= max_sweeps -> verify!
    fmov x16, d0
    and x16, x16, #0x7fffffffffffffff
    mov x17, #0x7ff0000000000000
    cmp x16, x17
    b.hs .Lp34_sol_nonfinite
    fcmp d0, #0.0
    b.eq .Lp34_sol_verify
    cmp x21, x22
    b.hs .Lp34_sol_verify

    // --- Main FusedForward (B=2) + Backward loop ---
.Lp34_sol_fused_loop:
    cmp x20, #P34_MODE_S3
    b.eq .Lp34_sol_f2_s3
    cmp x20, #P34_MODE_S4
    b.eq .Lp34_sol_f2_s4
    mov x0, x19; bl .Lp34_s5_fwd_b2
    b .Lp34_sol_f2_check
.Lp34_sol_f2_s3:
    mov x0, x19; bl .Lp34_s3_fwd_b2
    b .Lp34_sol_f2_check
.Lp34_sol_f2_s4:
    mov x0, x19; bl .Lp34_s4_fwd_b2

.Lp34_sol_f2_check:
    // d0 = absmax, d1 = sumsq of residual AFTER sweep x21!
    fmov x16, d0
    mov x17, #0x7ff0000000000000
    cmp x16, x17
    b.hs .Lp34_sol_nonfinite
    fcmp d0, #0.0
    b.eq .Lp34_sol_zero_rel
    adrp x16, .Lp34_const_low
    ldr d2, [x16, :lo12:.Lp34_const_low]
    fcmp d0, d2
    b.lo .Lp34_sol_verify               // out-of-range scale -> exact C verify
    adrp x16, .Lp34_const_high
    ldr d2, [x16, :lo12:.Lp34_const_high]
    fcmp d0, d2
    b.hi .Lp34_sol_verify
    fsqrt d0, d1
    ldr d2, [x19, #P34A_RHS_NORM]
    fdiv d0, d0, d2                     // d0 = rel (after sweep x21)
    b .Lp34_sol_rel_ok
.Lp34_sol_zero_rel:
    fmov d0, xzr
.Lp34_sol_rel_ok:
    cmp x21, #1
    b.ne .Lp34_sol_not_first
    str d0, [x19, #P34A_OUT_FIRST_REL]
.Lp34_sol_not_first:
    str d0, [x19, #P34A_OUT_LAST_REL]
    str d0, [sp, #136]                  // save rel_prev (after sweep x21)
    ldr d1, [x19, #P34A_TOLERANCE]
    fcmp d0, d1
    b.ls .Lp34_sol_verify               // sweep x21 already converged! Stop BEFORE Backward!

    // Run Backward for sweep (x21 + 1)
    cmp x20, #P34_MODE_S3
    b.eq .Lp34_sol_bw_s3
    cmp x20, #P34_MODE_S4
    b.eq .Lp34_sol_bw_s4
    mov x0, x19; mov w1, #1; bl .Lp34_s5_bwd
    b .Lp34_sol_bw_after
.Lp34_sol_bw_s3:
    mov x0, x19; mov w1, #1; mov w2, #1; bl .Lp34_s3_pass_b1
    b .Lp34_sol_bw_after
.Lp34_sol_bw_s4:
    mov x0, x19; mov w1, #1; bl .Lp34_s4_bwd

.Lp34_sol_bw_after:
    // d0 = z_norm after sweep (x21+1)
    add x21, x21, #1
    fmov x16, d0
    and x16, x16, #0x7fffffffffffffff
    mov x17, #0x7ff0000000000000
    cmp x16, x17
    b.hs .Lp34_sol_nonfinite
    ldr d1, [sp, #128]                  // z_norm_prev
    str d0, [sp, #128]
    str d0, [x19, #P34A_OUT_Z_NORM]
    fcmp d0, #0.0
    b.eq .Lp34_sol_verify
    cmp x21, x22
    b.hs .Lp34_sol_verify
    // Rate predictor: if rel_prev * (z_norm / z_norm_prev) <= tol * mul -> verify exact FP64!
    fcmp d1, #0.0
    b.le .Lp34_sol_fused_loop
    fdiv d2, d0, d1                     // contraction ratio
    ldr d3, [sp, #136]                  // rel_prev
    fmul d2, d3, d2                     // predicted rel after current sweep
    ldr d4, [x19, #P34A_TOLERANCE]
    cmp x20, #P34_MODE_S3
    b.ne .Lp34_sol_s4_mul
    adrp x16, .Lp34_const_s3_mul
    ldr d5, [x16, :lo12:.Lp34_const_s3_mul]
    b .Lp34_sol_cmp_pred
.Lp34_sol_s4_mul:
    adrp x16, .Lp34_const_s4_mul
    ldr d5, [x16, :lo12:.Lp34_const_s4_mul]
.Lp34_sol_cmp_pred:
    fmul d4, d4, d5
    fcmp d2, d4
    b.ls .Lp34_sol_verify
    b .Lp34_sol_fused_loop

.Lp34_sol_fixed:
#if CFD_P17_DIAG
.macro P17_TIMESTAMP delta
    cmp x21, #3
    b.hs .Lp17_no_stamp\@
    isb
    mrs x8, cntvct_el0
    isb
    add x9, x19, x21, lsl #4
    str x8, [x9, #(P17_TIMES+\delta)]
.Lp17_no_stamp\@:
.endm
#endif
    // Sweep 0: Forward B=1 + Backward (save neg_z only if max_sweeps > 1)
    add x16, x21, #1
    cmp x16, x22
    mov w17, #1
    mov w16, #2
    csel w23, w17, w16, lo              // w23 (callee-saved) = 1 (x+neg_z) if more sweeps remain, else 2 (x only)
#ifdef CFD_SME_P7_KERNEL
    ldr x16, [x19, #P34A_FIXED_FLAGS]
    cbz x16, .Lp7_fix_first_ready
    orr w23, w23, #(1 << P34_BWD_SKIP_NORM_BIT)
    tst x16, #P7_INIT_X
    orr w17, w23, #(1 << P34_BWD_SET_X_BIT)
    csel w23, w17, w23, ne
.Lp7_fix_first_ready:
#endif
    cmp x20, #P34_MODE_S3
    b.eq .Lp34_fix_b1_s3
    cmp x20, #P34_MODE_S4
    b.eq .Lp34_fix_b1_s4
#ifdef CFD_SME_P8_KERNEL
    tbz x16, #P8_DIRECT_BIT, .Lp8_check_late
    tbnz x16, #P8_FORWARD_READY_BIT, .Lp8d_ready
    tbz x16, #P8_G_READY_BIT, .Lp8d_unscaled
#if CFD_P10 >= 5
    mov x0, x19; bl .Lp10_first
#else
#if CFD_P17_DIAG
    P17_TIMESTAMP 0
#endif
    mov x0, x19; bl .Lp8d_first_g
#endif
    b .Lp8d_ready
.Lp8d_unscaled:
    mov x0, x19; bl .Lp8d_first
#if CFD_P10_DIAG
.macro P10_TIMESTAMP offset
    isb
    mrs x8, cntvct_el0
    isb
    add x9, x19, x21, lsl #4
    str x8, [x9, #\offset]
#if CFD_P10_TRACE
    ldr x10, [x19, #400]
    ldr x11, [x19, #P34A_CELLS]
    ldr x12, [x19, #P34A_Y]
    ldr x13, [x19, #P34A_NEG_Z]
    lsl x14, x11, #8
    madd x10, x14, x21, x10
    .if \offset == 360
    add x10, x10, x11, lsl #7
    .endif
    add x14, x10, x11, lsl #6
    ptrue p5.d, vl5
.Lcapture\@:
    ld1d {z0.d}, p5/z, [x12]; add x12, x12, #64
    ld1d {z1.d}, p5/z, [x13]; add x13, x13, #64
    st1d {z0.d}, p5, [x10]; add x10, x10, #64
    st1d {z1.d}, p5, [x14]; add x14, x14, #64
    subs x11, x11, #1
    b.ne .Lcapture\@
#endif
.endm
#endif
.Lp8d_ready:
#if CFD_P10_DIAG
    P10_TIMESTAMP 352
#endif
#if CFD_P17_DIAG
    P17_TIMESTAMP 8
#endif
    mov x0, x19; mov w1, w23; bl .Lp8d_back
#if CFD_P17_DIAG
    P17_TIMESTAMP 16
#endif
#if CFD_P10_DIAG
    P10_TIMESTAMP 360
#endif
    b .Lp34_fix_after0
.Lp8_check_late:
    tbz x16, #P8_LATE_BIT, .Lp8_check_ready
    mov x0, x19; bl .Lp8_first
    mov x0, x19; mov w1, w23; bl .Lp8_back
    b .Lp34_fix_after0
.Lp8_check_ready:
    tbnz x16, #P8_FORWARD_READY_BIT, .Lp8_first_backward
#endif
    mov x0, x19; bl .Lp34_s5_fwd_b1
.Lp8_first_backward:
    mov x0, x19; mov w1, w23; bl .Lp34_s5_bwd
    b .Lp34_fix_after0
.Lp34_fix_b1_s3:
    mov x0, x19; mov w1, #0; mov w2, #0; bl .Lp34_s3_pass_b1
    mov x0, x19; mov w1, #1; mov w2, w23; bl .Lp34_s3_pass_b1
    b .Lp34_fix_after0
.Lp34_fix_b1_s4:
    mov x0, x19; bl .Lp34_s4_fwd_b1
    mov x0, x19; mov w1, w23; bl .Lp34_s4_bwd
.Lp34_fix_after0:
    add x21, x21, #1
.Lp34_fix_loop:
    cmp x21, x22
    b.hs .Lp34_sol_verify
    add x16, x21, #1
    cmp x16, x22
    mov w17, #1
    mov w16, #2
    csel w23, w17, w16, lo
#ifdef CFD_SME_P7_KERNEL
    ldr x16, [x19, #P34A_FIXED_FLAGS]
    cbz x16, .Lp7_fix_next_ready
    orr w23, w23, #(1 << P34_BWD_SKIP_NORM_BIT)
    tst x16, #P7_SINGLE_FORWARD
    b.ne .Lp7_fix_single
.Lp7_fix_next_ready:
#endif
    cmp x20, #P34_MODE_S3
    b.eq .Lp34_fix_f2_s3
    cmp x20, #P34_MODE_S4
    b.eq .Lp34_fix_f2_s4
    mov x0, x19; bl .Lp34_s5_fwd_b2
    mov x0, x19; mov w1, w23; bl .Lp34_s5_bwd
    b .Lp34_fix_next
.Lp34_fix_f2_s3:
    mov x0, x19; bl .Lp34_s3_fwd_b2
    mov x0, x19; mov w1, #1; mov w2, w23; bl .Lp34_s3_pass_b1
    b .Lp34_fix_next
.Lp34_fix_f2_s4:
    mov x0, x19; bl .Lp34_s4_fwd_b2
    mov x0, x19; mov w1, w23; bl .Lp34_s4_bwd
#ifdef CFD_SME_P7_KERNEL
    b .Lp34_fix_next
.Lp7_fix_single:
#ifdef CFD_SME_P8_KERNEL
    tbz x16, #P8_DIRECT_BIT, .Lp8_check_late_next
    mov x0, x19; bl .Lp8d_next
#if CFD_P10_DIAG
    P10_TIMESTAMP 352
#endif
#if CFD_P17_DIAG
    P17_TIMESTAMP 8
#endif
    mov x0, x19; mov w1, w23; bl .Lp8d_back
#if CFD_P17_DIAG
    P17_TIMESTAMP 16
#endif
#if CFD_P10_DIAG
    P10_TIMESTAMP 360
#endif
    b .Lp34_fix_next
.Lp8_check_late_next:
    tbz x16, #P8_LATE_BIT, .Lp8_regular
    mov x0, x19; bl .Lp8_next
    mov x0, x19; mov w1, w23; bl .Lp8_back
    b .Lp34_fix_next
.Lp8_regular:
#endif
    cmp x20, #P34_MODE_S4
    b.eq .Lp7_fix_csr
    mov x0, x19; bl .Lp34_s5_fwd_single
    mov x0, x19; mov w1, w23; bl .Lp34_s5_bwd
    b .Lp34_fix_next
.Lp7_fix_csr:
    mov x0, x19; bl .Lp34_s4_fwd_single
    mov x0, x19; mov w1, w23; bl .Lp34_s4_bwd
#endif
.Lp34_fix_next:
    add x21, x21, #1
    b .Lp34_fix_loop

.Lp34_sol_verify:
    mov x0, #P34_RET_VERIFY
    b .Lp34_sol_exit
.Lp34_sol_maxiter:
    mov x0, #P34_RET_MAX_ITER
    b .Lp34_sol_exit
.Lp34_sol_nonfinite:
    mov x0, #P34_RET_NONFINITE
.Lp34_sol_exit:
    isb
    mrs x16, cntvct_el0
    isb
    sub x16, x16, x24
    ldr x17, [x19, #P34A_OUT_TICKS]
    add x17, x17, x16
    str x17, [x19, #P34A_OUT_TICKS]
    str x21, [x19, #P34A_OUT_SWEEPS]
    str x0,  [x19, #P34A_OUT_STATUS]
    smstop
    ldp d14, d15, [sp, #112]
    ldp d12, d13, [sp, #96]
    ldp d10, d11, [sp, #80]
    ldp d8,  d9,  [sp, #64]
    ldp x23, x24, [sp, #48]
    ldp x21, x22, [sp, #32]
    ldp x19, x20, [sp, #16]
    ldp x29, x30, [sp], #144
    ret
.size sme_p34_solve_streaming, .-sme_p34_solve_streaming

#if CFD_P17
#include "cfd_bsr_sme_p17_solve.inc"
#endif
.section .note.GNU-stack,"",%progbits

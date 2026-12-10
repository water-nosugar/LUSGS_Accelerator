// SPDX-License-Identifier: BSD-3-Clause
// P0 + P1 Arm SME backend (Streaming Mode + ZA):
// - 4-tile lockstep MVM (za0..za3, za4..za7) hiding 4-cycle FMOPS latency
// - 8-tile interleaved 5x5 TRSV (za0..za7) hiding 13-cycle ZA readback latency
// - Single smstart/smstop per full wavefront pass across all levels
// - 4-tile zero-memcpy diagonal & triangular residual
.text

#if CFD_SME_PHASE2
#include "cfd_bsr_sme_p2.h"
#endif

// Address of work vector[index]. Matrix columns remain packed at 40 bytes.
.macro SME_VECTOR_ADDRESS dst, base, index
#if CFD_SME_PHASE2 >= 3
    add \dst, \base, \index, lsl #6
#else
    add \dst, \index, \index, lsl #2
    add \dst, \base, \dst, lsl #3
#endif
.endm

.macro SME_VECTOR_OFFSET dst, index
#if CFD_SME_PHASE2 >= 3
    lsl \dst, \index, #6
#else
    add \dst, \index, \index, lsl #2
    lsl \dst, \dst, #3
#endif
.endm

// Look ahead in the CSR stream, bounded by its total edge count. The index
// stream is immutable, and each referenced working vector belongs to the mesh.
.macro SME_PREFETCH idx, col, blocks, vec
#if CFD_SME_PHASE2 >= 4
    add x17, \idx, #4
    ldr x16, [sp, #272]
    cmp x17, x16
    b.hs .Lpf_done\@
    ldr w16, [\col, x17, lsl #2]
    SME_VECTOR_ADDRESS x16, \vec, x16
    prfm pldl1keep, [x16]
    sub x17, x17, #1
    madd x17, x17, x23, \blocks
    prfm pldl1strm, [x17]
    prfm pldl1strm, [x17, #128]
.Lpf_done\@:
#endif
.endm


// Drain remaining edges for ONE tile `tile` (za0..za7) from `idx` to `end`.
// Clobbers x16, x17, z0, z1, z2.
.macro SME_DRAIN_EDGES tile, idx, end, col_base, blk_base, vec_base
.Lsme_drain_\@:
    cmp \idx, \end
    b.hs .Lsme_drain_done_\@
    SME_PREFETCH \idx, \col_base, \blk_base, \vec_base
    ldr w17, [\col_base, \idx, lsl #2]
    SME_VECTOR_ADDRESS x17, \vec_base, x17
    ld1d {z2.d}, p0/z, [x17]
    madd x16, \idx, x23, \blk_base
    .irp lane,0,1,2,3,4
        ld1d {z0.d}, p0/z, [x16]
#if CFD_SME_PHASE1
        .if \lane == 0
            fmops \tile\().d, p0/m, p1/m, z0.d, z2.d
        .else
#endif
            dup z1.d, z2.d[\lane]
            fmops \tile\().d, p0/m, p1/m, z0.d, z1.d
#if CFD_SME_PHASE1
        .endif
#endif
        .if \lane < 4
            add x16, x16, #40
        .endif
    .endr
    add \idx, \idx, #1
    b .Lsme_drain_\@
.Lsme_drain_done_\@:
.endm

// 4-tile lockstep edge MVM step into t0, t1, t2, t3 (either za0..za3 or za4..za7).
// Edge indices in x8, x9, x10, x11 (incremented by 1).
// Uses x23=200; clobbers x12-x15, z0-z11.
.macro SME_MVM4_STEP t0, t1, t2, t3, col_base, blk_base, vec_base
    SME_PREFETCH x8, \col_base, \blk_base, \vec_base
    SME_PREFETCH x9, \col_base, \blk_base, \vec_base
    SME_PREFETCH x10, \col_base, \blk_base, \vec_base
    SME_PREFETCH x11, \col_base, \blk_base, \vec_base
    ldr w12, [\col_base, x8, lsl #2]
    ldr w13, [\col_base, x9, lsl #2]
    ldr w14, [\col_base, x10, lsl #2]
    ldr w15, [\col_base, x11, lsl #2]
#if CFD_SME_PHASE2 >= 3
    SME_VECTOR_ADDRESS x12, \vec_base, x12
    SME_VECTOR_ADDRESS x13, \vec_base, x13
    SME_VECTOR_ADDRESS x14, \vec_base, x14
    SME_VECTOR_ADDRESS x15, \vec_base, x15
#else
    add x12, x12, x12, lsl #2
    add x13, x13, x13, lsl #2
    add x14, x14, x14, lsl #2
    add x15, x15, x15, lsl #2
    add x12, \vec_base, x12, lsl #3
    add x13, \vec_base, x13, lsl #3
    add x14, \vec_base, x14, lsl #3
    add x15, \vec_base, x15, lsl #3
#endif
    ld1d {z4.d}, p0/z, [x12]
    ld1d {z5.d}, p0/z, [x13]
    ld1d {z6.d}, p0/z, [x14]
    ld1d {z7.d}, p0/z, [x15]
    madd x12, x8,  x23, \blk_base
    madd x13, x9,  x23, \blk_base
    madd x14, x10, x23, \blk_base
    madd x15, x11, x23, \blk_base
    .irp lane,0,1,2,3,4
        ld1d {z0.d}, p0/z, [x12]
        ld1d {z1.d}, p0/z, [x13]
        ld1d {z2.d}, p0/z, [x14]
        ld1d {z3.d}, p0/z, [x15]
#if CFD_SME_PHASE1
        .if \lane == 0
            fmops \t0\().d, p0/m, p1/m, z0.d, z4.d
            fmops \t1\().d, p0/m, p1/m, z1.d, z5.d
            fmops \t2\().d, p0/m, p1/m, z2.d, z6.d
            fmops \t3\().d, p0/m, p1/m, z3.d, z7.d
        .else
#endif
        dup z8.d,  z4.d[\lane]
        dup z9.d,  z5.d[\lane]
        dup z10.d, z6.d[\lane]
        dup z11.d, z7.d[\lane]
        fmops \t0\().d, p0/m, p1/m, z0.d, z8.d
        fmops \t1\().d, p0/m, p1/m, z1.d, z9.d
        fmops \t2\().d, p0/m, p1/m, z2.d, z10.d
        fmops \t3\().d, p0/m, p1/m, z3.d, z11.d
#if CFD_SME_PHASE1
        .endif
#endif
        .if \lane < 4
            add x12, x12, #40
            add x13, x13, #40
            add x14, x14, #40
            add x15, x15, #40
        .endif
    .endr
    add x8,  x8,  #1
    add x9,  x9,  #1
    add x10, x10, #1
    add x11, x11, #1
.endm

// Populate 4 tiles (t0..t3) with RHS (if forward) or 0 (if backward), then run
// 4-tile lockstep MVM + tail drain for physical rows [phys_reg .. phys_reg+3].
// Uses: x3=row_ptr, x4=col, x5=blocks, x25=rhs_or_y, x26=out, w28=backward, x29=vec_step, x23=200.
// `vec_base_off` is byte offset 40*l_first for phys_reg (in x17).
.macro SME_FILL_GROUP4 t0, t1, t2, t3, phys_reg, vec_off_reg
    mov w12, wzr
    cbnz w28, .Lfg_zero_\@
    add x13, x25, \vec_off_reg
    add x14, x13, x29
    add x15, x14, x29
    add x16, x15, x29
    ld1d {z0.d}, p0/z, [x13]
    ld1d {z1.d}, p0/z, [x14]
    ld1d {z2.d}, p0/z, [x15]
    ld1d {z3.d}, p0/z, [x16]
    mov \t0\()v.d[w12, 0], p0/m, z0.d
    mov \t1\()v.d[w12, 0], p0/m, z1.d
    mov \t2\()v.d[w12, 0], p0/m, z2.d
    mov \t3\()v.d[w12, 0], p0/m, z3.d
    b .Lfg_edges_\@
.Lfg_zero_\@:
    dup z0.d, #0
    mov \t0\()v.d[w12, 0], p0/m, z0.d
    mov \t1\()v.d[w12, 0], p0/m, z0.d
    mov \t2\()v.d[w12, 0], p0/m, z0.d
    mov \t3\()v.d[w12, 0], p0/m, z0.d
.Lfg_edges_\@:
    add x16, x3, \phys_reg, lsl #2
    ldr w8,  [x16, #0]
    ldr w9,  [x16, #4]
    ldr w10, [x16, #8]
    ldr w11, [x16, #12]
    ldr w17, [x16, #16]
    sub x12, x9,  x8
    sub x13, x10, x9
    sub x14, x11, x10
    sub x15, x17, x11
    cmp x13, x12
    csel x12, x13, x12, lo
    cmp x14, x12
    csel x12, x14, x12, lo
    cmp x15, x12
    csel x17, x15, x12, lo
    cbz x17, .Lfg_drain_\@
#if CFD_SME_PHASE1
    mov x2, x17
#else
    str x17, [sp, #72]
#endif
.Lfg_lock_\@:
    SME_MVM4_STEP \t0, \t1, \t2, \t3, x4, x5, x26
#if CFD_SME_PHASE1
    subs x2, x2, #1
#else
    ldr x17, [sp, #72]
    subs x17, x17, #1
    str x17, [sp, #72]
#endif
    b.ne .Lfg_lock_\@
.Lfg_drain_\@:
    add x16, x3, \phys_reg, lsl #2
    ldr w15, [x16, #4]
    SME_DRAIN_EDGES \t0, x8, x15, x4, x5, x26
    add x16, x3, \phys_reg, lsl #2
    ldr w15, [x16, #8]
    SME_DRAIN_EDGES \t1, x9, x15, x4, x5, x26
    add x16, x3, \phys_reg, lsl #2
    ldr w15, [x16, #12]
    SME_DRAIN_EDGES \t2, x10, x15, x4, x5, x26
    add x16, x3, \phys_reg, lsl #2
    ldr w15, [x16, #16]
    SME_DRAIN_EDGES \t3, x11, x15, x4, x5, x26
.endm

// Permute a single ZA tile col 0 using encoded 15-bit perm at [perm_ptr].
// Uses [sp..sp+39]; clobbers w12, x13, w17, z0, z1.
.macro SME_PERMUTE_TILE tile, perm_ptr
    ldrh w17, [\perm_ptr]
    cbz w17, .Lsmp_np_\@
    mov w12, wzr
    mov z0.d, p0/m, \tile\()v.d[w12, 0]
    st1d {z0.d}, p0, [sp]
.Lsmp_lp_\@:
    and w13, w17, #7
    ldr d1, [sp, x13, lsl #3]
    mov \tile\()h.d[w12, 0], p1/m, z1.d
    lsr w17, w17, #3
    add w12, w12, #1
    cmp w12, #5
    b.lo .Lsmp_lp_\@
.Lsmp_np_\@:
.endm

// 8-tile interleaved LOWER step k (k = 0..4) across za0..za7!
// Expects:
//   z16..z23 = recip[0..7]
//   x8..x15  = lu_col pointers for cells 0..7 (col 0..4 at +(40*k))
//   p_gt     = active rows {k+1..4} (unused if k == 4)
.macro SME_TRSV8_LOWER k, p_gt
    mov w12, #\k
    // 1. Extract row k from all 8 tiles (za0..za7)
    mov z0.d, p1/m, za0h.d[w12, 0]
    mov z1.d, p1/m, za1h.d[w12, 0]
    mov z2.d, p1/m, za2h.d[w12, 0]
    mov z3.d, p1/m, za3h.d[w12, 0]
    mov z4.d, p1/m, za4h.d[w12, 0]
    mov z5.d, p1/m, za5h.d[w12, 0]
    mov z6.d, p1/m, za6h.d[w12, 0]
    mov z7.d, p1/m, za7h.d[w12, 0]
    // 2. Scale all 8 by recip[t][k]
    dup z24.d, z16.d[\k]; fmul z0.d, p1/m, z0.d, z24.d
    dup z25.d, z17.d[\k]; fmul z1.d, p1/m, z1.d, z25.d
    dup z26.d, z18.d[\k]; fmul z2.d, p1/m, z2.d, z26.d
    dup z27.d, z19.d[\k]; fmul z3.d, p1/m, z3.d, z27.d
    dup z24.d, z20.d[\k]; fmul z4.d, p1/m, z4.d, z24.d
    dup z25.d, z21.d[\k]; fmul z5.d, p1/m, z5.d, z25.d
    dup z26.d, z22.d[\k]; fmul z6.d, p1/m, z6.d, z26.d
    dup z27.d, z23.d[\k]; fmul z7.d, p1/m, z7.d, z27.d
    // 3. Write y_k back to za0..za7
    mov za0h.d[w12, 0], p1/m, z0.d
    mov za1h.d[w12, 0], p1/m, z1.d
    mov za2h.d[w12, 0], p1/m, z2.d
    mov za3h.d[w12, 0], p1/m, z3.d
    mov za4h.d[w12, 0], p1/m, z4.d
    mov za5h.d[w12, 0], p1/m, z5.d
    mov za6h.d[w12, 0], p1/m, z6.d
    mov za7h.d[w12, 0], p1/m, z7.d
    // 4. Load col k and fire 8 interleaved FMOPS across za0..za7!
    .if \k < 4
        .if \k == 0
            ld1d {z24.d}, p0/z, [x8]
            ld1d {z25.d}, p0/z, [x9]
            ld1d {z26.d}, p0/z, [x10]
            ld1d {z27.d}, p0/z, [x11]
            fmops za0.d, \p_gt/m, p1/m, z24.d, z0.d
            fmops za1.d, \p_gt/m, p1/m, z25.d, z1.d
            fmops za2.d, \p_gt/m, p1/m, z26.d, z2.d
            fmops za3.d, \p_gt/m, p1/m, z27.d, z3.d
            ld1d {z24.d}, p0/z, [x12]
            ld1d {z25.d}, p0/z, [x13]
            ld1d {z26.d}, p0/z, [x14]
            ld1d {z27.d}, p0/z, [x15]
            fmops za4.d, \p_gt/m, p1/m, z24.d, z4.d
            fmops za5.d, \p_gt/m, p1/m, z25.d, z5.d
            fmops za6.d, \p_gt/m, p1/m, z26.d, z6.d
            fmops za7.d, \p_gt/m, p1/m, z27.d, z7.d
        .else
            .if \k == 1
                mov x16, #5
            .elseif \k == 2
                mov x16, #10
            .else
                mov x16, #15
            .endif
            ld1d {z24.d}, p0/z, [x8,  x16, lsl #3]
            ld1d {z25.d}, p0/z, [x9,  x16, lsl #3]
            ld1d {z26.d}, p0/z, [x10, x16, lsl #3]
            ld1d {z27.d}, p0/z, [x11, x16, lsl #3]
            fmops za0.d, \p_gt/m, p1/m, z24.d, z0.d
            fmops za1.d, \p_gt/m, p1/m, z25.d, z1.d
            fmops za2.d, \p_gt/m, p1/m, z26.d, z2.d
            fmops za3.d, \p_gt/m, p1/m, z27.d, z3.d
            ld1d {z24.d}, p0/z, [x12, x16, lsl #3]
            ld1d {z25.d}, p0/z, [x13, x16, lsl #3]
            ld1d {z26.d}, p0/z, [x14, x16, lsl #3]
            ld1d {z27.d}, p0/z, [x15, x16, lsl #3]
            fmops za4.d, \p_gt/m, p1/m, z24.d, z4.d
            fmops za5.d, \p_gt/m, p1/m, z25.d, z5.d
            fmops za6.d, \p_gt/m, p1/m, z26.d, z6.d
            fmops za7.d, \p_gt/m, p1/m, z27.d, z7.d
        .endif
    .endif
.endm

// 8-tile interleaved UPPER step k (k = 4, 3, 2, 1) across za0..za7!
.macro SME_TRSV8_UPPER k, p_before
    mov w12, #\k
    mov z0.d, p1/m, za0h.d[w12, 0]
    mov z1.d, p1/m, za1h.d[w12, 0]
    mov z2.d, p1/m, za2h.d[w12, 0]
    mov z3.d, p1/m, za3h.d[w12, 0]
    mov z4.d, p1/m, za4h.d[w12, 0]
    mov z5.d, p1/m, za5h.d[w12, 0]
    mov z6.d, p1/m, za6h.d[w12, 0]
    mov z7.d, p1/m, za7h.d[w12, 0]
    .if \k == 4
        mov x16, #20
    .elseif \k == 3
        mov x16, #15
    .elseif \k == 2
        mov x16, #10
    .else
        mov x16, #5
    .endif
    ld1d {z24.d}, p0/z, [x8,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x9,  x16, lsl #3]
    ld1d {z26.d}, p0/z, [x10, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x11, x16, lsl #3]
    fmops za0.d, \p_before/m, p1/m, z24.d, z0.d
    fmops za1.d, \p_before/m, p1/m, z25.d, z1.d
    fmops za2.d, \p_before/m, p1/m, z26.d, z2.d
    fmops za3.d, \p_before/m, p1/m, z27.d, z3.d
    ld1d {z24.d}, p0/z, [x12, x16, lsl #3]
    ld1d {z25.d}, p0/z, [x13, x16, lsl #3]
    ld1d {z26.d}, p0/z, [x14, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x15, x16, lsl #3]
    fmops za4.d, \p_before/m, p1/m, z24.d, z4.d
    fmops za5.d, \p_before/m, p1/m, z25.d, z5.d
    fmops za6.d, \p_before/m, p1/m, z26.d, z6.d
    fmops za7.d, \p_before/m, p1/m, z27.d, z7.d
.endm

// Single-tile LOWER/UPPER macros for <8 tail cells (in za0.d).
.macro SME_TRSV1_LOWER k, upto, tile=za0
    mov w12, #\k
    mov z0.d, p1/m, \tile\()h.d[w12, 0]
    dup z2.d, z5.d[\k]
    fmul z0.d, p1/m, z0.d, z2.d
    mov \tile\()h.d[w12, 0], p1/m, z0.d
    .if \k < 4
        add x16, x14, #(40*\k)
        ld1d {z1.d}, p0/z, [x16]
        bic p7.b, p0/z, p0.b, \upto\().b
        fmops \tile\().d, p7/m, p1/m, z1.d, z0.d
    .endif
.endm

.macro SME_TRSV1_UPPER k, before, tile=za0
    mov w12, #\k
    mov z0.d, p1/m, \tile\()h.d[w12, 0]
    add x16, x14, #(40*\k)
    ld1d {z1.d}, p0/z, [x16]
    fmops \tile\().d, \before/m, p1/m, z1.d, z0.d
.endm

#if CFD_SME_PHASE1
#include "cfd_bsr_sme_p1_sweep.inc"
#else
// void sme_opt_residual_diag(size_t cells, const double *diag_col,
//                            const double *rhs, const double *x, double *r);
// Zero-memcpy 4-tile diagonal residual: r[i] = rhs[i] - D[i]*x[i].
.global sme_opt_residual_diag
.type sme_opt_residual_diag,%function
sme_opt_residual_diag:
    sub sp, sp, #64
    stp d8,  d9,  [sp, #0]
    stp d10, d11, [sp, #16]
    stp d12, d13, [sp, #32]
    stp d14, d15, [sp, #48]
    smstart
    ptrue p0.d, vl5
    ptrue p1.d, vl1
    mov w12, wzr
    mov x5, #0
    mov x13, #5
    mov x14, #10
    mov x15, #15
    cmp x0, #4
    b.lo .Lsrd_tail
    sub x6, x0, #4
.Lsrd_loop4:
    cmp x5, x6
    b.hi .Lsrd_tail
    ld1d {z0.d}, p0/z, [x2]
    ld1d {z1.d}, p0/z, [x2, x13, lsl #3]
    ld1d {z2.d}, p0/z, [x2, x14, lsl #3]
    ld1d {z3.d}, p0/z, [x2, x15, lsl #3]
    mov za0v.d[w12, 0], p0/m, z0.d
    mov za1v.d[w12, 0], p0/m, z1.d
    mov za2v.d[w12, 0], p0/m, z2.d
    mov za3v.d[w12, 0], p0/m, z3.d
    ld1d {z4.d}, p0/z, [x3]
    ld1d {z5.d}, p0/z, [x3, x13, lsl #3]
    ld1d {z6.d}, p0/z, [x3, x14, lsl #3]
    ld1d {z7.d}, p0/z, [x3, x15, lsl #3]
    mov x7, x1
    add x8, x1, #200
    add x9, x1, #400
    add x10, x1, #600
    .irp lane,0,1,2,3,4
        ld1d {z0.d}, p0/z, [x7]
        ld1d {z1.d}, p0/z, [x8]
        ld1d {z2.d}, p0/z, [x9]
        ld1d {z3.d}, p0/z, [x10]
        dup z8.d,  z4.d[\lane]
        dup z9.d,  z5.d[\lane]
        dup z10.d, z6.d[\lane]
        dup z11.d, z7.d[\lane]
        fmops za0.d, p0/m, p1/m, z0.d, z8.d
        fmops za1.d, p0/m, p1/m, z1.d, z9.d
        fmops za2.d, p0/m, p1/m, z2.d, z10.d
        fmops za3.d, p0/m, p1/m, z3.d, z11.d
        .if \lane < 4
            add x7,  x7,  #40
            add x8,  x8,  #40
            add x9,  x9,  #40
            add x10, x10, #40
        .endif
    .endr
    mov z0.d, p0/m, za0v.d[w12, 0]
    mov z1.d, p0/m, za1v.d[w12, 0]
    mov z2.d, p0/m, za2v.d[w12, 0]
    mov z3.d, p0/m, za3v.d[w12, 0]
    st1d {z0.d}, p0, [x4]
    st1d {z1.d}, p0, [x4, x13, lsl #3]
    st1d {z2.d}, p0, [x4, x14, lsl #3]
    st1d {z3.d}, p0, [x4, x15, lsl #3]
    add x1, x1, #800
    add x2, x2, #160
    add x3, x3, #160
    add x4, x4, #160
    add x5, x5, #4
    b .Lsrd_loop4
.Lsrd_tail:
    cmp x5, x0
    b.hs .Lsrd_done
    ld1d {z0.d}, p0/z, [x2]
    mov za0v.d[w12, 0], p0/m, z0.d
    ld1d {z4.d}, p0/z, [x3]
    mov x7, x1
    .irp lane,0,1,2,3,4
        ld1d {z0.d}, p0/z, [x7]
        dup z8.d, z4.d[\lane]
        fmops za0.d, p0/m, p1/m, z0.d, z8.d
        .if \lane < 4
            add x7, x7, #40
        .endif
    .endr
    mov z0.d, p0/m, za0v.d[w12, 0]
    st1d {z0.d}, p0, [x4]
    add x1, x1, #200
    add x2, x2, #40
    add x3, x3, #40
    add x4, x4, #40
    add x5, x5, #1
    b .Lsrd_tail
.Lsrd_done:
    smstop
    ldp d8,  d9,  [sp, #0]
    ldp d10, d11, [sp, #16]
    ldp d12, d13, [sp, #32]
    ldp d14, d15, [sp, #48]
    add sp, sp, #64
    ret
.size sme_opt_residual_diag, .-sme_opt_residual_diag

// void sme_opt_residual_tri(size_t cells, const uint32_t *row_ptr,
//                           const uint32_t *col, const double *blocks,
//                           const double *x, double *r, int reverse);
// 4-tile interleaved triangular residual (za0..za3).
.global sme_opt_residual_tri
.type sme_opt_residual_tri,%function
sme_opt_residual_tri:
    sub sp, sp, #160
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    str x29,      [sp, #80]
    stp d8,  d9,  [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
    smstart
    ptrue p0.d, vl5
    ptrue p1.d, vl1

    mov x23, #200
    mov x24, #0
    mov x25, #40
    mov x16, #-40
    cmp w6, #0
    csel x25, x16, x25, ne
    cmp x0, #4
    b.lo .Lsrt_tail
    sub x29, x0, #4
.Lsrt_loop4:
    cmp x24, x29
    b.hi .Lsrt_tail

    sub x16, x0, x24
    sub x16, x16, #1
    cmp w6, #0
    csel x16, x16, x24, ne
    add x16, x16, x16, lsl #2
    add x26, x5, x16, lsl #3
    add x27, x26, x25
    add x28, x27, x25
    add x7,  x28, x25
    ld1d {z0.d}, p0/z, [x26]
    ld1d {z1.d}, p0/z, [x27]
    ld1d {z2.d}, p0/z, [x28]
    ld1d {z3.d}, p0/z, [x7]
    mov w12, wzr
    mov za0v.d[w12, 0], p0/m, z0.d
    mov za1v.d[w12, 0], p0/m, z1.d
    mov za2v.d[w12, 0], p0/m, z2.d
    mov za3v.d[w12, 0], p0/m, z3.d

    add x16, x1, x24, lsl #2
    ldr w8,  [x16, #0]
    ldr w9,  [x16, #4]
    ldr w10, [x16, #8]
    ldr w11, [x16, #12]
    ldr w7,  [x16, #16]
    sub x12, x9,  x8
    sub x13, x10, x9
    sub x14, x11, x10
    sub x15, x7,  x11
    cmp x13, x12
    csel x12, x13, x12, lo
    cmp x14, x12
    csel x12, x14, x12, lo
    cmp x15, x12
    csel x7,  x15, x12, lo
    cbz x7, .Lsrt_drain
.Lsrt_lock:
    SME_MVM4_STEP za0, za1, za2, za3, x2, x3, x4
    subs x7, x7, #1
    b.ne .Lsrt_lock
.Lsrt_drain:
    add x16, x1, x24, lsl #2
    ldr w7, [x16, #4]
    SME_DRAIN_EDGES za0, x8, x7, x2, x3, x4
    add x16, x1, x24, lsl #2
    ldr w7, [x16, #8]
    SME_DRAIN_EDGES za1, x9, x7, x2, x3, x4
    add x16, x1, x24, lsl #2
    ldr w7, [x16, #12]
    SME_DRAIN_EDGES za2, x10, x7, x2, x3, x4
    add x16, x1, x24, lsl #2
    ldr w7, [x16, #16]
    SME_DRAIN_EDGES za3, x11, x7, x2, x3, x4

    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    mov z1.d, p0/m, za1v.d[w12, 0]
    mov z2.d, p0/m, za2v.d[w12, 0]
    mov z3.d, p0/m, za3v.d[w12, 0]
    add x7, x28, x25
    st1d {z0.d}, p0, [x26]
    st1d {z1.d}, p0, [x27]
    st1d {z2.d}, p0, [x28]
    st1d {z3.d}, p0, [x7]
    add x24, x24, #4
    b .Lsrt_loop4

.Lsrt_tail:
    cmp x24, x0
    b.hs .Lsrt_done
    sub x16, x0, x24
    sub x16, x16, #1
    cmp w6, #0
    csel x16, x16, x24, ne
    add x16, x16, x16, lsl #2
    add x26, x5, x16, lsl #3
    ld1d {z0.d}, p0/z, [x26]
    mov w12, wzr
    mov za0v.d[w12, 0], p0/m, z0.d
    ldr w8, [x1, x24, lsl #2]
    add x16, x24, #1
    ldr w9, [x1, x16, lsl #2]
    SME_DRAIN_EDGES za0, x8, x9, x2, x3, x4
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    st1d {z0.d}, p0, [x26]
    add x24, x24, #1
    b .Lsrt_tail

.Lsrt_done:
    smstop
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldr x29,      [sp, #80]
    ldp d8,  d9,  [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    add sp, sp, #160
    ret
.size sme_opt_residual_tri, .-sme_opt_residual_tri

#endif

#if CFD_SME_PHASE1 == 1
#define WAVEFRONT_PASS sme_prep8_wavefront_pass
#elif CFD_SME_PHASE2 >= 2
#define WAVEFRONT_PASS sme_phase2_pass_streaming
#elif CFD_SME_PHASE1 == 2
#define WAVEFRONT_PASS sme_dinv_wavefront_pass
#elif CFD_SME_PHASE1 == 3
#define WAVEFRONT_PASS sme_svetrsv_wavefront_pass
#else
#define WAVEFRONT_PASS sme_opt_wavefront_pass
#endif

// void sme_opt_wavefront_pass(
//     size_t levels, const uint32_t *level_ptr, size_t total_cells,
//     const uint32_t *row_ptr, const uint32_t *col, const double *blocks,
//     const double *lu_col, const double *recip,
//     const double *rhs_or_y, double *out,
//     const uint16_t *perm, int backward);
// Stack args on entry: [sp+0]=rhs_or_y, [sp+8]=out, [sp+16]=perm, [sp+24]=backward.
// Single smstart/smstop for the ENTIRE forward or backward sweep across all levels!
// Uses 4-tile MVM (za0..za3, za4..za7) + 8-tile interleaved 5x5 TRSV (za0..za7).
#if CFD_SME_PHASE2 != 1
.global WAVEFRONT_PASS
.type WAVEFRONT_PASS,%function
WAVEFRONT_PASS:
    ldr x12, [sp, #0]                   // rhs_or_y
    ldr x13, [sp, #8]                   // out
    ldr x14, [sp, #16]                  // perm
    ldr w15, [sp, #24]                  // backward
    sub sp, sp, #288
    stp x19, x20, [sp, #80]
    stp x21, x22, [sp, #96]
    stp x23, x24, [sp, #112]
    stp x25, x26, [sp, #128]
    stp x27, x28, [sp, #144]
    stp x29, x30, [sp, #160]
    stp d8,  d9,  [sp, #176]
    stp d10, d11, [sp, #192]
    stp d12, d13, [sp, #208]
    stp d14, d15, [sp, #224]

    // Preserve invariant args in callee-saved / stack:
    //   x19 = levels, x20 = level_ptr, x21 = total_cells
    //   x22 = lvl index (0..levels-1 or levels-1..0)
    //   x23 = 200
    //   x24 = phys_end (current level)
    //   x25 = rhs_or_y, x26 = out, x27 = perm, w28 = backward
    //   x29 = vec_step (+40 / -40), x30 = lu_step (+200 / -200)
    //   x0 = phys (current cell inside level)
    //   x3 = row_ptr, x4 = col, x5 = blocks, x6 = lu_col, x7 = recip
    mov x19, x0                         // levels
    mov x20, x1                         // level_ptr
    mov x21, x2                         // total_cells
    mov x23, #200
    mov x25, x12                        // rhs_or_y
    mov x26, x13                        // out
    mov x27, x14                        // perm
    mov w28, w15                        // backward

#if CFD_SME_PHASE2 >= 2
    // x7 carries the solution for backward. Forward passes NULL.
    str x7, [sp, #280]
#if CFD_SME_PHASE2 >= 4
    ldr w16, [x3, x21, lsl #2]
    str x16, [sp, #272]
#endif
    mov x29, #P2_STRIDE
    mov x16, #-P2_STRIDE
#else
    mov x29, #40
    mov x16, #-40
#endif
    cmp w28, #0
    csel x29, x16, x29, ne
    mov x30, #200
    mov x16, #-200
    cmp w28, #0
    csel x30, x16, x30, ne

#if CFD_SME_PHASE2 < 2
    smstart
#endif
    ptrue p0.d, vl5
    ptrue p1.d, vl1
    ptrue p2.d, vl2
    ptrue p3.d, vl3
    ptrue p4.d, vl4
    bic p5.b, p0/z, p0.b, p1.b          // {1,2,3,4}
    bic p6.b, p0/z, p0.b, p2.b          // {2,3,4}

#if CFD_SME_PHASE1 == 2
    mov x17, #-1
    str x17, [sp, #264]                 // no pending group B
#endif
    mov x22, #0
    cbz w28, .Lsme_lvl_loop
    mov x22, x19                        // backward starts at lvl = levels - 1 (decremented at entry)

.Lsme_lvl_loop:
    cbnz w28, .Lsme_lvl_bwd
    cmp x22, x19
    b.hs .Lsme_pass_done
    ldr w0,  [x20, x22, lsl #2]         // phys_begin = level_ptr[lvl]
    add x16, x22, #1
    ldr w24, [x20, x16, lsl #2]         // phys_end = level_ptr[lvl+1]
    add x22, x22, #1
    b .Lsme_chunk8_check
.Lsme_lvl_bwd:
    cbz x22, .Lsme_pass_done
    sub x22, x22, #1
    ldr w16, [x20, x22, lsl #2]         // begin = level_ptr[lvl]
    add x17, x22, #1
    ldr w17, [x20, x17, lsl #2]         // end = level_ptr[lvl+1]
    sub x0,  x21, x17                   // phys_begin = total_cells - end
    sub x24, x21, x16                   // phys_end = total_cells - begin

.Lsme_chunk8_check:
    sub x16, x24, x0
    cmp x16, #8
#if CFD_SME_PHASE1
    b.lo .Lsme_chunk4_check
#else
    b.lo .Lsme_tail1_loop
#endif

    // === 8-cell chunk: phys = x0 .. x0+7 ===
    // Logical cell l0 = backward ? (total_cells - 1 - x0) : x0
    sub x16, x21, x0
    sub x16, x16, #1
    cmp w28, #0
    csel x16, x16, x0, ne               // x16 = l0
    SME_VECTOR_OFFSET x17, x16         // vector byte offset of l0
    str x16, [sp, #240]                 // save l0
    str x17, [sp, #248]                 // save 40 * l0

    // Stage 1A: Fill za0..za3 (phys = x0 .. x0+3)
    SME_FILL_GROUP4 za0, za1, za2, za3, x0, x17

#if CFD_SME_PHASE1 == 2
    // The previous group B is safe to defer within the dependency-free level.
    P1_FLUSH_B
#endif

    // Stage 1B: Fill za4..za7 (phys = x0+4 .. x0+7)
    add x1, x0, #4                      // phys + 4 (x1 free!)
    ldr x17, [sp, #248]                 // 40 * l0
    add x17, x17, x29, lsl #2           // 40 * l4 = 40*l0 + 4*vec_step
    SME_FILL_GROUP4 za4, za5, za6, za7, x1, x17

#if CFD_SME_PHASE1 == 2
    ldr x17, [sp, #248]
    P1_INVERSE_GROUP x17, za0, za1, za2, za3
    ldr x17, [sp, #248]
    add x17, x17, x29, lsl #2
    P1_INVERSE_GROUP x17, za4, za5, za6, za7
    str x17, [sp, #264]
    ldr x17, [sp, #248]
    P1_STORE_GROUP x17, za0, za1, za2, za3
#elif CFD_SME_PHASE1 == 3
    ldp x16, x17, [sp, #240]
    P1_TRSV_GROUP x17, x16, za0, za1, za2, za3, za4, za5, za6, za7
#else
    // Check if any of the 8 cells has a non-zero permutation (rare: 0.02%)
    ldr x16, [sp, #240]                 // l0
    mov x2, #2
    mov x12, #-2
    cmp w28, #0
    csel x2, x12, x2, ne                // perm byte step (+2 or -2) in x2 (preserved across SME_PERMUTE_TILE!)
    add x12, x27, x16, lsl #1
    mov w13, wzr
    .irp idx,0,1,2,3,4,5,6,7
        ldrh w14, [x12]
        orr w13, w13, w14
        .if \idx < 7
            add x12, x12, x2
        .endif
    .endr
    cbz w13, .Lsme_trsv8

    // Rare slow path: permute whichever tiles have perm != 0
    ldr x16, [sp, #240]
    add x14, x27, x16, lsl #1
    SME_PERMUTE_TILE za0, x14; add x14, x14, x2
    SME_PERMUTE_TILE za1, x14; add x14, x14, x2
    SME_PERMUTE_TILE za2, x14; add x14, x14, x2
    SME_PERMUTE_TILE za3, x14; add x14, x14, x2
    SME_PERMUTE_TILE za4, x14; add x14, x14, x2
    SME_PERMUTE_TILE za5, x14; add x14, x14, x2
    SME_PERMUTE_TILE za6, x14; add x14, x14, x2
    SME_PERMUTE_TILE za7, x14

.Lsme_trsv8:
    // Stage 2: 8-tile interleaved 5x5 TRSV across za0..za7!
    ldr x17, [sp, #248]                 // 40 * l0
    add x16, x7, x17                    // recip[l0]
    ld1d {z16.d}, p0/z, [x16]; add x16, x16, x29
    ld1d {z17.d}, p0/z, [x16]; add x16, x16, x29
    ld1d {z18.d}, p0/z, [x16]; add x16, x16, x29
    ld1d {z19.d}, p0/z, [x16]; add x16, x16, x29
    ld1d {z20.d}, p0/z, [x16]; add x16, x16, x29
    ld1d {z21.d}, p0/z, [x16]; add x16, x16, x29
    ld1d {z22.d}, p0/z, [x16]; add x16, x16, x29
    ld1d {z23.d}, p0/z, [x16]

    // lu_col pointers for cells 0..7 in x8..x15!
    // (Wait: x12 is clobbered by mov w12,#k! Wait — CRITICAL CATCH!!
    //  w12 is used by SME_TRSV8_LOWER/UPPER! So keep lu_col[4] in x1 instead of x12!)
    add x8,  x17, x17, lsl #2           // 200 * l0
    add x8,  x6,  x8                    // lu[0]
    add x9,  x8,  x30                   // lu[1]
    add x10, x9,  x30                   // lu[2]
    add x11, x10, x30                   // lu[3]
    add x1,  x11, x30                   // lu[4]  (saved in x1, safe from w12!)
    add x13, x1,  x30                   // lu[5]
    add x14, x13, x30                   // lu[6]
    add x15, x14, x30                   // lu[7]
    // Store lu[4] pointer to [sp+256] or use x1 directly inside macro?
    // Let's keep x1 for lu[4] — check macro: replace x12 with x1 below!
    str x1, [sp, #256]

    // LOWER k=0..4 (using p5={1..4}, p6={2..4}, p7={3,4}, p7={4})
    // Wait: we need x12 free for w12! Let's inline x1 for cell 4 cleanly via a local wrapper?
    // Better yet: we already wrote SME_TRSV8_LOWER using x12 — let's use x2 for lu[4] (x2 is FREE!)
    // and fix SME_TRSV8_LOWER/UPPER to read [x2] instead of [x12]!
    b .Lsme_trsv8_go
.Lsme_trsv8_go:
    mov x2, x1

    // LOWER k = 0 (p5 = {1,2,3,4})
    mov w12, #0
    mov z0.d, p1/m, za0h.d[w12, 0]
    mov z1.d, p1/m, za1h.d[w12, 0]
    mov z2.d, p1/m, za2h.d[w12, 0]
    mov z3.d, p1/m, za3h.d[w12, 0]
    mov z4.d, p1/m, za4h.d[w12, 0]
    mov z5.d, p1/m, za5h.d[w12, 0]
    mov z6.d, p1/m, za6h.d[w12, 0]
    mov z7.d, p1/m, za7h.d[w12, 0]
    dup z24.d, z16.d[0]; fmul z0.d, p1/m, z0.d, z24.d
    dup z25.d, z17.d[0]; fmul z1.d, p1/m, z1.d, z25.d
    dup z26.d, z18.d[0]; fmul z2.d, p1/m, z2.d, z26.d
    dup z27.d, z19.d[0]; fmul z3.d, p1/m, z3.d, z27.d
    dup z24.d, z20.d[0]; fmul z4.d, p1/m, z4.d, z24.d
    dup z25.d, z21.d[0]; fmul z5.d, p1/m, z5.d, z25.d
    dup z26.d, z22.d[0]; fmul z6.d, p1/m, z6.d, z26.d
    dup z27.d, z23.d[0]; fmul z7.d, p1/m, z7.d, z27.d
    mov za0h.d[w12, 0], p1/m, z0.d
    mov za1h.d[w12, 0], p1/m, z1.d
    mov za2h.d[w12, 0], p1/m, z2.d
    mov za3h.d[w12, 0], p1/m, z3.d
    mov za4h.d[w12, 0], p1/m, z4.d
    mov za5h.d[w12, 0], p1/m, z5.d
    mov za6h.d[w12, 0], p1/m, z6.d
    mov za7h.d[w12, 0], p1/m, z7.d
    ld1d {z24.d}, p0/z, [x8]
    ld1d {z25.d}, p0/z, [x9]
    ld1d {z26.d}, p0/z, [x10]
    ld1d {z27.d}, p0/z, [x11]
    fmops za0.d, p5/m, p1/m, z24.d, z0.d
    fmops za1.d, p5/m, p1/m, z25.d, z1.d
    fmops za2.d, p5/m, p1/m, z26.d, z2.d
    fmops za3.d, p5/m, p1/m, z27.d, z3.d
    ld1d {z24.d}, p0/z, [x2]
    ld1d {z25.d}, p0/z, [x13]
    ld1d {z26.d}, p0/z, [x14]
    ld1d {z27.d}, p0/z, [x15]
    fmops za4.d, p5/m, p1/m, z24.d, z4.d
    fmops za5.d, p5/m, p1/m, z25.d, z5.d
    fmops za6.d, p5/m, p1/m, z26.d, z6.d
    fmops za7.d, p5/m, p1/m, z27.d, z7.d

    // LOWER k = 1 (p6 = {2,3,4})
    mov w12, #1
    mov x16, #5
    mov z0.d, p1/m, za0h.d[w12, 0]
    mov z1.d, p1/m, za1h.d[w12, 0]
    mov z2.d, p1/m, za2h.d[w12, 0]
    mov z3.d, p1/m, za3h.d[w12, 0]
    mov z4.d, p1/m, za4h.d[w12, 0]
    mov z5.d, p1/m, za5h.d[w12, 0]
    mov z6.d, p1/m, za6h.d[w12, 0]
    mov z7.d, p1/m, za7h.d[w12, 0]
    dup z24.d, z16.d[1]; fmul z0.d, p1/m, z0.d, z24.d
    dup z25.d, z17.d[1]; fmul z1.d, p1/m, z1.d, z25.d
    dup z26.d, z18.d[1]; fmul z2.d, p1/m, z2.d, z26.d
    dup z27.d, z19.d[1]; fmul z3.d, p1/m, z3.d, z27.d
    dup z24.d, z20.d[1]; fmul z4.d, p1/m, z4.d, z24.d
    dup z25.d, z21.d[1]; fmul z5.d, p1/m, z5.d, z25.d
    dup z26.d, z22.d[1]; fmul z6.d, p1/m, z6.d, z26.d
    dup z27.d, z23.d[1]; fmul z7.d, p1/m, z7.d, z27.d
    mov za0h.d[w12, 0], p1/m, z0.d
    mov za1h.d[w12, 0], p1/m, z1.d
    mov za2h.d[w12, 0], p1/m, z2.d
    mov za3h.d[w12, 0], p1/m, z3.d
    mov za4h.d[w12, 0], p1/m, z4.d
    mov za5h.d[w12, 0], p1/m, z5.d
    mov za6h.d[w12, 0], p1/m, z6.d
    mov za7h.d[w12, 0], p1/m, z7.d
    ld1d {z24.d}, p0/z, [x8,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x9,  x16, lsl #3]
    ld1d {z26.d}, p0/z, [x10, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x11, x16, lsl #3]
    fmops za0.d, p6/m, p1/m, z24.d, z0.d
    fmops za1.d, p6/m, p1/m, z25.d, z1.d
    fmops za2.d, p6/m, p1/m, z26.d, z2.d
    fmops za3.d, p6/m, p1/m, z27.d, z3.d
    ld1d {z24.d}, p0/z, [x2,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x13, x16, lsl #3]
    ld1d {z26.d}, p0/z, [x14, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x15, x16, lsl #3]
    fmops za4.d, p6/m, p1/m, z24.d, z4.d
    fmops za5.d, p6/m, p1/m, z25.d, z5.d
    fmops za6.d, p6/m, p1/m, z26.d, z6.d
    fmops za7.d, p6/m, p1/m, z27.d, z7.d

    // LOWER k = 2 (p7 = {3,4})
    bic p7.b, p0/z, p0.b, p3.b
    mov w12, #2
    mov x16, #10
    mov z0.d, p1/m, za0h.d[w12, 0]
    mov z1.d, p1/m, za1h.d[w12, 0]
    mov z2.d, p1/m, za2h.d[w12, 0]
    mov z3.d, p1/m, za3h.d[w12, 0]
    mov z4.d, p1/m, za4h.d[w12, 0]
    mov z5.d, p1/m, za5h.d[w12, 0]
    mov z6.d, p1/m, za6h.d[w12, 0]
    mov z7.d, p1/m, za7h.d[w12, 0]
    dup z24.d, z16.d[2]; fmul z0.d, p1/m, z0.d, z24.d
    dup z25.d, z17.d[2]; fmul z1.d, p1/m, z1.d, z25.d
    dup z26.d, z18.d[2]; fmul z2.d, p1/m, z2.d, z26.d
    dup z27.d, z19.d[2]; fmul z3.d, p1/m, z3.d, z27.d
    dup z24.d, z20.d[2]; fmul z4.d, p1/m, z4.d, z24.d
    dup z25.d, z21.d[2]; fmul z5.d, p1/m, z5.d, z25.d
    dup z26.d, z22.d[2]; fmul z6.d, p1/m, z6.d, z26.d
    dup z27.d, z23.d[2]; fmul z7.d, p1/m, z7.d, z27.d
    mov za0h.d[w12, 0], p1/m, z0.d
    mov za1h.d[w12, 0], p1/m, z1.d
    mov za2h.d[w12, 0], p1/m, z2.d
    mov za3h.d[w12, 0], p1/m, z3.d
    mov za4h.d[w12, 0], p1/m, z4.d
    mov za5h.d[w12, 0], p1/m, z5.d
    mov za6h.d[w12, 0], p1/m, z6.d
    mov za7h.d[w12, 0], p1/m, z7.d
    ld1d {z24.d}, p0/z, [x8,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x9,  x16, lsl #3]
    ld1d {z26.d}, p0/z, [x10, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x11, x16, lsl #3]
    fmops za0.d, p7/m, p1/m, z24.d, z0.d
    fmops za1.d, p7/m, p1/m, z25.d, z1.d
    fmops za2.d, p7/m, p1/m, z26.d, z2.d
    fmops za3.d, p7/m, p1/m, z27.d, z3.d
    ld1d {z24.d}, p0/z, [x2,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x13, x16, lsl #3]
    ld1d {z26.d}, p0/z, [x14, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x15, x16, lsl #3]
    fmops za4.d, p7/m, p1/m, z24.d, z4.d
    fmops za5.d, p7/m, p1/m, z25.d, z5.d
    fmops za6.d, p7/m, p1/m, z26.d, z6.d
    fmops za7.d, p7/m, p1/m, z27.d, z7.d

    // LOWER k = 3 (p7 = {4})
    bic p7.b, p0/z, p0.b, p4.b
    mov w12, #3
    mov x16, #15
    mov z0.d, p1/m, za0h.d[w12, 0]
    mov z1.d, p1/m, za1h.d[w12, 0]
    mov z2.d, p1/m, za2h.d[w12, 0]
    mov z3.d, p1/m, za3h.d[w12, 0]
    mov z4.d, p1/m, za4h.d[w12, 0]
    mov z5.d, p1/m, za5h.d[w12, 0]
    mov z6.d, p1/m, za6h.d[w12, 0]
    mov z7.d, p1/m, za7h.d[w12, 0]
    dup z24.d, z16.d[3]; fmul z0.d, p1/m, z0.d, z24.d
    dup z25.d, z17.d[3]; fmul z1.d, p1/m, z1.d, z25.d
    dup z26.d, z18.d[3]; fmul z2.d, p1/m, z2.d, z26.d
    dup z27.d, z19.d[3]; fmul z3.d, p1/m, z3.d, z27.d
    dup z24.d, z20.d[3]; fmul z4.d, p1/m, z4.d, z24.d
    dup z25.d, z21.d[3]; fmul z5.d, p1/m, z5.d, z25.d
    dup z26.d, z22.d[3]; fmul z6.d, p1/m, z6.d, z26.d
    dup z27.d, z23.d[3]; fmul z7.d, p1/m, z7.d, z27.d
    mov za0h.d[w12, 0], p1/m, z0.d
    mov za1h.d[w12, 0], p1/m, z1.d
    mov za2h.d[w12, 0], p1/m, z2.d
    mov za3h.d[w12, 0], p1/m, z3.d
    mov za4h.d[w12, 0], p1/m, z4.d
    mov za5h.d[w12, 0], p1/m, z5.d
    mov za6h.d[w12, 0], p1/m, z6.d
    mov za7h.d[w12, 0], p1/m, z7.d
    ld1d {z24.d}, p0/z, [x8,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x9,  x16, lsl #3]
    ld1d {z26.d}, p0/z, [x10, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x11, x16, lsl #3]
    fmops za0.d, p7/m, p1/m, z24.d, z0.d
    fmops za1.d, p7/m, p1/m, z25.d, z1.d
    fmops za2.d, p7/m, p1/m, z26.d, z2.d
    fmops za3.d, p7/m, p1/m, z27.d, z3.d
    ld1d {z24.d}, p0/z, [x2,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x13, x16, lsl #3]
    ld1d {z26.d}, p0/z, [x14, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x15, x16, lsl #3]
    fmops za4.d, p7/m, p1/m, z24.d, z4.d
    fmops za5.d, p7/m, p1/m, z25.d, z5.d
    fmops za6.d, p7/m, p1/m, z26.d, z6.d
    fmops za7.d, p7/m, p1/m, z27.d, z7.d

    // LOWER k = 4 + fused UPPER k = 4! (z0..z7 ALREADY hold x4 = y4, no re-extract!)
    mov w12, #4
    mov x16, #20
    mov z0.d, p1/m, za0h.d[w12, 0]
    mov z1.d, p1/m, za1h.d[w12, 0]
    mov z2.d, p1/m, za2h.d[w12, 0]
    mov z3.d, p1/m, za3h.d[w12, 0]
    mov z4.d, p1/m, za4h.d[w12, 0]
    mov z5.d, p1/m, za5h.d[w12, 0]
    mov z6.d, p1/m, za6h.d[w12, 0]
    mov z7.d, p1/m, za7h.d[w12, 0]
    dup z24.d, z16.d[4]; fmul z0.d, p1/m, z0.d, z24.d
    dup z25.d, z17.d[4]; fmul z1.d, p1/m, z1.d, z25.d
    dup z26.d, z18.d[4]; fmul z2.d, p1/m, z2.d, z26.d
    dup z27.d, z19.d[4]; fmul z3.d, p1/m, z3.d, z27.d
    dup z24.d, z20.d[4]; fmul z4.d, p1/m, z4.d, z24.d
    dup z25.d, z21.d[4]; fmul z5.d, p1/m, z5.d, z25.d
    dup z26.d, z22.d[4]; fmul z6.d, p1/m, z6.d, z26.d
    dup z27.d, z23.d[4]; fmul z7.d, p1/m, z7.d, z27.d
    mov za0h.d[w12, 0], p1/m, z0.d
    mov za1h.d[w12, 0], p1/m, z1.d
    mov za2h.d[w12, 0], p1/m, z2.d
    mov za3h.d[w12, 0], p1/m, z3.d
    mov za4h.d[w12, 0], p1/m, z4.d
    mov za5h.d[w12, 0], p1/m, z5.d
    mov za6h.d[w12, 0], p1/m, z6.d
    mov za7h.d[w12, 0], p1/m, z7.d
    ld1d {z24.d}, p0/z, [x8,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x9,  x16, lsl #3]
    ld1d {z26.d}, p0/z, [x10, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x11, x16, lsl #3]
    fmops za0.d, p4/m, p1/m, z24.d, z0.d
    fmops za1.d, p4/m, p1/m, z25.d, z1.d
    fmops za2.d, p4/m, p1/m, z26.d, z2.d
    fmops za3.d, p4/m, p1/m, z27.d, z3.d
    ld1d {z24.d}, p0/z, [x2,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x13, x16, lsl #3]
    ld1d {z26.d}, p0/z, [x14, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x15, x16, lsl #3]
    fmops za4.d, p4/m, p1/m, z24.d, z4.d
    fmops za5.d, p4/m, p1/m, z25.d, z5.d
    fmops za6.d, p4/m, p1/m, z26.d, z6.d
    fmops za7.d, p4/m, p1/m, z27.d, z7.d

    // UPPER k = 3 (p3 = {0,1,2})
    mov w12, #3
    mov x16, #15
    mov z0.d, p1/m, za0h.d[w12, 0]
    mov z1.d, p1/m, za1h.d[w12, 0]
    mov z2.d, p1/m, za2h.d[w12, 0]
    mov z3.d, p1/m, za3h.d[w12, 0]
    mov z4.d, p1/m, za4h.d[w12, 0]
    mov z5.d, p1/m, za5h.d[w12, 0]
    mov z6.d, p1/m, za6h.d[w12, 0]
    mov z7.d, p1/m, za7h.d[w12, 0]
    ld1d {z24.d}, p0/z, [x8,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x9,  x16, lsl #3]
    ld1d {z26.d}, p0/z, [x10, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x11, x16, lsl #3]
    fmops za0.d, p3/m, p1/m, z24.d, z0.d
    fmops za1.d, p3/m, p1/m, z25.d, z1.d
    fmops za2.d, p3/m, p1/m, z26.d, z2.d
    fmops za3.d, p3/m, p1/m, z27.d, z3.d
    ld1d {z24.d}, p0/z, [x2,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x13, x16, lsl #3]
    ld1d {z26.d}, p0/z, [x14, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x15, x16, lsl #3]
    fmops za4.d, p3/m, p1/m, z24.d, z4.d
    fmops za5.d, p3/m, p1/m, z25.d, z5.d
    fmops za6.d, p3/m, p1/m, z26.d, z6.d
    fmops za7.d, p3/m, p1/m, z27.d, z7.d

    // UPPER k = 2 (p2 = {0,1})
    mov w12, #2
    mov x16, #10
    mov z0.d, p1/m, za0h.d[w12, 0]
    mov z1.d, p1/m, za1h.d[w12, 0]
    mov z2.d, p1/m, za2h.d[w12, 0]
    mov z3.d, p1/m, za3h.d[w12, 0]
    mov z4.d, p1/m, za4h.d[w12, 0]
    mov z5.d, p1/m, za5h.d[w12, 0]
    mov z6.d, p1/m, za6h.d[w12, 0]
    mov z7.d, p1/m, za7h.d[w12, 0]
    ld1d {z24.d}, p0/z, [x8,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x9,  x16, lsl #3]
    ld1d {z26.d}, p0/z, [x10, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x11, x16, lsl #3]
    fmops za0.d, p2/m, p1/m, z24.d, z0.d
    fmops za1.d, p2/m, p1/m, z25.d, z1.d
    fmops za2.d, p2/m, p1/m, z26.d, z2.d
    fmops za3.d, p2/m, p1/m, z27.d, z3.d
    ld1d {z24.d}, p0/z, [x2,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x13, x16, lsl #3]
    ld1d {z26.d}, p0/z, [x14, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x15, x16, lsl #3]
    fmops za4.d, p2/m, p1/m, z24.d, z4.d
    fmops za5.d, p2/m, p1/m, z25.d, z5.d
    fmops za6.d, p2/m, p1/m, z26.d, z6.d
    fmops za7.d, p2/m, p1/m, z27.d, z7.d

    // UPPER k = 1 (p1 = {0})
    mov w12, #1
    mov x16, #5
    mov z0.d, p1/m, za0h.d[w12, 0]
    mov z1.d, p1/m, za1h.d[w12, 0]
    mov z2.d, p1/m, za2h.d[w12, 0]
    mov z3.d, p1/m, za3h.d[w12, 0]
    mov z4.d, p1/m, za4h.d[w12, 0]
    mov z5.d, p1/m, za5h.d[w12, 0]
    mov z6.d, p1/m, za6h.d[w12, 0]
    mov z7.d, p1/m, za7h.d[w12, 0]
    ld1d {z24.d}, p0/z, [x8,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x9,  x16, lsl #3]
    ld1d {z26.d}, p0/z, [x10, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x11, x16, lsl #3]
    fmops za0.d, p1/m, p1/m, z24.d, z0.d
    fmops za1.d, p1/m, p1/m, z25.d, z1.d
    fmops za2.d, p1/m, p1/m, z26.d, z2.d
    fmops za3.d, p1/m, p1/m, z27.d, z3.d
    ld1d {z24.d}, p0/z, [x2,  x16, lsl #3]
    ld1d {z25.d}, p0/z, [x13, x16, lsl #3]
    ld1d {z26.d}, p0/z, [x14, x16, lsl #3]
    ld1d {z27.d}, p0/z, [x15, x16, lsl #3]
    fmops za4.d, p1/m, p1/m, z24.d, z4.d
    fmops za5.d, p1/m, p1/m, z25.d, z5.d
    fmops za6.d, p1/m, p1/m, z26.d, z6.d
    fmops za7.d, p1/m, p1/m, z27.d, z7.d

    // Stage 3: Extract za0v..za7v, optional backward add y, store to out[l0..l7]
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    mov z1.d, p0/m, za1v.d[w12, 0]
    mov z2.d, p0/m, za2v.d[w12, 0]
    mov z3.d, p0/m, za3v.d[w12, 0]
    mov z4.d, p0/m, za4v.d[w12, 0]
    mov z5.d, p0/m, za5v.d[w12, 0]
    mov z6.d, p0/m, za6v.d[w12, 0]
    mov z7.d, p0/m, za7v.d[w12, 0]
    ldr x17, [sp, #248]                 // 40 * l0
    cbz w28, .Lsme_store8
    add x16, x25, x17
    ld1d {z24.d}, p0/z, [x16]; add x16, x16, x29; fadd z0.d, p0/m, z0.d, z24.d
    ld1d {z25.d}, p0/z, [x16]; add x16, x16, x29; fadd z1.d, p0/m, z1.d, z25.d
    ld1d {z26.d}, p0/z, [x16]; add x16, x16, x29; fadd z2.d, p0/m, z2.d, z26.d
    ld1d {z27.d}, p0/z, [x16]; add x16, x16, x29; fadd z3.d, p0/m, z3.d, z27.d
    ld1d {z24.d}, p0/z, [x16]; add x16, x16, x29; fadd z4.d, p0/m, z4.d, z24.d
    ld1d {z25.d}, p0/z, [x16]; add x16, x16, x29; fadd z5.d, p0/m, z5.d, z25.d
    ld1d {z26.d}, p0/z, [x16]; add x16, x16, x29; fadd z6.d, p0/m, z6.d, z26.d
    ld1d {z27.d}, p0/z, [x16];                    fadd z7.d, p0/m, z7.d, z27.d
.Lsme_store8:
    add x16, x26, x17
    st1d {z0.d}, p0, [x16]; add x16, x16, x29
    st1d {z1.d}, p0, [x16]; add x16, x16, x29
    st1d {z2.d}, p0, [x16]; add x16, x16, x29
    st1d {z3.d}, p0, [x16]; add x16, x16, x29
    st1d {z4.d}, p0, [x16]; add x16, x16, x29
    st1d {z5.d}, p0, [x16]; add x16, x16, x29
    st1d {z6.d}, p0, [x16]; add x16, x16, x29
    st1d {z7.d}, p0, [x16]

#endif
    add x0, x0, #8
    b .Lsme_chunk8_check

#if CFD_SME_PHASE1
.Lsme_chunk4_check:
    cmp x16, #4
    b.lo .Lsme_flush_tail
    P1_LOGICAL_OFFSET
    stp x16, x17, [sp, #240]
    SME_FILL_GROUP4 za0, za1, za2, za3, x0, x17
#if CFD_SME_PHASE1 == 2
    P1_FLUSH_B
    ldr x17, [sp, #248]
    P1_INVERSE_GROUP x17, za0, za1, za2, za3
    P1_STORE_GROUP x17, za0, za1, za2, za3
#else
    ldp x16, x17, [sp, #240]
    P1_TRSV_GROUP x17, x16, za0, za1, za2, za3
#endif
    add x0, x0, #4
.Lsme_flush_tail:
#if CFD_SME_PHASE1 == 2
    P1_FLUSH_B
#endif
#endif

    // === Tail loop for leftover <8 cells in current level (1 cell at a time in za0.d) ===
.Lsme_tail1_loop:
    cmp x0, x24
    b.hs .Lsme_lvl_loop

    sub x14, x21, x0
    sub x14, x14, #1
    cmp w28, #0
    csel x14, x14, x0, ne
    SME_VECTOR_OFFSET x15, x14         // byte offset of logical row
    mov w12, wzr
    cbnz w28, .Lsme_t1_zero
    add x16, x25, x15
    ld1d {z0.d}, p0/z, [x16]
    b .Lsme_t1_init
.Lsme_t1_zero:
    dup z0.d, #0
.Lsme_t1_init:
    mov za0v.d[w12, 0], p0/m, z0.d
    ldr w8, [x3, x0, lsl #2]
    add x16, x0, #1
    ldr w9, [x3, x16, lsl #2]
    SME_DRAIN_EDGES za0, x8, x9, x4, x5, x26

#if CFD_SME_PHASE1 == 2
    P1_INVERSE_GROUP x15, za0
    P1_STORE_GROUP x15, za0
#elif CFD_SME_PHASE1 == 3
    mov x2, x14
    P1_TRSV_STORE za0, x15
#else
    add x16, x27, x14, lsl #1
    SME_PERMUTE_TILE za0, x16

    add x14, x15, x15, lsl #2
    add x14, x6, x14
    add x16, x7, x15
    ld1d {z5.d}, p0/z, [x16]
    SME_TRSV1_LOWER 0, p1
    SME_TRSV1_LOWER 1, p2
    SME_TRSV1_LOWER 2, p3
    SME_TRSV1_LOWER 3, p4
    SME_TRSV1_LOWER 4, p0
    SME_TRSV1_UPPER 4, p4
    SME_TRSV1_UPPER 3, p3
    SME_TRSV1_UPPER 2, p2
    SME_TRSV1_UPPER 1, p1
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    cbz w28, .Lsme_t1_store
    add x16, x25, x15
    ld1d {z1.d}, p0/z, [x16]
    fadd z0.d, p0/m, z0.d, z1.d
.Lsme_t1_store:
    add x16, x26, x15
    st1d {z0.d}, p0, [x16]
#endif
    add x0, x0, #1
    b .Lsme_tail1_loop

.Lsme_pass_done:
#if CFD_SME_PHASE2 < 2
    smstop
#endif
    ldp x19, x20, [sp, #80]
    ldp x21, x22, [sp, #96]
    ldp x23, x24, [sp, #112]
    ldp x25, x26, [sp, #128]
    ldp x27, x28, [sp, #144]
    ldp x29, x30, [sp, #160]
    ldp d8,  d9,  [sp, #176]
    ldp d10, d11, [sp, #192]
    ldp d12, d13, [sp, #208]
    ldp d14, d15, [sp, #224]
    add sp, sp, #288
    ret
.size WAVEFRONT_PASS, .-WAVEFRONT_PASS
#endif

#if CFD_SME_PHASE2
#include "cfd_bsr_sme_p2_kernels.inc"
#endif

.section .note.GNU-stack,"",%progbits

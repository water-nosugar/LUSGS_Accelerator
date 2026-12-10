// SPDX-License-Identifier: BSD-3-Clause
// Phase 3 & Phase 4 Prepare + Exact Residual kernels:
// - sme_p34_factor_inv8: 8-tile Crout LU + 5x5 TRSM -> D^{-1} (no diagonal export, optional ||D||_F)
// - sme_p34_pretransform_tri: 3/4-tile in-ZA 5x5x5 GEMM (D^{-1} * L or D^{-1} * U) -> col-major
// - sme_p34_build_sell4_tri: 4-tile in-ZA 5x5x5 GEMM directly into SELL-4 AoSoA single stream
// - sve_p34_exact_residual: single-pass transpose-free SVE row-major b - (D+L+U)x + norm
#include "cfd_bsr_sme_p34.h"

.text

#define P34_TILES(m, ...) \
    m za0, 0, x19, d24, __VA_ARGS__; \
    m za1, 1, x20, d25, __VA_ARGS__; \
    m za2, 2, x21, d26, __VA_ARGS__; \
    m za3, 3, x22, d27, __VA_ARGS__; \
    m za4, 4, x23, d28, __VA_ARGS__; \
    m za5, 5, x24, d29, __VA_ARGS__; \
    m za6, 6, x25, d30, __VA_ARGS__; \
    m za7, 7, x26, d31, __VA_ARGS__

.macro P34_PREP_SAVE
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

.macro P34_PREP_RESTORE ret_double=0
    smstop
    .if \ret_double
        fmov d0, x0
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
.endm

// Load diagonal block n into tile_h; optionally compute Frobenius norm into [x5, #8*n].
// x1=D_raw, x2=D_slots (nullable), x3=cell_map (nullable), x5=dnorm_out (nullable), x8=200.
.macro P34_LOAD_DIAG tile, n, ptr, min, unused
    cbz x3, .Lp34_ld_nomap\@
    ldr w9, [x3, #(4*\n)]
    cbz x2, .Lp34_ld_madd\@
    ldr w9, [x2, x9, lsl #2]
.Lp34_ld_madd\@:
    madd \ptr, x9, x8, x1
    b .Lp34_ld_rows\@
.Lp34_ld_nomap\@:
    cbz x2, .Lp34_ld_contig\@
    ldr w9, [x2, #(4*\n)]
    madd \ptr, x9, x8, x1
    b .Lp34_ld_rows\@
.Lp34_ld_contig\@:
    add \ptr, x1, #(200*\n)
.Lp34_ld_rows\@:
    cbz x5, .Lp34_ld_nonorm\@
    dup z5.d, #0
    .irp k,0,1,2,3,4
        mov w12, #\k
        mov x10, #(5*\k)
        ld1d {z0.d}, p0/z, [\ptr, x10, lsl #3]
        mov \tile\()h.d[w12, 0], p0/m, z0.d
        fmla z5.d, p0/m, z0.d, z0.d
    .endr
    faddv d5, p0, z5.d
    fsqrt d5, d5
    str d5, [x5, #(8*\n)]
    b .Lp34_ld_done\@
.Lp34_ld_nonorm\@:
    .irp k,0,1,2,3,4
        mov w12, #\k
        mov x10, #(5*\k)
#ifdef CFD_ZA_MOVA_IO
        ld1d {z0.d}, p0/z, [\ptr, x10, lsl #3]
        mov \tile\()h.d[w12, 0], p0/m, z0.d
#else
        ld1d {\tile\()h.d[w12, 0]}, p0/z, [\ptr, x10, lsl #3]
#endif
    .endr
.Lp34_ld_done\@:
.endm

.macro P34_EXPORT_COLUMN tile, n, ptr, min, unused
#ifdef CFD_ZA_MOVA_IO
    mov z0.d, p0/m, \tile\()v.d[w12, 0]
    st1d {z0.d}, p0, [\ptr, x10, lsl #3]
#else
    st1d {\tile\()v.d[w12, 0]}, p0, [\ptr, x10, lsl #3]
#endif
.endm

.macro P34_EXPORT_ADDRESS tile, n, ptr, min, dst
    add \ptr, \dst, #(200*\n)
.endm

.macro P34_EXPORT_FACTOR dst
#if CFD_SME_P35_PREP_FACTOR
    P34_TILES(P34_EXPORT_ADDRESS, \dst)
    .irp k,0,1,2,3,4
        mov w12, #\k
        mov x10, #(5*\k)
        P34_TILES(P34_EXPORT_COLUMN, unused)
    .endr
#else
    P34_TILES(P34_EXPORT_TILE, \dst)
#endif
.endm

.macro P34_EXPORT_TILE tile, n, ptr, min, dst
    P34_EXPORT_ADDRESS \tile, \n, \ptr, \min, \dst
    .irp k,0,1,2,3,4
        mov w12, #\k
        mov x10, #(5*\k)
        P34_EXPORT_COLUMN \tile, \n, \ptr, \min, unused
    .endr
.endm

.macro P34_LU_STEP tile, n, ptr, min, k, trailing
    tbnz w17, #\n, .Lp34_lu_done\@
    mov z1.d, p0/m, \tile\()v.d[w12, 0]
    dup z2.d, z1.d[\k]
    fabs z3.d, p0/m, z2.d
    fcmp d3, d17
    b.le .Lp34_lu_rej\@
    fcmp d3, d6
    b.hs .Lp34_lu_rej\@
    .if \k < 4
        fabs z4.d, p0/m, z1.d
        fmul z4.d, p0/m, z4.d, #0.5
        fcmge p7.d, \trailing/z, z3.d, z4.d
        not p7.b, \trailing/z, p7.b
        ptest \trailing, p7.b
        b.ne .Lp34_lu_rej\@
    .endif
    fmin \min, \min, d3
    fdiv d2, d16, d2
    str d2, [x14, #(40*\n+8*\k)]
    .if \k < 4
        dup z2.d, z2.d[0]
        mov z0.d, p0/m, \tile\()h.d[w12, 0]
        fmul z0.d, \trailing/m, z0.d, z2.d
        mov \tile\()h.d[w12, 0], \trailing/m, z0.d
        fmops \tile\().d, \trailing/m, \trailing/m, z1.d, z0.d
    .endif
    b .Lp34_lu_done\@
.Lp34_lu_rej\@:
    orr w17, w17, #(1<<\n)
.Lp34_lu_done\@:
.endm

.macro P34_LU_STATUS tile, n, ptr, min, unused
    ubfx w9, w17, #\n, #1
    strh w9, [x6, #(2*\n)]
    cbnz w9, .Lp34_st_done\@
    fmin d7, d7, \min
.Lp34_st_done\@:
.endm

.macro P34_IDENTITY tile, n, ptr, min, unused
    .irp k,0,1,2,3,4
        mov w12, #\k
        mov x10, #(5*\k)
        ld1d {z0.d}, p0/z, [x15, x10, lsl #3]
        mov \tile\()h.d[w12, 0], p0/m, z0.d
    .endr
.endm

.macro P34_SEED_IDENTITY tile, n, ptr, min, row
    mov \tile\()h.d[w12, 0], p0/m, \row\().d
.endm

.macro P34_SET_IDENTITY_ROW k, row
    mov w12, #\k
    P34_TILES(P34_SEED_IDENTITY, \row)
.endm

.macro P34_TRSM_STEP tile, n, ptr, min, k, rows, lower
    tbnz w17, #\n, .Lp34_trsm_done\@
    mov z0.d, p0/m, \tile\()h.d[w12, 0]
    .if \lower
        ldr d2, [x14, #(40*\n+8*\k)]
        dup z2.d, z2.d[0]
        fmul z0.d, p0/m, z0.d, z2.d
        mov \tile\()h.d[w12, 0], p0/m, z0.d
    .endif
    .if !\lower || \k < 4
#if !CFD_SME_P35_PREP_FACTOR
        mov x10, #(5*\k)
#endif
        ld1d {z1.d}, p0/z, [\ptr, x10, lsl #3]
        fmops \tile\().d, \rows/m, p0/m, z1.d, z0.d
    .endif
.Lp34_trsm_done\@:
.endm

.macro P34_TRSM_TILES k, rows, lower
#if CFD_SME_P35_PREP_FACTOR
    mov x10, #(5*\k)
#endif
    P34_TILES(P34_TRSM_STEP, \k, \rows, \lower)
.endm

// double sme_p34_factor_inv8(size_t n_mult8, const double *D_raw,
//                            const uint32_t *D_slots, const uint32_t *cell_map,
//                            double *dinv_out, double *dnorm_out,
//                            uint16_t *fallback_flags, const double *ident5,
//                            double pivot_floor);
.global sme_p34_factor_inv8
.type sme_p34_factor_inv8,%function
sme_p34_factor_inv8:
    fmov x13, d0
    P34_PREP_SAVE
    sub sp, sp, #1920
    mov x15, x7
    mov x8, #200
    fmov d17, x13
    fmov d16, #1.0
    mov x9, #0x7ff0000000000000
    fmov d6, x9
    fmov d7, d6
    ptrue p5.d, vl4
    ptrue p6.d, vl3
    ptrue p8.d, vl2
    ptrue p9.d, vl1
    bic p1.b, p0/z, p0.b, p9.b
    bic p2.b, p0/z, p0.b, p8.b
    bic p3.b, p0/z, p0.b, p6.b
    bic p4.b, p0/z, p0.b, p5.b
    cbz x0, .Lp34_fac_done
#if CFD_SME_P35_PREP_FACTOR
    // Reuse the five identity rows for every batch and every tile.
    ld1d {z8.d}, p0/z, [x15]
    mov x10, #5
    ld1d {z9.d}, p0/z, [x15, x10, lsl #3]
    mov x10, #10
    ld1d {z10.d}, p0/z, [x15, x10, lsl #3]
    mov x10, #15
    ld1d {z11.d}, p0/z, [x15, x10, lsl #3]
    mov x10, #20
    ld1d {z12.d}, p0/z, [x15, x10, lsl #3]
#endif
.Lp34_fac_batch:
    P34_TILES(P34_LOAD_DIAG, unused)
    mov w17, wzr
    .irp reg,d24,d25,d26,d27,d28,d29,d30,d31
        fmov \reg, d6
    .endr
    add x14, sp, #1600
    mov w12, #0
    P34_TILES(P34_LU_STEP, 0, p1)
    mov w12, #1
    P34_TILES(P34_LU_STEP, 1, p2)
    mov w12, #2
    P34_TILES(P34_LU_STEP, 2, p3)
    mov w12, #3
    P34_TILES(P34_LU_STEP, 3, p4)
    mov w12, #4
    P34_TILES(P34_LU_STEP, 4, p0)
    P34_TILES(P34_LU_STATUS, unused)

    mov x11, sp
    P34_EXPORT_FACTOR x11
#if CFD_SME_P35_PREP_FACTOR
    P34_SET_IDENTITY_ROW 0, z8
    P34_SET_IDENTITY_ROW 1, z9
    P34_SET_IDENTITY_ROW 2, z10
    P34_SET_IDENTITY_ROW 3, z11
    P34_SET_IDENTITY_ROW 4, z12
#else
    P34_TILES(P34_IDENTITY, unused)
#endif
    mov w12, #0
    P34_TRSM_TILES 0, p1, 1
    mov w12, #1
    P34_TRSM_TILES 1, p2, 1
    mov w12, #2
    P34_TRSM_TILES 2, p3, 1
    mov w12, #3
    P34_TRSM_TILES 3, p4, 1
    mov w12, #4
    P34_TRSM_TILES 4, p0, 1
    P34_TRSM_TILES 4, p5, 0
    mov w12, #3
    P34_TRSM_TILES 3, p6, 0
    mov w12, #2
    mov p7.b, p8.b
    P34_TRSM_TILES 2, p7, 0
    mov w12, #1
    mov p7.b, p9.b
    P34_TRSM_TILES 1, p7, 0
    P34_EXPORT_FACTOR x4

    add x4, x4, #1600
    add x6, x6, #16
    cbz x5, .Lp34_fac_nodnorm
    add x5, x5, #64
.Lp34_fac_nodnorm:
    cbnz x3, .Lp34_fac_advmap
    cbnz x2, .Lp34_fac_advslot
    add x1, x1, #1600
    b .Lp34_fac_next
.Lp34_fac_advmap:
    add x3, x3, #32
    b .Lp34_fac_next
.Lp34_fac_advslot:
    add x2, x2, #32
.Lp34_fac_next:
    subs x0, x0, #8
    b.ne .Lp34_fac_batch
.Lp34_fac_done:
    fmov x0, d7
    add sp, sp, #1920
    P34_PREP_RESTORE 1
.size sme_p34_factor_inv8, .-sme_p34_factor_inv8

// ============================================================================
// S4 Prepare: In-ZA 5x5x5 GEMM  dst_col[p] = D_inv[logical(row)] * src[slot(p)]
// void sme_p34_pretransform_tri(size_t cells, const uint32_t *row_ptr,
//                               const double *dinv_col, const double *src_blocks,
//                               const uint32_t *src_slots, double *dst_col, int reverse);
// ============================================================================
.macro P34_SRC_PTR out_reg, edge_reg
    cbz x4, .Lp34_sp_c\@
    ldr w15, [x4, \edge_reg, lsl #2]
    madd \out_reg, x15, x23, x3
    b .Lp34_sp_d\@
.Lp34_sp_c\@:
    madd \out_reg, \edge_reg, x23, x3
.Lp34_sp_d\@:
.endm

.macro P34_EXPORT_COL5 tile, dst_ptr
    .irp col,0,1,2,3,4
        mov w12, #\col
        .if \col == 0
            st1d {\tile\()v.d[w12, 0]}, p0, [\dst_ptr]
        .elseif \col == 1
            st1d {\tile\()v.d[w12, 0]}, p0, [\dst_ptr, x19, lsl #3]
        .elseif \col == 2
            st1d {\tile\()v.d[w12, 0]}, p0, [\dst_ptr, x20, lsl #3]
        .elseif \col == 3
            st1d {\tile\()v.d[w12, 0]}, p0, [\dst_ptr, x21, lsl #3]
        .else
            st1d {\tile\()v.d[w12, 0]}, p0, [\dst_ptr, x22, lsl #3]
        .endif
    .endr
.endm

.global sme_p34_pretransform_tri
.type sme_p34_pretransform_tri,%function
sme_p34_pretransform_tri:
    P34_PREP_SAVE
    // x0=cells, x1=row_ptr, x2=dinv_col, x3=src_blocks, x4=src_slots, x5=dst_col, w6=reverse
    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200
    mov x24, #0                         // pr = 0..cells-1
.Lp34_pt_row:
    cmp x24, x0
    b.hs .Lp34_pt_done
    ldr w8, [x1, x24, lsl #2]
    add x9, x24, #1
    ldr w9, [x1, x9, lsl #2]
    cmp w8, w9
    b.hs .Lp34_pt_next_row

    // Logical cell = reverse ? (cells - 1 - pr) : pr
    sub x10, x0, x24
    sub x10, x10, #1
    cmp w6, #0
    csel x10, x10, x24, ne
    madd x10, x10, x23, x2              // dinv_col + 200 * logical
    // Load 5 columns of D_inv[logical] ONCE into z16..z20!
    ld1d {z16.d}, p0/z, [x10]
    ld1d {z17.d}, p0/z, [x10, x19, lsl #3]
    ld1d {z18.d}, p0/z, [x10, x20, lsl #3]
    ld1d {z19.d}, p0/z, [x10, x21, lsl #3]
    ld1d {z20.d}, p0/z, [x10, x22, lsl #3]

    // Fast path for deg == 3 (84% of rows!): 3 blocks in za0..za2 simultaneously!
    sub x10, x9, x8
    cmp x10, #3
    b.ne .Lp34_pt_loop4
    P34_SRC_PTR x11, x8
    add x14, x8, #1
    P34_SRC_PTR x12, x14
    add x14, x8, #2
    P34_SRC_PTR x13, x14
    zero {za0.d, za1.d, za2.d}
    // k = 0..4
    ld1d {z0.d}, p0/z, [x11]; ld1d {z1.d}, p0/z, [x12]; ld1d {z2.d}, p0/z, [x13]
    fmopa za0.d, p0/m, p0/m, z16.d, z0.d; fmopa za1.d, p0/m, p0/m, z16.d, z1.d; fmopa za2.d, p0/m, p0/m, z16.d, z2.d
    ld1d {z0.d}, p0/z, [x11, x19, lsl #3]; ld1d {z1.d}, p0/z, [x12, x19, lsl #3]; ld1d {z2.d}, p0/z, [x13, x19, lsl #3]
    fmopa za0.d, p0/m, p0/m, z17.d, z0.d; fmopa za1.d, p0/m, p0/m, z17.d, z1.d; fmopa za2.d, p0/m, p0/m, z17.d, z2.d
    ld1d {z0.d}, p0/z, [x11, x20, lsl #3]; ld1d {z1.d}, p0/z, [x12, x20, lsl #3]; ld1d {z2.d}, p0/z, [x13, x20, lsl #3]
    fmopa za0.d, p0/m, p0/m, z18.d, z0.d; fmopa za1.d, p0/m, p0/m, z18.d, z1.d; fmopa za2.d, p0/m, p0/m, z18.d, z2.d
    ld1d {z0.d}, p0/z, [x11, x21, lsl #3]; ld1d {z1.d}, p0/z, [x12, x21, lsl #3]; ld1d {z2.d}, p0/z, [x13, x21, lsl #3]
    fmopa za0.d, p0/m, p0/m, z19.d, z0.d; fmopa za1.d, p0/m, p0/m, z19.d, z1.d; fmopa za2.d, p0/m, p0/m, z19.d, z2.d
    ld1d {z0.d}, p0/z, [x11, x22, lsl #3]; ld1d {z1.d}, p0/z, [x12, x22, lsl #3]; ld1d {z2.d}, p0/z, [x13, x22, lsl #3]
    fmopa za0.d, p0/m, p0/m, z20.d, z0.d; fmopa za1.d, p0/m, p0/m, z20.d, z1.d; fmopa za2.d, p0/m, p0/m, z20.d, z2.d
    madd x11, x8, x23, x5
    add x13, x11, #200
    add x14, x11, #400
    P34_EXPORT_COL5 za0, x11
    P34_EXPORT_COL5 za1, x13
    P34_EXPORT_COL5 za2, x14
    b .Lp34_pt_next_row

.Lp34_pt_loop4:
    sub x10, x9, x8
    cmp x10, #4
    b.lo .Lp34_pt_loop1
    P34_SRC_PTR x11, x8
    add x14, x8, #1; P34_SRC_PTR x12, x14
    add x14, x8, #2; P34_SRC_PTR x13, x14
    add x14, x8, #3; P34_SRC_PTR x16, x14
    zero {za0.d, za1.d, za2.d, za3.d}
    ld1d {z0.d}, p0/z, [x11]; ld1d {z1.d}, p0/z, [x12]; ld1d {z2.d}, p0/z, [x13]; ld1d {z3.d}, p0/z, [x16]
    fmopa za0.d, p0/m, p0/m, z16.d, z0.d; fmopa za1.d, p0/m, p0/m, z16.d, z1.d; fmopa za2.d, p0/m, p0/m, z16.d, z2.d; fmopa za3.d, p0/m, p0/m, z16.d, z3.d
    ld1d {z0.d}, p0/z, [x11, x19, lsl #3]; ld1d {z1.d}, p0/z, [x12, x19, lsl #3]; ld1d {z2.d}, p0/z, [x13, x19, lsl #3]; ld1d {z3.d}, p0/z, [x16, x19, lsl #3]
    fmopa za0.d, p0/m, p0/m, z17.d, z0.d; fmopa za1.d, p0/m, p0/m, z17.d, z1.d; fmopa za2.d, p0/m, p0/m, z17.d, z2.d; fmopa za3.d, p0/m, p0/m, z17.d, z3.d
    ld1d {z0.d}, p0/z, [x11, x20, lsl #3]; ld1d {z1.d}, p0/z, [x12, x20, lsl #3]; ld1d {z2.d}, p0/z, [x13, x20, lsl #3]; ld1d {z3.d}, p0/z, [x16, x20, lsl #3]
    fmopa za0.d, p0/m, p0/m, z18.d, z0.d; fmopa za1.d, p0/m, p0/m, z18.d, z1.d; fmopa za2.d, p0/m, p0/m, z18.d, z2.d; fmopa za3.d, p0/m, p0/m, z18.d, z3.d
    ld1d {z0.d}, p0/z, [x11, x21, lsl #3]; ld1d {z1.d}, p0/z, [x12, x21, lsl #3]; ld1d {z2.d}, p0/z, [x13, x21, lsl #3]; ld1d {z3.d}, p0/z, [x16, x21, lsl #3]
    fmopa za0.d, p0/m, p0/m, z19.d, z0.d; fmopa za1.d, p0/m, p0/m, z19.d, z1.d; fmopa za2.d, p0/m, p0/m, z19.d, z2.d; fmopa za3.d, p0/m, p0/m, z19.d, z3.d
    ld1d {z0.d}, p0/z, [x11, x22, lsl #3]; ld1d {z1.d}, p0/z, [x12, x22, lsl #3]; ld1d {z2.d}, p0/z, [x13, x22, lsl #3]; ld1d {z3.d}, p0/z, [x16, x22, lsl #3]
    fmopa za0.d, p0/m, p0/m, z20.d, z0.d; fmopa za1.d, p0/m, p0/m, z20.d, z1.d; fmopa za2.d, p0/m, p0/m, z20.d, z2.d; fmopa za3.d, p0/m, p0/m, z20.d, z3.d
    madd x11, x8, x23, x5
    add x13, x11, #200
    add x14, x11, #400
    add x16, x11, #600
    P34_EXPORT_COL5 za0, x11
    P34_EXPORT_COL5 za1, x13
    P34_EXPORT_COL5 za2, x14
    P34_EXPORT_COL5 za3, x16
    add x8, x8, #4
    b .Lp34_pt_loop4

.Lp34_pt_loop1:
    cmp w8, w9
    b.hs .Lp34_pt_next_row
    P34_SRC_PTR x11, x8
    zero {za0.d}
    ld1d {z0.d}, p0/z, [x11];              fmopa za0.d, p0/m, p0/m, z16.d, z0.d
    ld1d {z0.d}, p0/z, [x11, x19, lsl #3]; fmopa za0.d, p0/m, p0/m, z17.d, z0.d
    ld1d {z0.d}, p0/z, [x11, x20, lsl #3]; fmopa za0.d, p0/m, p0/m, z18.d, z0.d
    ld1d {z0.d}, p0/z, [x11, x21, lsl #3]; fmopa za0.d, p0/m, p0/m, z19.d, z0.d
    ld1d {z0.d}, p0/z, [x11, x22, lsl #3]; fmopa za0.d, p0/m, p0/m, z20.d, z0.d
    madd x11, x8, x23, x5
    P34_EXPORT_COL5 za0, x11
    add x8, x8, #1
    b .Lp34_pt_loop1

.Lp34_pt_next_row:
    add x24, x24, #1
    b .Lp34_pt_row

.Lp34_pt_done:
    P34_PREP_RESTORE 0
.size sme_p34_pretransform_tri, .-sme_p34_pretransform_tri

// ============================================================================
// S5 Prepare: In-ZA 5x5x5 GEMM directly into SELL-4 AoSoA single stream!
// void sme_p34_build_sell4_tri(const SmeP34Sell4BuildArgs *args);
// For each slice s (4 contiguous inner cells c0..c0+3), for each edge e=0..deg-1:
//   4 blocks in za0..za3 (slot < 0 => zero block), exported interleaved:
//   lane 0..4: [dst+0]=za0v[lane], [dst+40]=za1v[lane], [dst+80]=za2v[lane], [dst+120]=za3v[lane]
// ============================================================================
.macro P34_SELL4_GEMM_ONE tile, dinv_ptr, slot_w
    tbnz \slot_w, #31, .Lp34_sg_skip\@
    sxtw x15, \slot_w
    madd x15, x15, x23, x4              // src_blk + 200 * slot
    ld1d {z0.d}, p0/z, [\dinv_ptr];              ld1d {z4.d}, p0/z, [x15];              fmopa \tile\().d, p0/m, p0/m, z0.d, z4.d
    ld1d {z1.d}, p0/z, [\dinv_ptr, x19, lsl #3]; ld1d {z5.d}, p0/z, [x15, x19, lsl #3]; fmopa \tile\().d, p0/m, p0/m, z1.d, z5.d
    ld1d {z2.d}, p0/z, [\dinv_ptr, x20, lsl #3]; ld1d {z6.d}, p0/z, [x15, x20, lsl #3]; fmopa \tile\().d, p0/m, p0/m, z2.d, z6.d
    ld1d {z3.d}, p0/z, [\dinv_ptr, x21, lsl #3]; ld1d {z7.d}, p0/z, [x15, x21, lsl #3]; fmopa \tile\().d, p0/m, p0/m, z3.d, z7.d
    ld1d {z0.d}, p0/z, [\dinv_ptr, x22, lsl #3]; ld1d {z4.d}, p0/z, [x15, x22, lsl #3]; fmopa \tile\().d, p0/m, p0/m, z0.d, z4.d
.Lp34_sg_skip\@:
.endm

.macro P34_SELL4_INTERLEAVED
    // k = 0
    ld1d {z0.d}, p0/z, [x24]; ld1d {z4.d}, p0/z, [x12]
    ld1d {z1.d}, p0/z, [x25]; ld1d {z5.d}, p0/z, [x13]
    ld1d {z2.d}, p0/z, [x26]; ld1d {z6.d}, p0/z, [x15]
    ld1d {z3.d}, p0/z, [x27]; ld1d {z7.d}, p0/z, [x16]
    fmopa za0.d, p0/m, p0/m, z0.d, z4.d
    fmopa za1.d, p0/m, p0/m, z1.d, z5.d
    fmopa za2.d, p0/m, p0/m, z2.d, z6.d
    fmopa za3.d, p0/m, p0/m, z3.d, z7.d
    // k = 1..4
    .irp reg,x19,x20,x21,x22
        ld1d {z0.d}, p0/z, [x24, \reg, lsl #3]; ld1d {z4.d}, p0/z, [x12, \reg, lsl #3]
        ld1d {z1.d}, p0/z, [x25, \reg, lsl #3]; ld1d {z5.d}, p0/z, [x13, \reg, lsl #3]
        ld1d {z2.d}, p0/z, [x26, \reg, lsl #3]; ld1d {z6.d}, p0/z, [x15, \reg, lsl #3]
        ld1d {z3.d}, p0/z, [x27, \reg, lsl #3]; ld1d {z7.d}, p0/z, [x16, \reg, lsl #3]
        fmopa za0.d, p0/m, p0/m, z0.d, z4.d
        fmopa za1.d, p0/m, p0/m, z1.d, z5.d
        fmopa za2.d, p0/m, p0/m, z2.d, z6.d
        fmopa za3.d, p0/m, p0/m, z3.d, z7.d
    .endr
.endm

.macro P35_STORE_F32
    // FCVT places each S result in the lower half of its original D lane.
    .irp lane,0,1,2,3,4
        mov w12, #\lane
        mov z0.d, p0/m, za0v.d[w12, 0]
        mov z1.d, p0/m, za1v.d[w12, 0]
        mov z2.d, p0/m, za2v.d[w12, 0]
        mov z3.d, p0/m, za3v.d[w12, 0]
        fcvt z0.s, p0/m, z0.d
        fcvt z1.s, p0/m, z1.d
        fcvt z2.s, p0/m, z2.d
        fcvt z3.s, p0/m, z3.d
        st1w {z0.d}, p0, [x6]
        st1w {z1.d}, p0, [x6, x19, lsl #2]
        st1w {z2.d}, p0, [x6, x20, lsl #2]
        st1w {z3.d}, p0, [x6, x21, lsl #2]
        add x6, x6, #80
    .endr
.endm

// Keep all columns of the four inverse blocks live across the slice's edges.
.macro P35_LOAD_INV dst, ptr, index=
    .ifnb \index
        ld1d {\dst\().d}, p0/z, [\ptr, \index, lsl #3]
    .else
        ld1d {\dst\().d}, p0/z, [\ptr]
    .endif
.endm

.macro P35_INVERSE_ROW a, b, c, d, index=
    P35_LOAD_INV \a, x24, \index
    P35_LOAD_INV \b, x25, \index
    P35_LOAD_INV \c, x26, \index
    P35_LOAD_INV \d, x27, \index
.endm

.macro P35_PACK_ROW a, b, c, d, index=
    P35_LOAD_INV z4, x12, \index
    P35_LOAD_INV z5, x13, \index
    P35_LOAD_INV z6, x15, \index
    P35_LOAD_INV z7, x16, \index
    fmopa za0.d, p0/m, p0/m, \a\().d, z4.d
    fmopa za1.d, p0/m, p0/m, \b\().d, z5.d
    fmopa za2.d, p0/m, p0/m, \c\().d, z6.d
    fmopa za3.d, p0/m, p0/m, \d\().d, z7.d
.endm

.global sme_p34_build_sell4_tri
.type sme_p34_build_sell4_tri,%function
sme_p34_build_sell4_tri:
    P34_PREP_SAVE
#if CFD_SME_P34_FP32
    ldr x28, [x0, #P34B_FP32]
#endif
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
    cbz x0, .Lp34_bs4_done
.Lp34_bs4_slice:
    ldr w7, [x1], #4                    // c0
    ldr w14, [x2], #4                   // deg
    cbz w14, .Lp34_bs4_next_slice
    madd x24, x7, x23, x3               // dinv[c0]
    add x25, x24, #200                  // dinv[c1]
    add x26, x24, #400                  // dinv[c2]
    add x27, x24, #600                  // dinv[c3]
#if CFD_SME_P35_PREP_REUSE_INV
    P35_INVERSE_ROW z8, z9, z10, z11
    P35_INVERSE_ROW z12, z13, z14, z15, x19
    P35_INVERSE_ROW z16, z17, z18, z19, x20
    P35_INVERSE_ROW z20, z21, z22, z23, x21
    P35_INVERSE_ROW z24, z25, z26, z27, x22
#endif
.Lp34_bs4_edge:
    ldp w8, w9, [x5]
    ldp w10, w11, [x5, #8]
    add x5, x5, #16
    zero {za0.d, za1.d, za2.d, za3.d}
    // Interleave all 4 tiles when all 4 slots are valid (97%+ of edges!)
    orr w13, w8, w9
    orr w13, w13, w10
    orr w13, w13, w11
    tbnz w13, #31, .Lp34_bs4_padded
    sxtw x12, w8;  madd x12, x12, x23, x4
    sxtw x13, w9;  madd x13, x13, x23, x4
    sxtw x15, w10; madd x15, x15, x23, x4
    sxtw x16, w11; madd x16, x16, x23, x4
#if CFD_SME_P35_PREP_REUSE_INV
    P35_PACK_ROW z8, z9, z10, z11
    P35_PACK_ROW z12, z13, z14, z15, x19
    P35_PACK_ROW z16, z17, z18, z19, x20
    P35_PACK_ROW z20, z21, z22, z23, x21
    P35_PACK_ROW z24, z25, z26, z27, x22
#else
    P34_SELL4_INTERLEAVED
#endif
    b .Lp34_bs4_export
.Lp34_bs4_padded:
    P34_SELL4_GEMM_ONE za0, x24, w8
    P34_SELL4_GEMM_ONE za1, x25, w9
    P34_SELL4_GEMM_ONE za2, x26, w10
    P34_SELL4_GEMM_ONE za3, x27, w11
.Lp34_bs4_export:
#if CFD_SME_P34_FP32
    cbnz x28, .Lp35_bs4_store_f32
#endif
    .irp lane,0,1,2,3,4
        mov w12, #\lane
        st1d {za0v.d[w12, 0]}, p0, [x6]
        st1d {za1v.d[w12, 0]}, p0, [x6, x19, lsl #3]
        st1d {za2v.d[w12, 0]}, p0, [x6, x20, lsl #3]
        st1d {za3v.d[w12, 0]}, p0, [x6, x21, lsl #3]
        add x6, x6, #160
    .endr
#if CFD_SME_P34_FP32
    b .Lp34_bs4_edge_done
.Lp35_bs4_store_f32:
    P35_STORE_F32
.Lp34_bs4_edge_done:
#endif
    subs w14, w14, #1
    b.ne .Lp34_bs4_edge
.Lp34_bs4_next_slice:
    subs x0, x0, #1
    b.ne .Lp34_bs4_slice
.Lp34_bs4_done:
    P34_PREP_RESTORE 0
.size sme_p34_build_sell4_tri, .-sme_p34_build_sell4_tri


// Keep the four inverse blocks in registers over a slice. The source-slot
// batch is cache bounded and padding reads a single shared block of zeros.
.global sme_p34_build_sell4_direct
.type sme_p34_build_sell4_direct,%function
sme_p34_build_sell4_direct:
    P34_PREP_SAVE
    mov x28, x0
    ldr x1, [x28, #P34B_SLICE_CELL]
    ldr x2, [x28, #P34B_SLICE_DEG]
    ldr x3, [x28, #P34B_DINV]
    ldr x4, [x28, #P34B_SRC_BLK]
    ldr x5, [x28, #P34B_EDGE_SLOTS]
    ldr x6, [x28, #P34B_DST_BLK]
    ldr x0, [x28, #P34B_N_SLICES]
    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200
    adrp x17, .Lp35_zero_block
    add x17, x17, :lo12:.Lp35_zero_block
    cbz x0, .Ldirect_done
.Ldirect_slice:
    ldr w7, [x1], #4
    ldr w14, [x2], #4
    cbz w14, .Ldirect_next
    madd x24, x7, x23, x3
    add x25, x24, #200
    add x26, x24, #400
    add x27, x24, #600
    P35_INVERSE_ROW z8, z9, z10, z11
    P35_INVERSE_ROW z12, z13, z14, z15, x19
    P35_INVERSE_ROW z16, z17, z18, z19, x20
    P35_INVERSE_ROW z20, z21, z22, z23, x21
    P35_INVERSE_ROW z24, z25, z26, z27, x22
.Ldirect_edge:
    ldp w8, w9, [x5]
    ldp w10, w11, [x5, #8]
    add x5, x5, #16
    zero {za0.d, za1.d, za2.d, za3.d}
    madd x12, x8, x23, x4
    madd x13, x9, x23, x4
    madd x15, x10, x23, x4
    madd x16, x11, x23, x4
    orr w7, w8, w9
    orr w7, w7, w10
    orr w7, w7, w11
    tbz w7, #31, .Ldirect_multiply
    cmn w8, #1
    csel x12, x17, x12, eq
    cmn w9, #1
    csel x13, x17, x13, eq
    cmn w10, #1
    csel x15, x17, x15, eq
    cmn w11, #1
    csel x16, x17, x16, eq
.Ldirect_multiply:
    P35_PACK_ROW z8, z9, z10, z11
    P35_PACK_ROW z12, z13, z14, z15, x19
    P35_PACK_ROW z16, z17, z18, z19, x20
    P35_PACK_ROW z20, z21, z22, z23, x21
    P35_PACK_ROW z24, z25, z26, z27, x22
    ldr x15, [x28, #P34B_FP32]
    cbnz x15, .Ldirect_store_f32
    .irp lane,0,1,2,3,4
        mov w12, #\lane
        st1d {za0v.d[w12, 0]}, p0, [x6]
        st1d {za1v.d[w12, 0]}, p0, [x6, x19, lsl #3]
        st1d {za2v.d[w12, 0]}, p0, [x6, x20, lsl #3]
        st1d {za3v.d[w12, 0]}, p0, [x6, x21, lsl #3]
        add x6, x6, #160
    .endr
    b .Ldirect_edge_done
.Ldirect_store_f32:
    P35_STORE_F32
.Ldirect_edge_done:
    subs w14, w14, #1
    b.ne .Ldirect_edge
.Ldirect_next:
    subs x0, x0, #1
    b.ne .Ldirect_slice
.Ldirect_done:
    P34_PREP_RESTORE 0
.size sme_p34_build_sell4_direct, .-sme_p34_build_sell4_direct

.pushsection .rodata
.balign 64
.Lp35_zero_block:
    .zero 200
.popsection

// Validate packed FP32 words by exponent before admitting them to the solve.
.global sve_p34_fp32_finite
.type sve_p34_fp32_finite,%function
sve_p34_fp32_finite:
    mov x2, #0
    mov w3, #0x7f800000
    dup z1.s, w3
.Lp34_finite_loop:
    whilelo p0.s, x2, x1
    b.none .Lp34_finite_yes
    ld1w {z0.s}, p0/z, [x0, x2, lsl #2]
    and z0.d, z0.d, #0x7f8000007f800000
    cmpeq p1.s, p0/z, z0.s, z1.s
    ptest p0, p1.b
    b.ne .Lp34_finite_no
    incw x2
    b .Lp34_finite_loop
.Lp34_finite_yes:
    mov w0, #1
    ret
.Lp34_finite_no:
    mov w0, #0
    ret
.size sve_p34_fp32_finite, .-sve_p34_fp32_finite

// ============================================================================
// Single-pass transpose-free SVE exact FP64 residual: r = b - (D + L + U) * x
// void sve_p34_exact_residual(const SmeP34ExactResArgs *args);
// Non-streaming SVE! Zero transpose, zero p->diagonal needed.
// ============================================================================
.macro P34_SVE_ROWMAJOR_ACC blk_ptr, x_reg
    ld1d {z1.d}, p0/z, [\blk_ptr]
    ld1d {z2.d}, p0/z, [\blk_ptr, x19, lsl #3]
    ld1d {z3.d}, p0/z, [\blk_ptr, x20, lsl #3]
    ld1d {z4.d}, p0/z, [\blk_ptr, x21, lsl #3]
    ld1d {z5.d}, p0/z, [\blk_ptr, x22, lsl #3]
    fmla z10.d, p0/m, z1.d, \x_reg\().d
    fmla z11.d, p0/m, z2.d, \x_reg\().d
    fmla z12.d, p0/m, z3.d, \x_reg\().d
    fmla z13.d, p0/m, z4.d, \x_reg\().d
    fmla z14.d, p0/m, z5.d, \x_reg\().d
.endm

.global sve_p34_exact_residual
.type sve_p34_exact_residual,%function
sve_p34_exact_residual:
    stp x19, x20, [sp, #-144]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp d8,  d9,  [sp, #80]
    stp d10, d11, [sp, #96]
    stp d12, d13, [sp, #112]
    stp d14, d15, [sp, #128]

    mov x28, x0                         // args
    ldr x0,  [x28, #P34R_CELLS]
    ldr x1,  [x28, #P34R_D_RAW]
    ldr x2,  [x28, #P34R_D_SLOTS]
    ldr x3,  [x28, #P34R_RHS]
    ldr x4,  [x28, #P34R_X]
    ldr x5,  [x28, #P34R_R_OUT]
    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200
    ptrue p0.d, vl5
    dup z24.d, #0                       // running absmax
    dup z25.d, #0                       // running sumsq

    mov x24, #0                         // cell i
.Lp34_er_row:
    cmp x24, x0
    b.hs .Lp34_er_done

    dup z10.d, #0
    dup z11.d, #0
    dup z12.d, #0
    dup z13.d, #0
    dup z14.d, #0

    // 1. Diagonal D[slot(i)] * x[i]
    add x6, x24, x24, lsl #2
    add x7, x4, x6, lsl #3              // x + 40*i
    ld1d {z0.d}, p0/z, [x7]
    mov x8, x24
    cbz x2, .Lp34_er_d_noslot
    ldr w8, [x2, x24, lsl #2]
.Lp34_er_d_noslot:
    madd x8, x8, x23, x1
    P34_SVE_ROWMAJOR_ACC x8, z0

    // 2. Lower L[i] * x[col]
    ldr x9,  [x28, #P34R_L_ROW]
    ldr w10, [x9, x24, lsl #2]
    add x11, x24, #1
    ldr w11, [x9, x11, lsl #2]
    cmp w10, w11
    b.hs .Lp34_er_upper
    ldr x12, [x28, #P34R_L_COL]
    ldr x13, [x28, #P34R_L_RAW]
    ldr x14, [x28, #P34R_L_SLOTS]
.Lp34_er_l_loop:
    ldr w15, [x12, x10, lsl #2]
    add x15, x15, x15, lsl #2
    add x15, x4, x15, lsl #3
    ld1d {z0.d}, p0/z, [x15]
    mov x16, x10
    cbz x14, .Lp34_er_l_noslot
    ldr w16, [x14, x10, lsl #2]
.Lp34_er_l_noslot:
    madd x16, x16, x23, x13
    P34_SVE_ROWMAJOR_ACC x16, z0
    add x10, x10, #1
    cmp w10, w11
    b.lo .Lp34_er_l_loop

    // 3. Upper U[cells - 1 - i] * x[col]
.Lp34_er_upper:
    sub x25, x0, x24
    sub x25, x25, #1
    ldr x9,  [x28, #P34R_U_ROW]
    ldr w10, [x9, x25, lsl #2]
    add x11, x25, #1
    ldr w11, [x9, x11, lsl #2]
    cmp w10, w11
    b.hs .Lp34_er_store
    ldr x12, [x28, #P34R_U_COL]
    ldr x13, [x28, #P34R_U_RAW]
    ldr x14, [x28, #P34R_U_SLOTS]
.Lp34_er_u_loop:
    ldr w15, [x12, x10, lsl #2]
    add x15, x15, x15, lsl #2
    add x15, x4, x15, lsl #3
    ld1d {z0.d}, p0/z, [x15]
    mov x16, x10
    cbz x14, .Lp34_er_u_noslot
    ldr w16, [x14, x10, lsl #2]
.Lp34_er_u_noslot:
    madd x16, x16, x23, x13
    P34_SVE_ROWMAJOR_ACC x16, z0
    add x10, x10, #1
    cmp w10, w11
    b.lo .Lp34_er_u_loop

.Lp34_er_store:
    faddv d10, p0, z10.d
    faddv d11, p0, z11.d
    faddv d12, p0, z12.d
    faddv d13, p0, z13.d
    faddv d14, p0, z14.d
    add x7, x3, x6, lsl #3              // rhs + 40*i
    add x8, x5, x6, lsl #3              // r_out + 40*i
    ldp d0, d1, [x7, #0]
    ldp d2, d3, [x7, #16]
    ldr d4,     [x7, #32]
    fsub d0, d0, d10
    fsub d1, d1, d11
    fsub d2, d2, d12
    fsub d3, d3, d13
    fsub d4, d4, d14
    stp d0, d1, [x8, #0]
    stp d2, d3, [x8, #16]
    str d4,     [x8, #32]
    ld1d {z0.d}, p0/z, [x8]
    fabs z1.d, p0/m, z0.d
    fmax z24.d, p0/m, z24.d, z1.d
    fmla z25.d, p0/m, z0.d, z0.d

    add x24, x24, #1
    b .Lp34_er_row

.Lp34_er_done:
    fmaxv d0, p0, z24.d
    faddv d1, p0, z25.d
    ldr x6, [x28, #P34R_NORM_OUT]
    stp d0, d1, [x6]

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
.size sve_p34_exact_residual, .-sve_p34_exact_residual

// Read the verified original CSR snapshot from start to finish. Each row's
// diagonal and both triangles are contiguous and share a single matrix stream.
.global sve_p34_exact_residual_raw
.type sve_p34_exact_residual_raw,%function
sve_p34_exact_residual_raw:
    ldr x8, [sp]                         // norm output
    stp x19, x20, [sp, #-160]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp d8,  d9,  [sp, #80]
    stp d10, d11, [sp, #96]
    stp d12, d13, [sp, #112]
    stp d14, d15, [sp, #128]
    str x8, [sp, #144]

    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    ptrue p0.d, vl5
    dup z24.d, #0
    dup z25.d, #0
    mov x24, #0
    mov x10, #0
    ldr w26, [x1, x0, lsl #2]
.Lp35_raw_row:
    cmp x24, x0
    b.hs .Lp35_raw_done
    dup z10.d, #0
    dup z11.d, #0
    dup z12.d, #0
    dup z13.d, #0
    dup z14.d, #0
    add x11, x24, #1
    ldr w11, [x1, x11, lsl #2]
.Lp35_raw_block:
    cmp x10, x11
    b.hs .Lp35_raw_reduce
    // Prefetch matrix only. Its next sequential addresses are known before
    // the x lookup and span four cache lines at most.
    add x9, x10, #6
    cmp x9, x26
    b.hs .Lp35_raw_load
    prfm pldl2strm, [x3, #1200]
    prfm pldl2strm, [x3, #1328]
.Lp35_raw_load:
    ldr w15, [x2, x10, lsl #2]
    add x15, x15, x15, lsl #2
    add x15, x6, x15, lsl #3
    ld1d {z0.d}, p0/z, [x15]
    P34_SVE_ROWMAJOR_ACC x3, z0
    add x3, x3, #200
    add x10, x10, #1
    b .Lp35_raw_block
.Lp35_raw_reduce:
    faddv d10, p0, z10.d
    faddv d11, p0, z11.d
    faddv d12, p0, z12.d
    faddv d13, p0, z13.d
    faddv d14, p0, z14.d
    ldr w12, [x4, x24, lsl #2]
    add x12, x12, x12, lsl #2
    add x16, x5, x12, lsl #3
    add x17, x7, x12, lsl #3
    ldp d0, d1, [x16]
    ldp d2, d3, [x16, #16]
    ldr d4, [x16, #32]
    fsub d0, d0, d10
    fsub d1, d1, d11
    fsub d2, d2, d12
    fsub d3, d3, d13
    fsub d4, d4, d14
    stp d0, d1, [x17]
    stp d2, d3, [x17, #16]
    str d4, [x17, #32]
    ld1d {z0.d}, p0/z, [x17]
    fabs z1.d, p0/m, z0.d
    fmax z24.d, p0/m, z24.d, z1.d
    fmla z25.d, p0/m, z0.d, z0.d
    add x24, x24, #1
    b .Lp35_raw_row
.Lp35_raw_done:
    fmaxv d0, p0, z24.d
    faddv d1, p0, z25.d
    ldr x8, [sp, #144]
    stp d0, d1, [x8]
    ldp d8,  d9,  [sp, #80]
    ldp d10, d11, [sp, #96]
    ldp d12, d13, [sp, #112]
    ldp d14, d15, [sp, #128]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #160
    ret
.size sve_p34_exact_residual_raw, .-sve_p34_exact_residual_raw


.section .note.GNU-stack,"",%progbits

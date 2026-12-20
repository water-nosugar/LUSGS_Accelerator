#if CFD_P15
#if P15_FUTURE < 0 || P15_FUTURE > 12
#error Invalid column lookahead for the 48-word guard
#endif
.set p15_active, 0
#if CFD_P17
.set p17_lead, P15_FUTURE
.set p17_scaled, 0
.set p17_dual, 0
.set p17_b1, 0
#else
#define p17_lead P15_FUTURE
#endif
#endif
// Shared FP64 B=1 operations for Solve and the fused first forward.
.macro P34_LOAD_SELL z, base, index=
#if CFD_SME_P34_FP32
    .ifnb \index
        ld1w {\z\().d}, p0/z, [\base, \index, lsl #2]
    .else
        ld1w {\z\().d}, p0/z, [\base]
    .endif
    fcvt \z\().d, p0/m, \z\().s
#else
    .ifnb \index
        ld1d {\z\().d}, p0/z, [\base, \index, lsl #3]
    .else
        ld1d {\z\().d}, p0/z, [\base]
    .endif
#endif
.endm

.macro P34_TAIL_PTR edge, base
#if CFD_SME_P34_FP32
    mov x12, #100
    madd x12, \edge, x12, \base
#else
    madd x12, \edge, x23, \base
#endif
.endm

.macro P34_CSR_DRAIN_B1 tile, idx, end, col_base, blk_base, vec_base
.Lp34_db1_\@:
    cmp \idx, \end
    b.hs .Lp34_db1_done_\@
    ldr w17, [\col_base, \idx, lsl #2]
    lsl x17, x17, #3
    ld1d {z2.d}, p0/z, [\vec_base, x17, lsl #3]
    P34_TAIL_PTR \idx, \blk_base
    P34_LOAD_SELL z0, x12;              fmops \tile\().d, p0/m, p1/m, z0.d, z2.d
    P34_LOAD_SELL z0, x12, x19; dup z1.d, z2.d[1]; fmops \tile\().d, p0/m, p1/m, z0.d, z1.d
    P34_LOAD_SELL z0, x12, x20; dup z1.d, z2.d[2]; fmops \tile\().d, p0/m, p1/m, z0.d, z1.d
    P34_LOAD_SELL z0, x12, x21; dup z1.d, z2.d[3]; fmops \tile\().d, p0/m, p1/m, z0.d, z1.d
    P34_LOAD_SELL z0, x12, x22; dup z1.d, z2.d[4]; fmops \tile\().d, p0/m, p1/m, z0.d, z1.d
    add \idx, \idx, #1
    b .Lp34_db1_\@
.Lp34_db1_done_\@:
.endm

.macro P34_DINV1_FMOPA tile
    ld1d {z0.d}, p0/z, [x8];              fmopa \tile\().d, p0/m, p1/m, z0.d, z4.d
    ld1d {z0.d}, p0/z, [x8, x19, lsl #3]; dup z8.d, z4.d[1]; fmopa \tile\().d, p0/m, p1/m, z0.d, z8.d
    ld1d {z0.d}, p0/z, [x8, x20, lsl #3]; dup z8.d, z4.d[2]; fmopa \tile\().d, p0/m, p1/m, z0.d, z8.d
    ld1d {z0.d}, p0/z, [x8, x21, lsl #3]; dup z8.d, z4.d[3]; fmopa \tile\().d, p0/m, p1/m, z0.d, z8.d
    ld1d {z0.d}, p0/z, [x8, x22, lsl #3]; dup z8.d, z4.d[4]; fmopa \tile\().d, p0/m, p1/m, z0.d, z8.d
.endm

.macro P34_SELL4_STEP_B1 t0, t1, t2, t3, col_ptr, blk_ptr, vec_base
    P34_SELL4_NEIGHBORS \col_ptr, \vec_base, z4, z5, z6, z7
#if CFD_P17B && P17B_COL
    .if .Lp17_pipe
    P17B_PRODUCT \t0, \t1, \t2, \t3, \col_ptr, \blk_ptr, \vec_base, z4, z5, z6, z7
    .else
#endif
    P34_SELL4_PRODUCT \t0, \t1, \t2, \t3, \blk_ptr, z4, z5, z6, z7
#if CFD_P17B && P17B_COL
    .endif
#endif
.endm

.macro P34_SELL4_NEIGHBORS col_ptr, vec_base, v0, v1, v2, v3
    P34_SELL4_INDICES \col_ptr, \vec_base
    P34_SELL4_VECTORS \vec_base, \v0, \v1, \v2, \v3
.endm

.macro P34_SELL4_INDICES col_ptr, vec_base
#if P15_FUTURE
    .if p15_active
    // Phase 15 pads both column streams, including without C3. Four
    // hints do not consume a neighbour or advance the stream.
    ldp w12, w13, [\col_ptr, #(p17_lead*16)]
    ldp w14, w15, [\col_ptr, #(p17_lead*16+8)]
    .irp reg,12,13,14,15
#if CFD_P17
    .if p17_scaled
    prfm pldl1keep, [\vec_base, x\reg, lsl #3]
    .else
#endif
    lsl x\reg, x\reg, #6
    prfm pldl1keep, [\vec_base, x\reg]
#if CFD_P17
    .endif
#endif
    .endr
    .endif
#endif
#if P15_SHORT
    .if p15_active
    ldp w12, w13, [\col_ptr]
    ldp w14, w15, [\col_ptr, #8]
    add \col_ptr, \col_ptr, #16
    .else
#endif
    ldp x12, x14, [\col_ptr], #16
    lsr x13, x12, #32
    mov w12, w12
    lsr x15, x14, #32
    mov w14, w14
#if P15_SHORT
    .endif
#endif
#if CFD_P17
    .if !p17_scaled
#endif
    lsl x12, x12, #3
    lsl x13, x13, #3
    lsl x14, x14, #3
    lsl x15, x15, #3
#if CFD_P17
    .endif
#endif
.endm

.macro P34_SELL4_VECTORS vec_base, v0, v1, v2, v3
    ld1d {\v0\().d}, p0/z, [\vec_base, x12, lsl #3]
    ld1d {\v1\().d}, p0/z, [\vec_base, x13, lsl #3]
    ld1d {\v2\().d}, p0/z, [\vec_base, x14, lsl #3]
    ld1d {\v3\().d}, p0/z, [\vec_base, x15, lsl #3]
.endm

.set p13_pair, 0
.macro P34_SELL4_LOAD_PAIR blk_ptr, lane, lo, hi
#if P15_MATRIX
    .if p15_active
#if CFD_P17
    .if p17_dual
    prfm pldl1keep, [\blk_ptr, #(P15_MATRIX+80*\lane)]
    .else
#endif
    prfm pldl1keep, [\blk_ptr, #P15_MATRIX]
#if CFD_P17
    .endif
#endif
    .endif
#endif
#if CFD_P17
    // x17 is dead within a SELL group. Keep x5 unchanged for all five
    // columns, including the split pair at offsets 160 and 200.
    .if p17_dual
        .if \lane == 0
            add x17, \blk_ptr, #200
            ld1d {\lo\().d}, p0/z, [\blk_ptr]
            ld1d {\hi\().d}, p0/z, [\blk_ptr, x19, lsl #3]
        .elseif \lane == 1
            ld1d {\lo\().d}, p0/z, [\blk_ptr, x20, lsl #3]
            ld1d {\hi\().d}, p0/z, [\blk_ptr, x21, lsl #3]
        .elseif \lane == 2
            ld1d {\lo\().d}, p0/z, [\blk_ptr, x22, lsl #3]
            ld1d {\hi\().d}, p0/z, [x17]
        .elseif \lane == 3
            ld1d {\lo\().d}, p0/z, [x17, x19, lsl #3]
            ld1d {\hi\().d}, p0/z, [x17, x20, lsl #3]
        .else
            ld1d {\lo\().d}, p0/z, [x17, x21, lsl #3]
            ld1d {\hi\().d}, p0/z, [x17, x22, lsl #3]
        .endif
    .else
#endif
    // Two 40-byte groups, each low/high word pair shares a row index.
    ld1d {\lo\().d}, p0/z, [\blk_ptr]
    ld1d {\hi\().d}, p0/z, [\blk_ptr, x19, lsl #3]
#if CFD_P17
    .endif
#endif
.endm

.macro P34_SELL4_COLUMN blk_ptr, lane=0
    .if p13_pair
    P34_SELL4_LOAD_PAIR \blk_ptr, \lane, z12, z13
    fcvt z0.d, p0/m, z12.s
    fcvt z2.d, p0/m, z13.s
    fcvtlt z1.d, p0/m, z12.s
    fcvtlt z3.d, p0/m, z13.s
    .else
    P34_LOAD_SELL z0, \blk_ptr
    P34_LOAD_SELL z1, \blk_ptr, x19
    P34_LOAD_SELL z2, \blk_ptr, x20
    P34_LOAD_SELL z3, \blk_ptr, x21
    .endif
    #if CFD_SME_P34_FP32
#if CFD_P17
    .if p17_dual
        .if \lane == 4
        add \blk_ptr, \blk_ptr, #400
        .endif
    .else
#endif
    add \blk_ptr, \blk_ptr, #80
#if CFD_P17
    .endif
#endif
#else
    add \blk_ptr, \blk_ptr, #160
#endif
.endm

.macro P34_SELL4_PRODUCT t0, t1, t2, t3, blk_ptr, v0, v1, v2, v3
    P34_SELL4_COLUMN \blk_ptr
    fmops \t0\().d, p0/m, p1/m, z0.d, \v0\().d
    fmops \t1\().d, p0/m, p1/m, z1.d, \v1\().d
    fmops \t2\().d, p0/m, p1/m, z2.d, \v2\().d
    fmops \t3\().d, p0/m, p1/m, z3.d, \v3\().d
    .irp lane,1,2,3,4
        P34_SELL4_COLUMN \blk_ptr, \lane
        dup z8.d,  \v0\().d[\lane]
        dup z9.d,  \v1\().d[\lane]
        dup z10.d, \v2\().d[\lane]
        dup z11.d, \v3\().d[\lane]
        fmops \t0\().d, p0/m, p1/m, z0.d, z8.d
        fmops \t1\().d, p0/m, p1/m, z1.d, z9.d
        fmops \t2\().d, p0/m, p1/m, z2.d, z10.d
        fmops \t3\().d, p0/m, p1/m, z3.d, z11.d
    .endr
.endm

.macro P34_FWD_STORE4 t0, t1, t2, t3, log_off
    mov w12, wzr
    mov z0.d, p0/m, \t0\()v.d[w12, 0]
    mov z1.d, p0/m, \t1\()v.d[w12, 0]
    mov z2.d, p0/m, \t2\()v.d[w12, 0]
    mov z3.d, p0/m, \t3\()v.d[w12, 0]
    add x16, x26, \log_off
    st1d {z0.d}, p0, [x16]
    add x16, x16, #64
    st1d {z1.d}, p0, [x16]
    add x16, x16, #64
    st1d {z2.d}, p0, [x16]
    add x16, x16, #64
    st1d {z3.d}, p0, [x16]
.endm

#if CFD_P17B
#include "cfd_bsr_sme_p17b_pipe.inc"
#endif
.macro P34_SELL4_SLICE_B1 t0, t1, t2, t3, deg_w, col_ptr, blk_ptr, vec_base
    cmp \deg_w, #3
    b.ne .Lp34_s5b1_gen_\@
#if CFD_P17B && P17B_EDGE
    .if .Lp17_pipe
    P17B_THREE \t0, \t1, \t2, \t3, \col_ptr, \blk_ptr, \vec_base
    .else
#endif
    P34_SELL4_STEP_B1 \t0, \t1, \t2, \t3, \col_ptr, \blk_ptr, \vec_base
    P34_SELL4_STEP_B1 \t0, \t1, \t2, \t3, \col_ptr, \blk_ptr, \vec_base
    P34_SELL4_STEP_B1 \t0, \t1, \t2, \t3, \col_ptr, \blk_ptr, \vec_base
#if CFD_P17B && P17B_EDGE
    .endif
#endif
    b .Lp34_s5b1_end_\@
.Lp34_s5b1_gen_\@:
    cbz \deg_w, .Lp34_s5b1_end_\@
.Lp34_s5b1_lp_\@:
    P34_SELL4_STEP_B1 \t0, \t1, \t2, \t3, \col_ptr, \blk_ptr, \vec_base
    subs \deg_w, \deg_w, #1
    b.ne .Lp34_s5b1_lp_\@
.Lp34_s5b1_end_\@:
.endm

#ifdef CFD_SME_P8_KERNEL
// Save Dinv*rhs before the first lower product changes ZA.
// The caller-provided contiguous output is dead until the final unpack.
.macro P8_SAVE_G4 base, cell, a, b, c, d
#if P22_G == 2 && P22_PREP
    .if p15_t8
    mov x15,#20
    .else
    mov x15,#40
    .endif
#else
    mov x15,#40
#endif
    madd x15, \cell, x15, \base
    mov w12, wzr
    mov z0.d, p0/m, \a\()v.d[w12, 0]
    mov z1.d, p0/m, \b\()v.d[w12, 0]
    mov z2.d, p0/m, \c\()v.d[w12, 0]
    mov z3.d, p0/m, \d\()v.d[w12, 0]
#if P22_G == 2 && P22_PREP
    .if p15_t8
    fcvt z0.s,p0/m,z0.d
    st1w {z0.d}, p0, [x15]
    fcvt z1.s,p0/m,z1.d
    st1w {z1.d}, p0, [x15, x19, lsl #2]
    fcvt z2.s,p0/m,z2.d
    st1w {z2.d}, p0, [x15, x20, lsl #2]
    fcvt z3.s,p0/m,z3.d
    st1w {z3.d}, p0, [x15, x21, lsl #2]
    .else
#endif
    st1d {z0.d}, p0, [x15]
    st1d {z1.d}, p0, [x15, x19, lsl #3]
    st1d {z2.d}, p0, [x15, x20, lsl #3]
    st1d {z3.d}, p0, [x15, x21, lsl #3]
#if P22_G == 2 && P22_PREP
    .endif
#endif
.endm

.macro P8_SAVE_G1 base, cell
#if P22_G == 2 && P22_PREP
    .if p15_t8
    mov x15,#20
    .else
    mov x15,#40
    .endif
#else
    mov x15,#40
#endif
    madd x15, \cell, x15, \base
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
#if P22_G == 2 && P22_PREP
    .if p15_t8
    fcvt z0.s,p0/m,z0.d
    st1w {z0.d}, p0, [x15]
    .else
#endif
    st1d {z0.d}, p0, [x15]
#if P22_G == 2 && P22_PREP
    .endif
#endif
.endm
#endif

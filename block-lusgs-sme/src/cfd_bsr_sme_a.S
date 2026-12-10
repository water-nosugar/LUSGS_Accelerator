// SPDX-License-Identifier: BSD-3-Clause
// Route A Pure-FP64 Arm SME residual kernels (Streaming Mode + ZA):
// - Pass 1 (sme_a_res_dl): 4-tile fused (D + L) forward sequential (zero memcpy!)
// - Pass 2 (sme_a_res_u_norm): 4-tile U forward physical + fused absmax & sumsq
.text

.macro SMEA_DRAIN_EDGES tile, idx, end, col_base, blk_base, vec_base
.Lsmea_drain_\@:
    cmp \idx, \end
    b.hs .Lsmea_drain_done_\@
    ldr w17, [\col_base, \idx, lsl #2]
    add x17, x17, x17, lsl #2
    add x17, \vec_base, x17, lsl #3
    ld1d {z2.d}, p0/z, [x17]
    madd x16, \idx, x23, \blk_base
    .irp lane,0,1,2,3,4
        ld1d {z0.d}, p0/z, [x16]
        dup z1.d, z2.d[\lane]
        fmops \tile\().d, p0/m, p1/m, z0.d, z1.d
        .if \lane < 4
            add x16, x16, #40
        .endif
    .endr
    add \idx, \idx, #1
    b .Lsmea_drain_\@
.Lsmea_drain_done_\@:
.endm

.macro SMEA_MVM4_STEP col_base, blk_base, vec_base
    ldr w12, [\col_base, x8,  lsl #2]
    ldr w13, [\col_base, x9,  lsl #2]
    ldr w14, [\col_base, x10, lsl #2]
    ldr w15, [\col_base, x11, lsl #2]
    add x12, x12, x12, lsl #2
    add x13, x13, x13, lsl #2
    add x14, x14, x14, lsl #2
    add x15, x15, x15, lsl #2
    add x12, \vec_base, x12, lsl #3
    add x13, \vec_base, x13, lsl #3
    add x14, \vec_base, x14, lsl #3
    add x15, \vec_base, x15, lsl #3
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
        dup z8.d,  z4.d[\lane]
        dup z9.d,  z5.d[\lane]
        dup z10.d, z6.d[\lane]
        dup z11.d, z7.d[\lane]
        fmops za0.d, p0/m, p1/m, z0.d, z8.d
        fmops za1.d, p0/m, p1/m, z1.d, z9.d
        fmops za2.d, p0/m, p1/m, z2.d, z10.d
        fmops za3.d, p0/m, p1/m, z3.d, z11.d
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

// Pass 1: 4-tile fused (D + L) forward sequential residual (zero memcpy!):
// x0: cells, x1: diag_col, x2: l_row, x3: l_col, x4: l_blocks,
// x5: rhs, x6: x, x7: r.
.global sme_a_res_dl
.type sme_a_res_dl,%function
sme_a_res_dl:
    sub sp, sp, #176
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp d8,  d9,  [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]

    smstart
    ptrue p0.d, vl5
    ptrue p1.d, vl1

    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x23, #200
    mov x24, #0                         // cell i
    mov x25, x5                         // rhs_ptr
    mov x26, x6                         // x_i_ptr (advances by 160/40)
    mov x27, x7                         // r_ptr
    mov x28, x1                         // diag_ptr

    cmp x0, #4
    b.lo .Lsmadl_tail
    sub x29, x0, #4
.Lsmadl_loop4:
    cmp x24, x29
    b.hi .Lsmadl_tail

    // 1. Load rhs[i..i+3] into za0..za3
    ld1d {z0.d}, p0/z, [x25]
    ld1d {z1.d}, p0/z, [x25, x19, lsl #3]
    ld1d {z2.d}, p0/z, [x25, x20, lsl #3]
    ld1d {z3.d}, p0/z, [x25, x21, lsl #3]
    mov w12, wzr
    mov za0v.d[w12, 0], p0/m, z0.d
    mov za1v.d[w12, 0], p0/m, z1.d
    mov za2v.d[w12, 0], p0/m, z2.d
    mov za3v.d[w12, 0], p0/m, z3.d

    // 2. Subtract D[i..i+3] * x[i..i+3]
    ld1d {z4.d}, p0/z, [x26]
    ld1d {z5.d}, p0/z, [x26, x19, lsl #3]
    ld1d {z6.d}, p0/z, [x26, x20, lsl #3]
    ld1d {z7.d}, p0/z, [x26, x21, lsl #3]
    mov x12, x28
    add x13, x28, #200
    add x14, x28, #400
    add x15, x28, #600
    .irp lane,0,1,2,3,4
        ld1d {z0.d}, p0/z, [x12]
        ld1d {z1.d}, p0/z, [x13]
        ld1d {z2.d}, p0/z, [x14]
        ld1d {z3.d}, p0/z, [x15]
        dup z8.d,  z4.d[\lane]
        dup z9.d,  z5.d[\lane]
        dup z10.d, z6.d[\lane]
        dup z11.d, z7.d[\lane]
        fmops za0.d, p0/m, p1/m, z0.d, z8.d
        fmops za1.d, p0/m, p1/m, z1.d, z9.d
        fmops za2.d, p0/m, p1/m, z2.d, z10.d
        fmops za3.d, p0/m, p1/m, z3.d, z11.d
        .if \lane < 4
            add x12, x12, #40
            add x13, x13, #40
            add x14, x14, #40
            add x15, x15, #40
        .endif
    .endr

    // 3. Subtract L[i..i+3] * x in 4-tile lockstep + drain
    add x16, x2, x24, lsl #2
    ldr w8,  [x16, #0]
    ldr w9,  [x16, #4]
    ldr w10, [x16, #8]
    ldr w11, [x16, #12]
    ldr w30, [x16, #16]
    sub x12, x9,  x8
    sub x13, x10, x9
    sub x14, x11, x10
    sub x15, x30, x11
    cmp x13, x12
    csel x12, x13, x12, lo
    cmp x14, x12
    csel x12, x14, x12, lo
    cmp x15, x12
    csel x30, x15, x12, lo
    cbz x30, .Lsmadl_drain
.Lsmadl_lock:
    SMEA_MVM4_STEP x3, x4, x6
    subs x30, x30, #1
    b.ne .Lsmadl_lock
.Lsmadl_drain:
    add x16, x2, x24, lsl #2
    ldr w30, [x16, #4]
    SMEA_DRAIN_EDGES za0, x8, x30, x3, x4, x6
    add x16, x2, x24, lsl #2
    ldr w30, [x16, #8]
    SMEA_DRAIN_EDGES za1, x9, x30, x3, x4, x6
    add x16, x2, x24, lsl #2
    ldr w30, [x16, #12]
    SMEA_DRAIN_EDGES za2, x10, x30, x3, x4, x6
    add x16, x2, x24, lsl #2
    ldr w30, [x16, #16]
    SMEA_DRAIN_EDGES za3, x11, x30, x3, x4, x6

    // 4. Store r[i..i+3] ONCE
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    mov z1.d, p0/m, za1v.d[w12, 0]
    mov z2.d, p0/m, za2v.d[w12, 0]
    mov z3.d, p0/m, za3v.d[w12, 0]
    st1d {z0.d}, p0, [x27]
    st1d {z1.d}, p0, [x27, x19, lsl #3]
    st1d {z2.d}, p0, [x27, x20, lsl #3]
    st1d {z3.d}, p0, [x27, x21, lsl #3]

    add x25, x25, #160
    add x26, x26, #160
    add x27, x27, #160
    add x28, x28, #800
    add x24, x24, #4
    b .Lsmadl_loop4

.Lsmadl_tail:
    cmp x24, x0
    b.hs .Lsmadl_done
    ld1d {z0.d}, p0/z, [x25]
    mov w12, wzr
    mov za0v.d[w12, 0], p0/m, z0.d
    ld1d {z4.d}, p0/z, [x26]
    mov x12, x28
    .irp lane,0,1,2,3,4
        ld1d {z0.d}, p0/z, [x12]
        dup z8.d, z4.d[\lane]
        fmops za0.d, p0/m, p1/m, z0.d, z8.d
        .if \lane < 4
            add x12, x12, #40
        .endif
    .endr
    ldr w8, [x2, x24, lsl #2]
    add x16, x24, #1
    ldr w9, [x2, x16, lsl #2]
    SMEA_DRAIN_EDGES za0, x8, x9, x3, x4, x6
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    st1d {z0.d}, p0, [x27]
    add x25, x25, #40
    add x26, x26, #40
    add x27, x27, #40
    add x28, x28, #200
    add x24, x24, #1
    b .Lsmadl_tail

.Lsmadl_done:
    smstop
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    ldp d8,  d9,  [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    add sp, sp, #176
    ret
.size sme_a_res_dl, .-sme_a_res_dl

// Pass 2: 4-tile U forward physical pass + fused absmax & sumsq!
// x0: cells, x1: u_row, x2: u_col, x3: u_blocks, x4: x, x5: r,
// x6: out_absmax, x7: out_sumsq.
.global sme_a_res_u_norm
.type sme_a_res_u_norm,%function
sme_a_res_u_norm:
    sub sp, sp, #256
    stp x19, x20, [sp, #96]
    stp x21, x22, [sp, #112]
    stp x23, x24, [sp, #128]
    stp x25, x26, [sp, #144]
    stp x27, x28, [sp, #160]
    stp x29, x30, [sp, #176]
    stp d8,  d9,  [sp, #192]
    stp d10, d11, [sp, #208]
    stp d12, d13, [sp, #224]
    stp d14, d15, [sp, #240]

    smstart
    ptrue p0.d, vl5
    ptrue p1.d, vl1

    dup z24.d, #0                       // running absmax (5 lanes)
    dup z25.d, #0                       // running sumsq (5 lanes)

    mov x23, #200
    mov x24, #0                         // physical row j
    // r_ptr starts at r + 40*(cells - 1), steps -40 per physical row
    sub x16, x0, #1
    add x16, x16, x16, lsl #2
    add x26, x5, x16, lsl #3            // r_ptr0

    cmp x0, #4
    b.lo .Lsmau_tail
    sub x29, x0, #4
.Lsmau_loop4:
    cmp x24, x29
    b.hi .Lsmau_tail

    sub x27, x26, #40
    sub x28, x26, #80
    sub x30, x26, #120
    ld1d {z0.d}, p0/z, [x26]
    ld1d {z1.d}, p0/z, [x27]
    ld1d {z2.d}, p0/z, [x28]
    ld1d {z3.d}, p0/z, [x30]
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
    ldr w30, [x16, #16]
    sub x12, x9,  x8
    sub x13, x10, x9
    sub x14, x11, x10
    sub x15, x30, x11
    cmp x13, x12
    csel x12, x13, x12, lo
    cmp x14, x12
    csel x12, x14, x12, lo
    cmp x15, x12
    csel x30, x15, x12, lo
    cbz x30, .Lsmau_drain
.Lsmau_lock:
    SMEA_MVM4_STEP x2, x3, x4
    subs x30, x30, #1
    b.ne .Lsmau_lock
.Lsmau_drain:
    add x16, x1, x24, lsl #2
    ldr w30, [x16, #4]
    SMEA_DRAIN_EDGES za0, x8, x30, x2, x3, x4
    add x16, x1, x24, lsl #2
    ldr w30, [x16, #8]
    SMEA_DRAIN_EDGES za1, x9, x30, x2, x3, x4
    add x16, x1, x24, lsl #2
    ldr w30, [x16, #12]
    SMEA_DRAIN_EDGES za2, x10, x30, x2, x3, x4
    add x16, x1, x24, lsl #2
    ldr w30, [x16, #16]
    SMEA_DRAIN_EDGES za3, x11, x30, x2, x3, x4

    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    mov z1.d, p0/m, za1v.d[w12, 0]
    mov z2.d, p0/m, za2v.d[w12, 0]
    mov z3.d, p0/m, za3v.d[w12, 0]
    sub x30, x26, #120
    st1d {z0.d}, p0, [x26]
    st1d {z1.d}, p0, [x27]
    st1d {z2.d}, p0, [x28]
    st1d {z3.d}, p0, [x30]

    // Fused absmax + sumsq on all 4 completed residual vectors!
    fabs z16.d, p0/m, z0.d; fmax z24.d, p0/m, z24.d, z16.d; fmla z25.d, p0/m, z0.d, z0.d
    fabs z17.d, p0/m, z1.d; fmax z24.d, p0/m, z24.d, z17.d; fmla z25.d, p0/m, z1.d, z1.d
    fabs z18.d, p0/m, z2.d; fmax z24.d, p0/m, z24.d, z18.d; fmla z25.d, p0/m, z2.d, z2.d
    fabs z19.d, p0/m, z3.d; fmax z24.d, p0/m, z24.d, z19.d; fmla z25.d, p0/m, z3.d, z3.d

    sub x26, x26, #160
    add x24, x24, #4
    b .Lsmau_loop4

.Lsmau_tail:
    cmp x24, x0
    b.hs .Lsmau_done
    ld1d {z0.d}, p0/z, [x26]
    mov w12, wzr
    mov za0v.d[w12, 0], p0/m, z0.d
    ldr w8, [x1, x24, lsl #2]
    add x16, x24, #1
    ldr w9, [x1, x16, lsl #2]
    SMEA_DRAIN_EDGES za0, x8, x9, x2, x3, x4
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    st1d {z0.d}, p0, [x26]
    fabs z16.d, p0/m, z0.d
    fmax z24.d, p0/m, z24.d, z16.d
    fmla z25.d, p0/m, z0.d, z0.d
    sub x26, x26, #40
    add x24, x24, #1
    b .Lsmau_tail

.Lsmau_done:
    // Spill 5-lane z24 (absmax) & z25 (sumsq) to [sp..sp+79], exit streaming mode, then reduce!
    st1d {z24.d}, p0, [sp]
    add x16, sp, #40
    st1d {z25.d}, p0, [x16]
    smstop

    // Now in normal SVE (SM=0): reduce the 5 lanes cleanly
    ptrue p0.d, vl5
    ld1d {z0.d}, p0/z, [sp]
    add x16, sp, #40
    ld1d {z1.d}, p0/z, [x16]
    fmaxv d0, p0, z0.d
    faddv d1, p0, z1.d
    str d0, [x6]
    str d1, [x7]

    ldp x19, x20, [sp, #96]
    ldp x21, x22, [sp, #112]
    ldp x23, x24, [sp, #128]
    ldp x25, x26, [sp, #144]
    ldp x27, x28, [sp, #160]
    ldp x29, x30, [sp, #176]
    ldp d8,  d9,  [sp, #192]
    ldp d10, d11, [sp, #208]
    ldp d12, d13, [sp, #224]
    ldp d14, d15, [sp, #240]
    add sp, sp, #256
    ret
.size sme_a_res_u_norm, .-sme_a_res_u_norm

.section .note.GNU-stack,"",%progbits

// SPDX-License-Identifier: BSD-3-Clause
// P0 + P1 Non-Streaming Arm SVE backend (PSTATE.SM = 0):
// - 4-way interleaved wavefront sweep (4 independent cells in z0..z3)
// - 4-way interleaved zero-memcpy diagonal residual
// - 4-way interleaved triangular residual (L and U sequential physical streams)
.text

// Drain remaining edges for ONE cell accumulator `zacc` from edge index `idx` to `end`.
// Uses x19=5, x20=10, x21=15, x22=20, x23=200; clobbers x16, x17, z16-z23.
.macro SVE_DRAIN_EDGES zacc, idx, end, col_base, blk_base, vec_base
.Ldrain_loop_\@:
    cmp \idx, \end
    b.hs .Ldrain_done_\@
    ldr w17, [\col_base, \idx, lsl #2]
    add x17, x17, x17, lsl #2
    add x17, \vec_base, x17, lsl #3
    ld1d {z23.d}, p0/z, [x17]
    madd x16, \idx, x23, \blk_base
    ld1d {z16.d}, p0/z, [x16]
    ld1d {z17.d}, p0/z, [x16, x19, lsl #3]
    ld1d {z18.d}, p0/z, [x16, x20, lsl #3]
    ld1d {z19.d}, p0/z, [x16, x21, lsl #3]
    ld1d {z20.d}, p0/z, [x16, x22, lsl #3]
    dup z21.d, z23.d[0]
    fmls \zacc\().d, p0/m, z16.d, z21.d
    dup z21.d, z23.d[1]
    fmls \zacc\().d, p0/m, z17.d, z21.d
    dup z21.d, z23.d[2]
    fmls \zacc\().d, p0/m, z18.d, z21.d
    dup z21.d, z23.d[3]
    fmls \zacc\().d, p0/m, z19.d, z21.d
    dup z21.d, z23.d[4]
    fmls \zacc\().d, p0/m, z20.d, z21.d
    add \idx, \idx, #1
    b .Ldrain_loop_\@
.Ldrain_done_\@:
.endm

// 4-way lockstep edge MVM step into z0..z3.
// Edge indices in x8, x9, x10, x11 (incremented by 1).
// Uses x23=200; clobbers x12-x17, z4-z7, z16-z23.
.macro SVE_MVM4_STEP col_base, blk_base, vec_base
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
        ld1d {z16.d}, p0/z, [x12]
        ld1d {z17.d}, p0/z, [x13]
        ld1d {z18.d}, p0/z, [x14]
        ld1d {z19.d}, p0/z, [x15]
        dup z20.d, z4.d[\lane]
        dup z21.d, z5.d[\lane]
        dup z22.d, z6.d[\lane]
        dup z23.d, z7.d[\lane]
        fmls z0.d, p0/m, z16.d, z20.d
        fmls z1.d, p0/m, z17.d, z21.d
        fmls z2.d, p0/m, z18.d, z22.d
        fmls z3.d, p0/m, z19.d, z23.d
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

// Permute a single 5-element vector in `zreg` using 15-bit encoded perm in `wperm`.
// Uses [sp..sp+79] as scratch; clobbers x16, x17, w12, d24.
.macro SVE_PERMUTE_ONE zreg, wperm
    cbz \wperm, .Lnp_\@
    st1d {\zreg\().d}, p0, [sp]
    mov w12, wzr
    add x16, sp, #40
.Lpl_\@:
    and w17, \wperm, #7
    ldr d24, [sp, x17, lsl #3]
    str d24, [x16, w12, uxtw #3]
    lsr \wperm, \wperm, #3
    add w12, w12, #1
    cmp w12, #5
    b.lo .Lpl_\@
    ld1d {\zreg\().d}, p0/z, [x16]
.Lnp_\@:
.endm

// void sve_opt_residual_diag(size_t cells, const double *diag_col,
//                            const double *rhs, const double *x, double *r);
// Computes r[i] = rhs[i] - D[i]*x[i] directly (zero memcpy), 4 cells interleaved.
.global sve_opt_residual_diag
.type sve_opt_residual_diag,%function
sve_opt_residual_diag:
    ptrue p0.d, vl5
    mov x5, #0
    mov x12, #5
    mov x13, #10
    mov x14, #15
    cmp x0, #4
    b.lo .Lrd_tail
    sub x6, x0, #4
.Lrd_loop4:
    cmp x5, x6
    b.hi .Lrd_tail
    ld1d {z0.d}, p0/z, [x2]
    ld1d {z1.d}, p0/z, [x2, x12, lsl #3]
    ld1d {z2.d}, p0/z, [x2, x13, lsl #3]
    ld1d {z3.d}, p0/z, [x2, x14, lsl #3]
    ld1d {z4.d}, p0/z, [x3]
    ld1d {z5.d}, p0/z, [x3, x12, lsl #3]
    ld1d {z6.d}, p0/z, [x3, x13, lsl #3]
    ld1d {z7.d}, p0/z, [x3, x14, lsl #3]
    mov x7, x1
    add x8, x1, #200
    add x9, x1, #400
    add x10, x1, #600
    .irp lane,0,1,2,3,4
        ld1d {z16.d}, p0/z, [x7]
        ld1d {z17.d}, p0/z, [x8]
        ld1d {z18.d}, p0/z, [x9]
        ld1d {z19.d}, p0/z, [x10]
        dup z20.d, z4.d[\lane]
        dup z21.d, z5.d[\lane]
        dup z22.d, z6.d[\lane]
        dup z23.d, z7.d[\lane]
        fmls z0.d, p0/m, z16.d, z20.d
        fmls z1.d, p0/m, z17.d, z21.d
        fmls z2.d, p0/m, z18.d, z22.d
        fmls z3.d, p0/m, z19.d, z23.d
        .if \lane < 4
            add x7,  x7,  #40
            add x8,  x8,  #40
            add x9,  x9,  #40
            add x10, x10, #40
        .endif
    .endr
    st1d {z0.d}, p0, [x4]
    st1d {z1.d}, p0, [x4, x12, lsl #3]
    st1d {z2.d}, p0, [x4, x13, lsl #3]
    st1d {z3.d}, p0, [x4, x14, lsl #3]
    add x1, x1, #800
    add x2, x2, #160
    add x3, x3, #160
    add x4, x4, #160
    add x5, x5, #4
    b .Lrd_loop4
.Lrd_tail:
    cmp x5, x0
    b.hs .Lrd_done
    ld1d {z0.d}, p0/z, [x2]
    ld1d {z4.d}, p0/z, [x3]
    mov x7, x1
    .irp lane,0,1,2,3,4
        ld1d {z16.d}, p0/z, [x7]
        dup z20.d, z4.d[\lane]
        fmls z0.d, p0/m, z16.d, z20.d
        .if \lane < 4
            add x7, x7, #40
        .endif
    .endr
    st1d {z0.d}, p0, [x4]
    add x1, x1, #200
    add x2, x2, #40
    add x3, x3, #40
    add x4, x4, #40
    add x5, x5, #1
    b .Lrd_tail
.Lrd_done:
    ret
.size sve_opt_residual_diag, .-sve_opt_residual_diag

// void sve_opt_residual_tri(size_t cells, const uint32_t *row_ptr,
//                           const uint32_t *col, const double *blocks,
//                           const double *x, double *r, int reverse);
// Processes 4 consecutive physical rows in lockstep in z0..z3.
.global sve_opt_residual_tri
.type sve_opt_residual_tri,%function
sve_opt_residual_tri:
    sub sp, sp, #96
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    str x29,      [sp, #80]

    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200
    ptrue p0.d, vl5

    mov x24, #0                         // physical row j
    mov x25, #40
    mov x16, #-40
    cmp w6, #0
    csel x25, x16, x25, ne              // r byte step per physical row (+40 or -40)

    cmp x0, #4
    b.lo .Lrt_tail
    sub x29, x0, #4
.Lrt_loop4:
    cmp x24, x29
    b.hi .Lrt_tail

    // Compute r pointers for j, j+1, j+2, j+3
    sub x16, x0, x24
    sub x16, x16, #1
    cmp w6, #0
    csel x16, x16, x24, ne
    add x16, x16, x16, lsl #2
    add x26, x5, x16, lsl #3            // r_ptr0
    add x27, x26, x25                   // r_ptr1
    add x28, x27, x25                   // r_ptr2
    add x7,  x28, x25                   // r_ptr3 (kept in x7 during edges? wait: save or recompute!)
    ld1d {z0.d}, p0/z, [x26]
    ld1d {z1.d}, p0/z, [x27]
    ld1d {z2.d}, p0/z, [x28]
    ld1d {z3.d}, p0/z, [x7]

    // Load 5 row_ptr entries: p0=x8, e0=p1=x9, e1=p2=x10, e2=p3=x11, e3=x7
    add x16, x1, x24, lsl #2
    ldr w8,  [x16, #0]
    ldr w9,  [x16, #4]
    ldr w10, [x16, #8]
    ldr w11, [x16, #12]
    ldr w7,  [x16, #16]
    // Save ends [e0, e1, e2, e3] on stack [sp+88..95]? No, use stack slot [sp+84] or recompute!
    // Compute min_deg = min(w9-w8, w10-w9, w11-w10, w7-w11)
    sub x12, x9,  x8
    sub x13, x10, x9
    sub x14, x11, x10
    sub x15, x7,  x11
    cmp x13, x12
    csel x12, x13, x12, lo
    cmp x14, x12
    csel x12, x14, x12, lo
    cmp x15, x12
    csel x17, x15, x12, lo              // x17 = min_deg (loop count)

    // Save ends e0=x9, e1=x10, e2=x11, e3=x7? We can store them in [sp+88]?
    // Wait: we only need e0..e3 AFTER lockstep, and we still have x1 + x24!
    // Reloading e0..e3 from L1 [x1, x24] takes 2 cycles! Zero stack spill!
    cbz x17, .Lrt_drain
.Lrt_lock:
    // Save x17 in x7 temporarily? No, x7 isn't touched by SVE_MVM4_STEP!
    mov x7, x17
.Lrt_lock_body:
    SVE_MVM4_STEP x2, x3, x4
    subs x7, x7, #1
    b.ne .Lrt_lock_body

.Lrt_drain:
    add x16, x1, x24, lsl #2
    ldr w7, [x16, #4]                   // e0
    SVE_DRAIN_EDGES z0, x8, x7, x2, x3, x4
    add x16, x1, x24, lsl #2
    ldr w7, [x16, #8]                   // e1
    SVE_DRAIN_EDGES z1, x9, x7, x2, x3, x4
    add x16, x1, x24, lsl #2
    ldr w7, [x16, #12]                  // e2
    SVE_DRAIN_EDGES z2, x10, x7, x2, x3, x4
    add x16, x1, x24, lsl #2
    ldr w7, [x16, #16]                  // e3
    SVE_DRAIN_EDGES z3, x11, x7, x2, x3, x4

    add x7, x28, x25                    // r_ptr3
    st1d {z0.d}, p0, [x26]
    st1d {z1.d}, p0, [x27]
    st1d {z2.d}, p0, [x28]
    st1d {z3.d}, p0, [x7]
    add x24, x24, #4
    b .Lrt_loop4

.Lrt_tail:
    cmp x24, x0
    b.hs .Lrt_done
    sub x16, x0, x24
    sub x16, x16, #1
    cmp w6, #0
    csel x16, x16, x24, ne
    add x16, x16, x16, lsl #2
    add x26, x5, x16, lsl #3
    ld1d {z0.d}, p0/z, [x26]
    ldr w8, [x1, x24, lsl #2]
    add x16, x24, #1
    ldr w9, [x1, x16, lsl #2]
    SVE_DRAIN_EDGES z0, x8, x9, x2, x3, x4
    st1d {z0.d}, p0, [x26]
    add x24, x24, #1
    b .Lrt_tail

.Lrt_done:
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldr x29,      [sp, #80]
    add sp, sp, #96
    ret
.size sve_opt_residual_tri, .-sve_opt_residual_tri

// void sve_opt_wavefront_chunk4(
//     size_t phys_begin, size_t count4, size_t total_cells,
//     const uint32_t *row_ptr, const uint32_t *col, const double *blocks,
//     const double *lu_col, const double *recip,
//     const double *rhs_or_y, double *out,
//     const uint16_t *perm, int backward);
// Stack args on entry: [sp+0]=rhs_or_y, [sp+8]=out, [sp+16]=perm, [sp+24]=backward.
// Processes `count4` (multiple of 4) consecutive independent physical rows inside one level.
.global sve_opt_wavefront_chunk4
.type sve_opt_wavefront_chunk4,%function
sve_opt_wavefront_chunk4:
    // Load stack args before adjusting sp
    ldr x12, [sp, #0]                   // rhs_or_y
    ldr x13, [sp, #8]                   // out
    ldr x14, [sp, #16]                  // perm
    ldr w15, [sp, #24]                  // backward
    sub sp, sp, #192
    stp x19, x20, [sp, #80]
    stp x21, x22, [sp, #96]
    stp x23, x24, [sp, #112]
    stp x25, x26, [sp, #128]
    stp x27, x28, [sp, #144]
    stp x29, x30, [sp, #160]

    // Save invariant pointers on stack [sp+176..] or in callee-saved regs:
    // x19=5, x20=10, x21=15, x22=20, x23=200
    // x24 = phys_end = phys_begin + count4
    // x25 = rhs_or_y, x26 = out, x27 = perm, w28 = backward
    // x29 = vec_step (+40 or -40), x30 = lu_step (+200 or -200)
    // Keep x0=phys, x1=total_cells (move x2 -> x1), x3=row_ptr, x4=col, x5=blocks, x6=lu_col, x7=recip!
    add x24, x0, x1                     // phys_end
    mov x1, x2                          // x1 = total_cells
    mov x25, x12                        // rhs_or_y
    mov x26, x13                        // out
    mov x27, x14                        // perm
    mov w28, w15                        // backward

    mov x19, #5
    mov x20, #10
    mov x21, #15
    mov x22, #20
    mov x23, #200

    mov x29, #40
    mov x16, #-40
    cmp w28, #0
    csel x29, x16, x29, ne              // vec_step (+40 fwd, -40 bwd)
    mov x30, #200
    mov x16, #-200
    cmp w28, #0
    csel x30, x16, x30, ne              // lu_step (+200 fwd, -200 bwd)

    ptrue p0.d, vl5
    ptrue p1.d, vl1
    ptrue p2.d, vl2
    ptrue p3.d, vl3
    ptrue p4.d, vl4
    bic p5.b, p0/z, p0.b, p1.b          // {1,2,3,4}
    bic p6.b, p0/z, p0.b, p2.b          // {2,3,4}

.Lw4_loop:
    cmp x0, x24
    b.hs .Lw4_done

    // Logical cell l0 = backward ? (total_cells - 1 - phys) : phys
    sub x16, x1, x0
    sub x16, x16, #1
    cmp w28, #0
    csel x16, x16, x0, ne               // x16 = l0
    add x17, x16, x16, lsl #2
    lsl x17, x17, #3                    // x17 = 40 * l0
    str x16, [sp, #176]                 // save l0
    str x17, [sp, #184]                 // save 40 * l0

    cbnz w28, .Lw4_zero
    add x12, x25, x17
    add x13, x12, x29
    add x14, x13, x29
    add x15, x14, x29
    ld1d {z0.d}, p0/z, [x12]
    ld1d {z1.d}, p0/z, [x13]
    ld1d {z2.d}, p0/z, [x14]
    ld1d {z3.d}, p0/z, [x15]
    b .Lw4_edges
.Lw4_zero:
    dup z0.d, #0
    dup z1.d, #0
    dup z2.d, #0
    dup z3.d, #0

.Lw4_edges:
    add x16, x3, x0, lsl #2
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
    cbz x17, .Lw4_drain
    // Save count in [sp+72] (we're using sp+0..79 only in permute!)
    str x17, [sp, #72]
.Lw4_lock:
    SVE_MVM4_STEP x4, x5, x26
    ldr x17, [sp, #72]
    subs x17, x17, #1
    str x17, [sp, #72]
    b.ne .Lw4_lock

.Lw4_drain:
    add x16, x3, x0, lsl #2
    ldr w15, [x16, #4]
    SVE_DRAIN_EDGES z0, x8, x15, x4, x5, x26
    add x16, x3, x0, lsl #2
    ldr w15, [x16, #8]
    SVE_DRAIN_EDGES z1, x9, x15, x4, x5, x26
    add x16, x3, x0, lsl #2
    ldr w15, [x16, #12]
    SVE_DRAIN_EDGES z2, x10, x15, x4, x5, x26
    add x16, x3, x0, lsl #2
    ldr w15, [x16, #16]
    SVE_DRAIN_EDGES z3, x11, x15, x4, x5, x26

    // Check permutations for l0, l0+step, l0+2*step, l0+3*step
    ldr x16, [sp, #176]                 // l0
    mov x17, #2
    mov x12, #-2
    cmp w28, #0
    csel x17, x12, x17, ne              // perm byte step (+2 or -2)
    add x12, x27, x16, lsl #1
    ldrh w8,  [x12]
    add x12, x12, x17
    ldrh w9,  [x12]
    add x12, x12, x17
    ldrh w10, [x12]
    add x12, x12, x17
    ldrh w11, [x12]
    orr w13, w8, w9
    orr w14, w10, w11
    orr w13, w13, w14
    cbz w13, .Lw4_trsv
    SVE_PERMUTE_ONE z0, w8
    SVE_PERMUTE_ONE z1, w9
    SVE_PERMUTE_ONE z2, w10
    SVE_PERMUTE_ONE z3, w11

.Lw4_trsv:
    ldr x17, [sp, #184]                 // 40 * l0
    // Load recip[l0..l3] into z4..z7
    add x12, x7, x17
    add x13, x12, x29
    add x14, x13, x29
    add x15, x14, x29
    ld1d {z4.d}, p0/z, [x12]
    ld1d {z5.d}, p0/z, [x13]
    ld1d {z6.d}, p0/z, [x14]
    ld1d {z7.d}, p0/z, [x15]

    // lu pointers x8..x11 for l0..l3
    add x8, x17, x17, lsl #2            // 200 * l0
    add x8, x6, x8
    add x9,  x8,  x30
    add x10, x9,  x30
    add x11, x10, x30

    // === 4-way interleaved LOWER solve (k = 0..4) ===
    // k = 0: scale {0} (p1), update {1..4} (p5)
    fmul z0.d, p1/m, z0.d, z4.d
    fmul z1.d, p1/m, z1.d, z5.d
    fmul z2.d, p1/m, z2.d, z6.d
    fmul z3.d, p1/m, z3.d, z7.d
    ld1d {z16.d}, p0/z, [x8]
    ld1d {z17.d}, p0/z, [x9]
    ld1d {z18.d}, p0/z, [x10]
    ld1d {z19.d}, p0/z, [x11]
    dup z20.d, z0.d[0]
    dup z21.d, z1.d[0]
    dup z22.d, z2.d[0]
    dup z23.d, z3.d[0]
    fmls z0.d, p5/m, z16.d, z20.d
    fmls z1.d, p5/m, z17.d, z21.d
    fmls z2.d, p5/m, z18.d, z22.d
    fmls z3.d, p5/m, z19.d, z23.d

    // k = 1: scale {1} (p7), update {2..4} (p6)
    eor p7.b, p0/z, p2.b, p1.b
    fmul z0.d, p7/m, z0.d, z4.d
    fmul z1.d, p7/m, z1.d, z5.d
    fmul z2.d, p7/m, z2.d, z6.d
    fmul z3.d, p7/m, z3.d, z7.d
    ld1d {z16.d}, p0/z, [x8,  x19, lsl #3]
    ld1d {z17.d}, p0/z, [x9,  x19, lsl #3]
    ld1d {z18.d}, p0/z, [x10, x19, lsl #3]
    ld1d {z19.d}, p0/z, [x11, x19, lsl #3]
    dup z20.d, z0.d[1]
    dup z21.d, z1.d[1]
    dup z22.d, z2.d[1]
    dup z23.d, z3.d[1]
    fmls z0.d, p6/m, z16.d, z20.d
    fmls z1.d, p6/m, z17.d, z21.d
    fmls z2.d, p6/m, z18.d, z22.d
    fmls z3.d, p6/m, z19.d, z23.d

    // k = 2: scale {2}, update {3,4}
    eor p7.b, p0/z, p3.b, p2.b
    fmul z0.d, p7/m, z0.d, z4.d
    fmul z1.d, p7/m, z1.d, z5.d
    fmul z2.d, p7/m, z2.d, z6.d
    fmul z3.d, p7/m, z3.d, z7.d
    bic p7.b, p0/z, p0.b, p3.b
    ld1d {z16.d}, p0/z, [x8,  x20, lsl #3]
    ld1d {z17.d}, p0/z, [x9,  x20, lsl #3]
    ld1d {z18.d}, p0/z, [x10, x20, lsl #3]
    ld1d {z19.d}, p0/z, [x11, x20, lsl #3]
    dup z20.d, z0.d[2]
    dup z21.d, z1.d[2]
    dup z22.d, z2.d[2]
    dup z23.d, z3.d[2]
    fmls z0.d, p7/m, z16.d, z20.d
    fmls z1.d, p7/m, z17.d, z21.d
    fmls z2.d, p7/m, z18.d, z22.d
    fmls z3.d, p7/m, z19.d, z23.d

    // k = 3: scale {3}, update {4}
    eor p7.b, p0/z, p4.b, p3.b
    fmul z0.d, p7/m, z0.d, z4.d
    fmul z1.d, p7/m, z1.d, z5.d
    fmul z2.d, p7/m, z2.d, z6.d
    fmul z3.d, p7/m, z3.d, z7.d
    bic p7.b, p0/z, p0.b, p4.b
    ld1d {z16.d}, p0/z, [x8,  x21, lsl #3]
    ld1d {z17.d}, p0/z, [x9,  x21, lsl #3]
    ld1d {z18.d}, p0/z, [x10, x21, lsl #3]
    ld1d {z19.d}, p0/z, [x11, x21, lsl #3]
    dup z20.d, z0.d[3]
    dup z21.d, z1.d[3]
    dup z22.d, z2.d[3]
    dup z23.d, z3.d[3]
    fmls z0.d, p7/m, z16.d, z20.d
    fmls z1.d, p7/m, z17.d, z21.d
    fmls z2.d, p7/m, z18.d, z22.d
    fmls z3.d, p7/m, z19.d, z23.d

    // k = 4: scale {4} (p7 is already {4})
    fmul z0.d, p7/m, z0.d, z4.d
    fmul z1.d, p7/m, z1.d, z5.d
    fmul z2.d, p7/m, z2.d, z6.d
    fmul z3.d, p7/m, z3.d, z7.d

    // === 4-way interleaved UPPER solve (k = 4, 3, 2, 1) ===
    // k = 4 (col 4 -> offset x22=20, update p4={0..3})
    ld1d {z16.d}, p0/z, [x8,  x22, lsl #3]
    ld1d {z17.d}, p0/z, [x9,  x22, lsl #3]
    ld1d {z18.d}, p0/z, [x10, x22, lsl #3]
    ld1d {z19.d}, p0/z, [x11, x22, lsl #3]
    dup z20.d, z0.d[4]
    dup z21.d, z1.d[4]
    dup z22.d, z2.d[4]
    dup z23.d, z3.d[4]
    fmls z0.d, p4/m, z16.d, z20.d
    fmls z1.d, p4/m, z17.d, z21.d
    fmls z2.d, p4/m, z18.d, z22.d
    fmls z3.d, p4/m, z19.d, z23.d

    // k = 3 (col 3 -> offset x21=15, update p3={0..2})
    ld1d {z16.d}, p0/z, [x8,  x21, lsl #3]
    ld1d {z17.d}, p0/z, [x9,  x21, lsl #3]
    ld1d {z18.d}, p0/z, [x10, x21, lsl #3]
    ld1d {z19.d}, p0/z, [x11, x21, lsl #3]
    dup z20.d, z0.d[3]
    dup z21.d, z1.d[3]
    dup z22.d, z2.d[3]
    dup z23.d, z3.d[3]
    fmls z0.d, p3/m, z16.d, z20.d
    fmls z1.d, p3/m, z17.d, z21.d
    fmls z2.d, p3/m, z18.d, z22.d
    fmls z3.d, p3/m, z19.d, z23.d

    // k = 2 (col 2 -> offset x20=10, update p2={0,1})
    ld1d {z16.d}, p0/z, [x8,  x20, lsl #3]
    ld1d {z17.d}, p0/z, [x9,  x20, lsl #3]
    ld1d {z18.d}, p0/z, [x10, x20, lsl #3]
    ld1d {z19.d}, p0/z, [x11, x20, lsl #3]
    dup z20.d, z0.d[2]
    dup z21.d, z1.d[2]
    dup z22.d, z2.d[2]
    dup z23.d, z3.d[2]
    fmls z0.d, p2/m, z16.d, z20.d
    fmls z1.d, p2/m, z17.d, z21.d
    fmls z2.d, p2/m, z18.d, z22.d
    fmls z3.d, p2/m, z19.d, z23.d

    // k = 1 (col 1 -> offset x19=5, update p1={0})
    ld1d {z16.d}, p0/z, [x8,  x19, lsl #3]
    ld1d {z17.d}, p0/z, [x9,  x19, lsl #3]
    ld1d {z18.d}, p0/z, [x10, x19, lsl #3]
    ld1d {z19.d}, p0/z, [x11, x19, lsl #3]
    dup z20.d, z0.d[1]
    dup z21.d, z1.d[1]
    dup z22.d, z2.d[1]
    dup z23.d, z3.d[1]
    fmls z0.d, p1/m, z16.d, z20.d
    fmls z1.d, p1/m, z17.d, z21.d
    fmls z2.d, p1/m, z18.d, z22.d
    fmls z3.d, p1/m, z19.d, z23.d

    // Optional backward add y[l0..l3]
    cbz w28, .Lw4_store
    add x12, x25, x17
    add x13, x12, x29
    add x14, x13, x29
    add x15, x14, x29
    ld1d {z16.d}, p0/z, [x12]
    ld1d {z17.d}, p0/z, [x13]
    ld1d {z18.d}, p0/z, [x14]
    ld1d {z19.d}, p0/z, [x15]
    fadd z0.d, p0/m, z0.d, z16.d
    fadd z1.d, p0/m, z1.d, z17.d
    fadd z2.d, p0/m, z2.d, z18.d
    fadd z3.d, p0/m, z3.d, z19.d

.Lw4_store:
    add x12, x26, x17
    add x13, x12, x29
    add x14, x13, x29
    add x15, x14, x29
    st1d {z0.d}, p0, [x12]
    st1d {z1.d}, p0, [x13]
    st1d {z2.d}, p0, [x14]
    st1d {z3.d}, p0, [x15]

    add x0, x0, #4
    b .Lw4_loop

.Lw4_done:
    ldp x19, x20, [sp, #80]
    ldp x21, x22, [sp, #96]
    ldp x23, x24, [sp, #112]
    ldp x25, x26, [sp, #128]
    ldp x27, x28, [sp, #144]
    ldp x29, x30, [sp, #160]
    add sp, sp, #192
    ret
.size sve_opt_wavefront_chunk4, .-sve_opt_wavefront_chunk4

// Tail 1-cell handler for leftover <4 cells at the end of a level:
// void sve_opt_wavefront_tail(
//     size_t phys_begin, size_t count, size_t total_cells,
//     const uint32_t *row_ptr, const uint32_t *col, const double *blocks,
//     const double *lu_col, const double *recip,
//     const double *rhs_or_y, double *out,
//     const uint16_t *perm, int backward);
.global sve_opt_wavefront_tail
.type sve_opt_wavefront_tail,%function
sve_opt_wavefront_tail:
    ldr x12, [sp, #0]
    ldr x13, [sp, #8]
    ldr x14, [sp, #16]
    ldr w15, [sp, #24]
    sub sp, sp, #160
    stp x19, x20, [sp, #80]
    stp x21, x22, [sp, #96]
    stp x23, x24, [sp, #112]
    stp x25, x26, [sp, #128]
    stp x27, x28, [sp, #144]

    add x24, x0, x1
    mov x1, x2
    mov x25, x12
    mov x26, x13
    mov x27, x14
    mov w28, w15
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
    bic p5.b, p0/z, p0.b, p1.b
    bic p6.b, p0/z, p0.b, p2.b

.Lwt_loop:
    cmp x0, x24
    b.hs .Lwt_done
    sub x14, x1, x0
    sub x14, x14, #1
    cmp w28, #0
    csel x14, x14, x0, ne               // logical cell
    add x15, x14, x14, lsl #2
    lsl x15, x15, #3                    // 40 * logical

    cbnz w28, .Lwt_zero
    add x16, x25, x15
    ld1d {z0.d}, p0/z, [x16]
    b .Lwt_edges
.Lwt_zero:
    dup z0.d, #0
.Lwt_edges:
    ldr w8, [x3, x0, lsl #2]
    add x16, x0, #1
    ldr w9, [x3, x16, lsl #2]
    SVE_DRAIN_EDGES z0, x8, x9, x4, x5, x26

    ldrh w8, [x27, x14, lsl #1]
    SVE_PERMUTE_ONE z0, w8

    add x14, x15, x15, lsl #2
    add x14, x6, x14
    add x16, x7, x15
    ld1d {z5.d}, p0/z, [x16]
    ld1d {z1.d}, p0/z, [x14]
    ld1d {z2.d}, p0/z, [x14, x19, lsl #3]
    ld1d {z3.d}, p0/z, [x14, x20, lsl #3]
    ld1d {z4.d}, p0/z, [x14, x21, lsl #3]
    ld1d {z6.d}, p0/z, [x14, x22, lsl #3]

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

    dup z16.d, z0.d[4]
    fmls z0.d, p4/m, z6.d, z16.d
    dup z16.d, z0.d[3]
    fmls z0.d, p3/m, z4.d, z16.d
    dup z16.d, z0.d[2]
    fmls z0.d, p2/m, z3.d, z16.d
    dup z16.d, z0.d[1]
    fmls z0.d, p1/m, z2.d, z16.d

    cbz w28, .Lwt_store
    add x16, x25, x15
    ld1d {z1.d}, p0/z, [x16]
    fadd z0.d, p0/m, z0.d, z1.d
.Lwt_store:
    add x16, x26, x15
    st1d {z0.d}, p0, [x16]
    add x0, x0, #1
    b .Lwt_loop

.Lwt_done:
    ldp x19, x20, [sp, #80]
    ldp x21, x22, [sp, #96]
    ldp x23, x24, [sp, #112]
    ldp x25, x26, [sp, #128]
    ldp x27, x28, [sp, #144]
    add sp, sp, #160
    ret
.size sve_opt_wavefront_tail, .-sve_opt_wavefront_tail

.section .note.GNU-stack,"",%progbits

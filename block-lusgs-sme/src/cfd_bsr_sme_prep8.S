// SPDX-License-Identifier: BSD-3-Clause
// Phase 1: 5x5 transpose, eight-way Crout LU, and an optional in-ZA inverse.
.text

#define TILES(m, ...) m za0, 0, x19, d24, __VA_ARGS__; m za1, 1, x20, d25, __VA_ARGS__; m za2, 2, x21, d26, __VA_ARGS__; m za3, 3, x22, d27, __VA_ARGS__; m za4, 4, x23, d28, __VA_ARGS__; m za5, 5, x24, d29, __VA_ARGS__; m za6, 6, x25, d30, __VA_ARGS__; m za7, 7, x26, d31, __VA_ARGS__

.macro SAVE_REGS
    stp x19, x20, [sp, #-128]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp d8, d9, [sp, #64]
    stp d10, d11, [sp, #80]
    stp d12, d13, [sp, #96]
    stp d14, d15, [sp, #112]
    smstart
    ptrue p0.d, vl5
.endm

.macro RESTORE_REGS return_double=0
    smstop
    .if \return_double
        fmov d0, x0
    .endif
    ldp d8, d9, [sp, #64]
    ldp d10, d11, [sp, #80]
    ldp d12, d13, [sp, #96]
    ldp d14, d15, [sp, #112]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x19, x20, [sp], #128
    ret
.endm

.macro LOAD_TILE tile, n, ptr, min, first, slots
    cbz \slots, .Lcontig\@
    ldr w9, [\slots, #(4*\n)]
    madd \ptr, x9, x8, \first
    b .Lload\@
.Lcontig\@:
    add \ptr, \first, #(200*\n)
.Lload\@:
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
.endm

.macro EXPORT_TILE tile, n, ptr, min, dst
    add \ptr, \dst, #(200*\n)
    .irp k,0,1,2,3,4
        mov w12, #\k
        mov x10, #(5*\k)
#ifdef CFD_ZA_MOVA_IO
        mov z0.d, p0/m, \tile\()v.d[w12, 0]
        st1d {z0.d}, p0, [\ptr, x10, lsl #3]
#else
        st1d {\tile\()v.d[w12, 0]}, p0, [\ptr, x10, lsl #3]
#endif
    .endr
.endm

// x0=count, x1=dst, x2=src, x3=optional slots.
.global sme_phase1_transpose
.type sme_phase1_transpose,%function
sme_phase1_transpose:
    cbz x0, .Ltranspose_return
    SAVE_REGS
    mov x8, #200
.Ltranspose_batch:
    cmp x0, #8
    b.lo .Ltranspose_tail
    TILES(LOAD_TILE, x2, x3)
    TILES(EXPORT_TILE, x1)
    add x1, x1, #1600
    cbnz x3, .Ltranspose_slots
    add x2, x2, #1600
    b .Ltranspose_next
.Ltranspose_slots:
    add x3, x3, #32
.Ltranspose_next:
    sub x0, x0, #8
    b .Ltranspose_batch
.Ltranspose_tail:
    cbz x0, .Ltranspose_done
    LOAD_TILE za0, 0, x19, d24, x2, x3
    EXPORT_TILE za0, 0, x19, d24, x1
    add x1, x1, #200
    cbnz x3, .Ltranspose_tail_slots
    add x2, x2, #200
    b .Ltranspose_tail_next
.Ltranspose_tail_slots:
    add x3, x3, #4
.Ltranspose_tail_next:
    sub x0, x0, #1
    b .Ltranspose_tail
.Ltranspose_done:
    RESTORE_REGS
.Ltranspose_return:
    ret
.size sme_phase1_transpose,.-sme_phase1_transpose

// Run one pivot step for each tile before advancing the Schur complement.
// x17 holds the mask of tiles that need pivoted scalar fallback. d6 is
// infinity, d7 the minimum accepted pivot and d17 the pivot floor.
.macro LU_STEP tile, n, ptr, min, k, trailing
    tbnz w17, #\n, .Llu_done\@
    mov z1.d, p0/m, \tile\()v.d[w12, 0]
    dup z2.d, z1.d[\k]
    fabs z3.d, p0/m, z2.d
    fcmp d3, d17
    b.le .Llu_reject\@
    fcmp d3, d6
    b.hs .Llu_reject\@
    .if \k < 4
        // Reject if abs(pivot) < 0.5 * abs(any entry below it), or NaN.
        fabs z4.d, p0/m, z1.d
        fmul z4.d, p0/m, z4.d, #0.5
        fcmge p7.d, \trailing/z, z3.d, z4.d
        not p7.b, \trailing/z, p7.b
        ptest \trailing, p7.b
        b.ne .Llu_reject\@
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
    b .Llu_done\@
.Llu_reject\@:
    orr w17, w17, #(1<<\n)
.Llu_done\@:
.endm

.macro LU_STATUS tile, n, ptr, min, unused
    ubfx w9, w17, #\n, #1
    strh w9, [x6, #(2*\n)]
    cbnz w9, .Lstatus_done\@
    fmin d7, d7, \min
.Lstatus_done\@:
.endm

.macro IDENTITY tile, n, ptr, min, unused
    .irp k,0,1,2,3,4
        mov w12, #\k
        mov x10, #(5*\k)
        ld1d {z0.d}, p0/z, [x15, x10, lsl #3]
        mov \tile\()h.d[w12, 0], p0/m, z0.d
    .endr
.endm

// ZA holds the five identity columns. Use the same Crout factorization as
// the TRSV controls, with the saved LU columns and reciprocals in this frame.
.macro TRSM_STEP tile, n, ptr, min, k, rows, lower
    tbnz w17, #\n, .Ltrsm_done\@
    mov z0.d, p0/m, \tile\()h.d[w12, 0]
    .if \lower
        ldr d2, [x14, #(40*\n+8*\k)]
        dup z2.d, z2.d[0]
        fmul z0.d, p0/m, z0.d, z2.d
        mov \tile\()h.d[w12, 0], p0/m, z0.d
    .endif
    .if !\lower || \k < 4
        mov x10, #(5*\k)
        ld1d {z1.d}, p0/z, [\ptr, x10, lsl #3]
        fmops \tile\().d, \rows/m, p0/m, z1.d, z0.d
    .endif
.Ltrsm_done\@:
.endm

// x0=n (multiple of 8), x1=D, x2=optional slots, x3=original D packed,
// x4=LU or inverse packed, x5=reciprocal (NULL for inverse),
// x6=pivot fallback flags, x7=identity, d0=pivot floor. Returns min pivot.
.global sme_phase1_factor8
.type sme_phase1_factor8,%function
sme_phase1_factor8:
    fmov x13, d0
    SAVE_REGS
    sub sp, sp, #1920                  // 8 LU blocks and 8 reciprocal vectors
    mov x15, x7
    mov x8, #200
    fmov d17, x13
    fmov d16, #1.0
    mov x9, #0x7ff0000000000000
    fmov d6, x9
    fmov d7, d6
    ptrue p5.d, vl4                     // rows above k=4
    ptrue p6.d, vl3                     // rows above k=3
    ptrue p8.d, vl2                     // rows above k=2
    ptrue p9.d, vl1                     // rows above k=1
    bic p1.b, p0/z, p0.b, p9.b          // rows below k=0
    bic p2.b, p0/z, p0.b, p8.b
    bic p3.b, p0/z, p0.b, p6.b
    bic p4.b, p0/z, p0.b, p5.b
    cbz x0, .Lfactor_done
.Lfactor_batch:
    TILES(LOAD_TILE, x1, x2)
    TILES(EXPORT_TILE, x3)
    mov w17, wzr
    .irp reg,d24,d25,d26,d27,d28,d29,d30,d31
        fmov \reg, d6
    .endr
    add x14, sp, #1600
    cmp x5, #0
    csel x14, x14, x5, eq
    mov w12, #0
    TILES(LU_STEP, 0, p1)
    mov w12, #1
    TILES(LU_STEP, 1, p2)
    mov w12, #2
    TILES(LU_STEP, 2, p3)
    mov w12, #3
    TILES(LU_STEP, 3, p4)
    mov w12, #4
    TILES(LU_STEP, 4, p0)
    TILES(LU_STATUS, unused)
    cbz x5, .Linvert
    TILES(EXPORT_TILE, x4)
    add x5, x5, #320
    b .Lfactor_next

.Linvert:
    mov x11, sp
    TILES(EXPORT_TILE, x11)
    TILES(IDENTITY, unused)
    mov w12, #0
    TILES(TRSM_STEP, 0, p1, 1)
    mov w12, #1
    TILES(TRSM_STEP, 1, p2, 1)
    mov w12, #2
    TILES(TRSM_STEP, 2, p3, 1)
    mov w12, #3
    TILES(TRSM_STEP, 3, p4, 1)
    mov w12, #4
    TILES(TRSM_STEP, 4, p0, 1)
    TILES(TRSM_STEP, 4, p5, 0)
    mov w12, #3
    TILES(TRSM_STEP, 3, p6, 0)
    mov w12, #2
    mov p7.b, p8.b
    TILES(TRSM_STEP, 2, p7, 0)
    mov w12, #1
    mov p7.b, p9.b
    TILES(TRSM_STEP, 1, p7, 0)
    TILES(EXPORT_TILE, x4)

.Lfactor_next:
    add x3, x3, #1600
    add x4, x4, #1600
    add x6, x6, #16
    cbnz x2, .Lfactor_slots
    add x1, x1, #1600
    b .Lfactor_count
.Lfactor_slots:
    add x2, x2, #32
.Lfactor_count:
    subs x0, x0, #8
    b.ne .Lfactor_batch
.Lfactor_done:
    fmov x0, d7
    add sp, sp, #1920
    // SMSTOP clears vectors, so carry the result in x0 through it.
    RESTORE_REGS 1
.size sme_phase1_factor8,.-sme_phase1_factor8
.section .note.GNU-stack,"",%progbits

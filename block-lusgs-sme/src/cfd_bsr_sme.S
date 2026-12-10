// SPDX-License-Identifier: BSD-3-Clause
.text
.global cfd_bsr_sme_lanes
.type cfd_bsr_sme_lanes,%function
cfd_bsr_sme_lanes:
    rdsvl x0, #1
    lsr x0, x0, #3
    ret
.size cfd_bsr_sme_lanes, .-cfd_bsr_sme_lanes

// za2.d column 0 holds the cell accumulator. ZA0 column 0 has a DSA read
// override in the project's gem5 configuration.
.macro EDGE_COLUMN lane
    ld1d {z1.d}, p0/z, [x16]
    dup z2.d, z7.d[\lane]
    fmops za2.d, p0/m, p1/m, z1.d, z2.d
    add x16, x16, #40
.endm

.macro LOWER k, upto
    mov w12, #\k
    mov z0.d, p1/m, za2h.d[w12, 0]
    dup z2.d, z5.d[\k]
    fmul z0.d, p1/m, z0.d, z2.d
    mov za2h.d[w12, 0], p1/m, z0.d
    .if \k < 4
        add x16, x14, #(40*\k)
        ld1d {z1.d}, p0/z, [x16]
        bic p5.b, p0/z, p0.b, \upto\().b
        fmops za2.d, p5/m, p1/m, z1.d, z0.d
    .endif
.endm

.macro UPPER k, before
    mov w12, #\k
    mov z0.d, p1/m, za2h.d[w12, 0]
    add x16, x14, #(40*\k)
    ld1d {z1.d}, p0/z, [x16]
    fmops za2.d, \before\()/m, p1/m, z1.d, z0.d
.endm

// x0: cells, x1/x2/x3: CSR row/col/column-major blocks, x4/x5: LU/recip.
// x6: RHS (forward) or y (backward); x7: output. Stack: permutations, backward.
.global cfd_bsr_sme_pass
.type cfd_bsr_sme_pass,%function
cfd_bsr_sme_pass:
    ldr x8, [sp]
    ldr w9, [sp, #8]
    sub sp, sp, #112
    // SMSTART/SMSTOP change the vector state, including the AAPCS64 saves.
    stp d8, d9, [sp, #48]
    stp d10, d11, [sp, #64]
    stp d12, d13, [sp, #80]
    stp d14, d15, [sp, #96]
    smstart
    ptrue p0.d, vl5
    ptrue p1.d, vl1
    ptrue p2.d, vl2
    ptrue p3.d, vl3
    ptrue p4.d, vl4
    mov x10, #0
.Lrow:
    cmp x10, x0
    b.hs .Lreturn
    sub x14, x0, x10
    sub x14, x14, #1
    cmp w9, #0
    csel x14, x14, x10, ne
    add x15, x14, x14, lsl #2
    lsl x15, x15, #3
    mov w12, wzr
    cbnz w9, .Lzero
    add x16, x6, x15
    ld1d {z0.d}, p0/z, [x16]
    b .Linit
.Lzero:
    dup z0.d, #0
.Linit:
    mov za2v.d[w12, 0], p0/m, z0.d
    ldr w11, [x1, x10, lsl #2]
    add x16, x10, #1
    ldr w13, [x1, x16, lsl #2]
.Ledge:
    cmp w11, w13
    b.hs .Ltrsv
    ldr w17, [x2, x11, lsl #2]
    add x17, x17, x17, lsl #2
    add x17, x7, x17, lsl #3
    ld1d {z7.d}, p0/z, [x17]
    mov x17, #200
    madd x16, x11, x17, x3
    EDGE_COLUMN 0
    EDGE_COLUMN 1
    EDGE_COLUMN 2
    EDGE_COLUMN 3
    EDGE_COLUMN 4
    add x11, x11, #1
    b .Ledge
.Ltrsv:
    ldrh w17, [x8, x14, lsl #1]
    cbz w17, .Lfactor
    mov w12, wzr
    mov z0.d, p0/m, za2v.d[w12, 0]
    st1d {z0.d}, p0, [sp]
.Lpermute:
    and x13, x17, #7
    ldr d1, [sp, x13, lsl #3]
    mov za2h.d[w12, 0], p1/m, z1.d
    lsr x17, x17, #3
    add w12, w12, #1
    cmp w12, #5
    b.lo .Lpermute
.Lfactor:
    add x14, x15, x15, lsl #2
    add x14, x4, x14
    add x16, x5, x15
    ld1d {z5.d}, p0/z, [x16]
    LOWER 0, p1
    LOWER 1, p2
    LOWER 2, p3
    LOWER 3, p4
    LOWER 4, p0
    UPPER 4, p4
    UPPER 3, p3
    UPPER 2, p2
    UPPER 1, p1
    mov w12, wzr
    mov z0.d, p0/m, za2v.d[w12, 0]
    cbz w9, .Lstore
    add x16, x6, x15
    ld1d {z1.d}, p0/z, [x16]
    fadd z0.d, p0/m, z0.d, z1.d
.Lstore:
    add x16, x7, x15
    st1d {z0.d}, p0, [x16]
    add x10, x10, #1
    b .Lrow
.Lreturn:
    smstop
    ldp d8, d9, [sp, #48]
    ldp d10, d11, [sp, #64]
    ldp d12, d13, [sp, #80]
    ldp d14, d15, [sp, #96]
    add sp, sp, #112
    ret
.size cfd_bsr_sme_pass, .-cfd_bsr_sme_pass

.section .note.GNU-stack,"",%progbits

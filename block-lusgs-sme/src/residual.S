// SPDX-License-Identifier: BSD-3-Clause
// Subtract one packed block stream from r. Null row_ptr selects D;
// otherwise physical row j maps to logical j (L) or n-1-j (U).
// x0 n, x1 row_ptr, x2 col, x3 blocks, x4 solution, x5 r, w6 reverse.
.text
.global sme_subtract_stream
.type sme_subtract_stream,%function
sme_subtract_stream:
    sub sp, sp, #64
    stp d8, d9, [sp]
    stp d10, d11, [sp, #16]
    stp d12, d13, [sp, #32]
    stp d14, d15, [sp, #48]
    smstart
    ptrue p0.d, vl5
    ptrue p1.d, vl1
    mov w12, wzr
    mov x7, #0
.Lrow:
    cmp x7, x0
    b.hs .Ldone
    sub x8, x0, x7
    sub x8, x8, #1
    cmp w6, #0
    csel x8, x8, x7, ne
    add x8, x8, x8, lsl #2
    add x8, x5, x8, lsl #3
    ld1d {z0.d}, p0/z, [x8]
    mov za2v.d[w12, 0], p0/m, z0.d
    mov x9, x7
    add x10, x7, #1
    cbz x1, .Ledge
    ldr w10, [x1, x10, lsl #2]
    ldr w9, [x1, x7, lsl #2]
.Ledge:
    cmp x9, x10
    b.hs .Lstore
    mov x11, x9
    cbz x2, .Lcolumn
    ldr w11, [x2, x9, lsl #2]
.Lcolumn:
    add x11, x11, x11, lsl #2
    add x11, x4, x11, lsl #3
    ld1d {z3.d}, p0/z, [x11]
    mov x13, #200
    madd x13, x9, x13, x3
    .irp lane,0,1,2,3,4
        ld1d {z1.d}, p0/z, [x13]
        dup z2.d, z3.d[\lane]
        fmops za2.d, p0/m, p1/m, z1.d, z2.d
        add x13, x13, #40
    .endr
    add x9, x9, #1
    b .Ledge
.Lstore:
    mov z0.d, p0/m, za2v.d[w12, 0]
    st1d {z0.d}, p0, [x8]
    add x7, x7, #1
    b .Lrow
.Ldone:
    smstop
    ldp d8, d9, [sp]
    ldp d10, d11, [sp, #16]
    ldp d12, d13, [sp, #32]
    ldp d14, d15, [sp, #48]
    add sp, sp, #64
    ret
.size sme_subtract_stream, .-sme_subtract_stream
.section .note.GNU-stack,"",%progbits

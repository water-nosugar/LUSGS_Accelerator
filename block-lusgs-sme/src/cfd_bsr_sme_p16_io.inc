// SPDX-License-Identifier: BSD-3-Clause
// For eight independent 5x5 blocks, ZA[tile][cell][lane] holds
// row tile on input and inverse column tile on output. SVL = 512.
#if P22_INV
// Unused callee-save registers are already preserved by P6_GATHER_V2.
// ZA5 holds row 0 while ZA0..4 receive the preceding batch's inverse.
.macro P22_NEXT_DIAG off
    .set p22i,0
    .irp r,23,24,25,26,27,28,8,10
        ldr w\r,[x3,#(\off+4*p22i)]
        add x\r,x1,x\r
        .set p22i,p22i+1
    .endr
#if P22_INV == 2
    .set p22i,0
    .irp r,23,24,25,26,27,28,8,10
        mov w12,#p22i
        ld1d {za5h.d[w12,0]},p3/z,[x\r]
        .set p22i,p22i+1
    .endr
#endif
.endm
#endif
.macro P16_LOAD
    .irp cell,0,1,2,3,4,5,6,7
        mov w12, #\cell
#if P22_INV
        .if \cell == 6
            mov x7,x8
        .elseif \cell == 7
            mov x7,x10
        .elseif \cell == 0
            mov x7,x23
        .elseif \cell == 1
            mov x7,x24
        .elseif \cell == 2
            mov x7,x25
        .elseif \cell == 3
            mov x7,x26
        .elseif \cell == 4
            mov x7,x27
        .elseif \cell == 5
            mov x7,x28
        .endif
#else
        ldr w7, [x3, #(4*\cell)]
        add x7, x1, x7
#endif
#if P22_INV != 2
        ld1d {za0h.d[w12, 0]}, p3/z, [x7]
#endif
        ld1d {za1h.d[w12, 0]}, p3/z, [x7, x19, lsl #3]
        ld1d {za2h.d[w12, 0]}, p3/z, [x7, x20, lsl #3]
        ld1d {za3h.d[w12, 0]}, p3/z, [x7, x21, lsl #3]
        ld1d {za4h.d[w12, 0]}, p3/z, [x7, x22, lsl #3]
    .endr
    P16_COL_TO 0,0,5,10,15,20
    P16_COL_TO 1,1,6,11,16,21
    P16_COL_TO 2,2,7,12,17,22
    P16_COL_TO 3,3,8,13,18,23
    P16_COL_TO 4,4,9,14,19,24
.endm
.macro P16_COL_TO lane,a,b,c,d,e
    mov w12, #\lane
#if P22_INV == 2
    mov z\a\().d, p0/m, za5v.d[w12, 0]
#else
    mov z\a\().d, p0/m, za0v.d[w12, 0]
#endif
    mov z\b\().d, p0/m, za1v.d[w12, 0]
    mov z\c\().d, p0/m, za2v.d[w12, 0]
    mov z\d\().d, p0/m, za3v.d[w12, 0]
    mov z\e\().d, p0/m, za4v.d[w12, 0]
.endm
.macro P16_STORE
    .irp cell,0,1,2,3,4,5,6,7
        mov w12, #\cell
#if P16_ZSTORE
        mov z0.d, p3/m, za0h.d[w12, 0]
        mov z1.d, p3/m, za1h.d[w12, 0]
        mov z2.d, p3/m, za2h.d[w12, 0]
        mov z3.d, p3/m, za3h.d[w12, 0]
        mov z4.d, p3/m, za4h.d[w12, 0]
        st1d {z0.d}, p3, [x4]
        st1d {z1.d}, p3, [x4, x19, lsl #3]
        st1d {z2.d}, p3, [x4, x20, lsl #3]
        st1d {z3.d}, p3, [x4, x21, lsl #3]
        st1d {z4.d}, p3, [x4, x22, lsl #3]
#else
        st1d {za0h.d[w12, 0]}, p3, [x4]
        st1d {za1h.d[w12, 0]}, p3, [x4, x19, lsl #3]
        st1d {za2h.d[w12, 0]}, p3, [x4, x20, lsl #3]
        st1d {za3h.d[w12, 0]}, p3, [x4, x21, lsl #3]
        st1d {za4h.d[w12, 0]}, p3, [x4, x22, lsl #3]
#endif
        add x4, x4, #200
    .endr
.endm
.macro P16_WRITE_COL col
        mov w12, #0
        mov za\col\()v.d[w12, 0], p0/m, z25.d
        mov w12, #1
        mov za\col\()v.d[w12, 0], p0/m, z26.d
        mov w12, #2
        mov za\col\()v.d[w12, 0], p0/m, z27.d
        mov w12, #3
        mov za\col\()v.d[w12, 0], p0/m, z28.d
        mov w12, #4
        mov za\col\()v.d[w12, 0], p0/m, z29.d
.endm

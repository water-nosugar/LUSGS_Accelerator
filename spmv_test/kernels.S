// x0 block rows, x1 row_ptr, x2 col_ind, x3 column-major blocks, x4 x, x5 y.
.text
.macro SPMV name, bs, streaming
.global \name
.type \name,%function
\name:
.if \streaming
    sub sp, sp, #64
    stp d8,d9,[sp]
    stp d10,d11,[sp,#16]
    stp d12,d13,[sp,#32]
    stp d14,d15,[sp,#48]
    smstart
.endif
    ptrue p0.d, vl\bs
.if \streaming
    index z5.d,#0,#1
    .if 0 < \bs
        cmpeq p1.d,p0/z,z5.d,#0
    .endif
    .if 1 < \bs
        cmpeq p2.d,p0/z,z5.d,#1
    .endif
    .if 2 < \bs
        cmpeq p3.d,p0/z,z5.d,#2
    .endif
    .if 3 < \bs
        cmpeq p4.d,p0/z,z5.d,#3
    .endif
    .if 4 < \bs
        cmpeq p5.d,p0/z,z5.d,#4
    .endif
    .if 5 < \bs
        cmpeq p6.d,p0/z,z5.d,#5
    .endif

.endif
    mov x6,#0
    mov x11,#(8*\bs)
.Lrow\@:
    ldr w7,[x1,x6,lsl #2]
    add x6,x6,#1
    ldr w8,[x1,x6,lsl #2]
.if \streaming
    zero {za}
.else
    dup z0.d,#0
.endif
.Ledge\@:
    cmp w7,w8
    b.hs .Lstore\@
    ldr w9,[x2,x7,lsl #2]
    madd x9,x9,x11,x4
    ld1d {z2.d},p0/z,[x9]
    .irp k,0,1,2,3,4,5,6,7
        .if \k < \bs
            ld1d {z1.d},p0/z,[x3]
            .if \streaming
                .if \k < 6
                    .if \k == 0
                        fmopa za0.d,p0/m,p1/m,z1.d,z2.d
                    .endif
                    .if \k == 1
                        fmopa za0.d,p0/m,p2/m,z1.d,z2.d
                    .endif
                    .if \k == 2
                        fmopa za0.d,p0/m,p3/m,z1.d,z2.d
                    .endif
                    .if \k == 3
                        fmopa za0.d,p0/m,p4/m,z1.d,z2.d
                    .endif
                    .if \k == 4
                        fmopa za0.d,p0/m,p5/m,z1.d,z2.d
                    .endif
                    .if \k == 5
                        fmopa za0.d,p0/m,p6/m,z1.d,z2.d
                    .endif
                .else
                    cmpeq p7.d,p0/z,z5.d,#\k
                    fmopa za0.d,p0/m,p7/m,z1.d,z2.d
                .endif
            .else
                dup z3.d,z2.d[\k]
                fmla z0.d,p0/m,z1.d,z3.d
            .endif
            add x3,x3,#(8*\bs)
        .endif
    .endr
    add x7,x7,#1
    b .Ledge\@
.Lstore\@:
.if \streaming
    .irp r,0,1,2,3,4,5,6,7
        .if \r < \bs
            mov w12,#\r
            mov z1.d,p0/m,za0h.d[w12,0]
            faddv d0,p0,z1.d
            str d0,[x5,#(8*\r)]
        .endif
    .endr
.else
    st1d {z0.d},p0,[x5]
.endif
    add x5,x5,x11
    cmp x6,x0
    b.lo .Lrow\@
.if \streaming
    smstop
    ldp d8,d9,[sp]
    ldp d10,d11,[sp,#16]
    ldp d12,d13,[sp,#32]
    ldp d14,d15,[sp,#48]
    add sp,sp,#64
.endif
    ret
.size \name,.-\name
.endm
SPMV sve5,5,0
SPMV sve8,8,0
SPMV sme5,5,1
SPMV sme8,8,1

.macro SPMV_SME_COL name, bs
.global \name
.type \name,%function
\name:
    sub sp, sp, #64
    stp d8,d9,[sp]
    stp d10,d11,[sp,#16]
    stp d12,d13,[sp,#32]
    stp d14,d15,[sp,#48]
    smstart
    ptrue p0.d, vl\bs
    ptrue p1.d, vl1
    mov w12, wzr
    mov x6,#0
    mov x11,#(8*\bs)
.Lrow\@:
    ldr w7,[x1,x6,lsl #2]
    add x6,x6,#1
    ldr w8,[x1,x6,lsl #2]
    zero {za}
.Ledge\@:
    cmp w7,w8
    b.hs .Lstore\@
    ldr w9,[x2,x7,lsl #2]
    madd x9,x9,x11,x4
    ld1d {z2.d},p0/z,[x9]
    .irp k,0,1,2,3,4,5,6,7
        .if \k < \bs
            ld1d {z1.d},p0/z,[x3]
            .if \k == 0
                fmopa za0.d,p0/m,p1/m,z1.d,z2.d
            .else
                dup z3.d,z2.d[\k]
                fmopa za0.d,p0/m,p1/m,z1.d,z3.d
            .endif
            add x3,x3,#(8*\bs)
        .endif
    .endr
    add x7,x7,#1
    b .Ledge\@
.Lstore\@:
    mov z0.d,p0/m,za0v.d[w12,0]
    st1d {z0.d},p0,[x5]
    add x5,x5,x11
    cmp x6,x0
    b.lo .Lrow\@
    smstop
    ldp d8,d9,[sp]
    ldp d10,d11,[sp,#16]
    ldp d12,d13,[sp,#32]
    ldp d14,d15,[sp,#48]
    add sp,sp,#64
    ret
.size \name,.-\name
.endm

.macro SPMV_SSVE name, bs
.global \name
.type \name,%function
\name:
    sub sp, sp, #64
    stp d8,d9,[sp]
    stp d10,d11,[sp,#16]
    stp d12,d13,[sp,#32]
    stp d14,d15,[sp,#48]
    smstart
    ptrue p0.d, vl\bs
    mov x6,#0
    mov x11,#(8*\bs)
.Lrow\@:
    ldr w7,[x1,x6,lsl #2]
    add x6,x6,#1
    ldr w8,[x1,x6,lsl #2]
    dup z0.d,#0
.Ledge\@:
    cmp w7,w8
    b.hs .Lstore\@
    ldr w9,[x2,x7,lsl #2]
    madd x9,x9,x11,x4
    ld1d {z2.d},p0/z,[x9]
    .irp k,0,1,2,3,4,5,6,7
        .if \k < \bs
            ld1d {z1.d},p0/z,[x3]
            dup z3.d,z2.d[\k]
            fmla z0.d,p0/m,z1.d,z3.d
            add x3,x3,#(8*\bs)
        .endif
    .endr
    add x7,x7,#1
    b .Ledge\@
.Lstore\@:
    st1d {z0.d},p0,[x5]
    add x5,x5,x11
    cmp x6,x0
    b.lo .Lrow\@
    smstop
    ldp d8,d9,[sp]
    ldp d10,d11,[sp,#16]
    ldp d12,d13,[sp,#32]
    ldp d14,d15,[sp,#48]
    add sp,sp,#64
    ret
.size \name,.-\name
.endm

// Four CSR rows issue FMOPA in tile order. Process the shared edge prefix
// in lockstep, then finish each row in CSR order.
.macro PP_EDGE tile, bs, idx, stop
.Ldrain\@:
    cmp \idx, \stop
    b.hs .Ldrain_done\@
    ldr w17, [x2, \idx, lsl #2]
    madd x17, x17, x23, x4
    ld1d {z4.d}, p0/z, [x17]
    madd x17, \idx, x24, x3
    .irp k,0,1,2,3,4,5,6,7
        .if \k < \bs
            ld1d {z0.d}, p0/z, [x17]
            .if \k == 0
                fmopa \tile\().d, p0/m, p1/m, z0.d, z4.d
            .else
                dup z16.d, z4.d[\k]
                fmopa \tile\().d, p0/m, p1/m, z0.d, z16.d
            .endif
            add x17, x17, x23
        .endif
    .endr
    add \idx, \idx, #1
    b .Ldrain\@
.Ldrain_done\@:
.endm

.macro PP_MVM_CELL tile, pos, ptr, k
    ld1d {z0.d}, p0/z, [\ptr]
    .if \k == 0
        fmopa \tile\().d, p0/m, p1/m, z0.d, z\pos\().d
    .else
        dup z16.d, z\pos\().d[\k]
        fmopa \tile\().d, p0/m, p1/m, z0.d, z16.d
    .endif
    add \ptr, \ptr, x23
.endm

.macro PP_LOAD_INPUT idx, z, ptr
    ldr w17, [x2, \idx, lsl #2]
    madd x17, x17, x23, x4
    ld1d {\z\().d}, p0/z, [x17]
    madd \ptr, \idx, x24, x3
.endm

.macro PP_FILL bs, a, b, c, d
    zero {\a\().d,\b\().d,\c\().d,\d\().d}
    add x17, x1, x6, lsl #2
    ldp w8, w9, [x17]
    ldp w10, w11, [x17, #8]
    ldp w13, w14, [x17, #4]
    ldp w15, w16, [x17, #12]
.Ledge4\@:
    cmp x8, x13
    ccmp x9, x14, #2, lo
    ccmp x10, x15, #2, lo
    ccmp x11, x16, #2, lo
    b.hs .Ldrains\@
    PP_LOAD_INPUT x8, z4, x19
    PP_LOAD_INPUT x9, z5, x20
    PP_LOAD_INPUT x10, z6, x21
    PP_LOAD_INPUT x11, z7, x22
    .irp k,0,1,2,3,4,5,6,7
        .if \k < \bs
            PP_MVM_CELL \a, 4, x19, \k
            PP_MVM_CELL \b, 5, x20, \k
            PP_MVM_CELL \c, 6, x21, \k
            PP_MVM_CELL \d, 7, x22, \k
        .endif
    .endr
    .irp idx,x8,x9,x10,x11
        add \idx, \idx, #1
    .endr
    b .Ledge4\@
.Ldrains\@:
    PP_EDGE \a, \bs, x8, x13
    PP_EDGE \b, \bs, x9, x14
    PP_EDGE \c, \bs, x10, x15
    PP_EDGE \d, \bs, x11, x16
    add x6, x6, #4
.endm

.macro PP_STORE tile
    mov z0.d, p0/m, \tile\()v.d[w12, 0]
    st1d {z0.d}, p0, [x5]
    add x5, x5, x23
.endm

.macro SPMV_PP name, bs
.global \name
.type \name,%function
\name:
    stp x19, x20, [sp, #-48]!
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    sub sp, sp, #64
    stp d8, d9, [sp]
    stp d10, d11, [sp, #16]
    stp d12, d13, [sp, #32]
    stp d14, d15, [sp, #48]
    smstart
    ptrue p0.d, vl\bs
    ptrue p1.d, vl1
    mov w12, wzr
    mov x6, #0
    mov x23, #(8*\bs)
    mov x24, #(8*\bs*\bs)
    cmp x0, #4
    b.lo .Ltail\@
    sub x7, x0, #4
    PP_FILL \bs, za0, za1, za2, za3
.LA_ready\@:
    cmp x6, x7
    b.hi .Lflush_a\@
    PP_FILL \bs, za4, za5, za6, za7
    .irp t,za0,za1,za2,za3
        PP_STORE \t
    .endr
    cmp x6, x7
    b.hi .Lflush_b\@
    PP_FILL \bs, za0, za1, za2, za3
    .irp t,za4,za5,za6,za7
        PP_STORE \t
    .endr
    b .LA_ready\@
.Lflush_a\@:
    .irp t,za0,za1,za2,za3
        PP_STORE \t
    .endr
    b .Ltail\@
.Lflush_b\@:
    .irp t,za4,za5,za6,za7
        PP_STORE \t
    .endr
.Ltail\@:
    cmp x6, x0
    b.hs .Ldone\@
    add x17, x1, x6, lsl #2
    ldp w8, w13, [x17]
    zero {za0.d}
    PP_EDGE za0, \bs, x8, x13
    PP_STORE za0
    add x6, x6, #1
    b .Ltail\@
.Ldone\@:
    smstop
    ldp d8, d9, [sp]
    ldp d10, d11, [sp, #16]
    ldp d12, d13, [sp, #32]
    ldp d14, d15, [sp, #48]
    add sp, sp, #64
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x19, x20, [sp], #48
    ret
.size \name,.-\name
.endm

SPMV_PP sme_col5_pp8,5
SPMV_PP sme_col8_pp8,8

SPMV_SME_COL sme_col5,5
SPMV_SME_COL sme_col8,8
SPMV_SSVE ssve5,5
SPMV_SSVE ssve8,8
.section .note.GNU-stack,"",%progbits

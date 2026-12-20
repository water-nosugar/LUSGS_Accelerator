// x0=SELL slices, x1=column-major inverse, x2=degrees, x3=slots,
// x4=raw row-major blocks, x5=packed coefficients, x6=optional packed R.
// Pairs of cells occupy the low/high words of each active double lane.
.macro P22_PAIR_STORE dst
    fcvt z4.s,p0/m,z0.d
    fcvt z5.s,p0/m,z2.d
    fcvtnt z4.s,p0/m,z1.d
    fcvtnt z5.s,p0/m,z3.d
    st1w {z4.s},p3,[\dst]
    add \dst,\dst,#40
    st1w {z5.s},p3,[\dst]
    add \dst,\dst,#40
.endm
.global p22_raw
.type p22_raw,%function
p22_raw:
    SAVE_LOW
    mrs x14,fpsr
    smstart
    msr fpsr,x14
    ptrue p0.d,vl5
    mov x7,#200
    mov x8,#10
    whilelo p3.s,xzr,x8
    adr x17,.Lzeros
1:
    cbz x6,2f
    add x9,x1,#200
    add x10,x1,#400
    add x11,x1,#600
    .rept 5
        ld1d {z0.d},p0/z,[x1]
        ld1d {z1.d},p0/z,[x9]
        ld1d {z2.d},p0/z,[x10]
        ld1d {z3.d},p0/z,[x11]
        add x1,x1,#40
        add x9,x9,#40
        add x10,x10,#40
        add x11,x11,#40
        P22_PAIR_STORE x6
    .endr
    add x1,x1,#600
2:
    ldr w8,[x2],#4
    cbz w8,4f
3:
    ldp w9,w10,[x3]
    ldp w11,w13,[x3,#8]
    add x3,x3,#16
    .irp i,9,10,11,13
        cmn w\i,#1
        madd x\i,x\i,x7,x4
        csel x\i,x17,x\i,eq
    .endr
    .irp k,0,1,2,3,4
        mov w12,#\k
        ld1d {za0h.d[w12,0]},p0/z,[x9]
        ld1d {za1h.d[w12,0]},p0/z,[x10]
        ld1d {za2h.d[w12,0]},p0/z,[x11]
        ld1d {za3h.d[w12,0]},p0/z,[x13]
        add x9,x9,#40
        add x10,x10,#40
        add x11,x11,#40
        add x13,x13,#40
    .endr
    .irp k,0,1,2,3,4
        mov w12,#\k
        mov z0.d,p0/m,za0v.d[w12,0]
        mov z1.d,p0/m,za1v.d[w12,0]
        mov z2.d,p0/m,za2v.d[w12,0]
        mov z3.d,p0/m,za3v.d[w12,0]
        P22_PAIR_STORE x5
    .endr
    subs w8,w8,#1
    b.ne 3b
4:
    subs x0,x0,#1
    b.ne 1b
    mrs x0,fpsr
    smstop
    msr fpsr,x0
    RESTORE_LOW
    ret
.size p22_raw,.-p22_raw

// T8 always writes L before U in this arena. x30 is the U base for eligible
// slices and zero otherwise. This also handles the pending last L group
// drained by the first U group. z30/z31 survive until g is produced.
.macro P22_BEGIN
    mov x30,xzr
    ldr x12,[x28,#P6LV_L_SCELL]
    cbz x12,.Lskip\@
    ldr x29,[sp,#48]
    add x12,x29,x3,lsl #4
    str x12,[sp,#48]
    cmp w3,#3
    b.ne .Lskip\@
    ldr x30,[x28,#P6LV_U_DST_BLK]
    dup z30.s,#0
    dup z31.s,#0
.Lskip\@:
.endm

.macro P22_CONSUME lane
    cmp x6,x30
    b.hs .Lskip\@
    ldr x3,[x28,#P6LV_L_SCELL]
        ldr w12,[x29,#(4*0)]
        add x12,x3,x12,lsl #2
        ld1rw {z0.s},p3/z,[x12,#(4*\lane)]
        ldr w12,[x29,#(4*1)]
        add x12,x3,x12,lsl #2
        ld1rw {z1.s},p3/z,[x12,#(4*\lane)]
        ldr w12,[x29,#(4*2)]
        add x12,x3,x12,lsl #2
        ld1rw {z2.s},p3/z,[x12,#(4*\lane)]
        ldr w12,[x29,#(4*3)]
        add x12,x3,x12,lsl #2
        ld1rw {z3.s},p3/z,[x12,#(4*\lane)]
    trn1 z0.s,z0.s,z1.s
    trn1 z2.s,z2.s,z3.s
    fmls z30.s,p3/m,z4.s,z0.s
    fmls z31.s,p3/m,z5.s,z2.s
    .if \lane==4
        add x29,x29,#16
    .endif
.Lskip\@:
.endm

.macro P22_FINISH
    cbz x30,.Lskip\@
    uzp1 z4.s,z30.s,z30.s
    uzp2 z5.s,z30.s,z30.s
    uzp1 z6.s,z31.s,z31.s
    uzp2 z7.s,z31.s,z31.s
    // Y and NEG_Z arguments point into the global v and term at tile start.
    ldr x10,[x3,#P34A_Y]
    ldr x11,[x3,#P34A_NEG_Z]
    add x10,x10,x7,lsl #5
    mov x12,#20
    madd x11,x7,x12,x11
    ptrue p4.s,vl5
    dup z30.s,#0
        fcvt z0.s,p0/m,z0.d
        uzp1 z0.s,z0.s,z0.s
        fcvt z1.s,p0/m,z1.d
        uzp1 z1.s,z1.s,z1.s
        fcvt z2.s,p0/m,z2.d
        uzp1 z2.s,z2.s,z2.s
        fcvt z3.s,p0/m,z3.d
        uzp1 z3.s,z3.s,z3.s
    fadd z4.s,p4/m,z4.s,z0.s
    fadd z5.s,p4/m,z5.s,z1.s
    fadd z6.s,p4/m,z6.s,z2.s
    fadd z7.s,p4/m,z7.s,z3.s
        st1w {z4.s},p4,[x11]
        fadd z4.s,p4/m,z4.s,z30.s
        st1w {z4.s},p4,[x10]
        add x11,x11,#20
        add x10,x10,#32
        st1w {z5.s},p4,[x11]
        fadd z5.s,p4/m,z5.s,z30.s
        st1w {z5.s},p4,[x10]
        add x11,x11,#20
        add x10,x10,#32
        st1w {z6.s},p4,[x11]
        fadd z6.s,p4/m,z6.s,z30.s
        st1w {z6.s},p4,[x10]
        add x11,x11,#20
        add x10,x10,#32
        st1w {z7.s},p4,[x11]
        fadd z7.s,p4/m,z7.s,z30.s
        st1w {z7.s},p4,[x10]
        add x11,x11,#20
        add x10,x10,#32
.Lskip\@:
.endm

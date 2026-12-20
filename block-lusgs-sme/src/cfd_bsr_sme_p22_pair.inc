// Two consecutive SELL slices of degree 3, always within one level.
// The next four zipped vectors are live only until their last column.
.macro V22 a,b,c,d,off
    ldp w10,w11,[x3,#\off]
    ldp w12,w13,[x3,#(\off+8)]
    ld1w {\a\().s},p0/z,[x6,x10,lsl #2]
    ld1w {\b\().s},p0/z,[x6,x11,lsl #2]
    ld1w {\c\().s},p0/z,[x6,x12,lsl #2]
    ld1w {\d\().s},p0/z,[x6,x13,lsl #2]
    zip1 \a\().s,\a\().s,\b\().s
    zip1 \c\().s,\c\().s,\d\().s
.endm
.macro PF22 off
    ldp w10,w11,[x3,#(\off+96)]
    ldp w12,w13,[x3,#(\off+104)]
    .irp r,x10,x11,x12,x13
        add \r,x6,\r,lsl #2
        prfm pldl1keep,[\r]
    .endr
.endm
.macro EDGE22 off,a,b,c,d
#if P22_PAIR != 3
    PF22 \off
    PF22 (\off+48)
#endif
    .irp k,0,1,2,3,4
#if P22_PAIR == 3
        .if \k == 0
            prfm pldl1keep,[x9,#1200]
        .endif
#else
        prfm pldl1keep,[x4,#1200]
        prfm pldl1keep,[x9,#1200]
#endif
        ld1w {z0.s},p3/z,[x4]
        ld1w {z1.s},p3/z,[x9]
        add x4,x4,#40
        add x9,x9,#40
        ld1w {z2.s},p3/z,[x4]
        ld1w {z3.s},p3/z,[x9]
        add x4,x4,#40
        add x9,x9,#40
        dup z28.d,\a\().d[\k]
        dup z29.d,\c\().d[\k]
        dup z30.d,\b\().d[\k]
        dup z31.d,\d\().d[\k]
        fmls z20.s,p3/m,z0.s,z28.s
        fmls z22.s,p3/m,z1.s,z29.s
        fmls z21.s,p3/m,z2.s,z30.s
        fmls z23.s,p3/m,z3.s,z31.s
#if P22_PAIR >= 2
        .if \off == 0
            .if \k == 1
                V22 z24,z25,z26,z27,16
            .elseif \k == 3
                V22 z5,z7,z17,z19,64
            .endif
        .elseif \off == 16
            .if \k == 1
                V22 z4,z6,z16,z18,32
            .elseif \k == 3
                V22 z6,z7,z18,z19,80
            .endif
        .endif
#endif
    .endr
.endm
.macro PAIR22 pass
    dup z22.s,#0
    dup z23.s,#0
    add x9,x4,#1200
    V22 z4,z5,z6,z7,0
    V22 z16,z17,z18,z19,48
    EDGE22 0,z4,z6,z16,z18
#if P22_PAIR == 1
    .irp e,16,32
        V22 z4,z5,z6,z7,\e
        V22 z16,z17,z18,z19,(\e+48)
        EDGE22 \e,z4,z6,z16,z18
    .endr
#else
    EDGE22 16,z24,z26,z5,z17
    EDGE22 32,z4,z16,z6,z18
#endif
    add x3,x3,#96
    add x2,x2,#4
    mov x4,x9
    sub x1,x1,#1
    uzp1 z0.s,z20.s,z20.s
    uzp2 z1.s,z20.s,z20.s
    uzp1 z2.s,z21.s,z21.s
    uzp2 z3.s,z21.s,z21.s
    .irp z,z0,z1,z2,z3
        PUT \z,\pass,x8
        add x8,x8,#32
    .endr
    mov z20.d,z22.d
    mov z21.d,z23.d
.endm

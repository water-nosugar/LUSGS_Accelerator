// SPDX-License-Identifier: BSD-3-Clause
// Single RHS. Streaming VL=512. ZA0-3 hold independent five-row products.
// The caller checks FP exceptions across all six passes and handles retry.
.text
.macro SAVE_LOW
    stp d8,d9,[sp,#-64]!
    stp d10,d11,[sp,#16]
    stp d12,d13,[sp,#32]
    stp d14,d15,[sp,#48]
.endm
.macro RESTORE_LOW
    ldp d10,d11,[sp,#16]
    ldp d12,d13,[sp,#32]
    ldp d14,d15,[sp,#48]
    ldp d8,d9,[sp],#64
.endm
.macro NARROW z, ptr
    ld1d {\z\().d}, p2/z, [\ptr]
    fcvt \z\().s, p2/m, \z\().d
    uzp1 \z\().s, \z\().s, \z\().s
.endm

// One cell. On F: t=g-Lh, h=t+u_old. On B: u=-Ux, x=t+u.
// x5 points at packed FP32 terms. x6 points at 32-byte neighbor vectors.
// x7 is g on F, null on B1/B2, original-order output on B3.
.macro PUT z, pass, off
    .if (\pass == 0) || (\pass == 3)
#if P22_G
        ld1w {z28.s},p0/z,[x7]
        add x7,x7,#20
#else
        NARROW z28,x7
        add x7,x7,#40
#endif
        fadd \z\().s,p0/m, \z\().s, z28.s
    .endif
    .if \pass == 3
        dup z29.s,#0
    .else
        ld1w {z29.s},p0/z,[x5]
    .endif
    .if \pass != 2
        st1w {\z\().s},p0,[x5]
    .endif
    add x5,x5,#20
    fadd \z\().s,p0/m, \z\().s, z29.s
#if P22_LATE == 1
    // E0 isolates R cost. Break the unstable raw-block feedback chain.
    dup \z\().s,#0
#endif
    st1w {\z\().s},p0,[\off]
    .if \pass == 2
        ldr w16,[x17],#4
        mov x15,#40
        madd x16,x16,x15,x7
        zip1 z28.s,\z\().s,\z\().s
        fcvt z28.d,p2/m,z28.s
        st1d {z28.d},p2,[x16]
    .endif
.endm
#if P22_PAIR
#include "cfd_bsr_sme_p22_pair.inc"
#endif
.macro STEP
    ldp w10,w11,[x3]
    ldp w12,w13,[x3,#8]
    add x3,x3,#16
#if P22_HOTV
    .irp r,w10,w11,w12,w13
        and \r,\r,#1023
    .endr
#endif
#if P18_PAIRS
    ldp w14,w15,[x3,#80]
#if P22_HOTV
    and w14,w14,#1023
    and w15,w15,#1023
#endif
    add x14,x6,x14,lsl #2
    add x15,x6,x15,lsl #2
    prfm pldl1keep,[x14]
    prfm pldl1keep,[x15]
    ldp w14,w15,[x3,#88]
#if P22_HOTV
    and w14,w14,#1023
    and w15,w15,#1023
#endif
    add x14,x6,x14,lsl #2
    add x15,x6,x15,lsl #2
    prfm pldl1keep,[x14]
    prfm pldl1keep,[x15]
#endif
    ld1w {z4.s},p0/z,[x6,x10,lsl #2]
    ld1w {z5.s},p0/z,[x6,x11,lsl #2]
    ld1w {z6.s},p0/z,[x6,x12,lsl #2]
    ld1w {z7.s},p0/z,[x6,x13,lsl #2]
#if P18_PAIRS
    zip1 z4.s,z4.s,z5.s
    zip1 z6.s,z6.s,z7.s
    .irp k,0,1,2,3,4
        prfm pldl1keep,[x4,#1200]
        ld1w {z0.s},p3/z,[x4]
        add x4,x4,#40
        ld1w {z1.s},p3/z,[x4]
        add x4,x4,#40
        dup z2.d,z4.d[\k]
        dup z3.d,z6.d[\k]
        fmls z20.s,p3/m,z0.s,z2.s
        fmls z21.s,p3/m,z1.s,z3.s
    .endr
#else
    .irp k,0,1,2,3,4
        prfm pldl1keep,[x4,#1200]
        ld2w {z0.s,z1.s},p0/z,[x4]
        add x4,x4,#40
        ld2w {z2.s,z3.s},p0/z,[x4]
        add x4,x4,#40
        .if \k == 0
            fmops za0.s,p0/m,p1/m,z0.s,z4.s
            fmops za1.s,p0/m,p1/m,z1.s,z5.s
            fmops za2.s,p0/m,p1/m,z2.s,z6.s
            fmops za3.s,p0/m,p1/m,z3.s,z7.s
        .else
            dup z16.s,z4.s[\k]
            dup z17.s,z5.s[\k]
            dup z18.s,z6.s[\k]
            dup z19.s,z7.s[\k]
            fmops za0.s,p0/m,p1/m,z0.s,z16.s
            fmops za1.s,p0/m,p1/m,z1.s,z17.s
            fmops za2.s,p0/m,p1/m,z2.s,z18.s
            fmops za3.s,p0/m,p1/m,z3.s,z19.s
        .endif
    .endr
#endif
.endm
// x0 -> Level: count, first, deg, col, blocks, term, vector, g/out, order
.macro LEVEL name, pass
.global \name
.type \name,%function
\name:
#if !P18_PAIRS
    SAVE_LOW
    mrs x14,fpsr
    smstart
    msr fpsr,x14
#endif
    mov x10,#10
    whilelo p3.s,xzr,x10
    ptrue p0.s,vl5
    ptrue p1.s,vl1
    ptrue p2.d,vl5
    ldp x1,x8,[x0]
    ldp x2,x3,[x0,#16]
    ldp x4,x5,[x0,#32]
    ldp x6,x7,[x0,#48]
    ldr x17,[x0,#64]
#if P22_LATE >= 2
    ldr x0,[x0,#72]
#endif
    add x8,x6,x8,lsl #5
.Lslice\@:
    ldr w9,[x2],#4
#if P18_PAIRS
    dup z20.s,#0
    dup z21.s,#0
#else
    zero {za}
#endif
    cmp w9,#3
    b.ne .Lgeneral\@
#if P22_PAIR
    cmp x1,#2
    b.lo .Lone\@
    ldr w10,[x2]
    cmp w10,#3
    b.ne .Lone\@
    PAIR22 \pass
    b .Ldrain\@
.Lone\@:
#endif
#if P22_HOTM
    add x9,x4,#1200
    ldr x4,[x0,#32]
#endif
    .rept 3
        STEP
    .endr
#if P22_HOTM
    mov x4,x9
#endif
    b .Ldrain\@
.Lgeneral\@:
    cbz w9,.Ldrain\@
.Ledge\@:
    STEP
    subs w9,w9,#1
    b.ne .Ledge\@
.Ldrain\@:
#if P22_LATE >= 2
    cbz x0,.Ltransformed\@
    dup z22.s,#0
    dup z23.s,#0
    .irp k,0,1,2,3,4
        ld1w {z0.s},p3/z,[x0]
        add x0,x0,#40
        ld1w {z1.s},p3/z,[x0]
        add x0,x0,#40
        dup z2.d,z20.d[\k]
        dup z3.d,z21.d[\k]
        fmla z22.s,p3/m,z0.s,z2.s
        fmla z23.s,p3/m,z1.s,z3.s
    .endr
    mov z20.d,z22.d
    mov z21.d,z23.d
.Ltransformed\@:
#endif
#if P18_PAIRS
    uzp1 z0.s,z20.s,z20.s
    uzp2 z1.s,z20.s,z20.s
    uzp1 z2.s,z21.s,z21.s
    uzp2 z3.s,z21.s,z21.s
#else
    mov w12,wzr
    mov z0.s,p0/m,za0v.s[w12,0]
    mov z1.s,p0/m,za1v.s[w12,0]
    mov z2.s,p0/m,za2v.s[w12,0]
    mov z3.s,p0/m,za3v.s[w12,0]
#endif
    .irp z,z0,z1,z2,z3
        PUT \z,\pass,x8
        add x8,x8,#32
    .endr
    subs x1,x1,#1
    b.ne .Lslice\@
    mrs x0,fpsr
#if !P18_PAIRS
    smstop
    msr fpsr,x0
    RESTORE_LOW
#endif
    ret
.size \name,.-\name
.endm
LEVEL p18_f,0
LEVEL p18_b,1
LEVEL p18_last,2
#if P22_B2
LEVEL p22_first,3
#endif

// x0 inverse (column-major), x1 original b, x2 order, x3 g, x4 rows.
// Safe in place: each 200-byte input dies before its 40-byte output.
.global p18_g
.type p18_g,%function
p18_g:
    ptrue p2.d,vl5
    mov x5,#40
1:
    ldr w6,[x2],#4
    madd x6,x6,x5,x1
    ld1d {z6.d},p2/z,[x6]
    dup z0.d,#0
    .irp k,0,1,2,3,4
        ld1d {z1.d},p2/z,[x0]
        add x0,x0,#40
        dup z2.d,z6.d[\k]
        fmla z0.d,p2/m,z1.d,z2.d
    .endr
    st1d {z0.d},p2,[x3]
    add x3,x3,#40
    subs x4,x4,#1
    b.ne 1b
    ret
.size p18_g,.-p18_g

// Four inverses remain in z8..27 across every edge of this slice.
// x0: slices, x1: inv, x2: degrees, x3: source slots, x4: raw,
// x5: output, x6: optional P19 destination offsets in float words.
.macro SOURCE reg,ptr
    NARROW \reg,\ptr
    add \ptr,\ptr,#40
.endm
.macro TRANS name,triples
.global \name
.type \name,%function
\name:
    SAVE_LOW
    mrs x14,fpsr
    smstart
    msr fpsr,x14
    ptrue p0.s,vl5
    ptrue p2.d,vl5
    mov x7,#200
    mov x8,#10
    whilelo p3.s,xzr,x8
    adr x17,.Lzeros
.Lgroup\@:
    ldr w8,[x2],#4
    cbnz w8,.Lstart\@
    add x1,x1,#800
    b .Lnext\@
.Lstart\@:
    .irp reg,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27
        SOURCE z\reg,x1
    .endr
.Lproduct\@:
    ldp w14,w15,[x3,#64]
    ldp w16,w13,[x3,#72]
    .irp i,14,15,16,13
        madd x\i,x\i,x7,x4
        prfm pldl1keep,[x\i]
        prfm pldl1keep,[x\i,#128]
    .endr
    ldp w9,w10,[x3]
    ldp w11,w12,[x3,#8]
    add x3,x3,#16
    .irp i,9,10,11,12
        cmn w\i,#1
        madd x\i,x\i,x7,x4
        csel x\i,x17,x\i,eq
    .endr
    zero {za}
    .irp k,0,1,2,3,4
        SOURCE z0,x9
        SOURCE z1,x10
        SOURCE z2,x11
        SOURCE z3,x12
        .if \k == 0
          fmopa za0.s,p0/m,p0/m,z8.s,z0.s
          fmopa za1.s,p0/m,p0/m,z13.s,z1.s
          fmopa za2.s,p0/m,p0/m,z18.s,z2.s
          fmopa za3.s,p0/m,p0/m,z23.s,z3.s
        .elseif \k == 1
          fmopa za0.s,p0/m,p0/m,z9.s,z0.s
          fmopa za1.s,p0/m,p0/m,z14.s,z1.s
          fmopa za2.s,p0/m,p0/m,z19.s,z2.s
          fmopa za3.s,p0/m,p0/m,z24.s,z3.s
        .elseif \k == 2
          fmopa za0.s,p0/m,p0/m,z10.s,z0.s
          fmopa za1.s,p0/m,p0/m,z15.s,z1.s
          fmopa za2.s,p0/m,p0/m,z20.s,z2.s
          fmopa za3.s,p0/m,p0/m,z25.s,z3.s
        .elseif \k == 3
          fmopa za0.s,p0/m,p0/m,z11.s,z0.s
          fmopa za1.s,p0/m,p0/m,z16.s,z1.s
          fmopa za2.s,p0/m,p0/m,z21.s,z2.s
          fmopa za3.s,p0/m,p0/m,z26.s,z3.s
        .else
          fmopa za0.s,p0/m,p0/m,z12.s,z0.s
          fmopa za1.s,p0/m,p0/m,z17.s,z1.s
          fmopa za2.s,p0/m,p0/m,z22.s,z2.s
          fmopa za3.s,p0/m,p0/m,z27.s,z3.s
        .endif
    .endr
    .if \triples
        ldp w9,w10,[x6]
        ldp w11,w13,[x6,#8]
        add x6,x6,#16
        .irp i,9,10,11,13
            add x\i,x5,x\i,lsl #2
        .endr
    .endif
    .irp k,0,1,2,3,4
        mov w12,#\k
        mov z0.s,p0/m,za0v.s[w12,0]
        mov z1.s,p0/m,za1v.s[w12,0]
        mov z2.s,p0/m,za2v.s[w12,0]
        mov z3.s,p0/m,za3v.s[w12,0]
        .if \triples
            st1w {z0.s},p0,[x9]
            st1w {z1.s},p0,[x10]
            st1w {z2.s},p0,[x11]
            st1w {z3.s},p0,[x13]
            add x9,x9,#60
            add x10,x10,#60
            add x11,x11,#60
            add x13,x13,#60
        .else
            zip1 z0.s,z0.s,z1.s
            zip1 z2.s,z2.s,z3.s
            st1w {z0.s},p3,[x5]
            add x5,x5,#40
            st1w {z2.s},p3,[x5]
            add x5,x5,#40
        .endif
    .endr
    subs w8,w8,#1
    b.ne .Lproduct\@
.Lnext\@:
    subs x0,x0,#1
    b.ne .Lgroup\@
    mrs x0,fpsr
    smstop
    msr fpsr,x0
    RESTORE_LOW
    ret
.size \name,.-\name
.endm
TRANS p18_transform,0
TRANS p19_transform,1
.balign 64
.Lzeros: .zero 200

#if P22_LATE
#include "cfd_bsr_sme_p22_late.S.inc"
#endif
// Exponent checks only, no norm, residual, or convergence test.
.global p18_finite
.type p18_finite,%function
p18_finite:
    mov x2,#0
    mov x3,#0x7ff
    dup z1.d,x3
1:
    whilelo p0.d,x2,x1
    ld1d {z0.d},p0/z,[x0,x2,lsl #3]
    and z0.d,z0.d,#0x7ff0000000000000
    lsr z0.d,z0.d,#52
    cmpeq p1.d,p0/z,z0.d,z1.d
    b.any 2f
    incd x2
    cmp x2,x1
    b.lo 1b
    mov w0,#1
    ret
2:
    mov w0,#0
    ret
.size p18_finite,.-p18_finite
.section .note.GNU-stack,"",%progbits

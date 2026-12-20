// Pretransformed direct SGS. Pass 1 accumulates -Lbar*h, then adds g
// before combining t with the previous u. Pass 2 accumulates -Ubar*x,
// then combines u with t. No correction or x += dq.
// x25 = old term (u or t), x26 = h/x, x27 = new term (t or u, null
// on final backward), x28 = g. Fetch the old term before overwriting it.
#if CFD_P13_BCD
.set p13_pack, 0
#else
#define p13_pack 0
#endif
.macro P8D_COMBINE4 pass, cell, a, b, c, d, publish=0
    .if p13_pack
    // B1 consumes h at stride 64. All other reads consume packed u/t.
    madd x8, \cell, x29, x25
    add x9, x8, x29
    add x10, x8, x29, lsl #1
    add x11, x9, x29, lsl #1
    .else
    add x8, x25, \cell, lsl #6
    add x9, x8, #64
    add x10, x8, #128
    add x11, x8, #192
    .endif
    ld1d {z4.d}, p0/z, [x8]
    ld1d {z5.d}, p0/z, [x9]
    ld1d {z6.d}, p0/z, [x10]
    ld1d {z7.d}, p0/z, [x11]
    .if \pass == 1
        mov x15, #40
        madd x15, \cell, x15, x28
        ld1d {z8.d}, p0/z, [x15]
        ld1d {z9.d}, p0/z, [x15, x19, lsl #3]
        ld1d {z10.d}, p0/z, [x15, x20, lsl #3]
        ld1d {z11.d}, p0/z, [x15, x21, lsl #3]
    .endif
    mov w12, wzr
    mov z0.d, p0/m, \a\()v.d[w12, 0]
    mov z1.d, p0/m, \b\()v.d[w12, 0]
    mov z2.d, p0/m, \c\()v.d[w12, 0]
    mov z3.d, p0/m, \d\()v.d[w12, 0]
    .if \pass == 1
        fadd z0.d, p0/m, z0.d, z8.d
        fadd z1.d, p0/m, z1.d, z9.d
        fadd z2.d, p0/m, z2.d, z10.d
        fadd z3.d, p0/m, z3.d, z11.d
    .else
        cbz x27, .Lp8d_last\@
    .endif
    .if p13_pack
    mov x15, #40
    madd x15, \cell, x15, x27
    st1d {z0.d}, p0, [x15]
    st1d {z1.d}, p0, [x15, x19, lsl #3]
    st1d {z2.d}, p0, [x15, x20, lsl #3]
    st1d {z3.d}, p0, [x15, x21, lsl #3]
    .else
    add x15, x27, \cell, lsl #6
    st1d {z0.d}, p0, [x15]; add x15, x15, #64
    st1d {z1.d}, p0, [x15]; add x15, x15, #64
    st1d {z2.d}, p0, [x15]; add x15, x15, #64
    st1d {z3.d}, p0, [x15]
    .endif
.Lp8d_last\@:
    add x15, x26, \cell, lsl #6
    fadd z0.d, p0/m, z0.d, z4.d
    fadd z1.d, p0/m, z1.d, z5.d
    fadd z2.d, p0/m, z2.d, z6.d
    fadd z3.d, p0/m, z3.d, z7.d
    st1d {z0.d}, p0, [x15]; add x15, x15, #64
    st1d {z1.d}, p0, [x15]; add x15, x15, #64
    st1d {z2.d}, p0, [x15]; add x15, x15, #64
    st1d {z3.d}, p0, [x15]
    // Only final backward. x26 still supplies successor values to lower levels.
    .if \publish
    add x12, x6, \cell, lsl #2
    ldp w8, w9, [x12]
    ldp w10, w11, [x12, #8]
    madd x8, x8, x29, x28
    madd x9, x9, x29, x28
    madd x10, x10, x29, x28
    madd x11, x11, x29, x28
    st1d {z0.d}, p0, [x8]
    st1d {z1.d}, p0, [x9]
    st1d {z2.d}, p0, [x10]
    st1d {z3.d}, p0, [x11]
    .endif
.endm

.macro P8D_COMBINE1 pass, publish=0
    .if p13_pack
    madd x15, x0, x29, x25
    .else
    add x15, x25, x7
    .endif
    ld1d {z4.d}, p0/z, [x15]
    mov w12, wzr
    mov z0.d, p0/m, za0v.d[w12, 0]
    .if \pass == 1
        mov x15, #40
        madd x15, x0, x15, x28
        ld1d {z8.d}, p0/z, [x15]
        fadd z0.d, p0/m, z0.d, z8.d
    .else
        cbz x27, .Lp8d_last\@
    .endif
    .if p13_pack
    mov x15, #40
    madd x15, x0, x15, x27
    .else
    add x15, x27, x7
    .endif
    st1d {z0.d}, p0, [x15]
.Lp8d_last\@:
    fadd z0.d, p0/m, z0.d, z4.d
    add x15, x26, x7
    st1d {z0.d}, p0, [x15]
    .if \publish
    ldr w8, [x6, x0, lsl #2]
    madd x8, x8, x29, x28
    st1d {z0.d}, p0, [x8]
    .endif
.endm

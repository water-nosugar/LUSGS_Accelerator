// x17 holds the positive pivot floor and x14 encodes +infinity.
.macro CFD_PIVOT_RECIPROCAL pivot, fail
    fmov x11, \pivot
    and x11, x11, #0x7fffffffffffffff
    cmp x11, x14
    b.hs \fail
    cmp x11, x17
    b.ls \fail
    fdiv d16, d31, \pivot
    // A subnormal pivot can still be flushed by the caller's FPCR.
    fmov x11, d16
    and x11, x11, #0x7fffffffffffffff
    cmp x11, x14
    b.hs \fail
.endm

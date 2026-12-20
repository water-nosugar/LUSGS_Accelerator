// SPDX-License-Identifier: BSD-3-Clause
// One dispatch per half sweep. x11 = fixed flags. The pool validates
// the two lead codes. Each entry is a single branch, indexed in words.
#if CFD_P17_LEAN
// Two matched paths. No lead selection or table of indirect branches.
// Policy 20 is the baseline, policy 21 adds pre-scaled SELL indices.
.macro P17_DISPATCH name, pass, direct, publish
    .p2align 6
\name:
    .set p13_pair, 1
    .set p13_pack, (\pass != 0)
    tbnz w11, #P17_SHIFT, .Lp17_a1\@
    .irp k,0,1
        .set p17_scaled, \k
#if CFD_P17B
        .set .Lp17_pipe, \k
        .set p17_dual, \k * P17B_DUAL
#endif
        .p2align 6
        .if \k
.Lp17_a1\@:
        .endif
        P8_PASS .Lp17_lean\@_\k, \pass, \direct, \publish, 0, 0, 1
    .endr
.endm
#else
.macro P17_DISPATCH name, pass, direct, publish
\name:
    ubfx w8, w11, #P17_SHIFT, #2
    .if \pass == 2
        ubfx w9, w11, #(P17_SHIFT+4), #2
    .else
        ubfx w9, w11, #(P17_SHIFT+2), #2
    .endif
    add w8, w8, w9, lsl #2
    .if (\pass == 2) && !\publish
        // B1 alone uses 64-byte old terms aliasing its output. B2
        // always uses the ordinary 40-byte hint (policy zero).
        tbz w1, #P34_BWD_SET_X_BIT, .Lp17_select\@
        ubfx w9, w11, #(P17_SHIFT+6), #2
        mov w10, #12
        madd w8, w9, w10, w8
    .endif
.Lp17_select\@:
    adr x9, .Lp17_table\@
    add x9, x9, x8, lsl #2
    br x9
.Lp17_table\@:
    .irp k,0,1,2,3,4,5,6,7,8,9,10,11
        b .Lp17_body\@_\k
    .endr
    .if (\pass == 2) && !\publish
    .irp k,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47
        b .Lp17_body\@_\k
    .endr
    .endif
    .set p13_pair, 1
    .set p13_pack, (\pass != 0)
    .irp k,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47
        .if (\k < 12) || ((\pass == 2) && !\publish)
            .set p17_scaled, (\k & 1)
            .set p17_dual, (\k & 2)
            .set p17_lead, 4+2*((\k % 12)/4)
            .set p17_b1, (\k / 12)
            .p2align 6
            P8_PASS .Lp17_body\@_\k, \pass, \direct, \publish, 0, 0, 1
        .endif
    .endr
.endm
#endif
P17_DISPATCH .Lp17_f1, 0, 2, 0
P17_DISPATCH .Lp17_f23, 1, 1, 0
P17_DISPATCH .Lp17_back, 2, 1, 0
P17_DISPATCH .Lp17_publish, 2, 1, 1

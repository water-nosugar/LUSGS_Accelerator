// SPDX-License-Identifier: BSD-3-Clause
// x17 is the optional timing destination, x16 is scratch.
.macro GRID_MARK_FORWARD_END
    cbz x17, .Lgrid_no_time_\@
    dsb sy
    isb
#ifdef CFD_CPU_GRID_GEM5
    mov x16, x0
    .inst 0xff070110             // gem5 m5_rpns
    str x0, [x17]
    mov x0, x16
#else
    mrs x16, cntvct_el0
    str x16, [x17]
#endif
    isb
.Lgrid_no_time_\@:
.endm

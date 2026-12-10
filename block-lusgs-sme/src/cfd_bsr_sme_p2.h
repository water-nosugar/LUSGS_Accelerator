// SPDX-License-Identifier: BSD-3-Clause
#ifndef CFD_BSR_SME_P2_H
#define CFD_BSR_SME_P2_H

// AArch64 offsets for the streaming solve's private argument block.
#define P2_CELLS 0
#define P2_LEVELS 8
#define P2_LEVEL_PTR 16
#define P2_LOWER_ROW 24
#define P2_LOWER_COL 32
#define P2_LOWER 40
#define P2_UPPER_ROW 48
#define P2_UPPER_COL 56
#define P2_UPPER 64
#define P2_DIAGONAL 72
#define P2_INVERSE 80
#define P2_RHS 88
#define P2_X 96
#define P2_FORWARD 104
#define P2_CORRECTION 112
#define P2_RESIDUAL 120
#define P2_MAX_SWEEPS 128
#define P2_RHS_NORM 136
#define P2_TOLERANCE 144
#define P2_NORM_LOW 152
#define P2_NORM_HIGH 160

#define P2_REPORT_SWEEPS 0
#define P2_REPORT_FIRST 8
#define P2_REPORT_RELATIVE 16
#define P2_REPORT_SWEEP 24
#define P2_REPORT_RESIDUAL 40
#define P2_REPORT_NORM 48
#define P2_CONVERGED 0
#define P2_MAX_ITERATIONS 1
#define P2_NONFINITE 2

#if CFD_SME_PHASE2 >= 3
#define P2_STRIDE 64
#define P2_STRIDE_LANES 8
#else
#define P2_STRIDE 40
#define P2_STRIDE_LANES 5
#endif

#ifndef __ASSEMBLER__
typedef struct {
    size_t cells, levels;
    const uint32_t *level_ptr;
    const uint32_t *lower_row, *lower_col;
    const double *lower;
    const uint32_t *upper_row, *upper_col;
    const double *upper, *diagonal, *inverse, *rhs;
    double *x, *forward, *correction, *residual;
    size_t max_sweeps;
    double rhs_norm, tolerance, norm_low, norm_high;
} SmePhase2Args;
#endif
#endif

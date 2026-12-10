#ifndef CFD_BSR_SME_P34_H
#define CFD_BSR_SME_P34_H

#ifndef CFD_SME_P34_FP32
#define CFD_SME_P34_FP32 0
#endif
#ifndef CFD_SME_P35_PREP_SCRATCH
#define CFD_SME_P35_PREP_SCRATCH 0
#endif
#ifndef CFD_SME_P35_PREP_REUSE_INV
#define CFD_SME_P35_PREP_REUSE_INV 0
#endif
#ifndef CFD_SME_P35_PREP_FACTOR
#define CFD_SME_P35_PREP_FACTOR 0
#endif

#define P34_STRIDE 64
#define P34_STRIDE_LANES 8

#define P34_MODE_S3 1
#define P34_MODE_S4 2
#define P34_MODE_S5 3

/* SmeP34SolveArgs byte offsets (verified by _Static_assert in cfd_bsr_sme_p34.c). */
#define P34A_MODE          0
#define P34A_CELLS         8
#define P34A_LEVELS        16
#define P34A_LEVEL_PTR     24
#define P34A_LOWER_ROW     32
#define P34A_LOWER_COL     40
#define P34A_LOWER_BLK     48
#define P34A_UPPER_ROW     56
#define P34A_UPPER_COL     64
#define P34A_UPPER_BLK     72
#define P34A_DINV          80
#define P34A_DNORM         88
#define P34A_RHS           96
#define P34A_X             104
#define P34A_Y             112
#define P34A_DQ            120
#define P34A_NEG_Z         128
#define P34A_L_SLICE_PTR   136
#define P34A_L_SLICE_DEG   144
#define P34A_L_SLICE_COL   152
#define P34A_L_SLICE_BLK   160
#define P34A_L_TAIL_ROW    168
#define P34A_L_TAIL_COL    176
#define P34A_L_TAIL_BLK    184
#define P34A_U_SLICE_PTR   192
#define P34A_U_SLICE_DEG   200
#define P34A_U_SLICE_COL   208
#define P34A_U_SLICE_BLK   216
#define P34A_U_TAIL_ROW    224
#define P34A_U_TAIL_COL    232
#define P34A_U_TAIL_BLK    240
#define P34A_MAX_SWEEPS    248
#define P34A_START_SWEEP   256
#define P34A_USE_FUSED     264
#define P34A_RHS_NORM      272
#define P34A_TOLERANCE     280
#define P34A_OUT_SWEEPS    288
#define P34A_OUT_TICKS     296
#define P34A_OUT_FIRST_REL 304
#define P34A_OUT_LAST_REL  312
#define P34A_OUT_STATUS    320
#define P34A_OUT_Z_NORM    328

/* Return codes from sme_p34_solve_streaming. */
#define P34_RET_VERIFY      0
#define P34_RET_MAX_ITER    1
#define P34_RET_NONFINITE   2

/* SmeP34ExactResArgs byte offsets. */
#define P34R_CELLS      0
#define P34R_D_RAW      8
#define P34R_D_SLOTS    16
#define P34R_L_ROW      24
#define P34R_L_COL      32
#define P34R_L_RAW      40
#define P34R_L_SLOTS    48
#define P34R_U_ROW      56
#define P34R_U_COL      64
#define P34R_U_RAW      72
#define P34R_U_SLOTS    80
#define P34R_RHS        88
#define P34R_X          96
#define P34R_R_OUT      104
#define P34R_NORM_OUT   112

/* SmeP34Sell4BuildArgs byte offsets. */
#define P34B_N_SLICES   0
#define P34B_SLICE_CELL 8
#define P34B_SLICE_DEG  16
#define P34B_DINV       24
#define P34B_SRC_BLK    32
#define P34B_EDGE_SLOTS 40
#define P34B_DST_BLK    48
#define P34B_FP32       56

#ifndef __ASSEMBLER__
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t cells;
    const double *d_raw;
    const uint32_t *d_slots;
    const uint32_t *l_row;
    const uint32_t *l_col;
    const double *l_raw;
    const uint32_t *l_slots;
    const uint32_t *u_row;
    const uint32_t *u_col;
    const double *u_raw;
    const uint32_t *u_slots;
    const double *rhs;
    const double *x;
    double *r_out;
    double *norm_out; /* [0]=absmax, [1]=sumsq */
} SmeP34ExactResArgs;

typedef struct {
    uint64_t n_slices;
    const uint32_t *slice_cell;
    const uint32_t *slice_deg;
    const double *dinv;
    const double *src_blk;
    const uint32_t *edge_slots;
    void *dst_blk;
    uint64_t fp32;
} SmeP34Sell4BuildArgs;

typedef struct {
    uint64_t mode;
    uint64_t cells;
    uint64_t levels;
    const uint32_t *level_ptr;
    const uint32_t *lower_row;
    const uint32_t *lower_col;
    const double *lower_blk;
    const uint32_t *upper_row;
    const uint32_t *upper_col;
    const double *upper_blk;
    const double *dinv;
    const double *dnorm;
    const double *rhs;
    double *x;
    double *y;
    double *dq;
    double *neg_z;
    const uint32_t *l_slice_ptr;
    const uint32_t *l_slice_deg;
    const uint32_t *l_slice_col;
    const double *l_slice_blk;
    const uint32_t *l_tail_row;
    const uint32_t *l_tail_col;
    const double *l_tail_blk;
    const uint32_t *u_slice_ptr;
    const uint32_t *u_slice_deg;
    const uint32_t *u_slice_col;
    const double *u_slice_blk;
    const uint32_t *u_tail_row;
    const uint32_t *u_tail_col;
    const double *u_tail_blk;
    uint64_t max_sweeps;
    uint64_t start_sweep;
    uint64_t use_fused;
    double rhs_norm;
    double tolerance;
    uint64_t out_sweeps;
    uint64_t out_ticks;
    double out_first_rel;
    double out_last_rel;
    uint64_t out_status;
    double out_z_norm;
} SmeP34SolveArgs;
#endif

#endif

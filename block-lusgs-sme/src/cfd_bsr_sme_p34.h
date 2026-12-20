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
#ifndef CFD_SME_P6
#define CFD_SME_P6 0
#endif
/* CFD_SME_P6 modes:
 *   1 = P6-A: Fused FP32 validation + 8-tile ping-pong + prefetch in transform
 *   2 = P6-B: P6-A + 8-way non-streaming SVE 5x5 LU & inverse (gather/scatter)
 *   3 = P6-B-stack: P6-A + 8-way non-streaming SVE 5x5 LU & inverse (L1-stack transpose)
 *   4 = P6-C: Fused chunked 8-way SVE inverse + L/U single-pass transform (zero p->dinv DRAM)
 *   5 = P6-C-stack: P6-C using L1-stack transpose inverse
 */
#define P6_MODE_NONE    0
#define P6_MODE_A       1
#define P6_MODE_B       2
#define P6_MODE_B_STACK 3
#define P6_MODE_C       4
#define P6_MODE_C_STACK 5
#define P6_MODE_D       6
#define P6_MODE_D2      7
#define P6_MODE_D2_NOPST 8
#define P6_MODE_ADAPTIVE 9

#ifndef CFD_SME_P7_FLAGS
#define CFD_SME_P7_FLAGS 0
#endif
#define P7_SINGLE_FORWARD 1
#define P7_INIT_X 2
#define P7_VECTOR_COPY 4
#define P8_FORWARD_READY_BIT 3
#define P8_LATE_BIT 4
#define P8_DIRECT_BIT 5
#define P8_DIRECT_A 4
#define P8_DIRECT_B 5
#define P8_DIRECT_G 6
#define P8_G_READY_BIT 6
#define P12_EARLY_NEIGHBORS_BIT 7
#define P13_PAIR_BIT 8
#define P13_ROLL_BIT 9
#define P13_CLEAR_BIT 10
#define P13_PACK_BIT 11
#define P13_THREE_BIT 12
#define P17_SHIFT 13
#define P17_ACTIVE_BIT 21
#define P17_TIMES 384
#define P7CSR_CELLS 0
#define P7CSR_DINV 8
#define P7CSR_LOWER 16
#define P7CSR_UPPER 48
#define P7CSR_ROW 0
#define P7CSR_SRC 8
#define P7CSR_SLOTS 16
#define P7CSR_DST 24
#define P34_BWD_SET_X_BIT 2
#define P34_BWD_SKIP_NORM_BIT 3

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
#define P34A_FIXED_FLAGS   336
#define P34A_G             344
#if CFD_P12
#if CFD_P10_DIAG || CFD_P10 || CFD_P10D || CFD_P9_B2
#error Phase 12 requires the 9C1 layout without Phase 10 instrumentation
#endif
#define P34A_OUTPUT_ORDER  352
#define P34A_OUTPUT        360
#define P34A_L_HINTS       368
#define P34A_U_HINTS       376
#endif
#if CFD_P10D
#if CFD_P10_DIAG
#if CFD_P10_TRACE
#define P34A_P10D_DINV     424
#define P34A_P10D_L_RUNS   432
#define P34A_P10D_U_RUNS   440
#else
#define P34A_P10D_DINV     400
#define P34A_P10D_L_RUNS   408
#define P34A_P10D_U_RUNS   416
#endif
#else
#define P34A_P10D_DINV     352
#define P34A_P10D_L_RUNS   360
#define P34A_P10D_U_RUNS   368
#endif
#endif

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

/* SmeP6FusedLuArgs byte offsets. */
#define P6LU_N_SLICES   0
#define P6LU_L_DEG      8
#define P6LU_U_DEG      16
#define P6LU_DINV_CHUNK 24
#define P6LU_L_SRC_BLK  32
#define P6LU_U_SRC_BLK  40
#define P6LU_L_SLOTS    48
#define P6LU_U_SLOTS    56
#define P6LU_L_DST_BLK  64
#define P6LU_U_DST_BLK  72

/* SmeP6LuLevelsArgs byte offsets. */
#define P6LV_LEVELS       0
#define P6LV_LVL_NSLICES  8
#define P6LV_LVL_LSLICE   16
#define P6LV_LVL_USLICE   24
#define P6LV_LVL_LEDGE    32
#define P6LV_LVL_UEDGE    40
#define P6LV_L_SCELL      48
#define P6LV_L_DEG        56
#define P6LV_U_DEG        64
#define P6LV_DINV         72
#define P6LV_L_SRC_BLK    80
#define P6LV_U_SRC_BLK    88
#define P6LV_L_SLOTS      96
#define P6LV_U_SLOTS      104
#define P6LV_L_DST_BLK    112
#define P6LV_U_DST_BLK    120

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
    uint64_t n_slices;
    const uint32_t *l_deg;
    const uint32_t *u_deg;
    const double *dinv_chunk;
    const double *l_src_blk;
    const double *u_src_blk;
    const uint32_t *l_slots;
    const uint32_t *u_slots;
    void *l_dst_blk;
    void *u_dst_blk;
} SmeP6FusedLuArgs;

typedef struct {
    uint64_t levels;
    const uint32_t *lvl_n_slices;
    const uint32_t *lvl_l_slice;
    const uint32_t *lvl_u_slice;
    const uint32_t *lvl_l_edge;
    const uint32_t *lvl_u_edge;
    const uint32_t *l_scell;
    const uint32_t *l_deg;
    const uint32_t *u_deg;
    const double *dinv;
    const double *l_src_blk;
    const double *u_src_blk;
    const uint32_t *l_slots;
    const uint32_t *u_slots;
    void *l_dst_blk;
    void *u_dst_blk;
} SmeP6LuLevelsArgs;

/* Write the packed FP32 slices, then return 1 if every stored value is finite. */
int sme_p6_build_sell4_fused_val(const SmeP34Sell4BuildArgs *args);
int sme_p6_build_sell4_lu_fused(const SmeP6FusedLuArgs *args);
int sme_p6_build_sell4_lu_levels(const SmeP6LuLevelsArgs *args);

#if CFD_P10D
typedef struct {
    uint32_t header;   /* bit 31 = deferred, bits 0..30 = slice count */
    uint32_t inv_off;  /* starting kept-slice index in p10d_dinv (800 B/slice) */
} P10dRun;
#endif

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
    uint64_t fixed_flags;
    union {
        double *g;  /* Dinv*rhs, 40 bytes/cell in inner order */
        float *g32; /* Phase 22 compact g, same ABI offset, 20 bytes per row */
        const uint32_t *rhs_order; /* delayed L uses original b instead of g */
    };
#if CFD_P10_DIAG
    uint64_t half[6];
#if CFD_P10_TRACE
    double *trace;
    uint64_t short_ticks, short_count;
#endif
#endif
#if CFD_P10D
    const double *p10d_dinv;
    const P10dRun *p10d_l_runs;
    const P10dRun *p10d_u_runs;
#endif
#if CFD_P12
    const uint32_t *output_order;
    double *output;
#if CFD_P12_CD
    const uint32_t *l_hints, *u_hints;
#endif
#endif
#if CFD_P17_DIAG
    uint64_t half_end[7];
#endif
} SmeP34SolveArgs;

#if CFD_P12
typedef int SmeP12Transform(const SmeP6LuLevelsArgs *, const SmeP34SolveArgs *,
                            const uint32_t *);
#if CFD_P13
extern SmeP12Transform sme_p13_trn, sme_p13_narrow;
#if CFD_P14
extern SmeP12Transform sme_p14_t1, sme_p14_t2, sme_p14_t3, sme_p14_t4,
                       sme_p14_t5, sme_p14_t6, sme_p14_t7, sme_p14_t8,
                       sme_p14_t9, sme_p14_t10, sme_p14_t11, sme_p14_t12,
                       sme_p14_t13, sme_p14_t14, sme_p14_t15;
static SmeP12Transform *const p14_variants[] = {
    sme_p13_narrow, sme_p14_t1, sme_p14_t2, sme_p14_t3, sme_p14_t4,
    sme_p14_t5, sme_p14_t6, sme_p14_t7, sme_p14_t8, sme_p14_t9,
    sme_p14_t10, sme_p14_t11, sme_p14_t12, sme_p14_t13, sme_p14_t14, sme_p14_t15
};
#endif
#endif
extern SmeP12Transform sme_p12_load, sme_p12_store, sme_p12_both;
#endif
int sme_p8_pack_raw(size_t groups, const double *blocks, const uint32_t *slots, void *out);
int sme_p8_transform_g(const SmeP6LuLevelsArgs *, const SmeP34SolveArgs *,
                       const uint32_t *order);
int sme_p8_transform_direct(const SmeP6LuLevelsArgs *, const SmeP34SolveArgs *,
                            const uint32_t *order);
int sme_p8_transform_forward(const SmeP6LuLevelsArgs *, const SmeP34SolveArgs *,
                             const uint32_t *order);


typedef struct {
    const uint32_t *row;
    const double *src;
    const uint32_t *slots;
    float *dst;
} SmeP7CsrSide;

typedef struct {
    size_t cells;
    const double *dinv;
    SmeP7CsrSide lower, upper;
} SmeP7CsrArgs;

int sme_p7_build_csr_lu(const SmeP7CsrArgs *args);

#endif

#endif

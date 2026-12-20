#define _GNU_SOURCE
#include "cfd_bsr_arm.h"
#include "cfd_bsr_sme_p34.h"
#ifdef CFD_BSR_WARM_PREPARE
#include "cfd_bsr_warm.h"
#endif
#include "step2_pivot.h"

#include <math.h>
#include <float.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <asm/hwcap.h>

#ifndef HWCAP2_SME
#define HWCAP2_SME (1UL << 23)
#define HWCAP2_SME_F64F64 (1UL << 25)
#endif
#ifndef HWCAP2_SME_FA64
#define HWCAP2_SME_FA64 (1UL << 30)
#endif

#ifndef CFD_SME_P34
#define CFD_SME_P34 P34_MODE_S3
#endif

enum { N = CFD_BSR_N, B = CFD_BSR_BLOCK };

#define P6_CASCADED (CFD_SME_P6 >= P6_MODE_D)
enum { P7_GATHER_THRESHOLD = 16384 };

/* Struct offset assertions matching cfd_bsr_sme_p34.h */
#define CHECK_OFF(T, f, off) _Static_assert(offsetof(T, f) == (off), #T "." #f)
#ifndef CFD_P10
#define CFD_P10 0
#endif
#ifndef CFD_P10D
#define CFD_P10D 0
#endif
#ifndef CFD_P10D_SIDES
#define CFD_P10D_SIDES 1
#endif
#ifndef CFD_P10D_THRESH
#define CFD_P10D_THRESH 4
#endif
#ifndef CFD_P10D_MIN_RUN
#define CFD_P10D_MIN_RUN 1
#endif
#ifndef CFD_P10D_DETECT
#define CFD_P10D_DETECT 0
#endif
#if CFD_P10_DIAG
CHECK_OFF(SmeP34SolveArgs, half, 352);
#if CFD_P10_TRACE
CHECK_OFF(SmeP34SolveArgs, trace, 400);
CHECK_OFF(SmeP34SolveArgs, short_ticks, 408);
CHECK_OFF(SmeP34SolveArgs, short_count, 416);
#endif
#endif
#if CFD_P10D
CHECK_OFF(SmeP34SolveArgs, p10d_dinv, P34A_P10D_DINV);
CHECK_OFF(SmeP34SolveArgs, p10d_l_runs, P34A_P10D_L_RUNS);
CHECK_OFF(SmeP34SolveArgs, p10d_u_runs, P34A_P10D_U_RUNS);
#endif
#if CFD_P12
#if CFD_P17_DIAG
CHECK_OFF(SmeP34SolveArgs, half_end, P17_TIMES);
#endif
CHECK_OFF(SmeP34SolveArgs, output_order, P34A_OUTPUT_ORDER);
CHECK_OFF(SmeP34SolveArgs, output, P34A_OUTPUT);
#if CFD_P12_CD
CHECK_OFF(SmeP34SolveArgs, l_hints, P34A_L_HINTS);
CHECK_OFF(SmeP34SolveArgs, u_hints, P34A_U_HINTS);
#endif
#endif
CHECK_OFF(SmeP34SolveArgs, mode, P34A_MODE);
CHECK_OFF(SmeP34SolveArgs, cells, P34A_CELLS);
CHECK_OFF(SmeP34SolveArgs, levels, P34A_LEVELS);
CHECK_OFF(SmeP34SolveArgs, level_ptr, P34A_LEVEL_PTR);
CHECK_OFF(SmeP34SolveArgs, lower_row, P34A_LOWER_ROW);
CHECK_OFF(SmeP34SolveArgs, lower_col, P34A_LOWER_COL);
CHECK_OFF(SmeP34SolveArgs, lower_blk, P34A_LOWER_BLK);
CHECK_OFF(SmeP34SolveArgs, upper_row, P34A_UPPER_ROW);
CHECK_OFF(SmeP34SolveArgs, upper_col, P34A_UPPER_COL);
CHECK_OFF(SmeP34SolveArgs, upper_blk, P34A_UPPER_BLK);
CHECK_OFF(SmeP34SolveArgs, dinv, P34A_DINV);
CHECK_OFF(SmeP34SolveArgs, dnorm, P34A_DNORM);
CHECK_OFF(SmeP34SolveArgs, rhs, P34A_RHS);
CHECK_OFF(SmeP34SolveArgs, x, P34A_X);
CHECK_OFF(SmeP34SolveArgs, y, P34A_Y);
CHECK_OFF(SmeP34SolveArgs, dq, P34A_DQ);
CHECK_OFF(SmeP34SolveArgs, neg_z, P34A_NEG_Z);
CHECK_OFF(SmeP34SolveArgs, l_slice_ptr, P34A_L_SLICE_PTR);
CHECK_OFF(SmeP34SolveArgs, l_slice_deg, P34A_L_SLICE_DEG);
CHECK_OFF(SmeP34SolveArgs, l_slice_col, P34A_L_SLICE_COL);
CHECK_OFF(SmeP34SolveArgs, l_slice_blk, P34A_L_SLICE_BLK);
CHECK_OFF(SmeP34SolveArgs, l_tail_row, P34A_L_TAIL_ROW);
CHECK_OFF(SmeP34SolveArgs, l_tail_col, P34A_L_TAIL_COL);
CHECK_OFF(SmeP34SolveArgs, l_tail_blk, P34A_L_TAIL_BLK);
CHECK_OFF(SmeP34SolveArgs, u_slice_ptr, P34A_U_SLICE_PTR);
CHECK_OFF(SmeP34SolveArgs, u_slice_deg, P34A_U_SLICE_DEG);
CHECK_OFF(SmeP34SolveArgs, u_slice_col, P34A_U_SLICE_COL);
CHECK_OFF(SmeP34SolveArgs, u_slice_blk, P34A_U_SLICE_BLK);
CHECK_OFF(SmeP34SolveArgs, u_tail_row, P34A_U_TAIL_ROW);
CHECK_OFF(SmeP34SolveArgs, u_tail_col, P34A_U_TAIL_COL);
CHECK_OFF(SmeP34SolveArgs, u_tail_blk, P34A_U_TAIL_BLK);
CHECK_OFF(SmeP34SolveArgs, max_sweeps, P34A_MAX_SWEEPS);
CHECK_OFF(SmeP34SolveArgs, start_sweep, P34A_START_SWEEP);
CHECK_OFF(SmeP34SolveArgs, use_fused, P34A_USE_FUSED);
CHECK_OFF(SmeP34SolveArgs, rhs_norm, P34A_RHS_NORM);
CHECK_OFF(SmeP34SolveArgs, tolerance, P34A_TOLERANCE);
CHECK_OFF(SmeP34SolveArgs, out_sweeps, P34A_OUT_SWEEPS);
CHECK_OFF(SmeP34SolveArgs, out_ticks, P34A_OUT_TICKS);
CHECK_OFF(SmeP34SolveArgs, out_first_rel, P34A_OUT_FIRST_REL);
CHECK_OFF(SmeP34SolveArgs, out_last_rel, P34A_OUT_LAST_REL);
CHECK_OFF(SmeP34SolveArgs, out_status, P34A_OUT_STATUS);
CHECK_OFF(SmeP34SolveArgs, out_z_norm, P34A_OUT_Z_NORM);
CHECK_OFF(SmeP34SolveArgs, fixed_flags, P34A_FIXED_FLAGS);
CHECK_OFF(SmeP34SolveArgs, g, P34A_G);

CHECK_OFF(SmeP34ExactResArgs, cells, P34R_CELLS);
CHECK_OFF(SmeP34ExactResArgs, d_raw, P34R_D_RAW);
CHECK_OFF(SmeP34ExactResArgs, d_slots, P34R_D_SLOTS);
CHECK_OFF(SmeP34ExactResArgs, l_row, P34R_L_ROW);
CHECK_OFF(SmeP34ExactResArgs, l_col, P34R_L_COL);
CHECK_OFF(SmeP34ExactResArgs, l_raw, P34R_L_RAW);
CHECK_OFF(SmeP34ExactResArgs, l_slots, P34R_L_SLOTS);
CHECK_OFF(SmeP34ExactResArgs, u_row, P34R_U_ROW);
CHECK_OFF(SmeP34ExactResArgs, u_col, P34R_U_COL);
CHECK_OFF(SmeP34ExactResArgs, u_raw, P34R_U_RAW);
CHECK_OFF(SmeP34ExactResArgs, u_slots, P34R_U_SLOTS);
CHECK_OFF(SmeP34ExactResArgs, rhs, P34R_RHS);
CHECK_OFF(SmeP34ExactResArgs, x, P34R_X);
CHECK_OFF(SmeP34ExactResArgs, r_out, P34R_R_OUT);
CHECK_OFF(SmeP34ExactResArgs, norm_out, P34R_NORM_OUT);

CHECK_OFF(SmeP34Sell4BuildArgs, n_slices, P34B_N_SLICES);
CHECK_OFF(SmeP34Sell4BuildArgs, slice_cell, P34B_SLICE_CELL);
CHECK_OFF(SmeP34Sell4BuildArgs, slice_deg, P34B_SLICE_DEG);
CHECK_OFF(SmeP34Sell4BuildArgs, dinv, P34B_DINV);
CHECK_OFF(SmeP34Sell4BuildArgs, src_blk, P34B_SRC_BLK);
CHECK_OFF(SmeP34Sell4BuildArgs, edge_slots, P34B_EDGE_SLOTS);
CHECK_OFF(SmeP34Sell4BuildArgs, dst_blk, P34B_DST_BLK);
CHECK_OFF(SmeP34Sell4BuildArgs, fp32, P34B_FP32);
#if CFD_SME_P6
CHECK_OFF(SmeP6FusedLuArgs, n_slices, P6LU_N_SLICES);
CHECK_OFF(SmeP6FusedLuArgs, l_deg, P6LU_L_DEG);
CHECK_OFF(SmeP6FusedLuArgs, u_deg, P6LU_U_DEG);
CHECK_OFF(SmeP6FusedLuArgs, dinv_chunk, P6LU_DINV_CHUNK);
CHECK_OFF(SmeP6FusedLuArgs, l_src_blk, P6LU_L_SRC_BLK);
CHECK_OFF(SmeP6FusedLuArgs, u_src_blk, P6LU_U_SRC_BLK);
CHECK_OFF(SmeP6FusedLuArgs, l_slots, P6LU_L_SLOTS);
CHECK_OFF(SmeP6FusedLuArgs, u_slots, P6LU_U_SLOTS);
CHECK_OFF(SmeP6FusedLuArgs, l_dst_blk, P6LU_L_DST_BLK);
CHECK_OFF(SmeP6FusedLuArgs, u_dst_blk, P6LU_U_DST_BLK);
CHECK_OFF(SmeP6LuLevelsArgs, levels, P6LV_LEVELS);
CHECK_OFF(SmeP6LuLevelsArgs, lvl_n_slices, P6LV_LVL_NSLICES);
CHECK_OFF(SmeP6LuLevelsArgs, lvl_l_slice, P6LV_LVL_LSLICE);
CHECK_OFF(SmeP6LuLevelsArgs, lvl_u_slice, P6LV_LVL_USLICE);
CHECK_OFF(SmeP6LuLevelsArgs, lvl_l_edge, P6LV_LVL_LEDGE);
CHECK_OFF(SmeP6LuLevelsArgs, lvl_u_edge, P6LV_LVL_UEDGE);
CHECK_OFF(SmeP6LuLevelsArgs, l_scell, P6LV_L_SCELL);
CHECK_OFF(SmeP6LuLevelsArgs, l_deg, P6LV_L_DEG);
CHECK_OFF(SmeP6LuLevelsArgs, u_deg, P6LV_U_DEG);
CHECK_OFF(SmeP6LuLevelsArgs, dinv, P6LV_DINV);
CHECK_OFF(SmeP6LuLevelsArgs, l_src_blk, P6LV_L_SRC_BLK);
CHECK_OFF(SmeP6LuLevelsArgs, u_src_blk, P6LV_U_SRC_BLK);
CHECK_OFF(SmeP6LuLevelsArgs, l_slots, P6LV_L_SLOTS);
CHECK_OFF(SmeP6LuLevelsArgs, u_slots, P6LV_U_SLOTS);
CHECK_OFF(SmeP6LuLevelsArgs, l_dst_blk, P6LV_L_DST_BLK);
CHECK_OFF(SmeP6LuLevelsArgs, u_dst_blk, P6LV_U_DST_BLK);
#endif
CHECK_OFF(SmeP7CsrArgs, cells, P7CSR_CELLS);
CHECK_OFF(SmeP7CsrArgs, dinv, P7CSR_DINV);
CHECK_OFF(SmeP7CsrArgs, lower, P7CSR_LOWER);
CHECK_OFF(SmeP7CsrArgs, upper, P7CSR_UPPER);
CHECK_OFF(SmeP7CsrSide, row, P7CSR_ROW);
CHECK_OFF(SmeP7CsrSide, src, P7CSR_SRC);
CHECK_OFF(SmeP7CsrSide, slots, P7CSR_SLOTS);
CHECK_OFF(SmeP7CsrSide, dst, P7CSR_DST);
#undef CHECK_OFF

extern size_t cfd_bsr_sme_lanes(void);
extern void sme_phase1_transpose(size_t count, double *dst,
                                 const double *src, const uint32_t *slots);
extern double sme_p34_factor_inv8(size_t n_mult8, const double *d_raw,
                                  const uint32_t *d_slots, const uint32_t *cell_map,
                                  double *dinv_out, double *dnorm_out,
                                  uint16_t *fallback_flags, const double *ident5,
                                  double pivot_floor);
extern void sme_p34_pretransform_tri(size_t cells, const uint32_t *row_ptr,
                                     const double *dinv_col, const double *src_blocks,
                                     const uint32_t *src_slots, double *dst_col,
                                     int reverse);
extern void sme_p34_build_sell4_tri(const SmeP34Sell4BuildArgs *args);
extern void sme_p34_build_sell4_direct(const SmeP34Sell4BuildArgs *args);
extern void sve_p34_exact_residual(const SmeP34ExactResArgs *args);
extern void sve_p34_exact_residual_raw(size_t cells, const uint32_t *rows,
                                      const uint32_t *cols, const double *blocks,
                                      const uint32_t *raw_to_logical, const double *rhs,
                                      const double *x_raw, double *r, double norm[2]);
extern int sve_p34_fp32_finite(const float *values, size_t count);
#if CFD_SME_P6
extern double sve_p6_factor_inv8_gather(size_t n_mult8, const double *d_raw,
                                        const uint32_t *d_slots, const uint32_t *cell_map,
                                        double *dinv_out, double *dnorm_out,
                                        uint16_t *fb_flags, double pivot_floor);
extern double sve_p6_factor_inv8_gather_v2(size_t n_mult8, const double *d_raw,
                                           const uint32_t *d_slots, const uint32_t *cell_map,
                                           double *dinv_out, double *dnorm_out,
                                           uint16_t *fb_flags, double pivot_floor);
#if CFD_P12_CD
typedef __typeof__(sve_p6_factor_inv8_gather_v2) P12Inverse;
extern P12Inverse sve_p12_d8, sve_p12_d16, sve_p12_d24, sve_p12_stagger;
#endif
extern double sve_p6_factor_inv8_gather_v2_nopst(size_t n_mult8, const double *d_raw,
                                           const uint32_t *d_slots, const uint32_t *cell_map,
                                           double *dinv_out, double *dnorm_out,
                                           uint16_t *fb_flags, double pivot_floor);
extern double sve_p6_factor_inv8_stack(size_t n_mult8, const double *d_raw,
                                       const uint32_t *d_slots, const uint32_t *cell_map,
                                       double *dinv_out, double *dnorm_out,
                                       uint16_t *fb_flags, double pivot_floor);
extern size_t p6_sve_lanes(void);
#endif
extern void sme_p34_apply_streaming(SmeP34SolveArgs *args);
extern uint64_t sme_p34_solve_streaming(SmeP34SolveArgs *args);
extern void sme_p34_apply_streaming_fp32(SmeP34SolveArgs *args);
extern uint64_t sme_p34_solve_streaming_fp32(SmeP34SolveArgs *args);
extern void sve_p7_pack(double *, const double *, size_t, const uint32_t *);
extern void sve_p7_unpack(double *, const double *, size_t, const uint32_t *);
extern double cfd_bsr_sve_absmax(const double *x, size_t size);
extern double cfd_bsr_sve_scaled_sumsq(const double *x, size_t size, double inv_scale);

double
cfd_bsr_arm_l2_norm(const double *x, size_t size)
{
    double scale = cfd_bsr_sve_absmax(x, size);
    if (!isfinite(scale) || scale == 0.0)
        return scale;
    if (scale < 1e-300 || scale > 1e300)
        return cfd_bsr_l2_norm(x, size);
    double sum = cfd_bsr_sve_scaled_sumsq(x, size, 1.0 / scale);
    return scale * sqrt(sum);
}

#if CFD_SME_P34_FP32
typedef struct {
    uint64_t plan, arena, inverse, index, transform, validate;
    size_t peak_bytes, offdiag_allocated_bytes, pack_scratch_bytes, pack_reused_bytes;
#if CFD_P9_C2
    size_t regular, compressed, runs;
#elif CFD_P9_D
    size_t batches, window, carry, inverse_capacity;
#endif
#if CFD_P10D
    size_t p10d_l_slices, p10d_u_slices, p10d_kept_slices;
    size_t p10d_l_blocks, p10d_u_blocks;
    size_t p10d_l_runs, p10d_u_runs, p10d_p_runs;
    size_t p10d_kept_dinv_bytes, p10d_runs_bytes;
#endif
} SmePrepareStats;
#endif

#ifdef CFD_BSR_WARM_PREPARE
typedef struct {
    uint32_t cell, slot;
} SmeTailSource;

typedef struct {
    CfdBsrTopology *topology;
    SmeP6LuLevelsArgs slices;
    uint32_t *slots, *level_meta, *upper_slice_cell;
    size_t n_slices, lower_tail_edges, upper_tail_edges, symbolic_bytes;
    SmeTailSource *tails;
} SmeWarmPrepare;
#endif

struct CfdBsrArm {
#if CFD_P12
    unsigned publish_final;
#if CFD_P12_CD
    const uint32_t *l_hints, *u_hints, *d_offsets;
    P12Inverse *inverse;
#if CFD_P13
    unsigned p13_flags;
#if CFD_P17_DIAG
    uint64_t half_ns[6];
#if CFD_P17_SPLIT
    uint64_t unpack_ns;
#endif
#endif
#endif
#if CFD_P12_LOAD
    unsigned early_neighbors;
#endif
#endif
#endif
#ifdef CFD_BSR_WARM_PREPARE
    SmeWarmPrepare warm;
#endif
    size_t lanes, cells, lower_blocks, upper_blocks;
    size_t l_padded_blocks, u_padded_blocks;
    void *arena;
    size_t arena_bytes, vector_bytes;
    unsigned once;  /* 0 = reusable layout, 1..6 = private K3 A/B/C/D-A/D-B/D-G */
    double *lower, *upper, *dinv, *dnorm;
    /* Pre-allocated 64 B aligned working vectors inside Prepare arena (zero Solve mmap!) */
#if CFD_P10_DIAG
    uint64_t half[6];
#endif
    double *v_rhs, *v_x, *v_y, *v_dq, *v_neg_z;
    /* S5 SELL-4 structures */
    uint32_t *inner_to_orig, *orig_to_inner;
    uint32_t *l_slice_deg, *l_slice_col, *l_tail_row, *l_tail_col;
    void *l_slice_blk, *l_tail_blk;
    uint32_t *u_slice_deg, *u_slice_col, *u_tail_row, *u_tail_col;
    void *u_slice_blk, *u_tail_blk;
#if CFD_P10D
    double *p10d_dinv;
    P10dRun *p10d_l_runs, *p10d_u_runs;
#if CFD_P10_TRACE
    double *p10d_trace_dinv;
#endif
#endif
#if CFD_SME_P34_FAST_EXACT
    CfdBsrRawView raw;
#endif
    int fp32;
#if CFD_SME_P34_FP32
    SmePrepareStats prep;
    unsigned precision_retries;
#endif
    double last_absmax, last_sumsq;
};

static size_t
align_up(size_t value, size_t align)
{
    return (value + align - 1) & ~(align - 1);
}

static void
invert_from_factor(double dst_col[B], const CfdBsrFactor *factor, const uint8_t swaps[N])
{
    const double *lu = factor->lu;
    for (unsigned col = 0; col < N; ++col) {
        double v[N] = {0};
        v[col] = 1.0;
        for (unsigned k = 0; k < N; ++k) {
            double tmp = v[k];
            v[k] = v[swaps[k]];
            v[swaps[k]] = tmp;
        }
        for (unsigned i = 0; i < N; ++i) {
            for (unsigned j = 0; j < i; ++j)
                v[i] -= lu[i*N + j] * v[j];
            v[i] *= factor->reciprocal[i];
        }
        for (int i = N - 1; i >= 0; --i)
            for (int j = i + 1; j < N; ++j)
                v[i] -= lu[i*N + j] * v[j];
        for (unsigned i = 0; i < N; ++i)
            dst_col[col*N + i] = v[i];
    }
}

static double
frob_norm_5x5(const double *m)
{
    double s = 0.0;
    for (unsigned i = 0; i < B; ++i)
        s += m[i] * m[i];
    return sqrt(s);
}

#if CFD_SME_P34 == P34_MODE_S5
/* Multiply column-major dinv (5x5) by row-major src (5x5), write column-major dst (5x5). */
static void
matmul_dinv_rowmajor_to_colmajor(double dst_col[B], const double dinv_col[B],
                                 const double src_row[B])
{
    for (unsigned col = 0; col < N; ++col) {
        for (unsigned row = 0; row < N; ++row) {
            double acc = 0.0;
            for (unsigned k = 0; k < N; ++k)
                acc += dinv_col[k*N + row] * src_row[k*N + col];
            dst_col[col*N + row] = acc;
        }
    }
}
#if CFD_SME_P34_FP32
static int
pack_tail_block(void *blocks, size_t edge, const double *dinv, const double *src, int fp32)
{
    if (!fp32) {
        matmul_dinv_rowmajor_to_colmajor((double *)blocks + B*edge, dinv, src);
        return 1;
    }
    double converted[B];
    if (dinv)
        matmul_dinv_rowmajor_to_colmajor(converted, dinv, src);
    else
        for (unsigned j = 0; j < N; ++j)
            for (unsigned i = 0; i < N; ++i)
                converted[j*N+i] = src[i*N+j];
    float *out = (float *)blocks + B*edge;
    int ok = 1;
    for (unsigned k = 0; k < B; ++k) {
        float v = (float)converted[k];
#if CFD_P10 || CFD_P10D
        // A directed rounding mode can produce FLT_MAX instead of Inf.
        // Leave a marker for the existing tail validation pass.
        if ((v == 0 && converted[k] != 0) || fabs(converted[k]) > 0x1.fffffep127)
            v = NAN;
#endif
        out[k] = v;
        if (!isfinite(v))
            ok = 0;
    }
    return ok;
}
#endif

#if CFD_SME_P34_FAST_PACK
// Stage bounded batches of source slots so that each batch stays cache hot.
// A single unusually wide slice is allowed to use the whole scratch buffer.
static int
pack_slices(const CfdBsr *a, const CfdBsrArm *p, int reverse, size_t slices,
            const uint32_t *slice_cell, const uint32_t *slice_deg,
            uint32_t *dst_col, void *dst_blk, uint32_t *slots, size_t capacity)
{
    const CfdBsrTriangle *triangle = reverse ? &a->upper : &a->lower;
    const size_t value_bytes = p->fp32 ? sizeof(float) : sizeof(double);
    for (size_t first = 0; first < slices;) {
        size_t end = first, used = 0;
        while (end < slices && 4*(size_t)slice_deg[end] <= capacity - used) {
            used += 4*(size_t)slice_deg[end];
            ++end;
        }
        if (end == first)
            return 0;
        size_t off = 0;
        for (size_t s = first; s < end; ++s) {
            uint32_t starts[4], lengths[4];
            for (size_t lane = 0; lane < 4; ++lane) {
                size_t orig = p->inner_to_orig[slice_cell[s]+lane];
                size_t physical = reverse ? a->cells - 1 - orig : orig;
                starts[lane] = triangle->row_ptr[physical];
                lengths[lane] = triangle->row_ptr[physical+1] - starts[lane];
            }
            for (size_t e = 0; e < slice_deg[s]; ++e) {
                for (size_t lane = 0; lane < 4; ++lane) {
                    size_t j = starts[lane] + e;
                    if (e < lengths[lane]) {
                        dst_col[off] = p->orig_to_inner[triangle->columns[j]];
                        slots[off] = triangle->slots ? triangle->slots[j] : (uint32_t)j;
                    } else {
                        dst_col[off] = 0;
                        slots[off] = UINT32_MAX;
                    }
                    ++off;
                }
            }
        }
        SmeP34Sell4BuildArgs batch = {
            .n_slices = end-first, .slice_cell = slice_cell + first, .slice_deg = slice_deg + first,
            .dinv = p->dinv, .src_blk = triangle->blocks, .edge_slots = slots,
            .dst_blk = dst_blk, .fp32 = p->fp32
        };
        sme_p34_build_sell4_direct(&batch);
        dst_col += used;
        dst_blk = (unsigned char *)dst_blk + used*B*value_bytes;
        first = end;
    }
    return 1;
}

static void
pack_tail(const CfdBsr *a, const CfdBsrArm *p, int reverse, uint32_t *row_ptr,
          uint32_t *columns, void *blocks)
{
    const CfdBsrTriangle *triangle = reverse ? &a->upper : &a->lower;
    size_t row = 0, edge = 0;
    row_ptr[0] = 0;
    for (size_t level = 0; level < a->levels; ++level) {
        size_t l = reverse ? a->levels - 1 - level : level;
        size_t begin = a->level_ptr[l];
        size_t end = a->level_ptr[l+1];
        size_t tail = begin + ((end - begin) & ~(size_t)3);
        for (size_t cell = tail; cell < end; ++cell) {
            size_t orig = p->inner_to_orig[cell];
            size_t physical = reverse ? a->cells - 1 - orig : orig;
            for (size_t i = triangle->row_ptr[physical]; i < triangle->row_ptr[physical+1]; ++i) {
                size_t slot = triangle->slots ? triangle->slots[i] : i;
                columns[edge] = p->orig_to_inner[triangle->columns[i]];
                double *dst;
                double converted[B];
                if (p->fp32)
                    dst = converted;
                else
                    dst = (double *)blocks + B*edge;
                matmul_dinv_rowmajor_to_colmajor(dst, p->dinv + B*cell,
                                                 triangle->blocks + B*slot);
                if (p->fp32) {
                    float *out = (float *)blocks + B*edge;
                    for (unsigned k = 0; k < B; ++k)
                        out[k] = (float)converted[k];
                }
                ++edge;
            }
            row_ptr[++row] = (uint32_t)edge;
        }
    }
}
#endif

#endif

static uint64_t
read_cntvct(void)
{
    uint64_t v;
    __asm__ volatile("isb\n\tmrs %0, cntvct_el0\n\tisb" : "=r"(v) :: "memory");
    return v;
}

static double
cntvct_tick_ns(void)
{
    uint64_t freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return 1e9 / (double)freq;
}

#if CFD_SME_P34_FP32
static void
prepare_peak(SmePrepareStats *stats, size_t bytes)
{
    if (bytes > stats->peak_bytes)
        stats->peak_bytes = bytes;
}
#endif

static void
pack_vec64(double *dst64, const double *src40, size_t cells, const uint32_t *inner_to_orig)
{
#if CFD_SME_P7_FLAGS & P7_VECTOR_COPY
    if (p6_sve_lanes() >= N) {
        sve_p7_pack(dst64, src40, cells, inner_to_orig);
        return;
    }
#endif
    if (inner_to_orig) {
        for (size_t i = 0; i < cells; ++i) {
            const size_t orig = inner_to_orig[i];
            memcpy(dst64 + i * P34_STRIDE_LANES, src40 + orig * N, N * sizeof(double));
        }
    } else {
        for (size_t i = 0; i < cells; ++i)
            memcpy(dst64 + i * P34_STRIDE_LANES, src40 + i * N, N * sizeof(double));
    }
}

static void
unpack_vec64(double *dst40, const double *src64, size_t cells, const uint32_t *inner_to_orig)
{
#if CFD_SME_P7_FLAGS & P7_VECTOR_COPY
    if (p6_sve_lanes() >= N) {
        sve_p7_unpack(dst40, src64, cells, inner_to_orig);
        return;
    }
#endif
    if (inner_to_orig) {
        for (size_t i = 0; i < cells; ++i) {
            const size_t orig = inner_to_orig[i];
            memcpy(dst40 + orig * N, src64 + i * P34_STRIDE_LANES, N * sizeof(double));
        }
    } else {
        for (size_t i = 0; i < cells; ++i)
            memcpy(dst40 + i * N, src64 + i * P34_STRIDE_LANES, N * sizeof(double));
    }
}

static void
fill_solve_args(SmeP34SolveArgs *args, const CfdBsrArm *p, const CfdBsr *a)
{
    memset(args, 0, sizeof(*args));
    args->mode = CFD_SME_P34;
    args->cells = a->cells;
    args->levels = a->levels;
    args->level_ptr = a->level_ptr;
    args->lower_row = a->lower.row_ptr;
    args->lower_col = a->lower.columns;
    args->lower_blk = p->lower;
    args->upper_row = a->upper.row_ptr;
    args->upper_col = a->upper.columns;
    args->upper_blk = p->upper;
    args->dinv = p->dinv;
    args->dnorm = p->dnorm;
    args->rhs = p->v_rhs;
    args->x = p->v_x;
    args->y = p->v_y;
    args->dq = p->v_dq;
    args->neg_z = p->v_neg_z;
    args->l_slice_deg = p->l_slice_deg;
    args->l_slice_col = p->l_slice_col;
    args->l_slice_blk = p->l_slice_blk;
    args->l_tail_row = p->l_tail_row;
    args->l_tail_col = p->l_tail_col;
    args->l_tail_blk = p->l_tail_blk;
    args->u_slice_deg = p->u_slice_deg;
    args->u_slice_col = p->u_slice_col;
    args->u_slice_blk = p->u_slice_blk;
    args->u_tail_row = p->u_tail_row;
    args->u_tail_col = p->u_tail_col;
    args->u_tail_blk = p->u_tail_blk;
#if CFD_P10D
    args->p10d_dinv = p->p10d_dinv;
    args->p10d_l_runs = p->p10d_l_runs;
    args->p10d_u_runs = p->p10d_u_runs;
#endif
}

#if CFD_SME_P6 == P6_MODE_C || CFD_SME_P6 == P6_MODE_C_STACK
static int
prepare_p6_fused(const CfdBsr *a, CfdBsrArm **context, CfdBsrFactorReport *report)
{
    *report = cfd_bsr_factor_report();
    uint64_t stage_start = read_cntvct();
    const unsigned long required = HWCAP2_SME | HWCAP2_SME_F64F64 | HWCAP2_SME_FA64;
    if ((getauxval(AT_HWCAP2) & required) != required) {
        fputs("Phase 6 SME binary requires HWCAP2_SME, SME_F64F64, and SME_FA64\n", stderr);
        return 0;
    }
    size_t lanes = cfd_bsr_sme_lanes();
    if (lanes < N || p6_sve_lanes() != 8) {
        fputs("Phase 6 fused Prepare requires 512-bit SVE and SME\n", stderr);
        return 0;
    }

    CfdBsrArm *p = *context = calloc(1, sizeof(*p));
    if (!p)
        return 0;
    p->lanes = lanes;
    p->fp32 = 1;
    p->cells = a->cells;
    p->lower_blocks = a->lower.row_ptr[a->cells];
    p->upper_blocks = a->upper.row_ptr[a->cells];

    const size_t cells = a->cells;
    const size_t levels = a->levels;
    uint32_t *inner_to_orig = malloc(2 * cells * sizeof(uint32_t));
    size_t *lvl_meta = malloc(levels * 6 * sizeof(size_t));
    if (!inner_to_orig || !lvl_meta) {
        free(inner_to_orig);
        free(lvl_meta);
        return 0;
    }
    uint32_t *orig_to_inner = inner_to_orig + cells;
    size_t *lvl_l_slice = lvl_meta;
    size_t *lvl_l_edge = lvl_l_slice + levels;
    size_t *lvl_u_edge_cnt = lvl_l_edge + levels;
    size_t *lvl_l_tcell = lvl_u_edge_cnt + levels;
    size_t *lvl_l_tedge = lvl_l_tcell + levels;
    size_t *lvl_u_tedge_cnt = lvl_l_tedge + levels;

    size_t total_slices = 0, total_tail_cells = 0;
    size_t l_slice_edges = 0, u_slice_edges = 0;
    size_t l_tail_edges = 0, u_tail_edges = 0;
    uint32_t max_slice_deg = 0;

    for (size_t lvl = 0; lvl < levels; ++lvl) {
        const size_t begin = a->level_ptr[lvl];
        const size_t end = a->level_ptr[lvl + 1];
        const size_t len = end - begin;
        uint32_t counts[256] = {0};
        for (size_t orig = begin; orig < end; ++orig) {
            uint32_t ld = a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
            size_t u_pr = cells - 1 - orig;
            uint32_t ud = a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
            if (ld > 15) ld = 15;
            if (ud > 15) ud = 15;
            counts[(ld << 4) | ud]++;
        }
        uint32_t pos[256];
        uint32_t acc = (uint32_t)begin;
        for (unsigned b = 0; b < 256; ++b) {
            pos[b] = acc;
            acc += counts[b];
        }
        for (size_t orig = begin; orig < end; ++orig) {
            uint32_t ld = a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
            size_t u_pr = cells - 1 - orig;
            uint32_t ud = a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
            if (ld > 15) ld = 15;
            if (ud > 15) ud = 15;
            uint32_t dst = pos[(ld << 4) | ud]++;
            inner_to_orig[dst] = (uint32_t)orig;
            orig_to_inner[orig] = dst;
        }
        const size_t n_sl = len / 4;
        const size_t rem = len % 4;
        lvl_l_slice[lvl] = total_slices;
        lvl_l_edge[lvl] = l_slice_edges;
        lvl_l_tcell[lvl] = total_tail_cells;
        lvl_l_tedge[lvl] = l_tail_edges;
        size_t u_se_lvl = 0, u_te_lvl = 0;
        for (size_t s = 0; s < n_sl; ++s) {
            uint32_t lmax = 0, umax = 0;
            for (size_t q = 0; q < 4; ++q) {
                uint32_t orig = inner_to_orig[begin + 4 * s + q];
                uint32_t ld = a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
                size_t u_pr = cells - 1 - orig;
                uint32_t ud = a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
                if (ld > lmax) lmax = ld;
                if (ud > umax) umax = ud;
            }
            if (lmax > max_slice_deg) max_slice_deg = lmax;
            if (umax > max_slice_deg) max_slice_deg = umax;
            l_slice_edges += lmax;
            u_se_lvl += umax;
        }
        for (size_t q = 0; q < rem; ++q) {
            uint32_t orig = inner_to_orig[begin + 4 * n_sl + q];
            size_t u_pr = cells - 1 - orig;
            l_tail_edges += a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
            u_te_lvl += a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
        }
        lvl_u_edge_cnt[lvl] = u_se_lvl;
        lvl_u_tedge_cnt[lvl] = u_te_lvl;
        total_slices += n_sl;
        total_tail_cells += rem;
        u_slice_edges += u_se_lvl;
        u_tail_edges += u_te_lvl;
    }

    p->l_padded_blocks = 4 * l_slice_edges + l_tail_edges;
    p->u_padded_blocks = 4 * u_slice_edges + u_tail_edges;

    /* Allocate p->dinv (needed once by Sweep 0 for D^{-1}*rhs), written in L1-hot
     * 64-cell chunks and immediately consumed from L1 by fused L+U transform! */
    const size_t sz_dinv = align_up(cells * B * sizeof(double), 64);
    const size_t sz_dnorm = align_up(cells * sizeof(double), 64);
    const size_t sz_vecs = align_up(5 * cells * P34_STRIDE, 64);
    const size_t sz_map = align_up(cells * sizeof(uint32_t), 64);
    const size_t sz_sdeg = align_up((total_slices + 1) * sizeof(uint32_t), 64);
    const size_t sz_lcol = align_up((4 * l_slice_edges + 4) * sizeof(uint32_t), 64);
    const size_t sz_ucol = align_up((4 * u_slice_edges + 4) * sizeof(uint32_t), 64);
    const size_t sz_lblk = align_up((4 * l_slice_edges + 1) * B * sizeof(float), 64);
    const size_t sz_ublk = align_up((4 * u_slice_edges + 1) * B * sizeof(float), 64);
    const size_t sz_trow = align_up((total_tail_cells + 1) * sizeof(uint32_t), 64);
    const size_t sz_ltcol = align_up((l_tail_edges + 1) * sizeof(uint32_t), 64);
    const size_t sz_utcol = align_up((u_tail_edges + 1) * sizeof(uint32_t), 64);
    const size_t sz_ltblk = align_up((l_tail_edges + 1) * B * sizeof(float), 64);
    const size_t sz_utblk = align_up((u_tail_edges + 1) * B * sizeof(float), 64);

    const size_t total = align_up(
        sz_dinv + sz_dnorm + sz_vecs + sz_map +
        2 * sz_sdeg + sz_lcol + sz_ucol + sz_lblk + sz_ublk +
        2 * sz_trow + sz_ltcol + sz_utcol + sz_ltblk + sz_utblk, 4096);

    p->prep.plan = read_cntvct() - stage_start;
    stage_start += p->prep.plan;
    const size_t persistent_bytes = total + sizeof(*p);
#if CFD_SME_P34 == P34_MODE_S5
    p->prep.offdiag_allocated_bytes = sz_lblk + sz_ublk + sz_ltblk + sz_utblk;
    prepare_peak(&p->prep, persistent_bytes + 2 * cells * sizeof(uint32_t));
#else
    p->prep.offdiag_allocated_bytes = sz_lower + sz_upper;
    prepare_peak(&p->prep, persistent_bytes);
#endif

    void *arena = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (arena == MAP_FAILED) {
        free(inner_to_orig);
        free(lvl_meta);
        return 0;
    }
#ifdef MADV_HUGEPAGE
    (void)madvise(arena, total, MADV_HUGEPAGE);
#endif
    p->arena = arena;
    p->arena_bytes = total;
    p->vector_bytes = sz_vecs;
    unsigned char *cur = arena;

    p->dinv = (double *)cur;        cur += sz_dinv;
    p->dnorm = (double *)cur;       cur += sz_dnorm;
    p->v_rhs   = (double *)cur;     cur += cells * P34_STRIDE;
    p->v_x     = (double *)cur;     cur += cells * P34_STRIDE;
    p->v_y     = (double *)cur;     cur += cells * P34_STRIDE;
    p->v_dq    = (double *)cur;     cur += cells * P34_STRIDE;
    p->v_neg_z = (double *)cur;     cur = (unsigned char *)arena + sz_dinv + sz_dnorm + sz_vecs;

    p->inner_to_orig = (uint32_t *)cur; cur += sz_map;
    memcpy(p->inner_to_orig, inner_to_orig, cells * sizeof(uint32_t));
    p->orig_to_inner = NULL;

    p->l_slice_deg = (uint32_t *)cur; cur += sz_sdeg;
    p->u_slice_deg = (uint32_t *)cur; cur += sz_sdeg;
    p->l_slice_col = (uint32_t *)cur; cur += sz_lcol;
    p->u_slice_col = (uint32_t *)cur; cur += sz_ucol;
    p->l_slice_blk = cur;             cur += sz_lblk;
    p->u_slice_blk = cur;             cur += sz_ublk;
    p->l_tail_row  = (uint32_t *)cur; cur += sz_trow;
    p->u_tail_row  = (uint32_t *)cur; cur += sz_trow;
    p->l_tail_col  = (uint32_t *)cur; cur += sz_ltcol;
    p->u_tail_col  = (uint32_t *)cur; cur += sz_utcol;
    p->l_tail_blk  = cur;             cur += sz_ltblk;
    p->u_tail_blk  = cur;             cur += sz_utblk;

    p->prep.arena = read_cntvct() - stage_start;
    stage_start += p->prep.arena;

    enum { CHUNK_SLICES = 16, CHUNK_CELLS = 4 * CHUNK_SLICES };
    _Alignas(64) uint16_t chunk_fb[CHUNK_CELLS];
    size_t slot_cap = (size_t)CHUNK_SLICES * 4 * (max_slice_deg < 16 ? 16 : max_slice_deg);
    uint32_t stack_slots[2 * CHUNK_SLICES * 4 * 16];
    uint32_t *heap_slots = NULL;
    uint32_t *l_slots_buf = stack_slots;
    uint32_t *u_slots_buf = stack_slots + CHUNK_SLICES * 4 * 16;
    if (max_slice_deg > 16) {
        heap_slots = malloc(2 * slot_cap * sizeof(uint32_t));
        if (!heap_slots) {
            free(inner_to_orig);
            free(lvl_meta);
            return 0;
        }
        l_slots_buf = heap_slots;
        u_slots_buf = heap_slots + slot_cap;
    }

    const double floor = cfd_pivot_floor(CFD_DEFAULT_PIVOT_EPSILON);
    p->l_tail_row[0] = 0;
    p->u_tail_row[0] = 0;

    int valid = 1;
    uint64_t inv_ticks = 0, idx_ticks = 0, xfm_ticks = 0;
    size_t u_edge_prefix = 0, u_tedge_prefix = 0;

    for (size_t lvl = 0; lvl < levels; ++lvl) {
        const size_t begin = a->level_ptr[lvl];
        const size_t end = a->level_ptr[lvl + 1];
        const size_t len = end - begin;
        const size_t n_sl = len / 4;
        const size_t rem = len % 4;

        size_t l_si = lvl_l_slice[lvl];
        size_t u_si = total_slices - (l_si + n_sl);
        size_t l_ep = 4 * lvl_l_edge[lvl];
        u_edge_prefix += lvl_u_edge_cnt[lvl];
        size_t u_ep = 4 * (u_slice_edges - u_edge_prefix);

        for (size_t s0 = 0; s0 < n_sl; s0 += CHUNK_SLICES) {
            const size_t ns = (n_sl - s0 < CHUNK_SLICES) ? (n_sl - s0) : CHUNK_SLICES;
            const size_t nc = 4 * ns;
            const size_t c_base = begin + 4 * s0;

            /* 1) Inverse chunk directly into L1-hot p->dinv + B*c_base */
            uint64_t t0 = read_cntvct();
            double *chunk_dinv = p->dinv + B * c_base;
            const size_t full8 = nc & ~(size_t)7;
            if (full8) {
#if CFD_SME_P6 == P6_MODE_C_STACK
                double cmin = sve_p6_factor_inv8_stack(
                    full8, a->diagonal, a->diagonal_slots, p->inner_to_orig + c_base,
                    chunk_dinv, p->dnorm + c_base, chunk_fb, floor);
#else
                double cmin = sve_p6_factor_inv8_gather(
                    full8, a->diagonal, a->diagonal_slots, p->inner_to_orig + c_base,
                    chunk_dinv, p->dnorm + c_base, chunk_fb, floor);
#endif
                report->min_unpivoted_abs = fmin(report->min_unpivoted_abs, cmin);
            }
            for (size_t k = 0; k < nc; ++k) {
                if (k < full8 && !chunk_fb[k])
                    continue;
                const size_t cell = c_base + k;
                const size_t orig = p->inner_to_orig[cell];
                const size_t slot = a->diagonal_slots ? (size_t)a->diagonal_slots[orig] : orig;
                const double *d_blk = a->diagonal + B * slot;
                if (k >= full8)
                    p->dnorm[cell] = frob_norm_5x5(d_blk);
                CfdBsrFactor factor;
                uint8_t swaps[N];
                if (!cfd_bsr_factor_diagonal(d_blk, &factor, swaps, orig, report)) {
                    free(heap_slots);
                    free(inner_to_orig);
                    free(lvl_meta);
                    return 0;
                }
                invert_from_factor(chunk_dinv + B * k, &factor, swaps);
            }
            uint64_t t1 = read_cntvct();
            inv_ticks += t1 - t0;

            /* 2) Build L & U slice indices + L1-hot edge slots for this chunk */
            const size_t l_ep_start = l_ep;
            const size_t u_ep_start = u_ep;
            size_t l_loc = 0, u_loc = 0;
            for (size_t s = 0; s < ns; ++s) {
                const uint32_t c0 = (uint32_t)(c_base + 4 * s);
                uint32_t lbeg[4], llen[4], lmax = 0;
                uint32_t ubeg[4], ulen[4], umax = 0;
                for (size_t q = 0; q < 4; ++q) {
                    uint32_t orig = p->inner_to_orig[c0 + q];
                    lbeg[q] = a->lower.row_ptr[orig];
                    llen[q] = a->lower.row_ptr[orig + 1] - lbeg[q];
                    if (llen[q] > lmax) lmax = llen[q];
                    size_t u_pr = cells - 1 - orig;
                    ubeg[q] = a->upper.row_ptr[u_pr];
                    ulen[q] = a->upper.row_ptr[u_pr + 1] - ubeg[q];
                    if (ulen[q] > umax) umax = ulen[q];
                }
                p->l_slice_deg[l_si + s] = lmax;
                p->u_slice_deg[u_si + s] = umax;
                for (uint32_t e = 0; e < lmax; ++e) {
                    for (size_t q = 0; q < 4; ++q) {
                        if (e < llen[q]) {
                            uint32_t ep = lbeg[q] + e;
                            p->l_slice_col[l_ep] = orig_to_inner[a->lower.columns[ep]];
                            l_slots_buf[l_loc] = a->lower.slots ? a->lower.slots[ep] : ep;
                        } else {
                            p->l_slice_col[l_ep] = 0;
                            l_slots_buf[l_loc] = UINT32_MAX;
                        }
                        ++l_ep;
                        ++l_loc;
                    }
                }
                for (uint32_t e = 0; e < umax; ++e) {
                    for (size_t q = 0; q < 4; ++q) {
                        if (e < ulen[q]) {
                            uint32_t ep = ubeg[q] + e;
                            p->u_slice_col[u_ep] = orig_to_inner[a->upper.columns[ep]];
                            u_slots_buf[u_loc] = a->upper.slots ? a->upper.slots[ep] : ep;
                        } else {
                            p->u_slice_col[u_ep] = 0;
                            u_slots_buf[u_loc] = UINT32_MAX;
                        }
                        ++u_ep;
                        ++u_loc;
                    }
                }
            }
            uint64_t t2 = read_cntvct();
            idx_ticks += t2 - t1;

            /* 3) Fused single-pass L + U transform sharing chunk_dinv in z8..z27 */
            SmeP6FusedLuArgs lu_args = {
                .n_slices = ns,
                .l_deg = p->l_slice_deg + l_si,
                .u_deg = p->u_slice_deg + u_si,
                .dinv_chunk = chunk_dinv,
                .l_src_blk = a->lower.blocks,
                .u_src_blk = a->upper.blocks,
                .l_slots = l_slots_buf,
                .u_slots = u_slots_buf,
                .l_dst_blk = (float *)p->l_slice_blk + l_ep_start * B,
                .u_dst_blk = (float *)p->u_slice_blk + u_ep_start * B,
            };
            valid &= sme_p6_build_sell4_lu_fused(&lu_args);
            uint64_t t3 = read_cntvct();
            xfm_ticks += t3 - t2;

            l_si += ns;
            u_si += ns;
        }

        /* Level tail cells (0..3 cells) */
        size_t l_ti = lvl_l_tcell[lvl];
        size_t u_ti = total_tail_cells - (l_ti + rem);
        size_t l_tep = lvl_l_tedge[lvl];
        u_tedge_prefix += lvl_u_tedge_cnt[lvl];
        size_t u_tep = u_tail_edges - u_tedge_prefix;
        for (size_t q = 0; q < rem; ++q) {
            uint64_t tt0 = read_cntvct();
            const size_t c = begin + 4 * n_sl + q;
            const size_t orig = p->inner_to_orig[c];
            const size_t d_slot = a->diagonal_slots ? (size_t)a->diagonal_slots[orig] : orig;
            const double *d_blk = a->diagonal + B * d_slot;
            p->dnorm[c] = frob_norm_5x5(d_blk);
            CfdBsrFactor factor;
            uint8_t swaps[N];
            if (!cfd_bsr_factor_diagonal(d_blk, &factor, swaps, orig, report)) {
                free(heap_slots);
                free(inner_to_orig);
                free(lvl_meta);
                return 0;
            }
            double *dinv_one = p->dinv + B * c;
            invert_from_factor(dinv_one, &factor, swaps);
            uint64_t tt1 = read_cntvct();
            inv_ticks += tt1 - tt0;

            for (uint32_t ep = a->lower.row_ptr[orig]; ep < a->lower.row_ptr[orig + 1]; ++ep) {
                p->l_tail_col[l_tep] = orig_to_inner[a->lower.columns[ep]];
                size_t slot = a->lower.slots ? (size_t)a->lower.slots[ep] : (size_t)ep;
                if (!pack_tail_block(p->l_tail_blk, l_tep, dinv_one, a->lower.blocks + B * slot, 1))
                    valid = 0;
                ++l_tep;
            }
            p->l_tail_row[++l_ti] = (uint32_t)l_tep;

            const size_t u_pr = cells - 1 - orig;
            for (uint32_t ep = a->upper.row_ptr[u_pr]; ep < a->upper.row_ptr[u_pr + 1]; ++ep) {
                p->u_tail_col[u_tep] = orig_to_inner[a->upper.columns[ep]];
                size_t slot = a->upper.slots ? (size_t)a->upper.slots[ep] : (size_t)ep;
                if (!pack_tail_block(p->u_tail_blk, u_tep, dinv_one, a->upper.blocks + B * slot, 1))
                    valid = 0;
                ++u_tep;
            }
            p->u_tail_row[++u_ti] = (uint32_t)u_tep;
            idx_ticks += read_cntvct() - tt1;
        }
    }

    free(heap_slots);
    free(inner_to_orig);
    free(lvl_meta);

    p->prep.inverse = inv_ticks;
    p->prep.index = idx_ticks;
    p->prep.transform = xfm_ticks;
    p->prep.validate = 0;
    if (!valid)
        return 2;
    return 1;
}
#endif

static int
#if CFD_P9_D
p9_inverse(const CfdBsr *a, CfdBsrArm *p, CfdBsrFactorReport *report, uint16_t *batch_flags)
{
#else
prepare_inverse(const CfdBsr *a, CfdBsrArm *p, CfdBsrFactorReport *report)
{
#endif
    const size_t cells = a->cells;
    /* Factor & invert all diagonal blocks via 8-tile SME (NO p->diagonal export!) */
    static const double identity[B] = {
        1, 0, 0, 0, 0,
        0, 1, 0, 0, 0,
        0, 0, 1, 0, 0,
        0, 0, 0, 1, 0,
        0, 0, 0, 0, 1,
    };
#if CFD_SME_P35_PREP_SCRATCH
    // Forward/solution vectors do not contain live data until Solve.
#if CFD_P9_D
    uint16_t *fb_flags = batch_flags ? batch_flags : (uint16_t *)p->v_y;
    if (!batch_flags && p->once)
#else
    uint16_t *fb_flags = (uint16_t *)p->v_y;
    if (p->once)
#endif
        fb_flags = (uint16_t *)((unsigned char *)p->v_rhs + align_up(cells * sizeof(uint32_t), 64));
#else
    uint16_t *fb_flags = calloc(align_up(cells * sizeof(uint16_t), 64) / sizeof(uint16_t), sizeof(uint16_t));
#if CFD_SME_P34_FP32
    prepare_peak(&p->prep, p->arena_bytes + sizeof(*p) + align_up(cells * sizeof(uint16_t), 64));
#endif
#endif
    if (!fb_flags) {
        return 0;
    }

    const double floor = cfd_pivot_floor(CFD_DEFAULT_PIVOT_EPSILON);
    const size_t full8 = cells & ~(size_t)7;
    const uint32_t *cell_map = p->inner_to_orig; /* NULL for S3/S4 */
#if CFD_SME_P6 == P6_MODE_B || CFD_SME_P6 == P6_MODE_D
    if (p6_sve_lanes() == 8) {
        report->min_unpivoted_abs = sve_p6_factor_inv8_gather(
            full8, a->diagonal, a->diagonal_slots, cell_map,
            p->dinv, p->dnorm, fb_flags, floor);
    } else
#elif CFD_SME_P6 == P6_MODE_D2
    if (p6_sve_lanes() == 8) {
        report->min_unpivoted_abs = sve_p6_factor_inv8_gather_v2(
            full8, a->diagonal, a->diagonal_slots, cell_map,
            p->dinv, p->dnorm, fb_flags, floor);
    } else
#elif CFD_SME_P6 == P6_MODE_D2_NOPST
    if (p6_sve_lanes() == 8) {
        report->min_unpivoted_abs = sve_p6_factor_inv8_gather_v2_nopst(
            full8, a->diagonal, a->diagonal_slots, cell_map,
            p->dinv, p->dnorm, fb_flags, floor);
    } else
#elif CFD_SME_P6 == P6_MODE_ADAPTIVE
    if (p6_sve_lanes() == 8) {
#if CFD_P12_CD
        if (p->inverse)
            report->min_unpivoted_abs = p->inverse(
                full8, a->diagonal, a->diagonal_slots, p->d_offsets ? p->d_offsets : cell_map,
                p->dinv, p->dnorm, fb_flags, floor);
        else
#endif
#if CFD_P9_D
        if ((batch_flags ? p->cells : cells) < P7_GATHER_THRESHOLD)
#else
        if (cells < P7_GATHER_THRESHOLD)
#endif
            report->min_unpivoted_abs = sve_p6_factor_inv8_gather(
                full8, a->diagonal, a->diagonal_slots, cell_map,
                p->dinv, p->dnorm, fb_flags, floor);
        else
            report->min_unpivoted_abs = sve_p6_factor_inv8_gather_v2(
                full8, a->diagonal, a->diagonal_slots, cell_map,
                p->dinv, p->dnorm, fb_flags, floor);
    } else
#elif CFD_SME_P6 == P6_MODE_B_STACK
    if (p6_sve_lanes() == 8) {
        report->min_unpivoted_abs = sve_p6_factor_inv8_stack(
            full8, a->diagonal, a->diagonal_slots, cell_map,
            p->dinv, p->dnorm, fb_flags, floor);
    } else
#endif
    report->min_unpivoted_abs = sme_p34_factor_inv8(
        full8, a->diagonal, a->diagonal_slots, cell_map,
        p->dinv, p->dnorm, fb_flags, identity, floor);

    for (size_t i = 0; i < cells; ++i) {
        if (i < full8 && !fb_flags[i])
            continue;
        const size_t orig = cell_map ? (size_t)cell_map[i] : i;
        const size_t slot = a->diagonal_slots ? (size_t)a->diagonal_slots[orig] : orig;
        const double *d_blk = a->diagonal + B * slot;
        if (p->dnorm && i >= full8)
            p->dnorm[i] = frob_norm_5x5(d_blk);
        CfdBsrFactor factor;
        uint8_t swaps[N];
        if (!cfd_bsr_factor_diagonal(d_blk, &factor, swaps, orig, report)) {
#if !CFD_SME_P35_PREP_SCRATCH
            free(fb_flags);
#endif
            return 0;
        }
        invert_from_factor(p->dinv + B * i, &factor, swaps);
    }
#if !CFD_SME_P35_PREP_SCRATCH
    free(fb_flags);
#endif
    return 1;
}

#if CFD_P9_D
static int
prepare_inverse(const CfdBsr *a, CfdBsrArm *p, CfdBsrFactorReport *report)
{
    return p9_inverse(a, p, report, NULL);
}

#if !CFD_P9_C1 || CFD_P9_C2 || CFD_SME_P8 != P8_DIRECT_G || !CFD_SME_P35_PREP_SCRATCH
#error "9D requires the 9C1 full-slot one-shot G layout"
#endif
_Static_assert(CFD_P9_BATCH % 8 == 0, "batch must preserve full slices");
#include "cfd_bsr_sme_p9_batch.inc"
#endif

#if P6_CASCADED && CFD_SME_P34 == P34_MODE_S5
static int
prepare_slices(const SmeP6LuLevelsArgs *lv, size_t n_slices,
               const uint32_t *upper_slice_cell, int fp32)
{
    if (fp32)
        return sme_p6_build_sell4_lu_levels(lv);
    const SmeP34Sell4BuildArgs lower = {
        .n_slices = n_slices, .slice_cell = lv->l_scell, .slice_deg = lv->l_deg,
        .dinv = lv->dinv, .src_blk = lv->l_src_blk,
        .edge_slots = lv->l_slots, .dst_blk = lv->l_dst_blk,
    };
    const SmeP34Sell4BuildArgs upper = {
        .n_slices = n_slices, .slice_cell = upper_slice_cell, .slice_deg = lv->u_deg,
        .dinv = lv->dinv, .src_blk = lv->u_src_blk,
        .edge_slots = lv->u_slots, .dst_blk = lv->u_dst_blk,
    };
    sme_p34_build_sell4_tri(&lower);
    sme_p34_build_sell4_tri(&upper);
    return 1;
}
#endif

/* Round the retained mapping to whole THPs. Alignment is a hint only,
 * correctness is independent of THP availability. */
enum { P8_HUGE = 2 * 1024 * 1024 };

static void *
map_workspace(size_t bytes, int aligned)
{
    size_t reserve = bytes + (aligned ? P8_HUGE : 0);
    void *mem = mmap(NULL, reserve, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (!aligned || mem == MAP_FAILED)
        return mem;
    uintptr_t start = (uintptr_t)mem;
    uintptr_t base = align_up(start, P8_HUGE);
    if (base > start)
        munmap(mem, base - start);
    munmap((void *)(base + bytes), reserve - bytes - (base - start));
    return (void *)base;
}

#define CFD_P9_C2_ACTIVE (CFD_P9_C2 > 0)
#ifndef CFD_P9_C2
#define CFD_P9_C2 0
#endif
#ifndef CFD_P9_C1
#define CFD_P9_C1 0
#endif
#if CFD_P9_C2
#include "cfd_bsr_sme_p9_runs.inc"
#endif
#if CFD_P9_C1
// Full slices only. Keep the existing column order and padding sentinel.
// The common prefix needs no per-row bounds checks.
#if CFD_P17
#define P9_COL(k) (map[t->columns[k]] << shift)
static inline void
p9_slots_scaled(unsigned shift, const CfdBsrTriangle *t, const uint32_t *map,
#else
#define P9_COL(k) map[t->columns[k]]
static inline void
p9_slots(const CfdBsrTriangle *t, const uint32_t *map,
#endif
         const uint32_t start[4], const uint32_t len[4], uint32_t degree,
         uint32_t *restrict cols, uint32_t *restrict slots)
{
    uint32_t common = len[0];
    for (unsigned q = 1; q < 4; ++q)
        if (len[q] < common) common = len[q];
    for (uint32_t e = 0; e < common; ++e) {
        for (unsigned q = 0; q < 4; ++q) {
            uint32_t k = start[q] + e;
            *cols++ = P9_COL(k);
            *slots++ = t->slots ? t->slots[k] : k;
        }
    }
    for (uint32_t e = common; e < degree; ++e) {
        for (unsigned q = 0; q < 4; ++q) {
            uint32_t k = start[q] + e;
            *cols++ = e < len[q] ? P9_COL(k) : 0;
            *slots++ = e < len[q] ? (t->slots ? t->slots[k] : k) : UINT32_MAX;
        }
    }
}
#undef P9_COL

#if CFD_P17
static inline void
p9_slots(const CfdBsrTriangle *t, const uint32_t *map,
         const uint32_t start[4], const uint32_t len[4], uint32_t degree,
         uint32_t *restrict cols, uint32_t *restrict slots)
{
    p9_slots_scaled(0, t, map, start, len, degree, cols, slots);
}
#endif
#endif

#if CFD_P10D
static void
p10d_filter_min_run(uint8_t *flags, size_t n, uint8_t bit, size_t min_run)
{
    if (min_run <= 1)
        return;
    for (size_t i = 0; i < n;) {
        if (!(flags[i] & bit)) {
            ++i;
            continue;
        }
        size_t j = i + 1;
        while (j < n && (flags[j] & bit))
            ++j;
        if (j - i < min_run)
            for (size_t k = i; k < j; ++k)
                flags[k] &= (uint8_t)~bit;
        i = j;
    }
}
#endif

static int
prepare_p34(const CfdBsr *a, CfdBsrArm **context, CfdBsrFactorReport *report,
            int fp32, int reusable, const double *once_rhs, double *once_g)
{
    (void)once_g;
#ifndef CFD_BSR_WARM_PREPARE
    (void)reusable;
#endif
#if CFD_SME_P6 == P6_MODE_C || CFD_SME_P6 == P6_MODE_C_STACK
    if (fp32)
        return prepare_p6_fused(a, context, report);
#endif
    *report = cfd_bsr_factor_report();
#if CFD_SME_P34_FP32
    uint64_t stage_start = read_cntvct();
#endif
    const unsigned long required = HWCAP2_SME | HWCAP2_SME_F64F64 | HWCAP2_SME_FA64;
    if ((getauxval(AT_HWCAP2) & required) != required) {
        fputs("Phase 3/4 SME binary requires HWCAP2_SME, SME_F64F64, and SME_FA64\n", stderr);
        return 0;
    }
    size_t lanes = cfd_bsr_sme_lanes();
#if (defined(CFD_P9) && (CFD_P9 & 4)) || CFD_P9_B2 == 2
    if (lanes != 8) {
        fputs("Phase 9 paired stores or sixth-column fusion require 512-bit SME\n", stderr);
        return 0;
    }
#endif
    if (lanes < N) {
        fputs("SME sweep requires at least five streaming FP64 lanes\n", stderr);
        return 0;
    }

    CfdBsrArm *p = *context = calloc(1, sizeof(*p));
    if (!p)
        return 0;
    p->lanes = lanes;
    p->fp32 = fp32;
    p->cells = a->cells;
    p->lower_blocks = a->lower.row_ptr[a->cells];
    p->upper_blocks = a->upper.row_ptr[a->cells];

    const size_t cells = a->cells;
#if CFD_P9_D
    size_t sz_dinv = align_up(cells * B * sizeof(double), 64);
#else
    const size_t sz_dinv = align_up(cells * B * sizeof(double), 64);
#endif
#ifdef CFD_SME_P8
    p->once = fp32 && once_rhs ? CFD_SME_P8 : 0;
#else
    (void)once_rhs;
#endif
#if CFD_P9_D
    const int batched = p->once == P8_DIRECT_G;
    const size_t capacity = !CFD_P9_BATCH || cells < CFD_P9_BATCH+7 ? cells : CFD_P9_BATCH+7;
    const size_t g_bytes = align_up(cells*N*sizeof(double), 64);
    const size_t flag_bytes = align_up(capacity*sizeof(uint16_t), 64);
    const size_t window_bytes = align_up(capacity*B*sizeof(double), 64);
    if (batched && CFD_P9_D == 2) {
        // Reuse the u/t vector only until Solve. The small-mesh case
        // reserves enough space for the window even if u/t is smaller.
        size_t needed = window_bytes + flag_bytes;
        sz_dinv = g_bytes + (needed > cells*P34_STRIDE ? needed : cells*P34_STRIDE);
        p->prep.inverse_capacity = capacity*B*sizeof(double);
    }
#endif
    const size_t sz_dnorm = (!p->once && CFD_SME_P34 >= P34_MODE_S4) ?
        align_up(cells * sizeof(double), 64) : 0;
    const size_t vectors = p->once == 3 ? 3 : p->once ? (CFD_P10 >= 5 ? 2 : 1) : 5;
    /* Even a single-cell mesh needs separate permutation and pivot flags. */
    const size_t sz_vecs = vectors == 1 && cells == 1 ? 128 : vectors * cells * P34_STRIDE;
#if CFD_SME_P34 == P34_MODE_S5
    /* O(N) in-level counting sort by (min(L_deg,15), min(U_deg,15)) */
#if CFD_SME_P34_FAST_PACK
    size_t planned_slices = 0;
    for (size_t l = 0; l < a->levels; ++l)
        planned_slices += (a->level_ptr[l+1] - a->level_ptr[l])/4;
    uint32_t *inner_to_orig = malloc((2*cells + 4*planned_slices)*sizeof(uint32_t));
    if (!inner_to_orig)
        return 0;
    uint32_t *orig_to_inner = inner_to_orig + cells;
    uint32_t *l_scell = orig_to_inner + cells;
    uint32_t *u_scell = l_scell + planned_slices;
    uint32_t *l_sdeg = u_scell + planned_slices;
    uint32_t *u_sdeg = l_sdeg + planned_slices;
#else
    uint32_t *inner_to_orig = malloc(cells * sizeof(uint32_t));
    // C1 appends the planned degrees to the temporary permutation.
    // Reusable contexts and FP64 retries still need explicit slice cells.
    const int joint = CFD_P9_C1 && (p->once == 2 || p->once == P8_DIRECT_G);
    const size_t plan_cap = joint ? cells/4 : 0;
    uint32_t *orig_to_inner = malloc((cells + 2*plan_cap) * sizeof(uint32_t));
#if CFD_P10D
    uint8_t *p10d_flags = (joint && plan_cap) ? malloc(plan_cap) : NULL;
    size_t p10d_kept_slices = 0, p10d_n_p_runs = 0, p10d_n_l_runs = 0, p10d_n_u_runs = 0;
    if (!inner_to_orig || !orig_to_inner || (joint && plan_cap && !p10d_flags)) {
        free(inner_to_orig);
        free(orig_to_inner);
        free(p10d_flags);
        return 0;
    }
#else
    if (!inner_to_orig || !orig_to_inner) {
        free(inner_to_orig);
        free(orig_to_inner);
        return 0;
    }
#endif
#endif
    size_t total_slices = 0, total_tail_cells = 0;
    size_t l_slice_edges = 0, u_slice_edges = 0;
    size_t l_tail_edges = 0, u_tail_edges = 0;

    for (size_t lvl = 0; lvl < a->levels; ++lvl) {
        const size_t begin = a->level_ptr[lvl];
        const size_t end = a->level_ptr[lvl + 1];
        const size_t len = end - begin;
        uint32_t counts[256] = {0};
        for (size_t orig = begin; orig < end; ++orig) {
            uint32_t ld = a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
            size_t u_pr = cells - 1 - orig;
            uint32_t ud = a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
            if (ld > 15) ld = 15;
            if (ud > 15) ud = 15;
            counts[(ld << 4) | ud]++;
        }
        uint32_t pos[256];
        uint32_t acc = (uint32_t)begin;
        for (unsigned b = 0; b < 256; ++b) {
            pos[b] = acc;
            acc += counts[b];
        }
        for (size_t orig = begin; orig < end; ++orig) {
            uint32_t ld = a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
            size_t u_pr = cells - 1 - orig;
            uint32_t ud = a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
            if (ld > 15) ld = 15;
            if (ud > 15) ud = 15;
            uint32_t dst = pos[(ld << 4) | ud]++;
            inner_to_orig[dst] = (uint32_t)orig;
            orig_to_inner[orig] = dst;
        }
        const size_t n_sl = len / 4;
        const size_t rem = len % 4;
        total_slices += n_sl;
        total_tail_cells += rem;
        for (size_t s = 0; s < n_sl; ++s) {
            uint32_t lmax = 0, umax = 0;
#if CFD_P10D
            uint32_t lmin = UINT32_MAX, umin = UINT32_MAX;
#endif
            for (size_t q = 0; q < 4; ++q) {
                uint32_t orig = inner_to_orig[begin + 4 * s + q];
                uint32_t ld = a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
                size_t u_pr = cells - 1 - orig;
                uint32_t ud = a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
                if (ld > lmax) lmax = ld;
                if (ud > umax) umax = ud;
#if CFD_P10D
                if (ld < lmin) lmin = ld;
                if (ud < umin) umin = ud;
#endif
            }
#if CFD_SME_P34_FAST_PACK
            const size_t ls = total_slices - n_sl + s;
            const size_t us = planned_slices - total_slices + s;
            l_scell[ls] = u_scell[us] = (uint32_t)(begin + 4*s);
            l_sdeg[ls] = lmax;
            u_sdeg[us] = umax;
#endif
#if CFD_P9_C1
            if (joint) {
                // U fills backwards by level but forwards within a level.
                orig_to_inner[cells + total_slices - n_sl + s] = lmax;
                orig_to_inner[cells + 2*plan_cap - total_slices + s] = umax;
#if CFD_P10D
                uint8_t f = 0;
                if ((CFD_P10D_SIDES & 1) && lmin >= CFD_P10D_THRESH) f |= 1;
                if ((CFD_P10D_SIDES & 2) && umin >= CFD_P10D_THRESH) f |= 2;
                p10d_flags[total_slices - n_sl + s] = f;
#endif
            }
#endif
            l_slice_edges += lmax;
            u_slice_edges += umax;
        }
#if CFD_P10D
        if (joint && n_sl) {
            uint8_t *lf = p10d_flags + (total_slices - n_sl);
            if (CFD_P10D_MIN_RUN > 1) {
                if (CFD_P10D_SIDES & 1)
                    p10d_filter_min_run(lf, n_sl, 1, CFD_P10D_MIN_RUN);
                if (CFD_P10D_SIDES & 2)
                    p10d_filter_min_run(lf, n_sl, 2, CFD_P10D_MIN_RUN);
            }
            uint8_t prev_p = 255, prev_l = 255, prev_u = 255;
            for (size_t s = 0; s < n_sl; ++s) {
                uint8_t f = lf[s];
                if (f != prev_p) { ++p10d_n_p_runs; prev_p = f; }
                if ((f & 1) != prev_l) { ++p10d_n_l_runs; prev_l = f & 1; }
                if ((f & 2) != prev_u) { ++p10d_n_u_runs; prev_u = f & 2; }
                if (f & 1) {
                    ++p->prep.p10d_l_slices;
                    for (size_t q = 0; q < 4; ++q) {
                        uint32_t orig = inner_to_orig[begin + 4 * s + q];
                        p->prep.p10d_l_blocks += a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
                    }
                }
                if (f & 2) {
                    ++p->prep.p10d_u_slices;
                    for (size_t q = 0; q < 4; ++q) {
                        uint32_t orig = inner_to_orig[begin + 4 * s + q];
                        size_t u_pr = cells - 1 - orig;
                        p->prep.p10d_u_blocks += a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
                    }
                }
                if (f && !CFD_P10D_DETECT)
                    ++p10d_kept_slices;
            }
        }
#endif
        for (size_t q = 0; q < rem; ++q) {
            uint32_t orig = inner_to_orig[begin + 4 * n_sl + q];
            size_t u_pr = cells - 1 - orig;
            l_tail_edges += a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
            u_tail_edges += a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
        }
    }
    p->l_padded_blocks = 4 * l_slice_edges + l_tail_edges;
    p->u_padded_blocks = 4 * u_slice_edges + u_tail_edges;

#ifdef CFD_BSR_WARM_PREPARE
    if (reusable) {
        p->warm.topology = topology_copy(a);
        const size_t n_tails = l_tail_edges + u_tail_edges;
        p->warm.tails = n_tails ? malloc(n_tails * sizeof(*p->warm.tails)) : NULL;
        if (!p->warm.topology || (n_tails && !p->warm.tails)) {
            free(inner_to_orig);
            free(orig_to_inner);
#if CFD_P10D
            free(p10d_flags);
#endif
            return 0;
        }
        p->warm.symbolic_bytes = sizeof(*p->warm.topology) + n_tails * sizeof(*p->warm.tails);
        for (size_t i = 0; i < TOPOLOGY_ARRAYS; ++i)
            p->warm.symbolic_bytes += p->warm.topology->sizes[i] * sizeof(uint32_t);
        p->warm.lower_tail_edges = l_tail_edges;
        p->warm.upper_tail_edges = u_tail_edges;
    }
#endif
    const size_t value_bytes = fp32 ? sizeof(float) : sizeof(double);
    const size_t sz_map = align_up(cells * sizeof(uint32_t), 64);
    const size_t sz_sdeg = align_up((total_slices + 1) * sizeof(uint32_t), 64);
    const size_t sz_lcol = align_up((4 * l_slice_edges + 4) * sizeof(uint32_t), 64);
    const size_t sz_ucol = align_up((4 * u_slice_edges + 4) * sizeof(uint32_t), 64);
    const size_t sz_lblk = align_up((4 * l_slice_edges + 1) * B * value_bytes, 64);
    const size_t sz_ublk = align_up((4 * u_slice_edges + 1) * B * value_bytes, 64);
    const size_t sz_trow = align_up((total_tail_cells + 1) * sizeof(uint32_t), 64);
    const size_t sz_ltcol = align_up((l_tail_edges + 1) * sizeof(uint32_t), 64);
    const size_t sz_utcol = align_up((u_tail_edges + 1) * sizeof(uint32_t), 64);
    const size_t sz_ltblk = align_up((l_tail_edges + 1) * B * value_bytes, 64);
    const size_t sz_utblk = align_up((u_tail_edges + 1) * B * value_bytes, 64);
#if CFD_P10D
    const size_t sz_p10d_dinv = (joint && p10d_kept_slices) ?
        align_up(p10d_kept_slices * 4 * B * sizeof(double), 64) : 0;
    const size_t sz_p10d_lruns = joint ? align_up((p10d_n_l_runs + 1) * sizeof(P10dRun), 64) : 0;
    const size_t sz_p10d_uruns = joint ? align_up((p10d_n_u_runs + 1) * sizeof(P10dRun), 64) : 0;
#endif

    const size_t arena_maps = CFD_SME_P35_PREP_SCRATCH ? sz_map : 2 * sz_map;
    const size_t total = align_up(
        sz_dinv + sz_dnorm + sz_vecs + arena_maps +
        2 * sz_sdeg + sz_lcol + sz_ucol + sz_lblk + sz_ublk +
        2 * sz_trow + sz_ltcol + sz_utcol + sz_ltblk + sz_utblk
#if CFD_P10D
        + sz_p10d_dinv + sz_p10d_lruns + sz_p10d_uruns
#endif
        , p->once ? P8_HUGE : 4096);
#else
    const size_t value_bytes = fp32 ? sizeof(float) : sizeof(double);
    const size_t sz_lower = align_up((p->lower_blocks + 1) * B * value_bytes, 64);
    const size_t sz_upper = align_up((p->upper_blocks + 1) * B * value_bytes, 64);
    const size_t total = align_up(sz_lower + sz_upper + sz_dinv + sz_dnorm + sz_vecs, 4096);
    p->l_padded_blocks = p->lower_blocks;
    p->u_padded_blocks = p->upper_blocks;
#endif

#if CFD_SME_P34_FP32
    p->prep.plan = read_cntvct() - stage_start;
    stage_start += p->prep.plan;
    const size_t persistent_bytes = total + sizeof(*p);
#if CFD_SME_P34 == P34_MODE_S5
    p->prep.offdiag_allocated_bytes = sz_lblk + sz_ublk + sz_ltblk + sz_utblk;
    prepare_peak(&p->prep, persistent_bytes + 2 * cells * sizeof(uint32_t)
#if CFD_P9_C1
                 + 2 * plan_cap * sizeof(uint32_t)
#endif
#if CFD_P10D
                 + (joint ? plan_cap : 0)
#endif
    );
#else
    p->prep.offdiag_allocated_bytes = sz_lower + sz_upper;
    prepare_peak(&p->prep, persistent_bytes);
#endif
#endif
    void *arena = map_workspace(total, p->once);
    if (arena == MAP_FAILED) {
#if CFD_SME_P34 == P34_MODE_S5
        free(inner_to_orig);
#if !CFD_SME_P34_FAST_PACK
        free(orig_to_inner);
#if CFD_P10D
        free(p10d_flags);
#endif
#endif
#endif
        return 0;
    }
#ifdef MADV_HUGEPAGE
    (void)madvise(arena, total, MADV_HUGEPAGE);
#endif
    p->arena = arena;
    p->arena_bytes = total;
    p->vector_bytes = sz_vecs;
    unsigned char *cur = arena;

    p->dinv = (double *)cur;       cur += sz_dinv;
    if (sz_dnorm) {
        p->dnorm = (double *)cur;  cur += sz_dnorm;
    }
    p->v_rhs = (double *)cur;
    const size_t stride = cells * P34_STRIDE_LANES;
    if (CFD_P10 >= 5 && p->once == P8_DIRECT_G) {
        // Keep R until F3. Only the first vector may hold live slot indices.
        p->v_neg_z = p->v_rhs;
        p->v_x = p->v_y = p->v_dq = p->v_rhs + stride;
    } else if (p->once == 1 || p->once == 2) {
        /* First forward consumes RHS and Dinv. Backward replaces y with
         * dq in level order. Two disjoint 64N windows fit inside 200N. */
        p->v_y = p->v_dq = p->once == 1 ? p->v_rhs : p->dinv;
        p->v_x = p->once == 1 ? p->dinv : p->v_rhs;
        p->v_neg_z = p->dinv + stride;
    } else if (p->once >= P8_DIRECT_A) {
        // h -> x and u -> t -> u. B uses the already consumed inverse
        // prefix for h while its RHS arena still contains live slot indices.
        p->v_x = p->v_y = p->v_dq = p->once == P8_DIRECT_B ? p->dinv : p->v_rhs;
#if CFD_P9_D == 2
        if (batched)
            p->v_neg_z = p->dinv + g_bytes/sizeof(double);
        else
#endif
            p->v_neg_z = p->dinv + stride;
    } else if (p->once == 3) {
        p->v_neg_z = p->v_rhs;
        p->v_x = p->v_rhs + stride;
        p->v_y = p->v_dq = p->v_x + stride;
    } else {
        p->v_x = p->v_rhs + stride;
        p->v_y = p->v_x + stride;
        p->v_dq = p->v_y + stride;
        p->v_neg_z = p->v_dq + stride;
    }
    cur += sz_vecs;

#if CFD_SME_P34 == P34_MODE_S5
    p->inner_to_orig = (uint32_t *)cur; cur += sz_map;
#if CFD_SME_P35_PREP_SCRATCH
    // No Solve path reads the inverse permutation. Use part of the idle RHS.
    p->orig_to_inner = (uint32_t *)p->v_rhs;
#else
    p->orig_to_inner = (uint32_t *)cur; cur += sz_map;
#endif
    memcpy(p->inner_to_orig, inner_to_orig, cells * sizeof(uint32_t));
    memcpy(p->orig_to_inner, orig_to_inner, cells * sizeof(uint32_t));
#if CFD_P9_C1
    if (joint) {
        memcpy(cur, orig_to_inner + cells, total_slices * sizeof(uint32_t));
        memcpy(cur + sz_sdeg, orig_to_inner + cells + 2*plan_cap - total_slices,
               total_slices * sizeof(uint32_t));
    }
#endif
#if !CFD_SME_P34_FAST_PACK
    free(inner_to_orig);
    free(orig_to_inner);
#endif

    p->l_slice_deg = (uint32_t *)cur; cur += sz_sdeg;
    p->u_slice_deg = (uint32_t *)cur; cur += sz_sdeg;
    p->l_slice_col = (uint32_t *)cur; cur += sz_lcol;
    p->u_slice_col = (uint32_t *)cur; cur += sz_ucol;
    p->l_slice_blk = (double *)cur;   cur += sz_lblk;
    p->u_slice_blk = (double *)cur;   cur += sz_ublk;
    p->l_tail_row  = (uint32_t *)cur; cur += sz_trow;
    p->u_tail_row  = (uint32_t *)cur; cur += sz_trow;
    p->l_tail_col  = (uint32_t *)cur; cur += sz_ltcol;
    p->u_tail_col  = (uint32_t *)cur; cur += sz_utcol;
    p->l_tail_blk  = (double *)cur;   cur += sz_ltblk;
    p->u_tail_blk  = (double *)cur;   cur += sz_utblk;
#if CFD_P10D
    p->p10d_dinv   = sz_p10d_dinv ? (double *)cur : NULL;  cur += sz_p10d_dinv;
    p->p10d_l_runs = sz_p10d_lruns ? (P10dRun *)cur : NULL; cur += sz_p10d_lruns;
    p->p10d_u_runs = sz_p10d_uruns ? (P10dRun *)cur : NULL; cur += sz_p10d_uruns;
    p->prep.p10d_kept_slices = p10d_kept_slices;
    p->prep.p10d_l_runs = p10d_n_l_runs;
    p->prep.p10d_u_runs = p10d_n_u_runs;
    p->prep.p10d_p_runs = p10d_n_p_runs;
    p->prep.p10d_kept_dinv_bytes = sz_p10d_dinv;
    p->prep.p10d_runs_bytes = sz_p10d_lruns + sz_p10d_uruns;
#endif
#else
    p->lower = (double *)cur; cur += sz_lower;
    p->upper = (double *)cur; cur += sz_upper;
#endif

#if CFD_SME_P34_FP32
    p->prep.arena = read_cntvct() - stage_start;
    stage_start += p->prep.arena;
#endif
#if CFD_P9_D
    if (!batched)
#endif
    if (!prepare_inverse(a, p, report)) {
#if CFD_SME_P34_FAST_PACK
        free(inner_to_orig);
#endif
#if CFD_P10D && !CFD_SME_P34_FAST_PACK
        free(p10d_flags);
#endif
        return 0;
    }
#if CFD_SME_P34_FP32
    p->prep.inverse = read_cntvct() - stage_start;
    stage_start += p->prep.inverse;
#endif

#if CFD_SME_P34 == P34_MODE_S3
    /* S3: transpose L and U to column-major (no p->diagonal needed!) */
    sme_phase1_transpose(p->lower_blocks, p->lower, a->lower.blocks, a->lower.slots);
    sme_phase1_transpose(p->upper_blocks, p->upper, a->upper.blocks, a->upper.slots);
#elif CFD_SME_P34 == P34_MODE_S4
#if CFD_SME_P34_FP32
    int finite = 1;
    if (fp32) {
        const SmeP7CsrArgs args = {
            .cells = cells, .dinv = p->dinv,
            .lower = {a->lower.row_ptr, a->lower.blocks, a->lower.slots, (float *)p->lower},
            .upper = {a->upper.row_ptr, a->upper.blocks, a->upper.slots, (float *)p->upper},
        };
        finite = sme_p7_build_csr_lu(&args);
    } else
#endif
    {
        sme_p34_pretransform_tri(cells, a->lower.row_ptr, p->dinv,
                                 a->lower.blocks, a->lower.slots, p->lower, 0);
        sme_p34_pretransform_tri(cells, a->upper.row_ptr, p->dinv,
                                 a->upper.blocks, a->upper.slots, p->upper, 1);
    }
#if CFD_SME_P34_FP32
    p->prep.transform = read_cntvct() - stage_start;
    if (!finite)
        return 2;
#endif
#elif CFD_SME_P34 == P34_MODE_S5
#if CFD_SME_P34_FAST_PACK
    memcpy(p->l_slice_deg, l_sdeg, total_slices*sizeof(*l_sdeg));
    memcpy(p->u_slice_deg, u_sdeg, total_slices*sizeof(*u_sdeg));
    size_t capacity = 2048;
    for (size_t i = 0; i < total_slices; ++i) {
        size_t l_need = 4*(size_t)l_sdeg[i], u_need = 4*(size_t)u_sdeg[i];
        if (l_need > capacity)
            capacity = l_need;
        if (u_need > capacity)
            capacity = u_need;
    }
    uint32_t *slots = malloc(capacity*sizeof(*slots));
    int packed = slots &&
        pack_slices(a, p, 0, total_slices, l_scell, l_sdeg, p->l_slice_col, p->l_slice_blk, slots, capacity) &&
        pack_slices(a, p, 1, total_slices, u_scell, u_sdeg, p->u_slice_col, p->u_slice_blk, slots, capacity);
    free(slots);
    free(inner_to_orig);
    if (!packed)
        return 0;
    pack_tail(a, p, 0, p->l_tail_row, p->l_tail_col, p->l_tail_blk);
    pack_tail(a, p, 1, p->u_tail_row, p->u_tail_col, p->u_tail_blk);
#else
    /* Materialize source slots once in the same order as the output stream. */
    const size_t slice_count = joint ? 0 : total_slices + 1;
    const size_t lower_slot_count = 4 * l_slice_edges + 4;
    const size_t upper_slot_count = 4 * u_slice_edges + 4;
#if CFD_SME_P34_FP32
    const size_t run_words = CFD_P9_C2_ACTIVE && joint ? total_slices : 0;
    const size_t pack_scratch_bytes = (run_words + 2 * slice_count + lower_slot_count +
                                       upper_slot_count) * sizeof(uint32_t);
    p->prep.pack_scratch_bytes = pack_scratch_bytes;
#endif
#if CFD_SME_P35_PREP_SCRATCH
    const size_t scratch_limit = CFD_P10 >= 5 && p->once ? cells * P34_STRIDE : sz_vecs;
    // Per-edge slots can outgrow the idle vectors on meshes of high degree.
    uint32_t *heap_slots = NULL;
    uint32_t *slots;
#ifdef CFD_BSR_WARM_PREPARE
    if (reusable) {
        slots = p->warm.slots = malloc(pack_scratch_bytes);
        if (!slots) {
#if CFD_P10D
            free(p10d_flags);
#endif
            return 0;
        }
        prepare_peak(&p->prep, persistent_bytes + pack_scratch_bytes);
    } else
#endif
    if (pack_scratch_bytes <= scratch_limit - sz_map) {
        slots = (uint32_t *)((unsigned char *)p->v_rhs + sz_map);
        p->prep.pack_reused_bytes = pack_scratch_bytes;
    } else {
        slots = heap_slots = malloc(pack_scratch_bytes);
        if (!slots) {
#if CFD_P10D
            free(p10d_flags);
#endif
            return 0;
        }
        prepare_peak(&p->prep, persistent_bytes + pack_scratch_bytes);
    }
    uint32_t *l_scell = joint ? NULL : slots;
    uint32_t *u_scell = joint ? NULL : slots + slice_count;
    uint32_t *l_eslots = slots + 2 * slice_count;
    uint32_t *u_eslots = l_eslots + lower_slot_count;
#if CFD_P9_C2 > 0
    if (joint)
        l_scell = u_eslots + upper_slot_count;
#endif
#else
    uint32_t *l_scell = malloc(slice_count * sizeof(*l_scell));
    uint32_t *u_scell = malloc(slice_count * sizeof(*u_scell));
    uint32_t *l_eslots = malloc(lower_slot_count * sizeof(*l_eslots));
    uint32_t *u_eslots = malloc(upper_slot_count * sizeof(*u_eslots));
    if (!l_scell || !u_scell || !l_eslots || !u_eslots) {
        free(l_scell); free(u_scell); free(l_eslots); free(u_eslots);
        return 0;
    }
#if CFD_SME_P34_FP32
    prepare_peak(&p->prep, persistent_bytes + pack_scratch_bytes);
#endif
#endif

    /* Forward L slices (levels 0..levels-1, forward within level) */
#if P6_CASCADED
#if CFD_P9_D
    size_t meta_bytes = 5 * a->levels * sizeof(uint32_t);
    if (batched) {
        meta_bytes = align_up(meta_bytes + (6*a->levels+1)*sizeof(uint32_t),64);
        if (CFD_P9_D != 2) meta_bytes += flag_bytes;
    }
    uint32_t *p6d_lvl_meta = malloc(meta_bytes);
#elif CFD_P10D
    size_t meta_bytes = (5 * a->levels + (joint ? a->levels + p10d_n_p_runs + 1 : 0)) * sizeof(uint32_t);
    uint32_t *p6d_lvl_meta = malloc(meta_bytes);
#else
    uint32_t *p6d_lvl_meta = malloc(5 * a->levels * sizeof(uint32_t));
#endif
    if (!p6d_lvl_meta) {
        free(heap_slots);
#if CFD_P10D
        free(p10d_flags);
#endif
        return 0;
    }
#ifdef CFD_BSR_WARM_PREPARE
    if (reusable) {
        p->warm.level_meta = p6d_lvl_meta;
        p->warm.symbolic_bytes += pack_scratch_bytes + 5 * a->levels * sizeof(uint32_t);
        prepare_peak(&p->prep, persistent_bytes + p->warm.symbolic_bytes);
    }
#endif
    prepare_peak(&p->prep, persistent_bytes + (heap_slots ? pack_scratch_bytes : 0)
#if CFD_P9_D
                 + meta_bytes);
#elif CFD_P10D
                 + meta_bytes + (joint ? plan_cap : 0));
#else
                 + 5 * a->levels * sizeof(uint32_t));
#endif
    uint32_t *p6d_ns = p6d_lvl_meta;
    uint32_t *p6d_ls = p6d_ns + a->levels;
    uint32_t *p6d_us = p6d_ls + a->levels;
    uint32_t *p6d_le = p6d_us + a->levels;
    uint32_t *p6d_ue = p6d_le + a->levels;
#endif
#if CFD_P9_C1
    size_t upper_end = 4 * u_slice_edges;
#endif
    size_t l_si = 0, l_ep = 0, l_ti = 0, l_tep = 0;
    p->l_tail_row[0] = 0;
    for (size_t lvl = 0; lvl < a->levels; ++lvl) {
        const size_t begin = a->level_ptr[lvl];
        const size_t end = a->level_ptr[lvl + 1];
        const size_t len = end - begin;
        const size_t n_sl = len / 4;
#if P6_CASCADED
        p6d_ns[lvl] = (uint32_t)n_sl;
        p6d_ls[lvl] = (uint32_t)l_si;
        p6d_le[lvl] = (uint32_t)l_ep;
#endif
#if CFD_P9_C1
        if (joint) {
            const size_t us = total_slices - l_si - n_sl;
            for (size_t i = 0; i < n_sl; ++i)
                upper_end -= 4 * (size_t)p->u_slice_deg[us+i];
            size_t ue = upper_end;
            p6d_us[lvl] = (uint32_t)us;
            p6d_ue[lvl] = (uint32_t)ue;
#if CFD_P9_C2 > 0
            P9Runs runs = {l_eslots + l_ep, u_eslots + ue, l_scell + l_si, 0, 0};
#endif
            for (size_t i = 0; i < n_sl; ++i, ++l_si) {
                uint32_t lb[4], ub[4], ln[4], un[4];
                const uint32_t ld = p->l_slice_deg[l_si], ud = p->u_slice_deg[us+i];
                for (unsigned q = 0; q < 4; ++q) {
                    size_t row = p->inner_to_orig[begin + 4*i + q];
                    size_t rev = cells - 1 - row;
                    lb[q] = a->lower.row_ptr[row];
                    ub[q] = a->upper.row_ptr[rev];
                    ln[q] = a->lower.row_ptr[row+1] - lb[q];
                    un[q] = a->upper.row_ptr[rev+1] - ub[q];
                }
#if CFD_P9_C2
                uint32_t base[4];
                int regular = ld == 3 && ud == 3 && p9_regular(a, lb, ub, ln, un, base);
                p->prep.regular += regular;
#endif
#if CFD_P9_C2 > 0
                if (regular) {
                    memcpy(runs.l, base, sizeof(base));
                    runs.l += 4;
                    for (unsigned e = 0; e < 3; ++e)
                        for (unsigned q = 0; q < 4; ++q) {
                            p->l_slice_col[l_ep+4*e+q] = p->orig_to_inner[a->lower.columns[lb[q]+e]];
                            p->u_slice_col[ue+4*e+q] = p->orig_to_inner[a->upper.columns[ub[q]+e]];
                        }
                } else {
                    p9_end_run(&runs, i, &p->prep);
                    runs.regular = i + 1;
                    p9_slots(&a->lower, p->orig_to_inner, lb, ln, ld, p->l_slice_col+l_ep, runs.l);
                    p9_slots(&a->upper, p->orig_to_inner, ub, un, ud, p->u_slice_col+ue, runs.u);
                    runs.l += 4*(size_t)ld;
                    runs.u += 4*(size_t)ud;
                }
#else
                p9_slots(&a->lower, p->orig_to_inner, lb, ln, ld,
                         p->l_slice_col + l_ep, l_eslots + l_ep);
                p9_slots(&a->upper, p->orig_to_inner, ub, un, ud,
                         p->u_slice_col + ue, u_eslots + ue);
#endif
                l_ep += 4 * (size_t)ld;
                ue += 4 * (size_t)ud;
            }
#if CFD_P9_C2 > 0
            p9_end_run(&runs, n_sl, &p->prep);
            if (runs.plain < n_sl)
                runs.heads[runs.plain] = (uint32_t)(n_sl - runs.plain);
#endif
        } else
#endif
        for (size_t s = 0; s < n_sl; ++s) {
            const uint32_t c0 = (uint32_t)(begin + 4 * s);
            uint32_t rbeg[4], rlen[4], dmax = 0;
            for (size_t q = 0; q < 4; ++q) {
                uint32_t orig = p->inner_to_orig[c0 + q];
                rbeg[q] = a->lower.row_ptr[orig];
                rlen[q] = a->lower.row_ptr[orig + 1] - rbeg[q];
                if (rlen[q] > dmax) dmax = rlen[q];
            }
            l_scell[l_si] = c0;
            p->l_slice_deg[l_si] = dmax;
            ++l_si;
            for (uint32_t e = 0; e < dmax; ++e) {
                for (size_t q = 0; q < 4; ++q) {
                    if (e < rlen[q]) {
                        uint32_t ep = rbeg[q] + e;
                        p->l_slice_col[l_ep] = p->orig_to_inner[a->lower.columns[ep]];
                        l_eslots[l_ep] = (a->lower.slots ? a->lower.slots[ep] : ep);
                    } else {
                        p->l_slice_col[l_ep] = 0;
                        l_eslots[l_ep] = -1;
                    }
                    ++l_ep;
                }
            }
        }
        for (size_t c = begin + 4 * n_sl; c < end; ++c) {
            uint32_t orig = p->inner_to_orig[c];
            for (uint32_t ep = a->lower.row_ptr[orig]; ep < a->lower.row_ptr[orig + 1]; ++ep) {
                p->l_tail_col[l_tep] = p->orig_to_inner[a->lower.columns[ep]];
                size_t slot = a->lower.slots ? (size_t)a->lower.slots[ep] : (size_t)ep;
#if CFD_SME_P34_FP32
#ifdef CFD_BSR_WARM_PREPARE
                if (reusable)
                    p->warm.tails[l_tep] = (SmeTailSource){(uint32_t)c, (uint32_t)slot};
#endif
#if CFD_P9_D
                if (!batched)
#endif
                    pack_tail_block(p->l_tail_blk, l_tep,
                                (p->once == 3 || (p->once && CFD_P10 && CFD_P10 != 2)) ? NULL : p->dinv + B*c,
                                a->lower.blocks + B*slot, p->fp32);
#else
                matmul_dinv_rowmajor_to_colmajor(
                    (double *)p->l_tail_blk + B * l_tep, p->dinv + B * c, a->lower.blocks + B * slot);
#endif
                ++l_tep;
            }
            ++l_ti;
            p->l_tail_row[l_ti] = (uint32_t)l_tep;
        }
    }

    /* Backward U slices (levels levels-1..0, FORWARD within each level!) */
    size_t u_si = 0, u_ep = 0, u_ti = 0, u_tep = 0;
    p->u_tail_row[0] = 0;
    for (size_t lvl = a->levels; lvl-- > 0;) {
        const size_t begin = a->level_ptr[lvl];
        const size_t end = a->level_ptr[lvl + 1];
        const size_t len = end - begin;
        const size_t n_sl = len / 4;
#if P6_CASCADED
        if (!joint) {
            p6d_us[lvl] = (uint32_t)u_si;
            p6d_ue[lvl] = (uint32_t)u_ep;
        }
#endif
        for (size_t s = 0; !joint && s < n_sl; ++s) {
            const uint32_t c0 = (uint32_t)(begin + 4 * s);
            uint32_t rbeg[4], rlen[4], dmax = 0;
            for (size_t q = 0; q < 4; ++q) {
                uint32_t orig = p->inner_to_orig[c0 + q];
                size_t u_pr = cells - 1 - orig;
                rbeg[q] = a->upper.row_ptr[u_pr];
                rlen[q] = a->upper.row_ptr[u_pr + 1] - rbeg[q];
                if (rlen[q] > dmax) dmax = rlen[q];
            }
            u_scell[u_si] = c0;
            p->u_slice_deg[u_si] = dmax;
            ++u_si;
            for (uint32_t e = 0; e < dmax; ++e) {
                for (size_t q = 0; q < 4; ++q) {
                    if (e < rlen[q]) {
                        uint32_t ep = rbeg[q] + e;
                        p->u_slice_col[u_ep] = p->orig_to_inner[a->upper.columns[ep]];
                        u_eslots[u_ep] = (a->upper.slots ? a->upper.slots[ep] : ep);
                    } else {
                        p->u_slice_col[u_ep] = 0;
                        u_eslots[u_ep] = -1;
                    }
                    ++u_ep;
                }
            }
        }
        for (size_t c = begin + 4 * n_sl; c < end; ++c) {
            uint32_t orig = p->inner_to_orig[c];
            size_t u_pr = cells - 1 - orig;
            for (uint32_t ep = a->upper.row_ptr[u_pr]; ep < a->upper.row_ptr[u_pr + 1]; ++ep) {
                p->u_tail_col[u_tep] = p->orig_to_inner[a->upper.columns[ep]];
                size_t slot = a->upper.slots ? (size_t)a->upper.slots[ep] : (size_t)ep;
#if CFD_SME_P34_FP32
#ifdef CFD_BSR_WARM_PREPARE
                if (reusable)
                    p->warm.tails[l_tail_edges + u_tep] = (SmeTailSource){(uint32_t)c, (uint32_t)slot};
#endif
#if CFD_P9_D
                if (!batched)
#endif
                    pack_tail_block(p->u_tail_blk, u_tep,
                                (p->once == 3 || (p->once && CFD_P10 == 2)) ? NULL : p->dinv + B*c,
                                a->upper.blocks + B*slot, p->fp32);
#else
                matmul_dinv_rowmajor_to_colmajor(
                    (double *)p->u_tail_blk + B * u_tep, p->dinv + B * c, a->upper.blocks + B * slot);
#endif
                ++u_tep;
            }
            ++u_ti;
            p->u_tail_row[u_ti] = (uint32_t)u_tep;
        }
    }

#if CFD_P10D
    if (joint) {
        uint32_t *p10d_lvl_kbase = p6d_ue + a->levels;
        uint32_t *p10d_p_runs = p10d_lvl_kbase + a->levels;
        size_t pr_i = 0, lr_i = 0, ur_i = 0;
        uint32_t kept_cur = 0;
        for (size_t lvl = 0; lvl < a->levels; ++lvl) {
            const size_t n_sl = p6d_ns[lvl];
            p10d_lvl_kbase[lvl] = kept_cur;
            if (!n_sl)
                continue;
            const uint8_t *lf = p10d_flags + p6d_ls[lvl];
            for (size_t s = 0; s < n_sl;) {
                uint8_t mode = lf[s];
                size_t j = s + 1;
                while (j < n_sl && lf[j] == mode)
                    ++j;
                uint32_t emit_mode = CFD_P10D_DETECT ? 0u : (uint32_t)mode;
                p10d_p_runs[pr_i++] = (emit_mode << 30) | (uint32_t)(j - s);
                s = j;
            }
            uint32_t k = kept_cur;
            for (size_t s = 0; s < n_sl;) {
                uint8_t bit = lf[s] & 1;
                uint32_t run_k0 = k;
                size_t j = s;
                while (j < n_sl && (lf[j] & 1) == bit) {
                    if (lf[j] && !CFD_P10D_DETECT)
                        ++k;
                    ++j;
                }
                uint32_t flag = (bit && !CFD_P10D_DETECT) ? 0x80000000u : 0u;
                p->p10d_l_runs[lr_i++] = (P10dRun){flag | (uint32_t)(j - s), run_k0};
                s = j;
            }
            kept_cur = k;
        }
        for (size_t lvl = a->levels; lvl-- > 0;) {
            const size_t n_sl = p6d_ns[lvl];
            if (!n_sl)
                continue;
            const uint8_t *lf = p10d_flags + p6d_ls[lvl];
            uint32_t k = p10d_lvl_kbase[lvl];
            for (size_t s = 0; s < n_sl;) {
                uint8_t bit = lf[s] & 2;
                uint32_t run_k0 = k;
                size_t j = s;
                while (j < n_sl && (lf[j] & 2) == bit) {
                    if (lf[j] && !CFD_P10D_DETECT)
                        ++k;
                    ++j;
                }
                uint32_t flag = (bit && !CFD_P10D_DETECT) ? 0x80000000u : 0u;
                p->p10d_u_runs[ur_i++] = (P10dRun){flag | (uint32_t)(j - s), run_k0};
                s = j;
            }
        }
        l_scell = p10d_p_runs;
    }
    free(p10d_flags);
    p10d_flags = NULL;
#endif
#if CFD_SME_P34_FP32
    p->prep.index = read_cntvct() - stage_start;
    stage_start += p->prep.index;
#endif
#if P6_CASCADED
    SmeP6LuLevelsArgs lv = {
        .levels = a->levels,
        .lvl_n_slices = p6d_ns,
        .lvl_l_slice = p6d_ls,
        .lvl_u_slice = p6d_us,
        .lvl_l_edge = p6d_le,
        .lvl_u_edge = p6d_ue,
        .l_scell = l_scell,
        .l_deg = p->l_slice_deg,
        .u_deg = p->u_slice_deg,
        .dinv = p->dinv,
        .l_src_blk = a->lower.blocks,
        .u_src_blk = a->upper.blocks,
        .l_slots = l_eslots,
        .u_slots = u_eslots,
        .l_dst_blk = p->l_slice_blk,
        .u_dst_blk = p->u_slice_blk,
    };
    int p6_slices_finite;
#if CFD_SME_P8 == 2 || CFD_SME_P8 >= P8_DIRECT_B
    if (p->once == 2 || p->once >= P8_DIRECT_B) {
        SmeP34SolveArgs args;
        fill_solve_args(&args, p, a);
        args.rhs = once_rhs; /* unpermuted, 40 bytes/cell */
        if (p->once == P8_DIRECT_G) {
            // The transform advances in ascending order, so g fits in
            // the consumed inverse prefix. Its 40N bytes precede u at 64N.
            args.g = p->dinv;
#if CFD_P9_D
            uint16_t *flags = (uint16_t *)(CFD_P9_D == 2 ?
                (unsigned char *)p->v_neg_z + window_bytes :
                (unsigned char *)p6d_lvl_meta + meta_bytes - flag_bytes);
            p->prep.inverse = 0;
            int result = p9_batches(a, p, report, &lv, &args, total_tail_cells,
                                    p6d_ue + a->levels, flags);
            if (!result) {
                free(p6d_lvl_meta);
                free(heap_slots);
                return 0;
            }
            // Charge only the time spent producing the windows to inverse.
            // Batch planning, tail materialization and mode changes stay timed.
            stage_start += p->prep.inverse;
            p6_slices_finite = result == 1;
#else
#if CFD_P10D && CFD_P10_TRACE
            p->p10d_trace_dinv = malloc(cells * B * sizeof(double));
            if (!p->p10d_trace_dinv) {
                free(p6d_lvl_meta);
                free(heap_slots);
                return 0;
            }
            memcpy(p->p10d_trace_dinv, p->dinv, cells * B * sizeof(double));
#endif
            p6_slices_finite = sme_p8_transform_g(&lv, &args, p->inner_to_orig);
#endif
        } else if (p->once == P8_DIRECT_B) {
            args.g = once_g;
            p6_slices_finite = sme_p8_transform_direct(&lv, &args, p->inner_to_orig);
        } else {
            p6_slices_finite = sme_p8_transform_forward(&lv, &args, p->inner_to_orig);
        }
    } else
#elif CFD_SME_P8 == 3
    if (p->once == 3) {
        p6_slices_finite = sme_p8_pack_raw(l_slice_edges, lv.l_src_blk, lv.l_slots, lv.l_dst_blk);
        p6_slices_finite &= sme_p8_pack_raw(u_slice_edges, lv.u_src_blk, lv.u_slots, lv.u_dst_blk);
    } else
#endif
        p6_slices_finite = prepare_slices(&lv, total_slices, u_scell, fp32);
#ifdef CFD_BSR_WARM_PREPARE
    if (reusable) {
        p->warm.slices = lv;
        p->warm.n_slices = total_slices;
        p->warm.upper_slice_cell = u_scell;
    } else
#endif
    free(p6d_lvl_meta);
#else
    SmeP34Sell4BuildArgs b_l = {
        .n_slices = l_si, .slice_cell = l_scell, .slice_deg = p->l_slice_deg,
        .dinv = p->dinv, .src_blk = a->lower.blocks,
        .edge_slots = l_eslots, .dst_blk = p->l_slice_blk,
#if CFD_SME_P34_FP32
        .fp32 = p->fp32
#endif
    };
#if CFD_SME_P6
    int p6_slices_finite = 1;
    if (fp32) {
        p6_slices_finite = sme_p6_build_sell4_fused_val(&b_l);
    } else
#endif
    sme_p34_build_sell4_tri(&b_l);

    SmeP34Sell4BuildArgs b_u = {
        .n_slices = u_si, .slice_cell = u_scell, .slice_deg = p->u_slice_deg,
        .dinv = p->dinv, .src_blk = a->upper.blocks,
        .edge_slots = u_eslots, .dst_blk = p->u_slice_blk,
#if CFD_SME_P34_FP32
        .fp32 = p->fp32
#endif
    };
#if CFD_SME_P6
    if (fp32) {
        p6_slices_finite &= sme_p6_build_sell4_fused_val(&b_u);
    } else
#endif
    sme_p34_build_sell4_tri(&b_u);
#endif

#if CFD_SME_P35_PREP_SCRATCH
    free(heap_slots);
    p->orig_to_inner = NULL;
#else
    free(l_scell); free(u_scell); free(l_eslots); free(u_eslots);
#endif
#endif
#if CFD_SME_P34_FP32
    p->prep.transform = read_cntvct() - stage_start;
    stage_start += p->prep.transform;
#if CFD_SME_P6
    int valid = !fp32 || (p6_slices_finite
              && sve_p34_fp32_finite(p->l_tail_blk, l_tail_edges*B)
              && sve_p34_fp32_finite(p->u_tail_blk, u_tail_edges*B));
#else
    int valid = !fp32 || (sve_p34_fp32_finite(p->l_slice_blk, 4*l_slice_edges*B)
              && sve_p34_fp32_finite(p->u_slice_blk, 4*u_slice_edges*B)
              && sve_p34_fp32_finite(p->l_tail_blk, l_tail_edges*B)
              && sve_p34_fp32_finite(p->u_tail_blk, u_tail_edges*B));
#endif
    p->prep.validate = read_cntvct() - stage_start;
    if (!valid)
        return 2;
#endif
#endif
    return 1;
}

static int
prepare(const CfdBsr *a, CfdBsrArm **context, CfdBsrFactorReport *report,
        int reusable, const double *once_rhs, double *once_g)
{
    int status = prepare_p34(a, context, report, CFD_SME_P34_FP32, reusable, once_rhs, once_g);
#if CFD_SME_P34_FP32
    if (status == 2) {
        SmePrepareStats first = (*context)->prep;
        cfd_bsr_arm_free(*context);
        *context = NULL;
        status = prepare_p34(a, context, report, 0, reusable, NULL, NULL);
        if (status == 1) {
            CfdBsrArm *p = *context;
            p->precision_retries = 1;
            p->prep.plan += first.plan;
            p->prep.arena += first.arena;
            p->prep.inverse += first.inverse;
            p->prep.index += first.index;
            p->prep.transform += first.transform;
            p->prep.validate += first.validate;
            prepare_peak(&p->prep, first.peak_bytes);
        }
    }
#endif
    return status == 1;
}

int
cfd_bsr_arm_prepare(const CfdBsr *a, CfdBsrArm **context, CfdBsrFactorReport *report)
{
    return prepare(a, context, report, 0, NULL, NULL);
}

#ifdef CFD_BSR_WARM_PREPARE
int
cfd_bsr_arm_prepare_reusable(const CfdBsr *a, CfdBsrArm **context,
                            CfdBsrFactorReport *report)
{
    return prepare(a, context, report, 1, NULL, NULL);
}

int
cfd_bsr_arm_reprepare(const CfdBsr *a, CfdBsrArm **context, CfdBsrFactorReport *report)
{
    *report = cfd_bsr_factor_report();
    CfdBsrArm *p = *context;
    if (!p)
        return 0;
    const uint64_t start = read_cntvct();
    if (!topology_matches(p->warm.topology, a))
        return 0;
    const uint64_t inverse = read_cntvct();
    if (!prepare_inverse(a, p, report))
        return 0;
    const uint64_t transform = read_cntvct();
    SmeP6LuLevelsArgs *slices = &p->warm.slices;
    slices->l_src_blk = a->lower.blocks;
    slices->u_src_blk = a->upper.blocks;
    int finite = prepare_slices(slices, p->warm.n_slices, p->warm.upper_slice_cell, p->fp32);
    for (size_t i = 0; i < p->warm.lower_tail_edges; ++i) {
        const SmeTailSource src = p->warm.tails[i];
        finite &= pack_tail_block(p->l_tail_blk, i, p->dinv + B * (size_t)src.cell,
                                  a->lower.blocks + B * (size_t)src.slot, p->fp32);
    }
    for (size_t i = 0; i < p->warm.upper_tail_edges; ++i) {
        const SmeTailSource src = p->warm.tails[p->warm.lower_tail_edges + i];
        finite &= pack_tail_block(p->u_tail_blk, i, p->dinv + B * (size_t)src.cell,
                                  a->upper.blocks + B * (size_t)src.slot, p->fp32);
    }
    p->raw = (CfdBsrRawView){0};
    p->prep.plan = inverse - start; /* Topology check. */
    p->prep.arena = p->prep.index = p->prep.validate = 0;
    p->prep.inverse = transform - inverse;
    p->prep.transform = read_cntvct() - transform;
    if (p->fp32 && !finite) {
        /* The retained FP32 arena cannot hold a wider stream. Replace it
         * once and keep the FP64 layout on subsequent time steps. */
        const SmePrepareStats first = p->prep;
        cfd_bsr_arm_free(p);
        *context = NULL;
        if (prepare_p34(a, context, report, 0, 1, NULL, NULL) != 1)
            return 0;
        p = *context;
        p->precision_retries = 1;
        p->prep.plan += first.plan;
        p->prep.inverse += first.inverse;
        p->prep.transform += first.transform;
        prepare_peak(&p->prep, first.peak_bytes);
    }
    return 1;
}

void
cfd_bsr_arm_p34_set_raw_view(CfdBsrArm *p, CfdBsrRawView raw)
{
    p->raw = raw;
}
#endif

#if CFD_SME_P34_FAST_EXACT
int
cfd_bsr_arm_p34_prepare_verified(const CfdBsr *a, const CfdBsr *split,
                                 CfdBsrRawView raw, CfdBsrArm **context, CfdBsrFactorReport *report)
{
#if CFD_SME_P34_FAST_PACK
    (void)a;
    int ok = cfd_bsr_arm_prepare(split, context, report);
#else
    (void)split;
    int ok = cfd_bsr_arm_prepare(a, context, report);
#endif
    if (ok)
        (*context)->raw = raw;
    return ok;
}
#endif

#if CFD_SME_P34_FP32
double
cfd_bsr_arm_p34_sweep_tolerance(const CfdBsrArm *p)
{
    return p->fp32 ? 1e-6 : 1e-12;
}
#endif

void
cfd_bsr_arm_apply(const void *context, const CfdBsr *a, const CfdBsrWork *work,
                  const double *rhs, double *dq)
{
    const CfdBsrArm *p = context;
    pack_vec64(p->v_rhs, rhs, a->cells, p->inner_to_orig);
    SmeP34SolveArgs args;
    fill_solve_args(&args, p, a);
#if CFD_SME_P34_FP32
    if (p->fp32)
        sme_p34_apply_streaming_fp32(&args);
    else
#endif
        sme_p34_apply_streaming(&args);
    unpack_vec64(work->forward, p->v_y, a->cells, p->inner_to_orig);
    unpack_vec64(dq, p->v_dq, a->cells, p->inner_to_orig);
}

void
cfd_sme_residual(const void *context, const CfdBsr *a, const double *rhs,
                 const double *x, double *r)
{
    CfdBsrArm *p = (CfdBsrArm *)context;
    double norm[2];
#if CFD_SME_P34_FAST_EXACT
    const CfdBsrRawView *raw = &p->raw;
    if (raw->row) {
        // Krylov/sweep temporaries are dead at an exact residual boundary.
        // Reuse v_y to present the exact kernel with raw-order x.
        for (size_t i = 0; i < a->cells; ++i)
            memcpy(p->v_y + raw->logical_to_raw[i]*N, x + i*N, N*sizeof(*x));
        sve_p34_exact_residual_raw(a->cells, raw->row, raw->column, raw->blocks,
                                    raw->raw_to_logical, rhs, p->v_y, r, norm);
        p->last_absmax = norm[0];
        p->last_sumsq = norm[1];
        return;
    }
#endif
    SmeP34ExactResArgs ra = {
        .cells = a->cells,
        .d_raw = a->diagonal, .d_slots = a->diagonal_slots,
        .l_row = a->lower.row_ptr, .l_col = a->lower.columns,
        .l_raw = a->lower.blocks, .l_slots = a->lower.slots,
        .u_row = a->upper.row_ptr, .u_col = a->upper.columns,
        .u_raw = a->upper.blocks, .u_slots = a->upper.slots,
        .rhs = rhs, .x = x, .r_out = r, .norm_out = norm
    };
    sve_p34_exact_residual(&ra);
    p->last_absmax = norm[0];
    p->last_sumsq = norm[1];
}

double
cfd_bsr_arm_last_residual_norm(const void *context, const double *r, size_t size)
{
    const CfdBsrArm *p = context;
    const double scale = p->last_absmax;
    if (!isfinite(scale) || scale == 0.0)
        return scale;
    if (scale >= 1e-140 && scale <= 1e140)
        return sqrt(p->last_sumsq);
    return cfd_bsr_arm_l2_norm(r, size);
}

#if CFD_P10_TRACE
#include "test_p10_trace.inc"
#endif

CfdBsrStatus
cfd_bsr_arm_p34_solve(const CfdBsrArm *context, const CfdBsr *a,
                      const CfdBsrWork *work, const double *rhs, double *x,
                      double tolerance, size_t max_sweeps, CfdBsrSolveReport *report)
{
    CfdBsrArm *p = (CfdBsrArm *)context;
    const size_t cells = a->cells;
    const size_t values = N * cells;
    const int fixed_mode = !(tolerance > 0.0);
    *report = (CfdBsrSolveReport){0};
    double rhs_norm = 1.0;
    if (!fixed_mode) {
        rhs_norm = cfd_bsr_arm_l2_norm(rhs, values);
        if (!isfinite(rhs_norm)) {
            memset(x, 0, values * sizeof(*x));
            return CFD_BSR_NONFINITE;
        }
        if (rhs_norm == 0.0) {
            memset(x, 0, values * sizeof(*x));
            memset(work->residual, 0, values * sizeof(*work->residual));
            return CFD_BSR_CONVERGED;
        }
        report->relative_residual = 1.0;
    }

    const double tick_ns = cntvct_tick_ns();
    const unsigned fixed_flags = fixed_mode && max_sweeps == 3 ? CFD_SME_P7_FLAGS : 0;
    if (!(fixed_flags & P7_INIT_X))
        memset(p->v_x, 0, cells * P34_STRIDE);
    const int forward_ready = p->once == 2 || p->once == P8_DIRECT_B ||
                              (CFD_P10 == 6 && p->once == P8_DIRECT_G);
    if (!forward_ready && p->once != P8_DIRECT_G)
        pack_vec64(p->v_rhs, rhs, cells, p->inner_to_orig);

    SmeP34SolveArgs args;
    fill_solve_args(&args, p, a);
    args.max_sweeps = max_sweeps;
    args.fixed_flags = fixed_flags | (forward_ready ? 1u << P8_FORWARD_READY_BIT : 0);
    if (p->once >= P8_DIRECT_A) {
        args.fixed_flags |= 1u << P8_DIRECT_BIT;
        if (CFD_P10 >= 5) {
            args.rhs = rhs;
            args.rhs_order = p->inner_to_orig;
        } else
            args.g = p->once == P8_DIRECT_G ? p->dinv : x;
        if (p->once == P8_DIRECT_G)
            args.fixed_flags |= 1u << P8_G_READY_BIT;
    }
    if (p->once == 3)
        args.fixed_flags |= 1u << P8_LATE_BIT;
    args.start_sweep = 0;
    args.use_fused = 0;
    args.rhs_norm = rhs_norm;
    args.tolerance = fixed_mode ? -1.0 : tolerance;
    if (fixed_mode)
        args.dnorm = NULL;

    if (fixed_mode) {
#if CFD_P12
#if CFD_P12_CD
#if CFD_P12_LOAD
        if (p->early_neighbors)
            args.fixed_flags |= 1u << P12_EARLY_NEIGHBORS_BIT;
#endif
#if CFD_P13
        args.fixed_flags |= p->p13_flags;
#endif
        args.l_hints = p->l_hints;
        args.u_hints = p->u_hints;
#endif
        if (p->publish_final
#if CFD_P17_SPLIT
            && !(args.fixed_flags & (1u << P17_ACTIVE_BIT))
#endif
        ) {
            args.output_order = p->inner_to_orig;
            args.output = x;
        }
#endif
#if CFD_SME_P34_FP32
#if CFD_P10_TRACE
        if (p->once && !(args.trace = calloc(6*16*cells, sizeof(double))))
            return CFD_BSR_NONFINITE;
#endif
        uint64_t ret = p->fp32 ? sme_p34_solve_streaming_fp32(&args)
                              : sme_p34_solve_streaming(&args);
#else
        uint64_t ret = sme_p34_solve_streaming(&args);
#endif
#if CFD_P10_TRACE
        if (args.trace) {
            int ok = p10_trace_check(p, a, rhs, &args);
            free(args.trace);
            if (!ok)
                return CFD_BSR_NONFINITE;
        }
#endif
#if CFD_P17_DIAG
        if (args.fixed_flags & (1u << P17_ACTIVE_BIT))
            for (unsigned i = 0; i < 6; ++i)
                p->half_ns[i] = (args.half_end[i+1] - args.half_end[i]) * tick_ns;
#endif
#if CFD_P10_DIAG
        if (p->once)
            memcpy(p->half, args.half, sizeof(p->half));
#endif
#if CFD_P17_SPLIT
        uint64_t unpack_start = read_cntvct();
#endif
#if CFD_P12
        if (!args.output)
#endif
            unpack_vec64(x, p->v_x, cells, p->inner_to_orig);
#if CFD_P17_SPLIT
        p->unpack_ns = (read_cntvct() - unpack_start) * tick_ns;
#endif
        report->sweeps = args.out_sweeps;
        report->sweep_ns = (uint64_t)(args.out_ticks * tick_ns);
        return ret == P34_RET_NONFINITE ? CFD_BSR_NONFINITE : CFD_BSR_CONVERGED;
    }

    uint64_t total_res_ticks = 0;
    uint64_t total_norm_ticks = 0;
    int first_recorded = 0;

    for (;;) {
#if CFD_SME_P34_FP32
        uint64_t ret = p->fp32 ? sme_p34_solve_streaming_fp32(&args)
                              : sme_p34_solve_streaming(&args);
#else
        uint64_t ret = sme_p34_solve_streaming(&args);
#endif
        if (ret == P34_RET_NONFINITE) {
            report->sweeps = args.out_sweeps;
            report->sweep_ns = (uint64_t)(args.out_ticks * tick_ns);
            report->residual_ns = (uint64_t)(total_res_ticks * tick_ns);
            report->norm_ns = (uint64_t)(total_norm_ticks * tick_ns);
            return CFD_BSR_NONFINITE;
        }
        if (ret == P34_RET_MAX_ITER && args.out_sweeps == 0) {
            memset(x, 0, values * sizeof(*x));
            memcpy(work->residual, rhs, values * sizeof(*rhs));
            return CFD_BSR_MAX_ITERATIONS;
        }
        if (!first_recorded && args.out_sweeps >= 2 && args.out_first_rel > 0.0) {
            report->first_relative_residual = args.out_first_rel;
            first_recorded = 1;
        }

        /* Exact FP64 original-matrix residual verification (typically called ONCE!) */
        uint64_t t0 = read_cntvct();
        unpack_vec64(x, p->v_x, cells, p->inner_to_orig);
        cfd_sme_residual(p, a, rhs, x, work->residual);
        uint64_t t1 = read_cntvct();
        double exact_norm = cfd_bsr_arm_last_residual_norm(p, work->residual, values);
        double exact_rel = exact_norm / rhs_norm;
        uint64_t t2 = read_cntvct();
        total_res_ticks += t1 - t0;
        total_norm_ticks += t2 - t1;

        if (!first_recorded && args.out_sweeps == 1) {
            report->first_relative_residual = exact_rel;
            first_recorded = 1;
        }
        report->sweeps = args.out_sweeps;
        report->relative_residual = exact_rel;
        report->sweep_ns = (uint64_t)(args.out_ticks * tick_ns);
        report->residual_ns = (uint64_t)(total_res_ticks * tick_ns);
        report->norm_ns = (uint64_t)(total_norm_ticks * tick_ns);

        if (!isfinite(exact_rel))
            return CFD_BSR_NONFINITE;
        if (exact_rel <= tolerance)
            return CFD_BSR_CONVERGED;
        if (args.out_sweeps >= max_sweeps)
            return CFD_BSR_MAX_ITERATIONS;

        /* Continue from exact FP64 residual (iterative refinement / early-predict fallback) */
        pack_vec64(p->v_rhs, work->residual, cells, p->inner_to_orig);
        args.start_sweep = args.out_sweeps;
        args.use_fused = 0;
    }
}

#ifdef CFD_SME_P8
#if CFD_P10_PACK
int
cfd_p10_pack_only(const CfdBsr *a, const double *rhs, double *scratch)
{
    CfdBsrArm *p = NULL;
    CfdBsrFactorReport factor;
    const uint64_t start = read_cntvct();
    int ok = prepare(a, &p, &factor, 0, rhs, scratch) && p->once;
    const uint64_t end = read_cntvct();
    if (ok) {
        cfd_bsr_arm_report(p);
        printf("BSR_PACK_ONLY prepare_ns=%llu fallback_blocks=%zu\n",
               (unsigned long long)((end-start)*cntvct_tick_ns()), factor.fallback_blocks);
    }
    cfd_bsr_arm_free(p);
    return ok;
}
#endif

CfdBsrStatus
cfd_bsr_arm_k3_once(const CfdBsr *a, const double *rhs, double *x,
                    CfdBsrFactorReport *factor, CfdBsrSolveReport *solve,
                    CfdBsrK3Timing *timing, int verbose)
{
    CfdBsrArm *p = NULL;
#if CFD_P10_PACK
    // A raw side is incompatible with the C1 solve.
    return CFD_BSR_NONFINITE;
#endif
    *timing = (CfdBsrK3Timing){0};
    *solve = (CfdBsrSolveReport){0};
    if (!a || !a->cells || !rhs || !x)
        return CFD_BSR_NONFINITE;
    const uint64_t start = read_cntvct();
    if (!prepare(a, &p, factor, 0, rhs, x)) {
        cfd_bsr_arm_free(p);
        return CFD_BSR_NONFINITE;
    }
#if CFD_P10_R32
    // Diagnostic only. U was formed in FP64. Consume the inverse in
    // ascending order, packing into its dead prefix without aliasing.
    if (p->once) {
        for (size_t j = 0; j < B * a->cells; ++j) {
            double v = p->dinv[j];
            if (!isfinite(v) || fabs(v) > FLT_MAX || (v != 0 && fabs(v) < FLT_MIN)) {
                cfd_bsr_arm_free(p);
                return CFD_BSR_NONFINITE;
            }
            float f = (float)v;
            memcpy((char *)p->dinv + j * sizeof(float), &f, sizeof(f));
        }
    }
#endif
    const uint64_t mid = read_cntvct();

    CfdBsrStatus status = cfd_bsr_arm_p34_solve(p, a, NULL, rhs, x, -1.0, 3, solve);
    const uint64_t end = read_cntvct();
    const double sec = cntvct_tick_ns() * 1e-9;
    *timing = (CfdBsrK3Timing){(mid-start)*sec, (end-mid)*sec, (end-start)*sec,
                              p->precision_retries};
#if CFD_P10_DIAG
    if (verbose && p->once) {
        // C completes F1 within Prepare. Include validation and startup
        // through the same common entry to B1 in every T1 measurement.
        const double ns = sec * 1e9;
        uint64_t a0 = read_cntvct(), a1 = read_cntvct();
        printf("BSR_P10_NS empty=%.0f t1=%.0f f1=%.0f b1=%.0f f2=%.0f b2=%.0f f3=%.0f b3=%.0f exit=%.0f\n",
               (a1-a0)*ns, (p->half[0]-start)*ns, (p->half[0]-mid)*ns,
               (p->half[1]-p->half[0])*ns, (p->half[2]-p->half[1])*ns,
               (p->half[3]-p->half[2])*ns, (p->half[4]-p->half[3])*ns,
               (p->half[5]-p->half[4])*ns, (end-p->half[5])*ns);
    }
#endif
    if (verbose)
        cfd_bsr_arm_report(p);
    cfd_bsr_arm_free(p);
    return status;
}
#include "cfd_bsr_sme_p11_pool.inc"
#endif

void
cfd_bsr_arm_report(const CfdBsrArm *p)
{
    const char *mode_name =
#ifdef CFD_SME_P8
        p->once == P8_DIRECT_A ? "sell4-direct-k3" :
        p->once == P8_DIRECT_B ? "sell4-transform-direct-k3" :
        p->once == P8_DIRECT_G && CFD_P10 == 6 ? "sell4-delay-l-fused-k3" :
        p->once == P8_DIRECT_G && CFD_P10 == 5 ? "sell4-delay-l-k3" :
        p->once == P8_DIRECT_G && CFD_P10D && CFD_P10D_DETECT ? "sell4-p10d-detect-k3" :
        p->once == P8_DIRECT_G && CFD_P10D ? "sell4-p10d-k3" :
        p->once == P8_DIRECT_G ? "sell4-prepared-g-k3" :
        p->once == 2 ? "sell4-transform-forward-k3" :
        p->once == 3 ? "sell4-late-inverse-k3" :
        "sell4-pretransform-k3";
#else
        CFD_SME_P34 == P34_MODE_S3 ? "s3-dinv-fused-b2" :
        CFD_SME_P34 == P34_MODE_S4 ? "s4-pretransform-fused-b2" :
                                     "s5-sell4-pretransform-fused-b2";
#endif
    printf("BSR_LAYOUT backend=%s mode=%s fp64_lanes=%zu packed_offdiag_bytes=%zu "
           "vector_stride_bytes=%u fused_forward=1 persistent_streaming=1 offdiag_precision=%s\n",
           CFD_BSR_ARM_BACKEND, mode_name, p->lanes,
           (p->l_padded_blocks + p->u_padded_blocks) * B *
               (p->fp32 ? sizeof(float) : sizeof(double)),
           P34_STRIDE, p->fp32 ? "fp32" : "fp64");
#if CFD_SME_P34_FP32
    const SmePrepareStats *stats = &p->prep;
#if CFD_P9_C2
    printf("BSR_P9 regular=%zu compressed=%zu runs=%zu\n",
           stats->regular, stats->compressed, stats->runs);
#elif CFD_P9_D
    printf("BSR_P9 batches=%zu window=%zu carry=%zu\n",
           stats->batches, stats->window, stats->carry);
#endif
#if CFD_P10D
    if (p->once == P8_DIRECT_G)
        printf("BSR_P10D thresh=%u sides=%u min_run=%u detect=%u "
               "l_slices=%zu u_slices=%zu kept_slices=%zu "
               "l_blocks=%zu u_blocks=%zu l_runs=%zu u_runs=%zu p_runs=%zu "
               "kept_dinv_bytes=%zu runs_bytes=%zu\n",
               (unsigned)CFD_P10D_THRESH, (unsigned)CFD_P10D_SIDES,
               (unsigned)CFD_P10D_MIN_RUN, (unsigned)CFD_P10D_DETECT,
               stats->p10d_l_slices, stats->p10d_u_slices, stats->p10d_kept_slices,
               stats->p10d_l_blocks, stats->p10d_u_blocks,
               stats->p10d_l_runs, stats->p10d_u_runs, stats->p10d_p_runs,
               stats->p10d_kept_dinv_bytes, stats->p10d_runs_bytes);
#endif
    printf("BSR_PREPARE_MEMORY arena_bytes=%zu offdiag_allocated_bytes=%zu "
           "inverse_bytes=%zu diagonal_norm_bytes=%zu vector_bytes=%zu "
           "pack_scratch_bytes=%zu pack_reused_bytes=%zu solver_peak_requested_bytes=%zu "
           "precision_retries=%u\n",
           p->arena_bytes, stats->offdiag_allocated_bytes,
#if CFD_P9_D == 2
           stats->inverse_capacity ? stats->inverse_capacity :
#endif
           p->dinv ? p->cells * B * sizeof(double) : 0, p->dnorm ? p->cells * sizeof(double) : 0,
           p->vector_bytes, stats->pack_scratch_bytes, stats->pack_reused_bytes,
           stats->peak_bytes, p->precision_retries);
#ifdef CFD_BSR_WARM_PREPARE
    if (p->warm.topology)
        printf("BSR_WARM_MEMORY symbolic_bytes=%zu\n", p->warm.symbolic_bytes);
#endif
    const double ns = cntvct_tick_ns();
    printf("BSR_PREPARE_NS plan=%llu arena=%llu inverse=%llu index=%llu transform=%llu "
           "validate=%llu\n",
           (unsigned long long)(stats->plan * ns), (unsigned long long)(stats->arena * ns),
           (unsigned long long)(stats->inverse * ns), (unsigned long long)(stats->index * ns),
           (unsigned long long)(stats->transform * ns), (unsigned long long)(stats->validate * ns));
#endif
}

void
cfd_bsr_arm_free(CfdBsrArm *p)
{
    if (!p)
        return;
    if (p->arena)
        munmap(p->arena, p->arena_bytes);
#ifdef CFD_BSR_WARM_PREPARE
    free(p->warm.topology);
    free(p->warm.slots);
    free(p->warm.level_meta);
    free(p->warm.tails);
#endif
#if CFD_P10D && CFD_P10_TRACE
    free(p->p10d_trace_dinv);
#endif
    free(p);
}

#if CFD_P20
#include "cfd_bsr_p20.h"
int
p20_inverse(const CfdBsr *a, double *inv, double *scratch, uint32_t *offsets,
            CfdBsrFactorReport *report)
{
    CfdBsrArm p = {.cells = a->cells, .dinv = inv, .v_y = scratch,
                   .d_offsets = offsets, .inverse = sve_p12_stagger};
    *report = cfd_bsr_factor_report();
    return prepare_inverse(a, &p, report);
}
#endif

#define _GNU_SOURCE
#include "cfd_bsr_arm.h"
#include "cfd_bsr_sme_p34.h"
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

/* Struct offset assertions matching cfd_bsr_sme_p34.h */
#define CHECK_OFF(T, f, off) _Static_assert(offsetof(T, f) == (off), #T "." #f)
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
extern void sme_p34_apply_streaming(SmeP34SolveArgs *args);
extern uint64_t sme_p34_solve_streaming(SmeP34SolveArgs *args);
extern void sme_p34_apply_streaming_fp32(SmeP34SolveArgs *args);
extern uint64_t sme_p34_solve_streaming_fp32(SmeP34SolveArgs *args);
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
} SmePrepareStats;
#endif

struct CfdBsrArm {
    size_t lanes, cells, lower_blocks, upper_blocks;
    size_t l_padded_blocks, u_padded_blocks;
    void *arena;
    size_t arena_bytes;
    double *lower, *upper, *dinv, *dnorm;
    /* Pre-allocated 64 B aligned working vectors inside Prepare arena (zero Solve mmap!) */
    double *v_rhs, *v_x, *v_y, *v_dq, *v_neg_z;
    /* S5 SELL-4 structures */
    uint32_t *inner_to_orig, *orig_to_inner;
    uint32_t *l_slice_deg, *l_slice_col, *l_tail_row, *l_tail_col;
    void *l_slice_blk, *l_tail_blk;
    uint32_t *u_slice_deg, *u_slice_col, *u_tail_row, *u_tail_col;
    void *u_slice_blk, *u_tail_blk;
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
static void
pack_tail_block(void *blocks, size_t edge, const double *dinv, const double *src, int fp32)
{
    if (!fp32) {
        matmul_dinv_rowmajor_to_colmajor((double *)blocks + B*edge, dinv, src);
        return;
    }
    double converted[B];
    matmul_dinv_rowmajor_to_colmajor(converted, dinv, src);
    float *out = (float *)blocks + B*edge;
    for (unsigned k = 0; k < B; ++k)
        out[k] = (float)converted[k];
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
    __asm__ volatile("isb\n\tmrs %0, cntvct_el0\n\tisb" : "=r"(v));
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
}

static int
prepare_p34(const CfdBsr *a, CfdBsrArm **context, CfdBsrFactorReport *report, int fp32)
{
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
    const size_t sz_dinv = align_up(cells * B * sizeof(double), 64);
    const size_t sz_dnorm = (CFD_SME_P34 >= P34_MODE_S4) ? align_up(cells * sizeof(double), 64) : 0;
    const size_t sz_vecs = align_up(5 * cells * P34_STRIDE, 64);
#if !CFD_SME_P35_PREP_SCRATCH
    const size_t sz_fb = align_up(cells * sizeof(uint16_t), 64);
#endif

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
    uint32_t *orig_to_inner = malloc(cells * sizeof(uint32_t));
    if (!inner_to_orig || !orig_to_inner) {
        free(inner_to_orig);
        free(orig_to_inner);
        return 0;
    }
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
            for (size_t q = 0; q < 4; ++q) {
                uint32_t orig = inner_to_orig[begin + 4 * s + q];
                uint32_t ld = a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
                size_t u_pr = cells - 1 - orig;
                uint32_t ud = a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
                if (ld > lmax) lmax = ld;
                if (ud > umax) umax = ud;
            }
#if CFD_SME_P34_FAST_PACK
            const size_t ls = total_slices - n_sl + s;
            const size_t us = planned_slices - total_slices + s;
            l_scell[ls] = u_scell[us] = (uint32_t)(begin + 4*s);
            l_sdeg[ls] = lmax;
            u_sdeg[us] = umax;
#endif
            l_slice_edges += lmax;
            u_slice_edges += umax;
        }
        for (size_t q = 0; q < rem; ++q) {
            uint32_t orig = inner_to_orig[begin + 4 * n_sl + q];
            size_t u_pr = cells - 1 - orig;
            l_tail_edges += a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
            u_tail_edges += a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
        }
    }
    p->l_padded_blocks = 4 * l_slice_edges + l_tail_edges;
    p->u_padded_blocks = 4 * u_slice_edges + u_tail_edges;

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

    const size_t arena_maps = CFD_SME_P35_PREP_SCRATCH ? sz_map : 2 * sz_map;
    const size_t total = align_up(
        sz_dinv + sz_dnorm + sz_vecs + arena_maps +
        2 * sz_sdeg + sz_lcol + sz_ucol + sz_lblk + sz_ublk +
        2 * sz_trow + sz_ltcol + sz_utcol + sz_ltblk + sz_utblk, 4096);
#else
    const size_t sz_lower = align_up((p->lower_blocks + 1) * B * sizeof(double), 64);
    const size_t sz_upper = align_up((p->upper_blocks + 1) * B * sizeof(double), 64);
    const size_t total = align_up(sz_lower + sz_upper + sz_dinv + sz_dnorm + sz_vecs, 4096);
    p->l_padded_blocks = p->lower_blocks;
    p->u_padded_blocks = p->upper_blocks;
#endif

#if CFD_SME_P34_FP32
    p->prep.plan = read_cntvct() - stage_start;
    stage_start += p->prep.plan;
    const size_t persistent_bytes = total + sizeof(*p);
    p->prep.offdiag_allocated_bytes = sz_lblk + sz_ublk + sz_ltblk + sz_utblk;
    prepare_peak(&p->prep, persistent_bytes + 2 * cells * sizeof(uint32_t));
#endif
    void *arena = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (arena == MAP_FAILED) {
#if CFD_SME_P34 == P34_MODE_S5
        free(inner_to_orig);
#if !CFD_SME_P34_FAST_PACK
        free(orig_to_inner);
#endif
#endif
        return 0;
    }
#ifdef MADV_HUGEPAGE
    (void)madvise(arena, total, MADV_HUGEPAGE);
#endif
    p->arena = arena;
    p->arena_bytes = total;
    unsigned char *cur = arena;

    p->dinv = (double *)cur;       cur += sz_dinv;
    if (sz_dnorm) {
        p->dnorm = (double *)cur;  cur += sz_dnorm;
    }
    p->v_rhs   = (double *)cur;    cur += cells * P34_STRIDE;
    p->v_x     = (double *)cur;    cur += cells * P34_STRIDE;
    p->v_y     = (double *)cur;    cur += cells * P34_STRIDE;
    p->v_dq    = (double *)cur;    cur += cells * P34_STRIDE;
    p->v_neg_z = (double *)cur;    cur = (unsigned char *)arena + sz_dinv + sz_dnorm + sz_vecs;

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
#else
    p->lower = (double *)cur; cur += sz_lower;
    p->upper = (double *)cur; cur += sz_upper;
#endif

#if CFD_SME_P34_FP32
    p->prep.arena = read_cntvct() - stage_start;
    stage_start += p->prep.arena;
#endif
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
    uint16_t *fb_flags = (uint16_t *)p->v_y;
#else
    uint16_t *fb_flags = calloc(sz_fb / sizeof(uint16_t), sizeof(uint16_t));
#if CFD_SME_P34_FP32
    prepare_peak(&p->prep, persistent_bytes + sz_fb);
#endif
#endif
    if (!fb_flags) {
#if CFD_SME_P34_FAST_PACK
        free(inner_to_orig);
#endif
        return 0;
    }

    const double floor = cfd_pivot_floor(CFD_DEFAULT_PIVOT_EPSILON);
    const size_t full8 = cells & ~(size_t)7;
    const uint32_t *cell_map = p->inner_to_orig; /* NULL for S3/S4 */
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
#if CFD_SME_P34_FAST_PACK
            free(inner_to_orig);
#endif
            return 0;
        }
        invert_from_factor(p->dinv + B * i, &factor, swaps);
    }
#if !CFD_SME_P35_PREP_SCRATCH
    free(fb_flags);
#endif
#if CFD_SME_P34_FP32
    p->prep.inverse = read_cntvct() - stage_start;
    stage_start += p->prep.inverse;
#endif

#if CFD_SME_P34 == P34_MODE_S3
    /* S3: transpose L and U to column-major (no p->diagonal needed!) */
    sme_phase1_transpose(p->lower_blocks, p->lower, a->lower.blocks, a->lower.slots);
    sme_phase1_transpose(p->upper_blocks, p->upper, a->upper.blocks, a->upper.slots);
#elif CFD_SME_P34 == P34_MODE_S4
    /* S4: in-ZA 5x5x5 GEMM pre-transform Lbar = D^{-1}*L, Ubar = D^{-1}*U */
    sme_p34_pretransform_tri(cells, a->lower.row_ptr, p->dinv,
                             a->lower.blocks, a->lower.slots, p->lower, 0);
    sme_p34_pretransform_tri(cells, a->upper.row_ptr, p->dinv,
                             a->upper.blocks, a->upper.slots, p->upper, 1);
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
    const size_t slice_count = total_slices + 1;
    const size_t lower_slot_count = 4 * l_slice_edges + 4;
    const size_t upper_slot_count = 4 * u_slice_edges + 4;
#if CFD_SME_P34_FP32
    const size_t pack_scratch_bytes = (2 * slice_count + lower_slot_count +
                                       upper_slot_count) * sizeof(uint32_t);
    p->prep.pack_scratch_bytes = pack_scratch_bytes;
#endif
#if CFD_SME_P35_PREP_SCRATCH
    // Per-edge slots can outgrow the idle vectors on meshes of high degree.
    uint32_t *heap_slots = NULL;
    uint32_t *slots;
    if (pack_scratch_bytes <= sz_vecs - sz_map) {
        slots = (uint32_t *)((unsigned char *)p->v_rhs + sz_map);
        p->prep.pack_reused_bytes = pack_scratch_bytes;
    } else {
        slots = heap_slots = malloc(pack_scratch_bytes);
        if (!slots)
            return 0;
        prepare_peak(&p->prep, persistent_bytes + pack_scratch_bytes);
    }
    uint32_t *l_scell = slots;
    uint32_t *u_scell = l_scell + slice_count;
    uint32_t *l_eslots = u_scell + slice_count;
    uint32_t *u_eslots = l_eslots + lower_slot_count;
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
    size_t l_si = 0, l_ep = 0, l_ti = 0, l_tep = 0;
    p->l_tail_row[0] = 0;
    for (size_t lvl = 0; lvl < a->levels; ++lvl) {
        const size_t begin = a->level_ptr[lvl];
        const size_t end = a->level_ptr[lvl + 1];
        const size_t len = end - begin;
        const size_t n_sl = len / 4;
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
                pack_tail_block(p->l_tail_blk, l_tep, p->dinv + B*c,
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
        for (size_t s = 0; s < n_sl; ++s) {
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
                pack_tail_block(p->u_tail_blk, u_tep, p->dinv + B*c,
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

#if CFD_SME_P34_FP32
    p->prep.index = read_cntvct() - stage_start;
    stage_start += p->prep.index;
#endif
    SmeP34Sell4BuildArgs b_l = {
        .n_slices = l_si, .slice_cell = l_scell, .slice_deg = p->l_slice_deg,
        .dinv = p->dinv, .src_blk = a->lower.blocks,
        .edge_slots = l_eslots, .dst_blk = p->l_slice_blk,
#if CFD_SME_P34_FP32
        .fp32 = p->fp32
#endif
    };
    sme_p34_build_sell4_tri(&b_l);

    SmeP34Sell4BuildArgs b_u = {
        .n_slices = u_si, .slice_cell = u_scell, .slice_deg = p->u_slice_deg,
        .dinv = p->dinv, .src_blk = a->upper.blocks,
        .edge_slots = u_eslots, .dst_blk = p->u_slice_blk,
#if CFD_SME_P34_FP32
        .fp32 = p->fp32
#endif
    };
    sme_p34_build_sell4_tri(&b_u);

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
    int valid = !fp32 || (sve_p34_fp32_finite(p->l_slice_blk, 4*l_slice_edges*B)
              && sve_p34_fp32_finite(p->u_slice_blk, 4*u_slice_edges*B)
              && sve_p34_fp32_finite(p->l_tail_blk, l_tail_edges*B)
              && sve_p34_fp32_finite(p->u_tail_blk, u_tail_edges*B));
    p->prep.validate = read_cntvct() - stage_start;
    if (!valid)
        return 2;
#endif
#endif
    return 1;
}

int
cfd_bsr_arm_prepare(const CfdBsr *a, CfdBsrArm **context, CfdBsrFactorReport *report)
{
    int status = prepare_p34(a, context, report, CFD_SME_P34_FP32);
#if CFD_SME_P34_FP32
    if (status == 2) {
        SmePrepareStats first = (*context)->prep;
        cfd_bsr_arm_free(*context);
        *context = NULL;
        status = prepare_p34(a, context, report, 0);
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

CfdBsrStatus
cfd_bsr_arm_p34_solve(const CfdBsrArm *context, const CfdBsr *a,
                      const CfdBsrWork *work, const double *rhs, double *x,
                      double tolerance, size_t max_sweeps, CfdBsrSolveReport *report)
{
    CfdBsrArm *p = (CfdBsrArm *)context;
    const size_t cells = a->cells;
    const size_t values = N * cells;
    const double rhs_norm = cfd_bsr_arm_l2_norm(rhs, values);
    *report = (CfdBsrSolveReport){0};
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

    const double tick_ns = cntvct_tick_ns();
    memset(p->v_x, 0, cells * P34_STRIDE);
    pack_vec64(p->v_rhs, rhs, cells, p->inner_to_orig);

    SmeP34SolveArgs args;
    fill_solve_args(&args, p, a);
    args.max_sweeps = max_sweeps;
    args.start_sweep = 0;
    args.use_fused = 0;
    args.rhs_norm = rhs_norm;
    args.tolerance = tolerance;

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

void
cfd_bsr_arm_report(const CfdBsrArm *p)
{
    const char *mode_name =
        CFD_SME_P34 == P34_MODE_S3 ? "s3-dinv-fused-b2" :
        CFD_SME_P34 == P34_MODE_S4 ? "s4-pretransform-fused-b2" :
                                     "s5-sell4-pretransform-fused-b2";
    printf("BSR_LAYOUT backend=%s mode=%s fp64_lanes=%zu packed_offdiag_bytes=%zu "
           "vector_stride_bytes=%u fused_forward=1 persistent_streaming=1 offdiag_precision=%s\n",
           CFD_BSR_ARM_BACKEND, mode_name, p->lanes,
           (p->l_padded_blocks + p->u_padded_blocks) * B *
               (p->fp32 ? sizeof(float) : sizeof(double)),
           P34_STRIDE, p->fp32 ? "fp32" : "fp64");
#if CFD_SME_P34_FP32
    const SmePrepareStats *stats = &p->prep;
    printf("BSR_PREPARE_MEMORY arena_bytes=%zu offdiag_allocated_bytes=%zu "
           "inverse_bytes=%zu diagonal_norm_bytes=%zu vector_bytes=%zu "
           "pack_scratch_bytes=%zu pack_reused_bytes=%zu solver_peak_requested_bytes=%zu "
           "precision_retries=%u\n",
           p->arena_bytes, stats->offdiag_allocated_bytes,
           p->cells * B * sizeof(double), p->cells * sizeof(double),
           5 * p->cells * P34_STRIDE, stats->pack_scratch_bytes, stats->pack_reused_bytes,
           stats->peak_bytes, p->precision_retries);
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
    free(p);
}

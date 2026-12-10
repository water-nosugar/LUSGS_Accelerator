#define _GNU_SOURCE
#include "cfd_bsr_arm.h"
#include "step2_pivot.h"
#if CFD_SME_PHASE2
#include "cfd_bsr_sme_p2.h"
#endif

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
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

enum { N = CFD_BSR_N, B = CFD_BSR_BLOCK };

extern size_t cfd_bsr_sme_lanes(void);
extern size_t sme_bsr_preprocess(size_t cells, const double *d, double *lu_col,
                                 double *reciprocal, double pivot_floor);
extern void bsr_transpose_5x5_batch(size_t count, double *dst,
                                    const double *src_base, const uint32_t *slots);
extern void bsr_copy_and_transpose_5x5_batch(size_t count, double *dst_row,
                                             double *dst_col, const double *src_base,
                                             const uint32_t *slots);
#if CFD_SME_PHASE1
extern void sme_phase1_transpose(size_t count, double *dst, const double *src,
                                 const uint32_t *slots);
extern double sme_phase1_factor8(size_t count, const double *d, const uint32_t *slots,
                                  double *diag, double *packed, double *reciprocal,
                                  uint16_t *fallback, const double *identity, double pivot_floor);
#endif

#if CFD_SME_PHASE1 == 1
#define WAVEFRONT_PASS sme_prep8_wavefront_pass
#elif CFD_SME_PHASE1 == 2
#define WAVEFRONT_PASS sme_dinv_wavefront_pass
#elif CFD_SME_PHASE1 == 3
#define WAVEFRONT_PASS sme_svetrsv_wavefront_pass
#else
#define WAVEFRONT_PASS sme_opt_wavefront_pass
#endif
extern void WAVEFRONT_PASS(size_t levels, const uint32_t *level_ptr,
                                   size_t total_cells,
                                   const uint32_t *row_ptr, const uint32_t *col,
                                   const double *blocks, const double *lu_col,
                                   const double *recip, const double *rhs_or_y,
                                   double *out, const uint16_t *perm, int backward);
extern void sme_a_res_dl(size_t cells, const double *diag_col,
                         const uint32_t *l_row, const uint32_t *l_col,
                         const double *l_blocks, const double *rhs,
                         const double *x, double *r);
extern void sme_a_res_u_norm(size_t cells, const uint32_t *u_row,
                             const uint32_t *u_col, const double *u_blocks,
                             const double *x, double *r,
                             double *out_absmax, double *out_sumsq);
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

struct CfdBsrArm {
    size_t lanes, cells, lower_blocks, upper_blocks;
    void *arena;
    size_t arena_bytes;
    double *diagonal, *lu, *reciprocal, *lower, *upper;
    uint16_t *permutation;
    double last_absmax;
    double last_sumsq;
};

static size_t
align_up(size_t value, size_t align)
{
    return (value + align - 1) & ~(align - 1);
}

#if CFD_SME_PHASE1 != 2
static void
transpose(double dst[B], const double src[B])
{
    for (unsigned i = 0; i < N; ++i)
        for (unsigned j = 0; j < N; ++j)
            dst[j*N+i] = src[i*N+j];
}

static uint16_t
encode_permutation(const uint8_t swaps[N])
{
    unsigned map[N] = {0, 1, 2, 3, 4};
    unsigned encoded = 0;
    int changed = 0;
    for (unsigned k = 0; k < N; ++k) {
        unsigned value = map[k];
        map[k] = map[swaps[k]];
        map[swaps[k]] = value;
        changed |= swaps[k] != k;
        encoded |= map[k] << (3*k);
    }
    return changed ? (uint16_t)encoded : 0;
}

#endif

#if CFD_SME_PHASE1
static int
prepare_diagonal8(const CfdBsr *a, CfdBsrArm *p, CfdBsrFactorReport *report)
{
    static const double identity[B] = {
        1, 0, 0, 0, 0,
        0, 1, 0, 0, 0,
        0, 0, 1, 0, 0,
        0, 0, 0, 1, 0,
        0, 0, 0, 0, 1
    };
    uint16_t *status = p->permutation;
#if CFD_SME_PHASE1 == 2
    status = malloc(a->cells * sizeof(*status));
    if (!status)
        return 0;
#endif
    const size_t batch = a->cells & ~(size_t)7;
    const size_t tail = a->cells - batch;
    report->min_unpivoted_abs = sme_phase1_factor8(batch, a->diagonal, a->diagonal_slots,
                                                   p->diagonal, p->lu, p->reciprocal,
                                                   status, identity,
                                                   cfd_pivot_floor(CFD_DEFAULT_PIVOT_EPSILON));
    if (tail)
        sme_phase1_transpose(tail, p->diagonal + batch*B,
                             a->diagonal_slots ? a->diagonal : a->diagonal + batch*B,
                             a->diagonal_slots ? a->diagonal_slots + batch : NULL);
    int ok = 1;
    for (size_t i = 0; i < a->cells; ++i) {
        if (i < batch && !status[i])
            continue;
        const size_t slot = a->diagonal_slots ? a->diagonal_slots[i] : i;
        CfdBsrFactor factor;
        uint8_t swaps[N];
        if (!cfd_bsr_factor_diagonal(a->diagonal + slot*B, &factor, swaps, i, report)) {
            ok = 0;
            break;
        }
#if CFD_SME_PHASE1 == 2
        // Solve against the columns of I. The existing pivoted solve absorbs
        // the row swaps into the inverse here, outside the timed sweep.
        for (size_t j = 0; j < N; ++j) {
            double *column = p->lu + i*B + j*N;
            memcpy(column, identity + j*N, N*sizeof(*column));
            cfd_bsr_solve_diagonal(&factor, swaps, column);
        }
#else
        transpose(p->lu + i*B, factor.lu);
        memcpy(p->reciprocal + i*N, factor.reciprocal, N*sizeof(*p->reciprocal));
        p->permutation[i] = encode_permutation(swaps);
#endif
    }
#if CFD_SME_PHASE1 == 2
    free(status);
#endif
    return ok;
}
#endif

int
cfd_bsr_arm_prepare(const CfdBsr *a, CfdBsrArm **context, CfdBsrFactorReport *report)
{
    *report = cfd_bsr_factor_report();
    const unsigned long required = HWCAP2_SME | HWCAP2_SME_F64F64;
    if ((getauxval(AT_HWCAP2) & required) != required) {
        fputs("SME binary requires HWCAP2_SME and HWCAP2_SME_F64F64\n", stderr);
        return 0;
    }
#if CFD_SME_PHASE2
    if (!(getauxval(AT_HWCAP2) & HWCAP2_SME_FA64)) {
        fputs("Phase 2 binary requires HWCAP2_SME_FA64\n", stderr);
        return 0;
    }
#endif
    size_t lanes = cfd_bsr_sme_lanes();
    if (lanes < N) {
        fputs("SME sweep requires at least five streaming FP64 lanes\n", stderr);
        return 0;
    }
    CfdBsrArm *p = *context = calloc(1, sizeof(*p));
    if (!p)
        return 0;
    p->lanes = lanes;
    p->cells = a->cells;
    p->lower_blocks = a->lower.row_ptr[a->cells];
    p->upper_blocks = a->upper.row_ptr[a->cells];

    const size_t sz_lower = align_up((p->lower_blocks + 1) * B * sizeof(double), 64);
    const size_t sz_upper = align_up((p->upper_blocks + 1) * B * sizeof(double), 64);
    const size_t sz_diag  = align_up(a->cells * B * sizeof(double), 64);
    const size_t sz_lu    = align_up(a->cells * B * sizeof(double), 64);
#if CFD_SME_PHASE1 == 2
    const size_t sz_recip = 0, sz_perm = 0;
#else
    const size_t sz_recip = align_up(a->cells * N * sizeof(double), 64);
    const size_t sz_perm  = align_up(a->cells * sizeof(*p->permutation), 64);
#endif
    const size_t total = align_up(sz_lower + sz_upper + sz_diag + sz_lu + sz_recip + sz_perm, 4096);

    void *arena = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (arena == MAP_FAILED)
        return 0;
#ifdef MADV_HUGEPAGE
    (void)madvise(arena, total, MADV_HUGEPAGE);
#endif
    p->arena = arena;
    p->arena_bytes = total;
    unsigned char *cursor = arena;
    p->lower = (double *)cursor;       cursor += sz_lower;
    p->upper = (double *)cursor;       cursor += sz_upper;
    p->diagonal = (double *)cursor;    cursor += sz_diag;
    p->lu = (double *)cursor;          cursor += sz_lu;
#if CFD_SME_PHASE1 != 2
    p->reciprocal = (double *)cursor;  cursor += sz_recip;
    p->permutation = (uint16_t *)cursor;
#endif

#if CFD_SME_PHASE1
    sme_phase1_transpose(p->lower_blocks, p->lower, a->lower.blocks, a->lower.slots);
    sme_phase1_transpose(p->upper_blocks, p->upper, a->upper.blocks, a->upper.slots);
    return prepare_diagonal8(a, p, report);
#else
    bsr_transpose_5x5_batch(p->lower_blocks, p->lower, a->lower.blocks, a->lower.slots);
    bsr_transpose_5x5_batch(p->upper_blocks, p->upper, a->upper.blocks, a->upper.slots);

    double *diag_row = NULL;
    size_t diag_row_bytes = 0;
    const double *diag_contig = a->diagonal;
    if (a->diagonal_slots) {
        diag_row_bytes = align_up(a->cells * B * sizeof(double), 4096);
        diag_row = mmap(NULL, diag_row_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (diag_row == MAP_FAILED)
            return 0;
#ifdef MADV_HUGEPAGE
        (void)madvise(diag_row, diag_row_bytes, MADV_HUGEPAGE);
#endif
        bsr_copy_and_transpose_5x5_batch(a->cells, diag_row, p->diagonal,
                                         a->diagonal, a->diagonal_slots);
        diag_contig = diag_row;
    } else {
        bsr_transpose_5x5_batch(a->cells, p->diagonal, a->diagonal, NULL);
    }

    const double floor = cfd_pivot_floor(CFD_DEFAULT_PIVOT_EPSILON);
    size_t start = 0;
    while (start < a->cells) {
        const size_t count = a->cells - start;
        const double *diagonal = diag_contig + B*start;
        const size_t done = sme_bsr_preprocess(count, diagonal,
                                               p->lu + B*start,
                                               p->reciprocal + N*start, floor);
        for (size_t i = start; i < start + done; ++i)
            for (size_t k = 0; k < N; ++k)
                report->min_unpivoted_abs = fmin(report->min_unpivoted_abs,
                                                fabs(p->lu[B*i+(N+1)*k]));
        start += done;
        if (done < count) {
            CfdBsrFactor factor;
            uint8_t swaps[N];
            if (!cfd_bsr_factor_diagonal(diagonal + B*done, &factor, swaps,
                                         start, report)) {
                if (diag_row)
                    munmap(diag_row, diag_row_bytes);
                return 0;
            }
            transpose(p->lu + B*start, factor.lu);
            for (unsigned j = 0; j < N; ++j)
                p->reciprocal[N*start+j] = factor.reciprocal[j];
            p->permutation[start++] = encode_permutation(swaps);
        }
    }
    if (diag_row)
        munmap(diag_row, diag_row_bytes);
    return 1;
#endif
}

void
cfd_bsr_arm_apply(const void *context, const CfdBsr *a, const CfdBsrWork *work,
                  const double *rhs, double *dq)
{
    const CfdBsrArm *p = context;
    WAVEFRONT_PASS(a->levels, a->level_ptr, a->cells,
                           a->lower.row_ptr, a->lower.columns, p->lower,
                           p->lu, p->reciprocal, rhs, work->forward,
                           p->permutation, 0);
    WAVEFRONT_PASS(a->levels, a->level_ptr, a->cells,
                           a->upper.row_ptr, a->upper.columns, p->upper,
                           p->lu, p->reciprocal, work->forward, dq,
                           p->permutation, 1);
}

void
cfd_bsr_arm_report(const CfdBsrArm *p)
{
#if !CFD_SME_PHASE1
    printf("BSR_LAYOUT backend=sme-a fp64_lanes=%zu packed_offdiag_bytes=%zu "
           "mvm_fmops_per_sweep=%zu trsv_fmops_per_sweep=%zu\n", p->lanes,
           (p->lower_blocks + p->upper_blocks) * B*sizeof(double),
           N*(p->lower_blocks + p->upper_blocks), 2*2*(N-1)*p->cells);
#else
#if CFD_SME_PHASE1 == 2
    const char *diagonal = "dinv";
    const size_t diag_ops = 2*N*p->cells;
#elif CFD_SME_PHASE1 == 3
    const char *diagonal = "streaming-sve-trsv";
    const size_t diag_ops = 0;
#else
    const char *diagonal = "za-trsv";
    const size_t diag_ops = 2*2*(N-1)*p->cells;
#endif
#ifdef CFD_ZA_MOVA_IO
    const char *za_io = "mova";
#else
    const char *za_io = "direct";
#endif
    printf("BSR_LAYOUT backend=%s fp64_lanes=%zu packed_offdiag_bytes=%zu "
           "mvm_fmops_per_sweep=%zu diagonal=%s diagonal_fmop_per_sweep=%zu za_io=%s\n",
           CFD_BSR_ARM_BACKEND, p->lanes,
           (p->lower_blocks + p->upper_blocks) * B*sizeof(double),
           N*(p->lower_blocks + p->upper_blocks), diagonal, diag_ops, za_io);
#if CFD_SME_PHASE2
    printf("BSR_LAYOUT residual_tiles=8 vector_stride_bytes=%u persistent_streaming=%d "
           "fused_update=%d prefetch_edges=%u\n", P2_STRIDE, CFD_SME_PHASE2 >= 2,
           CFD_SME_PHASE2 >= 2, CFD_SME_PHASE2 >= 4 ? 4 : 0);
#endif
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

#if CFD_SME_PHASE2 == 1
extern void sme_phase2_residual_pass(size_t cells, const uint32_t *row,
                                     const uint32_t *column, const double *blocks,
                                     const double *x, double *residual,
                                     const double *rhs, void *diagonal_or_norm);
#endif

void
cfd_sme_residual(const void *context, const CfdBsr *a, const double *rhs,
                 const double *x, double *r)
{
    CfdBsrArm *p = (CfdBsrArm *)context;
#if CFD_SME_PHASE2 == 1
    double norm[2];
    sme_phase2_residual_pass(a->cells, a->lower.row_ptr, a->lower.columns,
                             p->lower, x, r, rhs, p->diagonal);
    sme_phase2_residual_pass(a->cells, a->upper.row_ptr, a->upper.columns,
                             p->upper, x, r, NULL, norm);
    p->last_absmax = norm[0];
    p->last_sumsq = norm[1];
#else
    sme_a_res_dl(a->cells, p->diagonal, a->lower.row_ptr, a->lower.columns,
                 p->lower, rhs, x, r);
    sme_a_res_u_norm(a->cells, a->upper.row_ptr, a->upper.columns,
                     p->upper, x, r, &p->last_absmax, &p->last_sumsq);
#endif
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


#if CFD_SME_PHASE2 >= 2
#define P2_CHECK(field, offset) _Static_assert(offsetof(SmePhase2Args, field) == offset, #field)
P2_CHECK(cells, P2_CELLS);
P2_CHECK(levels, P2_LEVELS);
P2_CHECK(level_ptr, P2_LEVEL_PTR);
P2_CHECK(lower_row, P2_LOWER_ROW);
P2_CHECK(lower_col, P2_LOWER_COL);
P2_CHECK(lower, P2_LOWER);
P2_CHECK(upper_row, P2_UPPER_ROW);
P2_CHECK(upper_col, P2_UPPER_COL);
P2_CHECK(upper, P2_UPPER);
P2_CHECK(diagonal, P2_DIAGONAL);
P2_CHECK(inverse, P2_INVERSE);
P2_CHECK(rhs, P2_RHS);
P2_CHECK(x, P2_X);
P2_CHECK(forward, P2_FORWARD);
P2_CHECK(correction, P2_CORRECTION);
P2_CHECK(residual, P2_RESIDUAL);
P2_CHECK(max_sweeps, P2_MAX_SWEEPS);
P2_CHECK(rhs_norm, P2_RHS_NORM);
P2_CHECK(tolerance, P2_TOLERANCE);
P2_CHECK(norm_low, P2_NORM_LOW);
P2_CHECK(norm_high, P2_NORM_HIGH);
#undef P2_CHECK
#define P2_CHECK(field, offset) _Static_assert(offsetof(CfdBsrSolveReport, field) == offset, #field)
P2_CHECK(sweeps, P2_REPORT_SWEEPS);
P2_CHECK(first_relative_residual, P2_REPORT_FIRST);
P2_CHECK(relative_residual, P2_REPORT_RELATIVE);
P2_CHECK(sweep_ns, P2_REPORT_SWEEP);
P2_CHECK(residual_ns, P2_REPORT_RESIDUAL);
P2_CHECK(norm_ns, P2_REPORT_NORM);
#undef P2_CHECK
_Static_assert(CFD_BSR_CONVERGED == P2_CONVERGED &&
               CFD_BSR_MAX_ITERATIONS == P2_MAX_ITERATIONS &&
               CFD_BSR_NONFINITE == P2_NONFINITE, "Phase 2 assembly solve statuses");

extern CfdBsrStatus sme_phase2_solve(const SmePhase2Args *args, CfdBsrSolveReport *report);

CfdBsrStatus
cfd_bsr_arm_phase2_solve(const CfdBsrArm *p, const CfdBsr *a, const CfdBsrWork *work,
                         const double *rhs, double *x, double tolerance, size_t max_sweeps,
                         CfdBsrSolveReport *report)
{
    const size_t cells = a->cells;
    const size_t values = N*cells;
    const double rhs_norm = cfd_bsr_arm_l2_norm(rhs, values);
    *report = (CfdBsrSolveReport){0};
    if (!isfinite(rhs_norm) || rhs_norm == 0.0) {
        memset(x, 0, values*sizeof(*x));
        return rhs_norm == 0.0 ? CFD_BSR_CONVERGED : CFD_BSR_NONFINITE;
    }

    report->relative_residual = 1.0;
    SmePhase2Args args = {
        .cells = cells, .levels = a->levels, .level_ptr = a->level_ptr,
        .lower_row = a->lower.row_ptr, .lower_col = a->lower.columns, .lower = p->lower,
        .upper_row = a->upper.row_ptr, .upper_col = a->upper.columns, .upper = p->upper,
        .diagonal = p->diagonal, .inverse = p->lu, .rhs = rhs,
        .x = x, .forward = work->forward, .correction = work->correction,
        .residual = work->residual, .max_sweeps = max_sweeps,
        .rhs_norm = rhs_norm, .tolerance = tolerance, .norm_low = 1e-140, .norm_high = 1e140
    };
#if CFD_SME_PHASE2 >= 3
    if (cells > SIZE_MAX / (5*P2_STRIDE))
        return CFD_BSR_NONFINITE;
    const size_t padded_values = cells*P2_STRIDE_LANES;
    double *padded = aligned_alloc(P2_STRIDE, 5*cells*P2_STRIDE);
    if (!padded) {
        fputs("could not allocate Phase 2 aligned vectors\n", stderr);
        return CFD_BSR_NONFINITE;
    }
    args.x = padded;
    args.forward = padded + padded_values;
    args.correction = padded + 2*padded_values;
    args.residual = padded + 3*padded_values;
    double *padded_rhs = padded + 4*padded_values;
    args.rhs = padded_rhs;
    memset(args.x, 0, cells*P2_STRIDE);
    for (size_t row = 0; row < cells; ++row) {
        memcpy(padded_rhs + row*P2_STRIDE_LANES, rhs + row*N, N*sizeof(*rhs));
        memcpy(args.residual + row*P2_STRIDE_LANES, rhs + row*N, N*sizeof(*rhs));
    }
#else
    memset(x, 0, values*sizeof(*x));
    memcpy(work->residual, rhs, values*sizeof(*rhs));
#endif
    CfdBsrStatus status = sme_phase2_solve(&args, report);
    uint64_t frequency;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    const double tick_ns = 1e9 / (double)frequency;
    report->sweep_ns = (uint64_t)(report->sweep_ns * tick_ns);
    report->residual_ns = (uint64_t)(report->residual_ns * tick_ns);
    report->norm_ns = (uint64_t)(report->norm_ns * tick_ns);
#if CFD_SME_PHASE2 >= 3
    for (size_t row = 0; row < cells; ++row) {
        memcpy(x + row*N, args.x + row*P2_STRIDE_LANES, N*sizeof(*x));
        memcpy(work->residual + row*N, args.residual + row*P2_STRIDE_LANES, N*sizeof(*rhs));
    }
    free(padded);
#endif
    return status;
}
#endif

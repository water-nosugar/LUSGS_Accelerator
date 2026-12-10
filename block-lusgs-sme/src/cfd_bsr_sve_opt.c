#include "cfd_bsr_arm.h"
#include "step2_pivot.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/auxv.h>
#include <asm/hwcap.h>
#ifndef HWCAP_SVE
#define HWCAP_SVE (1UL << 22)
#endif

enum { N = CFD_BSR_N, B = CFD_BSR_BLOCK };

extern size_t cfd_bsr_sve_lanes(void);
extern size_t sve_bsr_factor_colmajor(size_t cells, const double *d_col,
                                      double *lu_col, double *reciprocal,
                                      double pivot_floor);
extern void bsr_transpose_5x5_batch(size_t count, double *dst,
                                    const double *src_base, const uint32_t *slots);
extern void sve_opt_wavefront_chunk4(size_t phys_begin, size_t count4, size_t total_cells,
                                     const uint32_t *row_ptr, const uint32_t *col,
                                     const double *blocks, const double *lu_col,
                                     const double *recip, const double *rhs_or_y,
                                     double *out, const uint16_t *perm, int backward);
extern void sve_opt_wavefront_tail(size_t phys_begin, size_t count, size_t total_cells,
                                   const uint32_t *row_ptr, const uint32_t *col,
                                   const double *blocks, const double *lu_col,
                                   const double *recip, const double *rhs_or_y,
                                   double *out, const uint16_t *perm, int backward);
extern void sve_opt_residual_diag(size_t cells, const double *diag_col,
                                  const double *rhs, const double *x, double *r);
extern void sve_opt_residual_tri(size_t cells, const uint32_t *row_ptr,
                                 const uint32_t *col, const double *blocks,
                                 const double *x, double *r, int reverse);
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
    double *diagonal, *lu, *reciprocal, *lower, *upper;
    uint16_t *permutation;
};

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

int
cfd_bsr_arm_prepare(const CfdBsr *a, CfdBsrArm **context, CfdBsrFactorReport *report)
{
    *report = cfd_bsr_factor_report();
    if ((getauxval(AT_HWCAP) & HWCAP_SVE) == 0) {
        fputs("SVE binary requires HWCAP_SVE\n", stderr);
        return 0;
    }
    size_t lanes = cfd_bsr_sve_lanes();
    if (lanes < N) {
        fputs("SVE sweep requires at least five FP64 lanes\n", stderr);
        return 0;
    }
    CfdBsrArm *p = *context = calloc(1, sizeof(*p));
    if (!p)
        return 0;
    p->lanes = lanes;
    p->cells = a->cells;
    p->lower_blocks = a->lower.row_ptr[a->cells];
    p->upper_blocks = a->upper.row_ptr[a->cells];
    p->lu = malloc(a->cells * B * sizeof(double));
    p->reciprocal = malloc(a->cells * N * sizeof(double));
    p->permutation = calloc(a->cells, sizeof(*p->permutation));
    p->lower = malloc((p->lower_blocks + 1) * B * sizeof(double));
    p->upper = malloc((p->upper_blocks + 1) * B * sizeof(double));
    p->diagonal = malloc(a->cells * B * sizeof(double));
    if (!p->lu || !p->reciprocal || !p->permutation || !p->lower || !p->upper || !p->diagonal)
        return 0;

    bsr_transpose_5x5_batch(p->lower_blocks, p->lower, a->lower.blocks, a->lower.slots);
    bsr_transpose_5x5_batch(p->upper_blocks, p->upper, a->upper.blocks, a->upper.slots);
    bsr_transpose_5x5_batch(a->cells, p->diagonal, a->diagonal, a->diagonal_slots);

    const double floor = cfd_pivot_floor(CFD_DEFAULT_PIVOT_EPSILON);
    size_t start = 0;
    while (start < a->cells) {
        const size_t remaining = a->cells - start;
        const size_t done = sve_bsr_factor_colmajor(
            remaining, p->diagonal + B*start, p->lu + B*start,
            p->reciprocal + N*start, floor);
        for (size_t i = start; i < start + done; ++i)
            for (size_t k = 0; k < N; ++k)
                report->min_unpivoted_abs = fmin(report->min_unpivoted_abs,
                                                fabs(p->lu[B*i + (N+1)*k]));
        start += done;
        if (done < remaining) {
            size_t slot = a->diagonal_slots ? (size_t)a->diagonal_slots[start] : start;
            CfdBsrFactor factor;
            uint8_t swaps[N];
            if (!cfd_bsr_factor_diagonal(a->diagonal + B*slot, &factor, swaps,
                                         start, report))
                return 0;
            transpose(p->lu + B*start, factor.lu);
            for (unsigned j = 0; j < N; ++j)
                p->reciprocal[N*start+j] = factor.reciprocal[j];
            p->permutation[start++] = encode_permutation(swaps);
        }
    }
    return 1;
}

void
cfd_bsr_arm_apply(const void *context, const CfdBsr *a, const CfdBsrWork *work,
                  const double *rhs, double *dq)
{
    const CfdBsrArm *p = context;
    /* Forward wavefront: level 0 .. levels-1 */
    for (size_t lvl = 0; lvl < a->levels; ++lvl) {
        const size_t begin = a->level_ptr[lvl];
        const size_t count = a->level_ptr[lvl + 1] - begin;
        const size_t main4 = count & ~(size_t)3;
        if (main4)
            sve_opt_wavefront_chunk4(begin, main4, a->cells,
                                     a->lower.row_ptr, a->lower.columns, p->lower,
                                     p->lu, p->reciprocal, rhs, work->forward,
                                     p->permutation, 0);
        if (count > main4)
            sve_opt_wavefront_tail(begin + main4, count - main4, a->cells,
                                   a->lower.row_ptr, a->lower.columns, p->lower,
                                   p->lu, p->reciprocal, rhs, work->forward,
                                   p->permutation, 0);
    }
    /* Backward wavefront: level levels-1 .. 0 (physical rows contiguous forward!) */
    for (size_t lvl = a->levels; lvl-- > 0;) {
        const size_t begin = a->level_ptr[lvl];
        const size_t end = a->level_ptr[lvl + 1];
        const size_t phys_begin = a->cells - end;
        const size_t count = end - begin;
        const size_t main4 = count & ~(size_t)3;
        if (main4)
            sve_opt_wavefront_chunk4(phys_begin, main4, a->cells,
                                     a->upper.row_ptr, a->upper.columns, p->upper,
                                     p->lu, p->reciprocal, work->forward, dq,
                                     p->permutation, 1);
        if (count > main4)
            sve_opt_wavefront_tail(phys_begin + main4, count - main4, a->cells,
                                   a->upper.row_ptr, a->upper.columns, p->upper,
                                   p->lu, p->reciprocal, work->forward, dq,
                                   p->permutation, 1);
    }
}

void
cfd_bsr_arm_report(const CfdBsrArm *p)
{
    printf("BSR_LAYOUT backend=sve-opt fp64_lanes=%zu packed_offdiag_bytes=%zu "
           "mvm_fmls_per_sweep=%zu trsv_fmls_per_sweep=%zu\n", p->lanes,
           (p->lower_blocks + p->upper_blocks) * B*sizeof(double),
           N*(p->lower_blocks + p->upper_blocks), 2*2*(N-1)*p->cells);
}

void
cfd_bsr_arm_free(CfdBsrArm *p)
{
    if (!p)
        return;
    free(p->diagonal);
    free(p->lu);
    free(p->reciprocal);
    free(p->permutation);
    free(p->lower);
    free(p->upper);
    free(p);
}

void
cfd_sme_residual(const void *context, const CfdBsr *a, const double *rhs,
                 const double *x, double *r)
{
    const CfdBsrArm *p = context;
    sve_opt_residual_diag(a->cells, p->diagonal, rhs, x, r);
    sve_opt_residual_tri(a->cells, a->lower.row_ptr, a->lower.columns, p->lower, x, r, 0);
    sve_opt_residual_tri(a->cells, a->upper.row_ptr, a->upper.columns, p->upper, x, r, 1);
}

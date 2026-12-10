#include "cfd_bsr_arm.h"
#include "step2_pivot.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#ifndef CFD_BSR_GEM5
#include <sys/auxv.h>
#include <asm/hwcap.h>
#ifndef HWCAP2_SME
#define HWCAP2_SME (1UL << 23)
#define HWCAP2_SME_F64F64 (1UL << 25)
#endif
#endif

enum { N = CFD_BSR_N, B = CFD_BSR_BLOCK };

extern size_t cfd_bsr_sme_lanes(void);
extern size_t sme_bsr_preprocess(size_t cells, const double *d, double *lu_col,
                                 double *reciprocal, double pivot_floor);
extern void cfd_bsr_sme_pass(size_t cells, const uint32_t *row,
                             const uint32_t *col, const double *blocks,
                             const double *lu_col, const double *reciprocal,
                             const double *rhs_or_y, double *out,
                             const uint16_t *permutation, int backward);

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
#ifndef CFD_BSR_GEM5
    const unsigned long required = HWCAP2_SME | HWCAP2_SME_F64F64;
    if ((getauxval(AT_HWCAP2) & required) != required) {
        fputs("SME binary requires HWCAP2_SME and HWCAP2_SME_F64F64\n", stderr);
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
    p->lu = calloc(a->cells, B*sizeof(double));
    p->reciprocal = calloc(a->cells, N*sizeof(double));
    p->permutation = calloc(a->cells, sizeof(*p->permutation));
    p->lower = calloc(p->lower_blocks + 1, B*sizeof(double));
    p->upper = calloc(p->upper_blocks + 1, B*sizeof(double));
    if (!p->lu || !p->reciprocal || !p->permutation || !p->lower || !p->upper)
        return 0;
    for (size_t i = 0; i < p->lower_blocks; ++i)
        transpose(p->lower + B*i, a->lower.blocks + B*(a->lower.slots ? (size_t)a->lower.slots[i] : i));
    for (size_t i = 0; i < p->upper_blocks; ++i)
        transpose(p->upper + B*i, a->upper.blocks + B*(a->upper.slots ? (size_t)a->upper.slots[i] : i));

#ifdef CFD_SME_RESIDUAL
    p->diagonal = calloc(a->cells, B*sizeof(double));
    if (!p->diagonal)
        return 0;
#endif
    double *diag_row = NULL;
    const double *diag_contig = a->diagonal;
    if (a->diagonal_slots) {
        diag_row = malloc(a->cells * B * sizeof(double));
        if (!diag_row)
            return 0;
        for (size_t i = 0; i < a->cells; ++i) {
            const double *src = a->diagonal + B * (size_t)a->diagonal_slots[i];
            memcpy(diag_row + B*i, src, B * sizeof(double));
#ifdef CFD_SME_RESIDUAL
            transpose(p->diagonal + B*i, src);
#endif
        }
        diag_contig = diag_row;
    }
#ifdef CFD_SME_RESIDUAL
    else {
        for (size_t i = 0; i < a->cells; ++i)
            transpose(p->diagonal + B*i, a->diagonal + B*i);
    }
#endif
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
                free(diag_row);
                return 0;
            }
            transpose(p->lu + B*start, factor.lu);
            for (unsigned j = 0; j < N; ++j)
                p->reciprocal[N*start+j] = factor.reciprocal[j];
            p->permutation[start++] = encode_permutation(swaps);
        }
    }
    free(diag_row);
    return 1;
}

void
cfd_bsr_arm_apply(const void *context, const CfdBsr *a, const CfdBsrWork *work,
                  const double *rhs, double *dq)
{
    const CfdBsrArm *p = context;
    cfd_bsr_sme_pass(a->cells, a->lower.row_ptr, a->lower.columns, p->lower, p->lu,
                     p->reciprocal, rhs, work->forward, p->permutation, 0);
    cfd_bsr_sme_pass(a->cells, a->upper.row_ptr, a->upper.columns, p->upper, p->lu,
                     p->reciprocal, work->forward, dq, p->permutation, 1);
}

void
cfd_bsr_arm_report(const CfdBsrArm *p)
{
    printf("BSR_LAYOUT backend=sme fp64_lanes=%zu packed_offdiag_bytes=%zu "
           "mvm_fmops_per_sweep=%zu trsv_fmops_per_sweep=%zu\n", p->lanes,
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

#ifdef CFD_SME_RESIDUAL
extern void sme_subtract_stream(size_t cells, const uint32_t *row, const uint32_t *col,
                                const double *blocks, const double *x, double *r, int reverse);

void
cfd_sme_residual(const void *context, const CfdBsr *a, const double *rhs,
                 const double *x, double *r)
{
    const CfdBsrArm *p = context;
    memcpy(r, rhs, a->cells*N*sizeof(double));
    sme_subtract_stream(a->cells, NULL, NULL, p->diagonal, x, r, 0);
    sme_subtract_stream(a->cells, a->lower.row_ptr, a->lower.columns, p->lower, x, r, 0);
    sme_subtract_stream(a->cells, a->upper.row_ptr, a->upper.columns, p->upper, x, r, 1);
}
#endif

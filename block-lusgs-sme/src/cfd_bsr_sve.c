#include "cfd_bsr_arm.h"
#include "step2_pivot.h"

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
extern void cfd_bsr_sve_pass(size_t cells, const uint32_t *row,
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
    p->lu = calloc(a->cells, B*sizeof(double));
    p->reciprocal = calloc(a->cells, N*sizeof(double));
    p->permutation = calloc(a->cells, sizeof(*p->permutation));
    p->lower = calloc(p->lower_blocks + 1, B*sizeof(double));
    p->upper = calloc(p->upper_blocks + 1, B*sizeof(double));
    double *diag = calloc(a->cells, B*sizeof(double));
    if (!p->lu || !p->reciprocal || !p->permutation || !p->lower || !p->upper || !diag) {
        free(diag);
        return 0;
    }
    for (size_t i = 0; i < p->lower_blocks; ++i)
        transpose(p->lower + B*i, a->lower.blocks + B*(a->lower.slots ? (size_t)a->lower.slots[i] : i));
    for (size_t i = 0; i < p->upper_blocks; ++i)
        transpose(p->upper + B*i, a->upper.blocks + B*(a->upper.slots ? (size_t)a->upper.slots[i] : i));
    for (size_t i = 0; i < a->cells; ++i) {
        size_t slot = a->diagonal_slots ? (size_t)a->diagonal_slots[i] : i;
        transpose(diag + B*i, a->diagonal + B*slot);
    }
#ifdef CFD_SME_RESIDUAL
    p->diagonal = diag;
#endif
    const double floor = cfd_pivot_floor(CFD_DEFAULT_PIVOT_EPSILON);
    size_t start = 0;
    while (start < a->cells) {
        const size_t remaining = a->cells - start;
        const size_t done = sve_bsr_factor_colmajor(
            remaining, diag + B*start, p->lu + B*start,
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
                                         start, report)) {
#ifndef CFD_SME_RESIDUAL
                free(diag);
#endif
                return 0;
            }
            transpose(p->lu + B*start, factor.lu);
            for (unsigned j = 0; j < N; ++j)
                p->reciprocal[N*start+j] = factor.reciprocal[j];
            p->permutation[start++] = encode_permutation(swaps);
        }
    }
#ifndef CFD_SME_RESIDUAL
    free(diag);
#endif
    return 1;
}

void
cfd_bsr_arm_apply(const void *context, const CfdBsr *a, const CfdBsrWork *work,
                  const double *rhs, double *dq)
{
    const CfdBsrArm *p = context;
    cfd_bsr_sve_pass(a->cells, a->lower.row_ptr, a->lower.columns, p->lower, p->lu,
                     p->reciprocal, rhs, work->forward, p->permutation, 0);
    cfd_bsr_sve_pass(a->cells, a->upper.row_ptr, a->upper.columns, p->upper, p->lu,
                     p->reciprocal, work->forward, dq, p->permutation, 1);
}

void
cfd_bsr_arm_report(const CfdBsrArm *p)
{
    printf("BSR_LAYOUT backend=sve fp64_lanes=%zu packed_offdiag_bytes=%zu "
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

#ifdef CFD_SME_RESIDUAL
extern void sve_subtract_stream(size_t cells, const uint32_t *row, const uint32_t *col,
                                const double *blocks, const double *x, double *r, int reverse);

void
cfd_sme_residual(const void *context, const CfdBsr *a, const double *rhs,
                 const double *x, double *r)
{
    const CfdBsrArm *p = context;
    memcpy(r, rhs, a->cells*N*sizeof(double));
    sve_subtract_stream(a->cells, NULL, NULL, p->diagonal, x, r, 0);
    sve_subtract_stream(a->cells, a->lower.row_ptr, a->lower.columns, p->lower, x, r, 0);
    sve_subtract_stream(a->cells, a->upper.row_ptr, a->upper.columns, p->upper, x, r, 1);
}
#endif

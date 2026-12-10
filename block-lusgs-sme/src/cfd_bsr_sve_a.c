#define _GNU_SOURCE
#include "cfd_bsr_arm.h"
#include "step2_pivot.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <asm/hwcap.h>
#ifndef HWCAP_SVE
#define HWCAP_SVE (1UL << 22)
#endif

enum { N = CFD_BSR_N, B = CFD_BSR_BLOCK, DIAG_TILE = 64 };

extern size_t cfd_bsr_sve_lanes(void);
extern size_t sve_bsr_factor_colmajor(size_t cells, const double *d_col,
                                      double *lu_col, double *reciprocal,
                                      double pivot_floor);
extern void bsr_transpose_5x5_batch(size_t count, double *dst,
                                    const double *src_base, const uint32_t *slots);
extern void sve_a_pass(size_t cells, const uint32_t *row,
                       const uint32_t *col, const double *blocks,
                       const double *lu_col, const double *reciprocal,
                       const double *rhs_or_y, double *out,
                       const uint16_t *permutation, int backward);
extern void sve_a_res_dl(size_t cells, const double *diag_col,
                         const uint32_t *l_row, const uint32_t *l_col,
                         const double *l_blocks, const double *rhs,
                         const double *x, double *r);
extern void sve_a_res_u_norm(size_t cells, const uint32_t *u_row,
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

    /* Single contiguous arena with MADV_HUGEPAGE to slash 4KB page faults & TLB misses */
    const size_t sz_lower = align_up((p->lower_blocks + 1) * B * sizeof(double), 64);
    const size_t sz_upper = align_up((p->upper_blocks + 1) * B * sizeof(double), 64);
    const size_t sz_diag  = align_up(a->cells * B * sizeof(double), 64);
    const size_t sz_lu    = align_up(a->cells * B * sizeof(double), 64);
    const size_t sz_recip = align_up(a->cells * N * sizeof(double), 64);
    const size_t sz_perm  = align_up(a->cells * sizeof(*p->permutation), 64);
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
    p->reciprocal = (double *)cursor;  cursor += sz_recip;
    p->permutation = (uint16_t *)cursor;
    /* mmap anonymous pages are already zero-filled; permutation needs no extra memset */

    bsr_transpose_5x5_batch(p->lower_blocks, p->lower, a->lower.blocks, a->lower.slots);
    bsr_transpose_5x5_batch(p->upper_blocks, p->upper, a->upper.blocks, a->upper.slots);

    /* L1-cache-tiled diagonal transpose + LU factorization (64 cells = 12.8 KB stays in L1!) */
    const double floor = cfd_pivot_floor(CFD_DEFAULT_PIVOT_EPSILON);
    for (size_t base = 0; base < a->cells; base += DIAG_TILE) {
        size_t chunk = a->cells - base;
        if (chunk > DIAG_TILE)
            chunk = DIAG_TILE;
        if (a->diagonal_slots)
            bsr_transpose_5x5_batch(chunk, p->diagonal + B*base, a->diagonal, a->diagonal_slots + base);
        else
            bsr_transpose_5x5_batch(chunk, p->diagonal + B*base, a->diagonal + B*base, NULL);

        size_t off = 0;
        while (off < chunk) {
            const size_t rem = chunk - off;
            const size_t idx = base + off;
            const size_t done = sve_bsr_factor_colmajor(
                rem, p->diagonal + B*idx, p->lu + B*idx,
                p->reciprocal + N*idx, floor);
            for (size_t i = idx; i < idx + done; ++i)
                for (size_t k = 0; k < N; ++k)
                    report->min_unpivoted_abs = fmin(report->min_unpivoted_abs,
                                                    fabs(p->lu[B*i + (N+1)*k]));
            off += done;
            if (done < rem) {
                const size_t bad = base + off;
                const size_t slot = a->diagonal_slots ? (size_t)a->diagonal_slots[bad] : bad;
                CfdBsrFactor factor;
                uint8_t swaps[N];
                if (!cfd_bsr_factor_diagonal(a->diagonal + B*slot, &factor, swaps,
                                             bad, report))
                    return 0;
                transpose(p->lu + B*bad, factor.lu);
                for (unsigned j = 0; j < N; ++j)
                    p->reciprocal[N*bad + j] = factor.reciprocal[j];
                p->permutation[bad] = encode_permutation(swaps);
                ++off;
            }
        }
    }
    return 1;
}

void
cfd_bsr_arm_apply(const void *context, const CfdBsr *a, const CfdBsrWork *work,
                  const double *rhs, double *dq)
{
    const CfdBsrArm *p = context;
    sve_a_pass(a->cells, a->lower.row_ptr, a->lower.columns, p->lower, p->lu,
               p->reciprocal, rhs, work->forward, p->permutation, 0);
    sve_a_pass(a->cells, a->upper.row_ptr, a->upper.columns, p->upper, p->lu,
               p->reciprocal, work->forward, dq, p->permutation, 1);
}

void
cfd_bsr_arm_report(const CfdBsrArm *p)
{
    printf("BSR_LAYOUT backend=sve-a fp64_lanes=%zu packed_offdiag_bytes=%zu "
           "mvm_fmls_per_sweep=%zu trsv_fmls_per_sweep=%zu\n", p->lanes,
           (p->lower_blocks + p->upper_blocks) * B*sizeof(double),
           N*(p->lower_blocks + p->upper_blocks), 2*2*(N-1)*p->cells);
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

void
cfd_sme_residual(const void *context, const CfdBsr *a, const double *rhs,
                 const double *x, double *r)
{
    CfdBsrArm *p = (CfdBsrArm *)context;
    sve_a_res_dl(a->cells, p->diagonal, a->lower.row_ptr, a->lower.columns,
                 p->lower, rhs, x, r);
    sve_a_res_u_norm(a->cells, a->upper.row_ptr, a->upper.columns,
                     p->upper, x, r, &p->last_absmax, &p->last_sumsq);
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

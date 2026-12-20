#define _POSIX_C_SOURCE 200809L
#include <time.h>
#include <stdlib.h>
#include "cfd_bsr_lusgs.h"
#ifdef CFD_BSR_ARM_FAST_VEC
#include "cfd_bsr_arm.h"
#endif
#include "step2_pivot.h"

#include <string.h>

enum { N = CFD_BSR_N, B = CFD_BSR_BLOCK };

static const double *
block_at(const double *blocks, const uint32_t *slots, size_t i)
{
    return blocks + B * (slots ? (size_t)slots[i] : i);
}

static int
factor(const double *d, CfdBsrFactor *out, uint8_t swaps[N], int pivoted,
       double *minimum)
{
    double *lu = out->lu;
    memcpy(lu, d, sizeof(out->lu));
    double min_abs = INFINITY;
    for (unsigned k = 0; k < N; ++k) {
        unsigned best = k;
        if (pivoted) {
            for (unsigned i = k + 1; i < N; ++i)
                if (fabs(lu[i*N+k]) > fabs(lu[best*N+k]))
                    best = i;
            for (unsigned j = 0; best != k && j < N; ++j) {
                double tmp = lu[k*N+j];
                lu[k*N+j] = lu[best*N+j];
                lu[best*N+j] = tmp;
            }
        }
        swaps[k] = (uint8_t)best;
        const double pivot = lu[k*N+k];
        if (!pivoted) {
            for (unsigned i = k + 1; i < N; ++i)
                if (!(fabs(pivot) >= 0.5 * fabs(lu[i*N+k])))
                    return 0;
        }
        if (!cfd_valid_pivot(pivot, pivoted ? 0.0 : CFD_DEFAULT_PIVOT_EPSILON))
            return 0;
        min_abs = fmin(min_abs, fabs(pivot));
        const double reciprocal = out->reciprocal[k] = 1.0 / pivot;
        for (unsigned j = k + 1; j < N; ++j)
            lu[k*N+j] *= reciprocal;
        for (unsigned i = k + 1; i < N; ++i)
            for (unsigned j = k + 1; j < N; ++j)
                lu[i*N+j] = fma(-lu[i*N+k], lu[k*N+j], lu[i*N+j]);
    }
    *minimum = min_abs;
    return 1;
}

CfdBsrFactorReport
cfd_bsr_factor_report(void)
{
    return (CfdBsrFactorReport){0, SIZE_MAX, INFINITY};
}

int
cfd_bsr_factor_diagonal(const double *d, CfdBsrFactor *out, uint8_t *swaps,
                        size_t cell, CfdBsrFactorReport *report)
{
    double minimum;
    if (factor(d, out, swaps, 0, &minimum)) {
        report->min_unpivoted_abs = fmin(report->min_unpivoted_abs, minimum);
        return 1;
    }
    ++report->fallback_blocks;
    if (factor(d, out, swaps, 1, &minimum))
        return 1;
    report->rejected_cell = cell;
    return 0;
}

int
cfd_bsr_prepare(const CfdBsr *a, const CfdBsrWork *work, CfdBsrFactorReport *report)
{
    *report = cfd_bsr_factor_report();
    for (size_t i = 0; i < a->cells; ++i) {
        const double *d = block_at(a->diagonal, a->diagonal_slots, i);
        uint8_t *swaps = work->row_swaps + N*i;
        if (!cfd_bsr_factor_diagonal(d, &work->factors[i], swaps, i, report))
            return 0;
    }
    return 1;
}

void
cfd_bsr_solve_diagonal(const CfdBsrFactor *factor, const uint8_t swaps[N], double x[N])
{
    const double *lu = factor->lu;
    for (unsigned k = 0; k < N; ++k) {
        double tmp = x[k];
        x[k] = x[swaps[k]];
        x[swaps[k]] = tmp;
    }
    for (unsigned i = 0; i < N; ++i) {
        for (unsigned j = 0; j < i; ++j)
            x[i] -= lu[i*N+j] * x[j];
        x[i] *= factor->reciprocal[i];
    }
    for (int i = N-1; i >= 0; --i)
        for (int j = i+1; j < N; ++j)
            x[i] -= lu[i*N+j] * x[j];
}

/* The forward and backward kernels both accumulate into one 5-element RHS. */
static void
subtract_block(double rhs[N], const double *block, const double *x)
{
    for (unsigned i = 0; i < N; ++i) {
        double dot = 0.0;
        for (unsigned j = 0; j < N; ++j)
            dot += block[i*N+j] * x[j];
        rhs[i] -= dot;
    }
}

static void
subtract_neighbors(const CfdBsrTriangle *triangle, size_t row,
                   const double *x, double rhs[N])
{
    for (size_t p = triangle->row_ptr[row]; p < triangle->row_ptr[row+1]; ++p)
        subtract_block(rhs, block_at(triangle->blocks, triangle->slots, p),
                       x + N*(size_t)triangle->columns[p]);
}

void
cfd_bsr_sweep(const CfdBsr *a, const CfdBsrWork *work, const double *rhs, double *dq)
{
    double *y = work->forward;
    for (size_t level = 0; level < a->levels; ++level) {
        for (size_t i = a->level_ptr[level]; i < a->level_ptr[level+1]; ++i) {
            double *yi = y + N*i;
            memcpy(yi, rhs + N*i, N*sizeof(double));
            subtract_neighbors(&a->lower, i, y, yi);
            cfd_bsr_solve_diagonal(&work->factors[i], work->row_swaps + N*i, yi);
        }
    }
    for (size_t level = a->levels; level-- > 0;) {
        for (size_t i = a->level_ptr[level+1]; i-- > a->level_ptr[level];) {
            double *dqi = dq + N*i;
            const size_t row = a->cells-1-i;
            double correction[N] = {0};
            subtract_neighbors(&a->upper, row, dq, correction);
            cfd_bsr_solve_diagonal(&work->factors[i], work->row_swaps + N*i, correction);
            for (unsigned j = 0; j < N; ++j)
                dqi[j] = y[N*i+j] + correction[j];
        }
    }
}

void
cfd_bsr_compute_residual(const CfdBsr *a, const double *rhs, const double *x,
                          double *residual)
{
    for (size_t i = 0; i < a->cells; ++i) {
        double *r = residual + N*i;
        memcpy(r, rhs + N*i, N*sizeof(double));
        subtract_block(r, block_at(a->diagonal, a->diagonal_slots, i), x + N*i);
        subtract_neighbors(&a->lower, i, x, r);
        subtract_neighbors(&a->upper, a->cells-1-i, x, r);
    }
}

/* Keep a scaled norm, so the stopping test also works for tiny CFD residuals. */
double
cfd_bsr_l2_norm(const double *x, size_t size)
{
    double scale = 0, sum = 0;
    for (size_t i = 0; i < size; ++i) {
        double t = fabs(x[i]);
        if (!isfinite(t))
            return t;
        if (t > scale) {
            double ratio = scale / t;
            sum = 1 + sum*ratio*ratio;
            scale = t;
        } else if (t != 0) {
            double ratio = t / scale;
            sum += ratio*ratio;
        }
    }
    return scale * sqrt(sum);
}

#ifdef CFD_BSR_GEM5
static inline uint64_t
phase_nanoseconds(void)
{
    register uint64_t value __asm__("x0");
    __asm__ volatile("dsb sy\n\t.inst 0xff070110\n\tisb" : "=r"(value) :: "memory");
    return value;
}
#else
static uint64_t
phase_nanoseconds(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t))
        abort();
    return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}
#endif

CfdBsrStatus
cfd_bsr_solve_with_residual(const CfdBsr *a, const CfdBsrWork *work, const double *rhs,
                            double *x, double tolerance, size_t max_sweeps,
                            CfdBsrSolveReport *report, CfdBsrApply apply,
                            CfdBsrResidual residual, const void *context)
{
    const size_t size = N*a->cells;
    const int fixed_mode = !(tolerance > 0.0);
    *report = (CfdBsrSolveReport){0};
    memset(x, 0, size*sizeof(double));
    double initial = 1.0;
    if (!fixed_mode) {
#ifdef CFD_BSR_ARM_FAST_VEC
        initial = cfd_bsr_arm_l2_norm(rhs, size);
#else
        initial = cfd_bsr_l2_norm(rhs, size);
#endif
        if (!isfinite(initial))
            return CFD_BSR_NONFINITE;
        if (initial == 0)
            return CFD_BSR_CONVERGED;
        report->relative_residual = 1;
    }

    memcpy(work->residual, rhs, size*sizeof(double));
    for (size_t k = 0; k < max_sweeps; ++k) {
        uint64_t start = phase_nanoseconds();
        if (apply)
            apply(context, a, work, work->residual, work->correction);
        else
            cfd_bsr_sweep(a, work, work->residual, work->correction);
        uint64_t after_sweep = phase_nanoseconds();
#ifdef CFD_BSR_ARM_FAST_VEC
        cfd_bsr_arm_update(x, work->correction, size);
#else
        for (size_t i = 0; i < size; ++i)
            x[i] += work->correction[i];
#endif
        uint64_t after_update = phase_nanoseconds();
        report->sweeps = k + 1;
        report->sweep_ns += after_sweep - start;
        report->update_ns += after_update - after_sweep;
        if (fixed_mode) {
            if (k + 1 >= max_sweeps)
                return CFD_BSR_CONVERGED;
            if (residual)
                residual(context, a, rhs, x, work->residual);
            else
                cfd_bsr_compute_residual(a, rhs, x, work->residual);
            uint64_t after_residual = phase_nanoseconds();
            report->residual_ns += after_residual - after_update;
            continue;
        }
        if (residual)
            residual(context, a, rhs, x, work->residual);
        else
            cfd_bsr_compute_residual(a, rhs, x, work->residual);
        uint64_t after_residual = phase_nanoseconds();
#ifdef CFD_BSR_ARM_FUSED_RESNORM
        report->relative_residual = cfd_bsr_arm_last_residual_norm(context, work->residual, size) / initial;
#elif defined(CFD_BSR_ARM_FAST_VEC)
        report->relative_residual = cfd_bsr_arm_l2_norm(work->residual, size) / initial;
#else
        report->relative_residual = cfd_bsr_l2_norm(work->residual, size) / initial;
#endif
        uint64_t after_norm = phase_nanoseconds();
        report->residual_ns += after_residual - after_update;
        report->norm_ns += after_norm - after_residual;
        if (k == 0)
            report->first_relative_residual = report->relative_residual;
        if (!isfinite(report->relative_residual))
            return CFD_BSR_NONFINITE;
        if (report->relative_residual <= tolerance)
            return CFD_BSR_CONVERGED;
    }
    return fixed_mode ? CFD_BSR_CONVERGED : CFD_BSR_MAX_ITERATIONS;
}

CfdBsrStatus
cfd_bsr_solve_with(const CfdBsr *a, const CfdBsrWork *work, const double *rhs,
                   double *x, double tolerance, size_t max_sweeps,
                   CfdBsrSolveReport *report, CfdBsrApply apply, const void *context)
{
    return cfd_bsr_solve_with_residual(a, work, rhs, x, tolerance, max_sweeps,
                                       report, apply, NULL, context);
}

CfdBsrStatus
cfd_bsr_solve(const CfdBsr *a, const CfdBsrWork *work, const double *rhs,
              double *x, double tolerance, size_t max_sweeps, CfdBsrSolveReport *report)
{
    return cfd_bsr_solve_with(a, work, rhs, x, tolerance, max_sweeps, report, NULL, NULL);
}

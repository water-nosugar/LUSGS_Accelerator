#ifndef CFD_BSR_LUSGS_H
#define CFD_BSR_LUSGS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { CFD_BSR_N = 5, CFD_BSR_BLOCK = 25, CFD_BSR_MAX_SWEEPS = 100 };
#define CFD_BSR_TOLERANCE 1e-6

typedef struct {
    const uint32_t *row_ptr;
    const uint32_t *columns;
    const double *blocks;
    const uint32_t *slots; /* Optional indices into blocks for an assembled BSR view. */
} CfdBsrTriangle;

typedef struct {
    size_t cells;
    size_t levels;
    const uint32_t *level_ptr;
    const double *diagonal;
    const uint32_t *diagonal_slots;
    CfdBsrTriangle lower;
    CfdBsrTriangle upper; /* Physical row cells-1-i stores logical row i. */
} CfdBsr;

typedef struct {
    double lu[CFD_BSR_BLOCK];
    double reciprocal[CFD_BSR_N];
} CfdBsrFactor;

typedef struct {
    CfdBsrFactor *factors;
    uint8_t *row_swaps; /* Five swap indices per cell, kept outside the factor stream. */
    double *forward;
    double *correction;
    double *residual;
} CfdBsrWork;

typedef struct {
    size_t fallback_blocks;
    size_t rejected_cell;
    double min_unpivoted_abs;
} CfdBsrFactorReport;

typedef enum {
    CFD_BSR_CONVERGED,
    CFD_BSR_MAX_ITERATIONS,
    CFD_BSR_NONFINITE
} CfdBsrStatus;

typedef struct {
    size_t sweeps;
    double first_relative_residual;
    double relative_residual;
    uint64_t sweep_ns, update_ns, residual_ns, norm_ns;
} CfdBsrSolveReport;

typedef void (*CfdBsrApply)(const void *context, const CfdBsr *a,
                           const CfdBsrWork *work, const double *rhs, double *dq);
typedef void (*CfdBsrResidual)(const void *context, const CfdBsr *a,
                              const double *rhs, const double *x, double *residual);

CfdBsrFactorReport cfd_bsr_factor_report(void);
int cfd_bsr_factor_diagonal(const double *d, CfdBsrFactor *factor, uint8_t *swaps,
                            size_t cell, CfdBsrFactorReport *report);
void cfd_bsr_solve_diagonal(const CfdBsrFactor *factor,
                            const uint8_t swaps[CFD_BSR_N], double x[CFD_BSR_N]);
int cfd_bsr_prepare(const CfdBsr *a, const CfdBsrWork *work,
                    CfdBsrFactorReport *report);
void cfd_bsr_sweep(const CfdBsr *a, const CfdBsrWork *work,
                   const double *rhs, double *dq);
double cfd_bsr_l2_norm(const double *x, size_t size);
void cfd_bsr_compute_residual(const CfdBsr *a, const double *rhs,
                              const double *x, double *residual);
CfdBsrStatus cfd_bsr_solve(const CfdBsr *a, const CfdBsrWork *work,
                          const double *rhs, double *x, double tolerance,
                          size_t max_sweeps, CfdBsrSolveReport *report);
CfdBsrStatus cfd_bsr_solve_with(const CfdBsr *a, const CfdBsrWork *work,
                               const double *rhs, double *x, double tolerance,
                               size_t max_sweeps, CfdBsrSolveReport *report,
                               CfdBsrApply apply, const void *context);
CfdBsrStatus cfd_bsr_solve_with_residual(
    const CfdBsr *a, const CfdBsrWork *work, const double *rhs, double *x,
    double tolerance, size_t max_sweeps, CfdBsrSolveReport *report,
    CfdBsrApply apply, CfdBsrResidual residual, const void *context);

#ifdef __cplusplus
}
#endif

#endif

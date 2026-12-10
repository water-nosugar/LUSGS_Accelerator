#ifndef CFD_BSR_ARM_H
#define CFD_BSR_ARM_H

#include "cfd_bsr_lusgs.h"

typedef struct CfdBsrArm CfdBsrArm;

int cfd_bsr_arm_prepare(const CfdBsr *a, CfdBsrArm **context,
                        CfdBsrFactorReport *report);
void cfd_bsr_arm_apply(const void *context, const CfdBsr *a,
                      const CfdBsrWork *work, const double *rhs, double *dq);
void cfd_bsr_arm_report(const CfdBsrArm *context);
void cfd_bsr_arm_free(CfdBsrArm *context);

void cfd_sme_residual(const void *context, const CfdBsr *a, const double *rhs,
                      const double *x, double *r);

#ifdef CFD_BSR_ARM_FAST_VEC
void cfd_bsr_arm_update(double *x, const double *dq, size_t size);
double cfd_bsr_arm_l2_norm(const double *x, size_t size);
#endif
#ifdef CFD_BSR_ARM_FUSED_RESNORM
double cfd_bsr_arm_last_residual_norm(const void *context, const double *r, size_t size);
#endif

#if CFD_SME_PHASE2 >= 2
CfdBsrStatus cfd_bsr_arm_phase2_solve(const CfdBsrArm *context, const CfdBsr *a,
                                     const CfdBsrWork *work, const double *rhs,
                                     double *x, double tolerance, size_t max_sweeps,
                                     CfdBsrSolveReport *report);
#endif

#if CFD_SME_P34
#if CFD_SME_P34_FAST_EXACT
typedef struct {
    const uint32_t *row, *column;
    const uint32_t *logical_to_raw, *raw_to_logical;
    const double *blocks;
} CfdBsrRawView;

int cfd_bsr_arm_p34_prepare_verified(const CfdBsr *a, const CfdBsr *split,
                                      CfdBsrRawView raw, CfdBsrArm **context,
                                      CfdBsrFactorReport *report);
#endif
#if CFD_SME_P34_FP32
double cfd_bsr_arm_p34_sweep_tolerance(const CfdBsrArm *context);
#endif
CfdBsrStatus cfd_bsr_arm_p34_solve(const CfdBsrArm *context, const CfdBsr *a,
                                   const CfdBsrWork *work, const double *rhs,
                                   double *x, double tolerance, size_t max_sweeps,
                                   CfdBsrSolveReport *report);
#endif

/* V37-only operations. */
void cfd_bsr_v37_residual(const void *context, const CfdBsr *a, const double *rhs,
                          const double *x, double *residual);
void cfd_bsr_v37_report_residual(const CfdBsrArm *context);

#endif

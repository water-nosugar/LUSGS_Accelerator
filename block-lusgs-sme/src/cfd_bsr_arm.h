#ifndef CFD_BSR_ARM_H
#define CFD_BSR_ARM_H

#include "cfd_bsr_lusgs.h"

typedef struct CfdBsrArm CfdBsrArm;

#ifdef CFD_SME_P8
/* Cold, single-use K=3. No context escapes with overwritten factors.
 * rhs and x must be disjoint. Direct kernels use x as scratch until unpack. */
typedef struct {
    double prepare_s, solve_s, total_s;
    unsigned retries;
} CfdBsrK3Timing;
CfdBsrStatus cfd_bsr_arm_k3_once(const CfdBsr *a, const double *rhs, double *x,
                                 CfdBsrFactorReport *factor, CfdBsrSolveReport *solve,
                                 CfdBsrK3Timing *timing, int verbose);
#if defined(CFD_BSR_WARM_PREPARE) && CFD_SME_P8 == 6 && CFD_P9_C1 && !CFD_P9_C2 && !CFD_P9_D && !CFD_P10 && !CFD_P10D
/* Phase 11, 9C1 only. One pool per worker, no concurrent calls. Pass a
 * validated BSR with disjoint rhs and x. Values may change on every call.
 * SYM_FIXED requires the caller to change topology_epoch or invalidate the
 * pool on ANY change to levels, row pointers, columns or slot mappings.
 * Use SYM_CHECK when that guarantee is unavailable. */
typedef enum {
    CFD_K3_REUSE_NONE = 0,       /* Cold per-call mmap/munmap (identical to k3_once) */
    CFD_K3_REUSE_POOL = 1,       /* Reuse pre-mapped THP arena & scratch; rebuild Plan/Index */
    CFD_K3_REUSE_SYM_CHECK = 2,  /* Reuse arena + fixed-topology Symbolic Prepare with memcmp check */
    CFD_K3_REUSE_SYM_FIXED = 3   /* Reuse arena + fixed-topology Symbolic Prepare with epoch/header check */
} CfdBsrK3ReuseMode;

typedef struct CfdBsrArmK3Pool CfdBsrArmK3Pool;

typedef struct {
    double prepare_s, solve_s, total_s;
    unsigned retries;
    unsigned arena_reused;
    unsigned symbolic_reused;
    unsigned symbolic_rebuilt;
    size_t arena_bytes;
    size_t symbolic_bytes; /* Includes slots inside arena_bytes. Do not sum. */
    uint64_t topo_check_ns; /* Included in plan_ns. */
    uint64_t plan_ns, arena_ns, inverse_ns, index_ns, transform_ns, validate_ns;
#if CFD_P14
    uint64_t hints_ns; /* subset of index_ns, zero on symbolic reuse */
#endif
#if CFD_P16
    size_t tiles, tile_rows;
#endif
#if CFD_P17_DIAG
    uint64_t half_ns[6], pmu[8];
#if CFD_P17_SPLIT
    uint64_t unpack_ns;
#endif
#endif
} CfdBsrK3PoolStats;

#if CFD_P17
/* Phase 16 za3z/16r1 topology. Bit 0 scales SELL indices, bit 1 uses
 * dual bases. Bits 2:3 and 4:5 select L/U leads (0,1,2 = 4,6,8).
 * Bits 6:7 set the first backward hint (legacy, write, both, read). */
CfdBsrArmK3Pool *cfd_bsr_arm_k3_pool_create_p17(CfdBsrK3ReuseMode mode, unsigned policy);
static inline int cfd_p17_can_scale(size_t cells)
{
    return cells > 0 && cells - 1 <= (UINT32_MAX >> 3);
}
#endif

CfdBsrArmK3Pool *cfd_bsr_arm_k3_pool_create(CfdBsrK3ReuseMode mode);
#if CFD_P12
/* Explicit per-pool schedules. The original constructor keeps P11.
 * P12 requires symbolic reuse. Both B bits compose with either A bit. */
enum {
    CFD_K3_SVE_TAIL = 1,
    CFD_K3_PUBLISH = 2,
    CFD_K3_EARLY_LOAD = 4,
    CFD_K3_LATE_STORE = 8,
#if CFD_P12_CD
    /* Select at most one encoded distance for each stream. */
    CFD_K3_FAR_1 = 16, CFD_K3_FAR_2 = 32, CFD_K3_FAR_4 = 48,
    CFD_K3_FAR_MASK = 48,
    CFD_K3_D_OFFSET = 64,  /* default diagonal lookahead is 16 rows */
    CFD_K3_D_8 = 128, CFD_K3_D_24 = 256,
    CFD_K3_STAGGER = 512,
    CFD_K3_V2_CONTROL = 1024,
#if CFD_P13
    CFD_K3_TRN_PAIR = 4096, CFD_K3_NARROW_PAIR = 8192,
    CFD_K3_ROLL = 16384, CFD_K3_BANK_CLEAR = 32768,
#if CFD_P13_BCD
    CFD_K3_PACK_UT = 1u << 16,
    CFD_K3_HINT_FIRST = 1u << 17, CFD_K3_HINT_THREE = 1u << 18,
#if CFD_P14
    CFD_K3_T_SHIFT = 22, CFD_K3_T_MASK = 15u << CFD_K3_T_SHIFT,
    CFD_K3_FAST_C3 = 1u << 26,
#if CFD_P16
    CFD_K3_TILE_SPLIT = 1u << 27, CFD_K3_TILE_FUSE = 2u << 27,
    CFD_K3_TILE_ROLL = 3u << 27, CFD_K3_TILE_MASK = 3u << 27,
    CFD_K3_TILE_SIZE_SHIFT = 29, CFD_K3_TILE_SIZE_MASK = 7u << 29,
    CFD_K3_P16_BASE = CFD_K3_SVE_TAIL | CFD_K3_PUBLISH | CFD_K3_D_OFFSET |
                      CFD_K3_STAGGER | CFD_K3_NARROW_PAIR | CFD_K3_ROLL |
                      CFD_K3_PACK_UT | (8u << CFD_K3_T_SHIFT),
#endif
#endif
    // Encoded window policy. All move F1 before the primary Solve entry.
    CFD_K3_F1_FULL = 1u << 19, CFD_K3_F1_SPLIT = 2u << 19,
    CFD_K3_F1_LAYER = 3u << 19, CFD_K3_F1_256 = 4u << 19,
    CFD_K3_F1_512 = 5u << 19, CFD_K3_F1_MASK = 7u << 19,
#endif
#endif
#if CFD_P12_LOAD
    CFD_K3_EARLY_NEIGHBORS = 2048,
#endif
#endif
};
CfdBsrArmK3Pool *cfd_bsr_arm_k3_pool_create_scheduled(CfdBsrK3ReuseMode mode,
                                                     unsigned schedule);
#endif
void cfd_bsr_arm_k3_pool_free(CfdBsrArmK3Pool *pool);
void cfd_bsr_arm_k3_pool_invalidate(CfdBsrArmK3Pool *pool);
CfdBsrStatus cfd_bsr_arm_k3_pool_solve(CfdBsrArmK3Pool *pool, const CfdBsr *a,
                                       const double *rhs, double *x,
                                       uint64_t topology_epoch,
                                       CfdBsrFactorReport *factor,
                                       CfdBsrSolveReport *solve,
                                       CfdBsrK3PoolStats *stats);
#endif
#endif

int cfd_bsr_arm_prepare(const CfdBsr *a, CfdBsrArm **context,
                        CfdBsrFactorReport *report);
#ifdef CFD_BSR_WARM_PREPARE
/* Reusable preparations own a copy of the validated topology. A refresh
 * accepts new coefficient arrays with the same index contents and replaces
 * the numeric factors. Use the context for a solve only after success. */
int cfd_bsr_arm_prepare_reusable(const CfdBsr *a, CfdBsrArm **context,
                                CfdBsrFactorReport *report);
int cfd_bsr_arm_reprepare(const CfdBsr *a, CfdBsrArm **context,
                          CfdBsrFactorReport *report);
#endif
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

#ifdef CFD_BSR_WARM_PREPARE
void cfd_bsr_arm_p34_set_raw_view(CfdBsrArm *context, CfdBsrRawView raw);
#endif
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

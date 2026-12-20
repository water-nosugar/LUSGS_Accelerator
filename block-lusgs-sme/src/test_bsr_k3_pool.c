// SPDX-License-Identifier: BSD-3-Clause
// Native correctness & contract tests for Phase 11 K=3 workspace pool reuse (R1)
// and fixed-topology Symbolic Prepare reuse (R2 sym-check, R3 sym-fixed).
#include "cfd_bsr_arm.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { N = CFD_BSR_N, B = CFD_BSR_BLOCK, WIDTH = 19, MAX = WIDTH * 2 };

#define REQUIRE(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static void
fill_block_diag(double blk[B], double val, double off)
{
    memset(blk, 0, B * sizeof(double));
    for (unsigned i = 0; i < N; ++i) {
        blk[i * (N + 1)] = val * (1.0 + 0.02 * i);
        blk[i * N + (i + 1) % N] = off;
    }
}

static int
verify_step(CfdBsrArmK3Pool *pool, const CfdBsr *a, const double *rhs,
            uint64_t epoch, unsigned expect_retries,
            int expect_arena_reused, int expect_sym_reused, int expect_sym_rebuilt,
            size_t expect_fallback)
{
    const size_t cells = a->cells, vals = cells * N;
    double *got = calloc(vals, sizeof(double));
    double *cold = calloc(vals, sizeof(double));
    double *ref = calloc(vals, sizeof(double));
    CfdBsrFactor *facs = calloc(cells, sizeof(*facs));
    uint8_t *swaps = calloc(vals, sizeof(*swaps));
    double *work_buf = calloc(3 * vals, sizeof(double));
    if (!got || !cold || !ref || !facs || !swaps || !work_buf)
        abort();

    CfdBsrFactorReport fr_pool, fr_cold, fr_ref;
    CfdBsrSolveReport sr_pool, sr_cold, sr_ref;
    CfdBsrK3PoolStats st;
    CfdBsrK3Timing tm_cold;

    CfdBsrStatus rc_pool = cfd_bsr_arm_k3_pool_solve(pool, a, rhs, got, epoch, &fr_pool, &sr_pool, &st);
    CfdBsrStatus rc_cold = cfd_bsr_arm_k3_once(a, rhs, cold, &fr_cold, &sr_cold, &tm_cold, 0);

    CfdBsrWork w = {facs, swaps, work_buf, work_buf + vals, work_buf + 2 * vals};
    int ref_ok = cfd_bsr_prepare(a, &w, &fr_ref) &&
        cfd_bsr_solve_with_residual(a, &w, rhs, ref, -1.0, 3, &sr_ref, NULL, NULL, NULL) == CFD_BSR_CONVERGED;

    int ok = ref_ok &&
             rc_pool == CFD_BSR_CONVERGED && rc_cold == CFD_BSR_CONVERGED &&
             sr_pool.sweeps == 3 && sr_pool.norm_ns == 0 && sr_pool.residual_ns == 0 &&
             st.retries == expect_retries && tm_cold.retries == expect_retries &&
             fr_pool.fallback_blocks == expect_fallback && fr_cold.fallback_blocks == expect_fallback &&
             (expect_arena_reused < 0 || (int)st.arena_reused == expect_arena_reused) &&
             (expect_sym_reused < 0 || (int)st.symbolic_reused == expect_sym_reused) &&
             (expect_sym_rebuilt < 0 || (int)st.symbolic_rebuilt == expect_sym_rebuilt) &&
             fabs(st.total_s - st.prepare_s - st.solve_s) <= 1e-12;
#if P22_LATE
    if (!ok) fprintf(stderr,"pool=%d cold=%d ref=%d retry=%u/%u expected=%d fallback=%zu/%zu arena=%u sym=%u rebuilt=%u\n",rc_pool,rc_cold,ref_ok,st.retries,tm_cold.retries,expect_retries,fr_pool.fallback_blocks,fr_cold.fallback_blocks,st.arena_reused,st.symbolic_reused,st.symbolic_rebuilt);
#endif

#if !CFD_P18
    if (ok && memcmp(got, cold, vals * sizeof(double)) != 0) {
        fprintf(stderr, "Bitwise mismatch vs cold 9C1!\n");
        ok = 0;
    }
#endif
    const double tol = expect_retries ? 1e-12 : 1e-6;
    for (size_t i = 0; ok && i < vals; ++i) {
        if (!isfinite(got[i]) || !isfinite(ref[i]) || fabs(got[i] - ref[i]) > tol * fmax(1.0, fabs(ref[i]))) {
            fprintf(stderr, "Oracle mismatch at %zu: got=%.15g ref=%.15g\n", i, got[i], ref[i]);
            ok = 0;
        }
    }

    free(got); free(cold); free(ref); free(facs); free(swaps); free(work_buf);
    return ok;
}

static int
test_pool(CfdBsrK3ReuseMode mode, unsigned schedule, CfdBsrArmK3Pool *pool)
{
#if !CFD_P12
    (void)schedule;
#endif
    REQUIRE(pool != NULL);
    const int is_pool = (mode != CFD_K3_REUSE_NONE);
    const int is_sym = (mode == CFD_K3_REUSE_SYM_CHECK || mode == CFD_K3_REUSE_SYM_FIXED);

    /* Mesh A: 9 cells, 2 levels, non-trivial slots, pivoting on logical cell 0. */
    const uint32_t lv_a[] = {0, 4, 9};
    const uint32_t lr_a[] = {0, 0, 0, 0, 0, 1, 2, 3, 4, 5};
    const uint32_t ur_a[] = {0, 0, 0, 0, 0, 0, 1, 2, 3, 4};
    uint32_t lc_a[] = {0, 1, 2, 3, 0};
    const uint32_t uc_a[] = {7, 6, 5, 4};
    const uint32_t ds_a[] = {8, 7, 6, 5, 4, 3, 2, 1, 0};
    uint32_t ls_a[] = {4, 3, 2, 1, 0};
    double d0[9 * B], d1[9 * B], l0[5 * B], l1[5 * B], u0[4 * B], u1[4 * B];
    double rhs0[9 * N], rhs1[9 * N];
    for (unsigned i = 0; i < 9; ++i) {
        fill_block_diag(d0 + i * B, 2.0 + 0.1 * i, 0.125);
        fill_block_diag(d1 + i * B, 3.5 + 0.2 * i, -0.1);
        for (unsigned j = 0; j < N; ++j) {
            rhs0[i * N + j] = (double)(i * N + j + 1) * 0.125;
            rhs1[i * N + j] = -0.25 * (double)((i * 3 + j + 2) % 11);
        }
    }
    /* Force pivoting fallback on cell 0 (mapped via ds_a[0] = 8 -> d0[8]) in step 0 only! */
    memset(d0 + 8 * B, 0, B * sizeof(double));
    d0[8 * B + 1] = d0[8 * B + N] = 1.0;
    for (unsigned j = 2; j < N; ++j)
        d0[8 * B + j * (N + 1)] = 1.5;

    for (unsigned i = 0; i < 5; ++i) {
        fill_block_diag(l0 + i * B, 0.15, 0.02);
        fill_block_diag(l1 + i * B, -0.10, 0.03);
    }
    for (unsigned i = 0; i < 4; ++i) {
        fill_block_diag(u0 + i * B, -0.12, 0.01);
        fill_block_diag(u1 + i * B, 0.08, -0.02);
    }

    CfdBsr m0 = {
        .cells = 9, .levels = 2, .level_ptr = lv_a,
        .diagonal = d0, .diagonal_slots = ds_a,
        .lower = {lr_a, lc_a, l0, ls_a},
        .upper = {ur_a, uc_a, u0, NULL},
    };
    CfdBsr m1 = m0;
    m1.diagonal = d1;
    m1.lower.blocks = l1;
    m1.upper.blocks = u1;

    /* Step 0: cold build (fallback_blocks=1). */
    REQUIRE(verify_step(pool, &m0, rhs0, 1, 0, 0, 0, 1, 1));
    /* Step 1: completely different matrix buffers + RHS + pivoting vanishes (fallback_blocks=0)! */
    REQUIRE(verify_step(pool, &m1, rhs1, 1, 0, is_pool, is_sym, !is_sym, 0));
    /* Step 2: back to m0 + rhs0 (pivoting returns!). */
    REQUIRE(verify_step(pool, &m0, rhs0, 1, 0, is_pool, is_sym, !is_sym, 1));

    /* Step 3: FP32 overflow in a slice block -> clean FP64 retry=1, pool stays intact! */
    double saved_l = l1[ls_a[0] * B];
    l1[ls_a[0] * B] = 1e40;
    REQUIRE(verify_step(pool, &m1, rhs1, 1, 1, is_pool, is_sym, !is_sym, 0));
    l1[ls_a[0] * B] = saved_l;
    /* Step 4: normal values again -> MUST still hit warm symbolic reuse (retries=0)! */
    REQUIRE(verify_step(pool, &m1, rhs1, 1, 0, is_pool, is_sym, !is_sym, 0));

    /* Step 5: FP32 overflow in a tail block (edge 4 of cell 8) -> retry=1! */
    double saved_tail = l1[ls_a[4] * B];
    l1[ls_a[4] * B] = -1e40;
    REQUIRE(verify_step(pool, &m1, rhs1, 1, 1, is_pool, is_sym, !is_sym, 0));
    l1[ls_a[4] * B] = saved_tail;
    REQUIRE(verify_step(pool, &m1, rhs1, 1, 0, is_pool, is_sym, !is_sym, 0));

#if CFD_P12
    if (schedule & CFD_K3_SVE_TAIL) {
        /* Force a cold-vs-refresh comparison for every input lane of the
         * last tail edge. A rejected conversion must not poison the pool. */
        for (size_t i = 1; i < B; ++i) {
            double *v = &l1[ls_a[4] * B + i];
            double saved = *v;
            *v = (i % 2 ? 1e40 : -1e40);
            REQUIRE(verify_step(pool, &m1, rhs1, 1, 1, 1, 1, 0, 0));
            *v = saved;
        }
        REQUIRE(verify_step(pool, &m1, rhs1, 1, 0, 1, 1, 0, 0));
    }
    if (schedule & CFD_K3_PUBLISH) {
        CfdBsrFactorReport factor;
        CfdBsrSolveReport solve;
        double copy[9 * N];
        memcpy(copy, rhs1, sizeof(copy));
        REQUIRE(cfd_bsr_arm_k3_pool_solve(pool, &m1, copy, copy, 1, &factor, &solve, NULL)
                == CFD_BSR_NONFINITE);
        REQUIRE(!memcmp(copy, rhs1, sizeof(copy)));
    }
#endif

#if P22
    // Stress conversion of g in a full slice and the last CSR row separately.
    // Verify the retry with a fresh scalar K=3.
    for (size_t i=0;i<9;i+=8) {
        double saved=rhs1[N*i];
        rhs1[N*i]=0x1p140;
        double x[9*N], ref[9*N], buf[27*N];
        CfdBsrFactor fac[9]; uint8_t swaps[9*N];
        CfdBsrWork w={fac,swaps,buf,buf+9*N,buf+18*N};
        CfdBsrFactorReport fr;
        CfdBsrSolveReport sr;
        CfdBsrK3PoolStats ps;
        REQUIRE(cfd_bsr_arm_k3_pool_solve(pool,&m1,rhs1,x,1,&fr,&sr,&ps)==CFD_BSR_CONVERGED);
        REQUIRE(ps.retries==1 && sr.sweeps==3);
        REQUIRE(cfd_bsr_prepare(&m1,&w,&fr));
        REQUIRE(cfd_bsr_solve_with_residual(&m1,&w,rhs1,ref,-1.0,3,&sr,NULL,NULL,NULL)==CFD_BSR_CONVERGED);
        for (size_t j=0;j<9*N;++j)
            REQUIRE(isfinite(x[j]) && fabs(x[j]-ref[j])<=1e-12*fmax(1.0,fabs(ref[j])));
        rhs1[N*i]=saved;
        REQUIRE(verify_step(pool,&m1,rhs1,1,0,1,1,0,0));
    }
#endif
#if P22
    // Preserve topology, but scale the entire system by powers of two.
    // A small last diagonal makes the leading block poorly conditioned.
    for (int exponent=-20;exponent<=20;exponent+=40) {
        double ds[9*B],ls[5*B],us[4*B],bs[9*N];
        CfdBsr scaled=m1;
        for (size_t k=0;k<9*B;++k) ds[k]=ldexp(d1[k],exponent);
        for (size_t k=0;k<5*B;++k) ls[k]=ldexp(l1[k],exponent);
        for (size_t k=0;k<4*B;++k) us[k]=ldexp(u1[k],exponent);
        for (size_t k=0;k<9*N;++k) bs[k]=ldexp(rhs1[k],exponent);
        scaled.diagonal=ds;
        scaled.lower.blocks=ls;
        scaled.upper.blocks=us;
        REQUIRE(verify_step(pool,&scaled,bs,1,0,1,1,0,0));
        memset(ds+8*B,0,B*sizeof(double));
        for (int j=0;j<N;++j) ds[8*B+j*(N+1)]=ldexp(1.,exponent-(j==N-1?16:0));
        REQUIRE(verify_step(pool,&scaled,bs,1,0,1,1,0,0));
    }
#endif
    /* Step 6: Singular diagonal mid-sequence -> rejected cleanly, pool stays unpoisoned! */
    double d_bad[9 * B];
    memcpy(d_bad, d1, sizeof(d_bad));
    memset(d_bad + 8 * B, 0, B * sizeof(double)); /* ds_a[0] = 8 -> cell 0 singular */
    CfdBsr m_bad = m1;
    m_bad.diagonal = d_bad;
    CfdBsrFactorReport fr_bad;
    CfdBsrSolveReport sr_bad;
    CfdBsrK3PoolStats st_bad;
    double x_bad[9 * N] = {0};
    REQUIRE(cfd_bsr_arm_k3_pool_solve(pool, &m_bad, rhs1, x_bad, 1, &fr_bad, &sr_bad, &st_bad) != CFD_BSR_CONVERGED);
    REQUIRE(fr_bad.rejected_cell == 0 && sr_bad.sweeps == 0);
    /* Step 7: Valid matrix right after singular failure -> STILL hits warm symbolic reuse! */
    REQUIRE(verify_step(pool, &m1, rhs1, 1, 0, is_pool, is_sym, !is_sym, 0));

    /* Step 8: Topology change (mutate lower_cols[0] from 0 to 1, same cell count). */
    lc_a[0] = 1;
    if (mode == CFD_K3_REUSE_SYM_CHECK) {
        /* SYM_CHECK auto-detects via memcmp even with same epoch=1, rebuilds while reusing arena! */
        REQUIRE(verify_step(pool, &m1, rhs1, 1, 0, 1, 0, 1, 0));
        /* Next call with same new topology hits symbolic reuse again! */
        REQUIRE(verify_step(pool, &m0, rhs0, 1, 0, 1, 1, 0, 1));
    } else if (mode == CFD_K3_REUSE_SYM_FIXED) {
        /* SYM_FIXED detects bumped epoch=2, rebuilds while reusing arena! */
        REQUIRE(verify_step(pool, &m1, rhs1, 2, 0, 1, 0, 1, 0));
        REQUIRE(verify_step(pool, &m0, rhs0, 2, 0, 1, 1, 0, 1));
    } else {
        REQUIRE(verify_step(pool, &m1, rhs1, 2, 0, is_pool, 0, 1, 0));
    }
    lc_a[0] = 0;

    /* Remap source slots in place, without changing row pointers or counts.
     * First get a known cache hit for the restored column layout. */
    REQUIRE(verify_step(pool, &m1, rhs1, 5, 0, is_pool, 0, 1, 0));
    l1[4 * B] *= 2;
    ls_a[0] = 0;
    ls_a[4] = 4;
    uint64_t epoch = mode == CFD_K3_REUSE_SYM_FIXED ? 6 : 5;
    REQUIRE(verify_step(pool, &m1, rhs1, epoch, 0, is_pool, 0, 1, 0));
    REQUIRE(verify_step(pool, &m1, rhs1, epoch, 0, is_pool, is_sym, !is_sym, 0));
    ls_a[0] = 4;
    ls_a[4] = 0;

    /* Step 9: Mesh growth -> dense WIDTH=19 (38 cells, 361 L + 361 U blocks, forces slot growth!). */
    uint32_t lv_b[] = {0, WIDTH, MAX};
    uint32_t rows_b[MAX + 1] = {0}, lcols_b[WIDTH * WIDTH], ucols_b[WIDTH * WIDTH];
    double dd_b[MAX * B], ll_b[WIDTH * WIDTH * B], uu_b[WIDTH * WIDTH * B], rhs_b[MAX * N];
    for (unsigned i = 0; i < MAX; ++i) {
        fill_block_diag(dd_b + i * B, 5.0 + 0.05 * i, 0.1);
        for (unsigned j = 0; j < N; ++j)
            rhs_b[i * N + j] = (double)(i + j + 1) * 0.0625;
    }
    for (unsigned i = 0; i < WIDTH; ++i) {
        rows_b[WIDTH + i + 1] = (i + 1) * WIDTH;
        for (unsigned j = 0; j < WIDTH; ++j) {
            unsigned e = i * WIDTH + j;
            lcols_b[e] = j;
            ucols_b[e] = WIDTH + j;
            fill_block_diag(ll_b + e * B, (e + 1) * 1e-4, -1e-5);
            fill_block_diag(uu_b + e * B, -1e-4 * (e + 2), 1e-5);
        }
    }
    REQUIRE(uu_b[0] < 0 && uu_b[(WIDTH * WIDTH - 1) * B] > -0.04);
    CfdBsr mb = {
        .cells = MAX, .levels = 2, .level_ptr = lv_b, .diagonal = dd_b,
        .lower = {rows_b, lcols_b, ll_b, NULL},
        .upper = {rows_b, ucols_b, uu_b, NULL},
    };
    /* Both fit in 2 MiB THP arena (total = 2 MiB), so arena is reused while symbolic rebuilds! */
    REQUIRE(verify_step(pool, &mb, rhs_b, 3, 0, is_pool, 0, 1, 0));
    REQUIRE(verify_step(pool, &mb, rhs_b, 3, 0, is_pool, is_sym, !is_sym, 0));

    /* Explicit invalidate forces symbolic rebuild while preserving arena mapping. */
    cfd_bsr_arm_k3_pool_invalidate(pool);
    REQUIRE(verify_step(pool, &mb, rhs_b, 3, 0, is_pool, 0, 1, 0));

#if CFD_P12_CD
    /* Two wide levels separated by a singleton. Reuse a degree-three first
     * edge across slices, then rebase the diagonal and change the slot map. */
    if (schedule & CFD_K3_FAR_MASK) {
        uint32_t levels[] = {0, 18, 19, MAX};
        uint32_t rows[MAX+1] = {0}, slots[MAX];
        double moved[MAX * B];
        for (size_t i = 0; i < MAX; ++i) {
            slots[i] = MAX - i - 1;
            if (i < WIDTH)
                continue;
            rows[i+1] = rows[i] + 3;
            for (size_t j = 0; j < 3; ++j) {
                lcols_b[rows[i]+j] = (i+j)%18;
                ucols_b[rows[i]+j] = WIDTH + (i+j)%WIDTH;
            }
        }
        CfdBsr far = mb;
        far.levels = 3;
        far.level_ptr = levels;
        far.lower.row_ptr = far.upper.row_ptr = rows;
        far.diagonal_slots = slots;
        REQUIRE(verify_step(pool, &far, rhs_b, 11, 0, 1, 0, 1, 0));
        memcpy(moved, dd_b, sizeof(moved));
        moved[0] += 0.125;
        far.diagonal = moved;
        REQUIRE(verify_step(pool, &far, rhs_b, 11, 0, 1, 1, 0, 0));
        slots[0] = 0;
        slots[MAX-1] = MAX-1;
        REQUIRE(verify_step(pool, &far, rhs_b, mode==CFD_K3_REUSE_SYM_FIXED ? 12 : 11,
                            0, 1, 0, 1, 0));
        /* Restore the dense matrix used below by the tolerance tests. */
        for (unsigned e = 0; e < WIDTH*WIDTH; ++e) {
            lcols_b[e] = e%WIDTH;
            ucols_b[e] = WIDTH + e%WIDTH;
        }
    }
#endif

    /* Switch back to smaller mesh m0 (reuses arena, rebuilds symbolic). */
    REQUIRE(verify_step(pool, &m0, rhs0, 4, 0, is_pool, 0, 1, 1));

    /* Verify --tol 1e-6 reusable path compatibility still works cleanly in same binary. */
    CfdBsrArm *tol_ctx = NULL;
    CfdBsrFactorReport fr_tol;
    CfdBsrSolveReport sr_tol;
    CfdBsrFactor facs[MAX];
    uint8_t swaps[MAX * N];
    double y[MAX * N], corr[MAX * N], res[MAX * N], x_tol[MAX * N];
    CfdBsrWork w = {facs, swaps, y, corr, res};
    REQUIRE(cfd_bsr_arm_prepare(&m0, &tol_ctx, &fr_tol));
    CfdBsrStatus trc = cfd_bsr_arm_p34_solve(tol_ctx, &m0, &w, rhs0, x_tol, 1e-6, 50, &sr_tol);
    if (trc != CFD_BSR_CONVERGED)
        fprintf(stderr, "m0 tol_solve rc=%d sweeps=%zu rel=%.17g first=%.17g\n",
                (int)trc, sr_tol.sweeps, sr_tol.relative_residual, sr_tol.first_relative_residual);
    REQUIRE(trc == CFD_BSR_CONVERGED);
    REQUIRE(sr_tol.relative_residual <= 1e-6);
    cfd_bsr_arm_free(tol_ctx);

    tol_ctx = NULL;
    REQUIRE(cfd_bsr_arm_prepare(&mb, &tol_ctx, &fr_tol));
    trc = cfd_bsr_arm_p34_solve(tol_ctx, &mb, &w, rhs_b, x_tol, -1.0, 1, &sr_tol);
    REQUIRE(trc == CFD_BSR_CONVERGED && sr_tol.sweeps == 1);
    REQUIRE(isfinite(x_tol[0]) && fabs(x_tol[0]) < 1.0);
    trc = cfd_bsr_arm_p34_solve(tol_ctx, &mb, &w, rhs_b, x_tol, 1e-6, 50, &sr_tol);
    if (trc != CFD_BSR_CONVERGED)
        fprintf(stderr, "mb tol_solve rc=%d sweeps=%zu rel=%.17g first=%.17g\n",
                (int)trc, sr_tol.sweeps, sr_tol.relative_residual, sr_tol.first_relative_residual);
    REQUIRE(trc == CFD_BSR_CONVERGED);
    REQUIRE(sr_tol.relative_residual <= 1e-6);
    cfd_bsr_arm_free(tol_ctx);

    /* Exercise actual arena growth past 2 MiB, shrink without remapping,
     * then a zero-edge symbolic hit after the layout has changed. */
    enum { LARGE = 8192 };
    static double diag[LARGE * B], rhs[LARGE * N];
    static const uint32_t empty[LARGE + 1] = {0};
    uint32_t boundary[] = {0, LARGE};
    CfdBsr isolated = {
        .cells = LARGE, .levels = 1, .level_ptr = boundary, .diagonal = diag,
        .lower = {empty, empty, diag, NULL}, .upper = {empty, empty, diag, NULL},
    };
    for (size_t i = 0; i < LARGE; ++i) {
        fill_block_diag(diag + i * B, 2 + (i % 7), 0.25);
        rhs[i * N] = 0.75;
    }
    REQUIRE(verify_step(pool, &isolated, rhs, 7, 0, 0, 0, 1, 0));
    REQUIRE(verify_step(pool, &isolated, rhs, 7, 0, is_pool, is_sym, !is_sym, 0));
    isolated.cells = boundary[1] = 1;
    REQUIRE(verify_step(pool, &isolated, rhs, 8, 0, is_pool, 0, 1, 0));
    REQUIRE(verify_step(pool, &isolated, rhs, 8, 0, is_pool, is_sym, !is_sym, 0));

    cfd_bsr_arm_k3_pool_free(pool);
    return 0;
}

static int
test_mode(CfdBsrK3ReuseMode mode, unsigned schedule)
{
#if CFD_P12
    return test_pool(mode, schedule, cfd_bsr_arm_k3_pool_create_scheduled(mode, schedule));
#else
    return test_pool(mode, schedule, cfd_bsr_arm_k3_pool_create(mode));
#endif
}

#if CFD_P13
/* Exercise the rolling drain at each 4/8-row boundary with nonzero edges.
 * The upper CSR is indexed in reverse order. Both passes have two levels. */
static int
test_rolling_widths(void)
{
#if CFD_P16
    enum { W = 259, CELLS = 2*W, EDGES = W*5 };
    const unsigned widths[] = {1,3,4,7,8,9,12,15,16,17,20,23,24,25,31,32,33,
                               127,128,129,130,131,135,255,256,257,259};
#else
    enum { W = 33, CELLS = 2*W, EDGES = W*5 };
    const unsigned widths[] = {1,3,4,7,8,9,12,15,16,17,20,23,24,25,31,32,33};
#endif
    const unsigned formats[] = {0, CFD_K3_TRN_PAIR, CFD_K3_NARROW_PAIR};
    double diag[CELLS*B], rhs[CELLS*N], lo[EDGES*B], up[EDGES*B];
    uint32_t ptr[CELLS+1], lc[EDGES], uc[EDGES];

    for (unsigned i = 0; i < CELLS; ++i) {
        fill_block_diag(diag + B*i, 3.0 + i*0.125, 0.0625);
        for (unsigned j = 0; j < N; ++j)
            rhs[i*N+j] = (1 + i + 2*j)*0.125;
    }
    for (unsigned k = 0; k < sizeof(widths)/sizeof(widths[0]); ++k) {
        unsigned w = widths[k], edges = 0;
        uint32_t levels[] = {0, w, 2*w};
        memset(ptr, 0, sizeof(ptr));
        for (unsigned i = 0; i < w; ++i) {
            unsigned degree = (i % 5 == 0) ? 5 : (i % 7 == 0) ? 1 : 3;
#if CFD_P17_LEAN
            // Exercise the last full slice with no following neighbour.
            if (w%4 == 0) degree = (i%4 == 1) ? 2 : 3;
#endif
            for (unsigned j = 0; j < degree && j < w; ++j, ++edges) {
                lc[edges] = j;
                uc[edges] = 2*w-1-j;
                fill_block_diag(lo + B*edges, 0.0004*(1+edges), -0.002);
                fill_block_diag(up + B*edges, -0.0005*(2+edges), 0.001);
            }
            ptr[w+i+1] = edges;
        }
        CfdBsr mesh = {
            .cells = 2*w, .levels = 2, .level_ptr = levels, .diagonal = diag,
            .lower = {ptr, lc, lo, NULL}, .upper = {ptr, uc, up, NULL},
        };
#if CFD_P16
#if CFD_P17_LEAN
        for (unsigned policy = 20; policy <= 21; ++policy) {
#if CFD_P18
            if (policy==20) continue;
#endif
            CfdBsrArmK3Pool *pool = cfd_bsr_arm_k3_pool_create_p17(
                CFD_K3_REUSE_SYM_FIXED, policy);
            REQUIRE(pool);
            REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 0, 0, 1, 0));
            REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 1, 1, 0, 0));
            cfd_bsr_arm_k3_pool_free(pool);
        }
#endif
#if CFD_P18
        continue;
#endif
        if (w >= 127) {
            const unsigned policies[] = {CFD_K3_TILE_SPLIT, CFD_K3_TILE_FUSE, CFD_K3_TILE_ROLL};
            for (unsigned j = 0; j < 3; ++j) {
                CfdBsrArmK3Pool *pool = cfd_bsr_arm_k3_pool_create_scheduled(
                    CFD_K3_REUSE_SYM_FIXED, CFD_K3_P16_BASE | policies[j]);
                REQUIRE(pool);
                REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 0, 0, 1, 0));
                REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 1, 1, 0, 0));
                // Overflow after the first window, then refresh without rebuilding.
                double saved = lo[0];
                lo[0] = 1e45;
                REQUIRE(verify_step(pool, &mesh, rhs, 1, 1, 1, 1, 0, 0));
                lo[0] = saved;
                REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 1, 1, 0, 0));
                cfd_bsr_arm_k3_pool_free(pool);
            }
#if CFD_P17 && !CFD_P17_LEAN
            // Exercise every code template, including both odd U tails and
            // the split third matrix column. Alternate the L and U leads.
            for (unsigned option = 0; option < 16; ++option) {
                unsigned policy = (option & 3) | ((option >> 2) << 6) |
                                  ((k % 3) << 2) | (((k+1) % 3) << 4);
                CfdBsrArmK3Pool *pool = cfd_bsr_arm_k3_pool_create_p17(
                    CFD_K3_REUSE_SYM_FIXED, policy);
                REQUIRE(pool);
                REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 0, 0, 1, 0));
                REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 1, 1, 0, 0));
                cfd_bsr_arm_k3_pool_free(pool);
            }
#endif
            continue;
        }
#endif
        for (unsigned j = 0; j < 3; ++j) {
            unsigned flags = CFD_K3_ROLL | CFD_K3_PUBLISH | CFD_K3_SVE_TAIL | formats[j];
            CfdBsrArmK3Pool *pool = cfd_bsr_arm_k3_pool_create_scheduled(
                                      CFD_K3_REUSE_SYM_FIXED, flags);
            REQUIRE(pool);
            REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 0, 0, 1, 0));
            REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 1, 1, 0, 0));
#if CFD_P13_BCD
            if (formats[j]) {
                cfd_bsr_arm_k3_pool_free(pool);
                pool = cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED,
                        flags | CFD_K3_PACK_UT | CFD_K3_F1_LAYER);
                REQUIRE(pool);
                REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 0, 0, 1, 0));
                REQUIRE(verify_step(pool, &mesh, rhs, 1, 0, 1, 1, 0, 0));
            }
#endif
            cfd_bsr_arm_k3_pool_free(pool);
        }
    }
    puts("PHASE13_ROLLING_WIDTHS_PASS");
    return 0;
}
#endif

int
main(void)
{
#if CFD_P13
    REQUIRE(test_rolling_widths() == 0);
#endif
#if CFD_P18
    REQUIRE(test_pool(CFD_K3_REUSE_SYM_CHECK,CFD_K3_P16_BASE,
                      cfd_bsr_arm_k3_pool_create_p17(CFD_K3_REUSE_SYM_CHECK,21))==0);
    REQUIRE(test_pool(CFD_K3_REUSE_SYM_FIXED,CFD_K3_P16_BASE,
                      cfd_bsr_arm_k3_pool_create_p17(CFD_K3_REUSE_SYM_FIXED,21))==0);
    puts("MIXED_K3_POOL_PASS");
    return 0;
#endif
    REQUIRE(!cfd_bsr_arm_k3_pool_create((CfdBsrK3ReuseMode)99));
    for (int m = CFD_K3_REUSE_NONE; m <= CFD_K3_REUSE_SYM_FIXED; ++m)
        REQUIRE(test_mode((CfdBsrK3ReuseMode)m, 0) == 0);
#if CFD_P12
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_POOL, CFD_K3_PUBLISH));
#if CFD_P12_LOAD
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED, 4096));
    REQUIRE(test_mode(CFD_K3_REUSE_SYM_CHECK, 579 | CFD_K3_EARLY_NEIGHBORS) == 0);
    REQUIRE(test_mode(CFD_K3_REUSE_SYM_FIXED, 611 | CFD_K3_EARLY_NEIGHBORS) == 0);
#else
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED, 2048));
#endif
#if CFD_P12_CD
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED, CFD_K3_D_8));
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED,
                 CFD_K3_D_OFFSET | CFD_K3_D_8 | CFD_K3_D_24));
    const unsigned a = CFD_K3_SVE_TAIL | CFD_K3_PUBLISH, d = a | CFD_K3_D_OFFSET;
#if CFD_P13
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED,
                 CFD_K3_TRN_PAIR | CFD_K3_NARROW_PAIR));
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED,
                 CFD_K3_NARROW_PAIR | CFD_K3_EARLY_LOAD));
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED,
                 CFD_K3_BANK_CLEAR | CFD_K3_ROLL));
#if CFD_P13_BCD
    const unsigned bcd = d | CFD_K3_STAGGER | CFD_K3_NARROW_PAIR | CFD_K3_ROLL;
    const unsigned c3 = CFD_K3_HINT_THREE | CFD_K3_HINT_FIRST;
#if CFD_P14
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED, bcd | CFD_K3_FAST_C3));
    for (unsigned t = 0; t <= 15; ++t) {
        unsigned schedule = bcd | CFD_K3_FAR_2 | c3 | CFD_K3_PACK_UT |
                            CFD_K3_FAST_C3 | (t << CFD_K3_T_SHIFT);
        REQUIRE(test_mode(CFD_K3_REUSE_SYM_FIXED, schedule) == 0);
        REQUIRE(test_mode(CFD_K3_REUSE_SYM_CHECK, schedule) == 0);
    }
#if CFD_P15
    unsigned direct = bcd | CFD_K3_PACK_UT | (8u << CFD_K3_T_SHIFT);
    REQUIRE(test_mode(CFD_K3_REUSE_SYM_FIXED, direct) == 0);
    REQUIRE(test_mode(CFD_K3_REUSE_SYM_CHECK, direct) == 0);
    puts("PHASE15_POOL_PASS");
#if CFD_P16
    REQUIRE(direct == CFD_K3_P16_BASE);
    for (unsigned mode = 1; mode <= 3; ++mode) {
        REQUIRE(test_mode(CFD_K3_REUSE_SYM_FIXED, direct | (mode << 27)) == 0);
        REQUIRE(test_mode(CFD_K3_REUSE_SYM_CHECK, direct | (mode << 27)) == 0);
    }
    puts("PHASE16_POOL_PASS");
#if CFD_P17
    REQUIRE(cfd_p17_can_scale((UINT32_MAX >> 3) + 1u));
    REQUIRE(!cfd_p17_can_scale((UINT32_MAX >> 3) + 2u));
    REQUIRE(!cfd_bsr_arm_k3_pool_create_p17(CFD_K3_REUSE_SYM_FIXED, 12));
    REQUIRE(!cfd_bsr_arm_k3_pool_create_p17(CFD_K3_REUSE_SYM_FIXED, 48));
    REQUIRE(!cfd_bsr_arm_k3_pool_create_p17(CFD_K3_REUSE_SYM_FIXED, 256));
#if CFD_P17_LEAN
    REQUIRE(!cfd_bsr_arm_k3_pool_create_p17(CFD_K3_REUSE_SYM_FIXED, 23));
    REQUIRE(test_pool(CFD_K3_REUSE_SYM_CHECK, CFD_K3_P16_BASE,
                cfd_bsr_arm_k3_pool_create_p17(CFD_K3_REUSE_SYM_CHECK, 21)) == 0);
    REQUIRE(test_pool(CFD_K3_REUSE_SYM_FIXED, CFD_K3_P16_BASE,
                cfd_bsr_arm_k3_pool_create_p17(CFD_K3_REUSE_SYM_FIXED, 21)) == 0);
    puts("PHASE17B_POOL_PASS");
#else
    REQUIRE(test_pool(CFD_K3_REUSE_SYM_CHECK, CFD_K3_P16_BASE,
                cfd_bsr_arm_k3_pool_create_p17(CFD_K3_REUSE_SYM_CHECK, 215)) == 0);
    REQUIRE(test_pool(CFD_K3_REUSE_SYM_FIXED, CFD_K3_P16_BASE,
                cfd_bsr_arm_k3_pool_create_p17(CFD_K3_REUSE_SYM_FIXED, 43)) == 0);
#endif
    puts("PHASE17_RANGE_PASS");
#endif
#endif
#endif
    puts("PHASE14_POOL_PASS");
#endif
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED, bcd | c3));
    REQUIRE(!cfd_bsr_arm_k3_pool_create_scheduled(CFD_K3_REUSE_SYM_FIXED, CFD_K3_PACK_UT));
    const unsigned extras[] = {CFD_K3_PACK_UT, CFD_K3_HINT_FIRST, CFD_K3_HINT_THREE,
        c3, CFD_K3_F1_FULL, CFD_K3_F1_SPLIT, CFD_K3_F1_LAYER, CFD_K3_F1_256,
        CFD_K3_F1_512, CFD_K3_PACK_UT | c3 | CFD_K3_F1_LAYER};
    for (size_t k = 0; k < sizeof(extras)/sizeof(extras[0]); ++k) {
        REQUIRE(test_mode(CFD_K3_REUSE_SYM_FIXED, bcd | CFD_K3_FAR_2 | extras[k]) == 0);
        REQUIRE(test_mode(CFD_K3_REUSE_SYM_CHECK, bcd | CFD_K3_FAR_2 | extras[k]) == 0);
    }
#endif
    const unsigned formats[] = {0, CFD_K3_TRN_PAIR, CFD_K3_NARROW_PAIR};
    const unsigned pipes[] = {0, CFD_K3_ROLL, CFD_K3_BANK_CLEAR};
    for (unsigned i = 0; i < 3; ++i)
        for (unsigned j = 0; j < 3; ++j) {
            unsigned f = d | CFD_K3_STAGGER | formats[i] | pipes[j];
            REQUIRE(test_mode(CFD_K3_REUSE_SYM_FIXED, f) == 0);
            REQUIRE(test_mode(CFD_K3_REUSE_SYM_CHECK, f | CFD_K3_FAR_2) == 0);
        }
#endif
    const unsigned variants[] = {
        a | CFD_K3_FAR_1, a | CFD_K3_FAR_2, a | CFD_K3_FAR_4, a | CFD_K3_V2_CONTROL,
        d, d | CFD_K3_D_8, d | CFD_K3_D_24, d | CFD_K3_STAGGER,
        d | CFD_K3_STAGGER | CFD_K3_FAR_2, CFD_K3_D_OFFSET | CFD_K3_FAR_2
    };
    for (size_t i = 0; i < sizeof(variants)/sizeof(variants[0]); ++i) {
        REQUIRE(test_mode(CFD_K3_REUSE_SYM_FIXED, variants[i]) == 0);
        REQUIRE(test_mode(CFD_K3_REUSE_SYM_CHECK, variants[i]) == 0);
    }
#endif
    for (unsigned s = 1; s <= 15; ++s) {
        REQUIRE(test_mode(CFD_K3_REUSE_SYM_FIXED, s) == 0);
        REQUIRE(test_mode(CFD_K3_REUSE_SYM_CHECK, s) == 0);
    }
#endif
#if CFD_P13_BCD
    puts("PHASE13_BCD_PASS");
#endif
    puts("K3_POOL_SYMBOLIC_REUSE_PASS");
    return 0;
}

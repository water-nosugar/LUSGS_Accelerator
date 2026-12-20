// SPDX-License-Identifier: BSD-3-Clause
// Phase 11: Workspace pool reuse (R1) and fixed-topology Symbolic Prepare reuse (R2/R3)
// built directly on top of the 9C1 (sme-p8d-g-a1-a2-b1-c1) kernel.
// Preserves exact 9C1 numerics, FP64 pivoting, FP32 overflow detection + FP64 retry,
// dynamic arena growth, topology change detection, and --tol 1e-6 compatibility.

#if defined(CFD_SME_P8) && CFD_SME_P8 == P8_DIRECT_G && CFD_P9_C1 && !CFD_P9_C2 && !CFD_P9_D && !CFD_P10 && !CFD_P10D && defined(CFD_BSR_WARM_PREPARE)

#if CFD_P12
_Static_assert(sizeof(SmeTailSource) == 8 && offsetof(SmeTailSource, slot) == 4,
               "SVE tail descriptor layout");
extern int sve_p12_pack_tails(void *, const SmeTailSource *, size_t,
                              const double *, const double *);
#endif

#if CFD_P17_DIAG
#include "cfd_bsr_sme_p17_pmu.inc"
#endif

#if CFD_P19
#include "cfd_bsr_sme_p19.h"
#endif
#if CFD_P21
#include "cfd_bsr_p21.h"
#endif
#if P22_PMU
#include "cfd_bsr_sme_p22_pmu.inc"
#endif
struct CfdBsrArmK3Pool {
#if P22_LATE
    float *rinv;
    int raw_ready;
#if P22_LATE >= 3
    uint32_t *disabled_deg;
#endif
#endif
#if P22_TILE
    int first_done;
#endif
#if CFD_P21
    P21Producer *producer;
#endif
#if CFD_P19
    P19Plan three[2];
#endif
#if CFD_P12
    unsigned schedule;
#if CFD_P17
    unsigned p17_flags;
#endif
#if CFD_P14
    uint64_t hint_ticks;
#endif
    SmeP12Transform *transform;
#endif
    CfdBsrK3ReuseMode mode;
    int valid;                  /* 1 if cached symbolic layout in `ctx` is populated */
    uint64_t cached_epoch;
    size_t cached_levels;
    int cached_has_dslots, cached_has_lslots, cached_has_uslots;

    /* Persistent pre-mapped 2 MiB THP arena (reused by R1, R2, R3). */
    void *arena;
    size_t arena_capacity;

    /* Reusable host scratch buffers for Plan / Index (avoids malloc/free churn in R1). */
    uint32_t *plan_buf;
    size_t plan_buf_words;
    uint32_t *lvl_meta;
    size_t lvl_meta_words;
    uint32_t *heap_slots;
    size_t heap_slots_words;

    /* Persistent symbolic state for R2 (SYM_CHECK) and R3 (SYM_FIXED). */
    CfdBsrArm ctx;
    CfdBsrTopology *topology;   /* Allocated only in R2 (SYM_CHECK) */
    SmeTailSource *tails;
#if CFD_P16
    uint32_t *tiles;
    size_t tile_capacity, tile_count, tile_stride, tile_rows;
#endif
    size_t tails_cap;
    size_t lower_tail_edges, upper_tail_edges;
    SmeP6LuLevelsArgs lv;
    size_t symbolic_bytes;      /* Symbolic payload including slots in the arena */
    size_t arena_sym_slots_bytes; /* Persistent slots placed inside THP arena in R2/R3 */
};

static int
p11_ensure_u32(uint32_t **buf, size_t *cap, size_t need)
{
    if (need <= *cap)
        return 1;
    uint32_t *p = realloc(*buf, need * sizeof(uint32_t));
    if (!p)
        return 0;
    *buf = p;
    *cap = need;
    return 1;
}

static int
p11_ensure_arena(CfdBsrArmK3Pool *pool, size_t need, unsigned *reused)
{
    if (pool->arena && need <= pool->arena_capacity) {
        *reused = 1;
        return 1;
    }
    *reused = 0;
    void *mem = map_workspace(need, 1);
    if (mem == MAP_FAILED)
        return 0;
#ifdef MADV_HUGEPAGE
    (void)madvise(mem, need, MADV_HUGEPAGE);
#endif
    if (pool->arena)
        munmap(pool->arena, pool->arena_capacity);
    pool->arena = mem;
    pool->arena_capacity = need;
    return 1;
}

CfdBsrArmK3Pool *
cfd_bsr_arm_k3_pool_create(CfdBsrK3ReuseMode mode)
{
    if (mode < CFD_K3_REUSE_NONE || mode > CFD_K3_REUSE_SYM_FIXED)
        return NULL;
    CfdBsrArmK3Pool *pool = calloc(1, sizeof(*pool));
    if (!pool)
        return NULL;
    pool->mode = mode;
#if CFD_P12
    pool->transform = sme_p8_transform_g;
#endif
    return pool;
}

#if CFD_P12
CfdBsrArmK3Pool *
cfd_bsr_arm_k3_pool_create_scheduled(CfdBsrK3ReuseMode mode, unsigned schedule)
{
    unsigned allowed = CFD_K3_SVE_TAIL | CFD_K3_PUBLISH | CFD_K3_EARLY_LOAD | CFD_K3_LATE_STORE;
#if CFD_P12_CD
#if CFD_P12_LOAD
    allowed |= CFD_K3_EARLY_NEIGHBORS;
#endif
#if CFD_P13
    const unsigned formats = CFD_K3_TRN_PAIR | CFD_K3_NARROW_PAIR;
    const unsigned pipeline = CFD_K3_ROLL | CFD_K3_BANK_CLEAR;
    allowed |= formats | pipeline;
#if CFD_P13_BCD
    const unsigned hints = CFD_K3_HINT_FIRST | CFD_K3_HINT_THREE;
    const unsigned bcd = CFD_K3_PACK_UT | hints | CFD_K3_F1_MASK;
    allowed |= bcd;
#if CFD_P14
    allowed |= CFD_K3_T_MASK | CFD_K3_FAST_C3;
#if CFD_P16
    const unsigned tiled = CFD_K3_TILE_MASK | CFD_K3_TILE_SIZE_MASK;
    allowed |= tiled;
    if ((schedule & tiled) && (!(schedule & CFD_K3_TILE_MASK) ||
                                (schedule & ~tiled) != CFD_K3_P16_BASE))
        return NULL;
#endif
    unsigned transform_id = (schedule & CFD_K3_T_MASK) >> CFD_K3_T_SHIFT;
    if (transform_id >= sizeof(p14_variants)/sizeof(*p14_variants) ||
        (transform_id && !(schedule & CFD_K3_NARROW_PAIR)) ||
        ((schedule & CFD_K3_FAST_C3) && (schedule & hints) != hints))
        return NULL;
#endif
    if ((schedule & bcd) && (!(schedule & formats) || !(schedule & CFD_K3_ROLL) ||
        ((schedule & hints) && (schedule & CFD_K3_FAR_MASK) != CFD_K3_FAR_2) ||
        (schedule & CFD_K3_F1_MASK) > CFD_K3_F1_512))
        return NULL;
#endif
    if ((schedule & formats) == formats || (schedule & pipeline) == pipeline ||
        ((schedule & formats) && (schedule & (CFD_K3_EARLY_LOAD | CFD_K3_LATE_STORE))))
        return NULL;
#endif
    const unsigned distances = CFD_K3_D_8 | CFD_K3_D_24;
    allowed |= CFD_K3_FAR_MASK | CFD_K3_D_OFFSET | distances | CFD_K3_STAGGER | CFD_K3_V2_CONTROL;
    if (((schedule & (distances | CFD_K3_STAGGER)) && !(schedule & CFD_K3_D_OFFSET)) ||
        ((schedule & CFD_K3_D_OFFSET) && (schedule & CFD_K3_V2_CONTROL)) ||
        (schedule & distances) == distances)
        return NULL;
#endif
    if ((schedule & ~allowed) ||
        (schedule && mode != CFD_K3_REUSE_SYM_FIXED && mode != CFD_K3_REUSE_SYM_CHECK))
        return NULL;
    CfdBsrArmK3Pool *pool = cfd_bsr_arm_k3_pool_create(mode);
    if (!pool)
        return NULL;
    pool->schedule = schedule;
#if CFD_P13
    if (schedule & CFD_K3_TRN_PAIR) pool->transform = sme_p13_trn;
    if (schedule & CFD_K3_NARROW_PAIR) pool->transform = sme_p13_narrow;
#if CFD_P14
    if (transform_id) pool->transform = p14_variants[transform_id];
#endif
#endif
    switch (schedule & (CFD_K3_EARLY_LOAD | CFD_K3_LATE_STORE)) {
      case CFD_K3_EARLY_LOAD: pool->transform = sme_p12_load; break;
      case CFD_K3_LATE_STORE: pool->transform = sme_p12_store; break;
      case CFD_K3_EARLY_LOAD | CFD_K3_LATE_STORE: pool->transform = sme_p12_both; break;
    }
    return pool;
}
#endif

#if CFD_P17
CfdBsrArmK3Pool *
cfd_bsr_arm_k3_pool_create_p17(CfdBsrK3ReuseMode mode, unsigned policy)
{
#if CFD_P17_LEAN
    if ((policy & ~1u) != 20) return NULL;
#endif
    if (policy > 255 || ((policy >> 2) & 3) == 3 || ((policy >> 4) & 3) == 3)
        return NULL;
#ifndef P22_SIZE
#define P22_SIZE 1
#endif
    CfdBsrArmK3Pool *pool = cfd_bsr_arm_k3_pool_create_scheduled(
        mode, CFD_K3_P16_BASE | CFD_K3_TILE_ROLL | (P22_SIZE << CFD_K3_TILE_SIZE_SHIFT));
    if (pool)
        pool->p17_flags = (1u << P17_ACTIVE_BIT) | (policy << P17_SHIFT);
    return pool;
}
#endif

void
cfd_bsr_arm_k3_pool_invalidate(CfdBsrArmK3Pool *pool)
{
    if (!pool)
        return;
    pool->valid = 0;
    free(pool->topology);
    pool->topology = NULL;
    pool->symbolic_bytes = 0;
    pool->arena_sym_slots_bytes = 0;
}

void
cfd_bsr_arm_k3_pool_free(CfdBsrArmK3Pool *pool)
{
    if (!pool)
        return;
    if (pool->arena)
        munmap(pool->arena, pool->arena_capacity);
    free(pool->plan_buf);
    free(pool->lvl_meta);
    free(pool->heap_slots);
    free(pool->topology);
    free(pool->tails);
#if CFD_P19
    for (int u=0;u<2;++u) p19_free(pool->three+u);
#endif
#if CFD_P16
    free(pool->tiles);
#endif
    free(pool);
}

static int
p11_header_matches(const CfdBsrArmK3Pool *pool, const CfdBsr *a, uint64_t epoch)
{
    if (!pool->valid)
        return 0;
    const CfdBsrArm *p = &pool->ctx;
    if (pool->mode == CFD_K3_REUSE_SYM_FIXED && pool->cached_epoch != epoch)
        return 0;
    return a->cells == p->cells &&
           a->levels == pool->cached_levels &&
           a->lower.row_ptr[a->cells] == p->lower_blocks &&
           a->upper.row_ptr[a->cells] == p->upper_blocks &&
           (a->diagonal_slots != NULL) == pool->cached_has_dslots &&
           (a->lower.slots != NULL) == pool->cached_has_lslots &&
           (a->upper.slots != NULL) == pool->cached_has_uslots;
}

/* Fallback clean FP64 solve when FP32 overflow/non-finite occurs on a step.
 * Leaves the cached FP32 pool/symbolic plan completely untouched for future steps. */
static CfdBsrStatus
p11_fp64_fallback(const CfdBsr *a, const double *rhs, double *x,
                  CfdBsrFactorReport *factor, CfdBsrSolveReport *solve,
                  uint64_t *prep_ticks_acc, uint64_t *solve_ticks_out,
                  uint64_t t_before_fp64)
{
    CfdBsrArm *fp64 = NULL;
    int status = prepare_p34(a, &fp64, factor, 0, 0, NULL, NULL);
    uint64_t t_mid = read_cntvct();
    *prep_ticks_acc += (t_mid - t_before_fp64);
    if (status != 1) {
        cfd_bsr_arm_free(fp64);
        return CFD_BSR_NONFINITE;
    }
    CfdBsrStatus rc = cfd_bsr_arm_p34_solve(fp64, a, NULL, rhs, x, -1.0, 3, solve);
    uint64_t t_end = read_cntvct();
    *solve_ticks_out = t_end - t_mid;
    cfd_bsr_arm_free(fp64);
    return rc;
}

#if CFD_P12_CD
/* The two maps have been copied to the arena. Keep offsets (never addresses)
 * in the first cells words of plan_buf until the next symbolic rebuild. */
static void
p12_diagonal_plan(CfdBsrArm *p, const CfdBsr *a, uint32_t *offset, unsigned flags)
{
    if (flags & CFD_K3_V2_CONTROL)
        p->inverse = sve_p6_factor_inv8_gather_v2;
    if (!(flags & CFD_K3_D_OFFSET))
        return;
    for (size_t i = 0; i < p->cells; ++i) {
        uint32_t orig = p->inner_to_orig[i];
        uint32_t slot = a->diagonal_slots ? a->diagonal_slots[orig] : orig;
        if (slot > UINT32_MAX / (B * sizeof(double)))
            return; /* Keep the original gather for the entire matrix. */
        offset[i] = slot * (B * sizeof(double));
    }
    p->d_offsets = offset;
    p->inverse = (flags & CFD_K3_STAGGER) ? sve_p12_stagger :
                 (flags & CFD_K3_D_8) ? sve_p12_d8 :
                 (flags & CFD_K3_D_24) ? sve_p12_d24 : sve_p12_d16;
}

/* Two cache lines per issue slice, in physical traversal order. Only hint
 * vectors already produced at least two levels away. Skip index zero (also
 * used by SELL padding). Stamps deduplicate within each level and direction. */
static void
p12_hint_level(uint32_t *out, uint32_t *seen, uint32_t stamp, size_t count,
               const uint32_t *deg, const uint32_t *col, unsigned lead,
               size_t limit, int upper)
{
    for (size_t i = 0; i < count; ++i) {
        size_t width = 4 * (size_t)deg[i];
        if (i >= lead) {
            unsigned n = 0;
            for (size_t k = 0; k < width && n < 2; ++k) {
                uint32_t j = col[k];
                if (!j || (upper ? j < limit : j >= limit) || seen[j] == stamp)
                    continue;
                seen[j] = stamp;
                out[2 * (i - lead) + n++] = j * P34_STRIDE;
            }
        }
        col += width;
    }
}
#endif

#if CFD_P13_BCD
#include "cfd_bsr_sme_p13_windows.inc"
#if CFD_P16
#if CFD_P18
#include "cfd_bsr_sme_p18.inc"
#endif
#include "cfd_bsr_sme_p16_tiles.inc"
#if CFD_P21
void p21_bind(CfdBsrArmK3Pool *pool, P21Producer *producer, unsigned shift)
{
    pool->producer = producer;
    if (shift > 2) abort();
    pool->schedule = (pool->schedule & ~CFD_K3_TILE_SIZE_MASK) | (shift << CFD_K3_TILE_SIZE_SHIFT);
    cfd_bsr_arm_k3_pool_invalidate(pool);
}
#endif
#endif
#endif

/* Full 9C1 symbolic + numeric prepare inside pool's reusable arena.
 * If keep_symbolic != 0, persists sym_slots inside the THP arena, saves tails &
 * level_meta, and (for R2) saves topology copy for future memcmp checks. */
static int
p11_build_and_prepare(CfdBsrArmK3Pool *pool, const CfdBsr *a, const double *rhs,
                      uint64_t epoch, int keep_symbolic,
                      CfdBsrFactorReport *report, unsigned *arena_reused,
                      uint64_t *t_plan, uint64_t *t_arena, uint64_t *t_inv,
                      uint64_t *t_idx, uint64_t *t_xfm, uint64_t *t_val)
{
    *report = cfd_bsr_factor_report();
    pool->valid = 0;
    uint64_t stage_start = read_cntvct();

    const unsigned long required = HWCAP2_SME | HWCAP2_SME_F64F64 | HWCAP2_SME_FA64;
    if ((getauxval(AT_HWCAP2) & required) != required)
        return 0;
    size_t lanes = cfd_bsr_sme_lanes();
    if (lanes != 8)
        return 0;

    const size_t cells = a->cells;
    const size_t plan_cap = cells / 4;
    const size_t plan_words = 2 * cells + 2 * plan_cap;
    if (!p11_ensure_u32(&pool->plan_buf, &pool->plan_buf_words, plan_words))
        return 0;

    uint32_t *inner_to_orig = pool->plan_buf;
    uint32_t *orig_to_inner = inner_to_orig + cells;

    size_t total_slices = 0, total_tail_cells = 0;
    size_t l_slice_edges = 0, u_slice_edges = 0;
    size_t l_tail_edges = 0, u_tail_edges = 0;

    for (size_t lvl = 0; lvl < a->levels; ++lvl) {
        const size_t begin = a->level_ptr[lvl];
        const size_t end = a->level_ptr[lvl + 1];
        const size_t len = end - begin;
        uint32_t counts[256] = {0};
        for (size_t orig = begin; orig < end; ++orig) {
            uint32_t ld = a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
            size_t u_pr = cells - 1 - orig;
            uint32_t ud = a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
            if (ld > 15) ld = 15;
            if (ud > 15) ud = 15;
            counts[(ld << 4) | ud]++;
        }
        uint32_t pos[256];
        uint32_t acc = (uint32_t)begin;
        for (unsigned b = 0; b < 256; ++b) {
            pos[b] = acc;
            acc += counts[b];
        }
        for (size_t orig = begin; orig < end; ++orig) {
            uint32_t ld = a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
            size_t u_pr = cells - 1 - orig;
            uint32_t ud = a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
            if (ld > 15) ld = 15;
            if (ud > 15) ud = 15;
            uint32_t dst = pos[(ld << 4) | ud]++;
            inner_to_orig[dst] = (uint32_t)orig;
            orig_to_inner[orig] = dst;
        }
        const size_t n_sl = len / 4;
        const size_t rem = len % 4;
        total_slices += n_sl;
        total_tail_cells += rem;
        for (size_t s = 0; s < n_sl; ++s) {
            uint32_t lmax = 0, umax = 0;
            for (size_t q = 0; q < 4; ++q) {
                uint32_t orig = inner_to_orig[begin + 4 * s + q];
                uint32_t ld = a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
                size_t u_pr = cells - 1 - orig;
                uint32_t ud = a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
                if (ld > lmax) lmax = ld;
                if (ud > umax) umax = ud;
            }
            orig_to_inner[cells + total_slices - n_sl + s] = lmax;
            orig_to_inner[cells + 2 * plan_cap - total_slices + s] = umax;
            l_slice_edges += lmax;
            u_slice_edges += umax;
        }
        for (size_t q = 0; q < rem; ++q) {
            uint32_t orig = inner_to_orig[begin + 4 * n_sl + q];
            size_t u_pr = cells - 1 - orig;
            l_tail_edges += a->lower.row_ptr[orig + 1] - a->lower.row_ptr[orig];
            u_tail_edges += a->upper.row_ptr[u_pr + 1] - a->upper.row_ptr[u_pr];
        }
    }

#if CFD_P14
    size_t guard = 4;
    unsigned tid = (pool->schedule & CFD_K3_T_MASK) >> CFD_K3_T_SHIFT;
    if ((tid >= 2 && tid <= 5) || tid >= 8) guard = 32;
    const size_t lower_slot_count = 4 * l_slice_edges + guard;
    const size_t upper_slot_count = 4 * u_slice_edges + guard;
#else
    const size_t lower_slot_count = 4 * l_slice_edges + 4;
    const size_t upper_slot_count = 4 * u_slice_edges + 4;
#endif
    const size_t sz_dinv = align_up(cells * B * sizeof(double), 64);
    const size_t sz_vecs = cells == 1 ? 128 : cells * P34_STRIDE;
    const size_t sz_map = align_up(cells * sizeof(uint32_t), 64);
    const size_t sz_sdeg = align_up((total_slices + 1) * sizeof(uint32_t), 64);
#if CFD_P15
    // Both sides can look ahead by 12 groups of 4 uint32_t indices.
    enum { col_guard = 48 };
#else
    enum { col_guard = 4 };
#endif
    const size_t sz_lcol = align_up((4 * l_slice_edges + col_guard) * sizeof(uint32_t), 64);
    const size_t sz_ucol = align_up((4 * u_slice_edges + col_guard) * sizeof(uint32_t), 64);
#if CFD_P19
    const size_t sz_lblk=0, sz_ublk=0;
#else
    const size_t sz_lblk = align_up((4 * l_slice_edges + 1) * B * sizeof(float), 64);
    const size_t sz_ublk = align_up((4 * u_slice_edges + 1) * B * sizeof(float), 64);
#endif
    const size_t sz_trow = align_up((total_tail_cells + 1) * sizeof(uint32_t), 64);
    const size_t sz_ltcol = align_up((l_tail_edges + 1) * sizeof(uint32_t), 64);
    const size_t sz_utcol = align_up((u_tail_edges + 1) * sizeof(uint32_t), 64);
    const size_t sz_ltblk = align_up((l_tail_edges + 1) * B * sizeof(float), 64);
    const size_t sz_utblk = align_up((u_tail_edges + 1) * B * sizeof(float), 64);
    /* In R2/R3, place persistent source slots inside the same 2 MiB THP arena! */
    const size_t sz_sym_slots = keep_symbolic ?
        align_up((lower_slot_count + upper_slot_count) * sizeof(uint32_t), 64) : 0;

    const size_t total = align_up(
#if P22_LATE
#if P22_LATE >= 3
        sz_sdeg +
#endif
        align_up(cells*B*sizeof(float),64) +
#endif
        sz_dinv + sz_vecs + sz_map +
        2 * sz_sdeg + sz_lcol + sz_ucol + sz_lblk + sz_ublk +
        2 * sz_trow + sz_ltcol + sz_utcol + sz_ltblk + sz_utblk +
        sz_sym_slots, P8_HUGE);

    uint64_t now = read_cntvct();
    *t_plan += now - stage_start;
    stage_start = now;

    if (!p11_ensure_arena(pool, total, arena_reused))
        return 0;

    CfdBsrArm *p = &pool->ctx;
    memset(p, 0, sizeof(*p));
    p->lanes = lanes;
    p->fp32 = 1;
    p->once = P8_DIRECT_G;
#if CFD_P12
#if CFD_P13
    if (pool->schedule & (CFD_K3_TRN_PAIR | CFD_K3_NARROW_PAIR))
        p->p13_flags |= 1u << P13_PAIR_BIT;
#if CFD_P13_BCD
    if (pool->schedule & CFD_K3_PACK_UT)
        p->p13_flags |= 1u << P13_PACK_BIT;
#endif
    if (pool->schedule & CFD_K3_ROLL)
        p->p13_flags |= 1u << P13_ROLL_BIT;
    if (pool->schedule & CFD_K3_BANK_CLEAR)
        p->p13_flags |= 1u << P13_CLEAR_BIT;
#endif
    p->publish_final = !!(pool->schedule & CFD_K3_PUBLISH);
#endif
#if CFD_P17
    p->p13_flags |= pool->p17_flags;
    if (!cfd_p17_can_scale(cells))
        p->p13_flags &= ~(1u << P17_SHIFT);
    const unsigned sell_shift = (p->p13_flags & (1u << P17_SHIFT)) ? 3 : 0;
#endif
    p->cells = cells;
    p->lower_blocks = a->lower.row_ptr[cells];
    p->upper_blocks = a->upper.row_ptr[cells];
    p->l_padded_blocks = 4 * l_slice_edges + l_tail_edges;
    p->u_padded_blocks = 4 * u_slice_edges + u_tail_edges;
    p->arena = pool->arena;
    p->arena_bytes = pool->arena_capacity;
    p->vector_bytes = sz_vecs;

    unsigned char *cur = pool->arena;
#if P22_LATE
#if P22_LATE >= 3
    pool->disabled_deg=(uint32_t *)(void *)cur;
    memset(cur,0,sz_sdeg);
    cur+=sz_sdeg;
#endif
    pool->rinv=(float *)(void *)cur;
    cur+=align_up(cells*B*sizeof(float),64);
#endif
    p->dinv = (double *)cur; cur += sz_dinv;
    p->v_rhs = (double *)cur;
    p->v_x = p->v_y = p->v_dq = p->v_rhs;
    p->v_neg_z = p->dinv + cells * P34_STRIDE_LANES;
    cur += sz_vecs;

    p->inner_to_orig = (uint32_t *)cur; cur += sz_map;
    p->orig_to_inner = (uint32_t *)p->v_rhs;
    memcpy(p->inner_to_orig, inner_to_orig, cells * sizeof(uint32_t));
    memcpy(p->orig_to_inner, orig_to_inner, cells * sizeof(uint32_t));

    p->l_slice_deg = (uint32_t *)cur; cur += sz_sdeg;
    p->u_slice_deg = (uint32_t *)cur; cur += sz_sdeg;
    memcpy(p->l_slice_deg, orig_to_inner + cells, total_slices * sizeof(uint32_t));
    memcpy(p->u_slice_deg, orig_to_inner + cells + 2 * plan_cap - total_slices,
           total_slices * sizeof(uint32_t));

    p->l_slice_col = (uint32_t *)cur; cur += sz_lcol;
    p->u_slice_col = (uint32_t *)cur; cur += sz_ucol;
#if CFD_P15
    memset(p->l_slice_col + 4*l_slice_edges, 0, col_guard*sizeof(uint32_t));
    memset(p->u_slice_col + 4*u_slice_edges, 0, col_guard*sizeof(uint32_t));
#endif
    p->l_slice_blk = (double *)cur;   cur += sz_lblk;
    p->u_slice_blk = (double *)cur;   cur += sz_ublk;
    p->l_tail_row  = (uint32_t *)cur; cur += sz_trow;
    p->u_tail_row  = (uint32_t *)cur; cur += sz_trow;
    p->l_tail_col  = (uint32_t *)cur; cur += sz_ltcol;
    p->u_tail_col  = (uint32_t *)cur; cur += sz_utcol;
    p->l_tail_blk  = (double *)cur;   cur += sz_ltblk;
    p->u_tail_blk  = (double *)cur;   cur += sz_utblk;
    uint32_t *arena_sym_slots = sz_sym_slots ? (uint32_t *)cur : NULL;
    cur += sz_sym_slots;
#if CFD_P12_CD
    p12_diagonal_plan(p, a, inner_to_orig, pool->schedule);
#if CFD_P12_LOAD
    p->early_neighbors = !!(pool->schedule & CFD_K3_EARLY_NEIGHBORS);
#endif
#endif

    now = read_cntvct();
    *t_arena += now - stage_start;
    stage_start = now;

#if CFD_P21
    if (!pool->producer)
#endif
    if (!prepare_inverse(a, p, report))
        return 0;

    now = read_cntvct();
    *t_inv += now - stage_start;
    stage_start = now;

    /* Index + source slots + tail blocks. */
    const size_t slot_words = lower_slot_count + upper_slot_count;
    uint32_t *slots = NULL;
    if (keep_symbolic) {
        slots = arena_sym_slots;
    } else if (slot_words * sizeof(uint32_t) <= sz_vecs - sz_map) {
        slots = (uint32_t *)((unsigned char *)p->v_rhs + sz_map);
    } else {
        if (!p11_ensure_u32(&pool->heap_slots, &pool->heap_slots_words, slot_words))
            return 0;
        slots = pool->heap_slots;
    }
    uint32_t *l_eslots = slots;
    uint32_t *u_eslots = slots + lower_slot_count;
#if CFD_P14
    if (guard > 4) {
        memset(l_eslots + 4*l_slice_edges, 0xff, guard*sizeof(*slots));
        memset(u_eslots + 4*u_slice_edges, 0xff, guard*sizeof(*slots));
    }
#endif

#if CFD_P13_BCD
    size_t meta_arrays = 5;
    if (pool->schedule & CFD_K3_F1_MASK) ++meta_arrays;
#else
    enum { meta_arrays = 5 };
#endif
    if (!p11_ensure_u32(&pool->lvl_meta, &pool->lvl_meta_words, meta_arrays * a->levels))
        return 0;
    uint32_t *p6d_ns = pool->lvl_meta;
    uint32_t *p6d_ls = p6d_ns + a->levels;
    uint32_t *p6d_us = p6d_ls + a->levels;
    uint32_t *p6d_le = p6d_us + a->levels;
    uint32_t *p6d_ue = p6d_le + a->levels;

    const size_t n_tails = l_tail_edges + u_tail_edges;
    if (keep_symbolic && n_tails > pool->tails_cap) {
        SmeTailSource *nt = realloc(pool->tails, n_tails * sizeof(*nt));
        if (!nt)
            return 0;
        pool->tails = nt;
        pool->tails_cap = n_tails;
    }

    size_t upper_end = 4 * u_slice_edges;
    size_t l_si = 0, l_ep = 0, l_ti = 0, l_tep = 0;
    p->l_tail_row[0] = 0;
    int tail_finite = 1;
    for (size_t lvl = 0; lvl < a->levels; ++lvl) {
        const size_t begin = a->level_ptr[lvl];
        const size_t end = a->level_ptr[lvl + 1];
        const size_t len = end - begin;
        const size_t n_sl = len / 4;
        const size_t us = total_slices - l_si - n_sl;
        p6d_ns[lvl] = (uint32_t)n_sl;
        p6d_ls[lvl] = (uint32_t)l_si;
        p6d_le[lvl] = (uint32_t)l_ep;
        for (size_t i = 0; i < n_sl; ++i)
            upper_end -= 4 * (size_t)p->u_slice_deg[us + i];
        size_t ue = upper_end;
        p6d_us[lvl] = (uint32_t)us;
        p6d_ue[lvl] = (uint32_t)ue;
        for (size_t i = 0; i < n_sl; ++i, ++l_si) {
            uint32_t lb[4], ub[4], ln[4], un[4];
            const uint32_t ld = p->l_slice_deg[l_si], ud = p->u_slice_deg[us + i];
            for (unsigned q = 0; q < 4; ++q) {
                size_t row = p->inner_to_orig[begin + 4 * i + q];
                size_t rev = cells - 1 - row;
                lb[q] = a->lower.row_ptr[row];
                ub[q] = a->upper.row_ptr[rev];
                ln[q] = a->lower.row_ptr[row + 1] - lb[q];
                un[q] = a->upper.row_ptr[rev + 1] - ub[q];
            }
#if CFD_P17
            p9_slots_scaled(sell_shift, &a->lower, p->orig_to_inner, lb, ln, ld,
                     p->l_slice_col + l_ep, l_eslots + l_ep);
            p9_slots_scaled(sell_shift, &a->upper, p->orig_to_inner, ub, un, ud,
                     p->u_slice_col + ue, u_eslots + ue);
#else
            p9_slots(&a->lower, p->orig_to_inner, lb, ln, ld,
                     p->l_slice_col + l_ep, l_eslots + l_ep);
            p9_slots(&a->upper, p->orig_to_inner, ub, un, ud,
                     p->u_slice_col + ue, u_eslots + ue);
#endif
#if CFD_P17_AUDIT
            // Independently decode the actual plan, including padded slots.
            for (unsigned side = 0; side < 2; ++side) {
                const CfdBsrTriangle *tri = side ? &a->upper : &a->lower;
                const uint32_t *col = side ? p->u_slice_col + ue : p->l_slice_col + l_ep;
                const uint32_t *slot = side ? u_eslots + ue : l_eslots + l_ep;
                for (size_t j = 0; j < 4u * (size_t)(side ? ud : ld); ++j) {
                    size_t row = p->inner_to_orig[begin + 4*i + j%4];
                    if (side) row = cells - 1 - row;
                    size_t k = tri->row_ptr[row] + j/4;
                    int pad = k >= tri->row_ptr[row+1];
                    uint64_t decoded = pad ? 0 : p->orig_to_inner[tri->columns[k]];
                    if (col[j] != (decoded << sell_shift) ||
                        slot[j] != (pad ? UINT32_MAX : tri->slots ? tri->slots[k] : k))
                        abort();
                }
            }
#endif
            l_ep += 4 * (size_t)ld;
            ue += 4 * (size_t)ud;
        }
        for (size_t c = begin + 4 * n_sl; c < end; ++c) {
            uint32_t orig = p->inner_to_orig[c];
            for (uint32_t ep = a->lower.row_ptr[orig]; ep < a->lower.row_ptr[orig + 1]; ++ep) {
                p->l_tail_col[l_tep] = p->orig_to_inner[a->lower.columns[ep]];
                size_t slot = a->lower.slots ? (size_t)a->lower.slots[ep] : (size_t)ep;
                if (keep_symbolic)
                    pool->tails[l_tep] = (SmeTailSource){(uint32_t)c, (uint32_t)slot};
#if CFD_P21
                if (!pool->producer)
#endif
                tail_finite &= pack_tail_block(p->l_tail_blk, l_tep, p->dinv + B * c,
                                               a->lower.blocks + B * slot, 1);
                ++l_tep;
            }
            ++l_ti;
            p->l_tail_row[l_ti] = (uint32_t)l_tep;
        }
    }

    size_t u_ti = 0, u_tep = 0;
    p->u_tail_row[0] = 0;
    for (size_t lvl = a->levels; lvl-- > 0;) {
        const size_t begin = a->level_ptr[lvl];
        const size_t end = a->level_ptr[lvl + 1];
        const size_t n_sl = (end - begin) / 4;
        for (size_t c = begin + 4 * n_sl; c < end; ++c) {
            uint32_t orig = p->inner_to_orig[c];
            size_t u_pr = cells - 1 - orig;
            for (uint32_t ep = a->upper.row_ptr[u_pr]; ep < a->upper.row_ptr[u_pr + 1]; ++ep) {
                p->u_tail_col[u_tep] = p->orig_to_inner[a->upper.columns[ep]];
                size_t slot = a->upper.slots ? (size_t)a->upper.slots[ep] : (size_t)ep;
                if (keep_symbolic)
                    pool->tails[l_tail_edges + u_tep] = (SmeTailSource){(uint32_t)c, (uint32_t)slot};
#if CFD_P21
                if (!pool->producer)
#endif
                tail_finite &= pack_tail_block(p->u_tail_blk, u_tep, p->dinv + B * c,
                                               a->upper.blocks + B * slot, 1);
                ++u_tep;
            }
            ++u_ti;
            p->u_tail_row[u_ti] = (uint32_t)u_tep;
        }
    }

#if CFD_P17_AUDIT
    for (size_t j = 0; j < col_guard; ++j)
        if (p->l_slice_col[4*l_slice_edges+j] || p->u_slice_col[4*u_slice_edges+j])
            abort();
#endif
    /* Save symbolic descriptor & (for R2) topology copy inside index timing. */
    size_t sym_bytes = 0;
    if (keep_symbolic) {
        free(pool->topology);
        pool->topology = NULL;
        if (pool->mode == CFD_K3_REUSE_SYM_CHECK) {
            pool->topology = topology_copy(a);
            if (!pool->topology) {
                pool->valid = 0;
                return 0;
            }
            sym_bytes += sizeof(*pool->topology);
            for (size_t i = 0; i < TOPOLOGY_ARRAYS; ++i)
                sym_bytes += pool->topology->sizes[i] * sizeof(uint32_t);
        }
        pool->lower_tail_edges = l_tail_edges;
        pool->upper_tail_edges = u_tail_edges;
        pool->cached_epoch = epoch;
        pool->cached_levels = a->levels;
        pool->cached_has_dslots = (a->diagonal_slots != NULL);
        pool->cached_has_lslots = (a->lower.slots != NULL);
        pool->cached_has_uslots = (a->upper.slots != NULL);
        pool->arena_sym_slots_bytes = sz_sym_slots;
        sym_bytes += sz_sym_slots + meta_arrays * a->levels * sizeof(uint32_t) +
                     n_tails * sizeof(SmeTailSource);
#if CFD_P12_CD
        if (p->d_offsets)
            sym_bytes += cells * sizeof(uint32_t);
        unsigned far = pool->schedule & CFD_K3_FAR_MASK;
        if (far && total_slices && cells <= UINT32_MAX / P34_STRIDE) {
#if CFD_P14
            uint64_t hint_start = read_cntvct();
#endif
            const unsigned lead = far == CFD_K3_FAR_1 ? 1 : far == CFD_K3_FAR_2 ? 2 : 4;
            /* 4*total_slices <= cells. The temporary arena map is dead now. */
#if CFD_P13_BCD
            unsigned stride = 2;
            int first = !!(pool->schedule & CFD_K3_HINT_FIRST);
            if (pool->schedule & CFD_K3_HINT_THREE) {
                stride = 3;
                p->p13_flags |= 1u << P13_THREE_BIT;
            }
            if (2*stride*total_slices > plan_words - cells) return 0;
#else
            enum { stride = 2 };
#endif
            uint32_t *l = orig_to_inner, *u = l + stride * total_slices;
            uint32_t *seen = p->orig_to_inner;
            memset(seen, 0, cells * sizeof(*seen));
            memset(l, 0, 2 * stride * total_slices * sizeof(*l));
            for (size_t i = 0; i < a->levels; ++i) {
                size_t ls = p6d_ls[i], us = p6d_us[i];
#if CFD_P13_BCD
#if CFD_P14
                if (pool->schedule & CFD_K3_FAST_C3) {
                    if (i >= 2)
                        p14_hint_level(l+3*ls, seen, 2*i+1, p6d_ns[i], p->l_slice_deg+ls,
                                       p->l_slice_col+p6d_le[i], a->level_ptr[i-1], 0);
                    if (i+2 < a->levels)
                        p14_hint_level(u+3*us, seen, 2*i+2, p6d_ns[i], p->u_slice_deg+us,
                                       p->u_slice_col+p6d_ue[i], a->level_ptr[i+2], 1);
                    continue;
                }
#endif
                if (first || stride == 3) {
                    if (i >= 2)
                        p13_hint_level(l+stride*ls, seen, 2*i+1, p6d_ns[i], p->l_slice_deg+ls,
                                       p->l_slice_col+p6d_le[i], stride, a->level_ptr[i-1], 0, first);
                    if (i+2 < a->levels)
                        p13_hint_level(u+stride*us, seen, 2*i+2, p6d_ns[i], p->u_slice_deg+us,
                                       p->u_slice_col+p6d_ue[i], stride, a->level_ptr[i+2], 1, first);
                    continue;
                }
#endif
                if (i >= 2)
                    p12_hint_level(l + 2*ls, seen, 2*i+1, p6d_ns[i], p->l_slice_deg + ls,
                                   p->l_slice_col + p6d_le[i], lead, a->level_ptr[i-1], 0);
                if (i + 2 < a->levels)
                    p12_hint_level(u + 2*us, seen, 2*i+2, p6d_ns[i], p->u_slice_deg + us,
                                   p->u_slice_col + p6d_ue[i], lead, a->level_ptr[i+2], 1);
            }
            p->l_hints = l;
            p->u_hints = u;
            sym_bytes += 2 * stride * total_slices * sizeof(*l);
#if CFD_P14
            pool->hint_ticks = read_cntvct() - hint_start;
#endif
        }
#endif
#if CFD_P13_BCD
        if (pool->schedule & CFD_K3_F1_MASK)
            p13_windows(pool, a, l_ep);
#endif
#if CFD_P16
        if ((pool->schedule & CFD_K3_TILE_MASK) && !p16_plan(pool, a, total_tail_cells, &sym_bytes))
            return 0;
#endif
#if P22_OFF
        // T8 alone consumes the byte-offset stream. Padding and guards stay UINT32_MAX.
        for (unsigned u=0;u<2;++u) {
            uint32_t *off=u?u_eslots:l_eslots;
            size_t count=4*(u?u_slice_edges:l_slice_edges);
            for (size_t j=0;j<count;++j) {
                if (off[j]==UINT32_MAX) continue;
                if (off[j]>(UINT32_MAX-1)/(B*sizeof(double))) return 2;
                off[j]*=B*sizeof(double);
            }
        }
#endif
        pool->symbolic_bytes = sym_bytes;
    }

    now = read_cntvct();
    *t_idx += now - stage_start;
    stage_start = now;

    SmeP6LuLevelsArgs lv = {
        .levels = a->levels,
        .lvl_n_slices = p6d_ns,
        .lvl_l_slice = p6d_ls,
        .lvl_u_slice = p6d_us,
        .lvl_l_edge = p6d_le,
        .lvl_u_edge = p6d_ue,
        .l_scell = NULL,
        .l_deg = p->l_slice_deg,
        .u_deg = p->u_slice_deg,
        .dinv = p->dinv,
        .l_src_blk = a->lower.blocks,
        .u_src_blk = a->upper.blocks,
        .l_slots = l_eslots,
        .u_slots = u_eslots,
        .l_dst_blk = p->l_slice_blk,
        .u_dst_blk = p->u_slice_blk,
    };
    if (keep_symbolic) {
        pool->lv = lv;
        pool->valid = 1;
    }

#if CFD_P21
    // On a cold fused call the preceding work was symbolic only.
    if (pool->producer) {
        p->orig_to_inner = NULL;
        return p16_refresh(pool,a,rhs,report,t_inv,t_idx,t_xfm);
    }
#endif
    SmeP34SolveArgs args;
    fill_solve_args(&args, p, a);
    args.rhs = rhs;
    args.g = p->dinv;
#if CFD_P18 >= 2
#if CFD_P19
    for (unsigned u=0;u<2;++u) {
        if (!p19_build(pool,a,u,u?4*u_slice_edges:4*l_slice_edges)) {
            pool->valid=0;
            return 0;
        }
    }
#endif
    int p6_slices_finite = p18_refresh(pool,&lv,&args,p->inner_to_orig);
#elif CFD_P13_BCD
    int p6_slices_finite = p13_transform(pool, &lv, &args, tail_finite);
#elif CFD_P12
    int p6_slices_finite = pool->transform(&lv, &args, p->inner_to_orig);
#else
    int p6_slices_finite = sme_p8_transform_g(&lv, &args, p->inner_to_orig);
#endif
    p->orig_to_inner = NULL;

    now = read_cntvct();
    *t_xfm += now - stage_start;
    stage_start = now;

    int valid = p6_slices_finite && tail_finite;
    now = read_cntvct();
    *t_val += now - stage_start;
    return valid ? 1 : 2;
}

/* Fast numeric-only refresh on a fixed-topology symbolic hit (R2 / R3).
 * Skips Plan, Arena allocation, and SELL-4 Index completely! */
static int
p11_refresh_numeric(CfdBsrArmK3Pool *pool, const CfdBsr *a, const double *rhs,
                    CfdBsrFactorReport *report,
                    uint64_t *t_inv, uint64_t *t_idx, uint64_t *t_xfm, uint64_t *t_val)
{
    *report = cfd_bsr_factor_report();
#if CFD_P16
    if (pool->schedule & CFD_K3_TILE_MASK)
        return p16_refresh(pool, a, rhs, report, t_inv, t_idx, t_xfm);
#endif
    CfdBsrArm *p = &pool->ctx;
    uint64_t stage_start = read_cntvct();

    if (!prepare_inverse(a, p, report))
        return 0;

    uint64_t now = read_cntvct();
    *t_inv += now - stage_start;
    stage_start = now;

    int tail_finite = 1;
    const SmeTailSource *tails = pool->tails;
#if CFD_P12
    if ((pool->schedule & CFD_K3_SVE_TAIL) && p6_sve_lanes() >= N) {
        if (pool->lower_tail_edges)
            tail_finite &= sve_p12_pack_tails(p->l_tail_blk, tails, pool->lower_tail_edges,
                                              p->dinv, a->lower.blocks);
        if (pool->upper_tail_edges)
            tail_finite &= sve_p12_pack_tails(p->u_tail_blk, tails + pool->lower_tail_edges,
                                              pool->upper_tail_edges, p->dinv, a->upper.blocks);
    } else
#endif
    {
        for (size_t i = 0; i < pool->lower_tail_edges; ++i) {
            const SmeTailSource src = tails[i];
            tail_finite &= pack_tail_block(p->l_tail_blk, i, p->dinv + B * (size_t)src.cell,
                                           a->lower.blocks + B * (size_t)src.slot, 1);
        }
        for (size_t i = 0; i < pool->upper_tail_edges; ++i) {
            const SmeTailSource src = tails[pool->lower_tail_edges + i];
            tail_finite &= pack_tail_block(p->u_tail_blk, i, p->dinv + B * (size_t)src.cell,
                                           a->upper.blocks + B * (size_t)src.slot, 1);
        }
    }

    now = read_cntvct();
    *t_idx += now - stage_start;
    stage_start = now;

    pool->lv.l_src_blk = a->lower.blocks;
    pool->lv.u_src_blk = a->upper.blocks;
    SmeP34SolveArgs args;
    fill_solve_args(&args, p, a);
    args.rhs = rhs;
    args.g = p->dinv;
#if CFD_P13_BCD
    int p6_slices_finite = p13_transform(pool, &pool->lv, &args, tail_finite);
#elif CFD_P12
    int p6_slices_finite = pool->transform(&pool->lv, &args, p->inner_to_orig);
#else
    int p6_slices_finite = sme_p8_transform_g(&pool->lv, &args, p->inner_to_orig);
#endif

    now = read_cntvct();
    *t_xfm += now - stage_start;
    stage_start = now;

    int valid = p6_slices_finite && tail_finite;
    now = read_cntvct();
    *t_val += now - stage_start;
    return valid ? 1 : 2;
}

CfdBsrStatus
cfd_bsr_arm_k3_pool_solve(CfdBsrArmK3Pool *pool, const CfdBsr *a,
                          const double *rhs, double *x,
                          uint64_t topology_epoch,
                          CfdBsrFactorReport *factor,
                          CfdBsrSolveReport *solve,
                          CfdBsrK3PoolStats *stats)
{
    if (stats)
        *stats = (CfdBsrK3PoolStats){0};
    if (solve)
        *solve = (CfdBsrSolveReport){0};
    if (!pool || !a || !a->cells || !a->levels || !a->level_ptr || !a->diagonal ||
        !a->lower.row_ptr || !a->upper.row_ptr || !rhs || !x || x == rhs || !factor || !solve)
        return CFD_BSR_NONFINITE;

    if ((a->lower.row_ptr[a->cells] && (!a->lower.columns || !a->lower.blocks)) ||
        (a->upper.row_ptr[a->cells] && (!a->upper.columns || !a->upper.blocks)))
        return CFD_BSR_NONFINITE;
    const double tick_ns = cntvct_tick_ns();
    const double tick_s = tick_ns * 1e-9;

    /* R0: Cold per-call baseline, identical to cfd_bsr_arm_k3_once. */
    if (pool->mode == CFD_K3_REUSE_NONE) {
        CfdBsrArm *p = NULL;
        const uint64_t t0 = read_cntvct();
        if (!prepare(a, &p, factor, 0, rhs, x)) {
            cfd_bsr_arm_free(p);
            return CFD_BSR_NONFINITE;
        }
        const uint64_t t1 = read_cntvct();
        CfdBsrStatus rc = cfd_bsr_arm_p34_solve(p, a, NULL, rhs, x, -1.0, 3, solve);
        const uint64_t t2 = read_cntvct();
        if (stats) {
            stats->prepare_s = (t1 - t0) * tick_s;
            stats->solve_s = (t2 - t1) * tick_s;
            stats->total_s = (t2 - t0) * tick_s;
            stats->retries = p->precision_retries;
            stats->symbolic_rebuilt = 1;
            stats->arena_bytes = p->arena_bytes;
            stats->plan_ns = (uint64_t)(p->prep.plan * tick_ns);
            stats->arena_ns = (uint64_t)(p->prep.arena * tick_ns);
            stats->inverse_ns = (uint64_t)(p->prep.inverse * tick_ns);
            stats->index_ns = (uint64_t)(p->prep.index * tick_ns);
            stats->transform_ns = (uint64_t)(p->prep.transform * tick_ns);
            stats->validate_ns = (uint64_t)(p->prep.validate * tick_ns);
        }
        cfd_bsr_arm_free(p);
        return rc;
    }

    uint64_t t_topo = 0, t_plan = 0, t_arena = 0, t_inv = 0, t_idx = 0, t_xfm = 0, t_val = 0;
    unsigned arena_reused = 0, symbolic_reused = 0, symbolic_rebuilt = 0;
    const uint64_t t_start = read_cntvct();

    int use_sym = (pool->mode == CFD_K3_REUSE_SYM_CHECK || pool->mode == CFD_K3_REUSE_SYM_FIXED);
#if CFD_P18
    if (!use_sym || !(pool->p17_flags & (1u<<P17_SHIFT)) ||
        !cfd_p17_can_scale(a->cells) || p6_sve_lanes()!=8)
        return CFD_BSR_NONFINITE;
#endif
#if P22_TILE
    pool->first_done=0;
#endif
    int hit_sym = 0;
    if (use_sym && pool->valid) {
        const uint64_t tc0 = read_cntvct();
        if (cfd_bsr_sme_lanes() != pool->ctx.lanes)
            return CFD_BSR_NONFINITE;
        hit_sym = p11_header_matches(pool, a, topology_epoch);
        if (hit_sym && pool->mode == CFD_K3_REUSE_SYM_CHECK)
            hit_sym = topology_matches(pool->topology, a);
        t_topo = read_cntvct() - tc0;
    }

#if CFD_P21
    if (pool->producer) pool->producer->assembly_ticks = 0;
#endif
#if P22_PMU
    p22_open();
#endif
    int prep_status;
#if CFD_P14
    pool->hint_ticks = 0;
#endif
#if P22_LATE
    pool->raw_ready=hit_sym;
#endif
    if (hit_sym) {
        arena_reused = 1;
        symbolic_reused = 1;
        prep_status = p11_refresh_numeric(pool, a, rhs, factor, &t_inv, &t_idx, &t_xfm, &t_val);
    } else {
        symbolic_rebuilt = 1;
        prep_status = p11_build_and_prepare(pool, a, rhs, topology_epoch, use_sym,
                                            factor, &arena_reused,
                                            &t_plan, &t_arena, &t_inv, &t_idx, &t_xfm, &t_val);
    }

#if CFD_P14
    if (stats) stats->hints_ns = (uint64_t)(pool->hint_ticks * tick_ns);
#if CFD_P16
    if (stats && hit_sym && (pool->schedule & CFD_K3_TILE_MASK)) {
        stats->tiles = pool->tile_count;
        stats->tile_rows = pool->tile_rows;
    }
#endif
#endif
#if P22_G == 1
    if (prep_status==1) {
        uint64_t flags=p18_flags_begin();
        double *g=pool->ctx.dinv;
        for (size_t i=0;i<N*a->cells;++i) {
            float value=(float)g[i];
            memcpy((char *)g+i*sizeof(float), &value, sizeof(float));
        }
        if (!p18_flags_end(flags)) prep_status=2;
    }
#endif
#if P22_PMU
    if (prep_status!=1) p22_close();
#endif
    if (prep_status == 0)
        return CFD_BSR_NONFINITE;

    if (prep_status == 2) {
        /* FP32 overflow/non-finite: clean one-shot FP64 fallback, keep pool intact! */
        const uint64_t t_fb = read_cntvct();
        uint64_t prep_ticks = t_fb - t_start;
        uint64_t solve_ticks = 0;
#if CFD_P21
        if (pool->producer) a = pool->producer->recover(pool->producer->context);
#endif
        CfdBsrStatus rc = p11_fp64_fallback(a, rhs, x, factor, solve,
                                            &prep_ticks, &solve_ticks, t_fb);
        if (stats) {
            stats->prepare_s = prep_ticks * tick_s;
            stats->solve_s = solve_ticks * tick_s;
            stats->total_s = (prep_ticks + solve_ticks) * tick_s;
            stats->retries = 1;
            stats->arena_reused = arena_reused;
            stats->symbolic_reused = symbolic_reused;
            stats->symbolic_rebuilt = symbolic_rebuilt;
            stats->arena_bytes = pool->arena_capacity;
#if CFD_P19
            stats->arena_bytes += pool->three[0].bytes+pool->three[1].bytes;
#endif
            stats->symbolic_bytes = pool->symbolic_bytes;
            stats->topo_check_ns = (uint64_t)(t_topo * tick_ns);
            stats->plan_ns = (uint64_t)((t_topo + t_plan) * tick_ns);
            stats->arena_ns = (uint64_t)(t_arena * tick_ns);
            stats->inverse_ns = (uint64_t)(t_inv * tick_ns);
            stats->index_ns = (uint64_t)(t_idx * tick_ns);
            stats->transform_ns = (uint64_t)(t_xfm * tick_ns);
            stats->validate_ns = (uint64_t)(t_val * tick_ns);
        }
        return rc;
    }

#if CFD_P17_DIAG
    int fd[6];
    if (stats && pool->p17_flags) p17_begin(fd);
#endif
    const uint64_t t_mid = read_cntvct();
    /* Guard cell 0 padding slot against any stale NaN from a prior aborted solve. */
#if CFD_P13_BCD
    if (!(pool->ctx.p13_flags & (1u << P8_FORWARD_READY_BIT)))
#endif
#if P22_TILE
        if (!pool->first_done)
#endif
        memset(pool->ctx.v_y, 0, P34_STRIDE);
#if CFD_P18
    CfdBsrStatus rc=CFD_BSR_CONVERGED;
    int p18_ok=p18_solve(pool,a,x);
#if P22_PMU
    p22_mark(9);
    p22_close();
#endif
    if (!p18_ok) {
        uint64_t fail=read_cntvct(), prep=t_mid-t_start, retry_solve=0;
#if CFD_P21
        if (pool->producer) a = pool->producer->recover(pool->producer->context);
#endif
        rc=p11_fp64_fallback(a,rhs,x,factor,solve,&prep,&retry_solve,fail);
        if (stats) {
            stats->prepare_s=prep*tick_s;
            stats->solve_s=(fail-t_mid+retry_solve)*tick_s;
            stats->total_s=stats->prepare_s+stats->solve_s;
            stats->retries=1;
            stats->arena_reused=arena_reused;
            stats->symbolic_reused=symbolic_reused;
            stats->symbolic_rebuilt=symbolic_rebuilt;
            stats->arena_bytes=pool->arena_capacity;
#if CFD_P19
            stats->arena_bytes+=pool->three[0].bytes+pool->three[1].bytes;
#endif
            stats->symbolic_bytes=pool->symbolic_bytes;
        }
        return rc;
    }
    solve->sweeps=3;
#else
    CfdBsrStatus rc = cfd_bsr_arm_p34_solve(&pool->ctx, a, NULL, rhs, x, -1.0, 3, solve);
#endif
    const uint64_t t_end = read_cntvct();
#if CFD_P18
    solve->sweep_ns=(uint64_t)((t_end-t_mid)*tick_ns);
#endif
#if CFD_P17_DIAG
    if (stats && pool->p17_flags) p17_end(fd, stats);
#endif

    if (stats) {
        stats->prepare_s = (t_mid - t_start) * tick_s;
        stats->solve_s = (t_end - t_mid) * tick_s;
#if CFD_P17_DIAG
        memcpy(stats->half_ns, pool->ctx.half_ns, sizeof(stats->half_ns));
#if CFD_P17_SPLIT
        stats->unpack_ns = pool->ctx.unpack_ns;
#endif
#endif
        stats->total_s = (t_end - t_start) * tick_s;
        stats->retries = 0;
        stats->arena_reused = arena_reused;
        stats->symbolic_reused = symbolic_reused;
        stats->symbolic_rebuilt = symbolic_rebuilt;
        stats->arena_bytes = pool->arena_capacity;
#if CFD_P19
            stats->arena_bytes += pool->three[0].bytes+pool->three[1].bytes;
#endif
        stats->symbolic_bytes = pool->symbolic_bytes;
        stats->topo_check_ns = (uint64_t)(t_topo * tick_ns);
        stats->plan_ns = (uint64_t)((t_topo + t_plan) * tick_ns);
        stats->arena_ns = (uint64_t)(t_arena * tick_ns);
        stats->inverse_ns = (uint64_t)(t_inv * tick_ns);
        stats->index_ns = (uint64_t)(t_idx * tick_ns);
        stats->transform_ns = (uint64_t)(t_xfm * tick_ns);
        stats->validate_ns = (uint64_t)(t_val * tick_ns);
    }
    return rc;
}

#endif

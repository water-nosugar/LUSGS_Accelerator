// Phase 13C/D. Included by the fixed K=3 workspace implementation.
extern void sme_p13_window_f1(const SmeP34SolveArgs *args);

#include "cfd_bsr_sme_hints.inc"

// Store end levels after the five existing level arrays. The budget counts
// packed L/U and g, not input bytes or physical cache occupancy.
static void
p13_windows(CfdBsrArmK3Pool *pool, const CfdBsr *a, size_t l_end)
{
    const unsigned mode = pool->schedule & CFD_K3_F1_MASK;
    const size_t levels = a->levels;
    uint32_t *le = pool->lvl_meta + 3*levels, *ue = le + levels;
    uint32_t *ends = ue + levels;
    size_t limit = mode == CFD_K3_F1_LAYER ? 0 :
                   mode == CFD_K3_F1_256 ? 256*1024 : 512*1024;
    size_t weight = 0, windows = 0;
    for (size_t i = 0; i < levels; ++i) {
        size_t l = (i+1 < levels ? le[i+1] : l_end) - le[i];
        size_t u = (i ? ue[i-1] : 0) - ue[i];
        size_t bytes = (l+u)*B*sizeof(float) +
                       (size_t)(a->level_ptr[i+1]-a->level_ptr[i])*N*sizeof(double);
        if (i && mode != CFD_K3_F1_FULL && weight+bytes > limit) {
            ends[windows++] = i;
            weight = 0;
        }
        weight += bytes;
    }
    ends[windows] = levels;
}

static int
p13_transform(CfdBsrArmK3Pool *pool, const SmeP6LuLevelsArgs *lv,
              SmeP34SolveArgs *args, int tail_finite)
{
    CfdBsrArm *p = &pool->ctx;
    const unsigned mode = pool->schedule & CFD_K3_F1_MASK;
    if (!mode)
        return pool->transform(lv, args, p->inner_to_orig);

    p->p13_flags &= ~(1u << P8_FORWARD_READY_BIT);
    if (!tail_finite) return 0;
    // The temporary inverse permutation has expired. Guard padding *before* F1.
    memset(p->v_y, 0, P34_STRIDE);
    const uint32_t *ends = pool->lvl_meta + 5*lv->levels;
    const unsigned slots = (pool->schedule & CFD_K3_HINT_THREE) ? 3 : 2;
    args->fixed_flags = p->p13_flags;
    args->l_hints = p->l_hints;
    size_t start = 0;
    while (start < lv->levels) {
        size_t end = *ends++;
        SmeP6LuLevelsArgs range = *lv;
        range.levels = end-start;
        range.lvl_n_slices += start;
        range.lvl_l_slice += start;
        range.lvl_u_slice += start;
        range.lvl_l_edge += start;
        range.lvl_u_edge += start;
        SmeP34SolveArgs f = *args;
        f.levels = range.levels;
        f.level_ptr += start;
        // Transform consumes global block offsets, then F1 uses local cursors.
        if (!pool->transform(&range, &f, p->inner_to_orig)) return 0;
        if (mode != CFD_K3_F1_SPLIT) {
            const size_t slice = lv->lvl_l_slice[start], edge = lv->lvl_l_edge[start];
            f.l_slice_deg += slice;
            f.l_slice_col += edge;
            f.l_slice_blk = (const double *)((const unsigned char *)f.l_slice_blk +
                                             edge*B*sizeof(float));
            f.l_tail_row += f.level_ptr[0] - 4*slice;
            if (f.l_hints) f.l_hints += slots*slice;
            sme_p13_window_f1(&f);
        }
        start = end;
    }
    if (mode == CFD_K3_F1_SPLIT)
        sme_p13_window_f1(args);
    p->p13_flags |= 1u << P8_FORWARD_READY_BIT;
    return 1;
}

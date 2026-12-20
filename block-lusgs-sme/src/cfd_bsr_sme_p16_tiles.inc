// SPDX-License-Identifier: BSD-3-Clause
// Global SELL cursors, local cell indices. The first call builds the plan
// after the original index/tail pass. Numeric refresh needs no allocation.
static int
p16_plan(CfdBsrArmK3Pool *pool, const CfdBsr *a, size_t tail_count,
         size_t *sym_bytes)
{
#if CFD_P21CD
    if (pool->producer && pool->producer->cd) return 1;
#endif
    const size_t limit =
#if CFD_P21
        pool->producer ? pool->producer->row_limit :
#endif
        (size_t)128 << (pool->schedule >> CFD_K3_TILE_SIZE_SHIFT);
    const size_t cap = a->levels + a->cells/limit + 1;
    // Each new segment is either a new level or follows a full tile.
    // 5 arrays of SELL positions, <=2*cap boundaries, 7 words per tile.
    if (!p11_ensure_u32(&pool->tiles, &pool->tile_capacity, 14*cap)) return 0;
    *sym_bytes += 14*cap*sizeof(uint32_t);
    pool->tile_stride = cap;
    uint32_t *meta = pool->lvl_meta, *tab = pool->tiles;
    uint32_t *starts = tab+5*cap, *rec = tab+7*cap;
    const size_t levels = a->levels;
    size_t level=0, skip=0, dl=0, du=0, seg=0, tail=0, max_rows=0;
    pool->tile_count = 0;
    for (size_t lo=0; lo < a->cells;) {
        size_t hi=lo, first=seg, before=tail;
        *starts++ = 0;
        while (level < levels) {
            size_t end = a->level_ptr[level+1];
            if (end == hi) { ++level; continue; }
            if (hi != lo && end-lo > limit) break;
            size_t stop = end-lo > limit ? lo+limit : end;
            size_t slices = (stop-hi)/4;
            size_t ls = meta[levels+level]+skip, us = meta[2*levels+level]+skip;
            tab[seg] = slices;
            tab[cap+seg] = ls;
            tab[2*cap+seg] = us;
            tab[3*cap+seg] = meta[3*levels+level]+dl;
            tab[4*cap+seg] = meta[4*levels+level]+du;
            ++seg;
            tail += (stop-hi)%4;
            hi = stop;
            *starts++ = hi-lo;
            if (stop != end) {
                for (size_t j=0; j<slices; ++j) {
                    dl += 4*(size_t)pool->ctx.l_slice_deg[ls+j];
                    du += 4*(size_t)pool->ctx.u_slice_deg[us+j];
                }
                skip += slices;
                break;
            }
            dl = du = skip = 0;
            ++level;
        }
        if (hi == lo || tail > tail_count) return 0;
        // U levels are reversed but tail rows within a level are not.
        const uint32_t *lr = pool->ctx.l_tail_row, *ur = pool->ctx.u_tail_row;
        size_t lb=lr[before], le=lr[tail], ub=ur[tail_count-tail], ue=ur[tail_count-before];
        *rec++ = lo; *rec++ = hi; *rec++ = seg-first;
        *rec++ = lb; *rec++ = le; *rec++ = ub; *rec++ = ue;
        for (size_t i=lb; i<le; ++i) pool->tails[i].cell -= lo;
        for (size_t i=ub; i<ue; ++i) pool->tails[pool->lower_tail_edges+i].cell -= lo;
        size_t next = align_up(hi,8);
        if (next > a->cells) next=a->cells;
        if (max_rows < next-lo) max_rows = next-lo;
        ++pool->tile_count;
        lo=hi;
    }
    pool->tile_rows = max_rows;
    return tail == tail_count;
}

static int
p16_tail(void *blocks, const SmeTailSource *src, size_t base, size_t begin, size_t end,
         const double *inv, const double *raw, int sve)
{
    if (begin == end) return 1;
    src += base+begin;
    if (sve)
        return sve_p12_pack_tails((float *)blocks+B*begin, src, end-begin, inv, raw);
    int finite=1;
    for (size_t i=begin; i<end; ++i, ++src)
        finite &= pack_tail_block(blocks, i, inv+B*(size_t)src->cell,
                                  raw+B*(size_t)src->slot, 1);
    return finite;
}

#if CFD_P21CD
#include "cfd_bsr_sme_p21cd.inc"
#endif
static int
p16_refresh(CfdBsrArmK3Pool *pool, const CfdBsr *a, const double *rhs,
            CfdBsrFactorReport *report, uint64_t *t_inv, uint64_t *t_idx, uint64_t *t_xfm)
{
#if CFD_P21CD
    if (pool->producer && pool->producer->cd)
        return p21cd_refresh(pool,a,rhs,report,t_inv,t_idx,t_xfm);
#endif
    CfdBsrArm *p = &pool->ctx;
    const unsigned mode = pool->schedule & CFD_K3_TILE_MASK;
    const size_t n = a->cells, cap = pool->tile_stride;
    // g occupies 5 doubles per cell. NEG_Z is dead until Solve. Small
    // problems that cannot fit a separate window keep the full inverse.
    const int rolling = mode == CFD_K3_TILE_ROLL &&
                        pool->tile_rows*B <= n*(B-P34_STRIDE_LANES);
    const int sve = p6_sve_lanes() >= N;
    const uint32_t *tab=pool->tiles, *starts=tab+5*cap, *rec=tab+7*cap;
    SmeP6LuLevelsArgs lv=pool->lv;
    lv.l_src_blk = a->lower.blocks;
    lv.u_src_blk = a->upper.blocks;
    SmeP34SolveArgs args;
    fill_solve_args(&args,p,a);
    args.rhs = rhs;
    CfdBsr part=*a;
    CfdBsrArm local=*p;
#if P22_TILE
    _Alignas(64) uint16_t scratch[520];
    if (pool->tile_rows>520) return 0;
    local.once=0;
    local.v_y=(double *)(void *)scratch;
    size_t tail=0;
#endif
    size_t produced=0, previous=0;
    int finite=1;
    uint64_t start=read_cntvct();
    if (mode == CFD_K3_TILE_SPLIT && !prepare_inverse(a,p,report)) return 0;
#if P22_PMU
    p22_mark(-1);
#endif
    for (size_t i=0; i<pool->tile_count; ++i, rec+=7) {
        size_t lo=rec[0], hi=rec[1], count=rec[2];
        double *inv = rolling ? p->v_neg_z : p->dinv+B*lo;
        if (mode != CFD_K3_TILE_SPLIT) {
            // Keep the same 8-lane groups as the uncut LU, including the
            // single scalar remainder. Never factor a carried cell twice.
            size_t next = align_up(hi,8);
            if (next > n) next = n;
            size_t carry=produced-lo;
            if (rolling && carry)
                memmove(inv, inv+B*(lo-previous), carry*B*sizeof(double));
#if CFD_P21
            // Include lookahead rows once, keeping their blocks in the ring
            // until the *next* tile's T8 has consumed them.
            if (pool->producer && next > produced) {
                P21Producer *job = pool->producer;
                uint64_t before = read_cntvct();
                job->assemble(job->context, p->inner_to_orig, produced, next);
                uint64_t elapsed = read_cntvct()-before;
                job->assembly_ticks += elapsed;
                start += elapsed;
            }
#endif
            if (next > produced) {
                part.cells=next-produced;
                local.inner_to_orig=p->inner_to_orig+produced;
                if (p->d_offsets) local.d_offsets=p->d_offsets+produced;
                local.dinv=inv+B*carry;
                double minimum=report->min_unpivoted_abs;
                if (!prepare_inverse(&part,&local,report)) return 0;
                report->min_unpivoted_abs=fmin(minimum,report->min_unpivoted_abs);
            }
            previous=lo;
            produced=next;
        }
        uint64_t now=read_cntvct();
#if P22_PMU
        p22_mark(0);
#endif
        *t_inv += now-start;
        start=now;
        finite &= p16_tail(p->l_tail_blk,pool->tails,0,rec[3],rec[4],inv,a->lower.blocks,sve);
        finite &= p16_tail(p->u_tail_blk,pool->tails,pool->lower_tail_edges,rec[5],rec[6],
                           inv,a->upper.blocks,sve);
        now=read_cntvct();
#if P22_PMU
        p22_mark(1);
#endif
        *t_idx += now-start;
        start=now;
        lv.levels=count;
        lv.lvl_n_slices=tab;
        lv.lvl_l_slice=tab+cap;
        lv.lvl_u_slice=tab+2*cap;
        lv.lvl_l_edge=tab+3*cap;
        lv.lvl_u_edge=tab+4*cap;
        lv.dinv=args.dinv=inv;
        args.level_ptr=starts;
#if P22_STREAM
        // Mixed-level tiles must finish preceding partial levels first.
        float *v=(float *)(void *)p->v_y;
        if (!lo) memset(v,0,8*sizeof(float));
        lv.l_scell=count==1?(const uint32_t *)(void *)v:NULL;
        args.y=(double *)(void *)(v+8*lo);
        args.neg_z=(double *)(void *)(v+8*n+N*lo);
#endif
#if P22_G == 2
        args.g32=(float *)(void *)p->dinv+N*lo;
#else
        args.g=p->dinv+N*lo;
#endif
#if P22_LATE
        finite &= p22_refresh(pool,&lv,&args,p->inner_to_orig+lo,pool->rinv+B*lo);
#elif CFD_P18 >= 2
        finite &= p18_refresh(pool,&lv,&args,p->inner_to_orig+lo);
#else
        finite &= pool->transform(&lv,&args,p->inner_to_orig+lo);
#endif
#if P22_TILE == 2
        finite &= p22_first_tile(pool,a,lo,count,tab,starts,&tail);
#endif
        tab+=count;
        starts+=count+1;
        now=read_cntvct();
#if P22_PMU
        p22_mark(2);
#endif
        *t_xfm += now-start;
        start=now;
    }
#if P22_TILE == 1
    tab=pool->tiles;
    starts=tab+5*cap;
    rec=tab+7*cap;
    for (size_t i=0;i<pool->tile_count;++i,rec+=7) {
        finite &= p22_first_tile(pool,a,rec[0],rec[2],tab,starts,&tail);
        tab+=rec[2];
        starts+=rec[2]+1;
    }
    *t_xfm+=read_cntvct()-start;
#endif
#if P22_TILE
    pool->first_done=finite;
#endif
    return finite ? 1 : 2;
}

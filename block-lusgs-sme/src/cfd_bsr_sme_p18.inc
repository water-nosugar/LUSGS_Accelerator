// SPDX-License-Identifier: BSD-3-Clause
// Experimental single-RHS K=3 path. Phase 17B is still the default.
typedef struct {
    size_t count, first;
    const uint32_t *degree, *column;
    const float *matrix;
    float *term, *vector;
    const void *g_or_out;
    const uint32_t *order;
#if P22_LATE
    const float *rinv;
#endif
} P18Level;
_Static_assert(offsetof(P18Level, order)==64, "P18 assembly ABI");
extern uint64_t p18_f(const P18Level *), p18_b(const P18Level *), p18_last(const P18Level *);
extern void p18_g(const double *,const double *,const uint32_t *,double *,size_t);
typedef uint64_t P18Transform(size_t,const double *,const uint32_t *,const uint32_t *,
                          const double *,float *,const uint32_t *);
extern P18Transform p18_transform, p19_transform;
#if CFD_P19
#include "cfd_bsr_sme_p19.inc"
#endif

// Avoid accepting overflow on directed rounding or losing a sticky caller flag.
static uint64_t p18_flags_begin(void)
{
    uint64_t old;
    __asm__ volatile("mrs %0, fpsr\n msr fpsr, xzr" : "=r"(old) :: "memory");
    return old;
}
static int p18_flags_end(uint64_t old)
{
    uint64_t flags;
    __asm__ volatile("mrs %0, fpsr" : "=r"(flags) :: "memory");
    __asm__ volatile("msr fpsr, %0" :: "r"(old|flags) : "memory");

    return !(flags & 7); // invalid operation, division by zero, overflow
}

#if CFD_P18 >= 2
static int p18_refresh(CfdBsrArmK3Pool *pool, const SmeP6LuLevelsArgs *lv,
                       const SmeP34SolveArgs *args, const uint32_t *order)
{
    const uint64_t flags=p18_flags_begin();
    uint64_t exceptions=0;
    for (size_t i=0;i<lv->levels;++i) {
        const size_t row=args->level_ptr[i], count=lv->lvl_n_slices[i];
        if (!count) continue;
        for (unsigned u=0;u<2;++u) {
            const size_t edge=(u?lv->lvl_u_edge:lv->lvl_l_edge)[i];
            const size_t slice=(u?lv->lvl_u_slice:lv->lvl_l_slice)[i];
            const uint32_t *deg=(u?lv->u_deg:lv->l_deg)+slice;
            const uint32_t *slots=(u?lv->u_slots:lv->l_slots)+edge;
            const double *raw=u?lv->u_src_blk:lv->l_src_blk;
#if CFD_P19
            P19Plan *plan=pool->three+u;
            exceptions|=p19_transform(count,lv->dinv+B*row,deg,slots,raw,plan->blocks,plan->offset+edge);
#else
            (void)pool;
            float *dst=u?lv->u_dst_blk:lv->l_dst_blk;
            exceptions|=p18_transform(count,lv->dinv+B*row,deg,slots,raw,dst+B*edge,NULL);
#endif
        }
    }
    size_t n=args->level_ptr[lv->levels];
    if (n) p18_g(lv->dinv,args->rhs,order,(double *)args->g,n);
    return p18_flags_end(flags) && !(exceptions&7);
}
#endif

#if P22_B2
extern uint64_t p22_first(const P18Level *);
#endif
#if P22_G
typedef float P22G;
#else
typedef double P22G;
#endif
#if P22_TILE
#include "cfd_bsr_sme_p22_first.inc"
#endif
#if P22_LATE
#include "cfd_bsr_sme_p22_late.inc"
#endif
static int p18_solve(CfdBsrArmK3Pool *pool,const CfdBsr *a,double *out)
{
    CfdBsrArm *p=&pool->ctx;
#if P22_PMU
    p22_mark(-1);
#endif
    float *v=(float *)(void *)p->v_y, *term=v+8*a->cells;
    const P22G *g=(const P22G *)(void *)p->dinv;
    const SmeP6LuLevelsArgs *lv=&pool->lv;
    uint64_t flags=p18_flags_begin(), exceptions=0;
#if P22_TILE
    if (!pool->first_done)
#endif
    memset(v,0,8*sizeof(float)); // SELL padding references cell zero
#if !P22_B2
    memset(term,0,N*a->cells*sizeof(float));
#endif
#if P22_TILE
    unsigned initial=pool->first_done;
#else
    unsigned initial=0;
#endif
    for (unsigned pass=initial;pass<6;++pass) {
        const int up=pass&1;
        const uint32_t *row=up?p->u_tail_row:p->l_tail_row;
        const uint32_t *col=up?p->u_tail_col:p->l_tail_col;
        const float *blocks=(const float *)(up?p->u_tail_blk:p->l_tail_blk);
        size_t tail=0;
        for (size_t step=0;step<a->levels;++step) {
            size_t i=up?a->levels-1-step:step;
            size_t start=a->level_ptr[i], count=lv->lvl_n_slices[i];
            if (count) {
#if CFD_P19
                p19_level(&pool->three[up],i,pass,v,term,g,out,p->inner_to_orig);
#else
                size_t slice=(up?lv->lvl_u_slice:lv->lvl_l_slice)[i];
                size_t edge=(up?lv->lvl_u_edge:lv->lvl_l_edge)[i];
                P18Level level={
                    count,start,(up?lv->u_deg:lv->l_deg)+slice,
                    (up?p->u_slice_col:p->l_slice_col)+edge,
                    (const float *)(up?lv->u_dst_blk:lv->l_dst_blk)+B*edge,
                    term+N*start,v,up?(void *)out:g+N*start,p->inner_to_orig+start
#if P22_LATE
                    ,pool->raw_ready && (P22_LATE<3 || up==(P22_LATE==4)) ?
                        pool->rinv+B*start:NULL
#endif
                };
#if P22_B2
                if (!pass) exceptions|=p22_first(&level);
                else
#endif
                if (!up) exceptions|=p18_f(&level);
                else if (pass==5) exceptions|=p18_last(&level);
                else exceptions|=p18_b(&level);
#endif
            }
            for (size_t c=start+4*count;c<a->level_ptr[i+1];++c,++tail) {
                float z[N]={0};
                for (size_t e=row[tail];e<row[tail+1];++e)
                    for (unsigned k=0;k<N;++k)
                        for (unsigned r=0;r<N;++r)
                            z[r]=fmaf(-blocks[B*e+N*k+r],v[8*(size_t)col[e]+k],z[r]);
                for (unsigned r=0;r<N;++r) {
                    float t=up?z[r]:z[r]+(float)g[N*c+r];
#if P22_B2
                    float value=t+(pass?term[N*c+r]:0.f);
#else
                    float value=t+term[N*c+r];
#endif
                    v[8*c+r]=value;
                    if (pass==5) out[N*(size_t)p->inner_to_orig[c]+r]=value;
                    else term[N*c+r]=t;
                }
            }
        }
#if P22_PMU
        p22_mark(3+pass);
#endif
    }
    if (!p18_flags_end(flags) || (exceptions&7)) return 0;
    extern int p18_finite(const double *,size_t);
    return p18_finite(out,N*a->cells);
}

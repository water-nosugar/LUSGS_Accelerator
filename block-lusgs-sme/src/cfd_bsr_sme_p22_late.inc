// CSR tails retain their conventional transformed coefficients. Both SELL
// directions share a single R array indexed by logical row (including holes).
extern uint64_t p22_raw(size_t,const double *,const uint32_t *,const uint32_t *,
                        const double *,float *,float *);
static int p22_refresh(CfdBsrArmK3Pool *pool,const SmeP6LuLevelsArgs *lv,const SmeP34SolveArgs *args,
                       const uint32_t *order, float *rinv)
{
    (void)pool;
    uint64_t flags=p18_flags_begin(), exceptions=0;
    for (size_t j=0;j<lv->levels;++j) {
        size_t row=args->level_ptr[j], slices=lv->lvl_n_slices[j];
        if (!slices) continue;
        for (unsigned u=0;u<2;++u) {
#if P22_LATE >= 3
            if (u!=(P22_LATE==4)) continue;
#endif
            size_t edge=(u?lv->lvl_u_edge:lv->lvl_l_edge)[j];
            size_t slice=(u?lv->lvl_u_slice:lv->lvl_l_slice)[j];
            exceptions|=p22_raw(slices,lv->dinv+B*row,(u?lv->u_deg:lv->l_deg)+slice,
                (u?lv->u_slots:lv->l_slots)+edge,u?lv->u_src_blk:lv->l_src_blk,
                (float *)(u?lv->u_dst_blk:lv->l_dst_blk)+B*edge,(u && P22_LATE!=4)?NULL:rinv+B*row);
        }
    }
#if P22_LATE >= 3
    // The opposite direction still uses T8. Pass zero degrees for the
    // delayed side. Its packed coefficients must not be overwritten.
    SmeP6LuLevelsArgs side=*lv;
    if (P22_LATE==3) side.l_deg=pool->disabled_deg;
    else side.u_deg=pool->disabled_deg;
    int ok=p18_flags_end(flags) && !(exceptions&7);
    return ok && pool->transform(&side,args,order);
#else
    p18_g(lv->dinv,args->rhs,order,(double *)args->g,args->level_ptr[lv->levels]);
    return p18_flags_end(flags) && !(exceptions&7);
#endif
}

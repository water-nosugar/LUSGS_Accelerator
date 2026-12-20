// Cursor advances through existing symbolic segments exactly once, in L order.
// A segment never straddles a level. CSR tail numbers are global.
static int p22_first_tile(CfdBsrArmK3Pool *pool, const CfdBsr *a, size_t lo,
                          size_t count, const uint32_t *tab, const uint32_t *starts,
                          size_t *tail)
{
    CfdBsrArm *p=&pool->ctx;
    float *v=(float *)(void *)p->v_y, *term=v+8*a->cells;
    const P22G *g=(const P22G *)(void *)p->dinv;
    const size_t cap=pool->tile_stride;
    const uint32_t *row=p->l_tail_row, *col=p->l_tail_col;
    const float *blk=(const float *)p->l_tail_blk;
    const uint64_t flags=p18_flags_begin();
    uint64_t exceptions=0;
#if !P22_STREAM
    if (!lo) memset(v,0,8*sizeof(float));
#endif
    for (size_t j=0;j<count;++j) {
        size_t first=lo+starts[j], slices=tab[j], edge=tab[3*cap+j];
        if (slices) {
            P18Level lv={slices,first,p->l_slice_deg+tab[cap+j],p->l_slice_col+edge,
                (const float *)p->l_slice_blk+B*edge,term+N*first,v,
                g+N*first,p->inner_to_orig+first};
#if P22_STREAM
            if (count==1) {
                for (size_t k=0;k<slices;++k) {
                    lv.count=1;
                    if (*lv.degree!=3) exceptions|=p22_first(&lv);
                    size_t advance=4*(size_t)*lv.degree++;
                    lv.first+=4;
                    lv.matrix+=B*advance;
                    lv.column+=advance;
                    lv.term+=4*N;
                    lv.g_or_out=g+N*lv.first;
                }
            } else
#endif
            exceptions |= p22_first(&lv);
        }
        for (size_t c=first+4*slices;c<lo+starts[j+1];++c,++*tail) {
            float z[N]={0};
            for (size_t e=row[*tail];e<row[*tail+1];++e)
                for (unsigned k=0;k<N;++k)
                    for (unsigned r=0;r<N;++r)
                        z[r]=fmaf(-blk[B*e+N*k+r],v[8*(size_t)col[e]+k],z[r]);
            for (unsigned r=0;r<N;++r) {
                float t=z[r]+(float)g[N*c+r];
                term[N*c+r]=t;
                v[8*c+r]=t+0.f;
            }
        }
    }
    return p18_flags_end(flags) && !(exceptions&7);
}

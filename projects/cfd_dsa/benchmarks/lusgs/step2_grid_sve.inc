#include <arm_sve.h>

// Keep multiply and add separate to match the scalar FP64 association.
static inline svfloat64_t
grid_sve_square_scaled(svbool_t pg, svfloat64_t x, double scale)
{
    return svmul_f64_x(pg, svmul_n_f64_x(pg, x, scale), x);
}

static inline svfloat64_t
grid_sve_flux(svbool_t pg, svfloat64_t x)
{
    return svmul_f64_x(pg, svadd_n_f64_x(pg, grid_sve_square_scaled(pg, x, 0.12), 0.34), x);
}

static inline void
grid_sve_store_column(svbool_t pg, svint64_t offsets, double *d, double *l,
                      double *u, svfloat64_t dl, svfloat64_t du,
                      svfloat64_t diagonal, double mix, int on_diagonal)
{
    svfloat64_t value = svmul_n_f64_x(pg, svadd_f64_x(pg, dl, du), mix);
    if (on_diagonal)
        value = svadd_f64_x(pg, value, diagonal);
    svst1_scatter_s64index_f64(pg, d, offsets, value);
    svst1_scatter_s64index_f64(pg, l, offsets, svmul_n_f64_x(pg, dl, -mix));
    svst1_scatter_s64index_f64(pg, u, offsets, svmul_n_f64_x(pg, du, -mix));
}

static double
grid_form_sve_range(size_t cells, size_t first, size_t end, const double *q,
                    const double *forcing, const GridInput *p, double squared,
                    const double *prepared_rhs, double *saved_rhs)
{
    size_t i = first;
    if (!i && i < end) {
        squared = grid_form_scalar_range(cells, 0, 1, q, forcing, p, NULL,
                                         NULL, squared, prepared_rhs, saved_rhs);
        ++i;
    }
    const size_t lanes = svcntd();
    const size_t interior = end < cells ? end : cells - 1;
    const svint64_t state_offsets = svindex_s64(0, N);
    const int packed = p && p->packed;
    const svint64_t matrix_offsets = svindex_s64(0, packed ? 3*N*N+N : N*N);
    const svint64_t rhs_offsets = packed ? matrix_offsets : state_offsets;
    double norm[N][lanes];

    for (; i < interior; i += lanes) {
        const svbool_t pg = svwhilelt_b64((uint64_t)i, (uint64_t)interior);
        const double *v = q+i*N;
        double *d = NULL, *l = NULL, *u = NULL, *rhs = NULL;
        if (packed) {
            d = p->packed + (i-first)*(3*N*N+N);
            l = d+N*N;
            u = l+N*N;
            rhs = u+N*N;
        } else if (p) {
            d = p->d+i*N*N;
            l = p->l+i*N*N;
            u = p->u+i*N*N;
            rhs = p->r+i*N;
        }

        // SVE types have no array layout. Expand the five fields so their
        // current states, derivatives and fluxes stay in vector registers.
#define GRID_LOAD(k) \
        const svfloat64_t v##k = svld1_gather_s64index_f64(pg, v+k, state_offsets); \
        const svfloat64_t x##k = svsub_f64_x(pg, v##k, \
            svld1_gather_s64index_f64(pg, v+k-N, state_offsets)); \
        const svfloat64_t z##k = svsub_f64_x(pg, v##k, \
            svld1_gather_s64index_f64(pg, v+k+N, state_offsets)); \
        const svfloat64_t dl##k = svadd_n_f64_x(pg, \
            grid_sve_square_scaled(pg, x##k, 0.36), 0.34); \
        const svfloat64_t du##k = svadd_n_f64_x(pg, \
            grid_sve_square_scaled(pg, z##k, 0.36), 0.34); \
        const svfloat64_t flux##k = prepared_rhs ? svdup_f64(0) : \
            svadd_f64_x(pg, grid_sve_flux(pg, x##k), grid_sve_flux(pg, z##k))
        GRID_LOAD(0);
        GRID_LOAD(1);
        GRID_LOAD(2);
        GRID_LOAD(3);
        GRID_LOAD(4);
#undef GRID_LOAD

#define GRID_MIX(r, k) ((r) == (k) ? 1.0 : (1+(r)+(k))*0.0125)
#define GRID_STORE(r, k) \
        grid_sve_store_column(pg, matrix_offsets, d+(r)*N+(k), l+(r)*N+(k), \
                              u+(r)*N+(k), dl##k, du##k, diagonal, \
                              GRID_MIX(r, k), (r) == (k))
#define GRID_ADD_FLUX(r, k) \
        value = svadd_f64_x(pg, value, svmul_n_f64_x(pg, flux##k, GRID_MIX(r, k)))
#define GRID_ROW(r) do { \
        const double reaction = 1.0 + 0.04*(r); \
        svfloat64_t value; \
        if (prepared_rhs) { \
            value = svld1_gather_s64index_f64(pg, prepared_rhs+i*N+(r), state_offsets); \
        } else { \
            value = svmul_f64_x(pg, svadd_n_f64_x(pg, \
                grid_sve_square_scaled(pg, v##r, 0.21), reaction), v##r); \
            GRID_ADD_FLUX(r, 0); \
            GRID_ADD_FLUX(r, 1); \
            GRID_ADD_FLUX(r, 2); \
            GRID_ADD_FLUX(r, 3); \
            GRID_ADD_FLUX(r, 4); \
            value = svsub_f64_x(pg, svld1_gather_s64index_f64(pg, \
                                forcing+i*N+(r), state_offsets), value); \
            svst1_f64(pg, norm[r], svmul_f64_x(pg, value, value)); \
            if (saved_rhs) \
                svst1_scatter_s64index_f64(pg, saved_rhs+i*N+(r), state_offsets, value); \
        } \
        if (p) { \
            const svfloat64_t diagonal = svadd_n_f64_x(pg, \
                grid_sve_square_scaled(pg, v##r, 0.63), reaction); \
            GRID_STORE(r, 0); \
            GRID_STORE(r, 1); \
            GRID_STORE(r, 2); \
            GRID_STORE(r, 3); \
            GRID_STORE(r, 4); \
            svst1_scatter_s64index_f64(pg, rhs+(r), rhs_offsets, value); \
        } \
    } while (0)
        GRID_ROW(0);
        GRID_ROW(1);
        GRID_ROW(2);
        GRID_ROW(3);
        GRID_ROW(4);
#undef GRID_ROW
#undef GRID_ADD_FLUX
#undef GRID_STORE
#undef GRID_MIX

        // Each lane is a cell. Reduce in the scalar cell/field order.
        if (!prepared_rhs)
            for (size_t lane = 0; lane < lanes && i+lane < interior; ++lane)
                for (unsigned r = 0; r < N; ++r)
                    squared += norm[r][lane];
    }
    // The one-sided global faces use the same scalar definition as the oracle.
    if (interior < end && first <= interior && interior != 0) {
        GridInput tail;
        if (p) {
            tail = *p;
            if (tail.packed)
                tail.packed += (interior-first)*(3*N*N+N);
        }
        squared = grid_form_scalar_range(cells, interior, end, q, forcing,
                     p ? &tail : NULL, NULL, NULL, squared, prepared_rhs, saved_rhs);
    }
    return squared;
}

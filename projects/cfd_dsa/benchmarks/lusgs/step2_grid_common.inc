// Manufactured nonlinear five-field line. This is a solver workload, with
// a known solution and a live Jacobian, independent of CFD5IN01 snapshots.
typedef struct {
    double *d, *l, *u, *r, *packed;
} GridInput;

typedef struct {
    double d[N*N], l[N*N], u[N*N], r[N];
} GridCoefficients;
_Static_assert(sizeof(GridCoefficients) == 640, "packed cold input ABI");

static const double grid_tol = 1.0e-10;
static const double grid_target_tol = 1.0e-9;

typedef enum {
    GRID_HOST_INVALID = -1,
    GRID_HOST_SCALAR,
    GRID_HOST_NO_HASH,
    GRID_HOST_DEFERRED,
    GRID_HOST_SVE,
} GridHostMode;

static GridHostMode
grid_host_mode(const char *option)
{
    if (!option || !strcmp(option, "0")) return GRID_HOST_SCALAR;
    if (!strcmp(option, "no-hash")) return GRID_HOST_NO_HASH;
    if (!strcmp(option, "deferred")) return GRID_HOST_DEFERRED;
    if (!strcmp(option, "1")) return GRID_HOST_SVE;
    return GRID_HOST_INVALID;
}

static double
grid_form_scalar_range(size_t cells, size_t first, size_t end, const double *q,
                       const double *forcing, const GridInput *p, uint64_t *hash,
                       double *source, double squared, const double *prepared_rhs,
                       double *saved_rhs)
{
    for (size_t i = first; i < end; ++i) {
        const double *v = q + i*N;
        double left[N], right[N], dl[N], du[N];
        for (unsigned k = 0; k < N; ++k) {
            const double x = i ? v[k] - (v-N)[k] : 0;
            const double z = i+1 < cells ? v[k] - v[k+N] : 0;
            if (!prepared_rhs) {
                left[k] = (0.34 + 0.12*x*x)*x;
                right[k] = (0.34 + 0.12*z*z)*z;
            }
            dl[k] = i ? 0.34 + 0.36*x*x : 0;
            du[k] = i+1 < cells ? 0.34 + 0.36*z*z : 0;
        }
        GridCoefficients row;
        for (unsigned r = 0; r < N; ++r) {
            const double reaction = 1.0 + 0.04*r;
            double f = prepared_rhs ? 0 : (reaction + 0.21*v[r]*v[r])*v[r];
            for (unsigned k = 0; k < N; ++k) {
                const double mix = r == k ? 1.0 : (1+r+k)*0.0125;
                if (!prepared_rhs)
                    f += mix*(left[k]+right[k]);
                const unsigned j = r*N+k;
                if (p) {
                    row.l[j] = -mix*dl[k];
                    row.u[j] = -mix*du[k];
                    row.d[j] = mix*(dl[k]+du[k]) +
                        (r == k ? reaction + 0.63*v[r]*v[r] : 0);
                }
            }
            const size_t word = i*N+r;
            if (prepared_rhs) {
                row.r[r] = prepared_rhs[word];
            } else {
                row.r[r] = forcing ? forcing[word] - f : f;
                if (source) source[word] = f;
                if (saved_rhs) saved_rhs[word] = row.r[r];
                squared += row.r[r]*row.r[r];
            }
        }
        if (!p)
            continue;
        if (p->packed)
            memcpy(p->packed + (i-first)*(sizeof(row)/sizeof(double)), &row, sizeof(row));
        else {
            memcpy(p->d+i*N*N, row.d, sizeof(row.d));
            memcpy(p->l+i*N*N, row.l, sizeof(row.l));
            memcpy(p->u+i*N*N, row.u, sizeof(row.u));
            memcpy(p->r+i*N, row.r, sizeof(row.r));
        }
        if (!hash) continue;
        const double *fields[] = {row.d, row.l, row.u, row.r};
        for (unsigned field = 0; field < 4; ++field) {
            const unsigned count = field == 3 ? N : N*N;
            for (unsigned k = 0; k < count; ++k) {
                uint64_t bits;
                memcpy(&bits, &fields[field][k], sizeof(bits));
                hash[field] = (hash[field] ^ bits)*1099511628211ULL;
            }
        }
    }
    return squared;
}

static double
grid_form_range(size_t cells, size_t first, size_t end, const double *q,
                const double *forcing, const GridInput *p, uint64_t *hash,
                double *source, double squared)
{
    return grid_form_scalar_range(cells, first, end, q, forcing, p, hash,
                                  source, squared, NULL, NULL);
}

#if defined(__aarch64__) && defined(__ARM_FEATURE_SVE)
#include "step2_grid_sve.inc"
#endif

static double
grid_host_range(GridHostMode mode, size_t cells, size_t first, size_t end,
                const double *q, const double *forcing, const GridInput *p,
                uint64_t *hash, double squared, const double *prepared_rhs,
                double *saved_rhs)
{
#if defined(__aarch64__) && defined(__ARM_FEATURE_SVE)
    if (mode == GRID_HOST_SVE)
        return grid_form_sve_range(cells, first, end, q, forcing, p,
                                   squared, prepared_rhs, saved_rhs);
#endif
    if (mode <= GRID_HOST_NO_HASH)
        return grid_form_range(cells, first, end, q, forcing, p,
                               mode == GRID_HOST_SCALAR ? hash : NULL, NULL, squared);
    return grid_form_scalar_range(cells, first, end, q, forcing, p, NULL, NULL,
                                  squared, prepared_rhs, saved_rhs);
}

static double
grid_host_residual(GridHostMode mode, size_t cells, const double *q,
                   const double *forcing, double *rhs)
{
    return sqrt(grid_host_range(mode, cells, 0, cells, q, forcing, NULL,
                                NULL, 0, NULL, rhs));
}

static double
grid_form(size_t cells, const double *q, const double *forcing, const GridInput *p,
          uint64_t *hash, double *source)
{
    return sqrt(grid_form_range(cells, 0, cells, q, forcing, p, hash, source, 0));
}

static double *
grid_buffer(size_t entries)
{
    double *buf = aligned_alloc(64, (entries*sizeof(double)+63) & ~(size_t)63);
    if (!buf) {
        fputs("grid allocation failed\n", stderr);
        exit(2);
    }
    // Map all DMA pages in SE before issuing on behalf of the guest.
    volatile double *pages = buf;
    for (size_t i = 0; i < entries; i += 4096/sizeof(double))
        pages[i] = 0;
    pages[entries-1] = 0;
    return buf;
}

static uint64_t
grid_digest(const double *field, unsigned phase, size_t cells)
{
    uint64_t digest = 0;
    for (size_t i = 0; i < cells; ++i)
        for (unsigned k = 0; k < N; ++k) {
            uint64_t bits;
            memcpy(&bits, field+i*N+k, sizeof(bits));
            digest += cfd_output_word_digest(phase, i, k, bits);
        }
    return digest;
}

typedef struct {
    uint64_t cells, round;
    uint64_t input[4], output_digest;
    double outer_relative;
} GridSnapshot;

static uint64_t
grid_state_hash(size_t cells, const double *q)
{
    uint64_t hash = 1;
    for (size_t i = 0; i < cells*N; ++i) {
        uint64_t bits;
        memcpy(&bits, q+i, sizeof(bits));
        hash = (hash ^ bits)*1099511628211ULL;
    }
    return hash;
}

static GridSnapshot
grid_snapshot_start(GridHostMode mode, size_t cells, uint64_t round, uint64_t state_hash)
{
    GridSnapshot snap = {.cells = cells, .round = round, .input = {1, 1, 1, 1}};
    if (mode != GRID_HOST_SCALAR) {
        snap.input[0] = state_hash;
        snap.input[1] = snap.input[2] = snap.input[3] = 0;
    }
    return snap;
}

static void
grid_report_execution(GridHostMode mode, double epsilon)
{
    const char *hosts[] = {"0", "no-hash", "deferred", "1"};
    printf("CFD_GRID_EXECUTION host=%s pivot_epsilon=%.17g audit=post-update\n",
           hosts[mode], epsilon);
}

static int
grid_snapshot(const char *prefix, int verify, int dq_only,
              GridSnapshot *snap, double *y, double *dq)
{
    char path[4096];
    const int len = snprintf(path, sizeof(path), "%s-%04lu.bin",
        prefix, (unsigned long)snap->round);
    if (len < 0 || (size_t)len >= sizeof(path))
        return 0;
    FILE *file = fopen(path, verify ? "rb" : "wb");
    if (!file)
        return 0;
    const size_t words = snap->cells*N;
    int ok;
    if (verify) {
        GridSnapshot recorded;
        ok = fread(&recorded, sizeof(recorded), 1, file) == 1 &&
            recorded.cells == snap->cells && recorded.round == snap->round &&
            !memcmp(recorded.input, snap->input, sizeof(snap->input)) &&
            fabs(recorded.outer_relative-snap->outer_relative) <= 1e-14 &&
            (dq_only || fread(y, sizeof(double), words, file) == words) &&
            fread(dq, sizeof(double), words, file) == words && fgetc(file) == EOF;
        snap->output_digest = ok ? recorded.output_digest : 0;
    } else {
        ok = fwrite(snap, sizeof(*snap), 1, file) == 1 &&
            (dq_only || fwrite(y, sizeof(double), words, file) == words) &&
            fwrite(dq, sizeof(double), words, file) == words;
    }
    return fclose(file) == 0 && ok;
}

static void
grid_make_target(size_t cells, double *target)
{
    for (size_t i = 0; i < cells; ++i)
        for (unsigned k = 0; k < N; ++k)
            target[i*N+k] = 0.14 + k*0.09 + (double)((i*13+k*7)%97)*0.006;
}

static void
grid_apply_dq(GridHostMode mode, size_t cells, double *q, const double *dq)
{
    const size_t words = cells*N;
#if defined(__aarch64__) && defined(__ARM_FEATURE_SVE)
    if (mode == GRID_HOST_SVE) {
        for (size_t i = 0; i < words; i += svcntd()) {
            const svbool_t lanes = svwhilelt_b64((uint64_t)i, (uint64_t)words);
            const svfloat64_t sum = svadd_f64_x(lanes, svld1_f64(lanes, q+i),
                                               svld1_f64(lanes, dq+i));
            svst1_f64(lanes, q+i, sum);
        }
        return;
    }
#else
    (void)mode;
#endif
    for (size_t i = 0; i < words; ++i)
        q[i] += dq[i];
}

static double
grid_update(size_t cells, double *q, const double *dq, const double *forcing)
{
    grid_apply_dq(GRID_HOST_SCALAR, cells, q, dq);
    return grid_form(cells, q, forcing, NULL, NULL, NULL);
}

typedef struct {
    uint64_t assemble, solve, update, core, apply, residual, iteration;
} GridCycles;

typedef struct {
    GridSnapshot snap;
    GridCycles cycles;
} GridRound;

static void
grid_report_round(const GridSnapshot *snap, double outer, const GridCycles *cycles,
                  GridHostMode mode, int core_stats)
{
    printf("CFD_GRID_ROUND round=%lu", (unsigned long)snap->round);
    if (mode == GRID_HOST_SCALAR)
        printf(" d_hash=%016lx l_hash=%016lx u_hash=%016lx r_hash=%016lx",
               (unsigned long)snap->input[0], (unsigned long)snap->input[1],
               (unsigned long)snap->input[2], (unsigned long)snap->input[3]);
    else
        printf(" q_hash=%016lx", (unsigned long)snap->input[0]);
    printf(" output_digest=%016lx outer_before=%.17g outer_after=%.17g "
           "assemble_cycles=%lu solve_cycles=%lu update_cycles=%lu",
           (unsigned long)snap->output_digest, snap->outer_relative, outer,
           (unsigned long)cycles->assemble, (unsigned long)cycles->solve,
           (unsigned long)cycles->update);
    if (core_stats)
        printf(" core_cycles=%lu", (unsigned long)cycles->core);
    printf(" iteration_cycles=%lu", (unsigned long)cycles->iteration);
    if (mode >= GRID_HOST_DEFERRED)
        printf(" apply_cycles=%lu residual_cycles=%lu",
               (unsigned long)cycles->apply, (unsigned long)cycles->residual);
}

static void
grid_report_previous(GridRound *pending, double outer,
                     GridHostMode mode, int core_stats)
{
    if (!pending->snap.round)
        return;
    grid_report_round(&pending->snap, outer, &pending->cycles, mode, core_stats);
    putchar('\n');
    pending->snap.round = 0;
}

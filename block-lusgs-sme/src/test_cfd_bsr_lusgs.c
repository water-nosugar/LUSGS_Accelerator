#define _POSIX_C_SOURCE 200809L
#include "cfd_bsr_lusgs.h"
#ifdef CFD_BSR_ARM_BACKEND
#include "cfd_bsr_arm.h"
#endif

#include <fcntl.h>
#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "cfd5bsr_sha256.inc"

enum { N = CFD_BSR_N, B = CFD_BSR_BLOCK, HEADER_BYTES = 96 };
#ifdef CFD_BSR_ARM_BACKEND
static const char backend_name[] = CFD_BSR_ARM_BACKEND;
#else
static const char backend_name[] = "scalar";
#endif

typedef struct {
    CfdBsr a;
#if CFD_SME_P34_FAST_EXACT
    CfdBsr verified_split;
    CfdBsrRawView raw;
#endif
    size_t lower_blocks, upper_blocks;
    uint32_t step;
    const double *rhs, *oracle_y, *oracle_dq;
    const uint32_t *perm;
    uint32_t *slots;
    double *assembled;
} Dataset;

static uint64_t
read_le(const unsigned char *p, unsigned bytes)
{
    uint64_t value = 0;
    for (unsigned i = 0; i < bytes; ++i)
        value |= (uint64_t)p[i] << (8*i);
    return value;
}

static const uint32_t *
take_indices(const unsigned char **p, size_t count)
{
    const uint32_t *values = (const uint32_t *)*p;
    *p += count * sizeof(*values);
    return values;
}

static const double *
take_values(const unsigned char **p, size_t count)
{
    const double *values = (const double *)*p;
    *p += count * sizeof(*values);
    return values;
}

static int
valid_offsets(const uint32_t *ptr, size_t n, size_t last)
{
    if (ptr[0] != 0 || ptr[n] != last)
        return 0;
    for (size_t i = 0; i < n; ++i)
        if (ptr[i] > ptr[i+1])
            return 0;
    return 1;
}

static int
valid_schedule(const CfdBsr *a, const uint32_t *perm)
{
    unsigned char *seen = calloc(a->cells, 1);
    if (!seen)
        return 0;
    int valid = 1;
    for (size_t i = 0; i < a->cells; ++i) {
        if (perm[i] >= a->cells || seen[perm[i]]) {
            valid = 0;
            break;
        }
        seen[perm[i]] = 1;
    }
    free(seen);
    if (!valid)
        return 0;

    for (size_t k = 0; k < a->levels; ++k) {
        size_t begin = a->level_ptr[k], end = a->level_ptr[k+1];
        if (begin == end)
            return 0;
        for (size_t i = begin; i < end; ++i) {
            for (size_t j = a->lower.row_ptr[i]; j < a->lower.row_ptr[i+1]; ++j)
                if (a->lower.columns[j] >= begin)
                    return 0;
            size_t row = a->cells - 1 - i;
            for (size_t j = a->upper.row_ptr[row]; j < a->upper.row_ptr[row+1]; ++j)
                if (a->upper.columns[j] < end || a->upper.columns[j] >= a->cells)
                    return 0;
        }
    }
    return 1;
}

static const char *
parse_dataset(const unsigned char *file, size_t size, Dataset *d, int host_verified)
{
    _Static_assert(sizeof(double) == 8 && DBL_MANT_DIG == 53, "binary64 required");
    const uint16_t endian = 1;
    if (*(const unsigned char *)&endian != 1)
        return "little-endian host required";
    if (size < HEADER_BYTES || memcmp(file, "CFD5BSR1", 8) ||
        read_le(file+8, 4) != 1 || read_le(file+12, 4) != N ||
        !read_le(file+16, 4) || read_le(file+20, 4) != 0)
        return "invalid header";

    uint64_t n = read_le(file+24, 8), levels = read_le(file+32, 8);
    uint64_t l = read_le(file+40, 8), u = read_le(file+48, 8);
    uint64_t length = read_le(file+56, 8);
    if (!levels || levels > n || n > UINT32_MAX || l > UINT32_MAX || u > UINT32_MAX)
        return "invalid dimensions";
    uint64_t index_bytes = 4 * (levels + 1 + n + 2*(n+1) + l + u);
    size_t padding = (size_t)((8 - index_bytes % 8) % 8);
    uint64_t scalars = B*(n+l+u) + 3*N*n;
    if (length != size-HEADER_BYTES || length != index_bytes + padding + 8*scalars)
        return "invalid file size";

    const unsigned char *p = file + HEADER_BYTES;
    if (!host_verified) {
        unsigned char digest[32];
        sha256_payload(p, (size_t)length, digest);
        if (memcmp(digest, file + 64, sizeof(digest)))
            return "payload SHA-256 mismatch";
    }

    d->step = (uint32_t)read_le(file+16, 4);
    d->lower_blocks = (size_t)l;
    d->upper_blocks = (size_t)u;
    CfdBsr *a = &d->a;
    a->cells = (size_t)n;
    a->levels = (size_t)levels;
    a->level_ptr = take_indices(&p, (size_t)levels+1);
    const uint32_t *perm = d->perm = take_indices(&p, (size_t)n);
    a->lower.row_ptr = take_indices(&p, (size_t)n+1);
    a->lower.columns = take_indices(&p, (size_t)l);
    a->upper.row_ptr = take_indices(&p, (size_t)n+1);
    a->upper.columns = take_indices(&p, (size_t)u);
    if (padding && read_le(p, (unsigned)padding))
        return "nonzero padding";
    p += padding;

    const double *values = (const double *)p;
    for (size_t i = 0; i < scalars; ++i)
        if (!isfinite(values[i]))
            return "nonfinite input";
    a->diagonal = take_values(&p, (size_t)(B*n));
    a->lower.blocks = take_values(&p, (size_t)(B*l));
    a->upper.blocks = take_values(&p, (size_t)(B*u));
    d->rhs = take_values(&p, (size_t)(N*n));
    d->oracle_y = take_values(&p, (size_t)(N*n));
    d->oracle_dq = take_values(&p, (size_t)(N*n));

    if (!valid_offsets(a->level_ptr, a->levels, a->cells) ||
        !valid_offsets(a->lower.row_ptr, a->cells, d->lower_blocks) ||
        !valid_offsets(a->upper.row_ptr, a->cells, d->upper_blocks) ||
        !valid_schedule(a, perm))
        return "invalid row offsets, permutation, or level dependencies";
    return NULL;
}

#ifndef CFD_BSR_GEM5
static double
seconds(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) {
        perror("clock_gettime");
        exit(2);
    }
    return (double)t.tv_sec + 1e-9*(double)t.tv_nsec;
}
#endif

static void
roi_begin(void)
{
#ifdef CFD_BSR_GEM5
    register uint64_t x0 __asm__("x0") = 0;
    register uint64_t x1 __asm__("x1") = 0;
    __asm__ __volatile__("dsb sy\n\t.inst 0xff400110\n\tisb" : "+r"(x0), "+r"(x1) :: "memory");
#endif
}

static void
roi_end(void)
{
#ifdef CFD_BSR_GEM5
    register uint64_t x0 __asm__("x0") = 0;
    register uint64_t x1 __asm__("x1") = 0;
    __asm__ __volatile__("dsb sy\n\t.inst 0xff410110\n\tisb" : "+r"(x0), "+r"(x1) :: "memory");
#endif
}

static int
verify_vector(const char *name, const double *actual, const double *oracle,
              const double *normalizer, size_t size, double tolerance)
{
    double max_error = 0.0, scale = 0.0;
    for (size_t i = 0; i < size; ++i) {
        if (!isfinite(actual[i]) || !isfinite(oracle[i]))
            return 0;
        max_error = fmax(max_error, fabs(actual[i] - oracle[i]));
        scale = fmax(scale, fabs(normalizer[i]));
    }
    double error_sq = 0.0, ref_sq = 0.0;
    if (scale) {
        for (size_t i = 0; i < size; ++i) {
            double delta = (actual[i] - oracle[i]) / scale;
            double ref = normalizer[i] / scale;
            error_sq += delta*delta;
            ref_sq += ref*ref;
        }
    }
    double relative = scale ? sqrt(error_sq / ref_sq) : (max_error == 0 ? 0 : INFINITY);
    printf("oracle_%s relative_l2=%.17g max_abs=%.17g\n", name, relative, max_error);
    return isfinite(relative) && relative <= tolerance;
}

/* Attach an actual original-order snapshot. Verify each slot before timing.
 * Read via stdio because the raw FP64 section can start at a 4-byte offset. */
static int
attach_snapshot(Dataset *d, const char *path)
{
    const size_t n = d->a.cells, z = n + d->lower_blocks + d->upper_blocks;
    FILE *file = fopen(path, "rb");
    if (!file)
        return 0;
    unsigned char h[40];
    uint32_t *ptr = calloc(n+1, sizeof(*ptr));
    uint32_t *col = calloc(z, sizeof(*col));
    d->slots = calloc(z, sizeof(*d->slots));
    d->assembled = calloc(z, B*sizeof(*d->assembled));
    int ok = ptr && col && d->slots && d->assembled &&
        fread(h, 1, sizeof(h), file) == sizeof(h) && !memcmp(h, "CFD5RAW1", 8) &&
        read_le(h+8,4)==1 && read_le(h+12,4)==N && read_le(h+16,4)==d->step &&
        read_le(h+20,4)==0 && read_le(h+24,8)==n && read_le(h+32,8)==z &&
        fread(ptr,sizeof(*ptr),n+1,file)==n+1 && valid_offsets(ptr,n,z) &&
        fread(col,sizeof(*col),z,file)==z && fread(d->assembled,B*sizeof(double),z,file)==z;
    uint32_t *lower = NULL, *upper = NULL;
    if (ok) {
        lower = d->slots+n;
        upper = lower+d->lower_blocks;
    }
    for (size_t i=0; ok && i<n; ++i) {
        size_t row=d->perm[i], rev=n-1-i, l=d->a.lower.row_ptr[i], u=d->a.upper.row_ptr[rev];
        size_t begin=ptr[row], end=ptr[row+1];
        ok = begin<end && col[begin]==row &&
             !memcmp(d->assembled+B*begin, d->a.diagonal+B*i, B*sizeof(double));
        d->slots[i]=begin;
        for (size_t j=begin+1; ok && j<end; ++j) {
            const int below=col[j]<row;
            const CfdBsrTriangle *t=below ? &d->a.lower : &d->a.upper;
            const size_t slot=below ? l++ : u++;
            ok = slot<t->row_ptr[(below ? i : rev)+1] &&
                 d->perm[t->columns[slot]]==col[j] &&
                 !memcmp(d->assembled+B*j, t->blocks+B*slot, B*sizeof(double));
            if (ok) (below ? lower : upper)[slot]=j;
        }
        ok = ok && l==d->a.lower.row_ptr[i+1] && u==d->a.upper.row_ptr[rev+1];
    }
#if CFD_SME_P34_FAST_EXACT
    if (ok) {
        uint32_t *inverse = malloc(n*sizeof(*inverse));
        if (inverse) {
            for (size_t i = 0; i < n; ++i)
                inverse[d->perm[i]] = (uint32_t)i;
            d->raw = (CfdBsrRawView){ptr, col, d->perm, inverse, d->assembled};
            ptr = col = NULL;
        }
    }
#endif
    free(ptr);
    free(col);
    fclose(file);
    if (ok) {
#if CFD_SME_P34_FAST_EXACT
        d->verified_split = d->a;
#endif
        d->a.diagonal_slots=d->slots;
        d->a.lower.slots=lower;
        d->a.upper.slots=upper;
        d->a.diagonal=d->a.lower.blocks=d->a.upper.blocks=d->assembled;
    }
    return ok;
}

static int
benchmark(const Dataset *d, int sweep_only, CfdBsrResidual residual)
{
    size_t cells = d->a.cells, size = N*cells;
    CfdBsrFactor *factors = calloc(cells, sizeof(*factors));
    uint8_t *swaps = calloc(size, sizeof(*swaps));
    double *vectors = calloc(size, 4*sizeof(*vectors));
#ifdef CFD_BSR_ARM_BACKEND
    CfdBsrArm *context = NULL;
    CfdBsrApply apply = cfd_bsr_arm_apply;
#else
    void *context = NULL;
    CfdBsrApply apply = NULL;
#endif
    int rc = 2;
    if (!factors || !swaps || !vectors) {
        perror("BSR workspace allocation");
        goto done;
    }

    CfdBsrWork work = {factors, swaps, vectors, vectors + size, vectors + 2*size};
    double *dq = vectors + 3*size;
    CfdBsrFactorReport factor_report;
    printf("CFD5BSR1 step=%" PRIu32 " cells=%zu levels=%zu lower=%zu upper=%zu\n",
           d->step, cells, d->a.levels, d->lower_blocks, d->upper_blocks);
    printf("BSR_BENCHMARK backend=%s\n", backend_name);
#ifdef CFD_BSR_GEM5
    printf("BSR_ROI_ORDER prepare,sweep%s\n", sweep_only ? "" : ",solve");
#endif
#if CFD_SME_P34_FP32 && !defined(CFD_BSR_GEM5)
    struct rusage before_prepare, after_prepare;
    const int have_prepare_usage = getrusage(RUSAGE_SELF, &before_prepare) == 0;
#endif
    roi_begin();
#ifndef CFD_BSR_GEM5
    double start = seconds();
#endif
#ifdef CFD_BSR_ARM_BACKEND
#if CFD_SME_P34_FAST_EXACT
    const CfdBsr *split = d->verified_split.cells ? &d->verified_split : &d->a;
    int ok = cfd_bsr_arm_p34_prepare_verified(&d->a, split, d->raw, &context, &factor_report);
#else
    int ok = cfd_bsr_arm_prepare(&d->a, &context, &factor_report);
#endif
#else
    int ok = cfd_bsr_prepare(&d->a, &work, &factor_report);
#endif
#ifndef CFD_BSR_GEM5
    double factor_time = seconds()-start;
#endif
    roi_end();
#if CFD_SME_P34_FP32 && !defined(CFD_BSR_GEM5)
    if (have_prepare_usage && getrusage(RUSAGE_SELF, &after_prepare) == 0)
        printf("BSR_PREPARE_RUSAGE process_peak_rss_kib=%ld minor_faults=%ld major_faults=%ld\n",
               after_prepare.ru_maxrss, after_prepare.ru_minflt - before_prepare.ru_minflt,
               after_prepare.ru_majflt - before_prepare.ru_majflt);
#endif
    if (!ok) {
        if (factor_report.rejected_cell != SIZE_MAX)
            fprintf(stderr, "diagonal factorization rejected logical cell %zu\n",
                    factor_report.rejected_cell);
        else
            fputs("could not prepare the BSR backend\n", stderr);
        goto done;
    }

    roi_begin();
#ifndef CFD_BSR_GEM5
    start = seconds();
#endif
    if (apply)
        apply(context, &d->a, &work, d->rhs, dq);
    else
        cfd_bsr_sweep(&d->a, &work, d->rhs, dq);
#ifndef CFD_BSR_GEM5
    double sweep_time = seconds()-start;
#endif
    roi_end();
#ifndef CFD_BSR_GEM5
    printf("factor_seconds=%.9f sweep_seconds=%.9f ", factor_time, sweep_time);
#endif
    printf("fallback_blocks=%zu min_unpivoted_abs=%.17g\n",
           factor_report.fallback_blocks, factor_report.min_unpivoted_abs);
#ifdef CFD_BSR_ARM_BACKEND
    cfd_bsr_arm_report(context);
#endif
#if CFD_SME_P34_FP32
    const double sweep_tol = cfd_bsr_arm_p34_sweep_tolerance(context);
#else
    const double sweep_tol = 1e-12;
#endif
    int forward_ok = verify_vector("y", work.forward, d->oracle_y, d->oracle_y, size, sweep_tol);
    int backward_ok = verify_vector("dq", dq, d->oracle_dq, d->oracle_dq, size, sweep_tol);
    if (!forward_ok || !backward_ok) {
        fputs("LU-SGS sweep differs from the dataset oracle\n", stderr);
        goto done;
    }

    if (!sweep_only) {
        CfdBsrSolveReport solved;
        roi_begin();
#ifndef CFD_BSR_GEM5
        start = seconds();
#endif
#if CFD_SME_P34
        (void)residual;
        CfdBsrStatus status = cfd_bsr_arm_p34_solve(
            context, &d->a, &work, d->rhs, dq, CFD_BSR_TOLERANCE, CFD_BSR_MAX_SWEEPS, &solved);
#elif CFD_SME_PHASE2 >= 2
        (void)residual;
        CfdBsrStatus status = cfd_bsr_arm_phase2_solve(
            context, &d->a, &work, d->rhs, dq, CFD_BSR_TOLERANCE, CFD_BSR_MAX_SWEEPS, &solved);
#else
        CfdBsrStatus status = cfd_bsr_solve_with_residual(
            &d->a, &work, d->rhs, dq, CFD_BSR_TOLERANCE, CFD_BSR_MAX_SWEEPS,
            &solved, apply, residual, context);
#endif
#ifndef CFD_BSR_GEM5
        double solve_time = seconds()-start;
#endif
        roi_end();
        printf("BSR_SOLVE_NS sweep=%" PRIu64 " update=%" PRIu64
               " residual=%" PRIu64 " norm=%" PRIu64 "\n", solved.sweep_ns,
               solved.update_ns, solved.residual_ns, solved.norm_ns);
        printf("linear_sweeps=%zu first_relative_residual=%.17g relative_residual=%.17g "
               "tolerance=%.1g",
               solved.sweeps, solved.first_relative_residual, solved.relative_residual,
               CFD_BSR_TOLERANCE);
#ifndef CFD_BSR_GEM5
        printf(" linear_seconds=%.9f", solve_time);
#endif
        putchar('\n');
        if (status != CFD_BSR_CONVERGED) {
            fputs("linear residual failed to reach the tolerance\n", stderr);
            goto done;
        }
        /* Re-evaluate the final solution independently of the selected backend. */
        cfd_bsr_compute_residual(&d->a, d->rhs, dq, work.forward);
        const double b_norm = cfd_bsr_l2_norm(d->rhs, size);
        const double r_norm = cfd_bsr_l2_norm(work.forward, size);
        const double checked = b_norm ? r_norm / b_norm : r_norm;
        printf("checked_relative_residual=%.17g\n", checked);
        if (!isfinite(checked) || checked > CFD_BSR_TOLERANCE ||
            !verify_vector("residual", work.residual, work.forward, d->rhs, size, 1e-12)) {
            fputs("Independent scalar residual check failed\n", stderr);
            goto done;
        }
    }
    puts("CFD_BSR_LUSGS_PASS");
    rc = 0;

done:
#ifdef CFD_BSR_ARM_BACKEND
    cfd_bsr_arm_free(context);
#endif
    free(vectors);
    free(swaps);
    free(factors);
    return rc;
}

int
main(int argc, char **argv)
{
    const char *assembled = NULL;
    int sweep_only = 0, host_verified = 0;
    CfdBsrResidual residual = NULL;
#ifdef CFD_BSR_V37
    residual = cfd_bsr_v37_residual;
#endif
#ifdef CFD_SME_RESIDUAL
    residual = cfd_sme_residual;
#endif
    int valid = argc >= 2;
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--assembled-snapshot") && i+1<argc)
            assembled = argv[++i];
        else if (strcmp(argv[i], "--sweep-only") == 0)
            sweep_only = 1;
#ifdef CFD_BSR_V37
        else if (strcmp(argv[i], "--v37-scalar-residual") == 0)
            residual = NULL;
#endif
#ifdef CFD_BSR_GEM5
        else if (strcmp(argv[i], "--host-verified") == 0)
            host_verified = 1;
#endif
        else
            valid = 0;
    }
    if (!valid) {
        fprintf(stderr, "usage: %s FILE.cfd5bsr [--sweep-only]\n", argv[0]);
        return 2;
    }
    int fd = open(argv[1], O_RDONLY);
    if (fd < 0) {
        perror(argv[1]);
        return 2;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_size < HEADER_BYTES || (uintmax_t)st.st_size > SIZE_MAX) {
        fprintf(stderr, "invalid dataset file: %s\n", argv[1]);
        close(fd);
        return 2;
    }
    size_t size = (size_t)st.st_size;
    const unsigned char *mapping = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (mapping == MAP_FAILED) {
        perror("mmap");
        return 2;
    }
    Dataset d = {0};
    const char *error = parse_dataset(mapping, size, &d, host_verified);
    int result = 2;
    if (error)
        fprintf(stderr, "%s: %s\n", argv[1], error);
    else if (assembled && !attach_snapshot(&d, assembled))
        fputs("assembled snapshot disagrees with benchmark input\n", stderr);
    else
        result = benchmark(&d, sweep_only, residual);
    free(d.slots);
#if CFD_SME_P34_FAST_EXACT
    free((void *)d.raw.row);
    free((void *)d.raw.column);
    free((void *)d.raw.raw_to_logical);
#endif
    free(d.assembled);
    munmap((void *)mapping, size);
    return result;
}

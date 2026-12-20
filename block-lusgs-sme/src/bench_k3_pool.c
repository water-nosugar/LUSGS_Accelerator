// SPDX-License-Identifier: BSD-3-Clause
// Phase 11 real-hardware ablation driver for 9C1 workspace pool & fixed-topology
// Symbolic Prepare reuse (cold vs pool vs sym-check vs sym-fixed).
// Supports:
//   - multi-step runs (--steps S) in one process (Step 0 cold init + Steps 1..S-1 warm)
//   - synthetic per-block coefficient & RHS mutation across steps (--mutate)
//   - inter-step cache disturbance (--evict-mb M)
//   - bitwise equality check vs independent cold 9C1 AND FP64 scalar oracle on Step 0 & Step S-1
#define _POSIX_C_SOURCE 200809L
#include "cfd_bsr_arm.h"
#include "cfd_bsr_lusgs.h"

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
#include <unistd.h>

#include "cfd5bsr_sha256.inc"
#if CFD_P20
#include "cfd_bsr_p20.h"
#endif

enum { N = CFD_BSR_N, B = CFD_BSR_BLOCK, HEADER_BYTES = 96 };

typedef struct {
    CfdBsr a;
    size_t lower_blocks, upper_blocks, total_blocks;
    uint32_t step;
    const double *rhs;
    const uint32_t *perm;
    uint32_t *slots;
    double *assembled;
} Dataset;

static uint64_t
read_le(const unsigned char *p, unsigned bytes)
{
    uint64_t value = 0;
    for (unsigned i = 0; i < bytes; ++i)
        value |= (uint64_t)p[i] << (8 * i);
    return value;
}

static const uint32_t *
take_indices(const unsigned char **p, size_t count)
{
    const uint32_t *v = (const uint32_t *)*p;
    *p += count * sizeof(*v);
    return v;
}

static const double *
take_values(const unsigned char **p, size_t count)
{
    const double *v = (const double *)*p;
    *p += count * sizeof(*v);
    return v;
}

static int
valid_offsets(const uint32_t *ptr, size_t n, size_t last)
{
    if (ptr[0] != 0 || ptr[n] != last)
        return 0;
    for (size_t i = 0; i < n; ++i)
        if (ptr[i] > ptr[i + 1])
            return 0;
    return 1;
}

static const char *
parse_dataset(const unsigned char *file, size_t size, Dataset *d)
{
    if (size < HEADER_BYTES || memcmp(file, "CFD5BSR1", 8) ||
        read_le(file + 8, 4) != 1 || read_le(file + 12, 4) != N ||
        !read_le(file + 16, 4) || read_le(file + 20, 4) != 0)
        return "invalid header";
    uint64_t n = read_le(file + 24, 8), levels = read_le(file + 32, 8);
    uint64_t l = read_le(file + 40, 8), u = read_le(file + 48, 8);
    uint64_t length = read_le(file + 56, 8);
    if (!n || !levels || levels > n || n > UINT32_MAX || l > UINT32_MAX ||
        u > UINT32_MAX || n + l + u > UINT32_MAX)
        return "invalid dimensions";
    uint64_t index_bytes = 4 * (levels + 1 + n + 2 * (n + 1) + l + u);
    size_t padding = (size_t)((8 - index_bytes % 8) % 8);
    uint64_t scalars = B * (n + l + u) + 3 * N * n;
    if (length != size - HEADER_BYTES || length != index_bytes + padding + 8 * scalars)
        return "invalid file size";
    const unsigned char *p = file + HEADER_BYTES;
    unsigned char digest[32];
    sha256_payload(p, (size_t)length, digest);
    if (memcmp(digest, file + 64, sizeof(digest)))
        return "payload SHA-256 mismatch";
    d->step = (uint32_t)read_le(file + 16, 4);
    d->lower_blocks = (size_t)l;
    d->upper_blocks = (size_t)u;
    d->total_blocks = (size_t)(n + l + u);
    CfdBsr *a = &d->a;
    a->cells = (size_t)n;
    a->levels = (size_t)levels;
    a->level_ptr = take_indices(&p, (size_t)levels + 1);
    d->perm = take_indices(&p, (size_t)n);
    a->lower.row_ptr = take_indices(&p, (size_t)n + 1);
    a->lower.columns = take_indices(&p, (size_t)l);
    a->upper.row_ptr = take_indices(&p, (size_t)n + 1);
    a->upper.columns = take_indices(&p, (size_t)u);
    if (!valid_offsets(a->level_ptr, levels, n) ||
        !valid_offsets(a->lower.row_ptr, n, l) || !valid_offsets(a->upper.row_ptr, n, u))
        return "invalid row or level offsets";
    for (size_t i = 0; i < n; ++i)
        if (d->perm[i] >= n) return "invalid permutation";
    for (size_t i = 0; i < l; ++i)
        if (a->lower.columns[i] >= n) return "invalid lower column";
    for (size_t i = 0; i < u; ++i)
        if (a->upper.columns[i] >= n) return "invalid upper column";
    p += padding;
    a->diagonal = take_values(&p, (size_t)(B * n));
    a->lower.blocks = take_values(&p, (size_t)(B * l));
    a->upper.blocks = take_values(&p, (size_t)(B * u));
    d->rhs = take_values(&p, (size_t)(N * n));
    return NULL;
}

static int
attach_snapshot(Dataset *d, const char *path)
{
    const size_t n = d->a.cells, z = d->total_blocks;
    FILE *file = fopen(path, "rb");
    if (!file)
        return 0;
    unsigned char h[40];
    uint32_t *ptr = calloc(n + 1, sizeof(*ptr));
    uint32_t *col = calloc(z, sizeof(*col));
    d->slots = calloc(z, sizeof(*d->slots));
    d->assembled = calloc(z, B * sizeof(*d->assembled));
    int ok = ptr && col && d->slots && d->assembled &&
        fread(h, 1, sizeof(h), file) == sizeof(h) && !memcmp(h, "CFD5RAW1", 8) &&
        read_le(h + 8, 4) == 1 && read_le(h + 12, 4) == N && read_le(h + 16, 4) == d->step &&
        read_le(h + 20, 4) == 0 && read_le(h + 24, 8) == n && read_le(h + 32, 8) == z &&
        fread(ptr, sizeof(*ptr), n + 1, file) == n + 1 && valid_offsets(ptr, n, z) &&
        fread(col, sizeof(*col), z, file) == z &&
        fread(d->assembled, B * sizeof(double), z, file) == z;
    uint32_t *lower = ok ? d->slots + n : NULL;
    uint32_t *upper = ok ? lower + d->lower_blocks : NULL;
    for (size_t i = 0; ok && i < n; ++i) {
        size_t row = d->perm[i], rev = n - 1 - i;
        size_t l = d->a.lower.row_ptr[i], u = d->a.upper.row_ptr[rev];
        size_t begin = ptr[row], end = ptr[row + 1];
        ok = begin < end && col[begin] == row &&
             !memcmp(d->assembled + B * begin, d->a.diagonal + B * i, B * sizeof(double));
        d->slots[i] = (uint32_t)begin;
        for (size_t j = begin + 1; ok && j < end; ++j) {
            int below = col[j] < row;
            const CfdBsrTriangle *t = below ? &d->a.lower : &d->a.upper;
            size_t slot = below ? l++ : u++;
            ok = slot < t->row_ptr[(below ? i : rev) + 1] &&
                 d->perm[t->columns[slot]] == col[j] &&
                 !memcmp(d->assembled + B * j, t->blocks + B * slot, B * sizeof(double));
            if (ok)
                (below ? lower : upper)[slot] = (uint32_t)j;
        }
        ok = ok && l == d->a.lower.row_ptr[i + 1] && u == d->a.upper.row_ptr[rev + 1];
    }
    free(ptr);
    free(col);
    fclose(file);
    if (ok) {
        d->a.diagonal_slots = d->slots;
        d->a.lower.slots = lower;
        d->a.upper.slots = upper;
        d->a.diagonal = d->a.lower.blocks = d->a.upper.blocks = d->assembled;
    }
    return ok;
}

static double
rel_l2_error(const double *got, const double *ref, size_t n)
{
    double scale = 0.0;
    for (size_t i = 0; i < n; ++i) {
        if (!isfinite(got[i]) || !isfinite(ref[i]))
            return INFINITY;
        scale = fmax(scale, fabs(ref[i]));
    }
    if (scale == 0.0) {
        for (size_t i = 0; i < n; ++i)
            if (got[i] != 0.0) return INFINITY;
        return 0.0;
    }
    double esq = 0.0, rsq = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double d = (got[i] - ref[i]) / scale;
        double r = ref[i] / scale;
        esq += d * d;
        rsq += r * r;
    }
    return sqrt(esq / rsq);
}

static int
verify_against_cold_and_oracle(const CfdBsr *a, const double *rhs, const double *got,
                               double *out_rel_err, int *out_bitwise_eq)
{
    const size_t cells = a->cells, vals = cells * N;
    double *cold = calloc(vals, sizeof(double));
    double *ref = calloc(vals, sizeof(double));
    CfdBsrFactor *facs = calloc(cells, sizeof(*facs));
    uint8_t *swaps = calloc(vals, sizeof(*swaps));
    double *wbuf = calloc(3 * vals, sizeof(double));
    if (!cold || !ref || !facs || !swaps || !wbuf)
        abort();

    CfdBsrFactorReport fr;
    CfdBsrSolveReport sr;
    CfdBsrK3Timing tm;
    int ok = cfd_bsr_arm_k3_once(a, rhs, cold, &fr, &sr, &tm, 0) == CFD_BSR_CONVERGED;
    *out_bitwise_eq = ok && (memcmp(got, cold, vals * sizeof(double)) == 0);

    CfdBsrWork w = {facs, swaps, wbuf, wbuf + vals, wbuf + 2 * vals};
    ok = ok && cfd_bsr_prepare(a, &w, &fr) &&
         cfd_bsr_solve_with_residual(a, &w, rhs, ref, -1.0, 3, &sr, NULL, NULL, NULL) == CFD_BSR_CONVERGED;
    *out_rel_err = ok ? rel_l2_error(got, ref, vals) : INFINITY;

    free(cold); free(ref); free(facs); free(swaps); free(wbuf);
#if CFD_P18
    // Mixed arithmetic has independent rounding. Still report both cold
    // bit comparisons and enforce exact repeatability for identical inputs.
    return ok && isfinite(*out_rel_err) && *out_rel_err < 1e-5;
#else
    return ok && *out_bitwise_eq && isfinite(*out_rel_err) && *out_rel_err < 1e-5;
#endif
}

static volatile uint64_t g_evict_sink;

static void
evict_caches(unsigned char *buf, size_t bytes, unsigned salt)
{
    uint64_t acc = salt;
    for (size_t i = 0; i < bytes; i += 64) {
        buf[i] = (unsigned char)(buf[i] + salt + 1);
        acc += buf[i];
    }
    g_evict_sink = acc;
}

int
main(int argc, char **argv)
{
    const char *ds_path = NULL, *raw_path = NULL, *mode_str = "cold";
#if CFD_P12
    const char *schedule = "p11";
#if CFD_P17
    const char *p17 = NULL;
    unsigned policy = 0;
#endif
#endif
    int steps = 11, mutate = 0, evict_mb = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--assembled-snapshot") && i + 1 < argc) raw_path = argv[++i];
#if CFD_P17
        else if (!strcmp(argv[i], "--p17") && i + 1 < argc) p17 = argv[++i];
#endif
        else if (!strcmp(argv[i], "--mode") && i + 1 < argc) mode_str = argv[++i];
#if CFD_P12
        else if (!strcmp(argv[i], "--schedule") && i + 1 < argc) schedule = argv[++i];
#endif
        else if (!strcmp(argv[i], "--steps") && i + 1 < argc) steps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--mutate")) mutate = 1;
        else if (!strcmp(argv[i], "--evict-mb") && i + 1 < argc) evict_mb = atoi(argv[++i]);
        else if (!ds_path) ds_path = argv[i];
        else { fprintf(stderr, "Unknown arg: %s\n", argv[i]); return 2; }
    }
    if (!ds_path || !raw_path || steps < 1 || evict_mb < 0) {
        fprintf(stderr, "Usage: %s DATASET --assembled-snapshot RAW --mode cold|pool|sym-check|sym-fixed [--steps S] [--mutate] [--evict-mb M]"
#if CFD_P12
                " [--schedule p11|tail|publish|12a|12b1|12b2|12b3"
#if CFD_P12_CD
#if CFD_P13
#if CFD_P13_BCD
#if CFD_P14
#if CFD_P15
                "|158n (T8 without C3)"
#if CFD_P16
#if CFD_P17
                "|16r1 --p17 [01][01][0-3][468][468]"
#endif
                "|16[sfr][0-7] (split/fused/rolling, 128 << exponent)"
#endif
#endif
                "|14[0-9a-f][rf] (reference/fast C3)"
#endif
                "|13a1b1+MODE|13a2b1c+MODE (b2,c1,c2,c3,d0,ds,d1,d256,d512,bc,bcd)"
#endif
                "|13a1|13a2|13b1|13clear|13a1b1|13a2b1 (append c for FAR_2)"
#endif
                "|12c1|12c2|12c4|12v2|12d1|12d8|12d24|12d3|12cd"
#if CFD_P12_LOAD
                "|12d3l|12cdl"
#endif
#endif
                "]"
#endif
                "\n", argv[0]);
        return 2;
    }

    CfdBsrK3ReuseMode mode;
    if (!strcmp(mode_str, "cold")) mode = CFD_K3_REUSE_NONE;
    else if (!strcmp(mode_str, "pool")) mode = CFD_K3_REUSE_POOL;
    else if (!strcmp(mode_str, "sym-check")) mode = CFD_K3_REUSE_SYM_CHECK;
    else if (!strcmp(mode_str, "sym-fixed")) mode = CFD_K3_REUSE_SYM_FIXED;
    else { fprintf(stderr, "Invalid --mode %s\n", mode_str); return 2; }

#if CFD_P12
    const unsigned a = CFD_K3_SVE_TAIL | CFD_K3_PUBLISH;
    unsigned flags;
    if (!strcmp(schedule, "p11")) flags = 0;
    else if (!strcmp(schedule, "tail")) flags = CFD_K3_SVE_TAIL;
    else if (!strcmp(schedule, "publish")) flags = CFD_K3_PUBLISH;
    else if (!strcmp(schedule, "12a")) flags = a;
    else if (!strcmp(schedule, "12b1")) flags = a | CFD_K3_EARLY_LOAD;
    else if (!strcmp(schedule, "12b2")) flags = a | CFD_K3_LATE_STORE;
    else if (!strcmp(schedule, "12b3")) flags = a | CFD_K3_EARLY_LOAD | CFD_K3_LATE_STORE;
#if CFD_P12_CD
#if CFD_P12_LOAD
    else if (!strcmp(schedule, "12d3l"))
        flags = a | CFD_K3_D_OFFSET | CFD_K3_STAGGER | CFD_K3_EARLY_NEIGHBORS;
    else if (!strcmp(schedule, "12cdl"))
        flags = a | CFD_K3_D_OFFSET | CFD_K3_STAGGER | CFD_K3_EARLY_NEIGHBORS | CFD_K3_FAR_2;
#endif
#if CFD_P13
#if CFD_P14
#if CFD_P15
#if CFD_P16
    else if (!strncmp(schedule, "16", 2)) {
        if (strlen(schedule) != 4 || schedule[3] < '0' || schedule[3] > '7' ||
            !strchr("sfr", schedule[2])) return 2;
        flags = CFD_K3_P16_BASE | ((unsigned)(schedule[3]-'0') << CFD_K3_TILE_SIZE_SHIFT) |
                (schedule[2] == 's' ? CFD_K3_TILE_SPLIT :
                 schedule[2] == 'f' ? CFD_K3_TILE_FUSE : CFD_K3_TILE_ROLL);
    }
#endif
    else if (!strcmp(schedule, "158n")) {
        flags = a | CFD_K3_D_OFFSET | CFD_K3_STAGGER | CFD_K3_NARROW_PAIR |
                CFD_K3_ROLL | CFD_K3_PACK_UT | (8u << CFD_K3_T_SHIFT);
    }
#endif
    else if (!strncmp(schedule, "14", 2)) {
        static const char ids[] = "0123456789abcdef";
        const char *id = strchr(ids, schedule[2]);
        if (strlen(schedule) != 4 || !id ||
            (schedule[3] != 'r' && schedule[3] != 'f')) {
            fprintf(stderr, "Invalid --schedule %s\n", schedule);
            return 2;
        }
        flags = a | CFD_K3_D_OFFSET | CFD_K3_STAGGER | CFD_K3_NARROW_PAIR |
                CFD_K3_ROLL | CFD_K3_PACK_UT | CFD_K3_HINT_FIRST | CFD_K3_HINT_THREE |
                CFD_K3_FAR_2 | ((unsigned)(id-ids) << CFD_K3_T_SHIFT);
        if (schedule[3] == 'f') flags |= CFD_K3_FAST_C3;
    }
#endif
    else if (!strncmp(schedule, "13", 2)) {
        static const struct { const char *name; unsigned bits; } variants[] = {
            {"13a1", CFD_K3_TRN_PAIR}, {"13a2", CFD_K3_NARROW_PAIR},
            {"13b1", CFD_K3_ROLL}, {"13clear", CFD_K3_BANK_CLEAR},
            {"13a1b1", CFD_K3_TRN_PAIR | CFD_K3_ROLL},
            {"13a2b1", CFD_K3_NARROW_PAIR | CFD_K3_ROLL}
        };
        flags = 0;
        for (size_t j = 0; j < sizeof(variants)/sizeof(variants[0]); ++j) {
            size_t len = strlen(variants[j].name);
            if (strncmp(schedule, variants[j].name, len)) continue;
            const char *suffix = schedule + len;
#if CFD_P13_BCD
            if (variants[j].bits & CFD_K3_ROLL) {
                const char *sub = suffix + (*suffix == 'c');
                if (*sub == '+') {
                    const unsigned c3 = CFD_K3_HINT_FIRST | CFD_K3_HINT_THREE;
                    const struct { const char *name; unsigned bits; } extras[] = {
                        {"b2", CFD_K3_PACK_UT}, {"c1", CFD_K3_HINT_FIRST},
                        {"c2", CFD_K3_HINT_THREE}, {"c3", c3},
                        {"d0", CFD_K3_F1_FULL}, {"ds", CFD_K3_F1_SPLIT},
                        {"d1", CFD_K3_F1_LAYER}, {"d256", CFD_K3_F1_256},
                        {"d512", CFD_K3_F1_512}, {"bc", CFD_K3_PACK_UT | c3},
                        {"bcd", CFD_K3_PACK_UT | c3 | CFD_K3_F1_512},
                        {"bd", CFD_K3_PACK_UT | CFD_K3_F1_512},
                    };
                    for (size_t k = 0; k < sizeof(extras)/sizeof(extras[0]); ++k)
                        if (!strcmp(sub+1, extras[k].name)) {
                            flags = a | CFD_K3_D_OFFSET | CFD_K3_STAGGER |
                                    variants[j].bits | extras[k].bits;
                            if (*suffix == 'c') flags |= CFD_K3_FAR_2;
                            break;
                        }
                    break;
                }
            }
#endif
            if (*suffix && strcmp(suffix, "c")) continue;
            flags = a | CFD_K3_D_OFFSET | CFD_K3_STAGGER | variants[j].bits;
            if (*suffix) flags |= CFD_K3_FAR_2;
            break;
        }
        if (!flags) { fprintf(stderr, "Invalid --schedule %s\n", schedule); return 2; }
    }
#endif
    else if (!strcmp(schedule, "12c1")) flags = a | CFD_K3_FAR_1;
    else if (!strcmp(schedule, "12c2")) flags = a | CFD_K3_FAR_2;
    else if (!strcmp(schedule, "12c4")) flags = a | CFD_K3_FAR_4;
    else if (!strcmp(schedule, "12v2")) flags = a | CFD_K3_V2_CONTROL;
    else if (!strcmp(schedule, "12d1")) flags = a | CFD_K3_D_OFFSET;
    else if (!strcmp(schedule, "12d8")) flags = a | CFD_K3_D_OFFSET | CFD_K3_D_8;
    else if (!strcmp(schedule, "12d24")) flags = a | CFD_K3_D_OFFSET | CFD_K3_D_24;
    else if (!strcmp(schedule, "12d3")) flags = a | CFD_K3_D_OFFSET | CFD_K3_STAGGER;
    else if (!strcmp(schedule, "12cd")) flags = a | CFD_K3_FAR_2 | CFD_K3_D_OFFSET | CFD_K3_STAGGER;
#endif
    else { fprintf(stderr, "Invalid --schedule %s\n", schedule); return 2; }
    if (flags && mode != CFD_K3_REUSE_SYM_CHECK && mode != CFD_K3_REUSE_SYM_FIXED) {
        fputs("Phase 12 requires sym-fixed or sym-check\n", stderr);
        return 2;
    }
#endif
    int fd = open(ds_path, O_RDONLY);
    if (fd < 0) { perror(ds_path); return 2; }
    struct stat st;
    if (fstat(fd, &st) != 0) { perror("fstat"); close(fd); return 2; }
    void *mapped = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (mapped == MAP_FAILED) { perror("mmap"); return 2; }

    Dataset d = {0};
    const char *err = parse_dataset(mapped, (size_t)st.st_size, &d);
    if (err || !attach_snapshot(&d, raw_path)) {
        fprintf(stderr, "Load failed: %s\n", err ? err : "attach_snapshot");
        return 2;
    }

    const size_t cells = d.a.cells, vals = cells * N, z = d.total_blocks;
    /* Prepare optional mutated matrix + RHS buffers (2 distinct alternating copies!). */
    double *alt_blk[2] = {NULL, NULL};
    double *alt_rhs[2] = {NULL, NULL};
    if (mutate) {
        for (int k = 0; k < 2; ++k) {
            alt_blk[k] = malloc(z * B * sizeof(double));
            alt_rhs[k] = malloc(vals * sizeof(double));
            if (!alt_blk[k] || !alt_rhs[k]) abort();
            const double delta = k ? -1e-4 : 1e-4;
            const double rscale = (k == 0) ? 1.0013 : 0.9987;
            /* A uniform scaling would cancel in inv(D) * L/U. */
            for (size_t b = 0; b < z; ++b) {
                double scale = 1.0 + delta * ((int)(b % 15) - 7);
                for (size_t j = 0; j < B; ++j)
                    alt_blk[k][b * B + j] = d.assembled[b * B + j] * scale;
            }
            for (size_t i = 0; i < vals; ++i)
                alt_rhs[k][i] = d.rhs[i] * rscale + (k ? -1e-6 : 1e-6);
        }
    }

    unsigned char *evict_buf = NULL;
    size_t evict_bytes = (size_t)evict_mb * 1024u * 1024u;
    if (evict_bytes) {
        evict_buf = malloc(evict_bytes);
        if (!evict_buf) abort();
        memset(evict_buf, 1, evict_bytes);
    }

    double *x = calloc(vals, sizeof(double));
    double *x_step0 = calloc(vals, sizeof(double));
    double *x_alt[2] = {calloc(vals, sizeof(double)), calloc(vals, sizeof(double))};
    if (!x || !x_step0 || !x_alt[0] || !x_alt[1]) abort();

#if CFD_P12
#if CFD_P17
    // Five digits: scaled, dual, B1 policy, forward lead, backward lead.
    if (p17) {
#if CFD_P17_LEAN
        if (strcmp(p17,"00066") && strcmp(p17,"10066")) {
            fprintf(stderr,"lean only supports 00066 and 10066\n");
            return 2;
        }
#endif
        if (strcmp(schedule, "16r1") || strlen(p17) != 5 ||
            !strchr("01",p17[0]) || !strchr("01",p17[1]) || !strchr("0123",p17[2]) ||
            !strchr("468",p17[3]) || !strchr("468",p17[4])) {
            fprintf(stderr,"Use --schedule 16r1 --p17 [01][01][0-3][468][468]\n");
            return 2;
        }
        policy = (p17[0]-'0') | ((p17[1]-'0') << 1) | ((p17[2]-'0') << 6) |
                 ((p17[3]-'4') << 1) | ((p17[4]-'4') << 3);
    }
    CfdBsrArmK3Pool *pool = p17 ? cfd_bsr_arm_k3_pool_create_p17(mode, policy) :
                                 cfd_bsr_arm_k3_pool_create_scheduled(mode, flags);
#else
    CfdBsrArmK3Pool *pool = cfd_bsr_arm_k3_pool_create_scheduled(mode, flags);
#endif
    printf("P12_SCHEDULE %s %u\n", schedule, flags);
#if CFD_P17
    if (p17) printf("P17_POLICY %s %u\n", p17, policy);
#endif
#else
    CfdBsrArmK3Pool *pool = cfd_bsr_arm_k3_pool_create(mode);
#endif
    if (!pool) abort();
#if CFD_P20
    if (mode != CFD_K3_REUSE_SYM_FIXED) return 2;
    P20 *compact = NULL;
#endif

    printf("P11_META mode=%s cells=%zu levels=%zu lower=%zu upper=%zu steps=%d mutate=%d evict_mb=%d\n",
           mode_str, cells, d.a.levels, d.lower_blocks, d.upper_blocks, steps, mutate, evict_mb);


    for (int s = 0; s < steps; ++s) {
        if (s > 0 && evict_bytes)
            evict_caches(evict_buf, evict_bytes, (unsigned)s);

        CfdBsr cur = d.a;
        const double *cur_rhs = d.rhs;
        if (mutate && s > 0) {
            int k = (s - 1) & 1;
            cur.diagonal = cur.lower.blocks = cur.upper.blocks = alt_blk[k];
            cur_rhs = alt_rhs[k];
        }


        struct rusage ru0, ru1;
        getrusage(RUSAGE_SELF, &ru0);
        CfdBsrFactorReport fr;
        CfdBsrSolveReport sr;
        CfdBsrK3PoolStats ps;
#if CFD_P20
        CfdBsrStatus rc = p20_step(&compact, &cur, cur_rhs, x, &fr, &sr, &ps);
#else
        CfdBsrStatus rc = cfd_bsr_arm_k3_pool_solve(pool, &cur, cur_rhs, x, 1, &fr, &sr, &ps);
#endif
        getrusage(RUSAGE_SELF, &ru1);

        if (rc != CFD_BSR_CONVERGED || sr.sweeps != 3 || sr.norm_ns || sr.residual_ns) {
            fprintf(stderr, "Step %d solve failed rc=%d sweeps=%zu\n", s, (int)rc, sr.sweeps);
            return 1;
        }
        if (s == 0)
            memcpy(x_step0, x, vals * sizeof(double));
        else if (mutate && s <= 2)
            memcpy(x_alt[s - 1], x, vals * sizeof(double));
        else if (memcmp(mutate ? x_alt[(s - 1) & 1] : x_step0, x, vals * sizeof(double))) {
            fprintf(stderr, "Step %d changed for identical inputs\n", s);
            return 1;
        }

#if CFD_P17_DIAG
        if (p17) {
            printf("P17_DIAG step=%d", s);
            for (int j=0; j<6; ++j)
                printf(" %c%d=%" PRIu64, j%2 ? 'B' : 'F', j/2+1, ps.half_ns[j]);
#if CFD_P17_SPLIT
            printf(" unpack=%" PRIu64, ps.unpack_ns);
#endif
            const char *names[] = {"enabled","running","cycles","inst","front","back","l1","l2"};
            for (int j=0; j<8; ++j) printf(" %s=%" PRIu64, names[j], ps.pmu[j]);
            putchar('\n');
        }
#endif
        printf("P11_STEP step=%d prepare_s=%.9f solve_s=%.9f total_s=%.9f "
               "retries=%u arena_reused=%u sym_reused=%u sym_rebuilt=%u "
               "arena_bytes=%zu sym_bytes=%zu fallback=%zu "
               "topo_ns=%" PRIu64 " plan_ns=%" PRIu64 " arena_ns=%" PRIu64 " "
               "inv_ns=%" PRIu64 " idx_ns=%" PRIu64 " xfm_ns=%" PRIu64 " val_ns=%" PRIu64 " "
#if CFD_P14
               "hints_ns=%" PRIu64 " "
#if CFD_P16
               "tiles=%zu window=%zu "
#endif
#endif
               "minflt=%ld majflt=%ld invol=%ld maxrss=%ld\n",
               s, ps.prepare_s, ps.solve_s, ps.total_s,
               ps.retries, ps.arena_reused, ps.symbolic_reused, ps.symbolic_rebuilt,
               ps.arena_bytes, ps.symbolic_bytes, fr.fallback_blocks,
               ps.topo_check_ns, ps.plan_ns, ps.arena_ns,
               ps.inverse_ns, ps.index_ns, ps.transform_ns, ps.validate_ns,
#if CFD_P14
               ps.hints_ns,
#if CFD_P16
               ps.tiles, ps.tile_rows,
#endif
#endif
               ru1.ru_minflt - ru0.ru_minflt, ru1.ru_majflt - ru0.ru_majflt,
               ru1.ru_nivcsw - ru0.ru_nivcsw, ru1.ru_maxrss);
    }

#if CFD_P19
    extern void cfd_p19_counts(const CfdBsrArmK3Pool *);
    cfd_p19_counts(pool);
#endif
#if CFD_P20
    // Replay all distinct inputs after the timed run for block-level audits.
    for (int k = -1; k < (mutate ? 2 : 0) && k + 1 < steps; ++k)
        if (!p20_audit(compact, k < 0 ? d.assembled : alt_blk[k])) return 1;
    p20_free(compact);
#endif
#if P22_HASH
    // Also exercise the original snapshot on a hit (late-R cold path is T8).
    CfdBsrFactorReport fr22;
    CfdBsrSolveReport sr22;
    CfdBsrK3PoolStats ps22;
    double error22;
    int eq22;
    if (cfd_bsr_arm_k3_pool_solve(pool,&d.a,d.rhs,x,1,&fr22,&sr22,&ps22)!=CFD_BSR_CONVERGED ||
        ps22.retries || !ps22.symbolic_reused || sr22.sweeps!=3 ||
        !verify_against_cold_and_oracle(&d.a,d.rhs,x,&error22,&eq22)) return 1;
    printf("P22_ORIGINAL error=%.17g cold_equal=%d\n",error22,!memcmp(x_step0,x,vals*sizeof(double)));
#endif
    cfd_bsr_arm_k3_pool_free(pool);

#if P22_HOTV || P22_HOTM || P22_LATE == 1
    puts("P22_DIAGNOSTIC_ONLY");
    return 0;
#endif
#if P22_HASH
    for (int k=0;k<steps && k<(mutate?3:1);++k) {
        unsigned char digest[32];
        sha256_payload((const unsigned char *)(k?x_alt[k-1]:x_step0),vals*sizeof(double),digest);
        printf("P22_HASH %d ",k);
        for (int j=0;j<32;++j) printf("%02x",digest[j]);
        putchar('\n');
    }
#endif
    /* Check each distinct input against both references outside timing. */
    double err0, err_last, worst;
    int eq0, eq_last;
    if (!verify_against_cold_and_oracle(&d.a, d.rhs, x_step0, &err0, &eq0))
        return 1;
    worst = err_last = err0;
    eq_last = eq0;
    for (int k = 0; mutate && k < 2 && k + 1 < steps; ++k) {
        CfdBsr cur = d.a;
        cur.diagonal = cur.lower.blocks = cur.upper.blocks = alt_blk[k];
        double err_k;
        int eq_k;
        if (!verify_against_cold_and_oracle(&cur, alt_rhs[k], x_alt[k], &err_k, &eq_k))
            return 1;
        worst = fmax(worst, err_k);
        if (k == ((steps - 2) & 1)) {
            err_last = err_k;
            eq_last = eq_k;
        }
    }
    printf("P11_VERIFY step0_bitwise=%d step0_oracle_x=%.17g last_bitwise=%d last_oracle_x=%.17g "
           "verified_steps=%d max_oracle_x=%.17g\n", eq0, err0, eq_last, err_last, steps, worst);
    puts("P11_BENCH_PASS");

    free(x); free(x_step0); free(x_alt[0]); free(x_alt[1]);
    free(alt_blk[0]); free(alt_blk[1]); free(alt_rhs[0]); free(alt_rhs[1]);
    free(evict_buf);
    free(d.slots); free(d.assembled);
    munmap(mapped, (size_t)st.st_size);
    return 0;
}

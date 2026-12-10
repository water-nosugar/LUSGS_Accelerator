#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/auxv.h>
#include <sys/prctl.h>

typedef void kernel(uint64_t, const uint32_t *, const uint32_t *, const double *,
                    const double *, double *);
extern kernel sve5, sve8, sme5, sme8, sme_col5, sme_col8, ssve5, ssve8, sme_col5_pp8, sme_col8_pp8;
enum { REPEATS=10000, WARMUP=20, NBACKENDS=5 };

static void *read_array(FILE *in, size_t n, size_t width)
{
    void *p = calloc(n, width);
    if (!p || fread(p, width, n, in) != n) {
        fputs("allocation or input read failed\n", stderr);
        exit(2);
    }
    return p;
}

static uint64_t now(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC_RAW, &t)) abort();
    return (uint64_t)t.tv_sec*1000000000 + t.tv_nsec;
}

static double check(const double *out, const double *ref, size_t size)
{
    long double err = 0, norm = 0;
    for (size_t j=0; j<size; ++j) {
        long double delta = (long double)out[j] - ref[j];
        err += delta*delta;
        norm += (long double)ref[j]*ref[j];
    }
    double rel = sqrtl(err / norm);
    if (!isfinite(rel) || rel > 1e-12) {
        fprintf(stderr, "relative L2 %.17g exceeds tolerance\n", rel);
        exit(3);
    }
    return rel;
}

int main(int argc, char **argv)
{
    int check_only = argc == 3 && strcmp(argv[2], "--check") == 0;
    if (argc != 2 && !check_only) return 2;
    /* Linux arm64 HWCAP_SVE, HWCAP2_SME and HWCAP2_SME_F64F64 */
    unsigned long required = (1ul<<23) | (1ul<<25);
    int vl = prctl(51), svl = prctl(64);
    if (!(getauxval(AT_HWCAP) & (1ul<<22)) ||
        (getauxval(AT_HWCAP2) & required) != required ||
        vl < 0 || svl < 0 || (vl & 65535) != 64 || (svl & 65535) != 64) {
        fprintf(stderr,"512-bit FP64 SVE and SME required (VL=%d, SVL=%d)\n",vl,svl);
        return 2;
    }
    FILE *in = fopen(argv[1], "rb");
    if (!in) { perror(argv[1]); return 2; }
    uint64_t hdr[3];
    if (fread(hdr,sizeof(*hdr),3,in)!=3) return 2;
    size_t n=hdr[0], nz=hdr[1], b=hdr[2];
    if (!n || n>UINT32_MAX || !nz || nz>UINT32_MAX || (b!=5 && b!=8)) return 2;
    uint32_t *row=read_array(in,n+1,4), *col=read_array(in,nz,4);
    double *a=read_array(in,nz*b*b,8), *x=read_array(in,n*b,8), *ref=read_array(in,n*b,8);
    if (fgetc(in)!=EOF || row[0] || row[n]!=nz) return 2;
    fclose(in);
    for (size_t i=0;i<n;++i) if (row[i]>row[i+1]) return 2;
    for (size_t j=0;j<nz;++j) if (col[j]>=n) return 2;

    kernel *fn[NBACKENDS] = {
        b==5?sve5:sve8,
        b==5?sme5:sme8,
        b==5?sme_col5:sme_col8,
        b==5?ssve5:ssve8,
        b==5?sme_col5_pp8:sme_col8_pp8
    };
    double *y[NBACKENDS];
    for (int j=0;j<NBACKENDS;++j) {
        y[j] = calloc(n*b,8);
        if (!y[j]) return 2;
    }
    uint64_t samples[REPEATS][NBACKENDS];
    for (int t=0;t<(check_only ? 1 : WARMUP);++t)
        for (int j=0;j<NBACKENDS;++j) fn[j](n,row,col,a,x,y[j]);
    for (int j=0;j<NBACKENDS;++j) check(y[j],ref,n*b);
    if (check_only) {
        printf("SPMV_PASS b=%zu rows=%zu backends=%d\n", b, n, NBACKENDS);
        return 0;
    }
    for (int t=0;t<REPEATS;++t) {
        for (int order=0;order<NBACKENDS;++order) {
            int j=(t+order)%NBACKENDS;
            uint64_t start=now();
            fn[j](n,row,col,a,x,y[j]);
            samples[t][j]=now()-start;
        }
    }
    fprintf(stderr,"b=%zu rows=%zu blocks=%zu repeat=%d VL=%d SVL=%d "
            "relative_L2_sve=%.17g relative_L2_sme=%.17g "
            "relative_L2_sme_col=%.17g relative_L2_ssve=%.17g relative_L2_sme_col_pp8=%.17g\n",
            b,n,nz,REPEATS,vl&65535,svl&65535,
            check(y[0],ref,n*b),check(y[1],ref,n*b),
            check(y[2],ref,n*b),check(y[3],ref,n*b),check(y[4],ref,n*b));
    puts("iteration,sve_ns,sme_ns,sme_col_ns,ssve_ns,sme_col_pp8_ns");
    for (int t=0;t<REPEATS;++t)
        printf("%d,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
               t+1,samples[t][0],samples[t][1],samples[t][2],samples[t][3],samples[t][4]);
    return fflush(stdout)!=0;
}

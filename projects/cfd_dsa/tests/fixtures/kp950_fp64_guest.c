#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "step2_pivot.h"

extern uint64_t kp950_sme_fused(const double *inputs, double *results);

typedef int Prep(size_t, int, const double *, const double *, const double *,
                 double *, double *, double *, double *, double);
extern Prep sve_opt_preprocess_line, sme_opt_preprocess_line;

static uint64_t
bits(double value)
{
    uint64_t result;
    memcpy(&result, &value, sizeof(result));
    return result;
}

static int
test_outer_product(void)
{
    double inputs[] = {1.0+0x1p-27, 1.0-0x1p-27, -1, 1, 0};
    const uint64_t payload = UINT64_C(0x7ff0000000000001);
    memcpy(&inputs[4], &payload, sizeof(payload));
    double results[3];

    uint64_t old_fpcr, old_fpsr;
    __asm__ volatile("mrs %0, fpcr\n\tmrs %1, fpsr\n\tmsr fpcr, xzr"
                     : "=r"(old_fpcr), "=r"(old_fpsr) :: "memory");
    uint64_t fpsr = kp950_sme_fused(inputs, results);
    __asm__ volatile("msr fpsr, %0\n\tmsr fpcr, %1"
                     :: "r"(old_fpsr), "r"(old_fpcr) : "memory");
    printf("FMOPA=%a FMOPS=%a NaN=%016lx FPSR=%lu\n", results[0], results[1],
           (unsigned long)bits(results[2]), (unsigned long)fpsr);
    return results[0] == -0x1p-54 && results[1] == 0x1p-54 && fpsr == 2 &&
        bits(results[2]) == UINT64_C(0x7ff8000000000000);
}

static int
test_pivots(const char *name, Prep *prepare)
{
    double d[25] = {0}, lu[25], reciprocal[5], left[25] = {0}, right[25] = {0};
    const struct {
        double first, last, epsilon;
        int expected;
    } cases[] = {
        {1, 1, CFD_DEFAULT_PIVOT_EPSILON, 1},
        {1e-13, 1e-13, CFD_DEFAULT_PIVOT_EPSILON, 0},
        {1e-13, 1e-13, 1e-14, 1},
        {1, 0x1p-1074, 0x1p-1074, 0},
        {1, 0x1p-1024, 0x1p-1074, 0},
        {1, 0x1.0000000000004p-1024, 0x1p-1074, 1},
        {1, NAN, CFD_DEFAULT_PIVOT_EPSILON, 0},
        {1, INFINITY, CFD_DEFAULT_PIVOT_EPSILON, 0},
    };
    int valid = 1;
    for (size_t i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        for (unsigned j = 0; j < 5; ++j)
            d[j*6] = j == 4 ? cases[i].last : cases[i].first;
        int ok = prepare(1, 0, d, left, right, lu, reciprocal, left, right,
                         cfd_pivot_floor(cases[i].epsilon));
        printf("%s case=%zu ok=%d expected=%d last_reciprocal=%a\n",
               name, i, ok, cases[i].expected, ok ? reciprocal[4] : 0.0);
        valid &= ok == cases[i].expected && (!ok || isfinite(reciprocal[4]));
    }
    return valid;
}

int
main(void)
{
    int outer = test_outer_product();
    int sve = test_pivots("SVE", sve_opt_preprocess_line);
    int sme = test_pivots("SME", sme_opt_preprocess_line);
    return !(outer && sve && sme);
}

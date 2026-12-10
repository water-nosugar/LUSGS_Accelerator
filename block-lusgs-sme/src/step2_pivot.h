#ifndef CFD_STEP2_PIVOT_H
#define CFD_STEP2_PIVOT_H

#include <math.h>

#define CFD_DEFAULT_PIVOT_EPSILON 1.0e-12

static inline double
cfd_pivot_floor(double epsilon)
{
    // At this magnitude 1/pivot already exceeds the FP64 finite range.
    return fmax(epsilon, 0x1p-1024);
}

static inline int
cfd_valid_pivot(double pivot, double epsilon)
{
    return isfinite(pivot) && fabs(pivot) > cfd_pivot_floor(epsilon);
}

#endif

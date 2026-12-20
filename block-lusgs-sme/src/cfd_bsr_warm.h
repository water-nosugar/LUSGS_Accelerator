#ifndef CFD_BSR_WARM_H
#define CFD_BSR_WARM_H

#include "cfd_bsr_lusgs.h"

#include <stdlib.h>
#include <string.h>

enum { TOPOLOGY_ARRAYS = 8 };

typedef struct {
    size_t cells, levels;
    size_t sizes[TOPOLOGY_ARRAYS];
    uint32_t indices[];
} CfdBsrTopology;

static inline void
topology_arrays(const CfdBsr *a, const uint32_t *arrays[TOPOLOGY_ARRAYS],
                size_t sizes[TOPOLOGY_ARRAYS])
{
    const size_t lower = a->lower.row_ptr[a->cells];
    const size_t upper = a->upper.row_ptr[a->cells];
    const uint32_t *const source[TOPOLOGY_ARRAYS] = {
        a->level_ptr, a->diagonal_slots, a->lower.row_ptr, a->lower.columns,
        a->lower.slots, a->upper.row_ptr, a->upper.columns, a->upper.slots,
    };
    const size_t lengths[TOPOLOGY_ARRAYS] = {
        a->levels + 1, a->diagonal_slots ? a->cells : 0, a->cells + 1, lower,
        a->lower.slots ? lower : 0, a->cells + 1, upper, a->upper.slots ? upper : 0,
    };
    memcpy(arrays, source, sizeof(source));
    memcpy(sizes, lengths, sizeof(lengths));
}

static inline CfdBsrTopology *
topology_copy(const CfdBsr *a)
{
    const uint32_t *arrays[TOPOLOGY_ARRAYS];
    size_t sizes[TOPOLOGY_ARRAYS];
    topology_arrays(a, arrays, sizes);
    size_t bytes = sizeof(CfdBsrTopology);
    for (size_t i = 0; i < TOPOLOGY_ARRAYS; ++i) {
        if (sizes[i] > (SIZE_MAX - bytes) / sizeof(uint32_t))
            return NULL;
        bytes += sizes[i] * sizeof(uint32_t);
    }
    CfdBsrTopology *topology = malloc(bytes);
    if (!topology)
        return NULL;
    topology->cells = a->cells;
    topology->levels = a->levels;
    memcpy(topology->sizes, sizes, sizeof(sizes));
    uint32_t *dst = topology->indices;
    for (size_t i = 0; i < TOPOLOGY_ARRAYS; ++i) {
        if (sizes[i])
            memcpy(dst, arrays[i], sizes[i] * sizeof(*dst));
        dst += sizes[i];
    }
    return topology;
}

static inline int
topology_matches(const CfdBsrTopology *topology, const CfdBsr *a)
{
    if (!topology || topology->cells != a->cells || topology->levels != a->levels)
        return 0;
    const uint32_t *arrays[TOPOLOGY_ARRAYS];
    size_t sizes[TOPOLOGY_ARRAYS];
    topology_arrays(a, arrays, sizes);
    const uint32_t *src = topology->indices;
    for (size_t i = 0; i < TOPOLOGY_ARRAYS; ++i) {
        if (sizes[i] != topology->sizes[i]
            || (sizes[i] && memcmp(src, arrays[i], sizes[i] * sizeof(*src))))
            return 0;
        src += sizes[i];
    }
    return 1;
}

#endif

// SPDX-License-Identifier: BSD-3-Clause
static void
p13_hint_level(uint32_t *out, uint32_t *seen, uint32_t stamp, size_t count,
               const uint32_t *deg, const uint32_t *col, unsigned slots,
               size_t limit, int upper, int first)
{
    for (size_t i = 0; i < count; ++i) {
        size_t width = 4 * (size_t)deg[i];
        for (size_t k = 0; k < width; ++k) {
            uint32_t j = col[k];
            if (!j || (upper ? j < limit : j >= limit) || seen[j] == stamp)
                continue;
            // First-use policy also marks targets that cannot be issued early.
            if (first)
                seen[j] = stamp;
            for (size_t d = 2; d <= (first ? 4u : 2u) && d <= i; ++d) {
                uint32_t *row = out + slots * (i-d);
                unsigned pos = 0;
                while (pos < slots && row[pos]) ++pos;
                if (pos == slots) continue;
                row[pos] = j * P34_STRIDE;
                seen[j] = stamp;
                break;
            }
        }
        col += width;
    }
}

#if CFD_P14
// C3: at most three issue rows of three slots can take a target. Mark
// every use, even after saturation. Eligibility is constant per stamp,
// so marking a near neighbour (or padding at 0) cannot suppress a hint.
static void
p14_hint_level(uint32_t *out, uint32_t *seen, uint32_t stamp, size_t count,
               const uint32_t *deg, const uint32_t *col, size_t limit, int upper)
{
    for (size_t i = 0; i < count; ++i) {
        uint32_t pending[10];
        unsigned used = 0;
        size_t width = 4 * (size_t)deg[i];
        for (size_t k = 0; k < width; ++k) {
            uint32_t j = col[k];
            unsigned take = (j != 0) & (upper ? j >= limit : j < limit) &
                            (seen[j] != stamp);
            seen[j] = stamp;
            pending[used] = j * P34_STRIDE;
            used += take & (used < 9);
        }
        col += width;
        unsigned next = 0;
        for (size_t d = 2; next < used && d <= 4 && d <= i; ++d) {
            uint32_t *row = out + 3*(i-d);
            for (unsigned pos = 0; pos < 3 && next < used; ++pos)
                if (!row[pos]) row[pos] = pending[next++];
        }
    }
}
#endif

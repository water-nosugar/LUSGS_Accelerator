"""Finite cache allocation shared by configuration and acceptance tools."""


def sme_za_return_slot_bytes(array_mode):
    """Reserve a full 8x8 FP64 payload and tags for each shared 2D slot."""
    return 128 + (8 * 8 * 8 if array_mode else 0)


def sme_za_reserved_bytes(contexts, depth, ingress_ports=0, reverse_contexts=0,
                          warm_rhs=False, warm_back_split=False,
                          warm_single_tile=False, warm_bypass=False,
                          critical_arb=False, warm_base_mode=0,
                          array_mode=0, max_segments=1,
                          mixed_kind=False, panel_pack=False, *,
                          cold_frontier_opt=False,
                          return_slot_bytes=None):
    """ZA tiles and tags, resident microprograms, return slots and control."""
    warm_contexts = 2 * contexts if warm_single_tile else contexts
    if return_slot_bytes is None:
        return_slot_bytes = sme_za_return_slot_bytes(array_mode)
    array_extra = (
        (128 if array_mode == 1 else
         256 if array_mode == 2 else
         256 + max(0, max_segments - 1) * 128 if array_mode == 3 else 0) +
        (128 if mixed_kind else 0) + (128 if panel_pack else 0) +
        (128 if cold_frontier_opt else 0)
    )
    return ((3 * contexts + 2) * 576 + (contexts + 2) * 128 +
            depth * return_slot_bytes + ingress_ports * 128 + 512 + reverse_contexts * 704 +
            ((3 * contexts // 4) * 128 + 256 if warm_rhs else 0) +
            (512 if warm_back_split else 0) +
            (contexts * 128 if warm_single_tile else 0) +
            (warm_contexts * 128 if warm_bypass else 0) +
            (128 if critical_arb else 0) +
            (128 if warm_base_mode else 0) +
            (warm_contexts * 128 if warm_base_mode == 2 else 0) +
            array_extra)


def sme_deferred_panel_work(split):
    """Return compact factor words, FMA lane operations and scale operations."""
    if split not in (3, 4, 5):
        raise ValueError('deferred upper split must be 3..5')
    tail = 5 - split
    lower = tail * (tail - 1) // 2
    return 10 + tail + lower, 5 * (10 + lower), 5 * tail


def sme_upper_resident_bytes(cells, mode, split=3, spill_cells=0):
    """Private FP64 matrices and the compact factors needed by the reverse panel."""
    stride = {'external': 0, 'resident': 200, 'deferred': 200 + 8*sme_deferred_panel_work(split)[0]}[mode]
    return max(0, cells - 1 - spill_cells) * stride


def sme_upper_spill_cells(cells, mode, split, tile_cells, buffers, available_bytes,
                          spill_enabled=False):
    """Return (spill_cells, upper_bytes) for a finite private Ubar SPM budget."""
    if mode == 'external' or cells <= 1:
        return 0, 0
    stride = 200 if mode == 'resident' else 200 + 8 * sme_deferred_panel_work(split)[0]
    total_upper = cells - 1
    tile_span = min(cells, tile_cells)
    y_bytes = tile_span * 40 * buffers
    if total_upper * stride + y_bytes <= available_bytes:
        return 0, total_upper * stride
    if not spill_enabled:
        return 0, total_upper * stride
    yu_bytes = tile_span * 240 * buffers
    rem = available_bytes - yu_bytes
    if rem < 0:
        return 0, total_upper * stride
    max_tail = rem // stride
    need_spill = max(0, total_upper - max_tail)
    aligned_spill = min(total_upper, ((need_spill + tile_cells - 1) // tile_cells) * tile_cells)
    return aligned_spill, (total_upper - aligned_spill) * stride


def sme_packed_spill_storage(cells, mode, split, tile_cells, buffers, available):
    """Bound an aligned packed spill prefix and the private Ubar and y tail."""
    stride = sme_upper_resident_bytes(2, mode, split)
    tile = min(cells, tile_cells)
    upper = (cells - 1) * stride
    if upper + cells * 40 + tile * buffers * 40 <= available:
        return 0, upper, cells * 40
    remaining = available - tile * buffers * 240
    if remaining < 40:
        raise ValueError('packed spill needs rotating tiles and at least one tail vector')
    tail = (remaining + stride) // (stride + 40)
    first = ((cells - tail + tile_cells - 1) // tile_cells) * tile_cells
    if not 0 < first < cells:
        raise ValueError('packed spill requires room for the final tile in the private tail')
    return first, (cells - first - 1) * stride, (cells - first) * 40


def input_slot_count_valid(level, slots, extended=False, sme=False):
    """Bound physical landing slots; the optional larger instance is explicit."""
    if slots <= 0:
        return False
    if extended:
        return level >= 13 and slots <= (32 if sme else 16)
    return slots in (1, 2, 4) or (level >= 13 and slots <= 8)


def input_r_priority_allowed(level, batch, l_first, cold_r_prefetch):
    """Ready-R load priority uses the existing cold, L-first batch path."""
    return level >= 13 and batch and l_first and not cold_r_prefetch


def coefficient_cache_bytes(cells, maximum, available, direct, policy='full',
                            cache_tag_bytes=0):
    if policy not in ('full', 'adaptive'):
        raise ValueError('cache policy must be full or adaptive')
    if cells > maximum:
        return 0
    full = (600 + cache_tag_bytes) * cells
    if full <= available:
        return full
    # Preserve LU and Lbar; immutable Ubar has timing-DMA backing. No hidden
    # on-chip Ubar array is allocated by this policy.
    partial = (400 + cache_tag_bytes) * cells
    if policy == 'adaptive' and direct and partial <= available:
        return partial
    return 0


def line_storage_bytes(cells, tile_cells, buffers, maximum, available, direct,
                       policy='full', enabled=True, private_upper=False,
                       cache_tag_bytes=0, upper_spill_cells=0):
    """Jointly allocate tiles/cache; a full cache is the sole Ubar owner.

    ``available`` excludes bounded controller/queue state. If a full cache
    fits alongside y-only tiles, reserve no tile matrix region. Otherwise
    tiles must retain Ubar and only the remaining space can hold a cache.
    """
    if policy not in ('full', 'adaptive'):
        raise ValueError('cache policy must be full or adaptive')
    resident_y = min(cells, tile_cells)*40*buffers
    if private_upper:
        resident_priv = min(cells, tile_cells)*(240 if upper_spill_cells else 40)*buffers
        entry = (400 + cache_tag_bytes) * cells
        cache = (entry if enabled and cells <= maximum and
                 resident_priv + entry <= available else 0)
        return resident_priv, cache
    full = (600 + cache_tag_bytes) * cells
    if enabled and cells <= maximum and resident_y + full <= available:
        return resident_y, full
    resident = min(cells, tile_cells)*240*buffers
    cache = coefficient_cache_bytes(cells, maximum, available-resident,
                                    direct, policy, cache_tag_bytes) if enabled else 0
    return resident, cache

"""Summarize verified Step 4 traces using controller and guest clocks."""
from collections import Counter, defaultdict
import json

from run_step4 import CAMPAIGNS, CASES, HERE


def trace_metrics(directory, sweeps):
    rois = []
    numerics = []
    reloads = defaultdict(Counter)
    frontiers = {}
    scheduler = Counter()
    snapshots = []
    with (directory / 'simout.txt').open('rb') as log:
        for line in log:
            tag, _, body = line.partition(b' ')
            if tag not in (b'CFD_STUDY_ACCEL_ROI', b'CFD_DATASET_NUMERIC',
                           b'CFD_TILE_DMA', b'CFD_FRONTIER_STATE', b'CFD_SCHED_DIAG'):
                continue
            fields = dict(pair.split(b'=', 1) for pair in body.split() if b'=' in pair)
            if tag == b'CFD_STUDY_ACCEL_ROI':
                rois.append(fields)
                snapshots.append(scheduler.copy())
            elif tag == b'CFD_DATASET_NUMERIC' and fields[b'phase'] == b'accelerator':
                numerics.append(fields)
            elif tag == b'CFD_TILE_DMA' and fields[b'event'] == b'issue':
                reloads[int(fields[b'token'])][int(fields[b'region'])] += int(fields[b'bytes'])
            elif tag == b'CFD_FRONTIER_STATE':
                samples = int(fields[b'samples'])
                frontiers.setdefault(samples, Counter())[fields[b'state'].decode()] = int(fields[b'cycles'])
            elif tag == b'CFD_SCHED_DIAG':
                scheduler[fields[b'reason'].decode()] = int(fields[b'count'])
    assert len(rois) == len(numerics) == len(frontiers) == len(sweeps)
    previous = Counter()
    previous_scheduler = Counter()
    for roi, numeric, sweep, cumulative, diag in zip(rois, numerics, sweeps, frontiers.values(), snapshots):
        counts = cumulative - previous
        assert sum(counts.values()) == sweep['cycles']
        previous = cumulative
        assert roi[b'coefficients'] == b'rebuild'
        assert int(numeric[b'mismatches']) == 0
        y, upper = (reloads[sweep['token']][region] for region in (0, 1))
        assert y + upper == sweep['storage']['read_completed']
        yield dict(guest_cycles=int(roi[b'cycles']), residual=float(numeric[b'residual_max']),
                   y_reload_bytes=y, ubar_reload_bytes=upper, frontier_cycles=dict(counts),
                   scheduler_counts=dict(diag - previous_scheduler))
        previous_scheduler = diag


def summarize_case(name):
    directory = CAMPAIGNS / name
    spec = CASES[name]
    manifest = json.loads((directory / 'manifest.json').read_text())
    resolved = json.loads((directory / 'resolved_experiment.json').read_text())
    acceptance = json.loads((directory / 'acceptance.json').read_text())
    actual = resolved['options']
    assert manifest['returncode'] == acceptance['aborted'] == 0
    assert resolved['guest_sha256'] == manifest['guest_sha256']
    assert all(manifest['input_files'][p] == h for p, h in resolved['input_files'].items())
    cells = spec['cells']
    cache_cells = spec.get('cache_cells', 0)
    assert actual['coeff_line_cache_cells'] == cache_cells
    assert not actual['coeff_line_cache_allowed']
    assert actual['coeff_sme_reuse_hint'] == 1
    process = resolved['process_cmd']
    assert process[process.index('--coefficient-update-interval') + 1] == '1'
    assert acceptance['cells'] == cells
    assert acceptance['dataset']['strict_1e10_mismatches'] == {'cpu': 0, 'accelerator': 0}
    sweeps = acceptance['sweeps']
    hashes = acceptance['result_hashes']
    assert len(sweeps) == len(set(hashes)) == 1 + len(spec.get('next_inputs', []))
    rows = []
    for sweep, trace in zip(sweeps, trace_metrics(directory, sweeps)):
        resources, storage = sweep['resources'], sweep['storage']
        assert resources['contexts'] == spec['contexts']
        assert resources['cold_frontier_opt'] == spec['cold_frontier']
        assert resources['writes'] == spec.get('write_ports', 3)
        assert resources['div_ii'] == spec.get('div_ii', 4)
        assert not any((sweep['cache_hit'], storage['cache_bytes'],
                        storage['cache_read'], storage['cache_write'], resources['inv_built_cells']))
        spill = resources['upper_spill_cells']
        assert bool(spill) == bool(spec['ubar_spill'])
        assert resources['upper_stored'] + spill == cells - 1
        assert storage['write_completed'] - 40 * cells == 200 * spill
        assert 0 <= trace['ubar_reload_bytes'] <= 200 * spill
        used = storage['reserved'] + storage['resident'] + storage['cache_bytes']
        assert used <= storage['capacity'] == spec['spm_bytes']
        rows.append(dict(
            **trace, cycles=sweep['cycles'], cycles_per_cell=sweep['cycles'] / cells,
            guest_cycles_per_cell=trace['guest_cycles'] / cells,
            phase_cycles=sweep['phase_cycles'],
            contexts=resources['contexts'], write_ports=resources['writes'], div_ii=resources['div_ii'],
            upper_resident_cells=resources['upper_stored'], upper_spill_cells=spill,
            upper_resident_bytes=resources['upper_bytes'], ubar_write_bytes=200 * spill,
            spm_capacity=storage['capacity'], spm_used=used, cache_bytes=storage['cache_bytes'],
            pe_utilization=sweep['full_sweep_utilization'],
        ))
    return dict(cells=cells, wall_seconds=manifest['wall_seconds'],
                gem5_sha256=manifest['gem5_sha256'], guest_sha256=manifest['guest_sha256'],
                input_sha256=acceptance['dataset']['input_sha256'], max_abs=acceptance['max_abs'],
                result_hashes=hashes, cache_cell_limit=cache_cells, rounds=rows)


if __name__ == '__main__':
    cases = {name: summarize_case(name) for name in CASES}
    assert len({(c['gem5_sha256'], c['guest_sha256']) for c in cases.values()}) == 1
    assert len({(c['input_sha256'], c['result_hashes'][0]) for c in cases.values()
                if c['cells'] == 4096}) == 1
    (HERE / 'summary.json').write_text(json.dumps(cases, indent=2) + '\n')
    print(f'Confirmed {len(cases)} cases and {sum(len(c["rounds"]) for c in cases.values())} sweeps')

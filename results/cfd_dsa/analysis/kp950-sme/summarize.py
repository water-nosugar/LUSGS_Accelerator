"""Recheck archived KP950 experiments and summarize first-two-round ablations."""
from argparse import ArgumentParser
import json
from pathlib import Path
from statistics import mean

from run_kp950 import (BUILD, CASES, CLOSURE, HERE, MAIN, OUT, SENSITIVITY,
                       SMOKE, SUITES, case_spec, command_for, verify)


def select_archive(name, case, suffix):
    spec = case_spec(case)
    candidates = [OUT / (name+suffix)] if suffix else [
        OUT / (name+'-final'), OUT / (name+'-loop'), OUT / name, OUT / (name+'-eval'),
    ]
    for out in candidates:
        path = out / 'acceptance.json'
        if path.is_file():
            data = json.loads(path.read_text())
            if data['case'] == spec:
                return out, data
    raise ValueError(f'no accepted archive for {name}')


def summarize(out, data, case):
    trials = data['rounds'][:2]
    manifest = json.loads((out / 'manifest.json').read_text())
    per_point = {key: mean(r[key] for r in trials)/case.cells
                 for key in ('total', 'forward', 'backward', 'roi_cycles')}
    per_point['preprocess'] = (None if case.level else
                               mean(r['preprocess'] for r in trials)/case.cells)
    per_point['iteration'] = mean(r['iteration_cycles'] for r in trials)/case.cells
    residual = [float(r['guest']['outer_after']) for r in data['rounds']]
    measurement = dict(
        directory=out.name, case=data['case'], cycles_per_point=per_point,
        compared_round_count=len(trials), verified_round_count=len(residual),
        residual_curve=residual,
        cpu_trajectory=data['cpu_trajectory'],
        max_round_fp64_error=max(float(r['ref']['max_abs']) for r in data['rounds']),
        measurement_protocol=data['measurement_protocol'],
        max_sweep_residual=max(float(r['ref']['inner_residual']) for r in data['rounds']),
        jacobian_relative_residual=[
            float(r['ref']['jacobian_relative_residual'])
            if 'jacobian_relative_residual' in r['ref'] else None for r in data['rounds']],
        mean_dram_gbs=mean(r['dram_gbs'] for r in trials),
        mean_dram_read_bytes=mean(r['read_bytes'] for r in trials),
        mean_dram_write_bytes=mean(r['written_bytes'] for r in trials),
        wall_seconds=data['wall_seconds'],
        provenance={k: manifest[k] for k in (
            'simulator_sha256', 'guest_sha256', 'reference_sha256')},
    )
    if case.level:
        measurement.update(
            spm_max_bytes=max(r['spm_used'] for r in data['rounds']),
            cold_packed_cells=int(trials[0]['controller'].get('cold_packed_cells', 0)),
            divider=trials[0]['divider'],
            spill_points=[r['spill_points'] for r in data['rounds']],
            tile_wait_cycles=[r['tile_wait'] for r in data['rounds']],
            tile_write_bytes=[int(r['storage']['write_completed']) for r in data['rounds']],
            tile_read_bytes=[int(r['storage']['read_completed']) for r in data['rounds']],
            array_active_percent=100*sum(int(r['array']['pe_active_sum']) for r in trials) /
                                sum(int(r['array']['pe_capacity']) for r in trials),
            array_issue_fill_percent=100*sum(int(r['array']['pe_active_sum']) for r in trials) /
                                     sum(int(r['array']['pe_issue_capacity']) for r in trials),
            multi_segment_bundles=[sum(int(r['array'][f'bundles_seg{i}']) for i in (2, 3))
                                   for r in trials],
            vector_cache_stats=[r['vector_cache_stats'] for r in trials],
        )
    else:
        measurement.update(matrix_ops=[r['matrix_ops'] for r in trials],
                           sve_fma_ops=[r['sve_fma_ops'] for r in trials])
    initial = tuple(trials[0]['guest'][f'{key}_hash'] for key in ('d', 'l', 'u', 'r'))
    return measurement, initial


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--suffix', default='', help='Use a single campaign suffix')
    parser.add_argument('--suite', choices=(*SUITES, 'all'), default='main')
    parser.add_argument('--build-dir', type=Path, default=BUILD)
    parser.add_argument('--sim', type=Path, help='Alternate location of the archived gem5 executable')
    parser.add_argument('--output', type=Path, default=HERE/'summary.json')
    args = parser.parse_args()
    measurements = {}
    initial_by_grid = {}
    cases = CASES if args.suite == 'all' else SUITES[args.suite]
    build = args.build_dir.resolve()
    simulator = args.sim.resolve() if args.sim else None
    for name, case in cases.items():
        out, archive = select_archive(name, case, args.suffix)
        _, guest = command_for(case, simulator, out, build)
        verified = verify(out, case, build/'grid_reference', simulator=simulator, guest=guest)
        verified['wall_seconds'] = archive['wall_seconds']
        result, initial = summarize(out, verified, case)
        if initial != initial_by_grid.setdefault(case.cells, initial):
            raise ValueError(f'{name} began with different D/L/U/R for size {case.cells}')
        measurements[name] = result
        norm = result['cycles_per_point']
        print(f'{name:25} {norm["roi_cycles"]:9.2f} ROI cycles/point '
              f'{result["verified_round_count"]:2d} round(s)')
    protocols = {data['measurement_protocol'] for data in measurements.values()}
    if len(protocols) != 1:
        raise ValueError('cannot compare campaigns with different timing protocols')
    comparison = {}
    best_sw = None
    if MAIN.keys() <= measurements.keys():
        best_sw = min(('l0-sve', 'l0-sme'),
                      key=lambda k: measurements[k]['cycles_per_point']['roi_cycles'])
        for label, denominator in (('solver_roi', 'roi_cycles'), ('iteration', 'iteration')):
            base = measurements[best_sw]['cycles_per_point'][denominator]
            optimized = measurements['l5']['cycles_per_point'][denominator]
            comparison[f'{label}_best_software_over_l5'] = base/optimized
        tree = measurements['l1']['cycles_per_point']['total']
        optimized = measurements['l5']['cycles_per_point']['total']
        comparison['l1_to_l5_cycle_reduction_percent'] = 100*(1-optimized/tree)
    report = dict(main=[n for n in MAIN if n in cases],
                  closure=[n for n in CLOSURE if n in cases],
                  sensitivity=[n for n in SENSITIVITY if n in cases],
                  smoke=[n for n in SMOKE if n in cases], cases=measurements,
                  best_measured_software=best_sw, comparisons=comparison)
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    print(f'Revalidated {len(measurements)} cases')


if __name__ == '__main__':
    main()

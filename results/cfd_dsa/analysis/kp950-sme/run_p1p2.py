"""KP950 queue, writeback and shared CPU producer ablations."""
from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
from pathlib import Path
import re
from statistics import mean

from run_kp950 import Case, ROOT, rows, run_case
from run_supply import (BUILD as SUPPLY_BUILD, CASES as SUPPLY_CASES,
                        OUT as SUPPLY_OUT, PIPELINE, STREAM, trial)

BUILD = ROOT / 'build/cfd_dsa/kp950-p1p2'
SIM = BUILD / 'p1-gem5.opt'
OUT = ROOT / 'results/cfd_dsa/campaigns/kp950-p1p2'
BASELINES = ('l5-l3-8m', 'l5-stream-output', 'l5-stream-16k', 'l5-stream-64k')

QUEUES = dict(coeff_line_output_depth=64, coeff_summary_depth=16)
SPILL = dict(QUEUES, coeff_sme_spill_write_cap=48)
PORTS = dict(SPILL, coeff_sme_write_ports=4, coeff_sme_read_ports=8,
             coeff_sme_2d_candidate_window=16)
AVOID = dict(PORTS, coeff_sme_2d_avoid_writeback=1)

L3 = dict(kp950_l3_kib=8192)
LARGE = dict(kp950_l3_kib=4096, cells=16384)
P1A = {
    'p1a-l3': trial(STREAM, **L3, **QUEUES),
    'p1a-ddr': trial(STREAM, kp950_l3_kib=0, **QUEUES),
    'p1a-16k': trial(STREAM, **LARGE, **QUEUES),
}
P1 = {
    **{f'p1b-cap{cap}-l3': trial(STREAM, **L3,
                               **dict(QUEUES, coeff_sme_spill_write_cap=cap))
       for cap in (32, 48, 56)},
    'p1b-cap48-ddr': trial(STREAM, **SPILL),
    **{f'p1b-prefetch{pf}-16k': trial(STREAM, **LARGE, **SPILL,
                                   coeff_tile_prefetch_buffers=pf)
       for pf in (4, 6, 8)},
    'p1c-ports-l3': trial(STREAM, **L3, **PORTS),
    'p1c-returns28-l3': trial(STREAM, **L3, **PORTS, coeff_sme_depth=28),
    'p1c-ports-ddr': trial(STREAM, **PORTS),
    'p1c-ports-16k': trial(STREAM, **LARGE, **PORTS, coeff_tile_prefetch_buffers=8),
    'p1d-avoid-l3': trial(STREAM, **L3, **AVOID),
    'p1d-avoid-only-l3': trial(STREAM, **L3, **QUEUES, coeff_sme_2d_avoid_writeback=1),
    'p1d-avoid-16k': trial(STREAM, **LARGE, **AVOID, coeff_tile_prefetch_buffers=8),
    'p1-trace': trial(STREAM, cells=1025, rounds=1, trace=True, **AVOID,
                      coeff_tile_prefetch_buffers=8),
}
P1_LARGE = {
    f'p1b-prefetch{pf}-64k': trial(STREAM, cells=65536, rounds=1, kp950_l3_kib=4096,
                                  coeff_tile_prefetch_buffers=pf, **SPILL)
    for pf in (4, 6, 8)
}
# The deeper queues remove output backpressure without increasing ZA ports,
# the spill streaming window, or the large-grid prefetch footprint.
SELECTED = QUEUES
HOST_MODES = dict(scalar='0', nohash='no-hash', deferred='deferred', fast='1')
P2 = {
    **{f'p2-l5-l3-{host}': trial(STREAM, **L3, **SELECTED,
                                coeff_grid_fast_host=mode)
       for host, mode in HOST_MODES.items()},
    **{f'p2-l5-ddr-{host}': trial(STREAM, **SELECTED,
                                 coeff_grid_fast_host=HOST_MODES[host])
       for host in ('scalar', 'fast')},
    **{f'p2-l5-tile-{cells // 1024}k-{host}': trial(
            PIPELINE, cells=cells, rounds=1 if cells == 65536 else 2,
            kp950_l3_kib=cache, **SELECTED, coeff_grid_fast_host=HOST_MODES[host])
       for cells, cache in ((65536, 4096), (16384, 4096), (4096, 0))
       for host in ('scalar', 'fast')},
    'p2-l5-tile-close': trial(PIPELINE, rounds=12, mode='converge', **SELECTED,
                              coeff_grid_fast_host='1'),
    **{f'p2-l0-{kernel}-{space}-{host}': Case(
            0, kernel, overrides=(('kp950_l3_kib', cache),
                                  ('coeff_grid_fast_host', HOST_MODES[host])))
       for kernel in ('sve', 'sme') for space, cache in (('ddr', 0), ('l3', 8192))
       for host in ('scalar', 'fast')},
}
SUITES = dict(p1a=P1A, p1=P1, p1_large=P1_LARGE, p2=P2)


def verify_case(case, data):
    options = dict(case.overrides)
    host = options.get('coeff_grid_fast_host', '0')
    rounds = data['rounds']
    for index, r in enumerate(rounds, start=1):
        guest = r['guest']
        if ('q_hash' in guest) != (host != '0'):
            raise ValueError('producer audit differs from the requested host mode')
        if host in ('deferred', '1'):
            expected_scan = case.mode == 'converge' or index == len(rounds)
            if int(guest['apply_cycles']) <= 0 or (
                    int(guest['residual_cycles']) > 0) != expected_scan:
                raise ValueError('unexpected post-update residual scan schedule')
        if (float(r['ref']['max_abs']) > 1e-15 or
                float(r['ref']['inner_residual']) >= 1e-15):
            raise ValueError('FP64 replay outside the P1/P2 tolerance')
        if not case.level:
            continue
        controller, storage = r['controller'], r['storage']
        for key, got, default in (
                ('coeff_sme_write_ports', controller['writes'], 3),
                ('coeff_sme_read_ports', controller['reads'], 6),
                ('coeff_sme_2d_candidate_window', controller['candidate_window'], 8),
                ('coeff_sme_depth', controller['depth'], 20),
                ('coeff_tile_prefetch_buffers', storage['prefetch_buffers'], 4),
                ('coeff_line_output_depth', storage['output_depth'], 24),
                ('coeff_sme_spill_write_cap', r['spill']['cap'], 20),
                ('coeff_sme_2d_avoid_writeback', r['array'].get('wb_avoid', '0'), 0)):
            if int(got) != options.get(key, default):
                raise ValueError(f'{key} differs from the simulated controller')
        if int(r['vector_cache_stats'].get('blockedCycles::no_mshrs', 0)):
            raise ValueError('coherent vector proxy ran out of MSHRs')


def summarize(out, data):
    rounds = data['rounds']
    case = data['case']
    cells = case['cells']
    log = out / 'simout.txt'

    def per_cell(values):
        return mean(values) / cells

    def guest_cycles(field):
        return per_cell(int(r['guest'].get(field, 0)) for r in rounds)

    result = dict(
        case=case, rounds=len(rounds),
        assembly=guest_cycles('assemble_cycles'), update=guest_cycles('update_cycles'),
        apply=guest_cycles('apply_cycles') if 'apply_cycles' in rounds[0]['guest'] else None,
        residual=guest_cycles('residual_cycles') if 'residual_cycles' in rounds[0]['guest'] else None,
        update_residual_scans=sum(int(r['guest'].get('residual_cycles', 1)) > 0 for r in rounds),
        measurement_protocol=data['measurement_protocol'],
        solver_roi=per_cell(r['roi_cycles'] for r in rounds),
        iteration=per_cell(r['iteration_cycles'] for r in rounds),
        before_update=per_cell(r.get('core_cycles', int(r['guest']['assemble_cycles']) +
                                    int(r['guest']['solve_cycles'])) for r in rounds),
        max_abs=max(float(r['ref']['max_abs']) for r in rounds),
        max_sweep_residual=max(float(r['ref']['inner_residual']) for r in rounds),
        jacobian_relative_residual=[
            float(r['ref']['jacobian_relative_residual'])
            if 'jacobian_relative_residual' in r['ref'] else None for r in rounds],
        final_residual=float(data['result']['relative_residual']),
    )
    if case['level']:
        phases = [r for r in rows(log, 'CFD_SME_PHASE') if r['phase'] in ('lu', 'rhs')]
        summary = list(rows(log, 'CFD_SUMMARY_SNAPSHOTS'))[-1]
        frontier = {r['state']: int(r['cycles'])/(cells*len(rounds))
                    for r in rows(log, 'CFD_FRONTIER_STATE')}
        scheduler = {r['reason']: int(r['count'])/(cells*len(rounds))
                     for r in rows(log, 'CFD_SCHED_DIAG')}
        result.update(
            controller_solver=per_cell(r['total'] for r in rounds),
            forward=per_cell(r['forward'] for r in rounds),
            backward=per_cell(r['backward'] for r in rounds),
            producer_wait=per_cell(int(r.get('input_tiles', {}).get('producer_wait', 0))
                                   for r in rounds),
            max_spm=max(r['spm_used'] for r in rounds),
            spm_capacity=int(rounds[0]['storage']['capacity']),
            summary_peak=int(summary['peak']),
            summary_depth=int(summary['depth']),
            summary_full=scheduler.get('summary_snapshot_full', 0),
            spill_points=rounds[0]['spill_points'],
            spill_peak=max(int(r['spill']['peak']) for r in rounds),
            spill_waits=per_cell(int(r['spill']['waits']) for r in rounds),
            output_wait=per_cell(int(r['schedule']['output_queue_stalls']) for r in rounds),
            reload_wait=per_cell(r['tile_wait'] for r in rounds),
            za_write_port=per_cell(sum(int(p['write_port']) for p in phases[i:i+2])
                                   for i in range(0, len(phases), 2)),
            za_return_wait=per_cell(sum(int(p['return_blocked_cycles']) for p in phases[i:i+2])
                                    for i in range(0, len(phases), 2)),
            writeback_deferred=per_cell(int(r['array'].get('filler_wb_deferred', 0))
                                        for r in rounds),
            pe_utilization=100*sum(int(r['array']['pe_active_sum']) for r in rounds) /
                           sum(int(r['array']['pe_capacity']) for r in rounds),
            input_dram_bytes=per_cell(r['coeff_input_read_bytes'] for r in rounds),
            solver_ddr_read_bytes=per_cell(r['read_bytes'] for r in rounds),
            solver_ddr_write_bytes=per_cell(r['written_bytes'] for r in rounds),
            dram_gbs=mean(r['dram_gbs'] for r in rounds),
            max_vector_no_mshrs=max(r['vector_cache_stats'].get('blockedCycles::no_mshrs', 0)
                                    for r in rounds),
            frontier=frontier,
        )
    manifest = json.loads((out / 'manifest.json').read_text())
    result['binary_sha256'] = {key: manifest[key] for key in (
        'simulator_sha256', 'guest_sha256', 'reference_sha256')}
    return result


def verify_payloads(records):
    reference = {}
    for out, result in records:
        case = result['case']
        for snapshot in sorted(out.glob('grid-*.bin')):
            key = (case['level'], case['kernel'], case['cells'], snapshot.name)
            previous = reference.setdefault(key, snapshot)
            old, new = previous.read_bytes(), snapshot.read_bytes()
            # Header bytes 16..47 hold D/L/U/R hashes or the state hash.
            if old[:16] != new[:16] or old[48:] != new[48:]:
                raise ValueError(f'{snapshot} differs in FP64 results from {previous}')


def main():
    cases = {name: case for suite in SUITES.values() for name, case in suite.items()}
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--suite', choices=(*SUITES, 'all'), default='p1')
    parser.add_argument('--case', action='append', choices=cases)
    parser.add_argument('--verify', action='store_true')
    parser.add_argument('--jobs', type=int, default=1)
    parser.add_argument('--suffix', default='')
    parser.add_argument('--sim', type=Path, default=SIM)
    parser.add_argument('--summary', type=Path)
    parser.add_argument('--p1-build-dir', type=Path, default=SUPPLY_BUILD)
    parser.add_argument('--p2-build-dir', type=Path, default=BUILD)
    args = parser.parse_args()
    if args.jobs < 1 or (args.suffix and not re.fullmatch(r'-[\w-]+', args.suffix)):
        parser.error('jobs must be positive and suffixes must begin with a hyphen')
    selected = dict.fromkeys(args.case or (cases if args.suite == 'all' else SUITES[args.suite]))

    def run(name):
        case = cases[name]
        build = args.p2_build_dir.resolve() if name.startswith('p2-') else args.p1_build_dir.resolve()
        out = OUT / (name + args.suffix)
        data = run_case(name, case, args.sim.resolve(), args.suffix, args.verify,
                        build=build, destination=OUT)
        verify_case(case, data)
        result = summarize(out, data)
        if case.level and result['summary_depth'] != dict(case.overrides).get(
                'coeff_summary_depth', 8):
            raise ValueError('summary depth differs from the simulated controller')
        return out, result

    results = {}
    failed = []
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = {pool.submit(run, name): name for name in selected}
        for future in as_completed(futures):
            try:
                results[futures[future]] = future.result()
            except Exception as error:
                failed.append(futures[future])
                print(f'Failed {futures[future]}: {error}', flush=True)
    if failed:
        raise SystemExit(f'{len(failed)} failed cases: {", ".join(failed)}')
    baselines = {}
    if args.summary:
        for name in BASELINES:
            out = SUPPLY_OUT / (name + args.suffix)
            if args.case and not (out / 'acceptance.json').is_file():
                continue
            data = run_case(name, SUPPLY_CASES[name], args.sim.resolve(), args.suffix,
                            check_only=True, build=args.p1_build_dir.resolve(), destination=SUPPLY_OUT)
            baselines[name] = out, summarize(out, data)
    records = [*(results[name] for name in selected), *baselines.values()]
    if len({result['measurement_protocol'] for _, result in records}) != 1:
        raise ValueError('cannot compare campaigns with different timing protocols')
    verify_payloads(records)
    if args.summary:
        args.summary.write_text(json.dumps(
            dict(baselines={name: data for name, (_, data) in baselines.items()},
                 cases={name: results[name][1] for name in selected}),
            indent=2, allow_nan=False) + '\n')
    print(f'Verified {len(selected)} KP950 P1/P2 cases', flush=True)


if __name__ == '__main__':
    main()

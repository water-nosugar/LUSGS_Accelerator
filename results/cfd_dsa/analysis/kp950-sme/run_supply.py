"""Run and verify KP950 packed DMA, L3 and CPU/SME Tile comparisons."""

from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
from pathlib import Path
import re
from statistics import mean

from run_kp950 import Case, ROOT, rows, run_case

BUILD = ROOT / 'build/cfd_dsa/kp950-supply'
OUT = ROOT / 'results/cfd_dsa/campaigns/kp950-supply'

PACKED = dict(
    coeff_sme_packed_input=1, coeff_extended_input_slots=1,
    coeff_input_slots=16, coeff_stream_window=16, coeff_spm_outstanding=96,
    coeff_dma_issue_packets=2, coeff_dma_issue_bytes=128,
    coeff_onchip_queue_depth=112, coeff_line_output_depth=24,
)
READ = dict(PACKED, coeff_stream_read_no_allocate=1)
STREAM = dict(READ, coeff_stream_write_no_allocate=1)
ALL_WRITES = dict(STREAM, coeff_stream_spill_no_allocate=1)
PIPELINE = dict(STREAM, coeff_grid_tile_cells=256)


def trial(options=None, *, level=5, cells=4096, rounds=2, mode='throughput',
          trace=False, spm_kib=512, timing='kp950-nom', **overrides):
    options = dict(options or {}, coeff_grid_core_stats=1)
    options.update(overrides)
    return Case(level, cells=cells, rounds=rounds, mode=mode, trace=trace, spm_kib=spm_kib,
                timing=timing, overrides=tuple(options.items()))


SMOKE = {
    'single-cell': trial(ALL_WRITES, cells=1),
    'spill-and-wrap': trial(ALL_WRITES, cells=769, trace=True,
                           spm_kib=384, coeff_grid_tile_cells=256),
}
MEMORY = {
    'l5-soa': trial(),
    'l5-packed-96': trial(PACKED),
    'l5-packed-120': trial(PACKED, coeff_input_slots=24, coeff_stream_window=24,
                          coeff_spm_outstanding=120, coeff_onchip_queue_depth=144),
    'l5-stream-read': trial(READ),
    'l5-stream-output': trial(STREAM),
    'l5-stream-all-writes': trial(ALL_WRITES),
}
L3 = {
    **{f'l{level}-l3-{size}m': trial(STREAM, level=level, kp950_l3_kib=size*1024)
       for size in (4, 8) for level in range(1, 6)},
    'l5-l3-8m-conservative': trial(STREAM, kp950_l3_kib=8192, timing='kp950-cons'),
}
SCALE = {
    'l5-soa-16k': trial(cells=16384, kp950_l3_kib=4096),
    'l5-stream-16k': trial(STREAM, cells=16384, kp950_l3_kib=4096),
    'l5-stream-all-writes-16k': trial(ALL_WRITES, cells=16384, kp950_l3_kib=4096),
    'l5-stream-64k': trial(STREAM, cells=65536, rounds=1, kp950_l3_kib=4096),
}
TILE = {
    'l5-tile-4k': trial(PIPELINE),
    'l5-tile-16k': trial(PIPELINE, cells=16384, kp950_l3_kib=4096),
    'l5-tile-64k': trial(PIPELINE, cells=65536, rounds=1, kp950_l3_kib=4096),
    'l5-tile-close': trial(PIPELINE, mode='converge', rounds=12),
}
SUITES = dict(smoke=SMOKE, memory=MEMORY, l3=L3, scale=SCALE, tile=TILE)
CASES = {name: case for suite in SUITES.values() for name, case in suite.items()}


def verify_trace(out, data, case):
    log = out / 'simout.txt'
    cycles = data['kp950']['controller_ticks']
    output = list(rows(log, 'CFD_OUTPUT_BURST'))
    tiles = list(rows(log, 'CFD_INPUT_TILE'))
    packets = list(rows(log, 'CFD_SME_PACKED_PACKET'))
    responses = {p['packet']: int(p['tick']) // cycles
                 for p in rows(log, 'CFD_DMA_PACKET') if p['event'] == 'response'}

    for round_ in data['rounds']:
        token = round_['controller']['token']
        writes = [p for p in output if p['token'] == token and p['event'] == 'issue']
        start = int(writes[-1]['addr'], 16)
        end = start + 40 * case.cells
        for p in writes:
            size = int(p['bytes'])
            end -= size
            if end != int(p['addr'], 16) or end % 64 or not (0 < size <= 64):
                raise ValueError('output write trace is not line-aligned in reverse order')
        if end != start:
            raise ValueError('output trace did not cover exactly the result extent')

        tile_cells = int(round_['input_tiles']['tile_cells'])
        ends = list(range(tile_cells, case.cells, tile_cells)) + [case.cells]
        publications, releases = [
            {int(t['end']): int(t['cycle']) for t in tiles
             if t['event'] == event and t['token'] == token}
            for event in ('publish', 'release')]
        if sorted(publications) != ends or sorted(releases) != ends:
            raise ValueError('tile trace lost a publication or ownership release')
        for i, end in enumerate(ends):
            first = i * tile_cells
            region = [p for p in packets if p['owner'] == token and
                      first <= int(p['cell']) < end]
            if ({int(p['cell']) for p in region} != set(range(first, end))
                    or min(int(p['cycle']) for p in region) < publications[end]
                    or max(responses[p['packet']] for p in region) > releases[end]
                    or (i >= 2 and releases[ends[i-2]] > publications[end])):
                raise ValueError('tile read preceded publication or buffer reuse preceded release')


def summarize(data):
    case = data['case']
    rounds = data['rounds']
    n = case['cells']
    return dict(
        case=case,
        rounds=len(rounds),
        cycles_per_point={key: mean(r[key] for r in rounds)/n
                          for key in ('forward', 'backward', 'total', 'core_cycles')},
        measurement_protocol=data['measurement_protocol'],
        iteration_cycles_per_point=mean(r['iteration_cycles'] for r in rounds)/n,
        solver_roi_cycles_per_point=mean(r['roi_cycles'] for r in rounds)/n,
        assembled_cycles_per_point=mean(int(r['guest']['assemble_cycles']) for r in rounds)/n,
        producer_wait_cycles_per_point=mean(
            int(r.get('input_tiles', {}).get('producer_wait', 0)) for r in rounds)/n,
        dram_gbs=mean(r['dram_gbs'] for r in rounds),
        solver_bytes_per_point=mean((r['read_bytes']+r['written_bytes'])/n for r in rounds),
        solver_ddr_read_bytes_per_point=mean(r['read_bytes'] for r in rounds)/n,
        solver_ddr_write_bytes_per_point=mean(r['written_bytes'] for r in rounds)/n,
        core_bytes_per_point=mean(
            (r['core_memory']['read_bytes']+r['core_memory']['written_bytes'])/n for r in rounds),
        input_dram_bytes_per_point=mean(r['coeff_input_read_bytes'] for r in rounds)/n,
        input_packets_per_point=mean(r['dma_memory']['input_packets'] for r in rounds)/n,
        l2_input_hits=mean(r['dma_memory']['l2_input_hits'] for r in rounds),
        l3_input_hits=mean(r['dma_memory']['l3_input_hits'] for r in rounds),
        read_for_ownership=mean(r['dma_memory']['read_for_ownership'] for r in rounds),
        output_packets=mean(int(r['schedule']['output_packets_completed']) for r in rounds),
        output_queue_stalls=mean(int(r['schedule']['output_queue_stalls']) for r in rounds),
        spill_points=mean(r['spill_points'] for r in rounds),
        max_tile_data_wait=max(r['tile_wait'] for r in rounds),
        max_vector_no_mshrs=max(r['vector_cache_stats'].get('blockedCycles::no_mshrs', 0)
                                for r in rounds),
        max_sweep_residual=max(float(r['ref']['inner_residual']) for r in rounds),
        jacobian_relative_residual=[
            float(r['ref']['jacobian_relative_residual'])
            if 'jacobian_relative_residual' in r['ref'] else None for r in rounds],
        final_relative_residual=float(data['result']['relative_residual']),
    )


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--suite', choices=(*SUITES, 'all'), default='smoke')
    parser.add_argument('--case', action='append', choices=CASES)
    parser.add_argument('--jobs', type=int, default=1)
    parser.add_argument('--suffix', default='')
    parser.add_argument('--sim', type=Path, default=BUILD/'tile-gem5.opt')
    parser.add_argument('--build-dir', type=Path, default=BUILD)
    parser.add_argument('--verify', action='store_true')
    parser.add_argument('--summary', type=Path)
    args = parser.parse_args()
    if args.jobs < 1 or (args.suffix and not re.fullmatch(r'-[\w-]+', args.suffix)):
        parser.error('jobs must be positive and suffixes must begin with a hyphen')
    selected = dict.fromkeys(args.case or (CASES if args.suite == 'all' else SUITES[args.suite]))

    def run(name):
        case = CASES[name]
        data = run_case(name, case, args.sim.resolve(), args.suffix, args.verify,
                        build=args.build_dir.resolve(), destination=OUT)
        out = OUT / (name + args.suffix)
        if case.trace:
            verify_trace(out, data, case)
        return summarize(data)

    results = {}
    failed = {}
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = {pool.submit(run, name): name for name in selected}
        for future in as_completed(futures):
            name = futures[future]
            try:
                results[name] = future.result()
            except Exception as error:
                failed[name] = str(error)
                print(f'Failed {name}: {error}', flush=True)
    if failed:
        raise SystemExit(f'{len(failed)} failed cases: {", ".join(failed)}')

    if len({data['measurement_protocol'] for data in results.values()}) != 1:
        raise ValueError('cannot compare campaigns with different timing protocols')
    # Under a fixed arithmetic level the memory paths must reproduce the same
    # checksummed FP64 output and outer residual bit for bit on matching rounds.
    snapshots = {}
    initial_inputs = {}
    for name in selected:
        case = CASES[name]
        out = OUT / (name + args.suffix)
        for snapshot in sorted(out.glob('grid-*.bin')):
            contents = snapshot.read_bytes()
            if snapshot.name == 'grid-0001.bin':
                # GridSnapshot begins with cells, round and four input hashes.
                hashes = contents[16:48]
                if initial_inputs.setdefault(case.cells, hashes) != hashes:
                    raise SystemExit(f'{snapshot} started with different coefficients')
            key = (case.level, case.cells, snapshot.name)
            original = snapshots.setdefault(key, snapshot)
            if original != snapshot and original.read_bytes() != contents:
                raise SystemExit(f'{snapshot} differs from {original} at a fixed arithmetic level')

    if args.summary:
        args.summary.write_text(json.dumps(
            {name: results[name] for name in selected}, indent=2, allow_nan=False) + '\n')
    print(f'Verified {len(results)} KP950 supply cases', flush=True)


if __name__ == '__main__':
    main()

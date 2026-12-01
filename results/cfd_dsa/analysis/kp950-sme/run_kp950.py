"""Run and independently verify the same cold FP64 line on KP950 profiles."""
from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import asdict, dataclass, replace
import json
import math
import os
from pathlib import Path
import re
import runpy
from statistics import mean
import subprocess
import sys
from time import monotonic

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / 'build/cfd_dsa/kp950'
OUT = ROOT / 'results/cfd_dsa/campaigns/kp950-sme'
CONFIG = ROOT / 'projects/cfd_dsa/configs'
GRID = runpy.run_path(HERE.with_name('grid-phase12-20261130') / 'run_grid.py')
sys.path.insert(0, str(CONFIG))
from kp950_profile import (CACHE_TIMING, CPU_CLOCK_MHZ, SME_QUADS, SVE_QUADS,
                           TIMINGS, controller_ticks, cpu_fp_latencies)

rows = GRID['rows']
sha256 = GRID['sha256']
option_value = GRID['option_value']
MEASUREMENT_PROTOCOL = 'post-update'
SW_CONFIG = CONFIG / 'lusgs/run_cfd_cpu_study.py'
HW_CONFIG = GRID['CONFIG']
REFERENCE = BUILD / 'grid_reference'


@dataclass(frozen=True)
class Case:
    level: int
    kernel: str = ''
    cells: int = 4096
    rounds: int = 2
    mode: str = 'throughput'
    spm_kib: int = 512
    channels: int = 2
    timing: str = 'kp950-nom'
    trace: bool = False
    overrides: tuple = ()


BASE = dict(
    coeff_study_cache='legacy', coefficient_update_interval=1,
    coeff_sme_warm_base_mode='direct', coeff_sme_reuse_hint=1,
    coeff_sme_adaptive_k=0, coeff_line_cache_cells=0,
    coeff_sme_packed_input=0, coeff_sme_ubar_spill=1,
    coeff_sme_ubar_mode='resident', coeff_sme_upper_split=3,
    coeff_sme_reverse_contexts=0, coeff_sme_reverse_wavefront=0,
    coeff_record_policy='cold-summary', coeff_sme_lanes=64,
    coeff_sme_forward_tile_rotate=1, coeff_sme_ingress_ports=3,
    coeff_input_slots=8, coeff_extended_input_slots=0, coeff_stream_window=16,
    coeff_output_buffer_depth=2, coeff_data_commit_depth=2,
    coeff_onchip_queue_depth=48, coeff_line_output_depth=8,
    coeff_sme_depth=20, coeff_spm_outstanding=48,
    coeff_line_tile_buffers=2, coeff_tile_prefetch_buffers=4,
    coeff_back_operand_depth=4, coeff_summary_engines=4,
    coeff_summary_depth=8, coeff_rhs_product_depth=8,
    coeff_sme_spill_write_cap=20, coeff_sme_feedback_reg=1,
)
LEVELS = (
    dict(coeff_sme_array_mode='2d-base', coeff_sme_2d_segments=1,
         coeff_sme_2d_mixed_kind=0, coeff_sme_2d_panel_pack=0,
         coeff_sme_2d_panel_b_overlap=0, coeff_sme_2d_candidate_window=0,
         coeff_sme_div_units=1, coeff_cluster_div_ii=4,
         coeff_sme_contexts=4, coeff_sme_cold_frontier_opt=0, coeff_sme_packed_spill=0),
    dict(coeff_sme_array_mode='2d-rs', coeff_sme_2d_segments=3,
         coeff_sme_2d_mixed_kind=1, coeff_sme_2d_panel_pack=1,
         coeff_sme_2d_panel_b_overlap=1, coeff_sme_2d_candidate_window=8),
    dict(coeff_sme_div_units=2, coeff_cluster_div_ii=2),
    dict(coeff_sme_contexts=12, coeff_sme_cold_frontier_opt=1),
    dict(coeff_sme_packed_spill=1),
)
SMOKE = {
    'smoke-sve65': Case(0, 'sve', cells=65),
    'smoke-sme65': Case(0, 'sme', cells=65),
    'smoke-l1-65': Case(1, cells=65, spm_kib=256),
    'smoke-l2-65': Case(2, cells=65, spm_kib=256),
    'smoke-l5-769': Case(5, cells=769, rounds=1, spm_kib=256, trace=True),
}
LEAN = tuple(dict(
    coeff_sme_2d_segments=2, coeff_sme_2d_panel_pack=0,
    coeff_sme_2d_panel_b_overlap=0, coeff_sme_div_units=1,
    coeff_cluster_div_ii=4, coeff_sme_contexts=8, coeff_sme_cold_frontier_opt=0,
).items())
CLOSURE = {
    **{f'l0-{kernel}-close': Case(0, kernel, rounds=12, mode='converge')
       for kernel in ('sve', 'sme')},
    **{f'l5-close-{cells}-{spm}k': Case(5, cells=cells, rounds=12, mode='converge', spm_kib=spm)
       for cells in (4096, 16384) for spm in (256, 512)},
    'l5-lean-close': Case(5, rounds=12, mode='converge', overrides=LEAN),
}
MAIN = {**{f'l0-{kernel}': Case(0, kernel) for kernel in ('sve', 'sme')},
        **{f'l{i}': Case(i) for i in range(1, 6)}}
SENSITIVITY = {
    'l2-two-segments': Case(2, overrides=(('coeff_sme_2d_segments', 2),)),
    'l2-no-panel-pack': Case(2, overrides=(('coeff_sme_2d_panel_pack', 0),
                                          ('coeff_sme_2d_panel_b_overlap', 0))),
    'l3-one-div-ii2': Case(3, overrides=(('coeff_sme_div_units', 1),)),
    **{f'l4-ctx{n}': Case(4, overrides=(('coeff_sme_contexts', n),
                                        ('coeff_sme_cold_frontier_opt', 0)))
       for n in (8, 12)},
    'l5-one-channel': Case(5, channels=1),
    'l0-sve-one-channel': Case(0, 'sve', channels=1),
    'l0-sme-one-channel': Case(0, 'sme', channels=1),
    'l0-sve-conservative': Case(0, 'sve', timing='kp950-cons'),
    'l0-sme-conservative': Case(0, 'sme', timing='kp950-cons'),
    'l1-conservative': Case(1, timing='kp950-cons'),
    'l5-conservative': Case(5, timing='kp950-cons'),
    'l5-input2': Case(5, overrides=(('coeff_input_slots', 2),)),
    'l5-input4': Case(5, overrides=(('coeff_input_slots', 4),)),
    'l5-vector-lat50': Case(5, overrides=tuple(
        (f'coeff_dma_cache_{field}_latency', 50) for field in ('tag', 'data', 'response'))),
    'l5-output32': Case(5, overrides=(('coeff_line_output_depth', 32),)),
    'l5-fragments64': Case(5, overrides=(('coeff_spm_outstanding', 64),)),
    'l5-back-operands8': Case(5, overrides=(('coeff_back_operand_depth', 8),)),
    'l5-lean': Case(5, overrides=LEAN),
    'l5-lean-256k': Case(5, spm_kib=256, overrides=LEAN),
    'l5-1m': Case(5, spm_kib=1024),
    'l5-128k-compact': Case(5, spm_kib=128, overrides=tuple(dict(
        coeff_input_slots=1, coeff_output_buffer_depth=1, coeff_data_commit_depth=1,
        coeff_sme_contexts=8, coeff_sme_depth=12, coeff_onchip_queue_depth=24,
        coeff_spm_outstanding=32, coeff_line_tile_buffers=2, coeff_tile_prefetch_buffers=1,
        coeff_summary_engines=2, coeff_summary_depth=4, coeff_completion_depth=2,
        coeff_warm_write_depth=1,
    ).items())),
    'l5-deferred': Case(5, overrides=(('coeff_sme_ubar_mode', 'deferred'),
                    ('coeff_sme_reverse_contexts', 4), ('coeff_sme_upper_split', 5),
                    ('coeff_sme_reverse_wavefront', 1))),
    'l5-deferred-16k': Case(5, cells=16384, overrides=(('coeff_sme_ubar_mode', 'deferred'),
                    ('coeff_sme_reverse_contexts', 4), ('coeff_sme_upper_split', 5),
                    ('coeff_sme_reverse_wavefront', 1))),
}
SUITES = dict(smoke=SMOKE, main=MAIN, closure=CLOSURE, sensitivity=SENSITIVITY)
CASES = {name: case for suite in SUITES.values() for name, case in suite.items()}


def hardware_options(case):
    options = BASE.copy()
    for level in LEVELS[:case.level]:
        options.update(level)
    options.update(coeff_line_spm_bytes=case.spm_kib * 1024,
                   coeff_preprocess_trace_enable=int(case.trace),
                   coeff_preprocess_trace_cells=case.cells)
    options.update(case.overrides)
    return options


def command_for(case, sim, out, build=BUILD):
    options = dict(target_profile='kp950', coeff_timing_profile=case.timing,
                   dram_channels=case.channels, lusgs_cells=case.cells,
                   bench_iters=case.rounds, coeff_grid_study=case.mode,
                   max_ticks=10_000_000_000_000)
    if case.level:
        guest = build / 'test_cfd_lusgs_patha_step2_arm'
        options.update(hardware_options(case))
        # Use the archived single-line schedule with this experiment's memory and timing.
        stale = {'dram-model', 'dram-channels', 'coeff-dma-cache-mshrs',
                 'coeff-dma-cache-write-buffers', 'trsv5-trace-file',
                 'coeff-cluster-mul-lat', 'coeff-cluster-add-lat',
                 'coeff-cluster-div-lat', 'coeff-sme-fma-latency',
                 'coeff-sme-warm-back-split', 'coeff-sme-warm-vertical-rhs',
                 'coeff-sme-warm-single-tile', 'coeff-sme-warm-bypass',
                 'coeff-sme-critical-arb'}
        flags = {arg.partition('=')[0].removeprefix('--'): arg
                 for arg in GRID['PROFILE'].read_text().splitlines()}
        selected = {key.replace('_', '-') for key in options}
        base = [arg for key, arg in flags.items() if key not in stale | selected]
    else:
        guest = build / f'test_cfd_cpu_grid_{case.kernel}_arm'
        options.update(case.overrides)
        base = []
    options['binary'] = guest
    return [str(sim), '--redirect-stdout', '-d', str(out),
            str(HW_CONFIG if case.level else SW_CONFIG), *base,
            *(f'--{key.replace("_", "-")}={value}' for key, value in options.items())], guest


INPUT = 'cpu.local_spm.coeff_input'
DMA = 'cpu.local_spm.coeff_dma'


def metric_blocks(out, rounds, core_stats=False):
    stat_blocks = (out / 'stats.txt').read_text().split('Begin Simulation Statistics')[1:]
    stride = 3 if core_stats else 2
    if len(stat_blocks) < stride * rounds:
        raise ValueError('missing grid ROI dumps')
    wanted = re.compile(
        r'^(finalTick|system\.cpu\.commitStats0\.committedInstType::\w+|'
        r'system\.(?:dram_ctrls\d+|dram)\.dram\.'
        r'(?:bytes(?:Read|Written)::total|bytesRead::cpu\.local_spm\.coeff_input|'
        r'readRowHits|readBursts)|'
        r'system\.coeff_vector_cache\.blocked(?:Cycles|Causes)::\w+|'
        r'system\.(?:coeff_vector_cache|l2|l3)\.(?:ReadReq|ReadCleanReq|ReadSharedReq|'
        r'ReadExReq|WriteLineReq|WritebackDirty)\.(?:hits|misses|accesses)::'
        r'(?:cpu\.local_spm\.coeff_(?:input|dma)|writebacks))\s+(\d+)', re.M)

    def difference(start, end):
        delta = {k: v - start.get(k, 0) for k, v in end.items()}
        if delta.get('finalTick', 0) <= 0 or any(d < 0 for d in delta.values()):
            raise ValueError('non-monotonic grid ROI counters')
        return delta

    for i in range(rounds):
        snapshots = [dict((key, int(value)) for key, value in wanted.findall(block))
                     for block in stat_blocks[stride*i:stride*(i+1)]]
        yield (difference(*snapshots[-2:]),
               difference(snapshots[0], snapshots[-1]) if core_stats else None)


def memory_metrics(delta):
    def count(suffix):
        return sum(v for k, v in delta.items() if k.endswith(suffix))

    return dict(read_bytes=count('.dram.bytesRead::total'),
                written_bytes=count('.dram.bytesWritten::total'),
                coeff_input_read_bytes=count(f'.dram.bytesRead::{INPUT}'),
                dram_read_bursts=count('.dram.readBursts'),
                dram_read_row_hits=count('.dram.readRowHits'))


def software_reference(case, config, reference):
    process = config['process_cmd']
    output = option_value(process, '--coeff-grid-output')
    host = option_value(process, '--coeff-grid-fast-host', '0')
    pivot = option_value(process, '--pretransform-diag-epsilon', '1e-12')
    return [str(reference), str(case.rounds), '--lusgs-cells', str(case.cells),
            '--lusgs-mode', 'step2-pretransform-raw-optprep-stream',
            '--coeff-streaming-enable=1', '--coeff-stream-line-autonomous=1',
            '--coeff-preprocess-model=event', '--lu5-model=event',
            '--coeff-base-solve=direct', '--lu-forwarding=1',
            '--coeff-stream-dinv-consumer=direct', '--coeff-stream-lbar-consumer=direct',
            '--coeff-stream-ubar-consumer=direct', '--coeff-line-opt-level=13',
            '--coefficient-update-interval', '1', '--coeff-local-ubar', '1',
            '--coeff-warm-summary', '1', '--coeff-line-cache-allowed', '0',
            '--coeff-publish-lu', '0', '--lusgs-check', '1',
            '--coeff-grid-study', case.mode, '--coeff-grid-output', output,
            '--coeff-grid-verify=1', '--coeff-grid-fast-host', host,
            '--pretransform-diag-epsilon', pivot]


def software_metrics(out, config, case, reference):
    log = out / 'simout.txt'
    timing, = rows(log, 'CFD_CPU_GRID_CONFIG')
    phases = list(rows(log, 'CFD_CPU_GRID_PHASE'))
    result, guest_rounds, refs, trajectory = GRID['verify_numeric'](
        out, software_reference(case, config, reference))
    if (timing['kernel'] != case.kernel or timing['timing'] != 'gem5'
            or int(timing['clock_mhz']) != config['kp950']['cpu_clock_mhz']
            or len(phases) != len(refs)):
        raise ValueError('software kernel, clock or phase count disagrees with case')
    rounds = []
    for g, ref, phase, (delta, _) in zip(guest_rounds, refs, phases,
                                        metric_blocks(out, len(refs))):
        matrix = delta.get('system.cpu.commitStats0.committedInstType::MatrixOP', 0)
        sve = delta.get('system.cpu.commitStats0.committedInstType::SimdFloatMultAcc', 0)
        if (phase['unit'] != 'cycles' or phase['round'] != g['round']
                or (case.kernel == 'sme' and not matrix)
                or (case.kernel == 'sve' and (matrix or not sve))):
            raise ValueError('architectural FP64 execution evidence missing')
        prep, forward, backward, total = (int(phase[k]) for k in
                                          ('preprocess', 'forward', 'backward', 'total'))
        if not all(x > 0 for x in (prep, forward, backward)) or not 0 <= total-prep-forward-backward <= 2:
            raise ValueError('invalid software phase timestamps')
        rounds.append(dict(guest=g, ref=ref, preprocess=prep, forward=forward,
            backward=backward, total=total, roi_ticks=delta['finalTick'],
            matrix_ops=matrix, sve_fma_ops=sve, **memory_metrics(delta)))
    return dict(result=result, cpu_trajectory=trajectory, rounds=rounds)


def verify_tree_scan(phases, cells):
    # Each non-boundary point forms five length-five products and combines
    # them with five vector add/subtract operations, including the base.
    expected = 25 * (cells - 1)
    for phase in phases.values():
        if any(int(phase[key]) != expected for key in
               ('mul', 'add', 'mul_returned', 'add_returned')):
            raise ValueError('archive does not match the current SME tree scan')


def hardware_metrics(out, config, case, reference):
    log = out / 'simout.txt'
    options = hardware_options(case)
    timing = TIMINGS[case.timing]
    answer = GRID['verify'](out, config, bool(options['coeff_sme_packed_spill']), reference)
    dividers = {x['token']: x for x in rows(log, 'CFD_SME_DIVIDER')}
    arrays = {x['token']: x for x in rows(log, 'CFD_SME_2D_STATS')}
    input_tiles = {r['token']: r for r in rows(log, 'CFD_INPUT_TILES')}
    core_stats = bool(options.get('coeff_grid_core_stats', 0))
    tile_cells = int(options.get('coeff_grid_tile_cells', 0))
    for r, (delta, core) in zip(answer['rounds'],
                                 metric_blocks(out, len(answer['rounds']), core_stats)):
        hw, schedule, storage = r['controller'], r['schedule'], r['storage']
        token = hw['token']
        if any(int(hw[key]) for key in ('warm_rhs_width', 'warm_back_split',
                'warm_vertical_rhs', 'warm_single_tile', 'warm_bypass', 'warm_critical_arb',
                'warm_base_mode', 'inv_policy_enabled', 'inv_sparse_i5')):
            raise ValueError('warm or inverse path active in the K=1 experiment')
        divider, array = dividers[token], arrays[token]
        if any(int(hw[f'{op}_latency']) != timing[op] for op in ('fma', 'mul', 'add', 'div')):
            raise ValueError('controller operator latencies differ from the selected profile')
        expected_packed = max(0, case.cells-2) if options['coeff_sme_2d_panel_pack'] else 0
        if int(hw.get('cold_packed_cells', 0)) != expected_packed:
            raise ValueError('cold panel packing did not cover the expected interior points')
        if (int(divider['units']) != options['coeff_sme_div_units']
                or int(divider['ii']) != options['coeff_cluster_div_ii']
                or int(hw['contexts']) != options['coeff_sme_contexts']
                or int(array['segments_max']) != options['coeff_sme_2d_segments']
                or int(hw['feedback_reg']) != options['coeff_sme_feedback_reg']
                or int(hw['cold_frontier_opt']) != options['coeff_sme_cold_frontier_opt']
                or int(storage['capacity']) != case.spm_kib*1024):
            raise ValueError('ablation knobs differ from controller logs')
        verify_tree_scan(r['phases'], case.cells)
        r.update(preprocess=None, forward=int(schedule['backward_start'])-int(hw['start']),
                 backward=int(schedule['backward_done'])-int(schedule['backward_start']),
                 total=int(hw['done'])-int(hw['start']), roi_ticks=delta['finalTick'],
                 divider=divider, array=array, spill_points=int(hw['upper_spill_cells']),
                 tile_wait=int(storage['data_wait']), vector_cache_stats={
                     k.removeprefix('system.coeff_vector_cache.'): v
                     for k, v in delta.items() if k.startswith('system.coeff_vector_cache.')},
                 **memory_metrics(delta))
        if not 0 < r['forward']+r['backward'] <= r['total']:
            raise ValueError('invalid controller phase boundaries')
        if core is not None:
            r['core_memory'] = memory_metrics(core)
            r['core_cycles'] = int(r['guest']['core_cycles'])
            guest = r['guest']
            period = config['kp950']['controller_ticks']
            # Both intervals use a common end. Compare their start gap so
            # cache misses between the guest's end timestamp and the common
            # dump cannot invalidate otherwise correctly paired snapshots.
            solve_cycles = int(guest['solve_cycles'])
            start_gap = (core['finalTick'] - delta['finalTick']) / period
            if (r['core_cycles'] < max(int(guest['assemble_cycles']), solve_cycles)
                    or delta['finalTick']/period < r['total']
                    or start_gap < 0
                    or not math.isclose(r['core_cycles'] - solve_cycles, start_gap,
                                        rel_tol=1e-3, abs_tol=1024)):
                raise ValueError('guest/core statistics timestamps disagree')
        if tile_cells:
            tile = input_tiles[token]
            if (int(tile['tile_cells']) != tile_cells or
                    any(int(tile[k]) != case.cells for k in ('ready', 'released'))):
                raise ValueError('CPU/SME tile ring did not publish and release every point')
            r['input_tiles'] = tile
        if core_stats:
            r['dma_memory'] = dict(
                input_packets=delta.get(f'system.coeff_vector_cache.ReadReq.accesses::{INPUT}', 0),
                l2_input_hits=sum(delta.get(f'system.l2.{cmd}.hits::{INPUT}', 0)
                                  for cmd in ('ReadCleanReq', 'ReadSharedReq')),
                l3_input_hits=sum(delta.get(f'system.l3.{cmd}.hits::{INPUT}', 0)
                                  for cmd in ('ReadCleanReq', 'ReadSharedReq')),
                read_for_ownership=delta.get(f'system.l2.ReadExReq.accesses::{DMA}', 0),
                full_line_writes=delta.get(f'system.coeff_vector_cache.WriteLineReq.accesses::{DMA}', 0),
            )
            if options['coeff_sme_packed_input'] and r['dma_memory']['input_packets'] != (
                    10 * case.cells - (5 if case.cells == 1 else 4)):
                raise ValueError('packed coefficient DMA did not cover the expected cache lines')
        if options.get('coeff_stream_write_no_allocate') and (
                int(schedule['output_packets_completed']) != (case.cells * 40 + 63) // 64):
            raise ValueError('full-line output combiner emitted unexpected fragments')
    return answer


def case_spec(case):
    # Match the JSON representation of tuples in a persisted case.
    return json.loads(json.dumps(asdict(case)))


def verify_identity(out, config, case, reference, workload, simulator=None, guest=None):
    manifest = json.loads((out / 'manifest.json').read_text())
    if manifest['case'] != case_spec(case):
        raise ValueError('archived case differs from the requested experiment')
    if option_value(manifest['command'], '--coeff-timing-profile') != case.timing:
        raise ValueError('archived timing profile differs from the requested experiment')
    process = config['process_cmd']
    if process != workload['cmd'] or process[0] != config['guest_binary']:
        raise ValueError('resolved guest command differs from the simulated process')
    overrides = dict(case.overrides)
    host = str(overrides.get('coeff_grid_fast_host', '0'))
    epsilon = float(overrides.get('pretransform_diag_epsilon', 1e-12))
    if (option_value(process, '--coeff-grid-fast-host', '0') != host
            or float(option_value(process, '--pretransform-diag-epsilon', '1e-12')) != epsilon
            or option_value(process, '--coeff-grid-study') != case.mode):
        raise ValueError('resolved host mode, pivot threshold or convergence mode differs from the case')
    guest_path = option_value(manifest['command'], '--binary')
    if (Path(guest_path).resolve() != Path(config['guest_binary']).resolve()
            or manifest['guest_sha256'] != config['guest_sha256']):
        raise ValueError('resolved guest fingerprint differs from the manifest')
    for key, executable in (
            ('simulator_sha256', simulator or Path(manifest['command'][0])),
            ('guest_sha256', guest or Path(guest_path)),
            ('reference_sha256', reference)):
        if sha256(executable) != manifest[key]:
            raise ValueError(f'{key} does not match the archived executable: {executable}')

    protocol = manifest.get('measurement_protocol', 'pre-update')
    execution = list(rows(out / 'simout.txt', 'CFD_GRID_EXECUTION'))
    if execution or protocol != 'pre-update':
        expected = dict(host=host, pivot_epsilon=epsilon, audit=MEASUREMENT_PROTOCOL)
        if len(execution) != 1 or protocol != MEASUREMENT_PROTOCOL:
            raise ValueError('missing or incompatible guest timing protocol')
        executed, = execution
        executed['pivot_epsilon'] = float(executed['pivot_epsilon'])
        if executed != expected:
            raise ValueError('guest execution metadata differs from the requested experiment')
    return protocol


def verify(out, case, reference=REFERENCE, *, simulator=None, guest=None):
    config = json.loads((out / 'resolved_experiment.json').read_text())
    system = json.loads((out / 'config.json').read_text())['system']
    workload, = system['cpu']['workload']
    protocol = verify_identity(out, config, case, reference, workload, simulator, guest)
    target = config['kp950']
    memory = config['memory']
    if (config['target_profile'] != 'kp950'
            or memory['preset'] != 'DDR5_6400_4x8'
            or memory.get('channels', 1) != case.channels
            or target['cpu_clock_mhz'] != CPU_CLOCK_MHZ
            or target['sve_bits'] != SVE_QUADS*128 or target['sme_bits'] != SME_QUADS*128
            or (bool(case.trace) and config['controller_environment'].get(
                'GEM5_CFD_COEFF_TRACE_ENABLE') != '1')
            or target['controller_ticks'] != controller_ticks(target['cpu_clock_mhz'])
            or target['controller_ticks'] != int(config['controller_environment']['GEM5_CFD_TICKS_PER_CYCLE'])):
        raise ValueError('output did not use the selected same-clock CPU/DDR5 topology')
    verify_topology(system, target, case)
    result = (hardware_metrics(out, config, case, reference) if case.level else
              software_metrics(out, config, case, reference))
    done = result['result']
    count = int(done['rounds'])
    if (int(done['cells']) != case.cells or not 0 < count <= case.rounds
            or (case.mode == 'throughput' and count != case.rounds)
            or (case.mode == 'converge' and
                (not float(done['relative_residual']) < 1e-10 or not result['cpu_trajectory']))):
        raise ValueError('grid completed with an unexpected shape or stopping condition')
    for r in result['rounds']:
        ref = r['ref']
        if not math.isfinite(float(ref['inner_residual'])):
            raise ValueError('non-finite FP64 replay result')
        g = r['guest']
        stage_sum = r.get('core_cycles', int(g['assemble_cycles']) + int(g['solve_cycles']))
        stage_sum += int(g['update_cycles'])
        if protocol == MEASUREMENT_PROTOCOL:
            if not math.isfinite(float(ref['jacobian_relative_residual'])):
                raise ValueError('non-finite Jacobian residual')
            r['iteration_cycles'] = int(g['iteration_cycles'])
            if r['iteration_cycles'] < stage_sum:
                raise ValueError('iteration span does not cover the timed stages')
        else:
            r['iteration_cycles'] = stage_sum
        cycles = target['controller_ticks']
        r['roi_cycles'] = r['roi_ticks'] / cycles
        r['dram_gbs'] = 1000*(r['read_bytes']+r['written_bytes']) / r['roi_ticks']
    return dict(case=asdict(case), kp950=target, memory=memory,
                measurement_protocol=protocol, **result)


def verify_topology(system, target, case):
    clock = system['clk_domain']
    domain = clock['path']
    if clock['clock'] != [target['controller_ticks']] or system['cpu']['clk_domain'] != domain:
        raise ValueError('CPU and controller clock periods differ')
    cpu = system['cpu']
    isa, = cpu['isa']
    if (isa['sve_vl_se'], isa['sme_vl_se']) != (SVE_QUADS, SME_QUADS):
        raise ValueError('resolved SVE/SME vector lengths differ from the profile')
    timing = TIMINGS[case.timing]
    expected_latencies = dict(cpu_fp_latencies(timing), MatrixMov=timing['mova'])
    observed = {
        op['opClass']: dict(cycles=op['opLat'], count=fu['count'],
                            pipelined=op['pipelined'])
        for queue in cpu['instQueues'] for fu in queue['fuPool']['FUList']
        for op in fu['opList'] if op['opClass'] in expected_latencies
    }
    if observed != target['cpu_fp_ops'] or {
            name: unit['cycles'] for name, unit in observed.items()
    } != expected_latencies:
        raise ValueError('resolved FP64 O3 functional units differ from the profile')
    for name in ('l1i', 'l1d', 'l2'):
        size = target['caches'][name]
        amount, unit = re.fullmatch(r'(\d+)(KiB|MiB)', size).groups()
        cache = system[name]
        if (cache['size'] != int(amount)*(1024 if unit == 'KiB' else 1048576)
                or cache['clk_domain'] != domain
                or any(cache[k] != v for k, v in CACHE_TIMING[name].items())):
            raise ValueError(f'incorrect resolved {name} cache')
    l3_kib = dict(case.overrides).get('kp950_l3_kib', 0)
    if target['caches'].get('l3_kib', 0) != l3_kib or ('l3' in system) != bool(l3_kib):
        raise ValueError('resolved L3 configuration differs from the case')
    if l3_kib:
        l3 = system['l3']
        if (l3['size'] != l3_kib*1024 or l3['clk_domain'] != domain
                or any(l3[k] != v for k, v in CACHE_TIMING['l3'].items())
                or not system['l2']['mem_side']['peer'].startswith('system.toL3Bus.')
                or not l3['cpu_side']['peer'].startswith('system.toL3Bus.')
                or not l3['mem_side']['peer'].startswith('system.membus.')):
            raise ValueError('L3 is not on the coherent CPU/SME path')
    controllers = system.get('dram_ctrls') or [system['dram']]
    if len(controllers) != case.channels:
        raise ValueError('unexpected physical memory topology')
    window, = (r for r in system['mem_ranges'] if r.startswith('0:'))
    ranges = ([window] if case.channels == 1 else
              [f'{window}:{i}:64' for i in range(case.channels)])
    if [ctrl['dram']['range'] for ctrl in controllers] != ranges or any(
            ctrl['dram']['device_bus_width']*ctrl['dram']['devices_per_rank'] != 32
            for ctrl in controllers):
        raise ValueError('DDR5 subchannel widths or address stripes differ')
    if case.level:
        cache = system.get('coeff_vector_cache', {})
        if (not target['vector_cache'] or cache.get('clk_domain') != domain
                or not cache.get('mem_side', {}).get('peer', '').startswith('system.toL2Bus.')
                or any(cache.get(k) != v for k, v in target['vector_cache'].items())):
            raise ValueError('coherent vector cache is missing or configured incorrectly')


def run_case(name, case, sim, suffix='', check_only=False, *, build=BUILD, destination=OUT):
    out = destination / (name+suffix)
    reference = build / 'grid_reference'
    if check_only:
        archived = json.loads((out / 'acceptance.json').read_text())
        _, guest = command_for(case, sim, out, build)
        result = verify(out, case, reference, simulator=sim, guest=guest)
        result['wall_seconds'] = archived['wall_seconds']
    else:
        cmd, guest = command_for(case, sim, out, build)
        manifest = dict(case=asdict(case), command=cmd, simulator_sha256=sha256(sim),
                        guest_sha256=sha256(guest), reference_sha256=sha256(reference),
                        measurement_protocol=MEASUREMENT_PROTOCOL)
        out.mkdir(parents=True, exist_ok=False)
        (out / 'manifest.json').write_text(json.dumps(manifest, indent=2)+'\n')
        print(f'Running {name+suffix}', flush=True)
        start = monotonic()
        with (out / 'driver.log').open('wb') as log:
            proc = subprocess.run(cmd, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT,
                                  env=dict(os.environ, GEM5_CFD_RESULTS_DIR=str(out)))
        if proc.returncode:
            raise RuntimeError(f'gem5 exited with status {proc.returncode}. See {out / "simout.txt"}')
        result = verify(out, case, reference, simulator=sim, guest=guest)
        result['wall_seconds'] = monotonic()-start
        (out / 'acceptance.json').write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
    total = mean(r['total'] for r in result['rounds']) / case.cells
    print(f'Passed {name+suffix}: {total:.3f} cycles/point, {len(result["rounds"])} rounds', flush=True)
    return result


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--suite', choices=(*SUITES, 'all'), default='smoke')
    parser.add_argument('--case', choices=CASES, action='append')
    parser.add_argument('--jobs', type=int, default=1)
    parser.add_argument('--suffix', default='')
    parser.add_argument('--verify', action='store_true')
    parser.add_argument('--sim', type=Path, default=BUILD/'kp950-gem5.opt')
    parser.add_argument('--build-dir', type=Path, default=BUILD)
    args = parser.parse_args()
    if args.jobs < 1 or (args.suffix and not re.fullmatch(r'-[\w-]+', args.suffix)):
        parser.error('jobs must be positive and a suffix must begin with a hyphen')
    selected = (args.case or (list(CASES) if args.suite == 'all' else list(SUITES[args.suite])))
    failures = []
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        future = {pool.submit(run_case, name, CASES[name], args.sim.resolve(),
                             args.suffix, args.verify,
                             build=args.build_dir.resolve()): name
                  for name in dict.fromkeys(selected)}
        for task in as_completed(future):
            name = future[task]
            try:
                task.result()
            except Exception as error:
                print(f'Failed {name+args.suffix}: {error}', file=sys.stderr, flush=True)
                failures.append(name)
    if failures:
        raise SystemExit(f'{len(failures)} failed cases: {", ".join(failures)}')


if __name__ == '__main__':
    main()

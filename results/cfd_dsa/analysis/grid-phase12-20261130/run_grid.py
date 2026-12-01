"""Run a full-size cold line or a manufactured FP64 convergence experiment."""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
from time import monotonic

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / 'build/cfd_dsa/grid-phase12'
CONFIG = ROOT / 'projects/cfd_dsa/configs/lusgs/run_cfd_lusgs_single_line_sme.py'
PROFILE = HERE / 'v36-p0p1.args'
OUT = ROOT / 'results/cfd_dsa/campaigns' / HERE.name


def sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as file:
        for block in iter(lambda: file.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def rows(path, tag):
    with path.open('rb') as stream:
        for line in stream:
            if line.startswith(tag.encode() + b' '):
                yield dict(re.findall(r'(\w+)=([^\s]+)', line.decode()))


def verify_spill_trace(guest, spills):
    expected = {info['token']: int(info['cells']) for info in spills}
    caps = {info['token']: int(info['cap']) for info in spills}
    local_ready = {(r['token'], int(r['cell'])): int(r['cycle'])
                   for r in rows(guest, 'CFD_LOCAL_READY')}
    pending = {}
    live = Counter()
    writes = Counter()
    last_response = {}
    last_allocated = {}
    next_reload = {}
    for event in rows(guest, 'CFD_PACKED_SPILL_DMA'):
        token = event['token']
        first, offset, count = (int(event[key]) for key in ('first', 'offset', 'bytes'))
        if first % 32 or first >= expected[token] or count != 64 or offset % 64 or offset >= 7680:
            raise ValueError('packed spill emitted a fragmented or out-of-range packet')
        key = (token, event['packet'])
        tile = (token, first)
        span = (first, offset, count)
        if event['event'] == 'issue':
            if key in pending or offset != writes[tile]*64:
                raise ValueError('duplicate or out-of-order packet within packed spill tile')
            start = offset if offset < 6400 else offset-6400
            stride = 200 if offset < 6400 else 40
            cycle = int(event['cycle'])
            if any(local_ready[token, first+cell] > cycle for cell in
                   range(start//stride, (start+63)//stride + 1)):
                raise ValueError('packed write preceded a contributing cell commit')
            pending[key] = span
            writes[tile] += 1
            live[token] += 1
            if live[token] > caps[token]:
                raise ValueError('write trace exceeded its credit limit')
        elif pending.pop(key, None) != span:
            raise ValueError('spill response does not match the packet and tile')
        else:
            live[token] -= 1
            last_response[tile] = int(event['cycle'])
    if pending or len(writes) != sum(expected.values())//32 or any(n != 120 for n in writes.values()):
        raise ValueError('packed spill trace did not complete all tiles')

    reloads = set()
    for r in rows(guest, 'CFD_TILE_EVENT'):
        token, first, cycle = r['token'], int(r['first']), int(r['cycle'])
        if r['event'] == 'forward_commit' and cycle < last_response.get((token, first), 0):
            raise ValueError('packed tile committed before its last write response')
        if r['event'] in ('forward_allocate', 'reload_start'):
            slot = (token, r['storage'])
            if cycle < last_response.get((token, last_allocated.get(slot)), 0):
                raise ValueError('physical tile was reused before its last write response')
            last_allocated[slot] = first
        if r['event'] == 'reload_start':
            if first >= expected[token] or first >= next_reload.get(token, expected[token]):
                raise ValueError('reload touched resident y or ran out of reverse tile order')
            if cycle < last_response[(token, first)]:
                raise ValueError('reverse reload preceded the tile write fence')
            next_reload[token] = first
            reloads.add((token, first))

    reads = Counter()
    pending = {}
    for r in rows(guest, 'CFD_TILE_DMA'):
        token = r['token']
        first, region, offset, count = (int(r[k]) for k in ('first', 'region', 'offset', 'bytes'))
        packet = (token, r['packet'])
        key = (token, first, region)
        if (token, first) not in reloads or region not in (0, 1) or count != 64:
            raise ValueError('reverse DMA read was not an aligned head tile packet')
        if r['event'] == 'issue':
            end = (1280, 6400)[region] - reads[key]*64
            if offset != end-64 or offset < 0 or packet in pending:
                raise ValueError('reverse DMA did not issue each word in descending order')
            pending[packet] = (key, offset)
            reads[key] += 1
        elif pending.pop(packet, None) != (key, offset):
            raise ValueError('reverse DMA response lacked a matching read')
    if pending or any((reads[token, first, 0], reads[token, first, 1]) != (20, 100)
                      for token, first in reloads):
        raise ValueError('reverse DMA did not consume the complete packed extent')


def option_value(command, name, default=None):
    value = default
    for index, arg in enumerate(command):
        if arg == name:
            value = command[index+1]
        elif arg.startswith(name + '='):
            value = arg.partition('=')[2]
    return value


def verify_numeric(out, command):
    """Independently replay a guest's FP64 output and nonlinear trajectory."""
    guest = out / 'simout.txt'
    ref_log = out / 'reference.log'
    # Verify the payloads in this archive even if it was copied or relocated.
    prefix = option_value(command, '--coeff-grid-output')
    command = [*command, '--coeff-grid-output', str(out / Path(prefix).name)]
    with ref_log.open('w') as log:
        result = subprocess.run(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
    if result.returncode:
        raise ValueError(f'independent FP64 verification failed. See {ref_log}')
    done, = rows(guest, 'CFD_GRID_DONE')
    ref_done, = rows(ref_log, 'CFD_GRID_DONE')
    if done != ref_done or done['valid'] != '1':
        raise ValueError('guest and independent CPU verification outcomes differ')
    guest_rounds = list(rows(guest, 'CFD_GRID_ROUND'))
    refs = list(rows(ref_log, 'CFD_GRID_ROUND'))
    if not len(guest_rounds) == len(refs) == int(done['rounds']) or not refs:
        raise ValueError('missing completed numeric round')
    audits = ('q_hash',) if 'q_hash' in refs[0] else ('d_hash', 'l_hash', 'u_hash', 'r_hash')
    for g, r in zip(guest_rounds, refs):
        for key in ('round', *audits, 'output_digest', 'outer_before', 'outer_after'):
            if g[key] != r[key]:
                raise ValueError(f'{key} disagrees with CPU replay')
    return done, guest_rounds, refs, list(rows(ref_log, 'CFD_GRID_CPU_TRAJECTORY'))


def verify(out, config, packed_spill, reference=None):
    guest = out / 'simout.txt'
    reference = reference or BUILD / 'grid_reference'
    command = [str(reference), *config['process_cmd'][1:], '--coeff-grid-verify=1']
    done, guest_rounds, refs, trajectory = verify_numeric(out, command)
    storage = list(rows(guest, 'CFD_LINE_STORAGE'))
    controllers = list(rows(guest, 'CFD_LINE_SCHEDULE'))
    sme = list(rows(guest, 'CFD_SME_CONFIG'))
    spills = list(rows(guest, 'CFD_PACKED_SPILL'))
    phases = {(r['token'], r['phase']): r for r in rows(guest, 'CFD_SME_PHASE')}
    if not len(guest_rounds) == len(refs) == len(storage) == len(sme) == int(done['rounds']):
        raise ValueError('missing completed round')
    if controllers and len(controllers) != len(refs):
        raise ValueError('missing controller completion or digest')
    if packed_spill and (not controllers or len(spills) != len(refs)):
        raise ValueError('missing packed spill accounting or controller digest')
    if packed_spill and config['controller_environment']['GEM5_CFD_COEFF_TRACE_ENABLE'] == '1':
        verify_spill_trace(guest, spills)
    stats = (out / 'stats.txt').read_text().split('Begin Simulation Statistics')[1:]
    stride = 3 if config['options'].get('coeff_grid_core_stats') else 2
    if len(stats) < stride*len(refs):
        raise ValueError('missing paired memory snapshots')
    data = []
    for i, (g, r, mem, hw) in enumerate(zip(guest_rounds, refs, storage, sme)):
        metric = lambda k: int(mem[k])
        used = sum(metric(k) for k in ('reserved', 'resident', 'cache_bytes'))
        if (used > metric('capacity') or metric('cache_bytes') or
                any(metric(f'{k}_issued') != metric(f'{k}_completed')
                    for k in ('read', 'write', 'packets'))):
            raise ValueError('finite storage or DMA completion invariant failed')
        if controllers and (controllers[i]['output_digest'] != g['output_digest'] or
                            int(controllers[i]['cache_hit'])):
            raise ValueError('DMA-visible result differs from controller digest')
        if packed_spill:
            spill = spills[i]
            prefix = int(spill['cells'])
            cap = int(spill['cap'])
            peak = int(spill['peak'])
            options = config['options']
            kp950 = config.get('kp950') or {}
            endpoint = kp950.get('vector_cache') or {}
            write_limit = min(64 if kp950 else 32,
                              int(endpoint.get('write_buffers', 32)),
                              int(options.get('coeff_spm_outstanding', 32)))
            extent = prefix*240
            if (spill['token'] != mem['token'] or prefix != int(hw['upper_spill_cells']) or
                    prefix % 32 or not 0 <= prefix < metric('cells') or
                    int(spill['tail_y_bytes']) != (metric('cells')-prefix)*40 or
                    int(spill['bytes']) != extent or metric('write_completed') != extent or
                    int(spill['packets'])*64 != extent or int(spill['live']) or
                    not 0 <= peak <= cap < write_limit or bool(peak) != bool(prefix) or
                    metric('read_completed') > extent or metric('read_completed') % 7680 or
                    metric('packets_completed')*64 != metric('read_completed') or
                    metric('reload_tiles')*7680 != metric('read_completed')):
                raise ValueError('packed spill payload or finite write credit invariant failed')
        tick = []
        dram = []
        for block in stats[stride*(i+1)-2:stride*(i+1)]:
            tick.append(int(re.search(r'^finalTick\s+(\d+)', block, re.M)[1]))
            counters = re.findall(
                r'^system\.(?:dram_ctrls\d+|dram)\.dram\.bytes(?:Read|Written)::total\s+(\d+)',
                block, re.M)
            if not counters:
                raise ValueError('memory snapshot is missing DDR byte counters')
            dram.append(sum(map(int, counters)))
        if dram[1] < dram[0] or tick[1] <= tick[0]:
            raise ValueError('paired memory snapshots have invalid counter deltas')
        row = dict(guest=g, ref=r, storage=mem, controller=hw,
                   spm_used=used, dram_bytes=dram[1]-dram[0],
                   dram_gbs=1000*(dram[1]-dram[0])/(tick[1]-tick[0]),
                   phases={key: phases[(mem['token'], key)] for key in ('forward', 'backward')})
        if controllers:
            row['schedule'] = controllers[i]
        if packed_spill:
            row['spill'] = spill
        data.append(row)
    return dict(result=done, rounds=data, reference_sha256=sha256(reference),
                cpu_trajectory=trajectory)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('name')
    parser.add_argument('cells', type=int)
    parser.add_argument('--rounds', type=int, default=1)
    parser.add_argument('--profile', choices=('t1', 't2'), default='t2')
    parser.add_argument('--mode', choices=('throughput', 'converge'), default='throughput')
    parser.add_argument('--spm', type=int, default=3670016)
    parser.add_argument('--soa', action='store_true')
    parser.add_argument('--packed-spill', action='store_true')
    parser.add_argument('--write-cap', type=int, default=16)
    parser.add_argument('--dma-outstanding', type=int)
    parser.add_argument('--cache', choices=('legacy', 'prepared', 'evicted'), default='legacy')
    parser.add_argument('--trace', action='store_true')
    parser.add_argument('--sim', type=Path, default=ROOT / 'build/ARM/gem5.opt')
    parser.add_argument('--guest', type=Path, default=BUILD / 'test_cfd_lusgs_patha_step2_arm')
    args = parser.parse_args()
    out = OUT / args.name
    out.mkdir(parents=True, exist_ok=False)
    cmd = [str(args.sim.resolve()), '--redirect-stdout', '-d', str(out), str(CONFIG)]
    overrides = {
        'binary': args.guest.resolve(), 'bench-iters': args.rounds,
        'coeff-grid-study': args.mode, 'lusgs-cells': args.cells, 'dram-size': '1GiB',
        'coeff-study-cache': args.cache, 'coefficient-update-interval': 1,
        'coeff-sme-warm-base-mode': 'direct', 'coeff-sme-reuse-hint': 1,
        'coeff-sme-adaptive-k': 0, 'coeff-line-cache-cells': 0,
        'coeff-sme-packed-input': int(not args.soa), 'coeff-line-spm-bytes': args.spm,
        'coeff-sme-ubar-spill': 1, 'coeff-record-policy': 'cold-summary',
        'coeff-preprocess-trace-enable': int(args.trace), 'coeff-preprocess-trace-cells': args.cells,
        'coeff-timing-profile': args.profile,
    }
    if args.packed_spill:
        overrides['coeff-sme-packed-spill'] = 1
        overrides['coeff-sme-spill-write-cap'] = args.write_cap
    if args.dma_outstanding is not None:
        overrides['coeff-spm-outstanding'] = args.dma_outstanding
    # Apply the named timing profile after the historical explicit latencies.
    cmd.extend(arg for arg in PROFILE.read_text().splitlines()
               if arg.partition('=')[0].removeprefix('--') not in overrides)
    cmd.extend(f'--{key}={value}' for key, value in overrides.items())
    manifest = dict(command=cmd, simulator_sha256=sha256(args.sim),
                    guest_sha256=sha256(overrides['binary']))
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2)+'\n')
    started = monotonic()
    print(f'Running {args.name}', flush=True)
    with (out / 'driver.log').open('wb') as log:
        subprocess.run(cmd, cwd=ROOT, env=dict(os.environ, GEM5_CFD_RESULTS_DIR=str(out)),
                       stdout=log, stderr=subprocess.STDOUT, check=True)
    config = json.loads((out / 'resolved_experiment.json').read_text())
    acceptance = verify(out, config, args.packed_spill)
    acceptance['wall_seconds'] = monotonic()-started
    (out / 'acceptance.json').write_text(json.dumps(acceptance, indent=2)+'\n')
    print(f'Passed {args.name} in {acceptance["wall_seconds"]:.2f} seconds', flush=True)


if __name__ == '__main__':
    main()

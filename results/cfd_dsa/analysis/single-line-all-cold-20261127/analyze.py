"""Audit per-round guest, accelerator, DMA-port and DDR measurements."""
from collections import Counter, defaultdict
import itertools
import json
import os
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
CASES = Path(os.environ.get('CFD_ALL_COLD_OUT', HERE.parents[1] / 'campaigns' / HERE.name))

def counters(directory):
    blocks = (directory / 'stats.txt').read_text().split('Begin Simulation Statistics')[1:]
    result = []
    for block in blocks:
        values = {m[1]: int(m[2]) for m in re.finditer(
            r'^(finalTick|simFreq|system\.dram_ctrls\d+\.dram\.bytes(?:Read|Written)::\S+)\s+(\d+)',
            block, re.M)}
        row = dict(tick=values['finalTick'])
        assert values['simFreq'] == 10**12
        for name in ('Read','Written'):
            keys = [f'system.dram_ctrls{i}.dram.bytes{name}' for i in range(4)]
            row[name] = sum(values[k+'::total'] for k in keys)
            row['dma'+name] = sum(values.get(k+'::cpu.local_spm.coeff_dma', 0) for k in keys)
        result.append(row)
    return result

def audit(directory):
    accepted = json.loads((directory / 'acceptance.json').read_text())
    manifest = json.loads((directory / 'manifest.json').read_text())
    resolved = json.loads((directory / 'resolved_experiment.json').read_text())
    assert resolved['guest_sha256'] == manifest['guest_sha256'] and manifest['returncode'] == 0
    n = accepted['cells']
    sweeps = accepted['sweeps']
    count = len(sweeps)
    assert count == 4 and not accepted['aborted']
    stats = counters(directory)
    assert len(stats) == 2*count + 2
    ticks = [(stats[2*i]['tick'], stats[2*i+1]['tick']) for i in range(count)]
    tags = (b'CFD_STUDY_ACCEL_ROI', b'CFD_SINGLE_LINE_NUMERIC', b'CFD_LOCAL_READY',
            b'CFD_LINE_FEEDBACK', b'CFD_DMA_PACKET', b'CFD_STUDY_ACCEL_CONDITION',
            b'CFD_STUDY_ACCEL_REFERENCE', b'CFD_FRONTIER_STATE')
    rows = defaultdict(list)
    points = defaultdict(list)
    traffic = [Counter() for _ in sweeps]
    passes = 0
    with (directory / 'simout.txt').open('rb') as stream:
        for line in stream:
            if line.startswith(b'LUSGS_'):
                assert not line.rstrip().endswith(b'_FAIL')
                passes += line.rstrip() == b'LUSGS_STEP2_STREAMING_PASS'
            tag, _, tail = line.partition(b' ')
            if tag not in tags or (tag == b'CFD_DMA_PACKET' and b'event=queue ' not in tail):
                continue
            r = dict(word.split('=',1) for word in tail.decode().split() if '=' in word)
            if tag == b'CFD_DMA_PACKET':
                tick = int(r['tick'])
                idx, = [i for i,(start,end) in enumerate(ticks) if start <= tick <= end]
                traffic[idx][r['op']] += int(r['bytes'])
            elif tag in (b'CFD_LOCAL_READY', b'CFD_LINE_FEEDBACK'):
                points[int(r['token']),tag].append((int(r['cell']), int(r.get('cycle',r.get('finish')))))
            else:
                rows[tag].append(r)
    assert passes == 1 and [x['valid'] for x in rows[b'CFD_STUDY_ACCEL_REFERENCE']] == ['1']
    assert len(set(accepted['result_hashes'])) == count
    frontier = {}
    for row in rows[b'CFD_FRONTIER_STATE']:
        frontier.setdefault(int(row['samples']), Counter())[row['state']] = int(row['cycles'])
    assert len(frontier) == count and all(sum(c.values()) == n for n,c in frontier.items())
    active_counts = list(frontier.values())
    output = []
    for i, sweep in enumerate(sweeps):
        roi = rows[b'CFD_STUDY_ACCEL_ROI'][i]
        numeric = rows[b'CFD_SINGLE_LINE_NUMERIC'][i]
        condition = rows[b'CFD_STUDY_ACCEL_CONDITION'][i]
        assert int(condition['round']) == int(roi['round']) == int(numeric['version']) == i+1
        assert int(condition['span_bytes']) == (16*1024**2 if condition['cache']=='evicted' else n*640)
        assert roi['coefficients'] == 'rebuild' and not sweep['cache_hit']
        assert not int(numeric['mismatches']) and not sweep['resources']['inv_built_cells']
        start,end = ticks[i]
        assert 0 <= int(roi['start'])*500-start <= 32*500
        assert 0 <= end-int(roi['finish'])*500 <= 32*500
        dram = {k:stats[2*i+1][k]-stats[2*i][k] for k in ('Read','Written','dmaRead','dmaWritten')}
        intervals = {}
        for tag,key,expected in ((b'CFD_LOCAL_READY','forward',n),(b'CFD_LINE_FEEDBACK','backward',n-1)):
            pts = sorted(points[sweep['token'],tag])
            assert [c for c,_ in pts] == list(range(expected))
            delta = Counter(abs(y-x) for (_,x),(_,y) in itertools.pairwise(pts))
            intervals[key] = dict(sorted(delta.items()))
        out = dict(version=i+1, cells=n, mode=condition['cache'], ctrl=sweep['cycles'],
                   guest=int(roi['cycles']), ctrl_cpp=sweep['cycles']/n, guest_cpp=int(roi['cycles'])/n,
                   dram=dram, dram_gbs=1000*(dram['Read']+dram['Written'])/(end-start),
                   dma_port_bytes=traffic[i], ddr_window_ticks=end-start,
                   phases=sweep['phase_cycles'], intervals=intervals,
                   frontier=dict(active_counts[i] - (active_counts[i-1] if i else Counter())),
                   lane_ops=sweep['stats_2d']['pe_active_sum'], divisions=sweep['phases']['lu']['div'],
                   y_reload=sweep['storage']['read_completed'], max_abs=float(numeric['max_abs']),
                   residual=float(numeric['residual_max']), digest=numeric['output_digest'])
        output.append(out)
    return output

if __name__ == '__main__':
    summary={p.name:audit(p) for p in sorted(CASES.iterdir())}
    assert set(summary)=={'evicted-65','evicted-4096','prepared-4096'}
    for cold,prepared in zip(summary['evicted-4096'], summary['prepared-4096']):
        assert cold['digest'] == prepared['digest']
    (HERE/'summary.json').write_text(json.dumps(summary,indent=2)+'\n')

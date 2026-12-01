"""Run Step 4 all-cold frontier ablation and segmented Ubar spill experiments."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from time import monotonic

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BASE_MANIFEST = (
    ROOT / 'results/cfd_dsa/campaigns/sme-za-v36-verified-20261124/'
    'factorial4096/v36-t1-hw8-fbr1-p0_1-p1_1/manifest.json'
)
GEM5_BIN = ROOT / 'build/ARM/gem5.opt'
GUEST_BIN = ROOT / 'results/cfd_dsa/analysis/single-line-all-cold-20261127/test_cfd_lusgs_patha_step2_arm'
INPUT_65 = ROOT / 'results/cfd_dsa/analysis/single-line-all-cold-20261127/inputs-65/v1.cfd5'
INPUT_4096 = ROOT / 'results/cfd_dsa/analysis/single-line-all-cold-20261127/inputs-4096/v1.cfd5'
INPUT_12288 = HERE / 'inputs/v1-12288.cfd5'
CAMPAIGNS = Path(os.environ.get('CFD_STEP4_OUT', ROOT / 'results/cfd_dsa/campaigns' / HERE.name)).resolve()

CASES = {
    # Small tiles let the tight budget exercise both sides of the spill boundary.
    's0-spill65': dict(cells=65, input_path=INPUT_65, cache='evicted',
                       spm_bytes=544000, tile_cells=4, contexts=8,
                       cold_frontier=1, ubar_spill=1),
    # Four sweeps make the cache eligible by default; K=1 should override it.
    's3-k1-nocache65': dict(cells=65, input_path=INPUT_65, cache='evicted',
                            spm_bytes=3407872, contexts=8, cold_frontier=0,
                            ubar_spill=0, cache_cells=65,
                            next_inputs=[INPUT_65.with_name(f'v{i}.cfd5') for i in (2, 3, 4)]),
    # Point 2 ablation on 4096 cells (evicted, direct, K=1, T1 hw8+fbr1 P0+P1)
    'a1-k1-nocache': dict(cells=4096, input_path=INPUT_4096, cache='evicted',
                          spm_bytes=3407872, contexts=8, cold_frontier=0, ubar_spill=0),
    'a2-frontier': dict(cells=4096, input_path=INPUT_4096, cache='evicted',
                        spm_bytes=3407872, contexts=8, cold_frontier=1, ubar_spill=0),
    'a3-ctx12': dict(cells=4096, input_path=INPUT_4096, cache='evicted',
                     spm_bytes=3407872, contexts=12, cold_frontier=1, ubar_spill=0),
    'a4-ctx16': dict(cells=4096, input_path=INPUT_4096, cache='evicted',
                     spm_bytes=3407872, contexts=16, cold_frontier=1, ubar_spill=0),
    'a5-ctx12-w4': dict(cells=4096, input_path=INPUT_4096, cache='evicted',
                        spm_bytes=3407872, contexts=12, cold_frontier=1, ubar_spill=0,
                        write_ports=4),
    'a6-ctx12-div2': dict(cells=4096, input_path=INPUT_4096, cache='evicted',
                          spm_bytes=3407872, contexts=12, cold_frontier=1, ubar_spill=0,
                          div_ii=2),
    'a7-ctx16-w4-div2': dict(cells=4096, input_path=INPUT_4096, cache='evicted',
                             spm_bytes=3407872, contexts=16, cold_frontier=1, ubar_spill=0,
                             write_ports=4, div_ii=2),
    # Point 1 segmented Ubar spill experiments
    's1-spill4096-tight': dict(cells=4096, input_path=INPUT_4096, cache='evicted',
                               spm_bytes=1310720, contexts=12, cold_frontier=1, ubar_spill=1),
    's2-spill12288-325m': dict(cells=12288, input_path=INPUT_12288, cache='evicted',
                               spm_bytes=3407872, contexts=12, cold_frontier=1, ubar_spill=1),
}


def ensure_12288_input():
    if INPUT_12288.is_file():
        return
    INPUT_12288.parent.mkdir(parents=True, exist_ok=True)
    sys.path.insert(0, str(ROOT / 'projects/cfd_dsa/tools'))
    from prepare_single_line_study import stationary_records
    from single_line_dataset import write_dataset
    write_dataset(INPUT_12288, stationary_records(12288, 307))


def sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b''):
            digest.update(chunk)
    return digest.hexdigest()


def run_one(name, force=False):
    spec = CASES[name]
    if spec['cells'] == 12288:
        ensure_12288_input()
    CAMPAIGNS.mkdir(parents=True, exist_ok=True)
    if shutil.disk_usage(CAMPAIGNS).free < 10 * 1024**3:
        raise RuntimeError(f'Less than 10 GiB free for the Step 4 traces in {CAMPAIGNS}')
    out = CAMPAIGNS / name
    if force and out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True, exist_ok=False)

    base = json.loads(BASE_MANIFEST.read_text())
    cmd = list(base['command'])
    cmd[0] = str(GEM5_BIN)
    cmd[cmd.index('-d') + 1] = str(out)
    next_inputs = spec.get('next_inputs', [])
    overrides = {
        'binary': str(GUEST_BIN),
        'coeff-input-file': str(spec['input_path']),
        'bench-iters': 1 + len(next_inputs),
        'coeff-study-cache': spec['cache'],
        'coefficient-update-interval': 1,
        'coeff-sme-warm-base-mode': 'direct',
        'coeff-sme-adaptive-k': 0,
        'coeff-sme-reuse-hint': 1,
        'lusgs-cells': spec['cells'],
        'coeff-preprocess-trace-cells': spec['cells'],
        'coeff-line-cache-cells': spec.get('cache_cells', 0),
        'coeff-line-spm-bytes': spec['spm_bytes'],
        'coeff-sme-contexts': spec['contexts'],
        'coeff-sme-cold-frontier-opt': spec['cold_frontier'],
        'coeff-sme-ubar-spill': spec['ubar_spill'],
    }
    if 'write_ports' in spec:
        overrides['coeff-sme-write-ports'] = spec['write_ports']
    if 'div_ii' in spec:
        overrides['coeff-cluster-div-ii'] = spec['div_ii']
    if 'tile_cells' in spec:
        overrides['coeff-line-tile-cells'] = spec['tile_cells']
    if spec['cells'] > 4096:
        overrides['dram-size'] = '256MiB'

    cmd = [arg for arg in cmd if arg.partition('=')[0].removeprefix('--') not in overrides]
    cmd += [f'--{k}={v}' for k, v in overrides.items()]
    cmd += [f'--coeff-next-input-file={path}' for path in next_inputs]

    input_files = {}
    for path in [spec['input_path'], *next_inputs]:
        input_files[str(path)] = sha256(path)
        if (sidecar := path.with_suffix('.json')).is_file():
            input_files[str(sidecar)] = sha256(sidecar)
    manifest = dict(
        name=name,
        spec=spec,
        command=cmd,
        cwd=str(ROOT),
        gem5_sha256=sha256(GEM5_BIN),
        guest_sha256=sha256(GUEST_BIN),
        input_files=input_files,
    )
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2, default=str) + '\n')
    print(f'[RUN] {name}', flush=True)
    t0 = monotonic()
    with (out / 'driver.log').open('w') as log:
        proc = subprocess.run(cmd, cwd=ROOT, env=dict(os.environ, GEM5_CFD_RESULTS_DIR=str(out)),
                              stdout=log, stderr=subprocess.STDOUT)
    manifest.update(returncode=proc.returncode, wall_seconds=round(monotonic() - t0, 3))
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2, default=str) + '\n')
    proc.check_returncode()

    with (out / 'simout.txt').open('rb') as log:
        markers = [line.strip() for line in log if line.startswith(b'LUSGS_')]
    if (b'LUSGS_STEP2_STREAMING_PASS' not in markers or
            any(m.endswith(b'_FAIL') for m in markers) or
            not (out / 'stats.txt').stat().st_size):
        raise ValueError(f'{name}: missing successful guest or statistics')

    with (out / 'acceptance.tmp').open('w') as sink:
        subprocess.run(
            [sys.executable, '-B', str(ROOT / 'projects/cfd_dsa/tools/check_sme_za.py'), str(out)],
            cwd=ROOT, stdout=sink, check=True,
        )
    (out / 'acceptance.tmp').replace(out / 'acceptance.json')
    print(f'[PASS] {name} ({manifest["wall_seconds"]}s)', flush=True)


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('cases', nargs='+')
    ap.add_argument('--force', action='store_true')
    args = ap.parse_args()
    for c in args.cases:
        run_one(c, force=args.force)

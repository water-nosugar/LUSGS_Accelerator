"""Replay V36 T1 with a checked, in-process sequence of cold coefficient versions."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from time import monotonic

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BASE = ROOT / 'results/cfd_dsa/campaigns/sme-za-v36-verified-20261124/factorial4096/v36-t1-hw8-fbr1-p0_1-p1_1/manifest.json'
p = argparse.ArgumentParser()
p.add_argument('cells', type=int)
p.add_argument('cache', choices=('evicted', 'prepared'))
args = p.parse_args()
out_root = Path(os.environ.get('CFD_ALL_COLD_OUT', HERE.parents[1] / 'campaigns' / HERE.name))
out = out_root.resolve() / f'{args.cache}-{args.cells}'
out.mkdir(parents=True, exist_ok=False)
inputs = json.loads((HERE / f'inputs-{args.cells}/inputs.json').read_text())
cmd = json.loads(BASE.read_text())['command']
cmd[cmd.index('-d') + 1] = str(out)
overrides = {'binary': HERE / 'test_cfd_lusgs_patha_step2_arm', 'coeff-input-file': inputs[0]['path'],
             'bench-iters': len(inputs), 'coeff-study-cache': args.cache,
             'coefficient-update-interval': 1, 'coeff-sme-warm-base-mode': 'direct',
             'coeff-sme-adaptive-k': 0, 'coeff-sme-reuse-hint': 1,
             'lusgs-cells': args.cells, 'coeff-preprocess-trace-cells': args.cells,
             'coeff-line-cache-cells': args.cells}
cmd = [arg for arg in cmd if arg.partition('=')[0].removeprefix('--') not in overrides]
cmd += [f'--{k}={v}' for k,v in overrides.items()]
cmd += ['--coeff-next-input-file=' + snap['path'] for snap in inputs[1:]]
manifest = dict(command=cmd, cwd=str(ROOT), input_files={s['path']:s['sha256'] for s in inputs},
                gem5_sha256=json.loads(BASE.read_text())['gem5_sha256'],
                guest_sha256=hashlib.sha256((HERE / 'test_cfd_lusgs_patha_step2_arm').read_bytes()).hexdigest())
def save():
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
save()
t = monotonic()
with (out / 'driver.log').open('w') as log:
    proc = subprocess.run(cmd, cwd=ROOT, env=dict(os.environ, GEM5_CFD_RESULTS_DIR=str(out)),
                          stdout=log, stderr=subprocess.STDOUT)
manifest.update(returncode=proc.returncode, wall_seconds=round(monotonic()-t,3))
save()
proc.check_returncode()
with (out / 'simout.txt').open('rb') as log:
    markers = [line.strip() for line in log if line.startswith(b'LUSGS_')]
if (b'LUSGS_STEP2_STREAMING_PASS' not in markers or any(m.endswith(b'_FAIL') for m in markers)
        or not (out / 'stats.txt').stat().st_size):
    raise ValueError('missing successful guest or statistics')
with (out / 'acceptance.tmp').open('w') as sink:
    subprocess.run([sys.executable, '-B', str(ROOT / 'projects/cfd_dsa/tools/check_sme_za.py'), str(out)],
                   cwd=ROOT, stdout=sink, check=True)
(out / 'acceptance.tmp').replace(out / 'acceptance.json')

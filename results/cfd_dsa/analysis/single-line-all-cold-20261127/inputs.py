"""Create four snapshots of the same line topology, using the study's existing generator."""
import hashlib
import json
from pathlib import Path
import struct
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / 'projects/cfd_dsa/tools'))
from prepare_single_line_study import stationary_records
from single_line_dataset import read_dataset, write_dataset, sha256

def prepare(n):
    out = HERE / f'inputs-{n}'
    out.mkdir(exist_ok=True)
    report = []
    for version, seed in enumerate((307, 211, 308, 212), 1):
        path = out / f'v{version}.cfd5'
        raw = stationary_records(n, seed)
        write_dataset(path, raw)
        records = read_dataset(path)
        hashes = [hashlib.sha256() for _ in range(4)]
        for record in records:
            for h, field in zip(hashes, (record[:25], record[25:50], record[50:75], record[75:80])):
                h.update(struct.pack(f'<{len(field)}d', *field))
        report.append(dict(version=version, seed=seed, path=str(path), sha256=sha256(path),
                           fields=dict(zip('DLUR', (h.hexdigest() for h in hashes)))))
    for key in 'DLUR':
        assert len({r['fields'][key] for r in report}) == len(report)
    (out / 'inputs.json').write_text(json.dumps(report, indent=2) + '\n')
if __name__ == '__main__':
    for n in (65, 4096):
        prepare(n)

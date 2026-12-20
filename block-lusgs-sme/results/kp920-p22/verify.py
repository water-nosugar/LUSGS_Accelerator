"""Verify Phase 22 logs and generate process-level comparisons."""
from analyze import fields, load, summary, root, med
import argparse
import csv
import json
import random
import tarfile
from pathlib import Path
from tempfile import TemporaryDirectory
from collections import defaultdict

GRIDS = ('112777', '4338')
CONTROL = 'frozen'
BEST = 'b2-d1a-d2b'
SHORT = 'b2-d2b'
LOCK = root.parents[1] / 'baselines' / 'phase22-k3-v1' / 'native.sha256'
EXPECTED = {v:h for h,v in (line.split() for line in LOCK.read_text().splitlines())}
metrics = 'total prepare solve inv transform cold avg11 p95 below30_pct oracle_max invol'.split()


def archive(stage):
    with tarfile.open(root / 'native' / (stage + '.tar.gz')) as t:
        files = {m.name.split('/')[-1]: t.extractfile(m).read().decode().splitlines()
                 for m in t if m.isfile()}
    assert files['order'][-1] == 'DONE'
    if stage != 'combo':
        assert not files['error'], files['error']
    else:
        assert all('e0.log' in l or 'TEST_FAIL e1' in l or l.startswith('FAIL src/test_bsr_k3_pool')
                   for l in files['error'])
    caps = json.loads(''.join(files['caps.json']))
    assert caps['sve_bits'] == caps['sme_svl_bits'] == 512
    assert caps['has_sme_f64f64'] and caps['has_sme_fa64']
    hashes = {v:h for h,v in (l.split() for l in files['hashes'])}
    inputs={x for x in EXPECTED if x.startswith('data/')}
    for key,h in EXPECTED.items():
        if key.startswith('data/') or key=='probe':
            assert hashes[key]==h, (stage,key)
    if stage in ('f1','f2'):
        assert hashes=={k:EXPECTED[k] for k in ('frozen','ctrl',SHORT,BEST,'probe',*inputs)}, stage
    if stage=='drop':
        assert hashes=={k:v for k,v in EXPECTED.items() if k!='frozen'}, stage
    if stage in ('drop','f1','f2'):
        rounds = 4 if stage=='drop' else 8
        entries = [line.split() for line in files['order'][:-1]]
        assert [(n,r) for n,r,*_ in entries]==[(n,str(r)) for n in GRIDS[::-1] for r in range(rounds+1)]
        tested = {name for name in hashes if '/' not in name and name!='probe'}
        assert all(sorted(vs)==sorted(tested) for _,_,*vs in entries)
    for n, r, *vs in map(str.split, files['order'][:-1]):
        assert n in GRIDS
        for v in vs:
            if stage == 'combo' and v == 'e0':
                continue
            logs = files[f'{n}-{r}-{v}.log']
            meta = next(fields(l) for l in logs if l.startswith('P11_META '))
            assert meta['cells']==n and meta['mode']=='sym-fixed'
            assert meta['steps']=='11' and meta['mutate']=='1' and meta['evict_mb']=='0'
            if stage in ('f1','f2','drop'):
                assert 'P12_SCHEDULE 16r1 973169219' in logs and 'P17_POLICY 10066 21' in logs
                assert not any(l.startswith('P22_PMU') for l in logs)
            diag = v in ('hotm','hotv','e0r')
            if not diag:
                assert 'MIXED_K3_POOL_PASS' in files[f'test-{v}.log']
                assert 'P11_BENCH_PASS' in logs
                assert float(next(fields(l)['max_oracle_x'] for l in logs if l.startswith('P11_VERIFY'))) < 1e-5
            else:
                assert 'P22_DIAGNOSTIC_ONLY' in logs
            steps = [fields(l) for l in logs if l.startswith('P11_STEP')]
            assert len(steps) == 11
            for j,x in enumerate(steps):
                assert int(x['step']) == j and int(x['sym_reused']) == (j>0)
                assert int(x['retries']) == 0
                assert int(x['fallback']) == (23 if n=='112777' else 0)
                assert abs(float(x['total_s'])-float(x['prepare_s'])-float(x['solve_s'])) < 2e-9
    return files,hashes


def stats(a,b):
    diff = [a[k][0]-b[k][0] for k in a]
    rng = random.Random(22)
    boot = sorted(med(rng.choices(diff,k=len(diff))) for _ in range(20000))
    return dict(ms=med(diff),ci=[boot[500],boot[19499]],wins=sum(x>0 for x in diff))


def audit():
    files,_ = archive('audit')
    checks,_ = archive('checks')
    more,_ = archive('more')
    digests,pmu = {},{}
    for n in GRIDS:
        ref = [l for l in checks[f'{n}-0-ctrl-hash.log'] if l.startswith('P22_HASH')]
        assert len(ref)==3
        digests[n] = {}
        for dataset in [files,checks,more]:
            for name,lines in dataset.items():
                if not name.startswith(n+'-') or not name.endswith('-hash.log'):
                    continue
                v=name.split('-',2)[2][:-9]
                h=[l for l in lines if l.startswith('P22_HASH')]
                hit=next(fields(l) for l in lines if l.startswith('P22_ORIGINAL'))
                if not v.startswith('e'):
                    assert ref==h and hit['cold_equal']=='1',name
                assert float(hit['error']) < 1e-5
                digests[n][v]=dict(equal=h==ref,**hit)
        pmu[n]={}
        for group in (1,2):
            counter=defaultdict(lambda:defaultdict(list))
            for l in files[f'{n}-0-pmu{group}.log']:
                if not l.startswith('P22_PMU'):continue
                x=fields(l)
                assert x['enabled']==x['running']
                for key,val in x.items():
                    if key!='stage':
                        counter[x['stage']][key].append(int(val))
            assert len(counter)==11
            pmu[n][group]={label:{k:med(v[1:]) for k,v in data.items()} for label,data in counter.items()}
    return dict(digests=digests,pmu=pmu)


def generate(dest):
    out=audit()
    merged=defaultdict(dict)
    hashes={}
    with (dest/'results.csv').open('w', newline='') as f:
        table=csv.writer(f)
        table.writerow(['stage','cells','variant','runs','diagnostic']+metrics)
        for stage in ('solve','tiles','prep','combo','late','dir','drop','f1','f2'):
            _,sig=archive(stage)
            hashes[stage]=sig
            data=load(stage)
            for (n,v),d in sorted(data.items()):
                assert len(d)==(8 if stage.startswith('f') else 4)
                diag=v in ('hotm','hotv','e0r')
                vals=summary(d)
                if diag: vals[9]=''
                table.writerow([stage,n,v,len(d),int(diag)]+vals)
                if stage.startswith('f'):
                    merged[n,v].update({(stage,k):t for k,t in d.items()})
    assert hashes['f1']==hashes['f2']
    for k in ['ctrl',SHORT,BEST]:
        assert hashes['drop'][k]==hashes['f1'][k]
    for k in ['ctrl',BEST,'b2-d1a']:
        assert hashes['drop'][k]==hashes['dir'][k]
    assert hashes['f1']['frozen']==hashes['f1']['ctrl']
    out['hashes']=hashes
    out['final']={}
    for n in GRIDS:
        result={}
        for v in (CONTROL,'ctrl',SHORT,BEST):
            d=merged[n,v]
            assert len(d)==16
            result[v]=dict(zip(metrics,summary(d)))
            result[v]['paired_vs_best']=stats(d,merged[n,BEST])
        out['final'][n]=result
        print(f"{n}: {result[CONTROL]['total']:.3f} -> {result[BEST]['total']:.3f} ms")
    (dest/'summary.json').write_text(json.dumps(out,indent=2)+'\n')
    # Compact, machine-readable tables for reports. Timings in milliseconds.
    for filename,source,reference in (
        ('baseline.csv',merged,CONTROL), ('ablation.csv',load('drop'),BEST)
    ):
        with (dest/filename).open('w',newline='') as f:
            writer=csv.writer(f,lineterminator='\n')
            writer.writerow(['cells','variant','pairs','prepare_ms','solve_ms','total_ms',
                             'cold_ms','avg11_ms','p95_ms','reference','delta_ms','speedup'])
            for n in GRIDS:
                ref=summary(source[n,reference])[0]
                for v in sorted(v for grid,v in source if grid==n):
                    data=source[n,v]
                    vals=summary(data)
                    writer.writerow([n,v,len(data),*(f'{vals[i]:.6f}' for i in (1,2,0,5,6,7)),
                                     reference,f'{vals[0]-ref:.6f}',f'{ref/vals[0]:.6f}'])


def main():
    if not __debug__:
        raise SystemExit("Verification requires Python assertions. Disable -O.")
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,help='write recalculated tables to a new directory')
    args=parser.parse_args()
    if args.output:
        args.output.mkdir(parents=True,exist_ok=False)
        generate(args.output)
    else:
        with TemporaryDirectory() as temp:
            generate(Path(temp))
            for path in Path(temp).iterdir():
                if path.read_bytes() != (root/path.name).read_bytes():
                    raise SystemExit(f'Frozen table differs from native logs: {path.name}')
    print('PHASE22_VERIFIED')


if __name__=='__main__':
    main()

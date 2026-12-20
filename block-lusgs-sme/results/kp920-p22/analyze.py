"""Recompute process-level measurements, keeping interruptions and slow steps."""
from pathlib import Path
from statistics import median as med, mean
import collections
import math
import sys
import tarfile

root = Path(__file__).resolve().parent


def fields(line):
    return dict(v.split('=',1) for v in line.split() if '=' in v)


def load(name):
    rows = collections.defaultdict(dict)
    with tarfile.open(root/'native'/(name+'.tar.gz')) as tar:
        for f in tar:
            file = Path(f.name).name
            if not f.isfile() or not file.startswith(('4338-', '112777-')):
                continue
            n,r,v = file[:-4].split('-',2)
            if name=='combo' and v in ('e0','e1'):
                continue  # Invalid initial late-R build. Repeated as late/e0r and late/e1r.
            lines = tar.extractfile(f).read().decode().splitlines()
            diag = v in ('hotm','hotv','e0','e0r')
            step = [fields(l) for l in lines if l.startswith('P11_STEP')]
            assert len(step)==11 and ('P22_DIAGNOSTIC_ONLY' if diag else 'P11_BENCH_PASS') in lines
            assert all(int(t['sym_reused'])==(j>0) and t['retries']=='0' for j,t in enumerate(step))
            err = 0 if diag else float(next(fields(l)['max_oracle_x'] for l in lines if l.startswith('P11_VERIFY')))
            assert err<1e-5
            if int(r)==0:
                continue

            def ms(k):
                return [float(s[k])*(1000 if k.endswith('_s') else 1e-6) for s in step]

            t = ms('total_s')
            stages = [med(ms(k)[1:]) for k in ('prepare_s','solve_s','inv_ns','xfm_ns')]
            rows[n,v][int(r)] = [med(t[1:]),*stages,t[0],mean(t),t[1:],err,
                                 sum(int(x['invol']) for x in step[1:])]
    return rows


def summary(d):
    warm = sorted(x for t in d.values() for x in t[7])
    return [*(med(t[j] for t in d.values()) for j in range(7)),
            warm[math.ceil(.95*len(warm))-1],100*sum(x<30 for x in warm)/len(warm),
            max(t[8] for t in d.values()),sum(t[9] for t in d.values())]


if __name__=='__main__':
    for a in sys.argv[1:]:
        data=load(a)
        print(a,'n name R total prep solve inv xfm cold mean11 p95 <30% err invol')
        for (n,v),d in sorted(data.items()):
            x=summary(d)
            print(n,v,len(d),*(f'{y:.3f}' for y in x[:9]),f'{x[9]:.2g}',x[10])

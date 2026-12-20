"""Offline sensitivity screen only. Reads frozen BSR, no CFD or simulator."""
import os
os.environ['OPENBLAS_NUM_THREADS'] = '1'
os.environ['MKL_NUM_THREADS'] = '1'
import hashlib
import json
from pathlib import Path
from statistics import median
import struct
from itertools import groupby
import tarfile
import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
WORK = ROOT.parent / 'work'
REF = json.loads((ROOT/'results/kp920-p21/summary.json').read_text())['hashes']


def read(n):
    if n == 4338:
        path = WORK/'fastsolver-bsr-first-opt/solverfilename11-step10-4338.cfd5bsr'
        raw = WORK/'fastsolver-bsr-retest/4338.raw.bsr'
    else:
        path = WORK/'fastsolver-bsr-step1/solverfilename11-step10.cfd5bsr'
        raw = WORK/'fastsolver-bsr-step1/solverfilename11-step10.raw.bsr'
    for p, suffix in ((path,'cfd5bsr'), (raw,'raw.bsr')):
        with p.open('rb') as f:
            assert hashlib.sha256(f.read()).hexdigest() == REF[f'data/{n}.{suffix}']
    with path.open('rb') as f:
        size, levels, nl, nu = struct.unpack_from('<4Q', f.read(96), 24)
        assert size == n and nl == nu
        bounds, perm = (np.fromfile(f,'<u4',count).astype(int) for count in (levels+1,n))
        f.seek(-8*15*n,2)
        rhs = np.fromfile(f,'<f8',n*5).reshape(n,5)
    with raw.open('rb') as f:
        f.seek(40)
        ptr, col = (np.fromfile(f,'<u4',count).astype(int) for count in (n+1,n+nl+nu))
        blocks = np.memmap(raw,dtype='<f8',mode='r',offset=f.tell(),shape=(len(col),5,5))
    physical = np.repeat(np.arange(n),np.diff(ptr))
    assert np.array_equal(physical==col,np.arange(len(col))==ptr[physical])
    logical = np.argsort(perm)
    lev = np.repeat(np.arange(levels),np.diff(bounds))
    side_data = []
    for upper in (False,True):
        ids = np.flatnonzero(physical<col if upper else physical>col)
        ids = ids[np.argsort(logical[physical[ids]],kind='stable')]
        rows,neighbors = logical[physical[ids]],logical[col[ids]]
        assert np.all(lev[rows]<lev[neighbors] if upper else lev[rows]>lev[neighbors])
        side_data.append((ids, rows, neighbors, np.searchsorted(rows,bounds)))
    return bounds,ptr[perm],blocks,rhs,side_data


def coverage(bounds,n,sides):
    degrees=[np.bincount(row,minlength=n) for _,row,_,_ in sides]
    out={}
    for side,deg in zip(('L','U'),degrees):
        pairs=groups=slices=deg3=0
        for start,end in zip(bounds,bounds[1:]):
            order=sorted(range(start,end),key=lambda i:tuple(min(15,d[i]) for d in degrees))
            values=[max(deg[order[i:i+4]]) for i in range(0,len(order)-3,4)]
            slices+=len(values)
            groups+=sum(values)
            deg3+=values.count(3)
            for key,run in groupby(values):
                if key==3:
                    pairs+=len(list(run))//2
        out[side]=dict(slices=slices,groups=int(groups),deg3=deg3,pairs=pairs,
                       covered_percent=600*pairs/groups)
    return out


def test(n):
    bounds,diag,raw,rhs,sides=read(n)
    samples=[]
    for delta,scale,shift in [(0,1,0),(1e-4,1.0013,1e-6),(-1e-4,.9987,-1e-6)]:
        weight=1+delta*(np.arange(len(raw))%15-7)
        D=raw[diag]*weight[diag,None,None]
        R=np.linalg.inv(D)
        b=rhs*scale+shift
        g=np.einsum('ijk,ik->ij',R,b)
        A=[raw[ids]*weight[ids,None,None] for ids,*_ in sides]
        T=[R[rows]@a for a,(_,rows,_,_) in zip(A,sides)]

        def solve(coeff, kind, dtype=np.float32):
            # Same K=3 recurrence as P18. Reference uses solve(D,...) directly.
            v=np.zeros((n,5),dtype=dtype)
            term=np.zeros_like(v)
            inv=R.astype(dtype)
            gv=g.astype(dtype)
            for sweep in range(6):
                up=sweep%2
                _,rows,neighbors,pos=sides[up]
                sequence=range(len(bounds)-1)
                for lev in (reversed(sequence) if up else sequence):
                    start,stop=bounds[lev:lev+2]
                    sl=slice(pos[lev],pos[lev+1])
                    z=np.zeros((stop-start,5),dtype=dtype)
                    mv=np.einsum('ijk,ik->ij',coeff[up][sl],v[neighbors[sl]])
                    np.add.at(z,rows[sl]-start,-mv)
                    if kind=='ref':
                        if not up:
                            z+=b[start:stop]
                        z=np.linalg.solve(D[start:stop],z[...,None])[...,0]
                    else:
                        if kind=='late':
                            z=np.einsum('ijk,ik->ij',inv[start:stop],z)
                        if not up:
                            z+=gv[start:stop]
                    v[start:stop]=z+term[start:stop]
                    term[start:stop]=z
            return v.astype(float)
        gold=solve(A,'ref',np.float64)
        def error(mats,kind='pre'):
            x=solve(mats,kind)
            return float(np.linalg.norm(x-gold)/np.linalg.norm(gold))
        fp32=[t.astype('f') for t in T]
        row=dict(delta=delta,pre32=error(fp32),late32=error([t.astype('f') for t in A],'late'),
                half_storage=error([t.astype('e').astype('f') for t in T]),
                half_inverse_input=error([(R[rows].astype('e').astype('f')@a.astype('f'))
                                          for a,(_,rows,_,_) in zip(A,sides)])
                if np.max(np.abs(R))<65504 else None)
        samples.append(row)
    return dict(pairing=coverage(bounds,n,sides),offline_relative_l2=samples)


def timing(n):
    with tarfile.open(ROOT/'results/kp920-p21/native/verify.tar.gz') as f:
        runs=[]
        for i in range(1,9):
            lines=f.extractfile(f'verify/{n}-{i}.log').read().decode().splitlines()
            assert lines[-1]=='P11_BENCH_PASS'
            steps=[dict(w.split('=') for w in l.split()[1:]) for l in lines if l.startswith('P11_STEP ')]
            assert len(steps)==11 and all(s['retries']=='0' for s in steps)
            runs.append(steps[1:])
    return {k.rsplit('_',1)[0]+'_ms':median(median(float(s[k]) for s in r) for r in runs)*(1e3 if k.endswith('_s') else 1e-6)
            for k in ['inv_ns','idx_ns','xfm_ns','prepare_s','solve_s','total_s']}


if __name__=='__main__':
    out={}
    for n in [4338,112777]:
        out[n]={'measured_ms':timing(n),**test(n)}
        print(n,out[n],flush=True)
    (HERE/'screen.json').write_text(json.dumps(out,indent=2,allow_nan=False)+'\n')

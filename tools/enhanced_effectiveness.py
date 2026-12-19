"""Fresh-target Enhanced Damage research. Run with Python, numpy, pefile and g++."""
import argparse
import csv
import ctypes as ct
import hashlib
import json
import re
import shutil
import subprocess
from functools import lru_cache
from pathlib import Path
import numpy as np
import range_effectiveness as base

ROOT = base.ROOT
STOCK = ROOT / 'docs/research/stock'
OUT = ROOT / 'build/weapon-balance-v2'
ANGLES = (0, 30, 45)
METRICS = ('loss','immediate','burnout','cookoff','abandoned','fire','extinguished',
           'damaged_alive','unaffected','full','marginal','stopped','stock_kill','delta_pp')


def ints(values):
    return (ct.c_int*len(values))(*values)


def prepare():
    global dll, samples, db
    db = base.load(base.GAME)
    meta = json.loads((STOCK/'model.json').read_text())
    if meta['exe_sha256'] != db[-1] or meta['enhanced'] != db[-2] or meta.get('damage_model') != 'stock':
        raise ValueError('Stock research and current game tables differ')
    OUT.mkdir(parents=True,exist_ok=True)
    path = OUT/'enhanced_odds.dll'
    subprocess.run(['g++','-std=c++17','-O3','-shared','-static',str(ROOT/'tools/enhanced_odds.cpp'),
                    '-o',str(path)],check=True)
    dll = ct.CDLL(str(path))
    for name in ('powers','countHits','replay'):
        getattr(dll,name).restype = None
    samples = dll.init()


def loaded(u):
    return int(any(a>=0 and n>0 and (db[2][a][3]>=90 or db[2][a][5]>=90 or db[2][a][6]>=50)
                   for a,n in zip(u[3:9],u[9:15])))


def eligible(u,w):
    return u[1]==1 and u[0] not in (24,25,26,88) and (w[3]>0 or w[5]>0)


def case(u,w,z,zone,blast,ce,ke,spent=0,experience=1,strikes=0,bits=0,live=15,armed=None):
    a,b = base.gates(w,z)
    return (blast,ce,ke,a*(4-spent)//4,b*(4-spent)//4,zone,u[27],u[28],z[6],
            loaded(u) if armed is None else armed,int(27<=u[0]<=30),w[0],
            base.zone_row(db[3],u,0)[0],z[0],experience,strikes,bits,live)


@lru_cache(None)
def odds(params):
    n = ints([0]*10)
    dll.countHits(ints(params),n)
    stopped,marginal,full,instant,fire,out,escape,burn,cook,damage = n
    lost = instant+escape+burn+cook
    assert stopped+marginal+full==samples and fire==out+escape+burn+cook
    assert lost<=full and lost+damage<=samples
    return tuple(round(x*100/samples,5) for x in
                 (lost,instant,burn,cook,escape,fire,out,damage,samples-lost-damage,full,marginal,stopped))


@lru_cache(None)
def segments(uid,wid,zone,angle):
    u,w = db[1][uid],db[2][wid]
    z=base.zone_row(db[3],u,zone)
    powers=ints([0]*6001)
    dll.powers(ints(w),ints(z),zone,angle,powers)
    blasts=[base.scores(w,z,0,off)[0] for off in (640,256,1024)]
    cap=max(170,max(blasts)+1)
    ke=np.minimum(np.ctypeslib.as_array(powers),cap)
    starts=[100,*(101+np.flatnonzero(np.diff(ke[100:]))),6001]
    old=None
    groups=[]
    for start,end in zip(starts,starts[1:]):
        def at(blast):
            # At 170 the penetration and lethal thresholds have both reached their maximum.
            limit=max(170,blast+1)
            return odds(case(u,w,z,zone,blast,min(limit,powers[0]),min(limit,int(ke[start]))))
        result=(*at(blasts[0]),at(blasts[1])[0],at(blasts[2])[0])
        if result==old:
            groups[-1][1]=int(end)-1
        else:
            groups.append([int(start),int(end)-1,result])
        old=result
    return groups


def rows():
    with (STOCK/'intervals.csv').open(newline='',encoding='utf8') as f:
        for r in csv.DictReader(f):
            uid,wid=int(r['target_id']),int(r['ammo_id'])
            z=base.ZONES.index(r['zone'])
            lo,hi=int(r['from_m']),int(r['to_m'])
            stock=float(r['kill_pct'])
            live=eligible(db[1][uid],db[2][wid])
            common={k:v for k,v in r.items() if not k.endswith('_pct')}
            for a in ANGLES:
                if live:
                    groups=segments(uid,wid,z,0 if z==6 else a)
                else:
                    groups=[(lo,hi,(stock,stock,0,0,0,0,0,*(float(r[k+'_pct']) for k in
                        ('damaged_alive','unaffected','full','marginal','stopped','kill_1m_offset','kill_4m_offset'))))]
                for start,end,result in groups:
                    if start>hi or end<lo:
                        continue
                    vals=(*result[:12],stock,round(result[0]-stock,5))
                    yield dict(common,from_m=max(start,lo),to_m=min(end,hi),obliquity_deg=a,
                               resolution='enhanced' if live else 'stock',
                               **{k+('_pct' if k!='delta_pp' else ''):v for k,v in zip(METRICS,vals)},
                               loss_1m_offset_pct=result[-2],loss_4m_offset_pct=result[-1])


def generate():
    shutil.copyfile(STOCK/'roster.csv',OUT/'roster.csv')
    count=total=0
    coverage={}
    with (OUT/'intervals.csv').open('w',newline='',encoding='utf8') as a, (OUT/'range_grid.csv').open('w',newline='',encoding='utf8') as b:
        for row in rows():
            if not count:
                intervals=csv.DictWriter(a,fieldnames=list(row))
                grid=csv.DictWriter(b,fieldnames=['range_m',*(k for k in row if k not in ('from_m','to_m'))])
                intervals.writeheader()
                grid.writeheader()
            intervals.writerow(row)
            lo,hi=row.pop('from_m'),row.pop('to_m')
            key=tuple(row[k] for k in ('shooter_id','target_id','ammo_id','zone','obliquity_deg'))
            assert coverage.get(key,99)+1==lo
            coverage[key]=hi
            count+=1
            for d in range((lo+99)//100*100,hi+1,100):
                grid.writerow(dict(range_m=d,**row))
                total+=1
    assert set(coverage.values())=={6000} and total==121680*len(ANGLES)
    meta=dict(damage_model="enhanced_v2",experience=1,exe_sha256=db[-1],enhanced_ai=db[-2],angles=ANGLES,grid_rows=total,intervals=count,
              trials_per_case=samples,random_seed=20261218,cases=odds.cache_info().currsize,
              source_hashes={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in
                             (ROOT/'src/damage_model.h',ROOT/'src/vehicle_damage.cpp',ROOT/'tools/enhanced_odds.cpp')})
    (OUT/'model.json').write_text(json.dumps(meta,indent=2))
    print(meta)


def verify(folder):
    comparisons=[]
    for path in sorted(folder.glob('*.log')):
        log=path.read_text(encoding='cp1252',errors='replace')
        assert '[DAMAGE] Enhanced damage on' in log
        hits=[r for r in csv.DictReader(path.with_suffix('.csv').open(encoding='cp1252')) if r['event']=='hit']
        # Aspect is logged to three decimal places only when the direct round beats blast.
        chunks=log.split('[RANGE-INPUT] ')[1:]
        bits,crew={},{}
        for h,chunk in zip(hits,chunks,strict=True):
            p={k:int(v) for k,v in re.findall(r'(\w+)=(-?\d+)',chunk.splitlines()[0])}
            assert int(h['projectile'])==p['projectile'] and h['predicted']=='0'
            if p['flags']!=7:
                continue
            uid,wid,zone=p['unit'],p['ammo'],base.ZONES.index(h['zone'])
            unit,w=db[1][uid],db[2][wid]
            assert eligible(unit,w)
            z=base.zone_row(db[3],unit,zone)
            blast=base.scores(w,z,p['travel'],p['offset'])[0]
            scale=re.search(r'aspect=([\d.]+) zone=',chunk)
            angle=float(scale[1]) if scale else 1.
            near,far=w[3:5]
            t=max(0,(p['travel']-w[1])/(w[2]-w[1]))
            power=near-(near-far)*t if t<=1 else far/(1+(t-1)*(near-far)/far) if far else 0
            ce=int(.5+angle*100*w[5]/(z[1]+1))
            ke=int(.5+angle*100*power/(z[0]+1))
            tid=int(h['target_id'])
            c=case(unit,w,z,zone,blast,ce,ke,int(h['era_spent_before']),int(h['experience']),
                   int(h['prior_penetrations']),bits.get(tid,0),15 & ~crew.get(tid,0),int(h['heavy_ammo']))
            out=ints([0]*6)
            dll.replay(ints(c),ct.c_uint(p['rng']),tid,p['projectile'],int(h['suppression_wear']),out)
            score,effect,dead,fire,casualties,damage=out
            fields=('score','resolved_score','killed','fire','crew_mask','new_damage')
            observed=[int(h[k] or 0) for k in fields]
            expected=[score,effect,dead,fire,casualties & ~crew.get(tid,0),damage & ~bits.get(tid,0)]
            bits[tid]=bits.get(tid,0)|observed[-1]
            crew[tid]=crew.get(tid,0)|observed[-2]
            row=dict(log=path.name,projectile=p['projectile'],ammo=h['weapon'],target=h['target'],
                     travel_m=p['travel']/256,zone=h['zone'],match=int(expected==observed))
            for key,a,b in zip(fields,expected,observed):
                row['expected_'+key]=a
                row['observed_'+key]=b
            comparisons.append(row)
    base.save_rows(OUT/'live_checks.csv',comparisons)
    errors=[r for r in comparisons if not r['match']]
    print('Direct hits checked',len(comparisons),'mismatches',len(errors))
    if errors:
        raise ValueError(errors[:2])


def report():
    roster={int(r['id']):r['name'] for r in csv.DictReader((OUT/'roster.csv').open(encoding='utf8'))}
    weapons,index,data={},{},{}
    bands=['nominal','extended','too close','beyond']
    with (OUT/'intervals.csv').open(encoding='utf8',newline='') as f:
        for r in csv.DictReader(f):
            s,t,wid=(int(r[k]) for k in ('shooter_id','target_id','ammo_id'))
            weapons[wid]=r['ammo']
            result=tuple(round(float(r[k if k=='delta_pp' else k+'_pct']),3) for k in METRICS)
            rid=index.setdefault(result,len(index))
            angle=data.setdefault(r['obliquity_deg'],{})
            pool=angle.setdefault(s or t,[{},{}])[int(bool(s))]
            values=pool.setdefault(wid,[int(r['target_mask_ok']),int(r['aux_only']),[],r['resolution']])[2]
            values.append([base.ZONES.index(r['zone']),int(r['from_m']),int(r['to_m']),bands.index(r['range_band']),rid])
    payload=json.dumps([roster,weapons,list(index),data],separators=(',',':')).replace('<','\\u003c')
    template=(ROOT/'tools/enhanced_report.html').read_text(encoding='utf8')
    (OUT/'report.html').write_text(template.replace('__DATA__',payload),encoding='utf8')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--verify',type=Path,help='Folder of enhanced live training logs and matching CSVs')
    parser.add_argument('--reuse',action='store_true',help='Use previously computed enhanced intervals')
    args=parser.parse_args()
    prepare()
    if not args.reuse:
        generate()
    if args.verify:
        verify(args.verify)
    report()


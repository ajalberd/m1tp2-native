"""Check direct hits on game aircraft with the original executable in Unicorn."""
import range_effectiveness as base


def main():
    db = base.load(base.GAME)
    _, units, weapons, armor, names, ammo, *_ = db
    out = base.ROOT/'build/aircraft-checks'
    out.mkdir(parents=True,exist_ok=True)
    rows = []
    for unit in units:
        if unit[1] not in (9,14):
            continue
        for wid in (49,65,37,48):
            w = weapons[wid]
            for j,zone in enumerate(base.ZONES):
                z = base.zone_row(armor,unit,j)
                # Bound both kinetic and blast scores even at zero impact offset.
                if wid in (49,65):
                    assert w[1]==0 and w[3]>=w[4]
                    if unit[0]==70:
                        assert max(base.scores(w,z,0,0))==28
                        assert not (w[8]&unit[16])
                    if unit[0]==69:
                        assert base.gates(w,z)==(0,0) and unit[27]>0
                        assert max(base.scores(w,z,400*256-1,640))>100
                        assert max(base.scores(w,z,400*256,640))==100
                for d in (0,100,250,500,750,1000,1500):
                    score = max(base.scores(w,z,d*256,640))
                    rows.append(dict(target_id=unit[0],target=names[unit[0]],ammo_id=wid,
                                     ammo=ammo[wid],zone=zone,from_m=d,to_m=d,score=score,
                                     mask_ok=int(bool(w[8]&unit[16])),class_id=base.band(score)))
    base.save_rows(out/'intervals.csv',rows)
    base.check_engine(db,out)
    print('Peak Abrams coax score by aircraft at zero travel')
    for unit in units:
        scores=[r['score'] for r in rows if r['target_id']==unit[0] and r['ammo_id']==49 and r['from_m']==0]
        if scores:
            print(names[unit[0]],max(scores))


if __name__=='__main__':
    main()

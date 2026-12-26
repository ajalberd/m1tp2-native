"""Pacing of campaign battles recorded with M1TP2_CAMPAIGN_PACE=1 (see run_campaign.py).

Prints, per run: vehicles left on both sides, attackers close to the line and in the
objective circle, when each enemy platoon came near and when the battle was decided."""
import argparse
import json
import math
import re
from collections import defaultdict
from pathlib import Path

def load(path):
    rows = defaultdict(dict)
    marks = {}
    for line in path.read_text(encoding="cp1252", errors="replace").splitlines():
        if line.startswith("[PACE] v "):
            t, uid, blue, slot, kind, alive, x, z = map(int, line.split()[2:])
            rows[t][uid] = (uid, blue, slot, kind, alive, x, z)
        elif m := re.match(r"\[OBJECTIVES\] (\d)/\d complete: (.*?) \(banked=\d\) at (\d+) s", line):
            marks[m[2]] = int(m[3])
        elif m := re.match(r"\[STRONGPOINT\] t=(\d+) The garrison ahead opens fire: (.*)", line):
            marks["garrison: " + m[2]] = int(m[1]) // 100
    return rows, marks


def study(path, cx, cz, guards):
    rows, marks = load(path)
    out, first, near = [], {}, {}
    for t in sorted(rows):
        c = dict(t=t, blue=0, blue0=0, red=0, red0=0, guard=0, guard0=0, km3=0, circle=0, ours=0, own=0)
        for uid, blue, slot, kind, alive, x, z in rows[t].values():
            d = math.hypot(x - cx, z - cz)
            if blue:
                c["blue0"] += 1
                c["blue"] += alive
                c["ours"] += alive and d <= 1000
                c["own"] += alive and slot == 5
            elif slot in guards:
                c["guard0"] += 1
                c["guard"] += alive
            else:
                c["red0"] += 1
                c["red"] += alive
                if alive:
                    c["km3"] += d <= 3000
                    c["circle"] += d <= 1000
                    near[slot] = min(near.get(slot, 1e9), d)
                    if d <= 3000:
                        first.setdefault(slot, t)
        out.append(c)
    return dict(run=path.parent.name, marks=marks, series=out, first=first, near={k: round(v) for k, v in near.items()})


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("logs", nargs="+", type=Path)
    p.add_argument("--center", type=float, nargs=2, default=(74600, 39300), help="objective in metres")
    p.add_argument("--guards", type=int, nargs="*", default=(23, 25, 26), help="platoon slots of the optional garrison")
    p.add_argument("--step", type=int, default=60)
    p.add_argument("--json", type=Path)
    a = p.parse_args()
    runs = [study(f, *a.center, set(a.guards)) for f in a.logs]
    for r in runs:
        print(f"== {r['run']} {r['marks']}\n   within 3 km at {r['first']}\n   closest {r['near']}")
        for c in r["series"]:
            if c["t"] % a.step == 0 or c is r["series"][-1]:
                print("  {t:4d}s blue {blue:2d}/{blue0} (own {own}) red {red:2d}/{red0} garrison {guard}/{guard0} "
                      "| <3 km {km3} circle {circle} ours {ours}".format(**c))
    if a.json:
        a.json.write_text(json.dumps(runs))


if __name__ == "__main__":
    main()

"""Repeat helicopter and tank exercises in the real game and compare two builds.

python tools/check_ai.py run OUT --binaries build --suite helo --seeds 6 --jobs 8
python tools/check_ai.py compare BEFORE AFTER
"""
import argparse
import csv
import json
import math
import re
import statistics
import subprocess
import sys
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SUITES = {
    "helo": {
        "hind1-iraq": "--enemy mi24 --count 1 --distance 3000",
        "hind2-iraq": "--enemy mi24 --count 2 --distance 4000",
        "hind2-near-hold": "--enemy mi24 --count 2 --distance 2700 --hold-blue",
        "hind2-poland": "--enemy mi24 --count 2 --distance 4000 --site poland",
        "hind2-night": "--enemy mi24 --count 2 --distance 4000 --sky night",
        "hind3-night-hold": "--enemy mi24 --count 3 --distance 4000 --sky night --hold-blue",
        "havoc2-night": "--enemy mi28 --count 2 --distance 4000 --sky night",
        "hind3-poland-hold": "--enemy mi24 --count 3 --distance 4000 --site poland --hold-blue",
        "hind2-team": "--enemy mi24 --count 2 --distance 1700 --site poland --hold-blue",
        "havoc2-iraq": "--enemy mi28 --count 2 --distance 4000",
        "hind2-green-crew": "--enemy mi24 --count 2 --distance 4000 --crew 0",
        "hind2-hold": "--enemy mi24 --count 2 --distance 4000 --hold-blue",
    },
    # An enemy company drives at the player's position: "@platoon,distance,preset hour" builds the battle file.
    "attack": {
        "attack-t72-day": "@39,2800,12,0 --campaign-ai",
        "attack-t72-night": "@39,2800,23,10 --campaign-ai --sky night",
        "attack-t80-night": "@37,2800,23,10 --campaign-ai --sky night",
        "attack-t80-day": "@37,2800,12,0 --campaign-ai",
    },
    "tank": {
        "t72x4-day": "--enemy t72 --count 4 --distance 2400 --campaign-ai",
        "t72x4-night": "--enemy t72 --count 4 --distance 2400 --campaign-ai --sky night",
        "t72m1x4-night": "--enemy t72m1 --count 4 --distance 2800 --campaign-ai --sky night",
        "t80x4-day": "--enemy t80 --count 4 --distance 2400 --campaign-ai",
        "t72x4-poland-night": "--enemy t72 --count 4 --distance 2000 --campaign-ai --sky night --site poland",
        "t72x1-night": "--enemy t72 --count 1 --distance 2200 --campaign-ai --sky night",
    },
}
WEAPONS = {12: "AT-5", 16: "AT-9", 21: "SA-16", 44: "30mm", 45: "30mm", 50: "rocket", 56: "30mm", 22: "sabot", 23: "HEAT",
           24: "MPAT", 25: "STAFF", 38: "125sabot", 39: "125sabot", 40: "125HEAT", 15: "AT-8", 17: "AT-10", 18: "AT-11", 48: "12.7mm"}


def measure(path):
    rows = list(csv.DictReader(open(path, encoding="cp1252", newline="")))
    out = dict(log=str(path))
    end = int(rows[-1]["tick"]) / 100
    blue = [r for r in rows if r["event"] == "state" and r["side"] == "blue"]
    me = {int(r["tick"]) // 100: (float(r["x_m"]), float(r["z_m"])) for r in blue}
    red = defaultdict(list)
    for r in rows:
        if r["side"] == "red" and r["event"] in ("aircraft", "state"):
            red[r["id"]].append(r)
    closest, near, jink, moved = [], 0, [], []
    for track in red.values():
        d = []
        for r in track:
            p = me.get(int(r["tick"]) // 100) or next(iter(me.values()))
            if r["alive"] == "1":
                d.append(math.hypot(float(r["x_m"]) - p[0], float(r["z_m"]) - p[1]))
        if d:
            closest.append(min(d))
            near += sum(x < 1000 for x in d)
            moved.append(d[0] - d[-1])
    hits = [r for r in rows if r["event"] == "hit"]
    for side in ("blue", "red"):
        shots = [r for r in rows if r["event"] == "shot" and r["side"] == side]
        mine = [r for r in hits if r["side"] == side]
        dead = {}
        for r in mine:
            if r["killed"] == "1" and r["predicted"] == "0":
                dead.setdefault(r["target_id"], int(r["tick"]) / 100)
        for r in rows:
            if r["event"] in ("abandoned", "burnout", "cookoff") and r["side"] != side and r["side"] in ("blue", "red"):
                dead.setdefault(r["id"], int(r["tick"]) / 100)
        out[side] = dict(shots=dict(Counter(WEAPONS.get(int(r["weapon_id"] if "weapon_id" in r else r["weapon"] or -1), r["weapon"])
                                            if (r["weapon"] or "").lstrip("-").isdigit() else r["weapon"].strip() for r in shots)),
                         fired=len(shots), hits=len({r["projectile"] for r in mine}),
                         first_shot=int(shots[0]["tick"]) / 100 if shots else None,
                         kills=len(dead), kill_times=sorted(dead.values()))
    out.update(seconds=end, red_total=len(red), closest=min(closest) if closest else None, near_s=near,
               closed_m=statistics.mean(moved) if moved else None)
    return out


def attack(folder, platoon, metres, hour, preset):
    """Two enemy tank platoons abreast with orders to take the player's position on the Iraqi range."""
    x, z = 1140, 1485
    text = (f"TITLE: Attack\r\nBATTLEFIELD: iraq {x} {z} 0 {hour} {preset} 0\r\nSIDE: 0\r\nMACHINE: 1\r\nRUNAI: RED\r\n"
            f"PLATOON: 104 {x} {z} 0 6 {x} {z} 1 2\r\nORDER_HALT:\r\nORDER_FIRE:\r\n")
    for slot, side in enumerate((-3, 3), 1):
        text += (f"PLATOON: {platoon} {x+side} {z-metres//100} 180 6 {x+side//2} {z-1} 1 {slot}\r\n"
                 "ORDER_MODE_WAYPT:\r\nORDER_TRVL_ASSAULT:\r\nORDER_ADV_MED:\r\nORDER_FIRE:\r\n")
    path = folder.parent / f"{folder.name}.txt"
    path.write_bytes(text.encode("ascii"))
    return path


def one(job):
    out, name, options, seed, args = job
    folder = out / f"{name}-{seed}"
    if options.startswith("@"):
        numbers, _, rest = options[1:].partition(" ")
        options = f"{rest} --battle {attack(folder, *map(int, numbers.split(',')))}"
    done = sorted(folder.glob("*.csv"))
    if not done:
        command = [sys.executable, "-I", str(ROOT / "tools/run_range.py"), "--game", str(args.game), "--binaries", str(args.binaries),
                   "--live", "--seconds", str(args.seconds), "--seed", str(seed), "--output", str(folder), *options.split()]
        for _ in range(2):
            result = subprocess.run(command, capture_output=True, text=True)
            done = sorted(folder.glob("*.csv"))
            if done:
                break
        else:
            return name, seed, None, result.stderr[-400:]
    return name, seed, measure(done[-1]), None


def table(results):
    lines = []
    for name, runs in results.items():
        n = len(runs)
        shots = Counter()
        for r in runs:
            shots.update(r["red"]["shots"])
        total = lambda side, key: sum(r[side][key] for r in runs)
        mean = lambda values: round(statistics.mean(values)) if values else None
        lines.append(dict(name=name, runs=n, player_killed=total("red", "kills"), red_killed=total("blue", "kills"),
                          red_total=sum(r["red_total"] for r in runs), red_shots=dict(shots), red_hits=total("red", "hits"),
                          closest_m=mean([r["closest"] for r in runs if r["closest"] is not None]),
                          near_s=mean([r["near_s"] for r in runs]), closed_m=mean([r["closed_m"] for r in runs if r["closed_m"] is not None]),
                          player_shots=total("blue", "fired"), player_hits=total("blue", "hits"),
                          first_red_kill_s=mean([r["blue"]["kill_times"][0] for r in runs if r["blue"]["kill_times"]]),
                          player_death_s=mean([r["red"]["kill_times"][0] for r in runs if r["red"]["kill_times"]])))
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("action", choices=("run", "compare"))
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--binaries", type=Path, default=ROOT / "build")
    parser.add_argument("--game", type=Path, default=Path(r"D:\GOG Games\M1 Tank Platoon II"))
    parser.add_argument("--suite", choices=SUITES, default="helo")
    parser.add_argument("--only", help="regular expression for the exercise names")
    parser.add_argument("--seconds", type=int, default=100)
    parser.add_argument("--seeds", type=int, default=5)
    parser.add_argument("--jobs", type=int, default=6)
    args = parser.parse_args()
    if args.action == "compare":
        for path in args.paths:
            print(path)
            for line in json.loads((path / "summary.json").read_text()):
                print("  ", json.dumps(line))
        return
    out = args.paths[0].resolve()
    out.mkdir(parents=True, exist_ok=True)
    jobs = [(out, name, options, 100 + 37 * i, args) for i in range(args.seeds)
            for name, options in SUITES[args.suite].items() if not args.only or re.search(args.only, name)]
    results = defaultdict(list)
    with ThreadPoolExecutor(args.jobs) as pool:
        for name, seed, report, error in pool.map(one, jobs):
            if error:
                print(f"{name} {seed} FAILED: {error}", flush=True)
            else:
                results[name].append(report)
    lines = table(results)
    (out / "summary.json").write_text(json.dumps(lines, indent=1))
    (out / "runs.json").write_text(json.dumps(results, indent=1))
    for line in lines:
        print(json.dumps(line))


if __name__ == "__main__":
    main()

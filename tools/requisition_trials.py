"""Repeat the fixed live-fire comparison, or audit its archived range CSVs."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
# Freeze pre-test prices. Price changes must not rewrite the baseline.
CATALOG = {
    1: ("Abrams", 4, 6), 31: ("Challenger II", 4, 6), 33: ("Leopard 2A5", 4, 6),
    80: ("Challenger II", 2, 4), 81: ("Leopard 2A5", 2, 4),
    2: ("Bradley", 4, 4), 9: ("M3A3", 3, 4), 32: ("Warrior II", 4, 4),
    34: ("Marder II", 4, 4), 5: ("M901", 2, 3), 12: ("LAV-AT", 2, 3),
    13: ("HMMWV TOW", 3, 3),
}
CONDITIONS = {"t72": ("t72", 1200, CATALOG), "bmp2": ("bmp2", 1200, CATALOG),
              "long-t72": ("t72", 2400, [2, 9, 34, 5, 12, 13])}
SEEDS = {42, 43, 44}


def audit(path, pid, enemy, distance):
    with path.open(encoding="cp1252", newline="") as stream:
        rows = list(csv.DictReader(stream))
    trace = path.with_suffix(".log").read_text(encoding="cp1252")
    name, size, cost = CATALOG[pid]
    setup = f"{4 if enemy=='t72' else 2},3,0,0,{distance//100},0,0,0,0,1"
    if (rows[-1]["event"] != "end" or int(rows[-1]["tick"]) < 5000 or rows[0]["setup"] != setup
            or rows[0]["auto_seconds"] != "50" or "[TACTICS] Local" in trace
            or f"[RANGE] Requisition platoon {pid}" not in trace.splitlines()
            or "=== M1TP2 Native Recomp Shutdown ===" not in trace):
        raise ValueError(f"Unexpected conditions in {path}")
    seed = int(re.search(r"\[RANGE\] Seed (\d+)", trace)[1])
    states = [r for r in rows if r["event"] == "state"]
    first = {r["id"]: r for r in states if r["tick"] == states[0]["tick"]}
    end = {r["id"]: r for r in states if r["tick"] == states[-1]["tick"]}
    observer, = [i for i, r in first.items() if float(r["z_m"]) > 151000 and r["side"] == "blue"]
    if any(r["id"] == observer and r["event"] == "shot" or r["target_id"] == observer for r in rows):
        raise ValueError(f"Observer involved in {path}")
    if first.keys() != end.keys() or any(r["enhanced_damage"] != "1" for r in states):
        raise ValueError(f"Incomplete roster or stock damage in {path}")
    blue = [i for i, r in first.items() if i != observer and r["side"] == "blue"]
    red = [i for i, r in first.items() if r["side"] == "red"]
    if len(blue) != size or len(red) != 3:
        raise ValueError(f"Unexpected platoon in {path}")
    # Count distinct final vehicle losses including delayed events. Avoid counting
    # a second hit on the same wreck, splash rows, or dismounted soldiers.
    return dict(pid=pid, name=name, vehicles=size, points=cost, enemy=enemy, meters=distance,
                seed=seed, enemy_lost=sum(end[i]["alive"] == "0" for i in red),
                friendly_lost=sum(end[i]["alive"] == "0" for i in blue),
                vehicle_shots=sum(r["id"] in blue and r["event"] == "shot" for r in rows))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--run", action="store_true", help="launch 90 live trials into an empty directory")
    parser.add_argument("--workers", type=int, default=4)
    parser.add_argument("--game", type=Path)
    parser.add_argument("--csv", type=Path, help="save per-seed results")
    args = parser.parse_args()
    jobs = [(args.folder / label / f"p{pid}", pid, enemy, meters)
            for label, (enemy, meters, pids) in CONDITIONS.items() for pid in pids]
    if args.run:
        if args.folder.exists() and any(args.folder.iterdir()):
            parser.error("Use an empty output folder to avoid mixing runs")

        def run(job):
            folder, pid, enemy, meters = job
            command = [sys.executable, str(ROOT / "tools/run_range.py"), "--live", "--damage", "enhanced",
                       "--ally", str(pid), "--distance", str(meters), "--enemy", enemy, "--count", "3",
                       "--seed", "42", "--repeat", "3", "--seconds", "50", "--output", str(folder)]
            if args.game:
                command.extend(["--game", str(args.game)])
            subprocess.run(command, check=True)

        with ThreadPoolExecutor(max_workers=args.workers) as pool:
            list(pool.map(run, jobs))

    result = []
    for folder, pid, enemy, meters in jobs:
        batch = [audit(p, pid, enemy, meters) for p in sorted(folder.glob("*.csv"))]
        if len(batch) != len(SEEDS) or {r["seed"] for r in batch} != SEEDS:
            raise ValueError(f"Expected exactly one complete run per seed in {folder}")
        result.extend(batch)
        name, size, cost = CATALOG[pid]
        kills = sum(r["enemy_lost"] for r in batch)
        losses = sum(r["friendly_lost"] for r in batch)
        print(f"{enemy} {meters}m {name:14} x{size}  {cost}pt  red {kills}/9  blue {losses}/{size*3}"
              f"  per point per battle {kills/(3*cost):.2f}")
    if args.csv:
        with args.csv.open("x", encoding="utf-8", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=result[0], lineterminator="\n")
            writer.writeheader()
            writer.writerows(result)


if __name__ == "__main__":
    main()

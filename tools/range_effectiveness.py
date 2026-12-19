"""M1TP2 v1.2 direct-hit statistics. Reads the local game without changing it.

Requires Python 3.10+, numpy and pefile. Validation also uses unicorn.
"""
import argparse
import csv
import hashlib
import json
import re
import struct
from functools import lru_cache
from pathlib import Path

import numpy as np
import pefile

ROOT = Path(__file__).resolve().parents[1]
GAME = Path(r"D:\GOG Games\M1 Tank Platoon II")
BASE = 0x400000
ZONES = ("front hull", "side hull", "rear hull", "front turret", "side turret", "rear turret", "top")
ASPECTS = ("front", "side", "rear")
KINDS = {1: "ground", 9: "helicopter", 13: "infantry", 14: "aircraft"}
STATES = 1 << 24


def load(game):
    exe = (game / "M1TP2_bin.exe")
    if not exe.exists():
        exe = game / "M1TP2.exe"
    pe = pefile.PE(str(exe), fast_load=True)
    data = bytearray(pe.get_memory_mapped_image())
    # Verify the program version before interpreting fixed offsets.
    assert pe.OPTIONAL_HEADER.ImageBase == BASE
    for pos, signature in [(0x4092dc, "8b44241c83f8500f8e08030000"),
                           (0x41e640, "e80be6030025ff000000"),
                           (0x45cc50, "a1001751008d0c808d0c8903c88d0cc8c1e1082bc88d8488c39e2600")]:
        if not data.startswith(bytes.fromhex(signature), pos-BASE):
            raise ValueError(f"Unexpected game code at {pos:#x}")
    ini = (game / "m1tp2_recomp.ini")
    config = ini.read_text(errors="replace") if ini.exists() else ""
    setting = re.findall(r"(?im)^\s*RealisticCombatAI\s*=\s*(\d+)", config)
    enhanced = not setting or bool(int(setting[-1]))
    if enhanced:
        source = (ROOT / "src/combat_ai.cpp").read_text(encoding="utf8")
        patches = re.findall(r"PatchWeaponKe\((\d+), \w+, want, (\d+), (\d+), (\d+)\);", source)
        if len(patches) != 2:
            raise ValueError("Check current CombatAIApplyTables patches")
        for patch in patches:
            wid, far, near_ke, far_ke = map(int, patch)
            struct.pack_into("<3i", data, 0x6ae38+112*wid+8, far*256, near_ke, far_ke)

    def table(offset, count, width):
        rows = [struct.unpack_from(f"<{width}i", data, offset+4*width*i) for i in range(count)]
        assert all(row[0] == i for i, row in enumerate(rows))
        return rows

    def name(addr):
        return " ".join(data[addr-BASE:addr-BASE+64].split(b"\0")[0].decode("cp1252").split())

    units = table(0x79a08, 94, 32)
    weapons = table(0x6ae38, 69, 28)
    armor = table(0x696c8, 30, 50)
    names = [name(row[30]) for row in units]
    ammo = [name(row[25]) for row in weapons]
    return data, units, weapons, armor, names, ammo, enhanced, hashlib.sha256(exe.read_bytes()).hexdigest()


def loadout(unit):
    return sorted({i for i in (*unit[3:9], unit[15]) if i >= 0})


def next_roll(x):
    x = (214013*x + 2531011) & 0xffffffff
    return x, (((x >> 16) & 255)*100) >> 8


class Odds:
    """Count the exact joint distribution, including correlated successive rolls.

    0x41e640 uses only bits 16..23 of the next LCG state. Higher bits never
    affect lower ones. Each 24-bit seed represents 256 equivalent 32-bit seeds.
    """
    def __init__(self, kills, masks):
        self.counts = {key: np.zeros(10000, np.int64)
                       for key in [0, *kills, *(-m for m in masks)]}
        for start in range(0, STATES, 1 << 19):
            state = np.arange(start, start+(1 << 19), dtype=np.uint32)
            state, ce = next_roll(state)
            state, ke = next_roll(state)
            pair = (100*ce+ke).astype(np.int32)
            self.counts[0] += np.bincount(pair, minlength=10000)
            # Third roll decides destruction for full hits, or starts the
            # 32 equipment checks for marginal hits. All hit masks are nonzero.
            bits = np.zeros_like(state)
            for bit in range(32):
                state, roll = next_roll(state)
                if bit == 0:
                    for k in kills:
                        self.counts[k] += np.bincount(pair[roll < k], minlength=10000)
                bits |= (roll < 25).astype(np.uint32) << bit
            for mask in masks:
                self.counts[-mask] += np.bincount(pair[(bits & mask) != 0], minlength=10000)
        for k, a in self.counts.items():
            self.counts[k] = np.pad(a.reshape(100, 100).cumsum(0).cumsum(1), ((1, 0), (1, 0)))
        assert self.counts[0][-1, -1] == STATES

    @lru_cache(None)
    def distribution(self, ce_block, ke_block, kill, mask, bands):
        # 2D prefix sums split each conditional roll into blocked/passed.
        scores = [0, 0, 0]
        killed = damaged = 0
        for i, (l, r) in enumerate(((0, ce_block), (ce_block, 100))):
            for j, (t, b) in enumerate(((0, ke_block), (ke_block, 100))):
                def count(key):
                    a = self.counts[key]
                    return int(a[r, b]-a[l, b]-a[r, t]+a[l, t])
                band = bands[2*i+j]
                n = count(0)
                scores[band] += n
                if band == 2:
                    killed += count(kill)
                    damaged += n
                if band == 1:
                    damaged += count(-mask)
        assert sum(scores) == STATES and killed <= scores[2] and killed <= damaged <= STATES
        return (*scores, killed, damaged-killed, STATES-damaged)


def quotient(a, b):
    # 0x45b58b truncates toward zero, saturates on division by zero.
    if not b:
        return 0x7fffffff if a >= 0 else -0x7fffffff
    return a//b if a >= 0 else -((-a)//b)


def scores(w, z, travel, offset, flags=7):
    """0x408fc0..0x4092dc, input lengths in game units (256 per metre)."""
    assert w[5] < 2000  # all current rounds consume both rejection rolls
    falloff = min(90, quotient(90*offset, w[7]))
    blast = (100-falloff)*w[6]//(z[2]+1) if flags & 4 else 0
    chemical = 100*w[5]//(z[1]+1) if flags & 2 else 0
    power = w[3]-quotient((w[3]-w[4])*(travel-w[1]), w[2]-w[1])
    kinetic = quotient(100*power, z[0]+1) if flags & 1 else 0
    return blast, chemical, kinetic


def zone_row(armor, unit, zone):
    start = 1+zone*7
    return armor[unit[2]][start:start+7]


def gates(w, z):
    return z[5 if w[12] else 4], z[3]


def band(score):
    return int(score > 80) + int(score > 100)


def result(odds, w, unit, z, travel, offset):
    blast, ce, ke = scores(w, z, travel, offset)
    bands = tuple(band(max(blast, c, k)) for c in (0, ce) for k in (0, ke))
    return odds.distribution(*gates(w, z), unit[27], z[6] & 0xffffffff, bands)


def window(w, d):
    if d <= w[1]:
        return "too close"
    if d < w[2]:
        return "nominal"
    if w[10] == 0 and d < w[2]+(w[2] >> 2):
        return "extended"
    return "beyond"


def pct(n):
    return round(100*n/STATES, 6)


def save_rows(path, rows):
    with path.open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=rows[0])
        writer.writeheader()
        writer.writerows(rows)

@lru_cache(None)
def breaks(w, armor_ke):
    """Integer-metre breakpoints. Only kinetic score can change with distance."""
    points = {100, 6001, w[1]//256+1, w[2]//256}
    if not w[10]:
        points.add((w[2]+w[2]//4+255)//256)
    assert w[3] >= w[4]
    if w[3] > w[4]:
        for threshold in (100, 80):
            lo, hi = 100, 6001
            while lo < hi:
                mid = (lo+hi)//2
                if scores(w, (armor_ke, 0, 0), mid*256, 640)[2] > threshold:
                    lo = mid+1
                else:
                    hi = mid
            points.add(lo)
    return sorted(d for d in points if 100 <= d <= 6001)


def matrix(db, out):
    _, units, weapons, armor, names, ammo, enhanced, sha = db
    enemies = [u for u in units if u[16] & 0xc000 == 0x4000]
    targets = [units[0], *enemies]
    masks = {zone_row(armor, u, j)[6] & 0xffffffff for u in targets for j in range(7)}
    masks.add(0xfffffffc)  # infantry cannot lose engine/tracks
    odds = Odds({u[27] for u in targets}, masks)
    rows, roster = [], []
    for enemy in enemies:
        roster.append(dict(id=enemy[0], name=names[enemy[0]], kind=KINDS[enemy[1]],
                           armor=enemy[2], weapons=" / ".join(ammo[i] for i in loadout(enemy)) or "Unarmed"))
        for src, dst in ((units[0], enemy), (enemy, units[0])):
            for wid in loadout(src):
                w = weapons[wid]
                for zone in ([6] if w[11] else range(6)):
                    z = zone_row(armor, dst, zone)
                    # Dismounts have their two low damage bits cleared on return.
                    if dst[1] == 13:
                        z = (*z[:6], z[6] & ~3)
                    points = breaks(w, z[0])
                    for lo, end in zip(points, points[1:]):
                        results = [result(odds, w, dst, z, lo*256, off) for off in (640, 256, 1024)]
                        assert results[0] == result(odds, w, dst, z, (end-1)*256, 640)
                        stop, marginal, full, kill, damage, none = map(pct, results[0])
                        rows.append(dict(shooter_id=src[0], shooter=names[src[0]], target_id=dst[0],
                                         target=names[dst[0]], ammo_id=wid, ammo=ammo[wid],
                                         aspect=ASPECTS[zone % 3] if zone != 6 else "all",
                                         zone=ZONES[zone], from_m=lo, to_m=end-1,
                                         range_band=window(w, lo*256), target_mask_ok=int(bool(w[8] & dst[16])),
                                         aux_only=int(wid not in src[3:9]), stopped_pct=stop, marginal_pct=marginal,
                                         full_pct=full, kill_pct=kill, damaged_alive_pct=damage, unaffected_pct=none,
                                         kill_1m_offset_pct=pct(results[1][3]), kill_4m_offset_pct=pct(results[2][3])))
    save_rows(out / "intervals.csv", rows)
    save_rows(out / "roster.csv", roster)
    with (out / "range_grid.csv").open("w", newline="", encoding="utf8") as f:
        writer = csv.DictWriter(f, ["range_m", *(k for k in rows[0] if k not in ("from_m", "to_m"))])
        writer.writeheader()
        count = 0
        for r in rows:
            row = r.copy()
            start, end = row.pop("from_m"), row.pop("to_m")
            for d in range((start+99)//100*100, end+1, 100):
                writer.writerow(dict(range_m=d, **row))
                count += 1
    info = dict(exe_sha256=sha, damage_model="stock", enhanced=enhanced, states=STATES, enemies=len(enemies),
                intervals=len(rows), grid_rows=count, unique_damage_cases=odds.distribution.cache_info().currsize)
    print(info)
    (out / "model.json").write_text(json.dumps(info, indent=2))


def check_live(db, folder, out):
    """Compare individual measured hits with independent calculations."""
    _, units, weapons, armor, names, ammo, enhanced, _ = db
    checks = []
    for path in sorted(folder.glob("*.log")):
        log = path.read_text(encoding="cp1252", errors="replace")
        if "[RANGE-INPUT]" not in log:
            continue
        if "[DAMAGE] Enhanced damage on" in log:
            raise ValueError(f"{path}: this report checks stock damage only. Run with --damage stock.")
        assert ("Ballistics tables ENHANCED" in log) == enhanced
        seed = int(re.search(r"\[RANGE\] Seed (\d+)", log)[1])
        with path.with_suffix(".csv").open(encoding="cp1252", newline="") as f:
            hits = [r for r in csv.DictReader(f) if r["event"] == "hit"]
        inputs = re.findall(r"\[RANGE-INPUT\] (.*)", log)
        assert len(hits) == len(inputs), path
        for line, h in zip(inputs, hits):
            p = {k: int(v) for k, v in re.findall(r"(\w+)=(-?\d+)", line)}
            assert int(h["projectile"]) == p["projectile"] and int(h["ammo"]) == p["ammo"]
            unit, w = units[p["unit"]], weapons[p["ammo"]]
            assert unit[2] == p["armor"] and h["predicted"] == "0"
            z = zone_row(armor, unit, ZONES.index(h["zone"]))
            blast, ce, ke = scores(w, z, p["travel"], p["offset"], p["flags"])
            a, b = gates(w, z)
            rng, c = next_roll(p["rng"])
            rng, k = next_roll(rng)
            _, roll = next_roll(rng)
            predicted = max(blast, ce if c >= a else 0, ke if k >= b else 0)
            lethal = int(predicted > 100 and roll < unit[27])
            checks.append(dict(log=path.name, seed=seed, seconds=int(h["tick"])/100, weapon=ammo[w[0]],
                               target=names[unit[0]], zone=h["zone"], travel_m=p["travel"]/256,
                               offset_m=p["offset"]/256, random_state=p["rng"], expected_score=predicted,
                               observed_score=int(h["score"]), expected_kill=lethal, observed_kill=int(h["killed"])))
    if not checks:
        raise ValueError("No instrumented live hits")
    save_rows(out / "live_checks.csv", checks)
    failures = [r for r in checks if r["expected_score"] != r["observed_score"]
                or r["expected_kill"] != r["observed_kill"]]
    print("Live comparisons", len(checks), "mismatches", len(failures))
    if failures:
        raise AssertionError(failures[:3])


def check_engine(db, out):
    """Run the actual x86 scoring and outcome branches with selected pre-resolved zones."""
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
    from unicorn.x86_const import UC_X86_REG_ECX, UC_X86_REG_ESI, UC_X86_REG_ESP, UC_X86_REG_EIP

    data, units, weapons, armor, *_ = db
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(BASE, 0x600000)
    cpu.mem_write(BASE, bytes(data))
    sp, target, tank = 0x910000, 0x920000, 0x930000

    def put(addr, word):
        cpu.mem_write(addr, struct.pack("<I", word))

    def get(addr):
        return struct.unpack("<I", cpu.mem_read(addr, 4))[0]

    put(sp+0x10, tank)
    put(sp+0x4c, 7)
    put(sp+0x3c, 640)
    cpu.ctl_exits_enabled(True)
    # Stop immediately before kill side effects, component feedback or no-damage handling.
    cpu.ctl_set_exits([0x409330, 0x4095c4, 0x4095f1])
    seen = set()
    with (out / "intervals.csv").open(encoding="utf8", newline="") as f:
        for r in csv.DictReader(f):
            uid, wid = int(r["target_id"]), int(r["ammo_id"])
            u, w = units[uid], weapons[wid]
            zone = ZONES.index(r["zone"])
            z = zone_row(armor, u, zone)
            for d in (int(r["from_m"]), int(r["to_m"])):
                key = uid, wid, zone, d
                if key in seen:
                    continue
                seen.add(key)
                put(target+0x74, uid)
                put(tank+0x84, u[2])
                put(sp+0x38, wid)
                put(sp+0x48, d*256)
                blast, ce, ke = scores(w, z, d*256, 640)
                a, b = gates(w, z)
                for seed in (42, 179, 983, 39501877):
                    put(0x511700, seed)
                    put(tank+0xb4, 0)
                    cpu.reg_write(UC_X86_REG_ESP, sp)
                    cpu.reg_write(UC_X86_REG_ESI, target)
                    cpu.reg_write(UC_X86_REG_ECX, 0 if w[11] else zone)
                    cpu.emu_start(0x4090b4, 0, count=5000)
                    end = cpu.reg_read(UC_X86_REG_EIP)
                    assert end in (0x409330, 0x4095c4, 0x4095f1)
                    rng, c = next_roll(seed)
                    rng, k = next_roll(rng)
                    value = max(blast, ce if c >= a else 0, ke if k >= b else 0)
                    killed, bits = False, 0
                    if value > 100:
                        killed = next_roll(rng)[1] < u[27]
                        bits = z[6] & 0xffffffff
                    elif value > 80:
                        for i in range(32):
                            rng, roll = next_roll(rng)
                            if roll < 25:
                                bits |= z[6] & (1 << i)
                    actual = get(sp+0x18), get(sp+0x1c), end == 0x409330, get(tank+0xb4)
                    expected = zone, value, killed, bits
                    assert actual == expected, (key, seed, actual, expected)
    print("Native branch checks", 4*len(seen), "mismatches 0")
    (out / "engine_checks.json").write_text(json.dumps(dict(checks=4*len(seen), mismatches=0)))


def report(out, enhanced):
    weapons, index, data = {}, {}, {}
    with (out / "roster.csv").open(encoding="utf8", newline="") as f:
        roster = {int(r["id"]): r["name"] for r in csv.DictReader(f)}
    bands = ["nominal", "extended", "too close", "beyond"]
    with (out / "intervals.csv").open(encoding="utf8", newline="") as f:
        for row in csv.DictReader(f):
            s, t, wid = (int(row[k]) for k in ("shooter_id", "target_id", "ammo_id"))
            weapons[wid] = row["ammo"]
            result = tuple(float(row[k+"_pct"]) for k in ("kill", "damaged_alive", "unaffected", "full", "marginal"))
            rid = index.setdefault(result, len(index))
            pool = data.setdefault(s or t, [{}, {}])[int(bool(s))]
            values = pool.setdefault(wid, [int(row["target_mask_ok"]), int(row["aux_only"]), []])[2]
            values.append([ZONES.index(row["zone"]), int(row["from_m"]), int(row["to_m"]),
                           bands.index(row["range_band"]), rid])
    payload = json.dumps([roster, weapons, list(index), data], separators=(",", ":")).replace("<", "\\u003c")
    template = (ROOT / "tools/range_report.html").read_text(encoding="utf8")
    html = template.replace("__DATA__", payload).replace("__MODE__", "Enhanced AI weapon tables" if enhanced else "Stock weapon tables")
    (out / "report.html").write_text(html, encoding="utf8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, default=GAME)
    parser.add_argument("--output", type=Path, default=ROOT / "build/weapon-stats")
    parser.add_argument("--check-engine", action="store_true", help="check interval boundaries in the original x86 routine")
    parser.add_argument("--verify", type=Path, help="folder of paired seeded --live .log and .csv files")
    args = parser.parse_args()
    db = load(args.game)
    args.output.mkdir(parents=True, exist_ok=True)
    matrix(db, args.output)
    report(args.output, db[6])
    if args.verify:
        check_live(db, args.verify, args.output)
    if args.check_engine:
        check_engine(db, args.output)


if __name__ == "__main__":
    main()

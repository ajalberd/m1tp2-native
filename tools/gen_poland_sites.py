"""Give every Poland sector its named second objectives.

Places each site on open, level ground 2 to 3 km from the sector, away from towns, and adds it to
objects.txt and landmarks.txt. The game lays the roads to it (WorldDynamicBuildRoadSpurs). It also
moves the stock city blocks apart. Running it again gives the same result.

    python tools/gen_poland_sites.py --game "D:/GOG Games/M1 Tank Platoon II"
"""
import argparse
import math
import re
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "mods_dist" / "populated_worlds" / "World" / "Poland"
OBJ_MARK = "// --- Poland objective sites (gen_poland_sites.py) ---"
LM_MARK = "# Second objectives (gen_poland_sites.py)"
AIR, SAM, DEPOT, FUEL = 4, 6, 7, 8
KIND = {AIR: ("airbase", "Forward airstrip"), SAM: ("sam", "SAM battery"),
        DEPOT: ("depot", "Supply depot"), FUEL: ("industrial", "Fuel and storage tanks")}
# Two different types a sector, never fuel with a depot alone, so every mission type has one to use.
SITES = {
    0: [(FUEL, "Powidz Fuel Farm"), (SAM, "Gniezno SAM")],
    1: [(DEPOT, "Torun Rail Depot"), (AIR, "Chelmza Airstrip")],
    3: [(AIR, "Mragowo Airstrip"), (FUEL, "Olsztyn Fuel Depot")],
    4: [(SAM, "Suwalki SAM"), (DEPOT, "Augustow Ammo Depot")],
    5: [(AIR, "Krzesiny Airstrip"), (FUEL, "Lubon Refinery")],
    6: [(FUEL, "Konin Refinery"), (SAM, "Kolo SAM")],
    7: [(FUEL, "Plock Refinery"), (SAM, "Gostynin SAM")],
    8: [(DEPOT, "Ostroleka Ammo Depot"), (AIR, "Lomza Airstrip")],
    9: [(AIR, "Krywlany Airstrip"), (FUEL, "Bialystok Fuel Depot")],
    10: [(DEPOT, "Olawa Ammo Depot"), (AIR, "Strachowice Airstrip")],
    11: [(AIR, "Lask Airstrip"), (FUEL, "Zgierz Refinery")],
    12: [(DEPOT, "Radom Ammo Depot"), (AIR, "Sadkow Airstrip")],
    13: [(SAM, "Siedlce SAM"), (DEPOT, "Lukow Rail Depot")],
    14: [(DEPOT, "Brest Railhead"), (SAM, "Terespol SAM")],
    15: [(FUEL, "Kedzierzyn Refinery"), (AIR, "Brzeg Airstrip")],
    16: [(SAM, "Kielce SAM"), (DEPOT, "Skarzysko Ammo Works")],
    17: [(FUEL, "Jaslo Refinery"), (SAM, "Tarnow SAM")],
    18: [(AIR, "Swidnik Airstrip"), (FUEL, "Lublin Fuel Depot")],
    19: [(DEPOT, "Chelm Rail Depot")],
}
# Sites that were already on the map without a name: sector, type, name.
NAME_EXISTING = [(SAM, 1410, 1657, "Chelm SAM")]


def sectors():
    src = (ROOT / "src" / "sectors.h").read_text(encoding="utf-8")
    block = src[src.index("theaterId == 1) {"):src.index("theaterId == 4) {")]
    found = re.findall(r'out\[(\d+)\]\s*= makeSector\("[^"]+",\s*\d, \d, \w+::\w+,\s*(\d+),\s*(\d+)', block)
    return {int(i): (int(x), int(z)) for i, x, z in found}


def nearest_on(px, pz, road):
    x1, z1, x2, z2 = road
    vx, vz = x2 - x1, z2 - z1
    t = max(0.0, min(1.0, ((px - x1) * vx + (pz - z1) * vz) / ((vx * vx + vz * vz) or 1)))
    return x1 + vx * t, z1 + vz * t


# Half the length of the main avenues of each town type. They run north-south and east-west.
STREETS = {1: 255, 2: 185, 3: 125}


def spread(towns, terrain):
    """The stock cities are up to seven towns dropped on one crossroads, each with its own streets.

    Keeps the block nearest the middle where it is and sets the others around it, so that the main
    avenues meet end to end and the blocks read as one town.
    """
    out, done, groups = list(towns), set(), []
    near = lambda a, b: math.hypot(towns[a][1] - towns[b][1], towns[a][2] - towns[b][2]) < 650
    for i in range(len(towns)):
        if i in done or towns[i][0] not in STREETS:
            continue
        group, todo = {i}, [i]
        while todo:
            a = todo.pop()
            for b in range(len(towns)):
                if b not in group and towns[b][0] in STREETS and near(a, b):
                    group.add(b)
                    todo.append(b)
        done |= group
        groups.append(sorted(group))
        if len(group) < 2:
            continue
        mx = sum(towns[k][1] for k in group) / len(group)
        mz = sum(towns[k][2] for k in group) / len(group)
        order = sorted(group, key=lambda k: (towns[k][0], math.hypot(towns[k][1] - mx, towns[k][2] - mz), k))
        placed = [order[0]]
        for k in order[1:]:
            t, x, z = towns[k]
            spots = []
            for p in placed:
                pt, px, pz = out[p]
                reach = STREETS[t] + STREETS[pt]
                for dx, dz in ((reach, 0), (-reach, 0), (0, reach), (0, -reach)):
                    spots.append((math.hypot(px + dx - x, pz + dz - z), px + dx, pz + dz))
            best = None
            for _, px, pz in sorted(spots):
                if any(max(abs(px - out[p][1]), abs(pz - out[p][2])) < STREETS[t] + STREETS[out[p][0]] for p in placed):
                    continue
                if any(terrain(px + dx, pz + dz) in (6, 7, 14) for dx in (-180, 0, 180) for dz in (-180, 0, 180)):
                    continue
                best = t, px, pz
                break
            if best:
                out[k] = best
                placed.append(k)
    return out, groups


def rejoin(roads, towns, moved, groups, terrain):
    """The stock highways all run to the middle of a city. Ends each one at an avenue on its edge instead."""
    blocks = [(moved[k][1], moved[k][2], STREETS[moved[k][0]]) for g in groups for k in g]

    def crossed(a, b):
        points = [(a[0] + (b[0] - a[0]) * i / 200, a[1] + (b[1] - a[1]) * i / 200) for i in range(1, 200)]
        return sum(any(max(abs(x - bx), abs(z - bz)) < r - 25 for x, z in points) for bx, bz, r in blocks)

    out = []
    for road in roads:
        ends = [road[:2], road[2:]]
        for e in (0, 1):
            home = next((g for g in groups if any(towns[k][0] < 3 and math.hypot(towns[k][1] - ends[e][0], towns[k][2] - ends[e][1]) < 300
                                                  for k in g)), None)
            if home is None or road[:2] == road[2:]:
                continue
            gates = [(moved[k][1] + dx * STREETS[moved[k][0]], moved[k][2] + dz * STREETS[moved[k][0]])
                     for k in home for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1))]
            gates = [g for g in gates if gates.count(g) == 1 and terrain(*g) not in (6, 7, 14)]
            if gates:
                far = ends[1 - e]
                ends[e] = min(gates, key=lambda g: math.hypot(g[0] - far[0], g[1] - far[1]) + 1500 * crossed(g, far))
        out.append((*ends[0], *ends[1]))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--game", type=Path, required=True)
    stock = ap.parse_args().game / "World" / "Poland"
    ground = (stock / "terrain.dat").read_bytes()
    heights = struct.unpack_from("<65536I", (stock / "height.dat").read_bytes())

    def terrain(x, z):
        tx, tz = int(x // 750), int(z // 750)
        return ground[(tz * 256 + tx) * 2 + (x % 750 > z % 750)]

    def height(x, z):
        x, z = x / 750, z / 750
        i, j = int(x), int(z)
        u, v = x - i, z - j
        h = lambda a, b: heights[b * 256 + a]
        return (h(i, j) * (1 - u) + h(i + 1, j) * u) * (1 - v) + (h(i, j + 1) * (1 - u) + h(i + 1, j + 1) * u) * v

    def around(x, z, r):
        yield x, z
        for ring in (r / 2, r):
            for k in range(16):
                yield x + ring * math.cos(k * math.pi / 8), z + ring * math.sin(k * math.pi / 8)

    lines = (OUT / "objects.txt").read_text(encoding="ascii", errors="ignore").splitlines()
    if OBJ_MARK in lines:
        lines = lines[:lines.index(OBJ_MARK)]
    while lines and not lines[-1].strip():
        lines.pop()
    # The stock towns come first in the file and keep their order, so a second run finds them again.
    original = [tuple(map(int, l.split()[1:4])) for l in (stock / "objects.txt").read_text(errors="ignore").splitlines()
                if l.split()[:1] == ["TOWN"]]
    at = [i for i, l in enumerate(lines) if l.split()[:1] == ["TOWN"]][:len(original)]
    moved, groups = spread(original, terrain)
    for i, t in zip(at, moved):
        lines[i] = f"TOWN {t[0]} {t[1]} {t[2]}"
    print(sum(a != b for a, b in zip(original, moved)), "city blocks moved apart")
    stock_roads = [l.split() for l in (stock / "objects.txt").read_text(errors="ignore").splitlines() if l.split()[:1] == ["ROAD"]]
    ends = [tuple(map(int, r[2:6])) for r in stock_roads]
    joined = rejoin(ends, original, moved, groups, terrain)
    for i, r, t in zip([i for i, l in enumerate(lines) if l.split()[:1] == ["ROAD"]], stock_roads, joined):
        lines[i] = "ROAD %s %d %d %d %d" % (r[1], *t)
    print(sum(a != b for a, b in zip(ends, joined)), "highways joined to an avenue")
    towns = [tuple(map(int, l.split()[1:4])) for l in lines if l.startswith("TOWN")]
    roads = [tuple(map(int, l.split()[2:6])) for l in lines if l.startswith("ROAD")]
    where = sectors()
    new_objects, marks = ["", OBJ_MARK], [LM_MARK]
    for kind, gx, gz, name in NAME_EXISTING:
        marks.append(f"1|{KIND[kind][0]}|{gx}|{gz}|{name}|{KIND[kind][1]}")
    placed = [(x, z) for _, x, z in towns]
    for sector, wanted in SITES.items():
        cx, cz = where[sector]
        depth = sector % 5
        ax, az = where[sector - 1] if depth else (cx, cz)
        bx, bz = where[sector + 1] if depth < 4 else (cx, cz)
        fx, fz = bx - ax, bz - az
        fl = math.hypot(fx, fz)
        for kind, name in wanted:
            reach = 750 if kind == AIR else 350
            best = None
            for r in range(2100, 3000, 100):
                for k in range(72):
                    a = k * math.pi / 36
                    x, z = round(cx * 100 + r * math.cos(a), -2), round(cz * 100 + r * math.sin(a), -2)
                    if not (6000 < x < 186000 and 6000 < z < 186000):
                        continue
                    if min(math.hypot(x - px, z - pz) for px, pz in placed) < reach + 700:
                        continue
                    spots = list(around(x, z, reach))
                    if any(terrain(*p) in (6, 7, 14) for p in spots):
                        continue
                    link = min((nearest_on(x, z, road) for road in roads), key=lambda p: math.hypot(p[0] - x, p[1] - z))
                    gap = math.hypot(link[0] - x, link[1] - z)
                    if gap < (reach if kind in (AIR, FUEL) else 250):
                        continue  # no public road through the plant or the runway
                    wet = any(terrain(x + (link[0] - x) * t / 20, z + (link[1] - z) * t / 20) in (7, 14) for t in range(21))
                    level = [height(*p) for p in spots]
                    ahead = ((x / 100 - cx) * fx + (z / 100 - cz) * fz) / (fl * r / 100)
                    score = ahead * 8 - (max(level) - min(level)) * .5 - gap / 400 - wet * 30
                    if best is None or score > best[0]:
                        best = score, x, z, link, gap, max(level) - min(level), wet
            if not best:
                raise SystemExit(f"No room for {name}")
            _, x, z, link, gap, relief, wet = best
            placed.append((x, z))
            new_objects.append(f"TOWN {kind} {x:.0f} {z:.0f}")
            marks.append(f"1|{KIND[kind][0]}|{x / 100:.0f}|{z / 100:.0f}|{name}|{KIND[kind][1]}")
            print(f"{sector:2} {name:22} {x / 100:.0f},{z / 100:.0f} relief {relief:.0f} road {gap:.0f} m{' WET' if wet else ''}")
    old = (OUT / "landmarks.txt").read_text(encoding="utf-8").splitlines()
    if LM_MARK in old:
        old = old[:old.index(LM_MARK)]
    (OUT / "objects.txt").write_text("\n".join(lines + new_objects) + "\n", encoding="ascii", newline="\r\n")
    (OUT / "landmarks.txt").write_text("\n".join(old + marks) + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()

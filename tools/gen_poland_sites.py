"""Give every Poland sector its named second objectives.

Places each site on open, level ground 2 to 3 km from the sector, away from towns, links it to
the nearest road and adds it to objects.txt and landmarks.txt. Running it again gives the same
result.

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
            if not wet and gap < 4000:
                new_objects.append(f"ROAD 2 {x:.0f} {z:.0f} {link[0]:.0f} {link[1]:.0f}")
            marks.append(f"1|{KIND[kind][0]}|{x / 100:.0f}|{z / 100:.0f}|{name}|{KIND[kind][1]}")
            print(f"{sector:2} {name:22} {x / 100:.0f},{z / 100:.0f} relief {relief:.0f} road {gap:.0f} m{' WET' if wet else ''}")
    old = (OUT / "landmarks.txt").read_text(encoding="utf-8").splitlines()
    if LM_MARK in old:
        old = old[:old.index(LM_MARK)]
    (OUT / "objects.txt").write_text("\n".join(lines + new_objects) + "\n", encoding="ascii", newline="\r\n")
    (OUT / "landmarks.txt").write_text("\n".join(old + marks) + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()

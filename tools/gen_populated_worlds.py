#!/usr/bin/env python3
"""
M1 Tank Platoon II - Populated Campaign Worlds Generator v2 (gen_populated_worlds.py)

Reads each theater's stock objects.txt, height.dat, terrain.dat, campaign.dat, and
frontline DAT files, then generates an enriched VFS mod under mods/populated_worlds/
that places flat-terrain-verified villages, towns, desert oases (TOWN 9), strategic
airfields (TOWN 4), fortified SAM sites (TOWN 6), FOB/missile depots (TOWN 7),
industrial hubs (TOWN 8), and water-safe T-junction feeder roads along the actual
campaign battle corridors. Never modifies stock game files.
"""

import argparse
import hashlib
import math
import random
import struct
from pathlib import Path

WORLD_MAX_M = 192000
CELL_M = 750  # 256 * 750 = 192,000 m

DESERT_THEATERS = {"Iraq", "Egypt", "Lybia1", "Lybia2"}
FRONT_FILES = ["RED.DAT", "GREEN.DAT", "YELLOW.DAT", "BLUE.DAT"]


def read_height_terrain(wdir: Path) -> tuple[tuple[int, ...], tuple[int, ...]]:
    hd = (wdir / "height.dat").read_bytes()
    td = (wdir / "terrain.dat").read_bytes()
    hvals = struct.unpack_from("<65536I", hd, 0)
    # Each 16-bit entry holds two terrain class bytes (0..7; 6=forest, 7=water)
    tvals = tuple(td[i * 2] & 0x0F for i in range(65536))
    return hvals, tvals


def read_campaign_nodes(wdir: Path) -> list[tuple[int, int]]:
    camp_p = wdir / "campaign.dat"
    if not camp_p.is_file():
        return []
    b = camp_p.read_bytes()
    if len(b) < 0x640:
        return []
    nodes: list[tuple[int, int]] = []
    for fi, fname in enumerate(FRONT_FILES):
        # Case-insensitive lookup (Egypt has lowercase blue.dat)
        fmatch = None
        for child in wdir.iterdir():
            if child.name.lower() == fname.lower():
                fmatch = child
                break
        max_n = 50
        if fmatch and fmatch.is_file():
            fb = fmatch.read_bytes()
            if len(fb) >= 4:
                cnt = struct.unpack_from("<i", fb, 0)[0]
                if 1 <= cnt <= 50:
                    max_n = cnt
        base_off = fi * 0x190
        for ni in range(max_n):
            x, z = struct.unpack_from("<ii", b, base_off + ni * 8)
            if 2000 < x < WORLD_MAX_M - 2000 and 2000 < z < WORLD_MAX_M - 2000:
                nodes.append((x, z))
    return nodes


def is_site_valid(
    x: int,
    z: int,
    hvals: tuple[int, ...],
    tvals: tuple[int, ...],
    for_large: bool,
) -> bool:
    if x < 4500 or x > WORLD_MAX_M - 4500 or z < 4500 or z > WORLD_MAX_M - 4500:
        return False
    gx = min(255, max(0, x // CELL_M))
    gz = min(255, max(0, z // CELL_M))
    if gx < 2 or gx > 253 or gz < 2 or gz > 253:
        return False

    rad = 2 if for_large else 1
    hs = []
    for dz in range(-rad, rad + 1):
        for dx in range(-rad, rad + 1):
            idx = (gz + dz) * 256 + (gx + dx)
            t = tvals[idx]
            if t == 7:  # Water strictly forbidden
                return False
            if for_large and t == 6:  # No airfields / large compounds inside dense forest
                return False
            hs.append(hvals[idx])
    slope = max(hs) - min(hs)
    max_slope = 55 if for_large else 95
    return slope <= max_slope


def segment_crosses_water(
    x1: int, z1: int, x2: int, z2: int, tvals: tuple[int, ...]
) -> bool:
    dist = math.hypot(x2 - x1, z2 - z1)
    steps = max(4, int(dist // 250))
    for i in range(steps + 1):
        u = i / steps
        x = int(x1 + (x2 - x1) * u)
        z = int(z1 + (z2 - z1) * u)
        gx = min(255, max(0, x // CELL_M))
        gz = min(255, max(0, z // CELL_M))
        if tvals[gz * 256 + gx] == 7:
            return True
    return False


def closest_point_on_segment(
    px: int, pz: int, x1: int, z1: int, x2: int, z2: int
) -> tuple[int, int, float]:
    vx, vz = x2 - x1, z2 - z1
    seg2 = vx * vx + vz * vz
    if seg2 < 1:
        dx, dz = px - x1, pz - z1
        return x1, z1, float(dx * dx + dz * dz)
    t = ((px - x1) * vx + (pz - z1) * vz) / seg2
    t = max(0.0, min(1.0, t))
    cx = int(round(x1 + vx * t))
    cz = int(round(z1 + vz * t))
    dx, dz = px - cx, pz - cz
    return cx, cz, float(dx * dx + dz * dz)


def dist2(ax: int, az: int, bx: int, bz: int) -> int:
    dx = ax - bx
    dz = az - bz
    return dx * dx + dz * dz


def populate_world(wdir: Path, out_wdir: Path) -> dict:
    name = wdir.name
    stock_lines = (wdir / "objects.txt").read_text(errors="ignore").splitlines()
    hvals, tvals = read_height_terrain(wdir)

    towns: list[tuple[int, int, int]] = []  # (type, x, z)
    roads: list[tuple[int, int, int, int, int]] = []

    for line in stock_lines:
        p = line.strip().split()
        if len(p) >= 4 and p[0] == "TOWN":
            towns.append((int(p[1]), int(p[2]), int(p[3])))
        elif len(p) >= 6 and p[0] == "ROAD":
            t, x1, z1, x2, z2 = int(p[1]), int(p[2]), int(p[3]), int(p[4]), int(p[5])
            roads.append((t, x1, z1, x2, z2))

    stock_town_count = len(towns)
    stock_airbases = sum(1 for t, _, _ in towns if t == 4)

    seed = int.from_bytes(hashlib.sha256(f"m1tp2-pop-v2-{name}".encode()).digest()[:4], "little")
    rng = random.Random(seed)

    anchors = read_campaign_nodes(wdir)
    if len(anchors) < 20:
        for _, x1, z1, x2, z2 in roads:
            mx, mz = (x1 + x2) // 2, (z1 + z2) // 2
            if 4500 < mx < WORLD_MAX_M - 4500 and 4500 < mz < WORLD_MAX_M - 4500:
                anchors.append((mx, mz))
        for gx in range(24000, WORLD_MAX_M - 24000, 18000):
            for gz in range(24000, WORLD_MAX_M - 24000, 18000):
                anchors.append((gx, gz))

    is_desert = name in DESERT_THEATERS
    new_towns: list[tuple[int, int, int]] = []
    new_roads: list[tuple[int, int, int, int, int]] = []

    def nearest_town_d2(x: int, z: int, only_type: int = 0) -> int:
        best = 10**18
        for tt, tx, tz in towns:
            if only_type and tt != only_type:
                continue
            d = dist2(x, z, tx, tz)
            if d < best:
                best = d
        return best

    target_min_airbases = 6 if name not in ("NTC",) else 3
    min_town_sep = 2600 if is_desert or name == "NTC" else 2800
    min_airbase_sep = 14000
    min_mil_sep = 9500

    # Pass 1: Strategic Airbases (TOWN 4) near campaign corridors
    candidates = list(anchors)
    rng.shuffle(candidates)
    for ax, az in candidates:
        cur_ab = sum(1 for t, _, _ in towns if t == 4)
        if cur_ab >= max(target_min_airbases, stock_airbases + 4):
            break
        if nearest_town_d2(ax, az, only_type=4) < min_airbase_sep**2:
            continue
        for _ in range(18):
            ang = rng.uniform(0, math.tau)
            rad = rng.uniform(900, 3200)
            cx = int(ax + math.cos(ang) * rad)
            cz = int(az + math.sin(ang) * rad)
            if (
                nearest_town_d2(cx, cz) >= (min_town_sep * 1.25) ** 2
                and nearest_town_d2(cx, cz, only_type=4) >= min_airbase_sep**2
                and is_site_valid(cx, cz, hvals, tvals, for_large=True)
            ):
                towns.append((4, cx, cz))
                new_towns.append((4, cx, cz))
                break

    # Pass 2: Strategic Military & Industrial Compounds (TOWN 6 SAM, TOWN 7 FOB/Depot, TOWN 8 Industrial)
    # Placed along active campaign corridors so SEAD/Deep Strike/Industrial ops have authentic 3D landmarks
    mil_targets = [(6, 6 if name != "NTC" else 3), (7, 5 if name != "NTC" else 2), (8, 4 if name != "NTC" else 2)]
    for mtype, mcap in mil_targets:
        placed_m = 0
        rng.shuffle(candidates)
        for ax, az in candidates:
            if placed_m >= mcap:
                break
            if nearest_town_d2(ax, az, only_type=mtype) < min_mil_sep**2:
                continue
            for _ in range(18):
                ang = rng.uniform(0, math.tau)
                rad = rng.uniform(700, 2400)
                cx = int(ax + math.cos(ang) * rad)
                cz = int(az + math.sin(ang) * rad)
                if (
                    nearest_town_d2(cx, cz) >= min_town_sep**2
                    and nearest_town_d2(cx, cz, only_type=mtype) >= min_mil_sep**2
                    and is_site_valid(cx, cz, hvals, tvals, for_large=(mtype == 8))
                ):
                    towns.append((mtype, cx, cz))
                    new_towns.append((mtype, cx, cz))
                    placed_m += 1
                    break

    # Pass 3: Regional Villages, Towns & Desert Oases (TOWN 1/2/3/5/9) along every uncovered corridor node
    for ax, az in anchors:
        if nearest_town_d2(ax, az) < 2700**2:
            continue
        placed = False
        for _ in range(24):
            ang = rng.uniform(0, math.tau)
            rad = rng.uniform(650, 2100)
            cx = int(ax + math.cos(ang) * rad)
            cz = int(az + math.sin(ang) * rad)
            if nearest_town_d2(cx, cz) < min_town_sep**2:
                continue
            if not is_site_valid(cx, cz, hvals, tvals, for_large=False):
                continue

            r = rng.random()
            if is_desert:
                ttype = 9 if r < 0.32 else 5  # Mix Desert Oases/Checkpoints (9) and Desert Towns (5)
            else:
                ttype = 1 if r < 0.10 else (2 if r < 0.34 else 3)

            towns.append((ttype, cx, cz))
            new_towns.append((ttype, cx, cz))
            placed = True
            break
        if placed and len(new_towns) >= 165:
            break

    # Pass 4: Connect newly added landmarks to the nearest point on ANY road segment (true T-junctions, water-safe)
    all_roads = list(roads)
    for _, tx, tz in new_towns:
        best_pt = None
        best_d2 = float(4800**2)
        for _, rx1, rz1, rx2, rz2 in all_roads:
            cx, cz, d2 = closest_point_on_segment(tx, tz, rx1, rz1, rx2, rz2)
            if float(320**2) < d2 < best_d2:
                if not segment_crosses_water(tx, tz, cx, cz, tvals):
                    best_d2 = d2
                    best_pt = (cx, cz)
        if best_pt is not None:
            seg = (2, tx, tz, best_pt[0], best_pt[1])
            new_roads.append(seg)
            all_roads.append(seg)

    # Write output objects.txt preserving all stock lines verbatim
    out_wdir.mkdir(parents=True, exist_ok=True)
    out_lines = list(stock_lines)
    if out_lines and out_lines[-1].strip():
        out_lines.append("")
    out_lines.append("// --- M1TP2 Native Populated Worlds v2 additions ---")
    for t, x1, z1, x2, z2 in new_roads:
        out_lines.append(f"ROAD {t} {x1} {z1} {x2} {z2}")
    for t, x, z in new_towns:
        out_lines.append(f"TOWN {t} {x} {z}")
    (out_wdir / "objects.txt").write_text("\n".join(out_lines) + "\n", encoding="ascii")

    # Audit campaign node coverage before vs after
    camp_nodes = read_campaign_nodes(wdir)
    cov_after = sum(1 for nx, nz in camp_nodes if nearest_town_d2(nx, nz) <= 3500**2)
    water_hits = sum(
        1 for _, x, z in new_towns if tvals[(z // CELL_M) * 256 + (x // CELL_M)] == 7
    )
    by_type = {}
    for t, _, _ in new_towns:
        by_type[t] = by_type.get(t, 0) + 1

    return {
        "world": name,
        "stock_towns": stock_town_count,
        "added_towns": len(new_towns),
        "total_towns": len(towns),
        "airbases": sum(1 for t, _, _ in towns if t == 4),
        "sam_sites": by_type.get(6, 0),
        "fobs": by_type.get(7, 0),
        "industrial": by_type.get(8, 0),
        "oases": by_type.get(9, 0),
        "added_roads": len(new_roads),
        "camp_nodes": len(camp_nodes),
        "cov_after": cov_after,
        "water_hits": water_hits,
    }


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", required=True, help="Path to M1 Tank Platoon II game directory")
    ap.add_argument("--out", required=True, help="Output mod directory (e.g. mods_dist/populated_worlds)")
    args = ap.parse_args()

    game_dir = Path(args.game)
    out_dir = Path(args.out)
    world_root = game_dir / "World"
    if not world_root.is_dir():
        raise SystemExit(f"World directory not found: {world_root}")

    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "mod.txt").write_text(
        "name = Populated Campaign Worlds v2\n"
        "author = M1TP2 Native\n"
        "version = 2.0\n"
        "description = Populates campaign corridors across all 8 theaters with villages, desert oases, airfields, SAM sites, FOBs, industrial depots, and T-junction feeder roads.\n",
        encoding="ascii",
    )

    print(
        f"{'World':8s} {'Stock':>5s} {'Add':>4s} {'Tot':>4s} {'AB4':>3s} {'SAM6':>4s} "
        f"{'FOB7':>4s} {'IND8':>4s} {'OAS9':>4s} {'Rds+':>4s} {'Coverage':>12s} {'Wtr':>3s}"
    )
    print("-" * 76)
    for wdir in sorted(world_root.iterdir()):
        if not wdir.is_dir() or not (wdir / "objects.txt").is_file():
            continue
        r = populate_world(wdir, out_dir / "World" / wdir.name)
        pct = (100 * r["cov_after"] // r["camp_nodes"]) if r["camp_nodes"] else 0
        print(
            f"{r['world']:8s} {r['stock_towns']:5d} {r['added_towns']:4d} {r['total_towns']:4d} "
            f"{r['airbases']:3d} {r['sam_sites']:4d} {r['fobs']:4d} {r['industrial']:4d} "
            f"{r['oases']:4d} {r['added_roads']:4d} "
            f"{r['cov_after']:3d}/{r['camp_nodes']:3d} ({pct:2d}%) {r['water_hits']:3d}"
        )


if __name__ == "__main__":
    main()

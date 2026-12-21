"""Flesh out mods/populated_worlds/World/Iraq with compressed ODS cities,
Highway of Death / Saddam Line berm belts, SAM rings, oilfield clusters,
and named landmarks.txt (matching Poland's richness and exact file formats).

Usage:
    python tools/gen_iraq_ods.py --game-dir "D:\\GOG Games\\M1 Tank Platoon II"
"""
from __future__ import annotations

import argparse
import shutil
from pathlib import Path

WORLD_MIN_M = 2000
WORLD_MAX_M = 190000

# Additional TOWN entries (type, gx, gz) in 0..1920 grid (x100 = meters).
# Types: 4=Airfield, 5=Desert Town/District, 6=SAM Site, 7=Depot/FOB,
#        8=Industrial/Oilfield, 9=Oasis/Checkpoint, 10=Hull-Down Berm Line
EXTRA_TOWNS: list[tuple[int, int, int, str]] = [
    # --- Kuwait City (4-district coastal metropolis + port + depot + SAM) ---
    (5, 1662, 1582, "Kuwait City NW district"),
    (5, 1698, 1582, "Kuwait City NE district"),
    (5, 1662, 1612, "Kuwait City SW district"),
    (5, 1698, 1612, "Kuwait City SE district"),
    (8, 1718, 1598, "Kuwait Port & Fuel Pier"),
    (7, 1642, 1602, "Kuwait City Supply Depot"),
    (10, 1628, 1575, "Kuwait Western Berm Ring"),
    (10, 1632, 1622, "Kuwait Southern Berm Ring"),

    # --- Basra Refinery (multi-district northern city + oil/SAM bastion) ---
    (5, 1732, 176, "Basra West District"),
    (5, 1766, 178, "Basra East District"),
    (5, 1748, 212, "Basra South Suburb"),
    (7, 1714, 212, "Basra Rail & Fuel Depot"),
    (10, 1698, 194, "Basra Defensive Berm Line"),

    # --- Burgan Oilfield (sprawling burning oil complex + guard ring) ---
    (8, 1455, 1236, "Burgan Gathering North"),
    (8, 1490, 1266, "Burgan Gathering South"),
    (5, 1468, 1278, "Burgan Ops Compound"),
    (7, 1498, 1232, "Burgan Tank Farm"),
    (6, 1442, 1266, "Burgan AA/SAM Battery"),

    # --- Highway 80 & Mutla Ridge ("Highway of Death" corridor) ---
    (10, 742, 1340, "Mutla Ridge North Berm"),
    (10, 756, 1362, "Mutla Ridge South Berm"),
    (6, 868, 1358, "Highway 80 West SAM"),
    (9, 1020, 1384, "Highway 80 Milepost 40"),
    (10, 1140, 1408, "Highway 80 Ambush Berm"),
    (6, 1268, 1432, "Highway 80 East SAM"),
    (5, 1392, 1454, "Jahra Outskirts"),
    (10, 1416, 1480, "Jahra Berm Chokepoint"),

    # --- 73 Easting & Saddam Line ---
    (10, 728, 1052, "Saddam Line North Berm"),
    (10, 748, 1106, "Saddam Line South Berm"),
    (5, 788, 1068, "73 Easting Desert Hamlet"),
    (6, 822, 1044, "Tawakalna SAM Battery"),
    (10, 962, 968, "Ali Al-Salem Approach Berm"),

    # --- Rumaila North & Tallil Airbase ---
    (8, 1226, 428, "Rumaila Oil Gathering"),
    (5, 1268, 424, "Rumaila Ops Town"),
    (6, 1284, 466, "Tallil Approach SAM"),
    (10, 1252, 496, "Tallil Defensive Berm"),

    # --- Al-Wafra Field & Southern Coastal Belt ---
    (8, 956, 1624, "Wafra Oilfield Station"),
    (10, 898, 1588, "Wafra West Berm"),
    (6, 1098, 1610, "Wafra East SAM"),
    (5, 1336, 1592, "Mina Town"),
    (10, 566, 1640, "SAM Belt Trench Line"),
]

# Extra ROAD 1 (primary highway) segments linking ODS corridors (gx1, gz1, gx2, gz2).
EXTRA_ROADS: list[tuple[int, int, int, int, int]] = [
    # Highway 80: Al-Jaber -> Mutla Ridge -> Highway 80 -> Burgan / Kuwait City
    (1, 572, 1399, 719, 1328),
    (1, 719, 1328, 868, 1358),
    (1, 868, 1358, 1020, 1384),
    (1, 1020, 1384, 1140, 1408),
    (1, 1140, 1408, 1268, 1432),
    (1, 1268, 1432, 1437, 1463),
    (1, 1437, 1463, 1471, 1252),
    (1, 1437, 1463, 1642, 1602),
    (1, 1642, 1602, 1680, 1593),
    # Kuwait City ring & southern coast highway
    (2, 1662, 1582, 1698, 1582),
    (2, 1698, 1582, 1698, 1612),
    (2, 1698, 1612, 1662, 1612),
    (2, 1662, 1612, 1662, 1582),
    (1, 1680, 1593, 1718, 1598),
    (1, 934, 1602, 1098, 1610),
    (1, 1098, 1610, 1352, 1609),
    (1, 1352, 1609, 1642, 1602),
    # Basra <-> Safwan <-> Burgan north-south spine
    (1, 1749, 190, 1619, 611),
    (1, 1619, 611, 1471, 1252),
    # 73 Easting -> Ali Al-Salem
    (1, 762, 1079, 1019, 938),
    (2, 446, 949, 762, 1079),
    # Rumaila -> Tallil -> Basra
    (1, 1248, 445, 1305, 480),
    (1, 1305, 480, 1749, 190),
    # Southern SAM belt link
    (2, 334, 1586, 541, 1621),
    (2, 541, 1621, 934, 1602),
]

# Named landmarks matching tools/map_studio.py & src/landmarks.h format:
# tier|kind|gx|gz|name|bonus
LANDMARKS: list[str] = [
    "# M1TP2 Dynamic Campaign Landmarks & Major Cities - Iraq (Operation Desert Storm)",
    "# Format: tier|kind|gx|gz|name|bonus",
    "# tier: 1 = Notable Landmark, 2 = Key City / Hub, 3 = Major City",
    "# kind: city, crossing, airbase, sam, depot, industrial, ridge, monument",
    "# Compressed fun ODS layout anchored to populated World\\Iraq objects.txt",
    "# Edit visually anytime with:  python tools/map_studio.py",
    "3|city|1680|1593|Kuwait City|4-district coastal metropolis & SAM ring - decisive ODS victory target",
    "3|city|1749|190|Basra Refinery|3-district northern refinery & fuel nexus - +1 CP/day & req pts",
    "3|industrial|1471|1252|Burgan Oilfield|Major burning oilfield complex & tank farm - key fuel objective",
    "3|crossing|1437|1463|Highway 80|Highway of Death choke & SAM ambush - severs Iraqi retreat",
    "3|ridge|719|1328|Mutla Ridge|Commanding escarpment over Highway 80 - +1 CP/day & fires edge",
    "3|crossing|762|1079|73 Easting|Iconic desert tank battle & Saddam Line breach point",
    "2|airbase|1305|480|Tallil Airbase|Major Iraqi northern airbase - capture denies OPFOR jets",
    "2|airbase|1019|938|Ali Al-Salem|Central forward airbase & depot - capture boosts Coalition CAS",
    "2|airbase|572|1399|Al-Jaber Base|Coalition southern strike airbase & refinery hub",
    "2|airbase|934|1602|Al-Wafra Field|Southern desert airfield & oilfield station",
    "2|airbase|485|764|Al-Batin Ridge|Forward desert airstrip guarding KKMC axis",
    "2|airbase|728|141|Talil Approach|Northern staging airfield & depot approach",
    "2|depot|1248|445|Rumaila North|Oilfield gathering depot - northern logistics prize",
    "2|depot|1619|611|Safwan Depot|Strategic Iraq/Kuwait border supply depot",
    "2|depot|1352|1609|Mina Depot|Coastal supply hub feeding Kuwait City garrison",
    "2|depot|498|481|Al-Salman FOB|Coalition Left Hook western staging base",
    "2|depot|446|949|KKMC Staging|VII Corps main logistics & armor staging hub",
    "2|depot|443|1274|Hafar Staging|Fortified southern staging base & SAM cover",
    "2|ridge|541|1621|SAM Belt West|Fortified western SAM & berm defensive line",
    "2|town|334|1586|Khafji Base|Coastal border checkpoint anchoring southern flank",
    "1|sam|868|1358|Highway 80 W SAM|Forward AA/SAM site covering Highway 80 approach",
    "1|sam|1268|1432|Highway 80 E SAM|Eastern SAM ambush battery protecting Jahra",
    "1|sam|822|1044|Tawakalna SAM|Air defense umbrella over 73 Easting",
    "1|sam|1442|1266|Burgan AA Ring|Point-defense battery guarding Burgan oilfield",
    "1|sam|1098|1610|Wafra East SAM|Southern coastal SAM protecting Mina corridor",
    "1|sam|1284|466|Tallil SAM|Point-defense battery guarding Tallil runways",
    "1|industrial|1718|1598|Kuwait Fuel Pier|Coastal tanker terminal & oil storage tanks",
    "1|industrial|956|1624|Wafra Oilfield|Southern desert pumpjack & gathering station",
    "1|industrial|1226|428|Rumaila Oilfield|Northern Iraqi oilfield & pipeline head",
    "1|ridge|742|1340|Mutla Berm Line|Hull-down Iraqi revetment belt overlooking Mutla",
    "1|ridge|728|1052|Saddam Line N|Prepared tank berm line across 73 Easting",
]


def clamp_m(gx: int) -> int:
    return max(WORLD_MIN_M, min(WORLD_MAX_M, gx * 100))


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--game-dir", required=True)
    ap.add_argument("--backup-dir", default="")
    args = ap.parse_args()

    iraq_dir = Path(args.game_dir) / "mods" / "populated_worlds" / "World" / "Iraq"
    obj_path = iraq_dir / "objects.txt"
    lm_path = iraq_dir / "landmarks.txt"
    if not obj_path.is_file():
        raise SystemExit(f"Missing {obj_path}")

    if args.backup_dir:
        bdir = Path(args.backup_dir)
        bdir.mkdir(parents=True, exist_ok=True)
        bak = bdir / "objects.txt"
        if not bak.exists():
            shutil.copy2(obj_path, bak)
            print(f"Backed up original objects.txt -> {bak}")

    raw_lines = [l.rstrip("\r\n") for l in obj_path.read_text(encoding="ascii", errors="ignore").splitlines()]
    # Strip previous generated block so script is 100% idempotent.
    marker = "// --- ODS Iraq Expansion (gen_iraq_ods.py) ---"
    if marker in raw_lines:
        raw_lines = raw_lines[: raw_lines.index(marker)]
    while raw_lines and not raw_lines[-1].strip():
        raw_lines.pop()

    existing_towns = set()
    existing_roads = set()
    for l in raw_lines:
        p = l.split()
        if len(p) >= 4 and p[0] == "TOWN":
            existing_towns.add((int(p[1]), int(p[2]) // 100, int(p[3]) // 100))
        elif len(p) >= 6 and p[0] == "ROAD":
            existing_roads.add((int(p[1]), int(p[2]) // 100, int(p[3]) // 100, int(p[4]) // 100, int(p[5]) // 100))

    add_lines = ["", marker]
    towns_added = 0
    for t, gx, gz, note in EXTRA_TOWNS:
        if (t, gx, gz) in existing_towns:
            continue
        add_lines.append(f"TOWN {t} {clamp_m(gx)} {clamp_m(gz)}")
        towns_added += 1
    roads_added = 0
    for rtype, gx1, gz1, gx2, gz2 in EXTRA_ROADS:
        if (rtype, gx1, gz1, gx2, gz2) in existing_roads:
            continue
        add_lines.append(f"ROAD {rtype} {clamp_m(gx1)} {clamp_m(gz1)} {clamp_m(gx2)} {clamp_m(gz2)}")
        roads_added += 1

    obj_path.write_text("\n".join(raw_lines + add_lines) + "\n", encoding="ascii")
    lm_path.write_text("\n".join(LANDMARKS) + "\n", encoding="ascii")
    print(f"Updated {obj_path}: +{towns_added} towns/sites/berms, +{roads_added} highways/roads")
    print(f"Wrote   {lm_path}: {sum(1 for x in LANDMARKS if not x.startswith('#'))} named ODS landmarks")


if __name__ == "__main__":
    main()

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

# Additional TOWN entries in exact meters (type, x_m, z_m, note).
# Real M1TP2 multi-district cities (Poland Brest/Radom) pack districts ~120-350m apart!
# Types: 4=Airfield, 5=Desert Town/District, 6=SAM Site, 7=Depot/FOB,
#        8=Industrial/Oilfield, 9=Oasis/Checkpoint, 10=Hull-Down Berm Line
EXTRA_TOWNS: list[tuple[int, int, int, str]] = [
    # --- Kuwait City (dense ~1.0 x 0.8 km 3x3 urban core + fuel pier + depot + berms) ---
    (5, 167760, 159060, "Kuwait City NW block"),
    (5, 168000, 159060, "Kuwait City N block"),
    (5, 168240, 159060, "Kuwait City NE block"),
    (5, 167760, 159300, "Kuwait City W block"),
    (5, 168000, 159300, "Kuwait City central block"),
    (5, 168240, 159300, "Kuwait City E block"),
    (5, 167760, 159540, "Kuwait City SW block"),
    (5, 168000, 159540, "Kuwait City S block"),
    (5, 168240, 159540, "Kuwait City SE block"),
    (8, 168540, 159300, "Kuwait Port & Fuel Pier"),
    (7, 167460, 159340, "Kuwait City Supply Depot"),
    (10, 166950, 159080, "Kuwait Western Berm N"),
    (10, 166950, 159560, "Kuwait Western Berm S"),

    # --- Basra Refinery (dense ~0.8 x 0.6 km refinery city + fuel depot + berm) ---
    (5, 174660, 18760, "Basra NW District"),
    (5, 174900, 18760, "Basra N District"),
    (5, 175140, 18760, "Basra NE District"),
    (5, 174660, 19000, "Basra W District"),
    (5, 175140, 19000, "Basra E District"),
    (5, 174900, 19240, "Basra S Suburb"),
    (8, 175220, 19180, "Basra Petrochemical Plant"),
    (7, 174480, 19120, "Basra Rail & Fuel Depot"),
    (10, 173950, 19000, "Basra Defensive Berm Line"),

    # --- Burgan Oilfield (tight burning oil complex + tank farm + SAM guard) ---
    (8, 146840, 124940, "Burgan Gathering NW"),
    (8, 147360, 124960, "Burgan Gathering NE"),
    (8, 147120, 125480, "Burgan Gathering S"),
    (5, 146880, 125440, "Burgan Ops Compound"),
    (5, 147360, 125420, "Burgan Worker Quarters"),
    (7, 147460, 124680, "Burgan Tank Farm"),
    (6, 146450, 125250, "Burgan AA/SAM Battery"),

    # --- Highway 80 & Mutla Ridge ("Highway of Death" corridor) ---
    (10, 74200, 134000, "Mutla Ridge North Berm"),
    (10, 75600, 136200, "Mutla Ridge South Berm"),
    (6, 86800, 135800, "Highway 80 West SAM"),
    (9, 102000, 138400, "Highway 80 Milepost 40"),
    (10, 114000, 140800, "Highway 80 Ambush Berm"),
    (6, 126800, 143200, "Highway 80 East SAM"),
    (5, 143420, 146120, "Jahra Outskirts W"),
    (5, 143940, 146120, "Jahra Outskirts E"),
    (10, 142850, 146600, "Jahra Berm Chokepoint"),

    # --- 73 Easting & Saddam Line ---
    (10, 72800, 105200, "Saddam Line North Berm"),
    (10, 74800, 110600, "Saddam Line South Berm"),
    (5, 76460, 107780, "73 Easting Hamlet W"),
    (5, 76720, 107960, "73 Easting Hamlet E"),
    (6, 82200, 104400, "Tawakalna SAM Battery"),
    (10, 96200, 96800, "Ali Al-Salem Approach Berm"),

    # --- Rumaila North & Tallil Airbase ---
    (8, 124520, 44240, "Rumaila Oil Gathering"),
    (5, 125080, 44280, "Rumaila Ops Town"),
    (6, 128400, 46600, "Tallil Approach SAM"),
    (10, 125200, 49600, "Tallil Defensive Berm"),

    # --- Al-Wafra Field & Southern Coastal Belt ---
    (8, 93840, 160460, "Wafra Oilfield Station"),
    (10, 89800, 158800, "Wafra West Berm"),
    (6, 109800, 161000, "Wafra East SAM"),
    (5, 134980, 160720, "Mina Town W"),
    (5, 135480, 160760, "Mina Town E"),
    (10, 56600, 164000, "SAM Belt Trench Line"),
]

# Extra ROAD segments in exact meters (type, x1_m, z1_m, x2_m, z2_m).
EXTRA_ROADS: list[tuple[int, int, int, int, int]] = [
    # Highway 80: Al-Jaber -> Mutla Ridge -> Highway 80 -> Burgan / Kuwait City
    (1, 57200, 139900, 71900, 132800),
    (1, 71900, 132800, 86800, 135800),
    (1, 86800, 135800, 102000, 138400),
    (1, 102000, 138400, 114000, 140800),
    (1, 114000, 140800, 126800, 143200),
    (1, 126800, 143200, 143700, 146300),
    (1, 143700, 146300, 147100, 125200),
    (1, 143700, 146300, 167460, 159340),
    (1, 167460, 159340, 168000, 159300),
    # Kuwait City tight street grid (3x3 cross streets + fuel pier spur)
    (2, 167600, 159060, 168400, 159060),
    (2, 167600, 159300, 168400, 159300),
    (2, 167600, 159540, 168400, 159540),
    (2, 167760, 158900, 167760, 159700),
    (2, 168000, 158900, 168000, 159700),
    (2, 168240, 158900, 168240, 159700),
    (1, 168240, 159300, 168540, 159300),
    # Basra tight street grid
    (2, 174520, 18760, 175280, 18760),
    (2, 174520, 19000, 175280, 19000),
    (2, 174660, 18620, 174660, 19340),
    (2, 174900, 18620, 174900, 19340),
    (2, 175140, 18620, 175140, 19340),
    # Southern coastal highway
    (1, 93400, 160200, 109800, 161000),
    (1, 109800, 161000, 135200, 160900),
    (1, 135200, 160900, 167460, 159340),
    # Basra <-> Safwan <-> Burgan north-south spine
    (1, 174900, 19000, 161900, 61100),
    (1, 161900, 61100, 147100, 125200),
    # 73 Easting -> Ali Al-Salem
    (1, 76200, 107900, 101900, 93800),
    (2, 44600, 94900, 76200, 107900),
    # Rumaila -> Tallil -> Basra
    (1, 124800, 44500, 130500, 48000),
    (1, 130500, 48000, 174900, 19000),
    # Southern SAM belt link
    (2, 33400, 158600, 54100, 162100),
    (2, 54100, 162100, 93400, 160200),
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
    "3|city|1680|1593|Kuwait City|Dense 9-block coastal metropolis & SAM ring - decisive ODS victory target",
    "3|city|1749|190|Basra Refinery|Multi-block northern refinery & fuel nexus - +1 CP/day & req pts",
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
    "1|sam|1464|1252|Burgan AA Ring|Point-defense battery guarding Burgan oilfield",
    "1|sam|1098|1610|Wafra East SAM|Southern coastal SAM protecting Mina corridor",
    "1|sam|1284|466|Tallil SAM|Point-defense battery guarding Tallil runways",
    "1|industrial|1685|1593|Kuwait Fuel Pier|Coastal tanker terminal & oil storage tanks",
    "1|industrial|938|1605|Wafra Oilfield|Southern desert pumpjack & gathering station",
    "1|industrial|1245|442|Rumaila Oilfield|Northern Iraqi oilfield & pipeline head",
    "1|ridge|742|1340|Mutla Berm Line|Hull-down Iraqi revetment belt overlooking Mutla",
    "1|ridge|728|1052|Saddam Line N|Prepared tank berm line across 73 Easting",
]


def clamp_m(val: int) -> int:
    return max(WORLD_MIN_M, min(WORLD_MAX_M, val))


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
            existing_towns.add((int(p[1]), int(p[2]), int(p[3])))
        elif len(p) >= 6 and p[0] == "ROAD":
            existing_roads.add((int(p[1]), int(p[2]), int(p[3]), int(p[4]), int(p[5])))

    add_lines = ["", marker]
    towns_added = 0
    for t, xm, zm, note in EXTRA_TOWNS:
        key = (t, clamp_m(xm), clamp_m(zm))
        if key in existing_towns:
            continue
        add_lines.append(f"TOWN {key[0]} {key[1]} {key[2]}")
        towns_added += 1
    roads_added = 0
    for rtype, x1, z1, x2, z2 in EXTRA_ROADS:
        key = (rtype, clamp_m(x1), clamp_m(z1), clamp_m(x2), clamp_m(z2))
        if key in existing_roads:
            continue
        add_lines.append(f"ROAD {key[0]} {key[1]} {key[2]} {key[3]} {key[4]}")
        roads_added += 1

    obj_path.write_text("\n".join(raw_lines + add_lines) + "\n", encoding="ascii")
    lm_path.write_text("\n".join(LANDMARKS) + "\n", encoding="ascii")
    print(f"Updated {obj_path}: +{towns_added} towns/sites/berms, +{roads_added} highways/roads")
    print(f"Wrote   {lm_path}: {sum(1 for x in LANDMARKS if not x.startswith('#'))} named ODS landmarks")


if __name__ == "__main__":
    main()

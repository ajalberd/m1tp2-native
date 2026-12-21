"""Flesh out mods/populated_worlds/World/Iraq with compressed ODS cities,
Highway of Death / Saddam Line berm belts, SAM rings, oilfield clusters,
and named landmarks.txt calibrated to M1TP2's 10 km x 10 km battle boxes.

Design rules per 10 km battle box (+/-5 km around each sector center):
  - 0.0 - 0.6 km : Tight urban core (multi-block street grids like Poland Brest/Radom)
  - 1.2 - 2.2 km : Forward Saddam Line / hull-down berm belts (in BLUE's assault lane)
  - 2.0 - 3.2 km : Distinct secondary / raid objectives (Fuel Pier, SAM rings,
                   oilfield tank farms, logistics depots) -- far enough to maneuver
                   to as separate tactical objectives, close enough to fight inside
                   the same 10 km battle box.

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
# Types: 4=Airfield, 5=Desert Town/District, 6=SAM Site, 7=Depot/FOB,
#        8=Industrial/Oilfield, 9=Oasis/Checkpoint, 10=Hull-Down Berm Line
EXTRA_TOWNS: list[tuple[int, int, int, str]] = [
    # --- Kuwait City (168000, 159300) ---
    # 3x3 tight urban core (0..0.34 km)
    (5, 167760, 159060, "Kuwait City NW block"),
    (5, 168000, 159060, "Kuwait City N block"),
    (5, 168240, 159060, "Kuwait City NE block"),
    (5, 167760, 159300, "Kuwait City W block"),
    (5, 168000, 159300, "Kuwait City central block"),
    (5, 168240, 159300, "Kuwait City E block"),
    (5, 167760, 159540, "Kuwait City SW block"),
    (5, 168000, 159540, "Kuwait City S block"),
    (5, 168240, 159540, "Kuwait City SE block"),
    # Outer defensive berm ring (~1.6-1.8 km west of city)
    (10, 166400, 158800, "Kuwait Western Berm N"),
    (10, 166400, 159800, "Kuwait Western Berm S"),
    # Distinct secondary raid objectives (~2.3-2.6 km flank/east, inside 10 km box)
    (8, 170500, 159900, "Kuwait Fuel Pier (2.6 km ESE)"),
    (7, 166000, 160900, "Kuwait Supply Depot (2.6 km SW)"),

    # --- Basra Refinery (174900, 19000) ---
    # Dense 6-block refinery city (0..0.34 km)
    (5, 174660, 18760, "Basra NW District"),
    (5, 174900, 18760, "Basra N District"),
    (5, 175140, 18760, "Basra NE District"),
    (5, 174660, 19000, "Basra W District"),
    (5, 175140, 19000, "Basra E District"),
    (5, 174900, 19240, "Basra S Suburb"),
    # Defensive berm (~1.6 km W) + distinct Petrochemical / Rail Fuel Depot (~2.4 km)
    (10, 173300, 19000, "Basra Defensive Berm Line (1.6 km W)"),
    (8, 177100, 20000, "Basra Petrochemical Plant (2.4 km ESE)"),
    (7, 172900, 20600, "Basra Rail & Fuel Depot (2.6 km SW)"),

    # --- Burgan Oilfield (147100, 125200) ---
    # Core gathering complex (0..0.4 km) + Tank Farm & AA Ring at ~2.2-2.5 km
    (8, 146840, 124960, "Burgan Gathering NW"),
    (8, 147360, 124960, "Burgan Gathering NE"),
    (5, 146860, 125440, "Burgan Ops Compound"),
    (5, 147340, 125440, "Burgan Worker Quarters"),
    (10, 145500, 125200, "Burgan Western Berm (1.6 km W)"),
    (7, 149200, 123900, "Burgan Tank Farm (2.5 km ENE)"),
    (6, 145200, 126800, "Burgan AA Ring (2.5 km SW)"),

    # --- Mutla Ridge (71900, 132800) ---
    # Commanding ridge + Mutla Berm Line (1.7 km E) + Highway 80 W SAM (2.5 km ESE)
    (10, 73500, 132200, "Mutla Ridge North Berm (1.7 km E)"),
    (10, 73600, 133500, "Mutla Ridge South Berm (1.8 km ESE)"),
    (6, 74200, 133900, "Highway 80 W SAM (2.5 km ESE)"),
    (9, 70200, 133600, "Mutla Checkpoint West (1.9 km WSW)"),

    # --- Highway 80 / Jahra (143700, 146300) ---
    # Tight Jahra outskirts + berm chokepoint (1.6 km W) + E SAM (2.4 km NW) + Milepost 40 (2.5 km W)
    (5, 143460, 146120, "Jahra Outskirts W"),
    (5, 143940, 146120, "Jahra Outskirts E"),
    (10, 142100, 146500, "Jahra Berm Chokepoint (1.6 km W)"),
    (6, 141800, 144800, "Highway 80 E SAM (2.4 km NW)"),
    (9, 141200, 146100, "Highway 80 Milepost 40 (2.5 km W)"),

    # --- 73 Easting (76200, 107900) ---
    # Tight desert hamlet + Saddam Line berms (1.6 km E) + Tawakalna SAM (2.6 km NE)
    (5, 76060, 107780, "73 Easting Hamlet W"),
    (5, 76340, 107960, "73 Easting Hamlet E"),
    (10, 77700, 107200, "Saddam Line North Berm (1.7 km ENE)"),
    (10, 77700, 108600, "Saddam Line South Berm (1.7 km ESE)"),
    (6, 78300, 106300, "Tawakalna SAM (2.6 km NE)"),

    # --- Ali Al-Salem (101900, 93800) ---
    (10, 100200, 94100, "Ali Al-Salem Approach Berm (1.7 km W)"),
    (6, 103900, 92200, "Ali Al-Salem SAM (2.6 km NE)"),

    # --- Rumaila North (124800, 44500) & Tallil Airbase (130500, 48000) ---
    (5, 124960, 44360, "Rumaila Ops Town"),
    (8, 122600, 43900, "Rumaila Oilfield (2.3 km WNW)"),
    (6, 128400, 46600, "Tallil SAM (2.5 km WNW)"),
    (10, 128800, 48600, "Tallil Defensive Berm (1.8 km WSW)"),

    # --- Al-Wafra Field (93400, 160200), Mina Depot (135200, 160900) & SAM Belt West (54100, 162100) ---
    (8, 95400, 161400, "Wafra Oilfield (2.3 km ESE)"),
    (10, 91800, 159900, "Wafra West Berm (1.6 km W)"),
    (6, 95500, 158800, "Wafra East SAM (2.5 km NE)"),
    (5, 134980, 160720, "Mina Town W"),
    (5, 135420, 160760, "Mina Town E"),
    (10, 133500, 160900, "Mina West Berm (1.7 km W)"),
    (10, 55800, 162300, "SAM Belt Trench Line (1.7 km E)"),
]

# Extra ROAD segments in exact meters (type, x1_m, z1_m, x2_m, z2_m).
EXTRA_ROADS: list[tuple[int, int, int, int, int]] = [
    # Highway 80: Al-Jaber -> Mutla Ridge -> Highway 80 -> Burgan / Kuwait City
    (1, 57200, 139900, 71900, 132800),
    (1, 71900, 132800, 74200, 133900),
    (1, 74200, 133900, 108000, 140000),
    (1, 108000, 140000, 141200, 146100),
    (1, 141200, 146100, 143700, 146300),
    (1, 143700, 146300, 147100, 125200),
    (1, 143700, 146300, 166000, 160900),
    (1, 166000, 160900, 168000, 159300),
    # Kuwait City tight street grid + causeway to Kuwait Fuel Pier (2.6 km ESE)
    (2, 167600, 159060, 168400, 159060),
    (2, 167600, 159300, 168400, 159300),
    (2, 167600, 159540, 168400, 159540),
    (2, 167760, 158900, 167760, 159700),
    (2, 168000, 158900, 168000, 159700),
    (2, 168240, 158900, 168240, 159700),
    (1, 168240, 159300, 170500, 159900),
    # Basra tight street grid + spurs to Petrochemical Plant & Rail Depot
    (2, 174520, 18760, 175280, 18760),
    (2, 174520, 19000, 175280, 19000),
    (2, 174660, 18620, 174660, 19340),
    (2, 174900, 18620, 174900, 19340),
    (2, 175140, 18620, 175140, 19340),
    (1, 175140, 19000, 177100, 20000),
    (2, 174660, 19000, 172900, 20600),
    # Burgan service spurs
    (2, 147100, 125200, 149200, 123900),
    (2, 147100, 125200, 145200, 126800),
    # Southern coastal highway
    (1, 93400, 160200, 95400, 161400),
    (1, 95400, 161400, 135200, 160900),
    (1, 135200, 160900, 166000, 160900),
    # Basra <-> Safwan <-> Burgan north-south spine
    (1, 174900, 19000, 161900, 61100),
    (1, 161900, 61100, 147100, 125200),
    # 73 Easting -> Ali Al-Salem
    (1, 76200, 107900, 101900, 93800),
    (2, 44600, 94900, 76200, 107900),
    # Rumaila -> Tallil -> Basra
    (1, 122600, 43900, 124800, 44500),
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
    "# Calibrated to 10 km battle boxes (secondary targets 2.0-3.0 km from sector centers)",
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
    # Tier-1 secondary/raid targets (all 1.6-2.6 km from their sector center -> inside 10 km battle box!)
    "1|industrial|1705|1599|Kuwait Fuel Pier|Coastal tanker terminal 2.6 km ESE of Kuwait City - prime fuel raid target",
    "1|depot|1660|1609|Kuwait Depot|Southern supply depot 2.6 km SW of Kuwait City",
    "1|industrial|1771|200|Basra Petrochem|Petrochemical complex 2.4 km ESE of Basra Refinery",
    "1|depot|1492|1239|Burgan Tank Farm|Oil tank farm 2.5 km ENE of Burgan Oilfield",
    "1|sam|1452|1268|Burgan AA Ring|Point-defense SAM battery 2.5 km SW of Burgan Oilfield",
    "1|sam|742|1339|Highway 80 W SAM|Forward SAM site 2.5 km ESE of Mutla Ridge",
    "1|ridge|735|1322|Mutla Berm Line|Hull-down Iraqi revetment belt 1.7 km E of Mutla Ridge",
    "1|sam|1418|1448|Highway 80 E SAM|Eastern SAM ambush battery 2.4 km NW of Highway 80 / Jahra",
    "1|sam|783|1063|Tawakalna SAM|Air defense battery 2.6 km NE of 73 Easting",
    "1|ridge|777|1072|Saddam Line N|Prepared tank berm line 1.7 km E of 73 Easting",
    "1|sam|1039|922|Ali Al-Salem SAM|Airbase defense battery 2.6 km NE of Ali Al-Salem",
    "1|sam|1284|466|Tallil SAM|Point-defense battery 2.5 km WNW of Tallil runways",
    "1|industrial|1226|439|Rumaila Oilfield|Northern Iraqi oilfield & pipeline head 2.3 km WNW of Rumaila",
    "1|industrial|954|1614|Wafra Oilfield|Southern desert pumpjack station 2.3 km ESE of Al-Wafra Field",
    "1|sam|955|1588|Wafra East SAM|Airfield SAM cover 2.5 km NE of Al-Wafra Field",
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

# M1 Tank Platoon II — Dynamic Campaign Enhancement Design & Reverse-Engineering Notes

This document records all verified binary structures, world formats, platoon tables, and design decisions for upgrading M1TP2's dynamic campaign from sparse field engagements into varied, populated combined-arms operations.

> The XCOM-style strategic campaign design lives in [DYNAMIC_CAMPAIGN.md](DYNAMIC_CAMPAIGN.md).

---

## 1. Root Cause Findings (Why the Stock Campaign Feels Sparse & Missing Units)

### 1.1 Unused / Premade-Only Units in the Stock Campaign
Verified directly from `M1TP2.exe` v1.2's 108-entry **Platoon Table** (`0x4847E0`, stride `52` bytes, name pointer at `+48`) and cross-referenced against all premade missions (`BATTLES\*\*.txt`) and all 21 campaign battle templates (`Campaign\op_btl_1..7[m|l].dat`, `Campaign\us_btl_1..6[m|l].dat`):

| Platoon ID | Name | Composition (Unit IDs) | Premade `BATTLES\` Usage | Stock Dynamic Campaign Usage |
|---:|---|---|---|---:|
| `31` | `MBT PLT` | 4× Challenger II (`51`) | 1 (`nato/STICK.TXT`) | Never |
| `32` | `IFV PLT` | 4× Warrior II (`52`) | 1 (`nato/STICK.TXT`) | Never |
| `33` | `MBT PLT` | 4× Leopard 2A5 (`53`) | 1 (`nato/BLACKHORSE.txt`) | Never |
| `34` | `IFV PLT` | 4× Marder II (`54`) | 1 (`nato/BLACKHORSE.txt`) | Never |
| `67` | `SRBM BTY` | 4× SRBM TEL (`46`) | 1 (`player/HEAVY.txt`) | Never |
| `70` | `SAM BTY` | 5× SA-3 (`24`) | 3 (`gulf/HIGH8.TXT`, `nato/STICK.TXT`, `player/FIRE.txt`) | Never |
| `71` | `SAM HQ` | 1× MT-LB TOC (`37`) + 2× P15 Flat Face (`25`) | 1 (`player/Offense.txt`) | Never |
| `74` | `MLRS BTY` | 5× BM9A52 MLRS (`47`) | 0 (completely unused) | Never |
| `75` | `MLRS BTY` | 5× BM-24 MLRS (`48`) | 1 (`player/nightmoves.txt`) | Never |
| `105` | `AAA` | ZPU-23 AAA (`26`) | 0 (completely unused) | Never |

Stock `Campaign\op_btl_*.dat` templates only roll standard maneuver forces (MBTs, BMP/BTR mech infantry, BRDM recon, SPG artillery, SU-25 CAS) and never spawn SAM sites, SRBM batteries, MLRS batteries, ZPU-23 nests, or NATO coalition armor.

### 1.2 Why Theater Worlds Feel Empty
Each theater in `World\<theater>\` covers a **192 km × 192 km** world (`256 × 256` height/terrain cells at **750 m per cell**), and all man-made landmarks are defined in plain-text `objects.txt` via just two directives:
- `ROAD <type 1|2> <x1> <z1> <x2> <z2>` (coordinates in meters)
- `TOWN <type 1..5> <x> <z>` (coordinates in meters)

Stock `TOWN` counts per theater across 36,864 km²:

| Theater | Stock `ROAD`s | Stock `TOWN`s | `TOWN` Types Used | Campaign Front Nodes |
|---|---:|---:|---|---:|
| `NTC` | 35 | **5** | `{1:1, 2:3, 4:1}` | 4 fronts |
| `Lybia1` | 43 | **11** | `{4:1, 5:10}` | Single battles |
| `Iraq` | 96 | **19** | `{4:4, 5:15}` | 97 nodes (4 fronts) |
| `Egypt` | 50 | **20** | `{4:3, 5:17}` | 79 nodes (4 fronts) |
| `Lybia2` | 104 | **22** | `{4:?, 5:?}` | Single battles |
| `Mold` | 207 | **134** | `{1, 2, 3, 4}` | 4 fronts |
| `Vlad` | 227 | **241** | `{1, 2, 3, 4}` | 4 fronts |
| `Poland` | 276 | **377** | `{1:53, 2:38, 3:284, 4:2}` | 109 nodes (4 fronts) |

Because a single tactical battle loads only a ~6–8 km sector around the active front node, ~80% of dynamic campaign battles in Iraq, Egypt, Libya, and NTC land in completely empty terrain with zero villages, compounds, or airfields in sight.

---

## 2. Verified Binary Addresses & File Formats (`M1TP2.exe` v1.2)

### 2.1 World & Object Loading
- **`objects.txt` parser**: `0x40C4E4` opens `World\<theater>\objects.txt` via `CrtFopen` (`0x45C560` — already hooked by `src/vfs_mod.cpp`!).
  - `ROAD` (`0x40C54C`): shifts `(x1, z1, x2, z2)` left by `8` (fixed-point `256 = 1 m`) and calls `AddRoad` (`0x444F40`).
  - `TOWN` (`0x40C5B5`): shifts `(x, z)` left by `8` and calls `AddTown` (`0x445BE0`).
- **`AddTown(x256, z256, type)` (`0x445BE0`)**:
  - **Bounding-box culled**: Only inserts towns falling inside the active battlefield rectangle `[0x4B0134..0x4B0138]` (X) × `[0x4B013C..0x4B0140]` (Z). Thus adding hundreds of `TOWN` entries across a 192 km world never overflows the per-battle town list (`0x4B01CC` / `0x671610`).
  - **5-way jump table (`0x445C4E`)**:
    - `TOWN 1` (`0x445040`): European Large Town / City (apartments, roads, towers)
    - `TOWN 2` (`0x4452F0`): European Medium Town
    - `TOWN 3` (`0x4455C0`): European Village / Farm cluster (barns, houses)
    - `TOWN 4` (`0x4457A0`): **Airbase / Airfield** — draws twin parallel runways + taxiways (`AddRoad`) and places hangars (`abhng_1`), airbase buildings (`abbld_1`), and control tower (`atow_1`)
    - `TOWN 5` (`0x445910`): Desert Town / Compound (Middle East / North Africa theaters: Iraq, Egypt, Libya)
- **Static structure `.3dz` inventory already in `3dz.cat`**:
  - Airbase: `abbld_1.3dz`, `abhng_1.3dz`, `atow_1w.3dz`
  - Urban/Rural: `apts_1.3dz`, `barn_1..5.3dz`, `tower_1.3dz`, `radio_1.3dz`
  - Military: `tent_1.3dz`, `emp_1.3dz`, `emp_2.3dz`

### 2.2 Terrain, Elevation & Campaign Front Nodes
- **`height.dat`** (`262,144` bytes): `256 × 256` little-endian `uint32_t` elevations (`750 m` per grid cell across `0..192,000 m`).
- **`terrain.dat`** (`131,072` bytes): `256 × 256` pairs of `uint8_t` terrain class IDs (`0..7` matching `Tiles.txt` `RP:` groups):
  - `0..5`: open grass, fields, sand, scrub, rock
  - `6` (`0x0606 = 1542`): **Forest** (avoid placing airbases here; small villages only on clearings)
  - `7` (`0x0707 = 1799`): **Water** (strictly forbidden for any `TOWN` placement!)
- **`campaign.dat`** (`11,840` bytes): Stores the 4 campaign frontlines at exact byte offsets:
  - Front 0 (`RED`): `0x0000` (up to 50 × `(int32 x_m, int32 z_m)` pairs, `0x190` bytes)
  - Front 1 (`GREEN`): `0x0190`
  - Front 2 (`YELLOW`): `0x0320`
  - Front 3 (`BLUE`): `0x04B0`
- **Front files (`RED.DAT`, `GREEN.DAT`, `YELLOW.DAT`, `BLUE.DAT`)**: First `int32` is the exact active node count for that front.

### 2.3 Dynamic Campaign `Game\battle.txt` Pipeline
- **`0x43D180` (`WriteCampaignBattleTxt`)**:
  - Opens `game\battle.txt` (`VA 0x4692D4`) via `CrtFopen("game\\battle.txt", "wt")` (`0x45C560`).
  - Writes `BATTLEFIELD: <world> <bx> <bz> 0 <time> <wx> <vis>` (`0x43CB60`).
  - **Coordinate scale**: `battle.txt` `(bx, bz)` are in **100-meter units** (`x_meters = bx * 100`, `z_meters = bz * 100`). Verified via `KWTAP.TXT` (`lybia1 1030 1060`, objective `1018 1043` = `TOWN 4 102000 104062` in `Lybia1\objects.txt`).
  - Writes `ENGAGEMENT: BLUE/RED ...`, `OBJECTIVE: BLUE/RED <type> <ox> <oz>` (`0x43CBF7` / `0x43CF37`), `PLATOON: <pid> <x> <z> <hdg> <form> <destX> <destZ> <side> <slot>`, `SUPPORT: ...`, and `LOGIC: ...`.
- **3D Sim Battle Loader (`0x403A49`, `0x422ECA`, `0x452330`)**:
  - Opens `game\battle.txt` for reading via `CrtFopen` (`0x45C560` — already hooked in `src/vfs_mod.cpp`!).

---

## 3. Architecture of the Two-Layer Enhancement

### Layer 1: Populated Campaign Worlds (`tools/gen_populated_worlds.py` → `mods\populated_worlds\`)
- Deterministic Python generator that reads every theater's stock `objects.txt`, `height.dat`, `terrain.dat`, `campaign.dat`, and front `*.DAT` files.
- Keeps 100% of stock `ROAD` and `TOWN` entries intact, then populates sparse battle corridors along all 4 campaign frontlines and major road junctions:
  - **Safety rules**: Never places a `TOWN` on water (`terrain == 7`), never on steep cliffs (checks 3×3 elevation delta in `height.dat`), never overlapping existing towns (minimum spacing `>= 2,400 m`, airbases `>= 12,000 m`), and matches regional style (`TOWN 5` for Iraq/Egypt/Libya desert theaters, `TOWN 1/2/3` for Poland/Moldova/Vladivostok/NTC, plus strategic `TOWN 4` airfields along key front sectors!).
  - Adds short connecting feeder roads (`ROAD 2`) from newly placed towns/airfields to nearby highway segments when within 4 km so towns feel integrated into the road network.
- Output lives cleanly in `mods\populated_worlds\World\<theater>\objects.txt` (with `mod.txt`), loaded automatically by `m1tp2-native`'s VFS with zero stock file edits!

### Layer 2: Dynamic Campaign Mission Director (`src/campaign_director.h` / `src/campaign_director.cpp`)
- Controlled by a new persistent config toggle `EnhancedCampaignMissions = 1` in `m1tp2_recomp.ini`, exposed in both the **Launcher** (`Runtime & Campaign`) and the **F12 In-Game Overlay**.
- Hooks cleanly into `Hook_CrtFopen` (`src/vfs_mod.cpp`):
  - Only activates during an active dynamic campaign (`CampaignIsActive()` — never alters premade single battles or training!).
  - Detects when `M1TP2.exe` writes `game\battle.txt` (`mode` contains `w`), then on the first subsequent read (`mode[0] == 'r'`), parses `game\battle.txt`, selects a tactical operation, writes `game\m1tp2_director_battle.txt`, and redirects reads of that battle to it.
- **Operation Roster** (cycled deterministically with campaign battle count + theater so variety is guaranteed and no two consecutive missions repeat):
  1. **SEAD: SA-3 SAM Site Strike** — Places an **SA-3 Battery (`P[70]`)**, **P15 Flat Face Radar HQ (`P[71]`)**, and **ZPU-23 AAA (`P[105]`)** in a fortified objective cluster with an `OBJECTIVE_ONEKRADIUS` target right on the SAM site, plus an armored screening force.
  2. **Deep Strike: SRBM / MLRS Battery Raid** — Places an **SRBM TEL Battery (`P[67]`)** and **BM9A52 (`P[74]`) / BM-24 (`P[75]`) MLRS** in the enemy rear objective zone guarded by mech infantry and mobile AA.
  3. **Airfield Assault / Defense** — Checks the theater's `objects.txt` (including VFS `mods\populated_worlds`) for a nearby `TOWN 4` airbase (within ~12 km of the battle sector); if found, snaps the `BATTLEFIELD` center and `OBJECTIVE_ONEKRADIUS` right onto the airfield, garrisoning it with infantry, ZPU-23/2S6 air defense, and armor!
  4. **Town / Crossroads Strongpoint** — Snaps the battle sector onto the nearest populated `TOWN` cluster within ~8 km and sets an `OBJECTIVE_ONEKRADIUS` capture/defend point right in the town with dismounted infantry (`P[98]`) and ATGM/IFV defenders.
  5. **Coalition Armor Operations** (Poland / Moldova / Iraq / Egypt) — Injects an allied **Challenger II (`P[31]`) + Warrior II (`P[32]`)** or **Leopard 2A5 (`P[33]`) + Marder II (`P[34]`)** platoon fighting alongside your M1A2 platoon!
  6. **Standard Combined-Arms Battle** (~25% of battles remain classic dynamic maneuver battles, still benefiting from the populated terrain & occasional allied/AAA spice).
- **Live Tactical HUD Banner**: Displays the active Special Operation name & primary target summary inside the Campaign Intel sidebar and F12 overlay (and logs full platoon/coordinate details to `m1tp2_recomp.log`).

---

## 4. Implementation & Verification Log

- [x] Reverse-engineered `PlatoonTable` (`0x4847E0`), `AddTown` (`0x445BE0`), `TOWN 1..5`, `terrain.dat`, `height.dat`, `campaign.dat`, and `WriteCampaignBattleTxt` (`0x43D180`).
- [x] Fixed TacRef duplicate `"ALL"` button ImGui ID conflict (`PushID("tac_side")` / `PushID("tac_sub")` in `src/launcher_desk.h`).
- [x] Implemented `tools/gen_populated_worlds.py` and generated `mods_dist/populated_worlds/` (bundled into `mods\populated_worlds\` by `package_release.ps1`):

| World | Stock `TOWN`s | Added | Total | Airbases (`TOWN 4`) | Feeder Roads+ | Campaign Corridor Coverage | Water Errors |
|---|---:|---:|---:|---:|---:|---:|---:|
| Egypt | 20 | +63 | 83 | 7 | +7 | 77 / 79 (97%) | 0 |
| Iraq | 19 | +66 | 85 | 8 | +22 | 84 / 97 (87%) | 0 |
| Lybia1 | 11 | +39 | 50 | 6 | +6 | 41 / 45 (91%) | 0 |
| Lybia2 | 22 | +44 | 66 | 7 | +7 | 54 / 64 (84%) | 0 |
| Mold | 134 | +32 | 166 | 2 | +24 | 75 / 107 (70%) | 0 |
| NTC | 5 | +50 | 55 | 3 | +4 | 50 / 58 (86%) | 0 |
| Poland | 377 | +39 | 416 | 6 | +20 | 105 / 108 (97%) | 0 |
| Vlad | 241 | +45 | 286 | 13 | +27 | 98 / 117 (84%) | 0 |

- [x] Implemented `src/campaign_director.h` & `src/campaign_director.cpp` and wired into `vfs_mod.cpp` (`Hook_CrtFopen`), `campaign_hud.cpp` (`CampaignIsActive`), `overlay_ui.cpp` (Campaign Intel op readout + F12 toggle), `common.h` / `core_main.cpp` (`EnhancedCampaignMissions` INI option), `m1tp2_launcher.cpp` (Quick Launch toggle), `build.ps1`, and `package_release.ps1`.
- [x] Verified clean 32-bit x86 build (`m1tp2_recomp.dll`, `ddraw.dll`, `m1tp2_native.exe`), packaged v0.5.0 installer & portable zip (17 payload files including `mods\populated_worlds\`), and deployed to `D:\Games\M1 Tank Platoon II`:
  - **Director Unit Test** (6 consecutive dynamic campaign battles on Poland): cycled cleanly across `Op #4 (URBAN / VILLAGE STRONGPOINT)` `[shift +16,-4]`, `Op #0 (MANEUVER ENGAGEMENT)` (stock fallback), `Op #1 (SEAD: SA-3 SAM SITE STRIKE)`, `Op #3 (AIRFIELD ASSAULT & SEIZURE)` `[shift +37,+17]`, `Op #4`, and `Op #5 (COALITION ARMOR TASK FORCE)` — emitting valid `OBJECTIVE: BLUE OBJECTIVE_ONEKRADIUS`, `PLATOON: 33` (Leopard 2A5), and `PLATOON: 70` (SA-3 SAM Battery) directives.
  - **UI Smoke Verification**: Verified both `build\ui-smoke\main_v2.png` (`Enhanced Campaign Ops` checkbox fits cleanly with zero scrollbar) and `build\ui-smoke\tacref_v2.png` (both `ALL` buttons active simultaneously with zero Dear ImGui ID conflicts).
  - **Deployed VFS Mod**: Verified all 9 files installed to `D:\Games\M1 Tank Platoon II\mods\populated_worlds\` (`mod.txt` + all 8 `World\<theater>\objects.txt`) with zero modifications to stock `World\` files.
  - **v0.5.0 Release Artifacts (`dist\SHA256SUMS.txt`)**:
    - `M1TP2-Native-Setup-v0.5.0.exe`: `41518462bec53a84ace0d41705719c8a8b497609be4764223c16a78c18c17799`
    - `M1TP2-Native-v0.5.0-portable.zip`: `aef27ed4e5094a60f6b207773a21e240879f01f3c4868527229272b0dd549106`

---

## 5. Phase 2 Deepening — Verified `BuildingTable` (`0x46CCB8`) & Next-Level Roadmap

### 5.1 Newly Discovered Static Building Engine Internals (`M1TP2.exe` v1.2)
- **`SpawnBuilding(int bldgId, int x256, int z256, int heading)`** at **`0x441E10`** (`__cdecl`, 4 `int32` args) — called by all 5 `TOWN` generators (`0x445040..0x445BE0`).
- **`BuildingTable[69]`** at **`0x46CCB8`** (stride `60` bytes; `sizeX/Y/Z` in `256=1m` at `+0/+4/+8`, `modelId` at `+20` indexing `ModelTable` at `0x4EADF0`):
  - **Unused Military / Fortification Assets already in `3dz.cat`**:
    - `bldg[42 / 0x2a]` = `emp_1.3dz` (`10.6 × 1.8 × 4.2 m`) — Heavy earthen berm / tank & SAM revetment
    - `bldg[43 / 0x2b]` = `emp_2.3dz` (`6.1 × 1.0 × 2.4 m`) — Sandbag / AAA gun pit
    - `bldg[27 / 0x1b]` = `tent_1.3dz` (`6.2 × 6.3 × 4.0 m`) — Camo military command tent
    - `bldg[51 / 0x33]` = `radio_1.3dz` — Tall lattice radio communications tower
    - `bldg[53 / 0x35]` = `micro_1.3dz` — Tall lattice microwave / radar dish tower
  - **Industrial & Airbase Assets**:
    - `bldg[19 / 0x13]` = `ware_1.3dz` (`21.6 × 18.0 × 4.0 m`) — Industrial / ammo warehouse
    - `bldg[20 / 0x14]` = `garag_1.3dz` (`10.4 × 6.4 × 3.6 m`) — Motor pool / garage
    - `bldg[21..23]` = `off_1.3dz` / `off_2.3dz` (`19.4 × 7.2 × 11.7 m`) — HQ / admin blocks
    - `bldg[24 / 0x18]` = `silo_1.3dz` (`5.5 × 9.4 × 4.6 m`) — Fuel / grain silo
    - `bldg[25 / 0x19]` = `tower_1.3dz` (`13.7 × 10.7 × 12.2 m`) — Watch / water tower
    - `bldg[37 / 0x25]` = `abhng_1.3dz`, `bldg[38 / 0x26]` = `abtwr_1.3dz`, `bldg[40 / 0x28]` = `abbld_1.3dz` — Airbase hangar, control tower, ops building
  - **Regional & Foliage Assets**:
    - `bldg[29..33]` = `mehos_1..4.3dz` (Middle East desert compounds), `bldg[63..64]` = `palm_1..2.3dz` (desert oasis palms), `bldg[0..15]` = European houses, apartments, barns, stone halls, sheds.

### 5.2 Phase 2 Implementation & Verification (Completed)
- [x] **Layer 1 v2 — Native `AddTown` (`0x40C5EB` -> `0x445BE0`) & `PostObjectsLoad` (`0x40C612` -> `0x445EE0`) Hooks**:
  - Implemented `CampaignDirectorInstallHooks()` in `src/campaign_director.cpp` (wired in `src/core_main.cpp`) with exact 5-byte opcode validation.
  - Builds **`TOWN 6`** (Fortified SA-3 SAM Site — 5× `emp_1` star ring, ring road, `micro_1` + `radio_1`, 2× `tent_1`, 2× `emp_2`), **`TOWN 7`** (FOB / Missile & Supply Depot), **`TOWN 8`** (Industrial / Fuel Complex), **`TOWN 9`** (Desert Oasis & Roadblock Checkpoint), and **`TOWN 10`** (Dynamic Defensive Hull-Down Berm Line) natively via `AddRoad` (`0x444F40`) + `SpawnBuilding` (`0x441E10`).
  - Upgraded `tools/gen_populated_worlds.py` to v2 with water-safe segment-projected T-junction feeder roads and strategic `TOWN 6..9` distribution across all 8 theaters (0 water errors):

| World | Stock | Added | Total | AB4 | SAM6 | FOB7 | IND8 | OAS9 | Roads+ | Campaign Coverage | Water Errors |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Egypt | 20 | +71 | 91 | 7 | 6 | 5 | 4 | 17 | +17 | 79 / 79 (100%) | 0 |
| Iraq | 19 | +70 | 89 | 8 | 6 | 5 | 4 | 15 | +32 | 83 / 97 (85%) | 0 |
| Lybia1 | 11 | +42 | 53 | 6 | 6 | 5 | 4 | 6 | +11 | 40 / 45 (88%) | 0 |
| Lybia2 | 22 | +49 | 71 | 7 | 6 | 5 | 4 | 8 | +27 | 54 / 64 (84%) | 0 |
| Mold | 134 | +40 | 174 | 3 | 6 | 5 | 3 | 0 | +35 | 77 / 107 (71%) | 0 |
| NTC | 5 | +49 | 54 | 3 | 3 | 2 | 2 | 0 | +11 | 47 / 58 (81%) | 0 |
| Poland | 377 | +48 | 425 | 6 | 6 | 5 | 4 | 0 | +36 | 107 / 108 (99%) | 0 |
| Vlad | 241 | +49 | 290 | 13 | 6 | 5 | 4 | 0 | +40 | 96 / 117 (82%) | 0 |

- [x] **Layer 2 v2 — Posture-Aware, Fortified Mission Director & Richer HUD**:
  - Detects Attack vs. Defense posture (`ENGAGEMENT: BLUE MISSION_BLUE_DEFEND_*`), triggering **`Op #6 [DEFENSE] FORTIFIED POSITION DEFENSE`** with a live `TOWN 10` hull-down berm line, allied Coalition/IFV flank, and delayed OPFOR breakthrough + MLRS wave (`ORDER_WPT_SETDELAYTIME: 210`).
  - Live `TOWN 6` / `TOWN 7` fortification spawning when SEAD / Deep Strike / Coalition ops fire away from pre-placed sites.
  - Campaign escalation (`wins >= 4` upgrades OPFOR reserves from `T-72M1` to `T-80U` / `T-90E`, adds `2S6 Tunguska`, upgrades MLRS to `BM9A52 Smerch`) and off-map `M109A6` (`SUPPORT: 85`) / `M270 MLRS` (`SUPPORT: 86`) support injection.
  - Upgraded Campaign Intel Sidebar & F12 overlay (`src/overlay_ui.cpp`) to display Posture, Target Landmark, HVTs, and Allied Attachments.
- [x] **Phase 2 Packaging & Deployment (`v0.5.0`)**:
  - `M1TP2-Native-Setup-v0.5.0.exe`: `b70cd346d3f5704c55ee8d70f30862f454e857d0378296588084b4e8eecb92b4` (17 files packed, deployed `exit=0` to `D:\Games\M1 Tank Platoon II`)
  - `M1TP2-Native-v0.5.0-portable.zip`: `9ad58bcdce61a3166e20cec6182e93ee76a09410d8772ac87a5a5f44da597316`
- [x] **Generated Visual Previews (`docs/previews/`)**:
  - `docs/previews/before_after_2d_theater.png` — Iraq 192 km × 192 km strategic map before vs. after.
  - `docs/previews/before_after_2d_tactical.png` — 8 km × 8 km IVIS/Battleplanner sector zoom before vs. after.
  - `docs/previews/before_after_3d_scenes.png` — True hardware OpenGL 3.3 renders of real `.3dz`/`.pcx` game assets (Empty Desert vs. Desert Oasis Town vs. Airbase Assault vs. Fortified SA-3 SAM Site).
- [x] **Phase 2 Polish & Integration Verification**:
  - Added full **Launcher Mod Manager** tab (`src/launcher_desk.h`, `src/m1tp2_launcher.cpp`) reading `mods\*\mod.txt` + `mods\loadorder.txt`, with per-mod toggle checkboxes, Up/Down load-order priority controls, active count badge (`Mods (1)`), and Rescan / Open `mods\` buttons.
  - Added `VfsResolvePath()` (`src/vfs_mod.h` / `src/vfs_mod.cpp`) so `CampaignDirector::LoadWorldTowns()` respects per-mod enable/disable state in `mods\loadorder.txt`.
  - Fixed `ORDER_WPT_CURRENT: 1` preceding `ORDER_WPT_SETDELAYTIME` on delayed counterattack reserves and added collision-free BLUFOR callsign slot allocation (`allocBlueSlot()`) in `src/campaign_director.cpp`.
  - Added **14-second auto-fading In-3D Battle-Start Special Op Brief Toast** (plus manual `"Flash Op Brief Banner"` recall in `F12 -> Campaign & Mods`) in `src/overlay_ui.cpp`.
  - Verified live game boot against `D:\Games\M1 Tank Platoon II`: `[VFS] Mounted mod 'populated_worlds' (+8 keys)` and `[DIRECTOR] Custom landmark hooks (AddTown=OK, PostObjectsLoad=OK) installed.` with zero errors.

---

## 6. Phase 3 — Player-Choice Dynamic Campaign & Interconnected Theater State

### 6.1 Additional Verified Engine Internals (`M1TP2.exe` v1.2)
- **Campaign Screen Lifecycle (`CampaignMainLoop` `0x429260`, `CampaignPreBattle` `0x429360`)**:
  - `0x429371` calls `GenBattleFunc` (`0x439830`) → writes stock `game\battle.txt` (`0x43D180`).
  - `0x429381` calls `ShowBriefingScreen` (`0x4276F0`) — never reads `game\battle.txt`, giving a clean window to present selectable missions computed from the exact sector & landmarks.
  - `0x42929C` calls `0x43E140` → Battleplanner + 3D Sim (`0x452330`), which reads `game\battle.txt` after the player picks their op and clicks Proceed.
  - `0x4292BF` / `0x4293D9` calls `CampaignPostBattle` (`0x429CA0`), updating `wins`/`losses` and calling `UpdatePlayerFront` (`0x42A200`, `curNode` at `front+0x04`).
- **Verified `SUPPORT:` Platoon IDs (`0x4847E0`)**:
  - Friendly Attack Helos: `17` (`2× AH-64A`), `18` (`AH-64D + 2× AH-64A`), `21` (`OH-58D + 2× AH-64A`), `22` (`2× RAH-66`), `23` (`2× AH-1W`).
  - Friendly Fixed-Wing CAS: `89`/`19` (`2× A-10`), `90`/`24` (`2× AV-8B`); Recon UAV: `91`/`20`.
  - Friendly Artillery: `84` (`M-106`), `85` (`M-109A6 HE`), `86` (`M-109A6 DPICM`), `87` (`M270 MLRS`), `106` (`Smoke`).
  - OPFOR Air & Artillery: `96`/`65` (`2× Su-25`), `61..63` (`Mi-24F`/`Mi-28`/`Ka-36`), `92`/`93` (`2S19`/`SM-240`), `94`/`95` (`BM-24`/`BM9A52 Smerch`).
- **Live 3D HVT Detection**: `Object+0x74` directly indexes `UnitTypeTable` (`0x479A80`, stride `0x80`): `24` (`SA-3`), `25` (`P15 Flat Face`), `42`/`43` (`ZIL Truck`/`Fueler`), `46` (`SRBM TEL`), `47`/`48` (`BM9A52`/`BM-24`).

### 6.2 Phase 3 Implementation & Verification
- [x] **Persistent Theater State (`src/theater_state.h` → `m1tp2_theater_state.bin`)**:
  - **NATO aviation on Hard operations.** Active SAMs block NATO air support. Destroying at least 60% of SEAD targets on a failed raid opens a helicopter window. A successful raid also clears fixed-wing support, weather permitting.
  - **OPFOR aviation.** Each operation can receive one combat flight. With full strength, good weather and fuel, the initial helicopter and jet chances are 22% and 15% on Medium, 40% and 32% on Hard, and zero on Easy. The draw is stable for the same campaign, battle count and sector. In Enhanced mode the operation type takes the place of the sector.
  - **Runways and patrols.** Losing all local runways cuts enemy jet chances to one third. NATO airfield control raises the chance of turning back an incoming jet flight from 10% to 40%. This interception is resolved before launch and costs no aircraft. Neither rule affects helicopters. Enhanced mode uses the temporary airbase bonus when there is no strategic map.
  - **Attrition and supply.** A local wing starts with six attack helicopters and four jets. Confirmed kills reduce that inventory separately from ground formations. Flight chances scale with remaining aircraft and require at least a pair. Every third operation with fuel restores up to one of each. Fuel shortages halve both chances and pause replenishment. Overcast grounds jets and reduces OPFOR helicopter chances by one third. Sandstorms ground combat flights on both sides.
  - **Shaping Pacing**: 2-battle base duration for SEAD, SRBM/MLRS Deep Strike (strips OPFOR arty & delays reserves to 420s), and Fuel/Industrial Hub raids (downgrades OPFOR MBTs one tier & trims heavy armor), boosted to **3 battles (+1)** while holding a captured Forward Airbase (`airbaseControlTurns = 3`), plus 1-battle Recon Intel (`SUPPORT: 91` UAV + trimmed outpost) from Easy Recon Ambush ops.
  - **Breakthrough Bonus**: Winning Hard Airfield / Coalition / Strongpoint / Fortified Defense ops safely awards `+1` bonus front-line advance (`curNode > 1`) via `Hook_CampaignPostBattle`.
- [x] **Interactive Pre-Battle Ops Tasking Board (`src/overlay_ui.cpp`)**:
  - Docks cleanly in the left widescreen margin (or collapsible drawer on 4:3) during `ShowBriefingScreen` with 3–4 clickable `EASY` / `MEDIUM` / `HARD` mission cards, live Theater Status strip, and selective ImGui mouse capture (`WantCaptureMouse`) so M1TP2 clicks pass through untouched.
  - Live 3D HVT kill counter pill + threshold-met achievement toast (`CampaignDirectorTick3D()`).
  - Fixed `P[87]` (`M270 MLRS`) vs `P[86]` (`M-109A6 DPICM`) and `P[2]` (`M2A3 IFV`) support/attachment IDs.
- [x] **Verification**: Compiled clean 32-bit x86 binaries, passed all automated Director + Theater State + Heli-Only (`IADS_DEGRADED`) unit tests, and staged binaries + `mods\populated_worlds\` to `D:\GOG Games\M1 Tank Platoon II`.

# Dynamic Campaign — Design & Progress Log

A strategic campaign layer for M1TP2, inspired by XCOM's management loop, Falcon 4.0's living front and Close Combat's persistent units. The player stays a platoon commander. Higher headquarters fights the wider war. The player manages people, vehicles, attachments and commitments.

This is a living document. Every system lists its status, what has been verified in the game and what is still open. Update the relevant section whenever a piece is designed, built or verified. Add a dated entry to the [decision log](#10-decision-log) for anything that changes direction.

**Status key:** 💡 Idea · 📐 Designed · 🔧 In progress · 🧪 Prototyped (works in a test, not wired in) · ✅ Verified in game · ⛔ Blocked

---

## 1. Goals

1. **One continuous war.** Losses, wrecks, captured towns and depleted enemy formations carry forward.
2. **Choices with costs.** You can't take every mission. Resting, waiting for a tank and pushing on short-handed are all real options with real consequences.
3. **Stay a tank sim.** The strategic layer frames battles. It never replaces them.
4. **Don't break what works.** Lives behind a launcher option: *Original* or *Dynamic*. The interim *Enhanced* mode was dropped in v2.0. Native saves stay loadable.
5. **Testable headless.** The strategic engine runs without the renderer so thousands of campaigns can be auto-simulated for balance.

## 2. The core loop (first playable target)

1. Intelligence reports an enemy formation.
2. The player picks from a mission board. Some missions expire.
3. The tactical battle is generated from that formation's actual remaining forces.
4. Casualties, damage and crew changes are recorded permanently.
5. The strategic map updates and the clock advances.
6. The enemy responds.
7. The next board reflects what happened.

Everything else is built on top of this loop working end to end.

## 3. Development theater: Poland

**Decision (2026-12-19): Poland is the development theater.** 

| Theater | Front nodes (R/B/G/Y) | Stock towns | Coalition armor | Night/terrain variety | Verdict |
|---|---|---:|---|---|---|
| **Poland** | 32 / 30 / 28 / 18 | **377** | Leopard 2A5, Challenger II, Marder, Warrior | Forest, villages, rivers | **Pick** |
| Mold | 38 / 35 / 27 / 17 | 134 | Leopard/Marder | Hilly, sparser | Good second theater |
| Vlad | 29 / 33 / 28 / 27 | 241 | None wired | Dense, but not a director theater yet | Later |
| Egypt | 42 / 51 / 48 / 47 | 20 | None | Open desert | Too empty for persistent towns |
| Iraq | 25 / 22 / 27 / 23 | 19 | None | Open desert | Too empty |
| NTC | 29 / 30 / 28 / 18 | 5 | None | Training area | Not a war |

Why Poland:

- **Dense, named geography.** 377 towns (53 large, 38 medium, 284 villages) give persistent objectives that a player can recognize when they return. Desert theaters have almost nothing to hold or lose.
- **Compact proving ground.** Five consecutive front positions sit near a depot, villages, an airfield and an industrial site. That is enough for the "wait for a tank vs. protect the supply route" decision to matter in a small area.
- **Coalition support already works.** The director already attaches German and British platoons in Poland, so the attachment economy can be tested immediately.
- **Most existing work lives here.** The populated-world corridors, the defense-mission generator and the campaign tactical AI have all been tested in Poland.
- **Short fourth front (18 nodes).** Gives a natural "quiet sector" that the enemy can reinforce or the player can be rotated to.

Risks: Poland's forest cover makes night engagements unreliable (see §9). Desert theaters will need separate tuning for long-range engagements once Poland works.

## 4. Platoon readiness: wait, or go short-handed

The player's favorite idea, and the most XCOM part of the design. After a battle, damaged or destroyed tanks need time. The board always offers a choice:

| Option | Clock | Effect |
|---|---|---|
| **Rest and refit** | +12–24 h | Repairs progress and new tanks come closer. Crew casualties are replaced after each battle, with or without a rest. Other fronts keep moving without you. Missions on the board may expire. |
| **Go short-handed** | +0 h | Deploy only the ready tanks (3, 2 or 1). Damaged tanks keep repairing in the rear. |
| **Go with damaged tanks** | +0 h | Deploy everything, carrying over fire suppression wear, which raises the risk of fire. Tracks, engine, sights and armor are fresh every battle. |
| **Request attachment** | Command points | Fill the gap with a coalition or US platoon if one is nearby and not depleted. |

The choice should be shown per tank on the platoon screen, for example:

| Tank | Crew | Condition | Ready in |
|---|---|---|---|
| Alpha 11 | Veteran | Operational | Now |
| Alpha 12 | Regular | Fire suppression worn in the turret | 12 h |
| Alpha 13 | Rookie | Destroyed, replacement en route | 24 h |
| Alpha 14 | Elite | Operational | Now |

### Crews and tanks are separate ✅

**Your crew always deploys. Your tank doesn't have to.**

The tank numbers are arbitrary, but the crews aren't. "Tank 1" in the engine is the player's crew. The game puts the player in the tank whose debrief slot matches the `MACHINE` number (`0x40FF70`, called at battle start from `0x4267B8`), and the campaign ends if crew 1's commander is killed. Leaving slot 1 empty leaves the player with no vehicle, and the game stalls on the map screen (seen in live tests). So deployment choices pick **crews**. Crews 2–4 can stay behind in any combination.

Tanks (hulls) are interchangeable. The stock campaign never records a lost tank and replaces it for free. Only our repair record ties damage to a slot. When repairs load at battle start, tanks are reassigned (`deploy::assignHulls`, applied in `vehicle_damage.cpp`):

1. The player's crew gets first pick, then the other crews going out, then the crews staying behind.
2. A crew only swaps for a tank with strictly less wear, so a healthy platoon never shuffles.
3. It takes from the lowest-priority crew first, so a crew staying behind gives up its tank before a crew that is going out.
4. Wear and accumulated repair hours move with the tank. Crew records never move.

Examples:
- Crew 1's tank is damaged and crew 3 stays behind: crew 1 takes tank 3, and crew 3 stays with the damaged tank.
- Crew 1's tank is damaged and everyone goes: crew 1 takes tank 4, and crew 4 goes out in the damaged tank.

F12 → Campaign previews the assignment and the estimated repair time before the battle. During the battle it lists any crew in another tank.

Still open: whether the player should ever choose a specific tank by hand. For now the best available tank is picked automatically.

### How it works ✅ (Phase 0, 2026-12-19)

Implemented in `src/deployment.cpp` / `deployment.h`.

| Step | Engine fact | What we do |
|---|---|---|
| Spawn | The battle loader calls `CreatePlatoon` (`0x41D630`) at `0x40C7CE`. Spawn (`0x41DA24`) sets `TankData+0xE8 = member index + 1` only for player-side platoons `0`, `79`, `104` (4, 2, 1 × M1A2). | The first player `PLATOON: 0` of a battle becomes `79` or `104`. For 3 tanks, entry 79 gets a third M1A2 just while it spawns (table `0x4847E0`, units at `+8`). Each tank's `+0xE8` is then rewritten to its **real** tank number. |
| Debrief | Inside `0x40EB20`, `0x40EFAB` first copies the **first four friendly vehicles in object order** into four 0x1C-byte slot results at `0x87AA14` (result struct `0x87A590 + 0x484`): unit, callsign, status (1 ok, 2 damaged, 3 lost), four crew-dead flags in `TankData+0x2C,28,24,20` order. `0x40EFE8–0x40F0CA` rebuilds them by slot only if `[0x486E50]&0x8000` and `[0x4891D0]≠0`. **`0x4891D0` is never set in single player**, so stock campaigns always use object order. The slot loop also has a stock bug: a missing slot gets data from the last object scanned. | Hooked at `0x40EFCD`, before that check, so it runs in every battle. `Impl_DeploySlotResults` finds each slot on the player's side (`[0x486E50]&0xC000`) by `TankData+0xE8`. A slot that stayed behind is written as intact with no casualties. Returns to `0x40F0CA`. |
| Crew status | `0x429C20` copies each slot's dead flags into crew status (`member+0x35`) for **all four** tanks. | — |
| Practice | `0x429FD0` adds practice to **all 16** crewmen, whether they fought or not. | The 236-byte records (`campaign+0x44+236·t`) of tanks that stayed behind are saved before `CampaignPostBattle` and restored after it. Milestone promotions (`0x42A120`) run later and still apply to everyone. |
| Our crew bonus | `crew.cpp` reads the slot from `TankData+0xE8`. | Unchanged. It now sees real tank numbers. |
| Repairs | `m1tp2_repairs.bin` used spawn order. The battle read it from `Game\` while the campaign screens wrote it to the game folder, so **no campaign battle ever loaded its repair record** (a bug in the mod that predates Phase 0, found by the playtest). | Always opened by full game-folder path (`damage::gameFile`). The theater state and campaign history files got the same fix. Keyed by real tank, with tanks reassigned so the deploying crews get the best ones (see above). Tanks left behind keep repairing on the campaign clock. Leftover hours carry over (`Repairs::rest`, appended; older files still load), so short battles don't round the repair away. |
| Stock tank losses | The stock campaign never records a lost **tank**, only crew deaths. Vehicles are replaced for free. | A destroyed tank is away for 12 h on Medium and 24 h on Hard in the Dynamic campaign, and not at all on Easy (`Repairs::wait`, appended after `rest`). `damage::finish` reads status 3 from the slot results. If the battle itself took that long, because the stock game pulled back a platoon that lost three tanks, the new ones are there. `deploy::limit` leaves the crews without a tank behind. One tank is always there. In co-op a player always gets a tank. |

**Player control:** F12 → Campaign → *Next battle deployment*. The choice applies to one battle, then resets to the whole platoon. For tests, `M1TP2_DEPLOY=124` sets it from the environment.

### Verification

- **Unit tests** (`tests/campaign_test.cpp`): mask parsing, spawn order, platoon choice, byte-exact record restore, accumulated rear repairs, old repair files, and tank swaps (no shuffling when healthy, the player always ends up with the least worn tank, every tank still assigned to exactly one crew).
- **Live fixtures** (`tools/run_range.py --battle`, Poland, private game copy, `M1TP2_DEPLOY` + `M1TP2_DEPLOY_CASUALTY`). Six runs: 1-2-4, 1-3-4, 1-2-3, 1-3, 1-2 and 1 alone. Each kills the gunner of one deployed tank. Every run:
  - spawned the right number of tanks and mapped every slot,
  - recorded the casualty on the correct **real** tank,
  - recorded the tanks left behind as intact,
  - ran the native `0x429C20` and `0x429FD0` on copies of all three saved campaigns in `pltrcd.dat`, with the tanks left behind coming back byte-for-byte unchanged.
- **Regressions:** a full-platoon control fixture, a Poland range run (same result as the previous build) and an Iraq T-72 engagement (2 shots, 2 hits, 1 kill) all ran normally.
- **Campaign playtest ✅** (`tools/run_campaign.py`, see below). A brand-new Poland campaign, Medium, played for two battles in a private game copy:
  - **Short-handed:** crews 1-2-4 deployed both times. Tank 4's gunner was killed in battle 1 and tank 1 was worn out at the end of it. Debrief recorded the death on tank 4 and a replacement gunner joined. Crew 3's records were byte-identical before and after both battles. In battle 2, crew 1 took the resting, repaired tank 3, and crew 3 kept worn tank 1 in the rear ("1 tank(s) repaired in the rear").
  - **Full platoon control:** all four deployed. Tank 2's gunner killed in battle 1 was recorded and replaced. Battle 2 started normally.
- **What the playtest found:** (1) the stock debrief never runs its slot loop in single player, so the first hook point missed every campaign casualty. Moved to `0x40EFCD`. (2) Repair records never reached campaign battles because of the working-folder split above.

### Campaign autopilot (test tool)

`src/campaign_worker.cpp` plays a campaign without a person, for tests only. It's active only when the game folder holds `.campaign-worker` and `M1TP2_CAMPAIGN_SCRIPT` is set. `tools/run_campaign.py` copies the game into `build/campaign-runs/`, runs it hidden and keeps the log. The installed game and its saves are never touched.

- **Script:** `site:value,...` answers, in order, for the 24 dialog-runner (`0x418430`) call sites, keyed by call site. Confirm boxes (`0x4543E0`) are answered too. Name boxes (`0x413310`) get "AUTOPILOT". Movies (`0x4196C0`) are skipped. Any unexpected screen exits with code 3, and a 25-second watchdog logs the stack and exits with code 4.
- **Battles:** releases the planner and, after `--seconds`, kills the gunners from `--casualty`, wears the tanks from `--wear`, destroys those from `--lose` and ends the battle. `--deploy` sets each battle's crews.
- **Menu map used for a new Poland campaign:** main menu `0x4571A0`→3 roster · roster `0x44A1B1`→8 (slot 4), 1 New Platoon · service `0x4531CA`→2 · unit `0x453569`→2 · Platoon Control `0x44AE69`→**22 accept** (23 cancels, which quits the campaign between battles) · roster →4 Start · campaign menu `0x41E796`→3 New · setup `0x413C9F`→1 Poland, 7 Medium, 9 Start · briefing `0x427918`→1 · debrief `0x40363C`→1 · map `0x401344`→1.

```
python -I tools/run_campaign.py --deploy 124,124 --casualty 4,- --wear 1,- --seconds 20 --script \
  "4571a0:3,44a1b1:8,44a1b1:1,4531ca:2,453569:2,44ae69:22,44a1b1:4,41e796:3,413c9f:1,413c9f:7,413c9f:9,427918:1,40363c:1,401344:1,44ae69:22,427918:1,40363c:1"
```

### Open issues

- The stock "platoon destroyed" rules (`0x40F0D8`: 3+ slots lost) count four slots. With 2 tanks out, losing both doesn't trigger them. Decide whether the threshold should scale with the deployed tanks.
- Another player-side `PLATOON: 0` later in the same battle (a stock attached M1A2 platoon) also gets slots 1–4 from the engine. The debrief takes the first match, which is the player's platoon because it's created first. This was already true in stock.

## 5. Systems

### 5.1 Persistent strategic state and campaign clock — ✅ (Phase 1, 2026-12-19)

Implemented in `src/dynamic_campaign_state.h` (pure headless structs/logic, no engine pointers or UI dependencies) and `src/dynamic_campaign.h` / `src/dynamic_campaign.cpp` (runtime glue and F12 readout).

- **Save file:** `m1tp2_dynamic_campaign.bin` in the game folder (`damage::gameFile`), magic `MDC1` (`0x3143444D`), version `1`, 684 bytes total (12-byte header + eight 84-byte campaign slots). Writes use a temp file and `MoveFileExA` with `MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH`. Loads reject bad magic, version, size, trailing bytes, or out-of-range fields.
- **Isolation:** keyed by `CampaignSnapshot::repairKey` (up to 8 concurrent campaigns with LRU eviction). Unlike `TheaterStateStore` (which keys on `theaterId` + `difficulty`), two campaigns in the same theater and difficulty stay completely separate. New campaigns and rewound saves (lower wins, losses, or `nativeHours`) reset their slot cleanly.
- **Clock:** `StrategicClock` tracks `nativeHours` (from `CampaignSnapshot::elapsedHours`), `restHours` (reserved for Phase 5 rest/refit so strategic time skips don't have to mutate native campaign memory), `lastTick`, and `totalTicks`. Strategic ticks fire once for every 6-hour boundary crossed (`totalHours() / 6`). Rewind detection compares against `nativeHours`.
- **Theater summary:** snapshots `TheaterSlot` status (`iadsStatus`, `iadsTurns`, `artyDisruptedTurns`, `fuelDegradedTurns`, `airbaseControlTurns`, `reconIntelTurns`, `lastDefenseBattle`) when Enhanced ops are enabled. `DirectorTheaterSummary` now exposes `lastDefenseBattle`.
- **Lifecycle:** `dynamic::install()` runs from `CampaignInstallHooks()`. `onCampaignEnter()` syncs on map/briefing entry; `onPostBattle()` syncs after `CampaignDirectorOnBattleFinished()` and bonus front advance, fires each crossed 6-hour tick, and saves atomically. `dynamic::draw()` shows Day, hour, tick, countdown to next tick, save key, and W/L inside F12 → Campaign.
- **Verification:**
  - **Unit tests** (`tests/campaign_test.cpp`): clock boundaries (0→5→6→20→20→10), `addRest()` without mutating `nativeHours`, `repairKey` isolation in the same theater/difficulty, new-campaign and rewind resets, atomic save/reload, corruption/truncation/trailing-byte rejection, invalid slot rejection, LRU eviction across 9 campaigns, and invalid snapshot rejection.
  - **Campaign playtest** (`tools/run_campaign.py`, fresh Poland Medium campaign, two short-handed 1-2-4 battles): created `m1tp2_dynamic_campaign.bin` in the game root (684 bytes, none in `Game\`), synced Day 1 00:00 tick 0 on entry, saved Day 1 03:00 tick 0 after battle 1, fired **Strategic tick 1** at hour 6 and saved Day 1 11:00 tick 1 after battle 2. Phase 0 deployment, casualty recording (tank 4 gunner replaced), crew 3 record preservation, and tank 1/3 hull swap all passed unchanged.
  - **Phase 0 review fixes applied alongside Phase 1:** `vehicle_damage.cpp::linkPlatoon()` now advances repairs using `Repairs::rested(s, before.elapsedHours, carry)` *before* calling `assignHulls()`, so time elapsed before a battle won't trigger a swap for a freshly repaired tank or drop carried `rest[]` hours; `crew.cpp` tab labels changed from `Tank %d` to `Crew %d` to match `deployment.cpp`; fixed a stale comment in `deployment.cpp::install()`.

### 5.2 Persistent formations — ✅ (Phase 2, 2026-12-19)

Implemented in `src/formations.h` (pure headless header) and integrated into `src/dynamic_campaign_state.h` (save v2 with seamless v1→v2 migration), `src/dynamic_campaign.cpp`, and `src/deployment.cpp`.

- **Order of battle:** 12 named formations (6 BLUE + 6 RED) persisted per campaign in `m1tp2_dynamic_campaign.bin` v2 (6,092 bytes: 12-byte header + eight 760-byte slots). Each formation tracks up to 4 exact native unit-type pools (`count / maxCount`), front assignment (`0..3` or reserve), posture (`Reserve`, `Attack`, `Defend`, `Withdrawn`, `Depleted`), quality, readiness, supply, battles, victories, and cumulative losses.
  - **Poland BLUE:** `1st Cav Armor Bn`, `2nd Mech Inf Bn`, `3rd Armd Cav Sqn`, `PzBtl 104 (DE)`, `1st Rgt (UK)`, `IV Corps Reserve`.
  - **Poland RED:** `11th Gds Tank Rgt`, `24th Motor Rifle`, `42nd Tank Rgt`, `7th Recon Bn`, `19th Shock Tank`, `33rd Res Mot Rifle`.
  - Difficulty sets initial RED readiness/supply only (never armor or weapons). Other theaters receive a generic 6v6 fallback OOB.
- **Native platoon mapping (resolved):** `planPlatoons()` maps remaining inventories onto exact native platoon table IDs (`0x4847E0`, verified directly against `M1TP2_bin.exe`) without exceeding `maxPlatoons` or drawing more vehicles than owned (e.g., `7 × M1A2` → `pid 1 (4x) + pid 79 (2x) + pid 104 (1x)`; `T-90E → pid 35 (3x)`, `T-80U → pid 37 (3x)`, `T-72B1 → pid 39 (4x)`, `BMP-3 → pid 43 (3x)`, `BMP-2 → pid 45 (3x)`, `BRDM-2 → pid 60 (4x)`, `2S6 → pid 55 (2x)`).
- **Live loss accounting:** `dynamic::captureBattleLosses()` runs inside `Impl_DeploySlotResults()` at `0x40EFCD` before world teardown, counting destroyed vehicles (`td+0x30` low byte `== 0`) by side (`0x8000` / `0x4000`) and unit type (`obj+0x74`). `onPostBattle()` deducts them from the engaged formation (only vehicles matched to the deployed platoon and inventory pool), updates readiness/supply, drops `Attack → Defend` below 55%, withdraws below 35% (or readiness `< 25`), and marks `Depleted` at 0.
- **Strategic tick updates:** every 6-hour tick runs `tickFormations()` — recovering supply (halved for RED during `fuelDegradedTurns`) and readiness, reinforcing resting/withdrawn formations (issuing downgraded Soviet hulls `T-90E→T-80U→T-72B1→T-72M1`, `BMP-3→BMP-2→BMP-1`, `2S6→ZSU-23-4` when damaged RED units sit below 55%), returning recovered `Withdrawn` formations to `Defend`, and merging shattered same-side `Withdrawn` units (`<= 25%` strength).
- **UI:** F12 → Campaign now includes a collapsible **Order of Battle** table for both sides, marking the last-engaged formations with `*` and showing per-unit pools on hover.
- **Verification:**
  - **Unit tests** (`tests/campaign_test.cpp`): v1→v2 binary migration, Poland 6v6 OOB seeding, difficulty readiness/supply scaling, exact `planPlatoons()` sizing and cap enforcement, source-based loss deduction, `Attack→Defend→Withdrawn→Depleted` transitions, reserve fallback selection, fuel-disrupted resupply, downgraded Soviet replacements, and shattered-formation merging. All campaign and foliage GPU tests pass.
  - **Campaign playtest** (`tools/run_campaign.py`, fresh Poland Medium copy, crews `124,124`, `--kill-red 5,2` via test-only `damage::testKill` calling real `0x408FC0`): confirmed native death preserves side bits (`0x00005001/5003 → 0x00005000`), captured `red=5` and `red=2` at debrief, deducted all 7 losses from `42nd Tank Rgt` (`25/25 → 20/25 → 18/25`, T-80U pool `9→2`, `rdy=56 sup=82` after tick 2), saved `m1tp2_dynamic_campaign.bin` v2 (6,092 bytes) in the game root (none in `Game\`), and left Phase 0 short-handed deployment, hull swap, and crew 3 preservation intact.
- **Tracking:** work now lives on branch `dynamic-campaign` off `experimental` (`v2.0.0-rc.1`). `build.ps1` generates `build/build_info.h` so `m1tp2_native.exe` (`v2.0.0-rc.2-dev (<sha>)`) and the DLL startup log (`[BUILD] m1tp2-native <branch>@<sha>`) identify every build.

### 5.3 Territory and strategic map — ✅ (Phase 3, 2026-12-19)

Implemented in `src/sectors.h` and rendered as a vector ImGui map inside F12 → Campaign (`Strategic Map`) and the campaign map sidebar when `CampaignMode = 2` (*Dynamic*).

- **20 Poland sectors** (4 corridors × 5 depths, `depth 0` NATO rear → `depth 2` contested line of contact → `depth 4` OPFOR rear). Both Poland airfields are anchored to the real `TOWN 4` coordinates in `World/poland/objects.txt`: **West Airbase** `(359, 855)` and **East Airbase** `(1315, 287)`.
- **Sector kinds & logistics:** `Depot` (+4 supply/tick), `Airfield` (+2 supply/tick + intel bonus), `City` (+1 supply/tick, VP 2), `Crossing` (+12% defensive modifier offscreen), `Ridge`, `Town`.
- **Front movement:** battle outcomes shift control (`+28` / `+42` bonus / `-26`), damage sectors, and push the neighboring sector to `Contested` when control flips past `70%` or `30%`.

### 5.4 Mission board & Dynamic mode — ✅ (Phase 4, 2026-12-19)

- **Launcher & F12 mode switch:** `CampaignMode` in `m1tp2_recomp.ini` (`0 = Original`, `2 = Dynamic`, the default). `1` was Enhanced and now means Dynamic.
- **Dynamic Mission Board** (`src/dynamic_engine.h`, persisted in v3 save): 3–4 missions emerge from active frontline sectors and real formations, showing **intel confidence %** with fuzzy enemy counts, **expiration timers** in hours, **CP rewards**, and **stated consequences**. Ignored urgent missions expire on the 6-hour clock and drop sector control; quiet secondary sectors leave allied units to hold them via offscreen resolution.
- **Live battle integration:** in *Dynamic* mode, `campaign_director.cpp` calls `dynamic::planEnemyPlatoons()` so generated `m1tp2_director_battle.txt` files spawn real platoons from the engaged RED formation's remaining inventory.

#### Full-window command screen

Dynamic opens a full-window planning screen before the native briefing. Press **A** for Night ops, **B** for Atlas or **C** for Terminal. Dynamic also offers **D** for a paper Field map, **E** for Night map, **F** for shaded Relief, and **G** for **Classic 98** (1998 M1TP2-inspired olive/yellow-amber topo style with hypsometric elevation, stippled pine forests, `treerun.dat` hedgerows, steel-blue/tan roads, white town markers, and rectangular NATO/OPFOR counters with echelon pips). The header buttons switch styles. Use **+** or **-** to adjust text between 80% and 150% of the automatic size. Click the percentage to reset it. The game and launcher preserve `CampaignStyle` (0 through 6) and `CampaignZoom` in the INI. The main gun mix picked under **Main gun ammo** is kept as `AmmoLoad` (sabot, HEAT, MPAT, STAFF, 40 in all, at least 4 sabot and at most 8 STAFF). Small windows stack the panels and scroll between the fixed header and footer. On ultrawide displays, the detailed maps can show the briefing beside the operations list.

Use **1–4** or click an operation to select it. In Dynamic, click a sector to choose that corridor's operation. Hover for full names, formations and sector status. **Briefing** shows the tactical objective, support, air defenses and campaign events. **Task force** has presets and custom attachments. Right-click a unit to remove it. **Enter** or a double-click on an operation opens orders. **Esc** goes back.

#### Reading the detailed maps

- The 192 km square uses the game's X/Z coordinates and local world files, including enabled world overrides. The terrain, settlements and roads follow the game world. Sector names and locations come from the campaign scenario. The grid margins and scale bar use kilometres. The cursor and orders display the native grid in 100 m units. If terrain is unavailable the grid and strategic overlay still work.
- The dashed line interpolates between active sectors. Blue rectangles and red diamonds represent NATO and OPFOR formations assigned to each corridor. Their offsets are schematic. Hover over **Units** for the symbol key or over a counter for intelligence. **Roads** toggles roads and settlements.
- Drag to pan and use the wheel to zoom around the pointer up to 6×. Where the page scrolls, use **Ctrl + wheel**. The map's **−** and **+** buttons also zoom. Click **Fit** or the magnification between them to reset. Right-click once to start measuring distance and again to clear the ruler.
- Numbers identify strategic operations. The **OBJ** crosshair marks the selected tactical order. Click **OBJ** in the footer to locate it at 3×. The existing director maps the operation index onto the available tactical offers, so two strategic operations can share an order on a three-offer defense board. Selecting a corridor does not relocate the native player front.

Run `.\build.ps1 -TestCampaignUI` for offscreen rendering and input checks. Pass `--capture-board` to the scratch campaign runner in Dynamic mode to save six back-buffer captures (A through F) beside its log. Multiple briefings in one run retain the last set.

### 5.5 Platoon management, readiness & Rest/Refit — ✅ (Phase 5, 2026-12-19)

- **Rest & Refit (+12h / +24h)** on the command screen and in F12 → Campaign advances `StrategicClock::restHours` (without mutating native `elapsedHours` checkpoints), advances `m1tp2_repairs.bin` via `damage::advanceRepairs()` while keeping `nativeHours` matching, ticks formations/supply, runs the enemy AI, and can expire urgent missions.
- Rest works only in the Dynamic campaign and only at the mission board, not once an operation is committed. The report names the ground that missed operations cost.
- Combines with Phase 0's crew deployment selection and automatic crew/hull swaps.
- **Still open / later polish:** manual hull choice, crew transfers between tank slots in `pltrcd.dat`, ammunition stocks, and continuing after total platoon loss.

### 5.6 Resource economy — 🔧 (core wired)

Command points (CP), salvage, manpower, intel accuracy and threat pressure persist in the strategic save. On the Task Force screen, manual attachments can exceed the free allowance by three requisition points at 2 CP per point. Presets stay within the free allowance. Rush repairs cost 4 salvage for 12 hours of work on all damaged platoon tanks, with no strategic time elapsed. This requires enhanced damage and outstanding repairs. Costs appear before launch. A cancelled order costs nothing. A completed operation settles the order once before rewards, with salvage charged only if work was performed.

### 5.7 Enemy strategic AI — ✅ (Phase 6, 2026-12-19)

`tickStrategicAi()` runs every 6-hour tick: applies sector depot/airfield supply bonuses, rotates fresh reserves onto battered fronts (**symmetric for both OPFOR and NATO AI fronts** — caught by the headless sim!), digs in defending RED sectors, resolves offscreen clashes on quiet fronts using real formation strength/quality/readiness/supply/terrain, and updates threat pressure. Difficulty tunes AI reserve thresholds, dig-in rate, and intel accuracy — never armor or weapon stats.

Defending RED sectors can dig in each tick. Contested sectors do too, with a 4% chance per tick, up to level 3 and with a news event at each stage. (The cap was 2 before dug-in armor. Raising it moved the NATO victory rate by about 1 to 5 points: urgent strategy, Easy/Medium/Hard, Iraq 61/62/41%, Poland 60/62/47%.) The simulator assumes half the strongpoints on the approach are destroyed in a win and 15% in a loss. Those figures are guesses, not measurements. NATO victory rate over 2,000 runs of 20 days with the urgent strategy, before and after strongpoints: Iraq 68/67/43% to 63/67/45%, Poland 55/60/43% to 60/63/50% (Easy/Medium/Hard).

### 5.7.1 Battle layout — ✅ (2026-12-21)

`AimBattle()` rotates the stock template around the sector before `ComputeBattleLayout()` places it, so the briefing map and `battle.txt` agree. The axis comes from the neighbouring sector in `missionAt()`. Seven directions within 45° are scored for open ground, a clear start and sites along the way. The mission kind decides who attacks, whatever Director offer it is paired with.

`PLATOON` headings load as written: zero faces north, positive turns west. The stock generator gives both sides one heading that often points away from the enemy, so the director writes its own.

### 5.8 Battlefield persistence — 💡

Sector `damage` (0–100%) and `fortified` (0–3) already persist in `m1tp2_dynamic_campaign.bin` v3, alongside `ClearedLandmark` in `TheaterSlot`. Spawning static wrecks directly from `battle.txt` remains future research.

### 5.9 Events — ✅ (core pool wired)

Deterministic emergent event pool inside `tickStrategicAi()`: intel windfalls (+3 CP, sharper estimates), veteran crew rotations (+12 readiness), reserve reinforcements (+1 vehicle), probing pressure on weak sectors, plus reserve commits and mission-expiry alerts. Shown as a live banner in F12 and the campaign sidebar.

### 5.10 Headless simulator

Build just the simulator with `./build.ps1 -SimulatorOnly`. This path uses Zig and skips the game, SDL, OpenGL, ImGui and game assets. A C++20 compiler can also build `tools/campaign_sim.cpp` with `src` on the include path. The executable never writes a game save. Run from the repository root.

```powershell
.\build\campaign_sim.exe --lodz --trace
.\build\campaign_sim.exe --seed 7 --orders tests\campaign_orders.txt --trace
.\build\campaign_sim.exe --seed 7 --runs 1000 --days 30 --difficulty hard --strategy rotate > results.csv
.\build\campaign_sim.exe --save "D:\GOG Games\M1 Tank Platoon II\m1tp2_dynamic_campaign.bin" --days 5 --trace
```

The default is ten days in Poland on Medium. Each automatic operation takes twelve hours. The simulator stops at a theater victory or the requested time horizon. `--runs` uses successive seeds. With `--save` it starts each run from the same most recently used commander, preserving the saved strategic random state and varying the tactical draws. Use `--key HEX` to select a commander. `--strategy urgent` prioritizes deadlines, `rotate` cycles through the four fronts, and `push` stays on the player's front. The default output is one CSV row per campaign. `--trace` prints one row per step, including rest, losses, control changes, offscreen battles, expired orders and balances. The clock column counts hours since campaign start. Formation strength and control in the battle columns are measured immediately after combat, before strategic updates and replacements.

**Scripted runs** use one order per line. Fronts run from 0 to 3 and durations from 1 to 24 hours. Use `rest 12` to let time pass, or `auto 1 8` to simulate eight hours of fighting on front 1. For a specified outcome, use `win 2 8 11 9 2` for an eight-hour victory on front 2 with 11 enemy regiment losses, 9 other enemy vehicles destroyed and 2 player tanks lost. Append `bonus` for a breakthrough or use `loss` for a defeat. Excess regiment losses are rejected. The example in `tests/campaign_orders.txt` is a synthetic six-win, one-loss run. The Lodz regression is a separate reconstruction with two assumed reserve T-90s and the four observed platoons.

**What is modeled.** The game and simulator use the same operation settlement, six-hour strategic updates, formation inventories, objective control, deadlines, rewards and victory evaluation. The simulator estimates tactical results from relative formation power, difficulty and aviation, or takes them from a script. It samples losses without replacement from the planned roster. It assumes full platoon availability for the player, up to five enemy platoons for raids and seven otherwise, clear weather, a fresh aviation inventory and simplified raid effects. It does not load the separate air or repair files, buy attachments, model crew injuries or run native vehicle AI. Use a copied game session to verify 3D behavior. Automated results test campaign mechanics and sensitivity to assumptions. They do not establish player win rates.

### 5.11 Regression cases from Poland

- The Lodz Ridge test deploys 11 of 13 vehicles. Destroying all 11 and nine independent defenders leaves two in reserve. NATO control moves from 40% to 68% without an automatic capture. Wiping the entire defending roster still grants decisive capture. Recoverable wrecks from all enemy ground units count toward salvage on victory.
- The director records each emitted platoon's side, callsign and models. An unassigned or ambiguous death affects battlefield totals only. Merging depleted formations transfers only the vehicles that fit.
- One formation can participate in one battle per six-hour tick. Offscreen combat requires a local unit or free reserve. The player may see the same rearguard on alternative offers. Both assigned formations are reserved during the chosen operation.
- A completed mission is consumed before advancing the clock. Outstanding orders retain their deadlines after a battle, rest, reassignment or reload while the same objective remains active. Enemy pressure can move the front and replace an obsolete objective.

## 6. Phases

| Phase | Scope | Status |
|---|---|---|
| 0 | Prove short-handed deployment keeps crew and repair records correct (§4) | ✅ fixtures and campaign playtest |
| 1 | Strategic save and campaign clock | ✅ unit tests and campaign playtest |
| 2 | Persistent formations, both sides | ✅ unit tests and campaign playtest |
| 3 | Poland sector map and territory | ✅ unit tests, F12 map, campaign playtest |
| 4 | Mission board driven by formations, with consequences | ✅ Dynamic mode wired & playtested |
| 5 | Readiness screen, rest vs. push, logistics | ✅ Rest & Refit +12h/+24h wired |
| 6 | Enemy strategic AI | ✅ symmetric reserve rotation & offscreen fronts |
| 7 | Headless campaign runner and 501-campaign regression suite | ✅ tested across Hard/Medium/Easy |
| 8 | Events & presentation (static wrecks future) | 🔧 core events & sidebar map live |

Phase 0 goes first because the readiness decision depends on it and it's the riskiest engine question.

## 7. Existing building blocks

| Piece | Where | Reuse |
|---|---|---|
| Mission director and `battle.txt` synthesis | `src/campaign_director.cpp` | Battle generation from formations |
| Theater state save | `src/theater_state.h` | Base of the strategic save |
| Campaign snapshot (wins, hours, fronts) | `src/campaign_hud.cpp` | Clock and front positions |
| Campaign tactical AI | `src/campaign_tactics.cpp` | Formation behavior in battle |
| Crew records and progression | `src/crew.cpp`, `src/crew.h` | Readiness, transfers, wounded |
| Repair persistence | `src/vehicle_damage.cpp`, `src/damage_model.h` | Rest-and-refit timing |
| Populated worlds | `tools/gen_populated_worlds.py` | Sector objectives |
| Range and balance harness | `src/proving_grounds.cpp`, `tools/compare_balance.py` | Offscreen battle tables |
| Campaign autopilot | `src/campaign_worker.cpp`, `tools/run_campaign.py` | End-to-end campaign tests for every phase |

## 8. Out of scope for the first playable

LAN co-op campaigns (the crew and repair hooks already skip LAN sessions), desert theaters, and replacing the native campaign map screen. Since then all three have been built. See `LAN_COOP_CAMPAIGN.md` for co-op.

## 9. Known issues to resolve

- None open. Poland at night, checked 2026-12-23 over 300 seconds of the same Hold: 45 Red shots at night against 105 by day, the first after 168 seconds instead of 47. Red now closes in before it fires, as its night optics require.

## 10. Decision log

| Date | Decision |
|---|---|
| 2026-12-19 | Design recorded. Dynamic campaign will be a third launcher mode alongside Original and Enhanced. |
| 2026-12-19 | Poland chosen as the development theater (§3). Mold is the likely second theater. |
| 2026-12-19 | Rest/refit vs. short-handed deployment is a core feature (§4). Phase 0 proves the slot-mapping problem first. |
| 2026-12-19 | Verified 4/2/1-tank player platoons spawn in Poland via platoon IDs 0/79/104. |
| 2026-12-19 | Phase 0 built and verified in live fixtures (§4). Three tanks reuse entry 79 with a temporary third unit. |
| 2026-12-19 | Tank 1 always deploys: the engine gives the player the tank in the `MACHINE` slot, and the player is tank 1's commander. Cross-decking deferred. |
| 2026-12-19 | Superseded: deployment picks crews, not tanks. Crew 1 always deploys, but tanks are reassigned so the player's crew gets the best ready tank, and a damaged tank stays behind with another crew. |
| 2026-12-19 | Phase 0 verified in a real two-battle campaign with the new autopilot. Debrief hook moved to `0x40EFCD` (stock slot loop never runs in single player). Mod save files now always use the game folder's full path. |
| 2026-12-19 | Phase 1 built and verified (`src/dynamic_campaign_state.h`, `src/dynamic_campaign.cpp`): `m1tp2_dynamic_campaign.bin` keyed by `repairKey` with 8 LRU slots, 6-hour strategic clock tracking `nativeHours` and reserved `restHours`, theater summary snapshot, and F12 clock readout. Stays passive until Phases 2–4 plug in formations and the `Dynamic` launcher mode. |
| 2026-12-19 | Created `dynamic-campaign` branch off `experimental` (`v2.0.0-rc.1`), committed baseline, and added git branch/SHA build stamping (`build/build_info.h`, `v2.0.0-rc.2-dev`). |
| 2026-12-19 | Phase 2 built and verified (`src/formations.h`, `m1tp2_dynamic_campaign.bin` v2 with v1 migration): 6v6 Poland order of battle, live debrief loss capture (`0x40EFCD`), tick resupply/reinforce/downgrade/return/merge, exact native platoon mapping (`0x4847E0`), and F12 Order of Battle tables. |
| 2026-12-19 | Phases 3–7 built and verified (`src/sectors.h`, `src/dynamic_engine.h`, `m1tp2_dynamic_campaign.bin` v3 with v1/v2 migration): 20 Poland sectors anchored to real `TOWN 4` airfields, `CampaignMode` switch (Original/Enhanced/Dynamic, default Enhanced), dynamic mission board with intel estimates & expiry, Rest & Refit +12h/+24h advancing `restHours` and `m1tp2_repairs.bin`, enemy & NATO strategic AI with offscreen resolution, emergent events, and live Dynamic-mode OOB spawning in `campaign_director.cpp`. Verified by 501-campaign headless sim and live two-battle Dynamic Mode playtest (`Bydgoszcz Hub` flipped → `Torun Crossing` contested; `11th Gds Tank Rgt` fielded T-90Es and dropped `23→17→14`). |
| 2026-12-19 | Added three live styles and automatic text scaling to the pre-battle command screen (§5.4). On entry and after rest the highlighted operation now picks the same tactical offer as an explicit click. |
| 2026-12-19 | Added Field map, Night map and Relief to Dynamic with formation assignments, a scale and ruler, and a distinct tactical objective marker (§5.4). |
| 2026-12-19 | Connected the strategic map to the native campaign engine (v3 save layout unchanged): committing a Dynamic mission relocates `camp+0x460` to the chosen corridor, shifts the synthesized battle (`m1tp2_director_battle.txt`) onto that sector's Poland coordinates on open ground, draws OPFOR platoons from the chosen formation, applies post-battle losses/flips/CP rewards to that exact sector & units, and syncs all four native front nodes directly from sector control (skipping legacy random AI-front dice & front-branch overrides in Dynamic mode). Added `evaluateTheaterOutcome()` (NATO/OPFOR victory by 15/20 sectors, all 4 rear HQs, or formation annihilation) and relocation/outcome banners in `campaign_ui.cpp`. Verified via unit tests, 27 UI checks, foliage GPU tests, and live two-battle Poland playtest relocating `YEL → BLU` (`Vistula South` `1040,1460`, `7th Recon Bn`) then `BLU → GRN` (`Plock Bridge` `920,890`, `24th Motor Rifle`). |
| 2026-12-19 | Fixed Dynamic command-screen contradictions: added `matchDirectorOffer()` / `missionPostureLabel()` in `campaign_ui.h` (match by `opKind` instead of slot index), anchored `OBJ` reticle and footer button to the selected sector's grid coords, unified Dynamic briefing/card/footer text, and fixed `campaign_director.cpp` so Dynamic `Hold` missions apply `g_board.isDefense || defending` overrides (`ENGAGEMENT: RED` / `OBJECTIVE: RED`) and set `g_activeOp.posture` from `dynMission.opKind`. Prepared a `1998 Classic` palette/font HTML mockup pending user feedback. |
| 2026-12-19 | Added `G  Classic 98` (`Classic1998`, `StyleCount = 7`) to the Dynamic Campaign command screen and `board-G.bmp` capture: olive-charcoal/yellow-amber monospace theme with crisp beveled sharp frames, bilinear-blended `terrain.dat` + hypsometric `height.dat` contours & hillshade, ordered-dither pine forests, `treerun.dat` hedgerows, shoreline-shaded water, slate-blue/tan roads, white city squares, `POLAND` watermark, 8-neighbor outlined yellow labels, and rectangular NATO/OPFOR counters with echelon pips and unit tags. Header style grid expanded to 4×2 for `A–G`. |
| 2026-12-19 | Fixed Dynamic `Hold` mission turning into `DEEP STRIKE: SRBM & MLRS DEPOT`: removed `opKind 2` (Deep Strike) from `Hold`'s `matchDirectorOffer()` list, used `effectiveOpKind = 6` when `defending` on a non-defense native turn (skipping offensive raid live sites, depot TEL/Smerch spawns, `MISSION_BLUE_DELIBERATE`, and SRBM HVT masks), updated `CampaignDirectorBuildOpsOrdersText()` to read `dynamic::activeMission()` for Dynamic mode so the green OPORD matches the chosen mission/sector/posture, and updated Dynamic Hold fallback support label to `Organic Fire Support + M109A6 HE`. |
| 2026-12-19 | Replaced the stock 1998 `CAMPAIGN UPDATE` splash (`0x4010E0`, called at `0x4292E6` and `0x429400`) in Dynamic mode with a full-window `campaign_ui::drawUpdate()` screen backed by `dynamic::LastBattleReport` (real Poland map, sector flip delta, formation losses, CP/salvage, ticks, intel event, and 4-corridor front summary — matching `A–G` styles including `Classic 98`). Also updated the right sidebar `Payoff:` line in Dynamic mode to show actual `Reward: +N CP (<sector>)` instead of Enhanced `rewardNote`. |
| 2026-12-20 | Recorded planned multi-window Dynamic pre-battle flow (see backlog below): (1) Select Mission -> (2) F3-style tactical birdseye preview showing starting point, objective, terrain/roads/towns/forests -> (3) Task Force / allies point spending. |
| 2026-12-20 | Recorded F1 CITV (`view == 0`) audit findings for later verification without modifying CITV code yet (see backlog below). |
| 2026-12-21 | Hold missions: scheduled enemy fire missions and smoke through the native artillery call `0x42DF10` (a stock battery only fires when a platoon leader asks, 3 of 59 test runs), extra platoons in slots 16–19, fast BTR-90s on a flank, tank platoons halting by halves to fire, higher odds of an enemy flight. The update screen explains the result, hatches ground gained and lost, and draws unit moves from `LastBattleReport::prevFront`/`prevSector`. |
| 2026-12-21 | CP buys battle support on the Task Force screen: barrage (3 CP), air cover (3 CP) and recon (2 CP), see `campaign_spending.h`. The support is held with the pending mission, not in the save; recon is stored as 100 % mission intel. |
| 2026-12-21 | The stock update screen is really gone. `Hook_ShowCampaignMap` already owned both call sites of `0x4010E0`, so the update hook never installed and the stock screen always showed. One hook now covers both. |
| 2026-12-21 | The planner and tactical maps (`0x454AE0`) shade 7.6 m per step and wrap after 32 steps, which painted ground above 244 m dark green. Heights are now fitted to the 10 km around the view and clamped, and the planner uses a sand ramp in the desert. |
| 2026-12-21 | Shell impacts are drawn by `src/impacts.h` without game objects. The stock hit sprite is an object, and burning wrecks held every slot open to effects (one logged mission skipped 9,369). Stock impact sprites may now also use 32 of the 48 reserved slots. |
| 2026-12-21 | Attacks have two numbered objectives, Hard ones three. `src/objectives.h` plans them for both the briefing map and the battle file. `src/objectives.cpp` wraps both calls of the stock scoring (`0x40EB20` from `0x40F314` and `0x40F23E`): while the main objective is won and others remain, the periodic check reports no win, so the question at `0x41DF70` waits. The final score reports the win. Stock ends a career when all 16 crew die (`0x87A5B0`), so that flag is cleared once the win is safe. Extra garrisons use callsigns 23 to 28 and don't count toward the 50% loss rule. The simulator does not model the extra objectives, which are worth 3 CP and 6% control or a two-battle effect each. |
| 2026-12-21 | Extra objectives are only real places. The invented desert units are gone from `src/objectives.h`, and 16 named airstrips, refineries, oilfields and depots were added to Iraq through `tools/gen_iraq_ods.py`, so all 20 sectors have one for every mission type. A site whose own vehicles would mix with the main targets is held by armor and infantry instead. `src/installations.h` models refineries, airfields and oil stations. Their solid boxes use the unused stock building ids 44 and 45, split where the stock pool (`0x441E10`) refuses a box across a terrain seam, so stock collision, sight and damage (`0x409A90`) apply. Long-range bursts play the stock frames, read from `m1.cat` before the game locks it. |
| 2026-12-22 | Objectives completed in battle get a radio call (`RadioObjectiveComplete`, phrase rows 79 and 80). Stock clips 144 and 372 go on to order the unit home, so the speech slot ends after their opening words. |
| 2026-12-22 | On the Task force page the orders come first, then attachments and support, then the sector background. Bought support shows on its buttons only, so a click never shifts them. |
| 2026-12-22 | A win gains ground by objective: 40% for the main one, 60% for the sites, out of 130% of the plain gain (`objectives::share`, `pool`). A platoon lost afterwards caps the sector at 69%. `src/resupply.cpp` brings up one M985 HEMTT (stock platoon 30, trimmed at spawn). `DynamicCampaignSlot::war()` replaces the raw theater outcome: at 15 sectors `generateFinalBattle` offers one battle with no deadline, and `warEnd`, formerly a padding byte, records the ending. The simulator models one extra site per attack. At 20 days urgent play on Medium wins about 46% of Iraq campaigns, down from 62%. |
| 2026-12-21 | Dropped the separate Tactical page. Task force shows the same battle map beside the forces and the briefing, so the map styles go from Map straight to Task force. |
| 2026-12-22 | Fuel stocks and the Intel page (`src/war_ledger.h`). Save version 4 appends a 904-byte `WarLedger` to each slot (1,984 to 2,888 bytes); v1 to v3 files still load and start at 75% fuel. Income comes from depots, refineries (Iraq sectors 4, 5, 14) and, outside Iraq, rear railheads, scaled to what a side held at the start. `DynamicCampaignSlot::fuelShort` is true below 30%, or while a raid's `fuelDegradedTurns` lasts. The record keeps 64 samples and doubles its spacing when full. `estimate()` always contains the true value. In 2,000-run simulations Iraq win rates move by under 3 points; in Poland NATO wins 2 to 7 points more often. |
| 2026-12-22 | The final battle always has artillery and, unless a storm grounds them, attack helicopters even with SAMs active. A stock mortar section (platoon 106) no longer blocks the howitzers or MLRS a mission brings. OPFOR night scatter starts at 200 m instead of 350 m and is wider between 600 and 1,300 m. |
| 2026-12-22 | Player settings cut to one list in `src/settings.h`, shared by the launcher and F12. World, damage, AI and sight options are fixed; `M1TP2_DEV=1` still reads them from the INI for tests. The launcher's front page and Campaign Report show the Dynamic war from the save (`src/war_status.h`, read only). |
| 2026-12-22 | Enhanced mode and its planning board removed. The Director stays as the battle builder under Dynamic. `CampaignMode = 1` in an older INI loads as Dynamic. |
| 2026-12-25 | Holds: the enemy garrison ahead sits out of sight and holds its fire until approached. Artillery fires 5 missions on Medium and 7 on Hard, and most Holds get an enemy flight. The stock game (`0x40E3D0`) aims a flight 2 km ahead of its own start, so on a Hold its helicopters hovered 8 to 9 km from the player. `sendFlight` in `src/strongpoint.cpp` changes the target in the 20 to 30 s between the call and take-off. It also flies the helicopters straight to a station 2.5 km ahead of the line, because the stock crew (`0x4050E0`) hops 1 km at a time and often stops for good just short of a hop's end. |
| 2026-12-25 | Lever audit. The stock checkpoints (`0x429DE0`) and front ends (`0x42A200`) no longer end a Dynamic campaign. Every board has an offer for Push, Seize, Raid and Hold, and a Hold takes the campaign's difficulty. Losses of an outpost, or of the older tanks a unit fields when short of fuel, are charged to the tanks the unit has (`BattleManifest::add`, `outpostPool`). A new war resets the theater state. `m1tp2_repairs.bin` keeps one record per campaign (`RepairStore`). The requisition allowance follows the cities at once. |
| 2026-12-26 | Holds from Medium push harder: starts at 4 km out of sight, second wave after 45 to 60 s (`delaySec`), two attached platoons at most (`MaxAttached`), win at 70% destroyed, and a line that breaks (`objectives::Line`). A second helicopter flight (`EnemyFlight::flights`), bolder crews when no air defense vehicle is alive (`gunship::bold`), and Mi-28s in the dark. Tanks do not halt to shoot beyond 1.7 km in the dark (`campaign_tactics.cpp`). Enemy strength is shown in words (`countWord`, `strengthWord`) unless recon was bought. |

## Recorded Follow-Ups / Backlog (2026-12-20)

### 1. Multi-window Dynamic pre-battle flow
Splitting the pre-battle command screen into focused sequential windows is explicitly acceptable:
1. **Select Mission** — strategic theater map, operations list, intel, posture, and CP reward.
2. **Tactical Birdseye Preview (F3-style)** — specific battle-area map showing the **starting point**, **objective area**, terrain contours, roads, towns, and forests *before* committing forces.
3. **Task Force / Allies Point Spending** — allocate points and pick attached platoons (plus crew deployment/hull swap) after seeing the exact map and objective.

### 2. F1 CITV (`view == 0`) audit notes (not changed yet)
- Native state machine (`td+0x124`, jump table `0x435600`): `0 = manual`, `1 = scan`, `2 = direct gunner/override`, `3 = slave`.
- Existing hooks do **not** directly disable Scan (`0x438650 -> 0x43519A`) or Override/Direct Fire (`0x4388C8 -> 0x435244 -> 0x43528C`).
- Potential causes of "scan / directing gunner doesn't work":
  - **Designate Target (`0x435129 -> 0x416950`)** casts a zero-width hairline ray through `0x4169FF` (wrapped by `forest_cover.cpp` thin-treeline/3D-grove LOS check). Slight aim miss or cover in front silently returns `0` with no `phrase 21` order.
  - **Scan Mode (`0x43519A`)** only sweeps `+/-15 deg`, never auto-designates, and exits back to `0` on any mouse delta or button (`0x435215`).
  - **Thermal display quirks (`glide_gl.cpp:1767-1795`)**: main-gun muzzle-blast flash blinds the roof-mounted CITV (`view <= 6`), and `uDetectorRows` follows the gunner's 10x zoom flag (`td+0x100 == 1`) on the small console viewport.
  - **`tc_spotter` dwell pause**: `RealisticSightDrawOverlay()` only executes in `GPS (3)` / `GAS (4)`, pausing independent CITV dwell while the player is actually inside `F1 (0)`.
- Follow-up once verified in-game: add small cone tolerance + `[CITV]` log on `0x416950`, exclude `view == 0` from muzzle-blast flash / gunner 10x row count, and confirm keybinds for scan/designate/override.

### 3. Crew comms & AI gunnery follow-ups
- **TC spotter voices** (`src/tc_spotter.h`): `PHRASE.txt` gives the crew roles: `V1` driver, `V2` loader, `V3` gunner, `V4` TC. Fire commands (`Gunner, sabot, tank`), `Traverse left/right` and the gunner's `Identified` are spliced at runtime from stock `Game\speech` clips. A main-gun kill gets `Target! Cease fire!` from the TC, a vehicle left burning `He's burning!`. Only `steady.wav`, `on.wav`, `over.wav`, `short.wav`, `target_cease.wav` and `burning.wav` are drop-ins in `Sound\tc_spotter\` (cloned, see `VOICE_LINES.md`, kept in `assets/voice`, shipped by the installer and portable ZIP).
- **TC spotter timing**: `Steady` / `On` follow the sight's closing rate and may cut `Traverse`; the lines wait for crew speech, and the crew queue lines up behind them. `Over` / `Short` come from the main-gun impact point. Still needs an in-game check (`[SPOTTER]` log lines).
- **AT-8 Overwatch range**: `IsOverwatchMbt()` still chooses `AT-8` at `1200–4000 m`; verify how the new in-flight ATGM drift (`1f39de9`) feels when crossing/jinking before adjusting standoff range.
- **FCS dispersion**: `d0b1cec` / `dd29c48` calibrated primarily on T-72B1 so far; revisit BRDM-2, BMP-1/2/3, ZSU-23/4, 2S6, T-80U/T-90E after more range data.

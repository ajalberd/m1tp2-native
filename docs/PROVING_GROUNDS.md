# Proving Grounds

[Back to the README](../README.md)

Click **PROVING GROUNDS** in the launcher. The game goes straight into the range with your last setup and opens in the gunner's sight, with no menus, briefing or map to click through. **Range setup** next to it changes the forces, terrain and rules first. In the range, **F12 → Range** changes the setup, restarts on the spot or returns to the main menu. If you started the game normally, use **F12 → Range → Start the range** at the main menu. The original training missions stay intact and campaign battles are excluded.

**With friends on the LAN.** Click **Host on LAN** in the launcher's **Range setup**, or tick **Practice range** in the Waiting Room, then press **START**. Up to four players share one range: the same targets and bunkers, and one hit feed that names the tank that fired. The host sets it up, changes the live settings with **F12 → Range** and ends it for everyone. The platoon needs a campaign under way, but the battle changes nothing in it and repairs, losses and time are not counted. Untick the box to go back to the campaign.

- The default exercise puts one BTR-90 about 1,200 m ahead of your M1A2 on open ground in Iraq. Both vehicles are protected. The player gunner starts on hold fire so that he does not shoot before you do in the sight. The first time you go to the hatch (`F7`), the chase view (`F8`) or an external view he fires at will. `H` and `F` change it at any time. Sight lines, AI spotting, reload times and ammunition types still follow the simulation.
- Select **MG bunker** for a sandbagged PKM nest or **AT bunker** for a concrete position with stock AT4 infantry. Start at 300–1,000 m in Iraq. The MG crew does not fire beyond about 1,000 m, nor the AT crew beyond about 700 m, and the panel warns you when a bunker is too far away. A force can have up to four, lined up 100 m apart, and you can add as many forces of them as you like. Each one faces the initial player position. The Iraq range is level for these exercises. Campaign terrain stays unchanged.
- The MG crew holds fire on a buttoned-up tank or IFV beyond 400 m, so it can stay hidden until you are close. It opens up when your commander is out of his hatch, when it is hit, and on infantry and light vehicles at any distance it can reach. Its fire can hit an exposed commander. The rounds spread with distance: roughly half hit a tank at 400–600 m and a quarter at 1,000 m.
- Once the MG crew opens fire, it fires six 100-round belts at 10 rounds per second with about four seconds between belts. The label shows **Reloading** or **Empty**. Suppression pauses fire without replacing the belt. Reset to replenish the bunker.
- Adding the first bunker turns off **Invincible targets**. Aim at the central structure. A direct HEAT or MPAT hit destroys the MG nest. The AT position needs two. Direct STAFF hits also count. Coax or .50 cal fire from in front of the slit suppresses the crew for four seconds at a time. Sabot suppresses the crew for eight simulation seconds and leaves the structure intact. A surviving crew can fire again after suppression. Further hits restart the timer. With target protection enabled, all four main-gun rounds suppress only.
- The bunker label shows readiness, damage or destruction. Only the central structure intercepts projectiles. The loose earth and outlying bags are decorative. There is no vehicle collision or splash damage to the crew. Reset the exercise to restore the bunker and its crew.
- **Movement** sets what a force does. New tank, carrier and scout forces attack. Forces in a saved setup keep what they had.
  - **Attack** and **Defend** give the orders of a campaign battle and turn on the campaign tactics for that force (Realistic Combat AI has to be on). An attack comes in stages: high ground 3 km out in column, 2 km, in wedge to 500 m, then fast through to 1 km past your start. A force that starts closer begins with the stage ahead of it. Tanks take turns to stop and fire between 900 and 2,900 m, and part of a platoon swings out to the side. A defense takes the best ground within 500 m, digs in and spreads its wings.
  - **Waypoints** follows up to four points with the same tactics. Right-click the map to add one for the selected force, drag it to move it, and right-click it to remove it. Supply trucks and other vehicles can follow waypoints too.
  - These forces weave and use cover under fire even with **Invincible targets** on. The other movements do not then.
  - **Maneuver drill** is a fixed range script. A BTR-90 unloads its infantry and pulls back to one side. Of two or three tanks, one holds and the rest move. With four, two hold and the outside pair move to offset positions. Forces of one tank each work together: the first holds and covers while the others move. The drill is not offered when there is only one tank on the range.
  - **Patrol** drives back and forth. **Hold position** keeps the original grouped halt order.
  - The ready-made forces defend where something is emplaced, and attack otherwise.
- Select **BRDM-2** or **BRDM-3 TD (AT-5)** for reconnaissance or missile trials. The ZSU-23/4 has moving and stationary presets. With Realistic Combat AI, a Shilka tracking a ground vehicle retains its gun selection between 16-round bursts. Ammunition, line of sight and target acquisition still apply.
- **Forces** lists everything on the range, up to eight forces. Select one in the list or on the map to edit its type, count, distance, bearing, cover and movement below. Drag a marker on the map to move that force. Your tank is in the center and straight ahead is up. Force 1 is the main target, which must be an enemy. Friendly aircraft head for it.
- **Cover** belongs to the selected force. To dig in a tank, select it and choose **Tank revetment**, **Camouflage net** or **Revetment and net**. Infantry and bunkers can use a net or a trench. Choosing cover makes the force hold position. Aircraft and the moving ZSU-23/4 cannot use it.
- **Load a ready-made force** fills in a mixed exercise, such as a fortified line, dug-in tanks, an SA-3 site, a supply convoy or an air battle.
- The target list includes the SA-3 launcher (up to five), P15 radar, ZPU-23, SA-13, SA-15, T-72M1, MT-LB, SRBM and MLRS launchers, howitzers, mortars and supply trucks. The SA-3, P15 and ZPU-23 are fixed emplacements. SA-3 launchers only engage aircraft.
- **+ Enemy air** and **+ Friendly air** put aircraft in flight at the chosen distance and bearing. Friendly flights start behind you by default. Enemy types are the Mi-24F, Mi-28, Ka-36, Mi-8 and Su-25, and these can also be the main target. Friendly types are the AH-64A, AH-64D, A-10, UAV, OH-58D, RAH-66, AH-1W and AV-8B. Enemy aircraft head for you and friendly ones for the main target. After that the game's AI chooses its own targets, including other aircraft, so there is no movement choice. UAVs hold position. Clear **Invincible targets** to allow losses, since it protects aircraft on both sides.
- **F12 → Range → Show unit labels** toggles model names and horizontal distance from your tank for vehicles and aircraft. Blue marks your side and orange marks opponents. This range-only training aid can show positions behind cover. Turn it off for spotting tests.
- **Fires and bail-outs** in the same panel set a vehicle on fire or make its crew get out. **Enemy on fire** and **Enemy crew bails out** act on the enemy nearest your sight, which the panel names. **My tank on fire** burns your own. Pick how the fire ends: the crew puts it out, the crew bails out, the tank burns out or the ammunition cooks off. They work on protected vehicles too, and the last three outcomes cost that vehicle for good. On a LAN range the host does this to the enemy, and each player to their own tank. This needs Enhanced Damage. **Throw my track** breaks a track on your own tank, so you can watch two of the crew fix it after **Ctrl+R**.
- **F12 → Range** changes protection for either side, enemy fire, player ammunition replenishment and the impact feed immediately. Disabling enemy fire stops new shots. Rounds already in flight continue.
- Choose **Restart with this setup** to rebuild the exercise with a new enemy type, count, distance, bearing, terrain or sky. The debrief and briefing are skipped. Placement uses the game's 100 m grid. Hills, trees and formation spacing can affect visibility and actual range. Sandstorms are available in Iraq.
- The feed shows the four latest impacts and fire events. The panel retains 128 and the game log records each one under `[RANGE]`. **SIM** means a prediction for a protected vehicle. It uses the game's hit zone and armor score and simulates the component, crew and destruction rolls without applying their effects. The score is an internal threshold value, not lost hit points. Each protected hit starts from the actual vehicle state. Protection does not undo earlier damage. Reset the exercise for fresh vehicles.

## Range logs and AI trials

Each exercise writes a timestamped CSV in `RangeLogs` under the game directory. **Clear feed** clears the on-screen history only. A reset starts another file. Each row includes the active setup and time in hundredths of a simulation second since leaving the planner.

- `state` samples each vehicle roughly once per second, including position in metres, side, current target, alive flag and cumulative damage bits. Target selection is a sample of AI behavior. It cannot establish the exact moment of spotting.
- `aircraft` samples each helicopter and jet the same way. `speed_mps` is always zero for these rows, so compare positions instead.
- `heading_deg`, `speed_mps`, `goal_x_m`, `goal_z_m` and `selected_ammo` describe vehicle motion and weapon selection. In a BTR-90 drill, `dismount` records the order and `infantry` samples the troops. Compare their positions with the carrier to verify separation.
- `key` records a queued driving key and `drive` records a manual command sent to the driver. `drive_scan` uses AT keyboard scan codes. Follow `drive_mode` (0 stopped, 1–3 forward, 4 reverse) and signed speed on subsequent state samples to check the response.
- `shot` records a successfully spawned shell or missile from the instrumented weapon paths. `hit` records a vehicle hit that reached armor resolution. Join on projectile ID within one run. A projectile can cause several splash hits. An unmatched shot might still be in flight, strike terrain or hit a dismount.
- `predicted=1` marks protected hits. Live hits report actual new damage bits and immediate kills. Enhanced direct hits include a crew casualty mask. Protected hits preview consequences without consuming armor or igniting fires. Turning on protection cancels an active fire on that vehicle.
- For active simulation rows, `enhanced_damage` identifies the model. Compare `score` with `resolved_score` to see the threshold roll. For enhanced hits, `era_panel`, `era_block`, `era_spent_before` (0, 2 or 4) and `suppression_wear` show local armor and suppression status. Crew response inputs include `experience`, `prior_penetrations`, `system_mask` (including the hit zone's damage mask) and `heavy_ammo`. The `effect` field encodes normal (0), through-shot (1), chemical (2) or multipurpose (3). `fire` on a hit describes its potential outcome (0 none, 1 controllable, 2 evacuation, 3 burnout, 4 cook-off). Follow the vehicle ID for actual `fire`, `extinguished`, `abandoned`, `burnout` and `cookoff` events. A later hit can change the result. The CSV also records session start and end, live setting changes and manual rearming.
- The first ten values in `setup` are the enemy index, count, terrain index, sky index, distance in 100 m cells, bearing in degrees and four switches for player protection, target protection, unlimited player ammunition and enemy fire. Index order matches the range controls. An optional eleventh value is 1 for the maneuver drill or 2 for patrol, and a twelfth is the cover index. Each additional group follows as `;enemy,count,distance,bearing,moving` with an optional cover index. Friendly aircraft are the last eight indices.

After building, run the local Windows test harness with Python 3. It starts a private copy of the game with the current build, installed assets and settings. It uses a hidden OpenGL window, silent audio and the real game clock. The worker starts the planner, requests exterior view and lets the game's AI fight with fire authorized for both sides. It leaves the original training files, campaign and normal game log alone.

```powershell
python tools/run_range.py --enemy bunker-mg --distance 300 --seconds 43 --seed 13 --live --bunker-sabot
python tools/run_range.py --enemy bunker-at --distance 600 --seconds 32 --seed 42 --live
python tools/run_range.py --enemy bunker-at --distance 100 --seconds 7 --sight --snapshot
python tools/run_range.py --enemy t72 --distance 800 --bearing 90 --seconds 45 --live --repeat 3
python tools/run_range.py --enemy bmp2 --count 3 --sky night --seconds 60 --snapshot
python tools/run_range.py --enemy t80 --count 3 --distance 2200 --seconds 6 --sight 10 --snapshot 5 --hold-blue --hold-red
python tools/run_range.py --enemy brdm3 --distance 1400 --hold-blue
python tools/run_range.py --enemy t72 --count 4 --maneuver --seconds 60 --seed 983
python tools/run_range.py --enemy t72 --crew 3 --seconds 52 --seed 42
python tools/run_range.py --enemy t72 --drive-test --seed 983
python tools/run_range.py --enemy t72 --count 4 --campaign-ai --hold-blue --seconds 45 --seed 42
python tools/run_range.py --enemy t72 --count 3 --ally 2 --live --seconds 50 --seed 42
python tools/run_range.py --enemy sa3 --count 5 --distance 1400 --group p15:2:1600:0 --group zpu23:2:1300:15 --group zil:4:1500:350:move --live
python tools/run_range.py --enemy bunker-mg --count 3 --distance 900 --group bunker-at:2:1100:20 --group t72:2:1300:345:revetment-net --live
python tools/run_range.py --enemy t72 --count 4 --distance 2000 --group su25:2:4000:20 --group a10:2:3000:180 --group ah64d:2:1200:160 --live --seconds 90
python tools/run_range.py --help
```

To compare how enemy helicopters and tanks fight before and after a change, run the same exercises on two builds. The report counts kills, shots, hits and the closest approach. `--suite` is `helo`, `tank` or `attack`:

```powershell
python tools/check_ai.py run build/ai-new --binaries build --suite helo --seeds 4 --seconds 100 --jobs 8
```

Enemy tanks react to incoming fire on the range only with **Invincible targets** off. `M1TP2_RANGE_AIR=1` gives your tank MPAT alone with the fuze on Air. `M1TP2_RANGE_COAX=1` makes helicopters within 1,700 m feel a steady coax burst. `M1TP2_RANGE_TC_HIT=1` takes out your commander while the crew is talking.

Use `--attack` or `--defend` for the main target and `:attack`, `:defend` or `@right,ahead` waypoints (100 m cells) on a `--group` for campaign orders. Use `--campaign-ai` to exercise contact reactions with intact native platoons. The separate `--maneuver` drill uses scripted individual elements. `--ally` puts a requisition platoon in front of a non-firing observer. `--battle path/to/battle.txt` loads a trusted scenario in a scratch worker and preserves its roster and orders. In this mode the battle file determines the map and forces, and the CSV setup column only describes the worker options. Training does not run campaign debriefs or build the director's extra scenery.

Run `./build.ps1 -TestCampaign` for director, theater migration and requisition checks. From the build folder, `./campaign_test.exe "D:\GOG Games\M1 Tank Platoon II"` also uses a copy of the installed Poland terrain and, when available, the current Poland mission. Run `python tools/requisition_trials.py build/new-trials --run --csv build/new-trials.csv` to repeat the live comparison.

Use `--cover net|trench|revetment|revetment-net` to build cover around the enemy and `--enemy infantry` for a rifle platoon. `--bunker-facing 90` turns the slit away from the player, and `90:0` turns it back after 15 seconds.

Bunker reports include a `bunker_events` timeline in simulation seconds. The `--bunker-sabot` worker lets the gunner acquire the target normally, then selects a single APFSDS shot and holds further player fire to measure recovery. The `--sight` option starts in the gunner primary sight. Use `--live` to allow permanent bunker damage in command-line trials.

The command line keeps the original grouped orders unless you request `--maneuver`. Choose `brdm` or `brdm2` for the scout, `brdm3` for the missile carrier and `shilka` or `shilka-static` for the two ZSU presets. Use `--hold-blue` for a passive Abrams gunner. Use `--crew 0` through `--crew 3` to test synthetic Poor through Excellent crews without campaign progression. The `--drive-test` exercise presses full speed, stop, reverse and stop alongside an ammunition key, then checks commands and actual speeds. Use the default Iraq location for this test.

Use `--game` for a different installation directory and `--binaries` to select a build. Each run prints a JSON summary and saves its CSV and native log in `build/range-runs`. The optional snapshot captures the game at three seconds. Failed runs retain their private directory for diagnosis.

Use `--damage stock` or `--damage enhanced` to override the model for a worker. For a controlled test run `python tools/run_range.py --fire-test --live --seconds 12 --snapshot`. Both sides hold fire. Five scripted ignitions exercise suppression, evacuation, burnout and a T-72 cook-off. Add `--interior` for the gunner view. Omit `--live` to check that protection blocks the scripted fires. `--bail-test` lets the enemy fire at a protected player for 15 seconds and then orders its crews out. It fails if an abandoned vehicle still fires or drives on, or if a crew does not climb out.

The default protects both sides and refills player ammunition. Use `--live` for attrition tests and `--hold-red` for a passive opponent. The harness runs individual range encounters. Randomness and the copied settings can affect results, and the scenario does not represent a full campaign. Compare multiple live trials across distances, bearings and terrain before drawing balance conclusions.

## Weapon effectiveness with Enhanced Damage on

See [weapon research](research/README.md) for the enhanced sweep, preserved stock comparison and live verification procedure. Run `python tools/enhanced_effectiveness.py` to generate `build/weapon-balance-v2/report.html`.

## Weapon effectiveness with Enhanced Damage off

Run `python tools/range_effectiveness.py` with Python 3.10+, NumPy and pefile. The tool reads the installed v1.2 executable and the single-player ballistics configuration. Use `--game` for a different installation. Open `build/weapon-stats/report.html` for the interactive results. The same folder contains a roster, inclusive integer-metre intervals, a 100 m grid and model metadata.

The model starts with a confirmed direct hit on a fresh target. It evaluates the game's armor zones separately, including the roof override. It applies the original integer arithmetic and counts every distinct random state used by the damage rolls. The results exclude flight, misses, prior damage, spotting and reload times. The 2.5 m impact offset affects blast calculations. The interval and grid files also include kill probabilities at offsets of 1 and 4 m.

The roster covers all red unit rows, including variants and the unarmed range target. IDs distinguish similarly named entries. Each row describes the result **if the round hits**. The enhanced AI's target mask and range window are separate filters. Range uses projectile travel as a proxy for target distance. Supplemental mounts, excluded targets and out-of-range rows do not imply that the AI can take those shots. The extended window ends just below 125% of nominal maximum for unguided weapons. Range checks use strict bounds. Equipment hit rolls apply to scores of 81–100. A score above 100 triggers a separate destruction roll.

To validate a build, use isolated live exercises with `--seed`. The runner sets the game's random state at planner START and increments it for each repeat. Timing can still vary. Keep logs from the same build and configuration together. Install Unicorn for the optional checks against the original x86 damage code.

```powershell
python tools/run_range.py --damage stock --live --seed 42 --enemy t72 --distance 800 --bearing 90 --seconds 48 --output build/weapon-checks
python tools/run_range.py --damage stock --live --seed 179 --enemy t90 --distance 800 --bearing 90 --seconds 55 --output build/weapon-checks
python tools/run_range.py --damage stock --live --seed 983 --enemy shilka --count 2 --distance 600 --seconds 50 --output build/weapon-checks
python tools/range_effectiveness.py --verify build/weapon-checks --check-engine
```

The live checks compare armor score and destruction at the recorded impact zone, projectile travel, impact offset, flags and pre-hit random state. The separate engine checks exercise score, component bits and destruction decisions at interval endpoints for four fixed seeds. Rerun validation after changing weapon data, hit resolution, the executable or ballistics settings.

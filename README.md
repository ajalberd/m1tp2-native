# M1 Tank Platoon II — Native Modernization & Modding Runtime (`m1tp2-native`)

A **100% native SDL3 + OpenGL 3.3 Core + Dear ImGui** modernization, HD renderer, True Hor+ widescreen patch, gunnery/FCS overhaul, GUI launcher, and modding framework for MicroProse's **M1 Tank Platoon II (1998)** on modern Windows (Windows 10 / 11).

**Zero third-party compatibility wrappers required** — no DxWnd, no DDrawCompat, no dgVoodoo2.

> **Note:** This repository contains **no copyrighted game assets or original executables**. You must own a legal copy of *M1 Tank Platoon II* (e.g., from GOG.com or retail CD v1.2).

---

## Screenshots & Gameplay Demo

| 3D Woodland, Powerlines & CAS (21:9 Ultrawide) | Realistic Gunner's Sight (F4 GPS) |
| :---: | :---: |
| ![A-10 Warthog flying low over dense 3D woodland and high-voltage powerline corridor](docs/previews/example_a10_woodland.jpg) | ![Realistic F4 GPS gunner sight looking across a village with utility poles, burning silos, and enemy armor](docs/previews/example_realistic_gps.jpg) |

**Gameplay Demo (41 s, 720p H.264, 3.5 MB)** — M1A2 TIS thermal engagement, gunnery, and battlefield audio:

[![M1TP2 Native gameplay demo — click to watch (MP4, 41s, 720p)](docs/previews/example_gameplay_poster.jpg)](docs/previews/m1tp2_native_demo.mp4)

> Click the thumbnail above to watch or download [`docs/previews/m1tp2_native_demo.mp4`](docs/previews/m1tp2_native_demo.mp4) (transcoded from 1440p60 AV1 to 720p30 H.264 for broad browser/player compatibility).

---

## Features

- **Native GUI Launcher (`m1tp2_native.exe`)**:
  - Clean **SDL3 + OpenGL 3.3 + Dear ImGui** startup launcher (with `--launcher`, `--no-launcher` / `--play`, and `--war-college` / `-w` CLI flags) with **proportional window scaling** and crisp high-res TrueType fonts (`segoeui.ttf` @ 28px) that scale smoothly when maximized on 1440p / 21:9 / 4K displays.
  - Side-by-side Launch Cards for **M1 Tank Platoon II** (automatically bypasses Windows 11's broken `sysmain.sdb` `EmulateHeap` shim via an NTFS hardlink `M1TP2_bin.exe`) and **War College / DSG** (`Dsg\OMOPLAY.EXE` via `otvdmw.exe` or GOG's bundled BoxedWine with no console flash).
  - Built-in **Manuals & Quickstart Reference Bar**: 1-click links to your local **Official Game Manual (`M1_Tank_Platoon_II_Manual.pdf`)**, **v1.2 Patch Notes (`M1TP2Readme.txt`)**, **Original ReadMe**, **`mods/` Folder**, and an embedded full-window **Quickstart Keyboard & Gunnery Layout** image viewer (`docs/M1TP2_Quickstart_Keys.png`) with `Fit / 100% / 125% / 150%` zoom and trilinear mipmaps.
  - One **Settings** page for display, sound, campaign mode and controls, plus Joystick, LAN co-op and Updates tabs. It shares `m1tp2_recomp.ini` with the `F12` menu.
  - The renderer, draw distance, fog, trees, terrain, lighting, damage, crews, enemy AI and sights are fixed in v2.0, because missions and spotting are built around them. Older INI files keep your own choices and drop the rest.
- **High-Precision 100 FPS Frame Pacing & Native 4-Channel Audio Mixer**:
  - Replaces M1TP2's 1998 `GetTickCount() / 10` timer (`0x438CB0`, 15.625 ms quantum) and `>= 20 ms` frame cap (`0x41E386`) with a microsecond `QueryPerformanceCounter` timer and **100 FPS Mode** (72 FPS with 144 Hz VSync, 100 FPS with VSync off / G-Sync VRR) while preserving authentic `1x` simulation speed.
  - Hooks `MPSSNDR.DLL` (`0x449C10` / `0x449C60` / `0x449CF0`) for a live logarithmic dB **Audio Mixer** (`Master`, `Music`, `Weapons/SFX`, `Engines & Tracks`, `Crew Radio / Voice`, and `Mute All`) in both the Launcher and `F12` Overlay.
- **Native HD OpenGL 3.3 Glide Renderer, Cockpit HUD Parity & Extended Draw Distance**:
  - Implements all 32 Glide 2.43 functions natively in OpenGL 3.3 at your **native monitor resolution** (1080p / 1440p / 21:9 / 4K), including full Glide `GR_ASPECT_8x1..1x8` non-square texture aspect ratios, bounds-guarded texture uploads, and hardware-exact post-LFB `grDrawLine`/`grDrawPoint` rasterization (restoring the GPS/GAS tank hull & turret indicator dial and TC CITV lines).
  - Hardware **MSAA** (up to 8x), **Anisotropic Filtering** (up to 16x), **Trilinear Mipmaps** with neighbor-RGB chromakey edge bleeding, **Extended Draw Distance & Terrain LOD** (6 km, with matching terrain LOD and fog; vehicles keep their full hull and turret model 2, 4 or 6 times farther than stock, past 6 km through the 10x sight for tanks), and live gamma control.
  - Automatically redirects Direct3D selection in `game.cfg` into Native Glide HD.
- **3D foliage** adds passable hedgerows, woodland stands and small groups of trees or desert scrub.
  - Trees use a limited palette and coarse leaf clusters, with simpler geometry in the distance.
  - Forest interiors fill in within 1.8 km of the camera.
  - Trees and brush replace the flat forest walls and raised canopy. Night lighting follows the sky palette.
  - Solid green forests block vehicle entry and sight through the canopy. In single player, vehicles can cross thin treelines and flatten brush. LAN retains the original movement rules.
  - Thin treelines and open-field groves block spotting and AI fire control, as the trees you see suggest. Shells in flight still pass thin brush, and dense forests stop both.
- **Enhanced 3D Binaural Spatial Audio & Hit Feedback**:
  - Dedicated **48 kHz binaural 3D spatial audio engine** (40 one-shot + 30 loop slots via SDL3) with interaural time/level difference (ITD/ILD), head-shadow & rear-hemisphere pinna cues, live turret/camera listener tracking, speed-of-sound propagation delay, distance air absorption, interior buttoned-up vs. open-hatch acoustics, and authentic logarithmic engine/gunfire balance.
  - **Visceral Hit Feedback, Ricochet SFX & Realistic Gunner's Sight (F4 GPS & F5 GAS)**: directional hull/sight jolts, autocannon brow-pad rattle, synthesized interior/exterior steel ricochet clangs, true optical FOV (18°/6° GPS, 8° GAS) with full-frame 640×480 eyepiece rendering, authentic M1IP/M1A2 TIS thermal detector emulation (WHOT/BHOT + bloom/blindness), spring-damped eye-box shading, and clean red LED data readout.
- **Dynamic World, Realistic Combat AI & Campaign Director**:
  - **Enhanced Terrain Relief**, **Smart A* Rural Roads**, **3D Infrastructure & Gulf Oilfields** (HV pylons, roadside utility poles, pumpjacks, derricks, burning wellheads), and **Populated Worlds** landmarks.
  - **Realistic Combat AI**: 30/70 OPFOR MBT overwatch/assault weapon doctrine, fixed BMP-3/T-72/T-80/AH-1W weapon selection & attack-helo approach behavior, and **lighting-aware OPFOR night/twilight/sandstorm optics & long-range gunnery degradation** (reflecting non-thermal 1990s OPFOR sights vs. US Gen-2 FLIR).
  - **Dynamic Campaign Director** with multi-offer operational missions, HVT raids, strategic theater effects (IADS, fuel, artillery, airbase), and live 3D mission brief toasts.
  - The renderer includes two meshes per species. [Custom OBJ/MTL models](docs/FOLIAGE_3D_MODEL_SPEC.md) load from the game root's `foliage` folder at startup and override their slots in all three styles.
- **World lighting** affects terrain, 3D foliage and opaque scenery. Thermal views skip these effects. **Light graphics for slow PCs** turns off the cast shadows and ambient occlusion.
  - **Daylight shading and cast shadows** shades slopes and projects filtered shadows in a 768 m square around the camera. Plants use their moving meshes. Buildings use their bounds and vehicles use a simplified shape that follows their position and heading.
  - **Ambient occlusion** adds soft contact shading beside walls, vehicles and vegetation in a 256 m square, including at night. Building and vehicle lighting also works with stock foliage.
  - **Flash and explosion lighting** and **Burning wreck light** share up to six warm lights per view. Visible fires take priority over off-screen lights. Wrecks cast flickering light on nearby ground, plants and scenery through both stages of the burning plume. Smoke screens stay dark. These lights are softer in daylight and can spill through walls.
  - **Weather-dependent sunlight** adjusts the light colour, shadow contrast and sun angle for the mission sky and visibility. **Atmospheric haze** blends distant scenery toward the horizon colour beyond 120 m. It follows the 3D fog distance setting and switches off with fog.
- **Autocannon fire** adds a hot core and a short, tapered trail to live 20–30 mm rounds. Head-on rounds appear as bright points. Flashes vary with calibre and each shot, with a brief flash of light. Ground vehicles and helicopters also leave small puffs of muzzle smoke. The renderer keeps up to 1,024 shot events separately from the game's 512 objects, so a busy scene can still show the gun firing when the game skips its stock flash. These effects leave spotting, damage and ammunition unchanged.
- **Vehicle dust** trails behind moving ground vehicles and builds with speed. It is heavy on the desert maps, lighter on farmland and faint there under low cloud. It drifts, lifts and fades within about seven seconds. Like the gun smoke, it stays out of the game's 512 objects and does not affect spotting.
- **Refineries and airfields** on the populated maps are modeled as whole sites. A refinery has storage tanks behind an earth bank, gas spheres, distillation columns, pipe racks and a burning flare stack. An airfield has a 1,200 m runway, taxiways, hangars, hardened shelters, parked jets and a control tower. Every structure blocks vehicles, shells and sight. HEAT and artillery wreck them, and a holed tank burns for the rest of the battle. The hardened shelters survive tank rounds.
- **Shell impacts** show at long range. They play the game's own explosion and dirt frames, enlarged with distance so you can see the fall of shot past 3 km. A sabot hit is a white flash and a spray of burning fragments with little smoke. They use no game objects, so a battlefield full of burning wrecks no longer hides them.
- **Improved vehicle avoidance**: in single player, drivers check for buildings, berms and moving traffic before turning. This affects local steering and leaves the assigned waypoints intact.
- **True Hor+ Widescreen 3D + Smart Per-View Auto-Aspect**:
  - Hooks M1TP2's 3D projection (`0x459A5D`), frustum classifier (`0x4599ED`), and 3DZ bounding-sphere culler (`0x44DF1D`, replacing 1998's overflowing 32-bit `shl eax, 9` check with 64-bit sphere-plane math) for **true Hor+ widescreen** (zero stretching, zero left/right edge pop-out even on 21:9 / 32:9 ultrawides).
  - **Smart Auto-Aspect** (default):
    - **TC Outhatch `.50 cal` (`F7`)**, **Chase View (`F8`)**, and **External Views** render full-screen edge-to-edge in True Hor+ widescreen while keeping the `.50 cal` grips, cursor, and HUD text un-stretched in a centered 4:3 safe zone.
    - **Commander's `.50 cal`**: while you are in the gunner's sight (`F4`, `F5`), your commander engages infantry and light vehicles he can see: vehicles within 1,800 m and infantry within 1,300 m, less at night. On the move he is less accurate and waits for somewhat closer targets. The gun fires about 550 rounds a minute, in the hatch view too. He holds fire when friendlies are in the way or your tank is hidden under a net, and leaves you the last 100 rounds. From the chase view (`F8`) and the external views you can watch him at work: he stands in his hatch, turns the cupola and gun to his target and drops inside under fire. On the LAN you see the other players' commanders too. Infantry with rifles and machine guns shoots at him within 500 m (rifles) or 800 m (machine guns) while he is up, and MG bunkers within about 1,000 m. A hit takes him out of the crew. `J` switches between automatic (he ducks under fire), up and down. In the hatch view you are the one exposed. Turn it off in the launcher's settings or under F12.
    - **Tactical Map / Battleplanner (`F3`)** is **Auto Aspect-Native (4:3)** by default so the 10 km × 10 km square map never stretches on 16:9 or 21:9 ultrawide displays.
    - **Interior Cockpits (`F1`/`F2`)**, **GPS Sight (`F4`)**, **Circular GAS Tube (`F5`)**, **Vision Blocks (`F6`)**, and **2D Menus/Briefings** stay crisp **4:3**.
- **Gunner Sight Mouse Precision, Joystick Disable & 90° Broadside FCS Fix**:
  - **Precision Stick (Default)** eliminates M1TP2's `640×480` quantization and 10x-zoom `÷8` integer-truncation deadzone (~75px at 1080p) using sub-pixel floating-point tracking and fractional turret accumulation (`0x43594F`, `0x41705D`, `0x41728C`) with adjustable sensitivity (`0.25x–3.00x`).
  - **Mouse lock (default: on)**: click into the sight and the cursor cannot slip onto a second monitor. Right-click releases the turret and the mouse. Switch it off in the launcher's settings or with **F12**.
  - **Direct Raw Mouse** option uses raw SDL relative mouse deltas for 1:1 aiming (capped to the real M1A2's ~42°/s turret slew rate).
  - **Disable Joystick / Gamepad (Default: On)** intercepts WinMM joystick IAT calls (`joyGetPosEx` / `joyGetDevCapsA`) so plugged-in HOTAS/pedals/gamepads never cause unwanted turret or steering drift unless you want them enabled.
  - **Smooth FCS Lead (Default)** hooks `SpawnBallisticShell` (`0x406B74`) to replace M1TP2's unclamped single-frame `turretDeltaYaw` spike with a **0.45s exponential moving average** + `35 m/s` cross-speed clamp — fixing the classic 90° broadside overshoot while driving. A damaged lead computer or laser is shown in the sight, and the gun then needs manual lead or ranging.
- **Dear ImGui In-Game Settings Overlay (`F12` or `Insert`)**:
  - Settings, Campaign (the current operation, order of battle and crews), Range, Keys, Diagnostics and LAN co-op, saved at once to `m1tp2_recomp.ini`.
- **Stability & Crash Diagnostics**:
  - Hooks M1TP2's VC5 `crt_free` (`0x45C730`) alongside `TrackedAlloc` to prevent cross-heap frees when exiting the Configuration menu, plus a Vectored Exception Handler that rotates `m1tp2_recomp.prev.log` and appends full module+RVA stack traces to `m1tp2_crash.log`.
- **Dynamic Campaign AI-Front Bugfix & Live Campaign Intel HUD**:
  - Fixes a genuine 1998 MicroProse bug in `SimulateOtherFronts` (`0x42A395`) that forgot to divide your permille win score (`0..1000`) by `10` when simulating the other 3 AI fronts — restoring a genuine strategic tug-of-war across the theater.
  - Displays a sleek **Campaign Intel Sidebar** in the unused 16:9 right margin on Campaign Map & Briefing screens showing your exact **Winning / Contested / Losing** status, **Win-Rate Gauge** vs. the hidden checkpoint thresholds, **Battles & Hours Clock**, and live progress bars for all 4 theater fronts (`RED`, `GRN`, `YEL`, `BLU`).
- **Platoon Radio Chatter & Radio Subtitles**:
  - Friendly platoons now speak the platoon-net radio lines that shipped with the game but were never used: **CONTACT / SPOTREP**, **SHELLREP**, **CASREP**, **"taking heavy fire"**, **"cease fire, you just shot a friendly"** and **"FRAGO received, wilco"** after your orders. Calls are queued so they never talk over your crew, and a contact is only reported while it's visible on your map.
  - Optional **radio subtitles** keep the last 5 radio calls as text in the top-left corner, including the game's own artillery, air support and HQ traffic.
  - The map's platoon boxes are titled with the radio callsign the platoons use on the air, e.g. `TROLL (MBT 3)`.
- **LAN Co-op Campaign (up to 4 players)**:
  - Replaces the 1998 DirectPlay 3A layer (16 wrappers at `0x419B00`–`0x41ABC0`) with a native Winsock2 LAN transport: UDP auto-discovery, TCP host relay, main-thread dispatch (no more receive-thread race on the sim ring buffer), no legacy Windows features or pop-up dialogs. Any connection type in the Multiplayer menu now uses it.
  - The host keeps the campaign save while up to 3 friends crew Tanks 2–4, using the game's own Waiting Room, briefing, battle and debrief. See [`docs/LAN_COOP_CAMPAIGN.md`](docs/LAN_COOP_CAMPAIGN.md).
- **Native Modding VFS (`mods/`), JSON Unit Overrides & Asset Toolkit (`tools/m1tp2_modtool.py`)**:
  - Hooks `CatalogLookup` (`0x427120`) and `crt_fopen` (`0x45C560`) so loose files in `mods/<mod_name>/` override **any asset** in `Game\m1.cat`, `Game\3dz.cat`, or loose `BATTLES\`, `World\`, `Cockpits\`, `Campaign\`, and `SOUND\` folders — with **no 255-entry `over.txt` limit** and no edits to stock archives.
  - Supports live **JSON Unit & Ballistics Balance Overrides** (`mods/<mod>/units.json`) across all 94 embedded vehicle/unit definitions (`0x479A80`).
  - Included Python 3 CLI (`tools/m1tp2_modtool.py`) unpacks/repacks `.cat` archives (automatically recovering **94.8%** of `3dz.cat` and **90.6%** of `m1.cat` filenames), exports `.3dz` 3D tank models with UVs to Blender-ready `.obj`/`.mtl`, and dumps all 94 unit structs to JSON.

---

## Enhanced damage

**Enhanced damage** applies in single player and in LAN co-op, where the PC that owns a vehicle decides each hit.

- Direct hits on vehicles use the game's hull, turret and roof zones. Kinetic penetration follows the ammunition table through the last range point, then tapers toward zero. Chemical penetration stays constant with distance. Oblique hits reduce the score relative to the struck hull or turret face. Roof attacks skip that adjustment.
- Component damage becomes progressively more likely between scores 70 and 90. Penetration chance rises from 0% at 88 to 100% at 112. Deeper penetrations raise the destruction chance toward the vehicle's original value. The game still applies its existing equipment masks, track and engine damage, and mission-kill rules. Splash hits, fixed sites and the unarmed T-72 range target use native resolution.
- Reactive armor is tracked by panel within each zone. Front and rear faces split left and right. Each side splits fore and aft. The first qualifying heavy round stopped by a panel halves its rejection chance. A second exhausts it for the battle. Other panels keep their protection.
- On lightly armored vehicles, a large sabot round can pass through with less crew and catastrophic damage. HEAT and MPAT retain more effect after penetration. A thin tank side alone does not trigger this rule. Ground gunners consider range, armor angle, rejection chance and ammunition effects. They conserve STAFF for difficult shots and account for its roof attack. Manual selection is unchanged.
- Crew experience, casualties, mobility damage, fighting ability, previous penetrations and suppression wear influence firefighting and evacuation. Fire suppression takes damage separately in the hull, engine bay and turret. These are gameplay approximations.
- Some penetrations ignite fires. A surviving crew can put one out, evacuate or lose the vehicle to burnout or an ammunition cook-off. The clock runs in simulation time. Evacuation takes the vehicle out of action and preserves surviving crew in the debrief. There are no dismounted crew actors. A loaded T-72, T-80U or T-90E uses the game's turret throw on a cook-off. Other vehicles use the normal wreck effects.
- Interior views show smoke, heat, a fire warning and a brief flash on catastrophic loss. Heat rises during uncontrolled fires and fades as crews suppress a fire. It slows main gun reloads and impairs AI spotting and aim. Exterior flames and smoke share the gunfire renderer. Burning wreck lighting controls their local light.
- Campaign recovery applies to the player's four Abrams slots. Victory permits retrieval of abandoned tanks and repairs one level of suppression damage. Each 12 full hours between battles repairs another level. Destroyed and unrecovered vehicles return with fresh suppression systems. Each outstanding level adds three percentage points to fire risk on a subsequent nonlethal penetration in that compartment. The latest repair record lives in `m1tp2_repairs.bin` alongside the game. Different profiles, earlier battle totals and rewound clocks skip the record. Recovery preserves the original save format and leaves crew progression to the personnel system.

## Individual campaign crews

**Individual campaign crews** applies to single-player campaigns. **F12 → Campaign** shows ratings, decorations, current activity and the last bonus for each station in the four Abrams.

- Commander and gunner ratings affect AI contact acquisition and reaction. Gunner skill affects AI aim and ranging. The player keeps manual aim.
- Loaders affect main-gun reloads and ammunition changes. With enhanced damage, leadership, loader experience and medals also affect the response to fires.
- With Better Driving, driver skill affects obstacle lookahead and the return to formation. Professional and Excellent drivers slow on a clear approach to an assigned position when the terrain toward a tracked target can screen the lower hull. The driver does not choose a new waypoint.
- The native personnel screen, promotion and award rules remain available. Medals contribute to composure even when the stock award rating is full. New casualty replacements start with at most 12 practice points and retain their native rank and award attributes.
- On a completed battle, surviving crew can earn up to three additional practice points each, capped at 50 in the native record. Commanders earn credit for distinct vehicle contacts and a win with contact. Gunners earn credit at one, three and six main gun hits. Drivers earn credit at 250, 1,000 and 2,500 m. Loaders earn credit at two and five completed loads and for successful firefighting. The game skips bonus updates if the campaign, battle count or crew identity fails validation.

**W** and **S** step the throttle one notch per press through reverse, stop, 1/3, 2/3 and full, like the up and down arrows. **N** stops the tank and **Y** switches thermal between white-hot and black-hot, which used to be on S and W. **Shift+S** still stops the platoon and **Shift+W** still forms a wedge. The map view keeps the original keys.

In single player, direct speed keys and vehicle stop take manual control like the arrow keys. Select Auto Drive to resume the original route. A stopped tank still takes time to brake. The input queue keeps a second key in the same frame from overwriting a movement command.

## Campaign counterattacks

Native defense turns always take priority. After two completed operations, an enemy breakthrough or a flank pulling back can trigger a defense board. After three, an advance on your own front can provoke a counterattack. Fuel and artillery raids suppress those early triggers. After four operations without a defensive response, enemy reserves regroup regardless. The briefing shows the reason. Opening the briefing again does not consume the turn.

Choose a fighting delay, a spoiling raid against enemy air defenses or artillery, or a fortified position. Both defenses mark the same 1 km objective for both sides. Reserves stage before moving up. Completing either defense or winning the spoiling raid resets the counter. Version 3 of `m1tp2_theater_state.bin` reads version 1 and 2 records and tracks aviation strength by commander. The native campaign save format is unchanged.

**Enemy air support** appears in the briefing and orders. Medium and Hard operations can draw one OPFOR combat flight, even when NATO has close air support. Easy operations have no enemy combat flights. The native AI decides when to call the flight.

- The final battle always has artillery and attack helicopters, whatever the SAMs are doing. Only a storm grounds the helicopters.
- Suppress SAMs to unlock NATO aviation on Hard operations. During suppression, Dynamic raids favor fuel or artillery targets when available.
- Deny OPFOR its last local airfield to reduce Su-25 sorties. Holding an airfield gives NATO patrols a better chance to intercept jets. Attack helicopters can still operate from forward sites.
- Fuel raids and aircraft losses reduce future flights. Low cloud grounds jets and limits enemy helicopters. Sandstorms ground combat flights on both sides.

**Realistic Combat AI** and **Enhanced Campaign Missions** together enable local reactions in single-player campaigns. A halted tank faces its contact. Part of a tank group can move outward while the rest support it. A BTR-90 can unload and move back after contact, and a stationary Shilka can reposition. Native platoons retain their objectives, weapon selection and firing checks. Movement depends on contact, terrain, orders and mobility. Active reactions appear under `[TACTICS]` in the game log.

### Campaign simulator

Run `./build.ps1 -SimulatorOnly` to build the standalone campaign simulator. It runs without a game installation or graphics interface. Use `--trace` to follow operations and `--save` to test a copy of a commander in memory. See the [simulator guide](docs/DYNAMIC_CAMPAIGN.md#510-headless-simulator) for scripted battles, batch tests and model assumptions.

```powershell
.\build\campaign_sim.exe --lodz --trace
.\build\campaign_sim.exe --days 10 --runs 100 --seed 7 > campaigns.csv
```

In Dynamic mode, the Task Force screen keeps the tactical map on the left and shows your forces on the right. It lets you spend 2 CP per extra requisition point (up to three) or 4 salvage for 12 hours of immediate platoon repairs. The screen shows the cost before launch. Presets use only the free allowance.

The same screen sells battle support. An **artillery barrage** (3 CP) fires five missions at the enemy groups that matter most, never closer than 450 m to friendly units. **Air cover** (3 CP) sends NATO aircraft and intercepts the enemy flight. **Recon** (2 CP) is paid at once and raises the mission's intel to 100%, which also puts a drone over the battlefield. Barrage and air cover are paid after the battle.

## Campaign battlefields and strongpoints

In Dynamic mode, each battle is laid out along the front it belongs to.

- **Attacks** start 3.2 to 4.2 km from the objective, on the side of the last friendly sector. The exact direction and distance vary between battles.
- **Hold** missions start on a line in the open, 300 to 800 m ahead of the sector, facing the next enemy sector. The sector itself is the 1 km objective.
- **The attack on a Hold** is larger than the unit on the map. On Medium three extra platoons join it, on Hard four. Smoke screens the approach, and enemy guns shell your platoons in turn, three times on Medium and five on Hard, aiming at where a vehicle stands. The shells take about 30 seconds to land, so a tank that moves after firing is clear of them. Enemy tanks advance in bounds: half a platoon halts to shoot while the rest drive. BTR-90s race round a flank at the start and the second wave follows on a flank too. Enemy helicopters or jets turn up about two times in three on Medium and nine in ten on Hard, fewer if you wear down their air wing, fuel or airfields. Easy has none of this, and silencing the enemy artillery beforehand stops the shelling and the smoke.
- Enemy infantry only garrisons towns on the enemy side of your start. Berm lines on the map turn to face the attacker.

**Objectives.** Attacks have two numbered objectives, and Hard ones three. The main one wins the battle. The extra ones are always places on the map, such as Nasiriyah Refinery, Safwan Airstrip or Mutla Ammo Depot, and each Iraq sector has at least one 2 to 3 km from its center. On Hard the bunkers on the approach come first, or a second extra site if there are none.

- Clear the main objective and destroy half of its defenders, and the win is yours. It brings home 40% of the ground, and the sites beyond it hold the other 60%. They are marked optional.
- Losing the platoon after the main objective does not cost you the win, but the sector stays contested.
- An ammunition truck waits behind your start line. Once the main objective is taken, **Ctrl+A** calls it for 3 CP, once per battle. Stop within 150 m of it and every tank in the platoon refills in a minute or so. If it is destroyed there is no more ammunition. Attacks without a site beyond the main objective have no truck.
- Pick your main gun ammo on the Task force page: **Balanced** (20 sabot, 12 HEAT, 4 MPAT, 4 STAFF), **Tank killer** (28/4/2/6), **Bunker buster** (12/20/6/2) or your own mix with **-** and **+**. Every tank in your platoon carries the same 40 rounds, and the ammunition truck refills that mix. The page suggests one for the enemy you face. Your choice is kept between battles (`AmmoLoad` in the INI).
- The laser and all rounds use the true size and heading of each vehicle. The original game tested one 4 x 4 m box, so shots at the nose or tail of a side-on tank passed through. The armor face now follows the direction a round came from, so a flank hit is a flank hit anywhere along the side. This works for both sides.
- Take the others in any order. Each is complete when no enemy vehicle is left within 1 km and a NATO vehicle is there. From Medium up a relief platoon arrives after 7 to 10 minutes, so a quick push meets less.
- Each extra objective pays 3 CP. A SAM site also takes enemy SAMs down for 2 battles, a depot silences artillery, a fuel site weakens enemy armor and an airfield opens to NATO. The effects count even if you lose the main fight.
- The game asks whether to leave once everything is done. To stop earlier, end the mission yourself.
- Each completed objective gets a radio call as well as the on-screen message. Battalion calls "Objectives achieved" when the main one falls with others still open. Every other one gets "Good job!" These follow the **Radio chatter** setting.
- The Task force page, the in-game map (**F3**) and the battle panel show the numbers. Hold missions and convoy ambushes keep a single objective.

**Fuel.** Each side has a fuel stock, shown on the **Intel** page. Both start at 75%.

- Depots, refineries and, in Poland, the rear railheads supply it. The refineries in Iraq count double: KKMC, Basra and Burgan. A contested site supplies nobody. The bigger the army, the more it uses.
- Below 30% an army is short of fuel and its units refit at half speed. A short enemy also fields older tanks and fewer aircraft. A short NATO gives you 1 point less for allied platoons.
- A successful fuel raid burns 25% of the enemy's stock, and a fuel site taken as an extra objective burns 15%. Both also leave the enemy short for the next battles, whatever is left in the stock.

**Intel page.** One graph at a time compares NATO with the enemy since day 1: fuel, vehicles, supply or sectors. Enemy figures are estimates, drawn as a shaded band that always contains the true value. Better intel narrows it. Hover over the graph to read any day. The lists below it show the fuel sites, units or sectors behind the numbers. Saves from earlier versions start their record, and their fuel, when first opened.

**Maps.** Scroll to zoom and drag to pan on both the theater map and the battle map of the Task force page. With large text or a small window, hold **Ctrl** while scrolling.

**Winning the war.** At 15 of 20 sectors, or with all four enemy headquarters taken, the board changes to one final battle for Kuwait City (Brest in Poland). It has no deadline. The enemy's strongest unit digs in there, or attacks if you already own the city. Win it with a tank of your platoon left and the war is over. Then choose **Free play** on the same map or a **New campaign**. The enemy wins at 15 sectors.

Attacks other than convoy ambushes meet one or two manned strongpoints: a trench with a rifle platoon, an MG bunker and often an AT-4 bunker, sometimes under a net. The tactical map shows their arcs. Below 60% intel it only marks a suspected position within about 300 m.

After a battle the update screen says what happened, why it matters and what changed elsewhere. On the map, ground gained is hatched in green and ground lost in orange, and an arrow follows every unit that moved. The original campaign update screen no longer appears in Dynamic mode.

**Dug in n/3** measures a sector's defenses. Each level adds stronger positions, keeps one more enemy platoon in place instead of counterattacking, and reduces the ground you gain. Destroy every bunker of a strongpoint to lower it by one for good, even if you lose the battle. Capturing the sector clears it. The enemy keeps digging in on ground it holds, and on contested ground you leave alone.

Digging in also protects the armor around the objective. At level 1 two vehicles sit hull-down in revetments. At level 2 two platoons do, one of them under camouflage nets. At level 3 it is three platoons, all netted. A small attacking force gets fewer. From the front these vehicles stay put and fight with the turret. Turn their flank for about four seconds, by getting more than 75 degrees off their front where they can see you or within 400 m, and the whole platoon backs out, turns its front armor to you and stands again up to 90 m behind its bays. It has lost its cover by then. Hand-placed trenches near the objective are manned too, up to four, when their higher bank faces your start. Their squads come out of the village garrisons.

On **Hold** missions the strongpoints are yours. Contested ground gives you a trench and an MG bunker. A sector NATO owns adds an AT bunker with Javelins and a revetment for each of your tanks. At 75% control or more you get a second position and nets. Heavy sector damage costs one level. Your platoon waits in its revetments until you drive off, set a waypoint or give a movement or formation order. Halt, fire and hold fire leave it there. Enemy HEAT destroys your bunkers in one or two hits.

Bunker crews on both sides only pick targets their slit covers.

The host's strongpoints appear on every PC in LAN co-op. `python tools/run_campaign.py --overlay DIR` tries map files in a private copy without installing them.

## Trenches, revetments and camouflage nets

Run `python tools/map_studio.py`, choose **Iraq**, then use **Tools → Find next fieldwork** to inspect the Mutla Ridge example near grid `0735 1322`. The example is in the populated worlds mod. Enable that mod for in-game rendering.

- **Trench** takes two clicks, 4–500 m apart. Join sections by clicking near an existing endpoint. The pale marks show the higher bank. Choose **Flip banks** to reverse it.
- **Camo net** places a 12 × 8 m canopy. Use **Rotate 45°** or enter a clockwise angle from map east.
- **Revetment** places a three-sided earth berm for one vehicle, open at the rear. Its angle is the direction the vehicle faces.
- Press **Esc** to return to selection. Drag a placement or edit its coordinates, then **Save to Game**. Reload the battle to see changes. Restart the game if the mod gained a new file after startup.

Map Studio backs up `fieldworks.txt` alongside towns and landmarks. Each row uses metres in the form `TRENCH x z x2 z2`, `NET x z angle` or `REVET x z angle`.

Trench and revetment banks stop everything except 120 mm APFSDS, which goes through sand. Units manning a position fire over their own bank. Infantry on a trench floor survive bursts more than 3 m away. A net hides units under it from AI spotting beyond 800 m, until 15 seconds after they last fired. Your own sight can always see through the gaps. Fieldworks do not deform terrain or block vehicles.

## Proving Grounds

Click **PROVING GROUNDS** in the launcher. The game goes straight into the range with your last setup and opens in the gunner's sight, with no menus, briefing or map to click through. **Range setup** next to it changes the forces, terrain and rules first. In the range, **F12 → Range** changes the setup, restarts on the spot or returns to the main menu. If you started the game normally, use **F12 → Range → Start the range** at the main menu. The original training missions stay intact and campaign battles are excluded.

**With friends on the LAN.** Click **Host on LAN** in the launcher's **Range setup**, or tick **Practice range** in the Waiting Room, then press **START**. Up to four players share one range: the same targets and bunkers, and one hit feed that names the tank that fired. The host sets it up, changes the live settings with **F12 → Range** and ends it for everyone. The platoon needs a campaign under way, but the battle changes nothing in it and repairs, losses and time are not counted. Untick the box to go back to the campaign.

- The default exercise puts one BTR-90 about 1,200 m ahead of your M1A2 on open ground in Iraq. Both vehicles are protected. The player gunner starts on hold fire. Sight lines, AI spotting, reload times and ammunition types still follow the simulation.
- Select **MG bunker** for a sandbagged PKM nest or **AT bunker** for a concrete position with stock AT4 infantry. Start at 300–1,000 m in Iraq. The MG crew does not fire beyond about 1,000 m, nor the AT crew beyond about 700 m, and the panel warns you when a bunker is too far away. A force can have up to four, lined up 100 m apart, and you can add as many forces of them as you like. Each one faces the initial player position. The Iraq range is level for these exercises. Campaign terrain stays unchanged.
- The MG crew holds fire on a buttoned-up tank or IFV beyond 400 m, so it can stay hidden until you are close. It opens up when your commander is out of his hatch, when it is hit, and on infantry and light vehicles at any distance it can reach. Its fire can hit an exposed commander. The rounds spread with distance: roughly half hit a tank at 400–600 m and a quarter at 1,000 m.
- Once the MG crew opens fire, it fires six 100-round belts at 10 rounds per second with about four seconds between belts. The label shows **Reloading** or **Empty**. Suppression pauses fire without replacing the belt. Reset to replenish the bunker.
- Adding the first bunker turns off **Invincible targets**. Aim at the central structure. A direct HEAT or MPAT hit destroys the MG nest. The AT position needs two. Direct STAFF hits also count. Coax or .50 cal fire from in front of the slit suppresses the crew for four seconds at a time. Sabot suppresses the crew for eight simulation seconds and leaves the structure intact. A surviving crew can fire again after suppression. Further hits restart the timer. With target protection enabled, all four main-gun rounds suppress only.
- The bunker label shows readiness, damage or destruction. Only the central structure intercepts projectiles. The loose earth and outlying bags are decorative. There is no vehicle collision or splash damage to the crew. Reset the exercise to restore the bunker and its crew.
- **Movement** sets what a force does: hold position, patrol back and forth, or **Maneuver drill**. The drill is only for the main target and is on by default in the launcher and range panel. A BTR-90 unloads its infantry and pulls back to one side. A lone T-72B1, T-80U or T-90E holds its sector. With two or three tanks, one holds and the rest move. With four, two hold and the outside pair move to offset positions. These are preassigned range routes. The simulation handles spotting, fire, obstacles and damage. Choose **Hold position** and reset for the original grouped halt order.
- Select **BRDM-2** or **BRDM-3 TD (AT-5)** for reconnaissance or missile trials. The ZSU-23/4 has moving and stationary presets. With Realistic Combat AI, a Shilka tracking a ground vehicle retains its gun selection between 16-round bursts. Ammunition, line of sight and target acquisition still apply.
- **Forces** lists everything on the range, up to eight forces. Select one in the list or on the map to edit its type, count, distance, bearing, cover and movement below. Drag a marker on the map to move that force. Your tank is in the center and straight ahead is up. Force 1 is the main target, which must be an enemy. Friendly aircraft head for it.
- **Cover** belongs to the selected force. To dig in a tank, select it and choose **Tank revetment**, **Camouflage net** or **Revetment and net**. Infantry and bunkers can use a net or a trench. Choosing cover makes the force hold position. Aircraft and the moving ZSU-23/4 cannot use it.
- **Load a ready-made force** fills in a mixed exercise, such as a fortified line, dug-in tanks, an SA-3 site, a supply convoy or an air battle.
- The target list includes the SA-3 launcher (up to five), P15 radar, ZPU-23, SA-13, SA-15, T-72M1, MT-LB, SRBM and MLRS launchers, howitzers, mortars and supply trucks. The SA-3, P15 and ZPU-23 are fixed emplacements. SA-3 launchers only engage aircraft.
- **+ Enemy air** and **+ Friendly air** put aircraft in flight at the chosen distance and bearing. Friendly flights start behind you by default. Enemy types are the Mi-24F, Mi-28, Ka-36, Mi-8 and Su-25, and these can also be the main target. Friendly types are the AH-64A, AH-64D, A-10, UAV, OH-58D, RAH-66, AH-1W and AV-8B. Enemy aircraft head for you and friendly ones for the main target. After that the game's AI chooses its own targets, including other aircraft, so there is no movement choice. UAVs hold position. Clear **Invincible targets** to allow losses, since it protects aircraft on both sides.
- **F12 → Range → Show unit labels** toggles model names and horizontal distance from your tank for vehicles and aircraft. Blue marks your side and orange marks opponents. This range-only training aid can show positions behind cover. Turn it off for spotting tests.
- **F12 → Range** changes protection for either side, enemy fire, player ammunition replenishment and the impact feed immediately. Disabling enemy fire stops new shots. Rounds already in flight continue.
- Choose **Restart with this setup** to rebuild the exercise with a new enemy type, count, distance, bearing, terrain or sky. The debrief and briefing are skipped. Placement uses the game's 100 m grid. Hills, trees and formation spacing can affect visibility and actual range. Sandstorms are available in Iraq.
- The feed shows the four latest impacts and fire events. The panel retains 128 and the game log records each one under `[RANGE]`. **SIM** means a prediction for a protected vehicle. It uses the game's hit zone and armor score and simulates the component, crew and destruction rolls without applying their effects. The score is an internal threshold value, not lost hit points. Each protected hit starts from the actual vehicle state. Protection does not undo earlier damage. Reset the exercise for fresh vehicles.

### Range logs and AI trials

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

Use `--campaign-ai` to exercise contact reactions with intact native platoons. The separate `--maneuver` drill uses scripted individual elements. `--ally` puts a requisition platoon in front of a non-firing observer. `--battle path/to/battle.txt` loads a trusted scenario in a scratch worker and preserves its roster and orders. In this mode the battle file determines the map and forces, and the CSV setup column only describes the worker options. Training does not run campaign debriefs or build the director's extra scenery.

Run `./build.ps1 -TestCampaign` for director, theater migration and requisition checks. From the build folder, `./campaign_test.exe "D:\GOG Games\M1 Tank Platoon II"` also uses a copy of the installed Poland terrain and, when available, the current Poland mission. Run `python tools/requisition_trials.py build/new-trials --run --csv build/new-trials.csv` to repeat the live comparison.

Use `--cover net|trench|revetment|revetment-net` to build cover around the enemy and `--enemy infantry` for a rifle platoon. `--bunker-facing 90` turns the slit away from the player, and `90:0` turns it back after 15 seconds.

Bunker reports include a `bunker_events` timeline in simulation seconds. The `--bunker-sabot` worker lets the gunner acquire the target normally, then selects a single APFSDS shot and holds further player fire to measure recovery. The `--sight` option starts in the gunner primary sight. Use `--live` to allow permanent bunker damage in command-line trials.

The command line keeps the original grouped orders unless you request `--maneuver`. Choose `brdm` or `brdm2` for the scout, `brdm3` for the missile carrier and `shilka` or `shilka-static` for the two ZSU presets. Use `--hold-blue` for a passive Abrams gunner. Use `--crew 0` through `--crew 3` to test synthetic Poor through Excellent crews without campaign progression. The `--drive-test` exercise presses full speed, stop, reverse and stop alongside an ammunition key, then checks commands and actual speeds. Use the default Iraq location for this test.

Use `--game` for a different installation directory and `--binaries` to select a build. Each run prints a JSON summary and saves its CSV and native log in `build/range-runs`. The optional snapshot captures the game at three seconds. Failed runs retain their private directory for diagnosis.

Use `--damage stock` or `--damage enhanced` to override the model for a worker. For a controlled test run `python tools/run_range.py --fire-test --live --seconds 12 --snapshot`. Both sides hold fire. Five scripted ignitions exercise suppression, evacuation, burnout and a T-72 cook-off. Add `--interior` for the gunner view. Omit `--live` to check that protection blocks the scripted fires.

The default protects both sides and refills player ammunition. Use `--live` for attrition tests and `--hold-red` for a passive opponent. The harness runs individual range encounters. Randomness and the copied settings can affect results, and the scenario does not represent a full campaign. Compare multiple live trials across distances, bearings and terrain before drawing balance conclusions.

### Weapon effectiveness with Enhanced Damage on

See [weapon research](docs/research/README.md) for the enhanced sweep, preserved stock comparison and live verification procedure. Run `python tools/enhanced_effectiveness.py` to generate `build/weapon-balance-v2/report.html`.

### Weapon effectiveness with Enhanced Damage off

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

## Quickstart Keyboard Layout

![M1 Tank Platoon II Quickstart Keyboard & Gunnery Reference](docs/M1TP2_Quickstart_Keys.png)

---

## Quick Install (End Users)

1. Install your owned copy of **M1 Tank Platoon II** (GOG.com or retail v1.2).
2. Download **`M1TP2-Native-Setup-v2.0.0-rc.7.exe`** from the [Releases](https://github.com/ajalberd/m1tp2-native/releases) page.
3. Run the installer — it automatically detects your M1TP2 folder, backs up any old `ddraw.dll` / DDrawCompat files to `_m1tp2_backup\`, installs the native runtime & Quickstart Keyboard Layout, configures Glide HD mode, and creates a Desktop shortcut.
4. Launch via **`m1tp2_native.exe`** (or the Desktop shortcut) to open the **Native Launcher** (which checks GitHub Releases for future 1-click updates). Press **`F12`** in the game to change settings or see the keys.

> **Portable / Manual Install:** Download `M1TP2-Native-v0.4.0-portable.zip`, back up any existing `ddraw.dll` (e.g. GOG's DDrawCompat), extract the ZIP into your M1TP2 root folder (next to `M1TP2.exe`), and run `m1tp2_native.exe`.

> **Silent CLI Install / Uninstall:**
> ```powershell
> .\M1TP2-Native-Setup-v0.4.0.exe /S /D="C:\GOG Games\M1 Tank Platoon II"
> .\M1TP2-Native-Setup-v0.4.0.exe /U /D="C:\GOG Games\M1 Tank Platoon II"
> ```

---

## Modding Quick Start

Drop modified files into `mods\<your_mod>\` inside your M1TP2 folder:
- Archive overrides (`m1.cat` / `3dz.cat`): `mods\my_mod\3dz\...`, `mods\my_mod\pics\...`, `mods\my_mod\vpics\...`, `mods\my_mod\cockpits\...`
- Disk overrides: `mods\my_mod\BATTLES\...`, `mods\my_mod\World\...`, `mods\my_mod\Cockpits\cockpit.dat`, `mods\my_mod\Game\battle.txt`
- Unit & Ballistics JSON overrides: `mods\my_mod\units.json`
- Optional `mods\loadorder.txt` controls load priority (one folder name per line; later overrides earlier).

Use `tools/m1tp2_modtool.py` (Python 3, stdlib only) to inspect/unpack/export game assets:
```powershell
python tools\m1tp2_modtool.py cat-list m1.cat --filter m1a2
python tools\m1tp2_modtool.py cat-unpack m1.cat .\unpacked --filter m1a2
python tools\m1tp2_modtool.py 3dz-to-obj bmp2_h.3dz .\bmp2_h.obj
python tools\m1tp2_modtool.py dump-units M1TP2.exe .\units_stock.json
python tools\m1tp2_modtool.py new-mod my_first_mod
```

---

## Building from Source

### Prerequisites
- Windows (x64 or x86)
- [Zig 0.14.x](https://ziglang.org/download/) (`zig` in `PATH`, or pass `-ZigExe`)
- PowerShell 5.1+ (built into Windows)
- Python 3 (only needed when running `package_release.ps1` to bundle the 1-shot installer)

### Build Commands
```powershell
# Auto-downloads SDL3 3.4.20, Dear ImGui 1.91.8, and stb_image.h on first build into .\third_party\
.\build.ps1

# Optional: build AND stage directly into your M1TP2 install folder
.\build.ps1 -GameDir "C:\GOG Games\M1 Tank Platoon II"

# Build the standalone 1-shot GUI installer + portable ZIP into .\dist\
.\package_release.ps1 -Version "0.4.0"
```

---

## Architecture

| File | Role |
|---|---|
| `src/m1tp2_launcher.cpp` | SDL3 + OpenGL 3.3 + Dear ImGui Native Launcher (M1TP2 / War College cards, Manuals, Quickstart Keys viewer, Quick Settings) |
| `src/ddraw_shim.c` | Zero-CRT `ddraw.dll` bootstrap; hooks `WinMain` (`0x4116A0`) and loads `m1tp2_recomp.dll` safely outside loader lock |
| `src/core_main.cpp` | Runtime bootstrap, thread-safe logger, INI config, vectored crash handler |
| `src/heap_guard.cpp` | Unlimited tracked heap allocator, safe VC5 `crt_free` (`0x45C730`) cross-heap routing & readable-span bounds guard |
| `src/vfs_mod.cpp` | Native `mods/` VFS hooking `CatalogLookup` (`0x427120`) and `crt_fopen` (`0x45C560`), plus live JSON Unit Overrides |
| `src/campaign_hud.cpp` | 1998 AI-Front `/10` bugfix (`0x42A395`) and live Campaign State snapshot reader |
| `src/gunnery.cpp` | Precision Stick / Direct Raw Mouse aiming (`0x43594F`, `0x41705D`, `0x41728C`) + Smooth FCS Broadside Lead (`0x406B74`) |
| `src/audio_mixer.cpp` | Logarithmic 4-channel `MPSSNDR.DLL` audio mixer (`0x449C10` / `0x449C60` / `0x449CF0`: Master, Music, SFX, Engine, Voice) |
| `src/joystick_sdl.cpp` | Native SDL3 Joystick/HOTAS backend replacing 1998 WinMM slot-0 `joyGetDevCapsA`/`joyGetPosEx` with custom axis/invert/deadzone/button mapping |
| `src/video_sdl.cpp` | SDL3 + OpenGL 3.3 2D layer, windowing, keyboard/mouse input, WinMM joystick disable, SkipIntro & 100 FPS QPC timer (`0x438CB0` / `0x41E386`) |
| `src/glide_gl.cpp` | Native OpenGL 3.3 Glide 2.43 renderer (aspect-accurate textures, post-LFB HUD lines) + True Hor+ 3D projection (`0x459A5D`), frustum (`0x4599ED`), draw distance & 64-bit 3DZ cull (`0x44DF1D`) |
| `src/overlay_ui.cpp` | Dear ImGui `F12` settings overlay, Campaign Intel Sidebar, Quick Keys image viewer & FPS/render stats HUD |
| `src/radio_chatter.cpp` | Friendly platoon radio calls (`PlayPhrase` `0x456D30`), radio subtitles, and callsign titles on the map's platoon boxes |
| `src/net_lan.cpp` | Native LAN multiplayer: DirectPlay wrapper replacements, UDP discovery, TCP star relay, main-thread dispatch, MP resync-interval patch |
| `src/installer_gui.c` | Self-extracting native Win32 GUI + CLI 1-shot installer & uninstaller |
| `tools/m1tp2_modtool.py` | `.cat` unpacker/repacker, `.3dz` → `.obj`/`.mtl` exporter, unit/ordnance table dumper |
| `tools/gen_quickstart_keys.py` | Generates the 1920×1080 Quickstart Keyboard Layout image (`docs/M1TP2_Quickstart_Keys.png`) |

---

## License & Acknowledgments

- `m1tp2-native` source code is released under the **MIT License** (see [LICENSE](LICENSE)).
- Uses [SDL3](https://libsdl.org/) (zlib License), [Dear ImGui](https://github.com/ocornut/imgui) (MIT License), and [stb_image](https://github.com/nothings/stb) (MIT / Public Domain) — see `THIRD_PARTY_LICENSES.txt`.
- *M1 Tank Platoon II* is © MicroProse / Atari; no game assets are distributed here.

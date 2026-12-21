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
  - Comprehensive **Pre-Launch Settings** panel synced 2-way with `m1tp2_recomp.ini` and `game.cfg`: Graphics & Widescreen, **4-Channel Audio Mixer**, Gunnery/FCS, Joystick Disable, 100 FPS Mode, Runtime/Campaign toggles, Advanced Filters, and stock `game.cfg` controls (Sound, Detail, Alpha Blending, Renderer, Player/Host Name).
- **High-Precision 100 FPS Frame Pacing & Native 4-Channel Audio Mixer**:
  - Replaces M1TP2's 1998 `GetTickCount() / 10` timer (`0x438CB0`, 15.625 ms quantum) and `>= 20 ms` frame cap (`0x41E386`) with a microsecond `QueryPerformanceCounter` timer and **100 FPS Mode** (72 FPS with 144 Hz VSync, 100 FPS with VSync off / G-Sync VRR) while preserving authentic `1x` simulation speed.
  - Hooks `MPSSNDR.DLL` (`0x449C10` / `0x449C60` / `0x449CF0`) for a live logarithmic dB **Audio Mixer** (`Master`, `Music`, `Weapons/SFX`, `Engines & Tracks`, `Crew Radio / Voice`, and `Mute All`) in both the Launcher and `F12` Overlay.
- **Native HD OpenGL 3.3 Glide Renderer, Cockpit HUD Parity & Extended Draw Distance**:
  - Implements all 32 Glide 2.43 functions natively in OpenGL 3.3 at your **native monitor resolution** (1080p / 1440p / 21:9 / 4K), including full Glide `GR_ASPECT_8x1..1x8` non-square texture aspect ratios, bounds-guarded texture uploads, and hardware-exact post-LFB `grDrawLine`/`grDrawPoint` rasterization (restoring the GPS/GAS tank hull & turret indicator dial and TC CITV lines).
  - Hardware **MSAA** (up to 8x), **Anisotropic Filtering** (up to 16x), **Trilinear Mipmaps** with neighbor-RGB chromakey edge bleeding, **Extended Draw Distance & Terrain LOD** (`2.0 km / 3.0 km / 4.0 km / 6.0 km` with matching 1x–4x terrain LOD & auto-scaled fog), and live gamma control.
  - Automatically redirects Direct3D selection in `game.cfg` into Native Glide HD.
- **3D foliage** adds passable hedgerows, woodland stands and small groups of trees or desert scrub. Choose Rich Countryside (default), Treelines + Forests or Off (stock) in the launcher's Foliage tab or the F12 display settings. Density and wind are adjustable live.
  - **Tree style** switches live between A (Faceted), B (Retro cutouts, default) and C (Natural woodland). B uses a limited palette and coarse leaf clusters. C adds finer textures, angled foliage and branching trunks up close. Both use simpler geometry in the distance.
  - Forest interiors fill in within 1.8 km of the camera. Changing the style keeps the same plants in place, including any that vehicles have flattened.
  - Both 3D modes replace the flat forest walls and raised canopy with trees and brush. Night lighting follows the sky palette.
  - Solid green forests block vehicle entry and sight through the canopy. In single player with 3D foliage, vehicles can cross thin treelines and flatten brush. Stock mode and LAN retain the original movement rules.
  - **Allow spotting through treeline gaps** defaults to off so thin treelines and open-field 3D groves block spotting and AI fire control consistently with the 3D trees you see (while shells in flight still pass thin brush and dense forests stop both). Switch it on in the Foliage tab or F12 settings to restore native 2D billboard gap checks.
- **Enhanced 3D Binaural Spatial Audio & Hit Feedback**:
  - Dedicated **48 kHz binaural 3D spatial audio engine** (40 one-shot + 30 loop slots via SDL3) with interaural time/level difference (ITD/ILD), head-shadow & rear-hemisphere pinna cues, live turret/camera listener tracking, speed-of-sound propagation delay, distance air absorption, interior buttoned-up vs. open-hatch acoustics, and authentic logarithmic engine/gunfire balance.
  - **Visceral Hit Feedback, Ricochet SFX & Realistic Gunner's Sight (F4 GPS & F5 GAS)**: directional hull/sight jolts, autocannon brow-pad rattle, synthesized interior/exterior steel ricochet clangs, true optical FOV (18°/6° GPS, 8° GAS) with full-frame 640×480 eyepiece rendering, authentic M1IP/M1A2 TIS thermal detector emulation (WHOT/BHOT + bloom/blindness), spring-damped eye-box shading, and clean red LED data readout.
- **Dynamic World, Realistic Combat AI & Campaign Director**:
  - **Enhanced Terrain Relief**, **Smart A* Rural Roads**, **3D Infrastructure & Gulf Oilfields** (HV pylons, roadside utility poles, pumpjacks, derricks, burning wellheads), and **Populated Worlds** landmarks.
  - **Realistic Combat AI**: 30/70 OPFOR MBT overwatch/assault weapon doctrine, fixed BMP-3/T-72/T-80/AH-1W weapon selection & attack-helo approach behavior, and **lighting-aware OPFOR night/twilight/sandstorm optics & long-range gunnery degradation** (reflecting non-thermal 1990s OPFOR sights vs. US Gen-2 FLIR).
  - **Dynamic Campaign Director** with multi-offer operational missions, HVT raids, strategic theater effects (IADS, fuel, artillery, airbase), and live 3D mission brief toasts.
  - The renderer includes two meshes per species. [Custom OBJ/MTL models](docs/FOLIAGE_3D_MODEL_SPEC.md) load from the game root's `foliage` folder at startup and override their slots in all three styles.
- **World lighting** affects terrain, 3D foliage and opaque scenery. All six controls default to on in the launcher's Foliage tab and the F12 display settings. Thermal views skip these effects.
  - **Daylight shading and cast shadows** shades slopes and projects filtered shadows in a 768 m square around the camera. Plants use their moving meshes. Buildings use their bounds and vehicles use a simplified shape that follows their position and heading.
  - **Ambient occlusion** adds soft contact shading beside walls, vehicles and vegetation in a 256 m square, including at night. Building and vehicle lighting also works with stock foliage.
  - **Flash and explosion lighting** and **Burning wreck light** share up to six warm lights per view. Visible fires take priority over off-screen lights. Wrecks cast flickering light on nearby ground, plants and scenery through both stages of the burning plume. Smoke screens stay dark. These lights are softer in daylight and can spill through walls.
  - **Weather-dependent sunlight** adjusts the light colour, shadow contrast and sun angle for the mission sky and visibility. **Atmospheric haze** blends distant scenery toward the horizon colour beyond 120 m. It follows the 3D fog distance setting and switches off with fog.
- **Autocannon fire** adds a hot core and a short, tapered trail to live 20–30 mm rounds. Head-on rounds appear as bright points. Flashes vary with calibre and each shot, with brief illumination controlled by **Flash and explosion lighting**. Ground vehicles and helicopters also leave small puffs of muzzle smoke. The renderer keeps up to 1,024 shot events separately from the game's 512 objects, so a busy scene can still show the gun firing when the game skips its stock flash. These effects leave spotting, damage and ammunition unchanged.
- **Improved vehicle avoidance** is enabled by default in single player. Drivers check for buildings, berms and moving traffic before turning. This affects local steering and leaves the assigned waypoints intact. Toggle it independently in the Foliage tab or F12 display settings.
- **True Hor+ Widescreen 3D + Smart Per-View Auto-Aspect**:
  - Hooks M1TP2's 3D projection (`0x459A5D`), frustum classifier (`0x4599ED`), and 3DZ bounding-sphere culler (`0x44DF1D`, replacing 1998's overflowing 32-bit `shl eax, 9` check with 64-bit sphere-plane math) for **true Hor+ widescreen** (zero stretching, zero left/right edge pop-out even on 21:9 / 32:9 ultrawides).
  - **Smart Auto-Aspect** (default):
    - **TC Outhatch `.50 cal` (`F7`)**, **Chase View (`F8`)**, and **External Views** render full-screen edge-to-edge in True Hor+ widescreen while keeping the `.50 cal` grips, cursor, and HUD text un-stretched in a centered 4:3 safe zone.
    - **Tactical Map / Battleplanner (`F3`)** is **Auto Aspect-Native (4:3)** by default so the 10 km × 10 km square map never stretches on 16:9 or 21:9 ultrawide displays (with optional capped `16:10`, capped `16:9`, or `Stretch Fill` modes in `F12`).
    - **Interior Cockpits (`F1`/`F2`)**, **GPS Sight (`F4`)**, **Circular GAS Tube (`F5`)**, **Vision Blocks (`F6`)**, and **2D Menus/Briefings** stay crisp **4:3**.
- **Gunner Sight Mouse Precision, Joystick Disable & 90° Broadside FCS Fix**:
  - **Precision Stick (Default)** eliminates M1TP2's `640×480` quantization and 10x-zoom `÷8` integer-truncation deadzone (~75px at 1080p) using sub-pixel floating-point tracking and fractional turret accumulation (`0x43594F`, `0x41705D`, `0x41728C`) with adjustable sensitivity (`0.25x–3.00x`).
  - **Direct Raw Mouse** option uses raw SDL relative mouse deltas for 1:1 aiming (capped to the real M1A2's ~42°/s turret slew rate).
  - **Disable Joystick / Gamepad (Default: On)** intercepts WinMM joystick IAT calls (`joyGetPosEx` / `joyGetDevCapsA`) so plugged-in HOTAS/pedals/gamepads never cause unwanted turret or steering drift unless you want them enabled.
  - **Smooth FCS Lead (Default)** hooks `SpawnBallisticShell` (`0x406B74`) to replace M1TP2's unclamped single-frame `turretDeltaYaw` spike with a **0.45s exponential moving average** + `35 m/s` cross-speed clamp — fixing the classic 90° broadside overshoot while driving (with **Manual / No Auto-Lead** and **Stock 1998** modes also available in `F12`).
- **Dear ImGui In-Game Settings Overlay (`F12` or `Insert`)**:
  - Full top menu bar (`Game`, `3D / Display`, `Audio Mixer`, `Gunnery & FCS`, `Campaign & Mods`, `Quick Keys`, `Stats / Debug`) with an always-visible software cursor, live telemetry, zoomable in-game Quickstart Keyboard image viewer, direct manual/War College launchers, and instant save to `m1tp2_recomp.ini`.
- **Stability & Crash Diagnostics**:
  - Hooks M1TP2's VC5 `crt_free` (`0x45C730`) alongside `TrackedAlloc` to prevent cross-heap frees when exiting the Configuration menu, plus a Vectored Exception Handler that rotates `m1tp2_recomp.prev.log` and appends full module+RVA stack traces to `m1tp2_crash.log`.
- **Dynamic Campaign AI-Front Bugfix & Live Campaign Intel HUD**:
  - Fixes a genuine 1998 MicroProse bug in `SimulateOtherFronts` (`0x42A395`) that forgot to divide your permille win score (`0..1000`) by `10` when simulating the other 3 AI fronts — restoring a genuine strategic tug-of-war across the theater (toggleable live in `F12`).
  - Displays a sleek **Campaign Intel Sidebar** in the unused 16:9 right margin on Campaign Map & Briefing screens showing your exact **Winning / Contested / Losing** status, **Win-Rate Gauge** vs. the hidden checkpoint thresholds, **Battles & Hours Clock**, and live progress bars for all 4 theater fronts (`RED`, `GRN`, `YEL`, `BLU`).
- **Platoon Radio Chatter & Radio Subtitles** (both on by default, toggleable in the Launcher and `F12`):
  - Friendly platoons now speak the platoon-net radio lines that shipped with the game but were never used: **CONTACT / SPOTREP**, **SHELLREP**, **CASREP**, **"taking heavy fire"**, **"cease fire, you just shot a friendly"** and **"FRAGO received, wilco"** after your orders. Calls are queued so they never talk over your crew, and a contact is only reported while it's visible on your map.
  - Optional **radio subtitles** keep the last 5 radio calls as text in the top-left corner, including the game's own artillery, air support and HQ traffic.
  - The map's platoon boxes are titled with the radio callsign the platoons use on the air, e.g. `TROLL (MBT 3)`.
- **LAN Co-op Campaign (up to 4 tanks + OPFOR)**:
  - Replaces the 1998 DirectPlay 3A layer (16 wrappers at `0x419B00`–`0x41ABC0`) with a native Winsock2 LAN transport: UDP auto-discovery, TCP host relay, main-thread dispatch (no more receive-thread race on the sim ring buffer), no legacy Windows features or pop-up dialogs. Any connection type in the Multiplayer menu now uses it.
  - The host keeps the campaign save while up to 3 friends crew Tanks 2–4 (plus an optional OPFOR player), using the game's own Waiting Room, briefing, battle and debrief. See [`docs/LAN_COOP_CAMPAIGN.md`](docs/LAN_COOP_CAMPAIGN.md).
- **Native Modding VFS (`mods/`), JSON Unit Overrides & Asset Toolkit (`tools/m1tp2_modtool.py`)**:
  - Hooks `CatalogLookup` (`0x427120`) and `crt_fopen` (`0x45C560`) so loose files in `mods/<mod_name>/` override **any asset** in `Game\m1.cat`, `Game\3dz.cat`, or loose `BATTLES\`, `World\`, `Cockpits\`, `Campaign\`, and `SOUND\` folders — with **no 255-entry `over.txt` limit** and no edits to stock archives.
  - Supports live **JSON Unit & Ballistics Balance Overrides** (`mods/<mod>/units.json`) across all 94 embedded vehicle/unit definitions (`0x479A80`).
  - Included Python 3 CLI (`tools/m1tp2_modtool.py`) unpacks/repacks `.cat` archives (automatically recovering **94.8%** of `3dz.cat` and **90.6%** of `m1.cat` filenames), exports `.3dz` 3D tank models with UVs to Blender-ready `.obj`/`.mtl`, and dumps all 94 unit structs to JSON.

---

## Enhanced damage

**Enhanced damage** is on by default in single player. The launcher and F12 settings control `EnhancedDamage` for the next battle. LAN retains native damage. The Realistic Combat AI switch controls weapon tables and AI separately.

- Direct hits on vehicles use the game's hull, turret and roof zones. Kinetic penetration follows the ammunition table through the last range point, then tapers toward zero. Chemical penetration stays constant with distance. Oblique hits reduce the score relative to the struck hull or turret face. Roof attacks skip that adjustment.
- Component damage becomes progressively more likely between scores 70 and 90. Penetration chance rises from 0% at 88 to 100% at 112. Deeper penetrations raise the destruction chance toward the vehicle's original value. The game still applies its existing equipment masks, track and engine damage, and mission-kill rules. Splash hits, fixed sites and the unarmed T-72 range target use native resolution.
- Reactive armor is tracked by panel within each zone. Front and rear faces split left and right. Each side splits fore and aft. The first qualifying heavy round stopped by a panel halves its rejection chance. A second exhausts it for the battle. Other panels keep their protection.
- On lightly armored vehicles, a large sabot round can pass through with less crew and catastrophic damage. HEAT and MPAT retain more effect after penetration. A thin tank side alone does not trigger this rule. With Realistic Combat AI enabled, ground gunners consider range, armor angle, rejection chance and ammunition effects. They conserve STAFF for difficult shots and account for its roof attack. Manual selection is unchanged.
- Crew experience, casualties, mobility damage, fighting ability, previous penetrations and suppression wear influence firefighting and evacuation. Fire suppression takes damage separately in the hull, engine bay and turret. These are gameplay approximations.
- Some penetrations ignite fires. A surviving crew can put one out, evacuate or lose the vehicle to burnout or an ammunition cook-off. The clock runs in simulation time. Evacuation takes the vehicle out of action and preserves surviving crew in the debrief. There are no dismounted crew actors. A loaded T-72, T-80U or T-90E uses the game's turret throw on a cook-off. Other vehicles use the normal wreck effects.
- Interior views show smoke, heat, a fire warning and a brief flash on catastrophic loss. Heat rises during uncontrolled fires and fades as crews suppress a fire. It slows main gun reloads and impairs AI spotting and aim. Exterior flames and smoke share the gunfire renderer. Burning wreck lighting controls their local light.
- Campaign recovery applies to the player's four Abrams slots. Victory permits retrieval of abandoned tanks and repairs one level of suppression damage. Each 12 full hours between battles repairs another level. Destroyed and unrecovered vehicles return with fresh suppression systems. Each outstanding level adds three percentage points to fire risk on a subsequent nonlethal penetration in that compartment. The latest repair record lives in `m1tp2_repairs.bin` alongside the game. Different profiles, earlier battle totals and rewound clocks skip the record. Recovery preserves the original save format and leaves crew progression to the personnel system.

## Individual campaign crews

**Individual campaign crews** is enabled by default for single-player campaigns. Change it in the launcher or under **F12 → Campaign & Mods** before the next battle. **F12 → Crew** shows ratings, decorations, current activity and the last bonus for each station in the four Abrams.

- Commander and gunner ratings affect AI contact acquisition and reaction. Gunner skill affects AI aim and ranging. The player keeps manual aim.
- Loaders affect main-gun reloads and ammunition changes. With enhanced damage, leadership, loader experience and medals also affect the response to fires.
- With Better Driving, driver skill affects obstacle lookahead and the return to formation. Professional and Excellent drivers slow on a clear approach to an assigned position when the terrain toward a tracked target can screen the lower hull. The driver does not choose a new waypoint.
- The native personnel screen, promotion and award rules remain available. Medals contribute to composure even when the stock award rating is full. New casualty replacements start with at most 12 practice points and retain their native rank and award attributes.
- On a completed battle, surviving crew can earn up to three additional practice points each, capped at 50 in the native record. Commanders earn credit for distinct vehicle contacts and a win with contact. Gunners earn credit at one, three and six main gun hits. Drivers earn credit at 250, 1,000 and 2,500 m. Loaders earn credit at two and five completed loads and for successful firefighting. The game skips bonus updates if the campaign, battle count or crew identity fails validation.

In single player, direct speed keys and vehicle stop take manual control like the arrow keys. Select Auto Drive to resume the original route. A stopped tank still takes time to brake. The input queue keeps a second key in the same frame from overwriting a movement command.

## Campaign counterattacks

With **Enhanced Campaign Missions** enabled, native defense turns always take priority. After two completed operations, an enemy breakthrough or a flank pulling back can trigger a defense board. After three, an advance on your own front can provoke a counterattack. Fuel and artillery raids suppress those early triggers. After four operations without a defensive response, enemy reserves regroup regardless. The briefing shows the reason. Opening the briefing again does not consume the turn.

Choose a fighting delay, a spoiling raid against enemy air defenses or artillery, or a fortified position. Both defenses mark the same 1 km objective for both sides. Reserves stage before moving up. Completing either defense or winning the spoiling raid resets the counter. Version 3 of `m1tp2_theater_state.bin` reads version 1 and 2 records and tracks aviation strength by commander. The native campaign save format is unchanged.

**Enemy air support** appears in the briefing and orders. Medium and Hard operations can draw one OPFOR combat flight, even when NATO has close air support. Easy operations have no enemy combat flights. The native AI decides when to call the flight.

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

In Dynamic mode, the Task Force screen lets you spend 2 CP per extra requisition point (up to three) or 4 salvage for 12 hours of immediate platoon repairs. The screen shows the cost before launch. Presets use only the free allowance.

## Proving Grounds

Choose **Proving Grounds** in the launcher, set up the exercise, and click **Launch with range enabled**. In the game, open **Training** and choose the first exercise. If you skip the launcher, use **F12 → Range** at the main menu and enable the first training mission override before entering Training. It lasts for this process only. The original training file stays intact. Campaign and LAN battles are excluded.

- The default exercise puts one BTR-90 about 1,200 m ahead of your M1A2 on open ground in Iraq. Both vehicles are protected. The player gunner starts on hold fire. Sight lines, AI spotting, reload times and ammunition types still follow the simulation.
- **Maneuver drill** is on by default in the launcher and range panel. A BTR-90 unloads its infantry and pulls back to one side. A lone T-72B1, T-80U or T-90E holds its sector. With two or three tanks, one holds and the rest move. With four, two hold and the outside pair move to offset positions. These are preassigned range routes. The simulation handles spotting, fire, obstacles and damage. Clear the checkbox and reset for the original grouped halt order.
- Select **BRDM-2** or **BRDM-3 TD (AT-5)** for reconnaissance or missile trials. The ZSU-23/4 has moving and stationary presets. With Realistic Combat AI, a Shilka tracking a ground vehicle retains its gun selection between 16-round bursts. Ammunition, line of sight and target acquisition still apply.
- **F12 → Range → Show vehicle labels** toggles model names and horizontal distance from your tank. Blue marks your vehicle in exterior view and orange marks opponents. This range-only training aid can show positions behind cover. Turn it off for spotting tests.
- **F12 → Range** changes protection for either side, enemy fire, player ammunition replenishment and the impact feed immediately. Disabling enemy fire stops new shots. Rounds already in flight continue.
- Choose **Reset range and apply setup** to rebuild the exercise with a new enemy type, count, distance, bearing, terrain or sky. Continue through the normal debrief and briefing. Placement uses the game's 100 m grid. Hills, trees and formation spacing can affect visibility and actual range. Sandstorms are available in Iraq.
- The feed shows the four latest impacts and fire events. The panel retains 128 and the game log records each one under `[RANGE]`. **SIM** means a prediction for a protected vehicle. It uses the game's hit zone and armor score and simulates the component, crew and destruction rolls without applying their effects. The score is an internal threshold value, not lost hit points. Each protected hit starts from the actual vehicle state. Protection does not undo earlier damage. Reset the exercise for fresh vehicles.

### Range logs and AI trials

Each exercise writes a timestamped CSV in `RangeLogs` under the game directory. **Clear feed** clears the on-screen history only. A reset starts another file. Each row includes the active setup and time in hundredths of a simulation second since leaving the planner.

- `state` samples each vehicle roughly once per second, including position in metres, side, current target, alive flag and cumulative damage bits. Target selection is a sample of AI behavior. It cannot establish the exact moment of spotting.
- `heading_deg`, `speed_mps`, `goal_x_m`, `goal_z_m` and `selected_ammo` describe vehicle motion and weapon selection. In a BTR-90 drill, `dismount` records the order and `infantry` samples the troops. Compare their positions with the carrier to verify separation.
- `key` records a queued driving key and `drive` records a manual command sent to the driver. `drive_scan` uses AT keyboard scan codes. Follow `drive_mode` (0 stopped, 1–3 forward, 4 reverse) and signed speed on subsequent state samples to check the response.
- `shot` records a successfully spawned shell or missile from the instrumented weapon paths. `hit` records a vehicle hit that reached armor resolution. Join on projectile ID within one run. A projectile can cause several splash hits. An unmatched shot might still be in flight, strike terrain or hit a dismount.
- `predicted=1` marks protected hits. Live hits report actual new damage bits and immediate kills. Enhanced direct hits include a crew casualty mask. Protected hits preview consequences without consuming armor or igniting fires. Turning on protection cancels an active fire on that vehicle.
- For active simulation rows, `enhanced_damage` identifies the model. Compare `score` with `resolved_score` to see the threshold roll. For enhanced hits, `era_panel`, `era_block`, `era_spent_before` (0, 2 or 4) and `suppression_wear` show local armor and suppression status. Crew response inputs include `experience`, `prior_penetrations`, `system_mask` (including the hit zone's damage mask) and `heavy_ammo`. The `effect` field encodes normal (0), through-shot (1), chemical (2) or multipurpose (3). `fire` on a hit describes its potential outcome (0 none, 1 controllable, 2 evacuation, 3 burnout, 4 cook-off). Follow the vehicle ID for actual `fire`, `extinguished`, `abandoned`, `burnout` and `cookoff` events. A later hit can change the result. The CSV also records session start and end, live setting changes and manual rearming.
- The first ten values in `setup` are the enemy index, count, terrain index, sky index, distance in 100 m cells, bearing in degrees and four switches for player protection, target protection, unlimited player ammunition and enemy fire. Index order matches the range controls. An optional eleventh value of 1 enables the maneuver drill for supported vehicles.

After building, run the local Windows test harness with Python 3. It starts a private copy of the game with the current build, installed assets and settings. It uses a hidden OpenGL window, silent audio and the real game clock. The worker starts the planner, requests exterior view and lets the game's AI fight with fire authorized for both sides. It leaves the original training files, campaign and normal game log alone.

```powershell
python tools/run_range.py --enemy t72 --distance 800 --bearing 90 --seconds 45 --live --repeat 3
python tools/run_range.py --enemy bmp2 --count 3 --sky night --seconds 60 --snapshot
python tools/run_range.py --enemy brdm3 --distance 1400 --hold-blue
python tools/run_range.py --enemy t72 --count 4 --maneuver --seconds 60 --seed 983
python tools/run_range.py --enemy t72 --crew 3 --seconds 52 --seed 42
python tools/run_range.py --enemy t72 --drive-test --seed 983
python tools/run_range.py --enemy t72 --count 4 --campaign-ai --hold-blue --seconds 45 --seed 42
python tools/run_range.py --enemy t72 --count 3 --ally 2 --live --seconds 50 --seed 42
python tools/run_range.py --help
```

Use `--campaign-ai` to exercise contact reactions with intact native platoons. The separate `--maneuver` drill uses scripted individual elements. `--ally` puts a requisition platoon in front of a non-firing observer. `--battle path/to/battle.txt` loads a trusted scenario in a scratch worker and preserves its roster and orders. In this mode the battle file determines the map and forces, and the CSV setup column only describes the worker options. Training does not run campaign debriefs or build the director's extra scenery.

Run `./build.ps1 -TestCampaign` for director, theater migration and requisition checks. From the build folder, `./campaign_test.exe "D:\GOG Games\M1 Tank Platoon II"` also uses a copy of the installed Poland terrain and, when available, the current Poland mission. Run `python tools/requisition_trials.py build/new-trials --run --csv build/new-trials.csv` to repeat the live comparison.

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
2. Download **`M1TP2-Native-Setup-v2.0.0-rc.1.exe`** from the [Releases](https://github.com/ajalberd/m1tp2-native/releases) page.
3. Run the installer — it automatically detects your M1TP2 folder, backs up any old `ddraw.dll` / DDrawCompat files to `_m1tp2_backup\`, installs the native runtime & Quickstart Keyboard Layout, configures Glide HD mode, and creates a Desktop shortcut.
4. Launch via **`m1tp2_native.exe`** (or the Desktop shortcut) to open the **Native Launcher** (which checks GitHub Releases for future 1-click updates). Press **`F12`** in-game anytime to tune display, audio mixer, gunnery/FCS, campaign, mods, or view Quick Keys!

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

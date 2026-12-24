# Technical feature reference

[Back to the README](../README.md)

What each part of the mod does and which game code it touches. The addresses are for M1TP2.exe v1.2.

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
  - Dedicated **48 kHz binaural 3D spatial audio engine** (40 one-shot + 30 loop slots via SDL3) with interaural time/level difference (ITD/ILD), head-shadow & rear-hemisphere pinna cues, live turret/camera listener tracking, speed-of-sound propagation delay, distance air absorption, interior buttoned-up vs. open-hatch acoustics, and authentic logarithmic engine/gunfire balance. The four nearest planes and helicopters are heard as they come in, pass and leave, with the pitch dropping as they go by. The original only plays the engine of the vehicle the camera follows.
  - **Visceral Hit Feedback, Ricochet SFX & Realistic Gunner's Sight (F4 GPS & F5 GAS)**: directional hull/sight jolts, autocannon brow-pad rattle, synthesized interior/exterior steel ricochet clangs, recorded bullet strikes on armor (sharp outside, muffled by the hull inside), true optical FOV (18°/6° GPS, 8° GAS) with full-frame 640×480 eyepiece rendering, authentic M1IP/M1A2 TIS thermal detector emulation (WHOT/BHOT + bloom/blindness), spring-damped eye-box shading, and clean red LED data readout.
- **Dynamic World, Realistic Combat AI & Campaign Director**:
  - **Enhanced Terrain Relief**, **Smart A* Rural Roads**, **3D Infrastructure & Gulf Oilfields** (HV pylons, roadside utility poles, pumpjacks, derricks, burning wellheads), and **Populated Worlds** landmarks.
  - **Realistic Combat AI**: 30/70 OPFOR MBT overwatch/assault weapon doctrine, fixed BMP-3/T-72/T-80/AH-1W weapon selection & attack-helo approach behavior, and **lighting-aware OPFOR night/twilight/sandstorm optics & long-range gunnery degradation** (reflecting non-thermal 1990s OPFOR sights vs. US Gen-2 FLIR).
  - The renderer includes two meshes per species. [Custom OBJ/MTL models](FOLIAGE_3D_MODEL_SPEC.md) load from the game root's `foliage` folder at startup and override their slots in all three styles.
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
    - **Enemy smoke**: a stock bug made every AI vehicle with any damage fire its smoke grenades on each hit, even a bounce. Crews now keep them for a fire, for leaving the vehicle, or when they cannot shoot back, and sometimes use them against a shooter they cannot see or reach or while pulling back. Trucks and other vehicles without launchers have none. Your own smoke keys work as before.
    - **Crews on foot**: the survivors of an abandoned vehicle climb out, jump down on the side away from the enemy, run 26 to 38 m and lie down. A tank has four or three men, a truck two. They are only seen: they cannot be shot, they do not fight, and the debrief counts them as before.
    - **Halted infantry**: the original turned every squad that stopped in the open to the north. Soldiers now face their target, or the way they were deployed.
    - **Action camera (`U`)**: cuts between main gun shots, missiles in flight, hits, burning vehicles, aircraft attacks, bunkers opening fire and artillery, and follows moving tanks when it is quiet. It picks an angle with a clear view, holds each shot for a few seconds and avoids going back to the same vehicle. In a battle it shows only your own side and enemies that are on the map. On the practice range, and once your tank is lost, it shows everything. The battle goes on while you watch. `U` returns to the view you came from, and any view key takes you straight to that view. The crew and radio are silent while it runs. F12 > Sound > *Mute crew and radio* can keep them on, or silence them in every outside view.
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
  - The IVIS map shows an enemy ground unit only while a friendly vehicle within 3,500 m, or an aircraft within 4,000 m, has it in sight, or for 20 seconds after you lase it. The 1998 game reported anything in clear view out to 8 km.
  - A battle drill also moves a tank that was halted. In the 1998 game it took the order but kept its Stop setting and never left.
  - The map's platoon boxes are titled with the radio callsign the platoons use on the air, e.g. `TROLL (MBT 3)`.
- **LAN Co-op Campaign (up to 4 players)**:
  - Replaces the 1998 DirectPlay 3A layer (16 wrappers at `0x419B00`–`0x41ABC0`) with a native Winsock2 LAN transport: UDP auto-discovery, TCP host relay, main-thread dispatch (no more receive-thread race on the sim ring buffer), no legacy Windows features or pop-up dialogs. Any connection type in the Multiplayer menu now uses it.
  - The host keeps the campaign save while up to 3 friends crew Tanks 2–4, using the game's own Waiting Room, briefing, battle and debrief. See [`docs/LAN_COOP_CAMPAIGN.md`](LAN_COOP_CAMPAIGN.md). Name tags mark the other players' tanks, sized to the screen. Turn them off in the LAN co-op settings.
- **Native Modding VFS (`mods/`), JSON Unit Overrides & Asset Toolkit (`tools/m1tp2_modtool.py`)**:
  - Hooks `CatalogLookup` (`0x427120`) and `crt_fopen` (`0x45C560`) so loose files in `mods/<mod_name>/` override **any asset** in `Game\m1.cat`, `Game\3dz.cat`, or loose `BATTLES\`, `World\`, `Cockpits\`, `Campaign\`, and `SOUND\` folders — with **no 255-entry `over.txt` limit** and no edits to stock archives.
  - Supports live **JSON Unit & Ballistics Balance Overrides** (`mods/<mod>/units.json`) across all 94 embedded vehicle/unit definitions (`0x479A80`).
  - Included Python 3 CLI (`tools/m1tp2_modtool.py`) unpacks/repacks `.cat` archives (automatically recovering **94.8%** of `3dz.cat` and **90.6%** of `m1.cat` filenames), exports `.3dz` 3D tank models with UVs to Blender-ready `.obj`/`.mtl`, and dumps all 94 unit structs to JSON.

## Enhanced damage

**Enhanced damage** applies in single player and in LAN co-op, where the PC that owns a vehicle decides each hit.

- Direct hits on vehicles use the game's hull, turret and roof zones. Kinetic penetration follows the ammunition table through the last range point, then tapers toward zero. Chemical penetration stays constant with distance. Oblique hits reduce the score relative to the struck hull or turret face. Roof attacks skip that adjustment.
- Component damage becomes progressively more likely between scores 70 and 90. Penetration chance rises from 0% at 88 to 100% at 112. Deeper penetrations raise the destruction chance toward the vehicle's original value. The game still applies its existing equipment masks, track and engine damage, and mission-kill rules. Splash hits, fixed sites and the unarmed T-72 range target use native resolution.
- Reactive armor is tracked by panel within each zone. Front and rear faces split left and right. Each side splits fore and aft. The first qualifying heavy round stopped by a panel halves its rejection chance. A second exhausts it for the battle. Other panels keep their protection.
- On lightly armored vehicles, a large sabot round can pass through with less crew and catastrophic damage. HEAT and MPAT retain more effect after penetration. A thin tank side alone does not trigger this rule. Ground gunners consider range, armor angle, rejection chance and ammunition effects. They conserve STAFF for difficult shots and account for its roof attack. Manual selection is unchanged.
- Crew experience, casualties, mobility damage, fighting ability, previous penetrations and suppression wear influence firefighting and evacuation. Fire suppression takes damage separately in the hull, engine bay and turret. These are gameplay approximations.
- Some penetrations ignite fires. A surviving crew can put one out, evacuate or lose the vehicle to burnout or an ammunition cook-off. The clock runs in simulation time. Evacuation takes the vehicle out of action and preserves surviving crew in the debrief. There are no dismounted crew actors. A loaded T-72, T-80U or T-90E uses the game's turret throw on a cook-off. Other vehicles use the normal wreck effects.
- An abandoned vehicle is dead: its gun is silent and it stops where it is. If the crew fled a fire, it burns on for a minute and a half without them.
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

## Source files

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

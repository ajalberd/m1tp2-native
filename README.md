# M1 Tank Platoon II: Native 2.0

[![Watch the Native 2.0 video on YouTube](https://i.ytimg.com/vi/4QOPGrZAX9c/maxresdefault.jpg)](https://youtu.be/4QOPGrZAX9c)

**[Watch the full 2.0 video on YouTube](https://youtu.be/4QOPGrZAX9c)** (5 minutes, 4K)

MicroProse's 1998 tank sim, rebuilt for modern Windows. **Fight a living campaign, crew one platoon with up to three friends on your LAN, and take on dug-in armor, bunkers and burning oilfields in HD widescreen.**

https://github.com/user-attachments/assets/cfd40253-48ad-437b-816c-de0d9bafd5e1

*34 seconds of 2.0 with the game's own sound. The player starts muted, so turn the sound on. No player? [Open the clip](docs/previews/v2_demo.mp4).*

- **LAN co-op campaign** for up to 4 players, each in their own Abrams
- **Dynamic campaign** in Iraq and Poland, where losses, ground and fuel carry over from battle to battle
- **Bunkers, trenches and dug-in tanks** that make every attack a problem to solve
- **A crew that fights with you**, with a commander who works the .50 cal from his hatch
- **Native HD renderer** at your monitor's resolution, ultrawide included. No DxWnd, DDrawCompat or dgVoodoo2

**[Download](https://github.com/ajalberd/m1tp2-native/releases)** · [Install](#install) · [Play co-op](#play-co-op) · [Campaign guide](docs/CAMPAIGN_GUIDE.md) · [Keys](#keys)

> **You need your own copy of the game** (GOG.com or retail CD, v1.2). This repository contains no copyrighted game assets or original executables.

**New in 2.3.0:**

- Fixed-wing SAM evasion and AD-first target splitting extended to AV-8B Harrier II and Su-25 (with 9 km acquisition and weapon-compatibility checks)
- Platoon smoke generator (`/`) now syncs across every tank and waypoint slot (#27); recon UAVs spawn on the friendly map edge (#26)
- Unified FLIR thermal glow across bushes, canopies, and trunks; thinner powerline wires; fixed `bush_2.pcx` yellow/green box in Poland

See the [release notes](https://github.com/ajalberd/m1tp2-native/releases/tag/v2.3.0).

---

## One platoon, four players

![Co-op campaign in Poland: the war map, four operations to choose from and the four crews of the platoon](docs/previews/v2_coop.jpg)

The co-op campaign works on Windows 10 and 11, with no DirectPlay to install.

- **Up to four players crew one platoon.** The host keeps the campaign and picks the operation. Everyone fights the same battle and gets the same report. AI crews take the empty tanks.
- **Join late, or come back.** Take over a living tank from its AI crew in the middle of a battle. Drop out, and you get your old tank back if it is still alive.
- **Everything is shared:** bunkers, trenches, fires, damage, artillery and air support.
- **Smooth tanks.** Other players' hulls, turrets and guns move evenly between updates.
- **A range for the whole platoon.** Share targets, bunkers and one hit feed before you go to war.

Setup takes a minute: see [Play co-op](#play-co-op).

## A war that remembers

![Dynamic campaign map of Poland with the front line, units and four operations to choose from](docs/previews/v2_campaign_map.jpg)

Twenty sectors, four fronts, two theaters. Pick an operation, fight it, and live with the result.

- **Persistent forces.** The regiment you mauled yesterday is still short of tanks today. Units move, refit and counterattack while you fight elsewhere.
- **Attack, raid, seize or hold.** Attacks have two or three objectives. Take the main one to win, then decide whether to push for the rest.
- **The enemy digs in.** Leave a sector alone and it gets bunkers, then revetments, then camouflage nets.
- **Fuel decides battles.** Burn the enemy's depots and he fields older tanks and fewer aircraft. Lose yours and the same happens to you.
- **It ends.** Take 15 sectors or every enemy headquarters to open the final battle for Kuwait City or Brest.

![Task force page: strongpoints, dug-in tanks and three objectives around 73 Easting](docs/previews/v2_task_force.jpg)

**Plan the attack.** The map shows the bunker arcs, dug-in armor and objectives your intel has found. Pick your allied platoons and your ammo mix. Spend command points on an artillery barrage, air cover or a recon drone.

![Intel page: NATO and enemy fuel over twelve days](docs/previews/v2_intel.jpg)

**Read the war.** The Intel page tracks fuel, vehicles, supply and sectors for both sides. Enemy numbers are estimates, and better intel narrows them.

More in the [campaign guide](docs/CAMPAIGN_GUIDE.md).

## Prepared positions

| MG bunker | Tank revetment |
| :---: | :---: |
| ![MG bunker firing from its slit](docs/previews/v2_mg_bunker.jpg) | ![T-72B1 hull-down in an earth revetment](docs/previews/v2_revetment.jpg) |
| **Camouflage net** | **The rest of the platoon** |
| ![T-72 in a revetment under a camouflage net](docs/previews/v2_camo_net.jpg) | ![Three T-72B1s in the open with oil fires behind them](docs/previews/v2_t72s.jpg) |

- **MG crews wait for you.** They stay silent while your tank is buttoned up at long range, then open up when you come close or your commander shows himself.
- **AT bunkers** need two HEAT rounds. Sabot only stuns the crew.
- **Revetments** stop everything except 120 mm sabot. Get around the flank and the platoon backs out to face you.
- **Nets** hide a vehicle from AI crews beyond 800 m until it fires.
- **On defense they are yours.** Your platoon starts hull-down behind its own strongpoint.

## Your crew

![The commander fires the .50 cal from his hatch in Poland](docs/previews/v2_commander.jpg)

- **The commander fights too.** While you are in the gunner's sight, he engages infantry and light vehicles with the .50 cal. Watch him from outside: he turns the cupola, fires, and drops inside under fire. With his head out he sees all around and calls targets on the flanks and rear within a second or two. If something more dangerous takes aim at you, he breaks in with a new fire command. Buttoned up he is safe and stays with your target until it is finished, so a second tank can surprise you. If he is hit, the .50 cal and his calls are gone for the battle. **J** sets him to automatic, up or down.
- **Crew calls.** "Identified", "Target!", "He's burning!" Your crew spots, confirms kills and answers orders. Friendly platoons report contacts, losses and artillery on the radio, with optional subtitles.
- **Every man counts.** Commander, gunner, loader and driver each have ratings that change how the tank fights. They earn experience, and casualties last.

### Action camera

https://github.com/user-attachments/assets/ad4f0168-0c04-4689-bc35-2c888ceee134

Press **U** and the camera goes where the fight is: over the shoulder of a tank about to fire, behind a missile on its way in, on the target as it burns. It picks every angle itself, and your crew keeps fighting. **U** again puts you back in your seat.

### Bail out!

https://github.com/user-attachments/assets/f6f564fe-01b2-4306-a4f6-7ceb8fcd84df

When a tank is finished, its crew is not. The survivors climb out of the hatches, jump off the side away from the enemy, run for it and lie flat. Press **Ctrl+B** twice to get your own crew out.

## Armor, fire and steel

![A T-72 burns between the pipe racks of a refinery](docs/previews/v2_refinery_fight.jpg)

- **Hits that make sense.** Penetration depends on the round, range, angle and armor zone. Reactive armor wears out panel by panel.
- **Fires.** A crew may put one out, bail out, or lose the tank to an ammunition cook-off.
- **Crews on foot.** When a crew gives up its vehicle, the survivors climb out of the hatches, jump down, run away from the enemy and lie flat. Both sides do it, and both players see it in co-op.
- **Shots land where you aim.** Rounds and laser use each vehicle's true size and heading.
- **You see the result.** Sabot sparks, HE bursts, muzzle smoke, dust trails and burning wrecks, out past 3 km.

| Ammunition cook-off | Night engagement |
| :---: | :---: |
| ![A T-72 explodes in a refinery at dusk](docs/previews/v2_ammo_cookoff.jpg) | ![An M1A2 fires at night, lit by its own muzzle flash](docs/previews/v2_night.jpg) |

## Through the sight

| Gunner's primary sight, 10x | Thermal at night |
| :---: | :---: |
| ![T-72 in the gunner's primary sight with an oilfield behind it](docs/previews/v2_gps.jpg) | ![T-72 glowing in the thermal sight at night](docs/previews/v2_thermal.jpg) |

- True optical fields of view, a full round eyepiece, and thermal imaging that blooms on a muzzle blast. Switch between white-hot and black-hot with **Y**.
- Smooth, precise mouse aiming with adjustable sensitivity. The cursor stays in the game window, even with several monitors.
- Lead that stays steady while you drive. Damage the laser or the computer and you range and lead by hand.
- Enemy crews without thermals see and shoot worse at night, at dusk and in sandstorms.

## A battlefield worth fighting over

![An AH-64D launches a Hellfire at dusk](docs/previews/v2_apache.jpg)

| Oilfields and refineries | Airfields |
| :---: | :---: |
| ![Burgan oilfield at dusk with pumpjacks and a flare stack](docs/previews/v2_oilfield.jpg) | ![Tallil Airbase with runway, hangars and tower](docs/previews/v2_airfield.jpg) |
| **Poland, main road** | **Poland, hedgerows** |
| ![An M1A2 on a road with an explosion in the distance](docs/previews/v2_poland.jpg) | ![An M1A2 crosses a field in front of a treeline](docs/previews/v2_woodland.jpg) |

- **Whole sites.** Refineries with tank farms and flare stacks. Airfields with runways, hangars, shelters and parked jets. HEAT and artillery wreck them, and holed tanks burn on.
- **3D woods and hedgerows** that block sight. AI gunners cannot see through them either.
- **Light and weather.** Cast shadows, haze, dusk, night and sandstorms. Muzzle flashes and burning wrecks light the ground around them.
- **3D sound.** Shots arrive late from far away, sound is muffled when you are buttoned up, and ricochets ring on your own armor.

## Straight to the range

Click **PROVING GROUNDS** in the launcher and you are in the gunner's sight. No menus, no briefing.

**F12 → Range** builds any fight you like: tanks, IFVs, SAM sites, convoys, bunkers, infantry and aircraft on both sides. Choose the terrain, time of day, cover and movement, drag forces around the map, and restart on the spot. The hit feed tells you what each round did.

More in the [Proving Grounds guide](docs/PROVING_GROUNDS.md).

---

## Install

1. Install your own copy of **M1 Tank Platoon II** (GOG.com or retail, v1.2).
2. Download the newest **`M1TP2-Native-Setup-…exe`** from [Releases](https://github.com/ajalberd/m1tp2-native/releases).
3. Run it. It finds your game folder, backs up old `ddraw.dll` files to `_m1tp2_backup\` and puts a shortcut on your desktop.
4. Start **`m1tp2_native.exe`**. In the game, **F12** opens settings and keys.

The launcher tells you when a new version is out and installs it with one click. To get release candidates early, choose **Release candidates too** under **Updates and files**.

Updating to 2.0 from an older version resets your settings to the new defaults once. Saves from the Dynamic campaign (2.0 RC2 and later) carry on.

<details>
<summary>Portable and silent install</summary>

**Portable:** download the `-portable.zip`, back up any existing `ddraw.dll`, extract the ZIP next to `M1TP2.exe` and run `m1tp2_native.exe`.

**Silent install and uninstall:**

```powershell
.\M1TP2-Native-Setup-<version>.exe /S /D="C:\GOG Games\M1 Tank Platoon II"
.\M1TP2-Native-Setup-<version>.exe /U /D="C:\GOG Games\M1 Tank Platoon II"
```

</details>

## Play co-op

1. Install the **same version** on every PC. Only the host needs a campaign.
2. **Host:** Main menu → **Multiplayer** → any connection type → **HOST GAME**, then pick your platoon. Allow the game in Windows Firewall on **private networks** (port 47710, TCP and UDP).
3. **Everyone else:** **Multiplayer** → any connection type → **JOIN GAME**, then click the host's name. In the Waiting Room, click **Take** to choose a tank.
4. The host presses **START** and plans the operation.

There is no pause in co-op. For VPNs, late joining and troubleshooting see the [LAN co-op guide](docs/LAN_COOP_CAMPAIGN.md).

## Keys

![Keyboard and gunnery reference](docs/M1TP2_Quickstart_Keys.png)

New in 2.0: **W/S** change speed one step at a time, **N** stops, **Y** switches thermal polarity, **J** sends the commander up or down, **U** switches the action camera on and off, and **Ctrl+A** calls the ammo truck once the main objective is taken.

## Learn more

| Guide | What is in it |
|---|---|
| [Campaign guide](docs/CAMPAIGN_GUIDE.md) | Objectives, strongpoints, fuel, intel, support and the final battle |
| [LAN co-op](docs/LAN_COOP_CAMPAIGN.md) | Hosting, joining, late entry and network settings |
| [Proving Grounds](docs/PROVING_GROUNDS.md) | Range setup, bunkers, hit feed, logs and automated trials |
| [Modding and Map Studio](docs/MODDING.md) | Replace assets, edit units, place trenches and nets |
| [Trees and plants](docs/FOLIAGE_3D_MODEL_SPEC.md) · [Voice lines](docs/VOICE_LINES.md) | Make your own models and crew voices |
| [Technical reference](docs/FEATURES.md) | Every feature in detail, damage model, crew skills and source files |

## How it works

The original `M1TP2.exe` still runs the simulation. A small `ddraw.dll` loads the mod when the game starts, and the mod replaces or extends parts of the game in memory: graphics, input, sound, networking, AI and the campaign. **`M1TP2.exe` itself is never patched on disk.** Everything new is drawn natively with SDL3, OpenGL 3.3 and Dear ImGui.

<details>
<summary>Build from source</summary>

You need Windows, [Zig 0.14.x](https://ziglang.org/download/) and PowerShell 5.1 or later. Python 3 is only needed for packaging.

```powershell
.\build.ps1                                                  # build; downloads SDL3, Dear ImGui and stb_image the first time
.\build.ps1 -GameDir "C:\GOG Games\M1 Tank Platoon II"       # build and copy into your game folder
.\package_release.ps1 -Version "<version>"                   # installer and portable ZIP in .\dist\
```

See the [source file list](docs/FEATURES.md#source-files) for where to start.

</details>

## License

- The source code is released under the **MIT License** (see [LICENSE](LICENSE)).
- It uses [SDL3](https://libsdl.org/) (zlib), [Dear ImGui](https://github.com/ocornut/imgui) (MIT) and [stb_image](https://github.com/nothings/stb) (MIT / public domain). See `THIRD_PARTY_LICENSES.txt`.
- *M1 Tank Platoon II* is © MicroProse / Atari. No game assets are distributed here.

*The clip and the 3D pictures were staged on the practice range and taken in the game at 1920 x 1080, with a free camera and the on-screen labels hidden. Some are cropped. The campaign pages show test data.*

# Dynamic campaign guide

[Back to the README](../README.md)

How the campaign works, from the sector map to the end of the war. For the design and its history see [DYNAMIC_CAMPAIGN.md](DYNAMIC_CAMPAIGN.md). For co-op see [LAN_COOP_CAMPAIGN.md](LAN_COOP_CAMPAIGN.md).

## Battlefields and strongpoints

In Dynamic mode, each battle is laid out along the front it belongs to.

- **Attacks** start 3.2 to 4.2 km from the objective, on the side of the last friendly sector. The exact direction and distance vary between battles.
- **Hold** missions start on a line in the open, 300 to 800 m ahead of the sector, facing the next enemy sector. The sector itself is the 1 km objective.
- **The attack on a Hold** follows the difficulty of your campaign and is larger than the unit on the map. On Medium three extra platoons join it, on Hard four. It starts about 4 km out, behind a rise where the ground allows it, so you have about three minutes to get ready before the first tanks are within 3 km. The fastest vehicles arrive a minute earlier. Smoke screens the last part of the approach, and enemy guns shell your platoons in turn, five times on Medium and seven on Hard, aiming at where a vehicle stands. The shells take about 30 seconds to land, so a tank that moves after firing is clear of them. The second wave follows about a minute behind the first, or three minutes when the enemy is short of fuel. From Medium at most two platoons join yours on a Hold. **Random** picks a mix that uses as many of your free points as that allows, and another one each time you press it. Enemy tanks advance in bounds: half a platoon halts to shoot while the rest drive. In the dark, crews without a thermal sight do not halt. They see the flash of your gun up to 2.3 km away at night and 3 km at dusk and shoot back, though not accurately. They weave toward you at full speed until they are within 1 km, where they can see you. The T-90 has a thermal sight and still fires from halts. They fire smoke grenades on the way in and some trail smoke for the vehicles behind. A platoon of BRDM scouts races ahead of everyone, straight at your line. Allied tanks save their rounds for shots that are likely to hit, so most of them wait until the enemy is within 2 km or so. BTR-90s race round a flank at the start and part of the second wave uses a flank too. Enemy helicopters or jets join about five attacks in six on Medium and nearly every one on Hard. Helicopters wait about 2.5 km in front of your line and jets fly over it. From Medium a second pair or trio of helicopters often comes along. With no air defense vehicle on your side, their crews stay longer, shoot sooner and turn away only under steady fire. An air defense platoon keeps them careful but does little against tanks, so it is a choice between the two threats. Expect them after two to four minutes, and fewer if you wear down their air wing, fuel or airfields. Easy has none of this, and silencing the enemy artillery beforehand stops the shelling and the smoke.
- **The ground ahead of your line on a Hold is in enemy hands.** One place there is a second, optional objective, such as Sadkow Airstrip in front of Radom or Highway 80 W SAM in front of Mutla Ridge. A platoon is dug in beside it: BMP-2s on Easy, tanks on Medium and Hard, under nets on Hard. A SAM site or a depot also has its own vehicles. The platoon stays put and takes no part in the attack. Every other airfield, SAM site and depot ahead of you has at least infantry. Good intel shows the revetments on the battle map. A place you cleared stays clear for a few battles. Where the map has nothing in reach, the Hold keeps a single objective.
- Enemy infantry only garrisons towns on the enemy side of your start. Berm lines on the map turn to face the attacker.

**Objectives.** Attacks have two numbered objectives, and Hard ones three. The main one wins the battle. The extra ones are always places on the map, such as Nasiriyah Refinery and Safwan Airstrip in Iraq or Plock Refinery and Swidnik Airstrip in Poland. Nearly every sector has at least one 2 to 3 km from its center. On Hard the bunkers on the approach come first, or a second extra site if there are none.

- Clear the main objective and destroy half of its defenders, and the win is yours. It brings home 40% of the ground, and the sites beyond it hold the other 60%. They are marked optional.
- On a **Hold** the line is the main objective. Holding it brings the full win, with no need to go further. Taking the place ahead adds 30% more ground, 3 CP and its own effect. If you only shoot up its garrison, each vehicle still counts, up to 15% more ground, and half of them bring 1 CP. If you lose the line, both still soften the blow. You win a Hold when no enemy vehicle is left within 1 km of the line and 70% of the attackers are destroyed, with nobody else on the way. After 15 minutes a few stragglers no longer matter, and with nobody coming half is enough. After 20 minutes, and always on Easy, half is enough. An enemy in the circle only delays that. From Medium the line can also break: with three or more enemy vehicles in the circle and half of your side's vehicles gone, you have 30 seconds to throw them back before the battle is lost. You also lose when your whole platoon is destroyed or you leave before the win. The garrison's tanks stand behind a rise, out of sight of your line at any range, unless the ground is as flat as around Basra. Its armor holds its fire until one of your vehicles comes within 2 km or fires at it. Expect infantry in the place, from Medium a BMP platoon on its other side, and on Hard riflemen beside the tanks. Infantry don't count toward the garrison. The dug-in platoon belongs to the attacking unit, so its losses follow that unit through the campaign. You can go before the attack is beaten or after it, when the ammunition truck is available.
- Losing the platoon after the main objective does not cost you the win, but the sector stays contested.
- An ammunition truck waits behind your start line. Once the main objective is taken, **Ctrl+A** calls it for 3 CP, once per battle. Stop within 150 m of it and every tank in the platoon refills in a minute or so. If it is destroyed there is no more ammunition. Attacks without a site beyond the main objective have no truck.
- **A destroyed tank is away for 12 hours** on Medium and 24 on Hard. Rest until the new one arrives, or go with the tanks you have, down to one. On the Task force page you choose which crews go. Yours always does, in another tank if you lost your own. On Easy a new tank is there for the next battle.
- Pick your main gun ammo on the Task force page: **Balanced** (20 sabot, 12 HEAT, 4 MPAT, 4 STAFF), **Tank killer** (28/4/2/6), **Bunker buster** (12/20/6/2) or your own mix with **-** and **+**. Every tank in your platoon carries the same 40 rounds, and the ammunition truck refills that mix. The page suggests one for the enemy you face. Your choice is kept between battles (`AmmoLoad` in the INI).
- Crews save STAFF for tanks beyond 2 km, where it strikes the roof, and keep a loaded round instead of swapping it back and forth.
- The laser and all rounds use the true size and heading of each vehicle. The original game tested one 4 x 4 m box, so shots at the nose or tail of a side-on tank passed through. The armor face now follows the direction a round came from, so a flank hit is a flank hit anywhere along the side. This works for both sides.
- Take the others in any order. Each is complete when no enemy vehicle is left within 1 km and a NATO vehicle is there. From Medium up a relief platoon arrives after 7 to 10 minutes, so a quick push meets less.
- Each extra objective pays 3 CP. A SAM site also takes enemy SAMs down for 2 battles, a depot silences artillery, a fuel site weakens enemy armor and an airfield opens to NATO. The effects count even if you lose the main fight.
- The game asks whether to leave once everything is done. To stop earlier, end the mission yourself.
- Each completed objective gets a radio call as well as the on-screen message. Battalion calls "Objectives achieved" when the main one falls with others still open. Every other one gets "Good job!" These follow the **Radio chatter** setting.
- The Task force page, the in-game map (**F3**) and the battle panel show the numbers. On the map a gray line runs round the vehicles of your own platoon. Convoy ambushes keep a single objective.

**Fuel.** Each side has a fuel stock, shown on the **Intel** page. Both start at 75%.

- Depots, refineries and, in Poland, the rear railheads supply it. The refineries in Iraq count double: KKMC, Basra and Burgan. A contested site supplies nobody. The bigger the army, the more it uses.
- Below 30% an army is short of fuel and its units refit at half speed. If that is the enemy, the second wave of an attack on a Hold also sets off two minutes later. A short enemy also fields older tanks and fewer aircraft. A short NATO gives you 1 point less for allied platoons.
- A successful fuel raid burns 25% of the enemy's stock, and a fuel site taken as an extra objective burns 15%. Both also leave the enemy short for the next battles, whatever is left in the stock.

**Intel page.** One graph at a time compares NATO with the enemy since day 1: fuel, vehicles, supply or sectors. Enemy figures are estimates, drawn as a shaded band that always contains the true value. Better intel narrows it. Elsewhere the size of an enemy force is given in words: a few means up to three vehicles, several up to nine, many ten or more. Units are strong, weakened, badly weakened or nearly destroyed. A recon flight shows the exact numbers for its mission. Hover over the graph to read any day. The lists below it show the fuel sites, units or sectors behind the numbers. Saves from earlier versions start their record, and their fuel, when first opened.

**Maps.** Scroll to zoom and drag to pan on both the theater map and the battle map of the Task force page. With large text or a small window, hold **Ctrl** while scrolling.

**Winning the war.** At 15 of 20 sectors, or with all four enemy headquarters taken, the board changes to one final battle for Kuwait City (Brest in Poland). It has no deadline. The enemy's strongest unit digs in there, or attacks if you already own the city. Win it with a tank of your platoon left and the war is over. Then choose **Free play** on the same map or a **New campaign**. The enemy wins at 15 sectors.

Attacks other than convoy ambushes meet one or two manned strongpoints: a trench with a rifle platoon, an MG bunker and often an AT-4 bunker, sometimes under a net. The tactical map shows their arcs. Below 60% intel it only marks a suspected position within about 300 m.

After a battle the update screen says what happened, why it matters and what changed elsewhere. On the map, ground gained is hatched in green and ground lost in orange, and an arrow follows every unit that moved. The original campaign update screen no longer appears in Dynamic mode.

**Dug in n/3** measures a sector's defenses. Each level adds stronger positions, keeps one more enemy platoon in place instead of counterattacking, and reduces the ground you gain. Destroy every bunker of a strongpoint to lower it by one for good, even if you lose the battle. Capturing the sector clears it. The enemy keeps digging in on ground it holds, and on contested ground you leave alone.

Digging in also protects the armor around the objective. At level 1 two vehicles sit hull-down in revetments. At level 2 two platoons do, one of them under camouflage nets. At level 3 it is three platoons, all netted. A small attacking force gets fewer. From the front these vehicles stay put and fight with the turret. Turn their flank for about four seconds, by getting more than 75 degrees off their front where they can see you or within 400 m, and the whole platoon backs out, turns its front armor to you and stands again up to 90 m behind its bays. It has lost its cover by then. Hand-placed trenches near the objective are manned too, up to four, when their higher bank faces your start. Their squads come out of the village garrisons.

On **Hold** missions the strongpoints are yours. Contested ground gives you a trench and an MG bunker. A sector NATO owns adds an AT bunker with Javelins and a revetment for each of your tanks. At 75% control or more you get a second position and nets. Heavy sector damage costs one level. Your platoon waits in its revetments until you set a waypoint or give a movement or formation order. Halt, fire and hold fire leave it there. If you drive off, only your own tank goes and the others stay until you call them. A tank whose flank is turned for 8 seconds, past the cover of its bay, backs out up to 90 m and turns its front to the enemy. In your own tank you get a warning instead. Auto Drive (`A`) without waypoints stays in the bay until they hit you or fire from the flank. Enemy HEAT destroys your bunkers in one or two hits.

Bunker crews on both sides only pick targets their slit covers.

The host's strongpoints appear on every PC in LAN co-op. `python tools/run_campaign.py --overlay DIR` tries map files in a private copy without installing them.

## Task force and battle support

In Dynamic mode, the Task Force screen keeps the tactical map on the left and shows your forces on the right. It lets you spend 2 CP per extra requisition point (up to three) or 4 salvage for 12 hours of immediate platoon repairs. The screen shows the cost before launch. Presets use only the free allowance.

Each battle comes with free fire support that you call from the map. On Easy and in the battle that ends the war it is what the original game assigns: usually mortars, howitzers, rocket launchers and attack helicopters. On Medium and Hard it is one 155 mm battery, and mortars where the mission has them. The same screen sells the rest and more. An **artillery barrage** (2 CP) fires five missions at the enemy groups that matter most, never closer than 450 m to friendly units. **Air cover** (4 CP) sends attack helicopters and intercepts the enemy flight. On Hard, active SAMs keep the helicopters away. **Rockets** (3 CP) puts MLRS rocket launchers on call. **Recon** (2 CP) is paid at once and raises the mission's intel to 100%, which also puts a drone over the battlefield. Barrage, air cover and rockets are paid after the battle.

## Air support and enemy reactions

**Enemy air support** appears in the briefing and orders. Medium and Hard operations can draw one OPFOR combat flight, and most Holds do, even when NATO has close air support. Easy operations have no enemy combat flights. The flight takes off within the first two minutes.

- The final battle always has artillery and attack helicopters, whatever the SAMs are doing. Only a storm grounds the helicopters.
- Suppress SAMs to unlock NATO aviation on Hard operations. During suppression, Dynamic raids favor fuel or artillery targets when available.
- Deny OPFOR its last local airfield to reduce Su-25 sorties. Holding an airfield gives NATO patrols a better chance to intercept jets. Attack helicopters can still operate from forward sites.
- Fuel raids and aircraft losses reduce future flights. Low cloud grounds jets and limits enemy helicopters. Sandstorms ground combat flights on both sides.

**Enemy reactions.** Enemy units react to contact on their own in the Dynamic campaign. A halted tank faces its contact. Part of a tank group can move outward while the rest support it. A BTR-90 can unload and move back after contact, and a stationary Shilka can reposition. Native platoons retain their objectives, weapon selection and firing checks. Movement depends on contact, terrain, orders and mobility. Active reactions appear under `[TACTICS]` in the game log.

## Campaign simulator

Run `./build.ps1 -SimulatorOnly` to build the standalone campaign simulator. It runs without a game installation or graphics interface. Use `--trace` to follow operations and `--save` to test a copy of a commander in memory. See the [simulator guide](DYNAMIC_CAMPAIGN.md#510-headless-simulator) for scripted battles, batch tests and model assumptions.

```powershell
.\build\campaign_sim.exe --lodz --trace
.\build\campaign_sim.exe --days 10 --runs 100 --seed 7 > campaigns.csv
```

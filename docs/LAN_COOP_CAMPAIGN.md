# LAN Co-op Campaign (native LAN transport)

M1TP2 v1.2 already contains a complete co-op campaign: the host owns the campaign save (`pltrcd.dat`),
up to three more players crew **Tanks 2–4** of the host's platoon. On modern Windows it was unusable because it ran on DirectPlay 3A (an optional legacy
Windows feature, menu-index bugs, Win32 pop-up dialogs over a fullscreen game).

`m1tp2-native` replaces the whole DirectPlay layer with a Winsock2 LAN transport (`src/net_lan.cpp`).
The game's own lobby and briefing are still used. The Dynamic campaign adds its own screens around them.

## How to play

1. **Host**: Main Menu → **Multiplayer** → pick *any* connection type (IPX / TCP/IP / Modem / Serial all
   map to LAN now) → **HOST GAME** → in Platoon Records pick an **active campaign platoon** (or start a
   new one) → the Waiting Room opens.
2. **Wingmen** (up to 3): Multiplayer → any connection type → **JOIN GAME**. Hosts on the
   LAN appear as `NAME (players/5)`; click one. Use **REFRESH** if the host started after you opened the
   list.
3. In the Waiting Room the host drags players into the U.S. Forces slots: slot 1 = host's Tank 1,
   slots 2–4 = Tanks 2–4. Leave the OPFOR slot empty. A wingman can also take a tank with **Take** on the
   *Co-op Platoon* panel, or pick one in the launcher before joining. **F12** opens lobby chat (the settings overlay moves to
   **Insert** while you are in a session; in the 3D sim F12 opens the overlay as usual).
4. The host presses **START** and plans the operation: mission, objectives, ammo loads, support, reserves and
   rush repairs. Everyone gets the briefing, then the battle. Each player simulates their own tank.
5. When the host ends the battle it ends for everyone. After the debrief the host's campaign is updated and
   every player sees the same campaign report. **Last battle report** on the panel opens it again.

### Joining a battle under way

A wingman who dropped out, left early or comes late does not have to wait. The launcher shows such a game as
`IN BATTLE, TANK FREE`, with **JOIN THE BATTLE**. From the Waiting Room, **Join** on the *Co-op Platoon* panel
does the same. The player takes over a living tank of the platoon from its AI crew, as it stands: position,
ammo, damage and casualties. A player who comes back under the same name gets the old tank if it is alive.
Whoever leaves on purpose stays in the Waiting Room until they press **Join**.

### Practice range

The host ticks **Practice range** on the *Co-op Platoon* panel, or starts with **Host on LAN** in the launcher's
Proving Grounds window. **Set up...** changes the exercise. The next battle is then the range instead of a campaign
operation. The host owns the targets and bunkers. Every PC shows the same hit feed (`RangeLine`) and follows the
host's live settings (`Range`). Joining, leaving and coming back work as in a campaign battle. The platoon needs a
campaign under way, because the stock game builds the battle from it. That record is copied first and put back
afterwards, and nothing is saved.

Only the host needs the campaign save. Co-op plays the **Dynamic** campaign; a host set to Original 1998
is sent back to the Waiting Room.

Every player must run the same build and the same mods. The build is checked when joining: the launcher
marks other hosts as `DIFFERENT VERSION`, and a refused player is told both versions. Maps and unit
data are checked again by checksum before each operation.

## Network requirements

| What | Default | Notes |
|---|---|---|
| TCP session port | `47710` | Host only. Windows Firewall asks once when you first host; allow **Private networks**. |
| UDP discovery port | `47710` | Host answers broadcasts on the same port number. |
| Max players | 4 | Host + 3 wingmen. |

Discovery probes the limited broadcast address, every adapter's subnet broadcast, `127.0.0.1` (two copies
on one PC), and any addresses in `NetJoinAddress`. For VPNs such as Tailscale/ZeroTier, or for routed
subnets where broadcasts don't arrive, put the host's address there.

## Settings (`m1tp2_recomp.ini`, the launcher's LAN co-op tab, or Insert → LAN co-op)

```ini
NetPort = 47710         ; TCP session + UDP discovery port
NetJoinAddress =        ; extra hosts to probe when joining, e.g. 10.0.0.5, 192.168.2.20:47710
```

The native transport is always on. The 1998 netcode sends a vehicle's state right away when its driver or gunner input
changes or it fires (about 20 force-resync sites set `obj+0x14C = 0`). Between those events it
dead-reckons and only re-broadcasts every 8–16 s, which suited 28.8k modems. On LAN the game
re-broadcasts every 1.5–2.5 s (patched at `0x421D17`, `0x42C650`, `0x42D3AA`, `0x451061`). A player's
own tank goes out five times a second and every other vehicle on the move twice (`glide` in `src/coop_field.cpp`).

The stock game rounds positions down to whole metres and moves a vehicle to each update at once. Now they
go out in sixteenths of a metre, and the receiver spreads the difference in position, hull, turret and gun
over the time to the next update (hooks at `0x457F5A` and `0x458014`). An error of more than 20 m, or 80 m
for aircraft, is still corrected at once. The base for the small updates (`obj+0x618`) is a separate copy,
so the shown position cannot upset them.

## How it works

M1TP2 calls DirectPlay only through 16 wrapper functions at `0x419B00`–`0x41ABC0` (the COM pointer
`0x479508` is never touched elsewhere). Each wrapper is jump-hooked after its prologue bytes are
checked. If any prologue differs, nothing is patched.

| Wrapper | Replacement |
|---|---|
| `DP_Init` `0x419B00`, `EnumConnections` `0x419FC0`, `InitConnection` `0x41A200` | WSAStartup; every connection type maps to LAN (fixes the IPX/TCP index shift) |
| `EnumSessions` `0x41A340` | ~1.2 s UDP discovery; lists joinable sessions (in the lobby, or in a battle with a free tank) like `DPENUMSESSIONS_AVAILABLE` |
| `HostSession` `0x41A900` / `JoinSession` `0x41A9E0` | TCP listen + UDP responder / connect + HELLO→WELCOME handshake |
| `EnumPlayers` `0x41A660`, `GetPlayerName` `0x41A5E0`, `GetPlayerIndex` `0x41A620` | Publish the player snapshot in the game's own arrays (`0x51A778`/`0x51A77C`/`0x51A790`, local DPID `0x51A794`) |
| `Send` `0x41AB30` | Player index → DPID; `-1` = all others; send-to-self loops back (DirectPlay semantics) |
| `Lock`/`UnlockSession` `0x41AA50`/`0x41AAC0` | Host refuses joins during a battle, unless the AI drives a tank that a player can take |
| `StartRecvThread` `0x419F10`, `Leave`/`Shutdown` | No background thread; graceful close |

**Main-thread dispatch.** Stock DirectPlay ran the game's message handlers on a background receive
thread, which raced the 3D sim's 128-slot ring buffer (`0x521CF0`). Now all socket I/O and dispatch run
on the main thread: from the SDL message pump (every menu and lobby loop) and right before the sim's
`DrainNetRx` (`0x41E485` → `0x457890`). Messages go through the game's own dispatchers (`0x419B80` app,
`0x419C90` system). While the sim is running, type-3 sim packets are held back whenever the ring is
full, instead of overwriting unread slots.

**Topology.** A TCP star: the host relays client→client traffic, so clients only need to reach the
host. Joins and leaves become `DPSYS_CREATEPLAYER` (3) / `DPSYS_DESTROYPLAYER` (5) for the lobby
callbacks. If the host drops, clients get `DPSYS_HOST` (0x101), which the Waiting Room shows as
*HOST DISCONNECTED, SESSION ABORTED*, as in stock.

### Wire protocol (v5)

UDP discovery: `UdpHeader{ "M1TPLAN1", proto, kind=1 DISCOVER, nonce }` → `UdpOffer{ header kind=2,
sessionId, tcpPort, players, maxPlayers, locked, name[32], CampaignAdvert, build[24] }`. The first 64
bytes stay the same in every version, so a host on another version can still be named.

TCP frames: `{ u32 len, u32 kind }` + payload.

| kind | dir | payload |
|---|---|---|
| 1 HELLO | C→H | `u32 proto, char name[32], char build[24]` |
| 2 WELCOME | H→C | `u32 yourDpid, u32 hostDpid, u32 n, n × {u32 dpid, char name[32]}` |
| 3 REJECT | H→C | `u32 reason, char build[24]` (1 full, 2 battle in progress, 3 version) |
| 4 PLAYER_ADD / 5 PLAYER_DEL | H→C | `u32 dpid (+ name[32])` |
| 6 APP | both | `u32 from, u32 to (0 = all)`, then the stock DirectPlay message (`msg[0]` = game type 0..10) |
| 7 PING / 8 PONG | both | `u32 tick, u32 live` (every 2 s, or 1 s with `live` = 1 while running the 3D battle) |
| 9 BYE | both | — |
| 10 MISSION | H→C | `u32 transaction, Mission` (Dynamic co-op op, world checksum, custom OPORD & site data) |
| 11 MISSION_REPLY | C→H | `u32 transaction, u32 accepted` |
| 12 MISSION_CANCEL | H→C | `u32 transaction` |
| 13 FINAL_TANK | C→H | `u32 transaction, u32 status \| (crewDeadMask << 2)` (authoritative wingman debrief & KIA report) |
| 17 BATTLE | both | `u32 transaction`, then a battle note up to 8 KB (`src/coop_field.h`). A wingman's note goes to the host only. Transaction 0 is from the host to the whole session (the campaign report) |

## Dynamic Campaign co-op (`src/campaign_coop.cpp`)

In Dynamic mode, the host remains authoritative over the campaign save (`pltrcd.dat`,
`m1tp2_dynamic_campaign.bin`, `m1tp2_theater_state.bin`, `m1tp2_repairs.bin`) and runs AI for **both**
sides (`RUNAI: RED` is forced onto the host's battle file so a wingman never hosts enemy AI).

Silence limits: a PC that last reported `live` is dropped after 12 s (a wingman) or 20 s (the host). In
menus and while loading the limit is 60 s, since the game may not pump the network then.

- Before distributing stock `BattleData`, the host opens the Dynamic operation selector, checks
  every player's Tank 1–4 slot assignment, and sends each wingman a `Mission` payload (`T_MISSION`)
  with a compatibility checksum of resolved world files, effective `UnitTypeTable` data, and map
  settings.
- Each wingman writes a stripped local `Game\m1tp2_wingman_battle.txt` (no duplicate platoons or
  `RUNAI: RED`), mirrors custom landmarks/fortifications (`TOWN 6..10`), and displays the same OPORD
  briefing text.
- After exiting combat and before debrief scoring (`0x40A2DB → 0x43E140`), each wingman sends
  `T_FINAL_TANK` with its authoritative tank status (1–3) and 4 crew KIA flags. The host waits up
  to 15 s for all launched DPIDs. For a wingman who hasn't reported by then it keeps the last state it saw
  of that tank, and the battle is saved either way. If a
  wingman drops **pre-battle**, the host rolls back the front state and discards the incomplete
  battle.
- **Disconnect → AI handoff.** If a wingman disconnects mid-battle, the host reclaims that tank
  (`0x42B5D0` new host-owned ID, `0x40FD90` remap & blacklist, `0x4589B0` `0x51` broadcast, full
  `0x41` state resend) so the AI takes over immediately instead of the tank freezing, and remaining
  players keep fighting through debrief and campaign save. If the drop happens during the debrief
  wait, the host keeps its last recorded state for that tank.
- **The host leaves.** `Over` ends the battle for every wingman at once, so their reports arrive while the
  host waits for them.
- **Joining a battle** (`joinBattle`). The host writes the seat into the stock table (`0x88D1B0`), sends the
  `Mission` and then the stock launch messages 5, 6 and 2, which skip the briefing. The player claims the tank
  as at a normal start. `Mission.firstId` moves its id counter past ids already used, since a tank's old id is
  ignored by the other PCs. The host counts the player in once the tank has changed owner.
- **Missiles.** The stock remote update of a wire-guided missile (`0x408090`) reads its launcher without
  checking for it. `followMissile` waits until the launcher is known.
- **Immediate claim sync (`0x41E49E → 0x40FE20`).** Fixes a stock 1998 bug where a client claimed
  its tank, deferred `0x51` until the next frame, and left `obj+0x150` set so the host dropped
  `0x48` deltas for up to 12 s. `claimTank()` sends `0x51` and a full `0x41` packet immediately.

## One battlefield (`src/coop_field.cpp`)

Stock simulates each object on the PC that owns it (top byte of its ID). The shooter's PC flies a round
and the target's owner applies the damage. The host owns every AI unit, so it also owns what is placed
for the operation.

- **Ground.** Relief, forest clearings, roads and added buildings are built on every PC by the same code
  from the same files and battle box. The game leaves the outer row and column of heights as the previous map
  had them, so they are filled first. Otherwise the ground depends on what a PC has played before. A checksum goes out with the field note. If a wingman's differs, the
  log says so and the player gets a message.
- **Placed works.** The host sends every trench, revetment, net and bunker of the operation, and the
  numbered objectives, whole and only after a change (`Field`). A wingman keeps the last one and applies
  it once its world is loaded.
- **Bunkers.** The PC that owns the round reports a hit (`Hit`), the host decides what it did, and the new
  state goes back to everyone.
- **Nets.** A shot from under a net gives the place away on every PC (`Shot`).
- **Objectives.** The host scores them. Wingmen get the same messages and map marks.

- **Joining.** A PC that has just loaded asks for every unit in full (`Ready`), so its player has a tank
  at once instead of at the next full update, up to 12 s later.

## Enemy AI, damage and crews

- **AI.** Platoon tactics run on the host only, since it owns every AI vehicle. Weapon tables and driving
  are the same on every PC, because each PC moves every vehicle between updates. Another player's tank
  follows stock movement. A hold gets the same extra platoons and shelling as solo.
- **Night spotting.** A wingman's main gun shot goes to the host (`Flash`), so enemy crews notice it as
  they notice the host's.
- **Damage.** The target's owner resolves each hit with the enhanced model. A hit from another PC arrives
  by the stock message `0x45`. Fires, wear and used ERA go to the others after each change (`Damage`).
- **New ids.** A tank gets a new id when a player takes it over, and again if the AI takes it back. Its
  damage and crew records move with it.
- **Campaign.** The host sends crew skills and earlier wear at the start (`Platoon`). A wingman reports what
  its crew has done (`Crew`). The host saves wear and crew practice. Everyone keeps the tank picked in the
  lobby, so the host's crew does not swap into a healthier one.

## Artillery and air support

- **Who owns it.** The host owns every battery and flight, plans the barrages and flies the shells. Stock
  messages already carry the damage, the burst sprites, smoke and aircraft to the other PCs.
- **Calling.** Any player can call a battery or flight from the map. The call goes to the host, and only
  the host acts on it. Stock also ran it on the caller's PC, which fired the mission twice. The answers on
  the radio come back to everyone (`Call`), since stock plays them on the host only.
- **Ready or not.** The host sends a battery as soon as its state changes. Stock waits 30 to 40 seconds.
- **Impacts.** The PC that flies a heavy round tells the others where it landed (`Burst`). They draw the large
  burst and get the shake, the "Incoming" call and the shell report. This covers tank rounds and missiles too.
- **Buying.** The host buys the barrage and air cover with the campaign's CP and pays after the battle. A
  barrage keeps 450 m from every friendly tank, players included.

## Orders, supply and what a wingman sees

- **Orders.** The host picks ammo loads, extra objectives, reserves and rush repairs as in solo and pays the CP.
  One load applies to the whole platoon. Fewer than four tanks can go, but a player's tank always does.
- **Ammo truck.** Any player can call it (Ctrl+A). The host pays and drives it (`SupplyCall`, `Supply`). Each PC
  reloads the tanks it owns.
- **Banner and targets.** The host sends the operation banner (`Order`), the count of special targets
  (`Targets`) and short messages (`Word`).
- **Radio.** Contact reports, casualties and other calls of AI platoons are made on the host and sent on
  (`Call`).
- **Campaign report.** After the battle the host sends the campaign and the result (`War`, 8 KB at most). It is
  shown and then dropped. A wingman's own campaign is never touched.

Different from solo by design: no pause, no switching to another tank, and crews stay in the tank picked in the
lobby.

## Testing

`python tests/run_net_lan_test.py` builds `tests/net_lan_harness.cpp` with the real `net_lan.cpp` and
runs a host, three wingmen and a late joiner on loopback. The harness maps the few game addresses the
transport touches and stands in for the stock dispatchers. It checks:

- discovery
- joins and roster order
- `T_MISSION` / `T_MISSION_REPLY` / `T_MISSION_CANCEL` and `T_FINAL_TANK` (first valid report wins, duplicate ignored)
- 8 KB BattleData delivered intact to each wingman
- broadcast acks
- chat relayed between clients
- send-to-self
- 4,500 sim packets with no loss
- a late joiner can't see a locked session (the game runs below cover joining a battle)
- leave notifications
- host-loss signalling (`0x47950C`)
- a different build is not listed, is refused on a direct join, and both sides are told why
- a wingman that goes silent in battle is dropped after 12 s

`python tools/run_lan_campaign.py --players 4 --casualty` launches 2–4 isolated game copies over
loopback, runs two consecutive Dynamic campaign operations with Tank 2 gunner casualty injection,
and verifies debrief confirmation, crew replacement, host save reload, and unchanged client saves.
`--drop-tank 2` kills a client mid-battle to verify disconnect → AI handoff and debrief completion; add
`--freeze --seconds 35` to hang it instead. `--mute-tank 3` withholds that client's debrief report.
`--field` plays attacks: Tank 2 breaks a bunker and every PC must see the main objective taken. Every run
also checks that the ground matches and that only the host runs tactics. `--support --seconds 75` buys
support, has Tank 2 call every battery and flight, then plays a hold under enemy guns. `--damage` burns, wears and shoots
vehicles across PCs, then checks what each PC shows and what the campaign keeps. `--orders --seconds 75`
covers loads, extra points, reserves, rush repairs and the ammo truck. `--drop-tank 2 --rejoin` restarts the
killed client, which must get its tank back. `--leave-tank 3 --come-back` leaves early and returns from the lobby.
`--range --seconds 20` makes the first battle a practice range, checks that every PC saw the same hits and that no save file
changed, then plays a campaign battle. `--ranges 2` makes both of them practice.
`--drive --seconds 28` drives every player's tank with the keyboard and checks that no other PC sees it jump. `--rough` turns
smooth movement off to compare. A jump is movement in one frame that the tank's own speed does not explain. With two copies
on one PC it was 0.5 to 3.1 m, with turret snaps of 20 to 24 degrees, and is now 0.04 m or less. The 1 m by which the game
pushes apart two vehicles that touch happens in solo too and is counted separately (`pushes`). `M1TP2_CAMPAIGN_DRIVE=1` does the same in `tools/run_campaign.py`.

## Roadmap

- A long game with three or four real PCs. Two have been played. The automatic tests run copies of the game on one PC.

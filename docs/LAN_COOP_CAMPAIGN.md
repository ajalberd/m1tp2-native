# LAN Co-op Campaign (native LAN transport)

M1TP2 v1.2 already contains a complete co-op campaign: the host owns the campaign save (`pltrcd.dat`),
up to three more players crew **Tanks 2–4** of the host's platoon, and an optional fifth player can take
the OPFOR slot. On modern Windows it was unusable because it ran on DirectPlay 3A (an optional legacy
Windows feature, menu-index bugs, Win32 pop-up dialogs over a fullscreen game).

`m1tp2-native` replaces the whole DirectPlay layer with a Winsock2 LAN transport (`src/net_lan.cpp`).
The game's own lobby, briefing, battle and debrief code is unchanged.

## How to play

1. **Host**: Main Menu → **Multiplayer** → pick *any* connection type (IPX / TCP/IP / Modem / Serial all
   map to LAN now) → **HOST GAME** → in Platoon Records pick an **active campaign platoon** (or start a
   new one) → the Waiting Room opens.
2. **Wingmen** (up to 3, plus 1 OPFOR): Multiplayer → any connection type → **JOIN GAME**. Hosts on the
   LAN appear as `NAME (players/5)`; click one. Use **REFRESH** if the host started after you opened the
   list.
3. In the Waiting Room the host drags players into the U.S. Forces slots: slot 1 = host's Tank 1,
   slots 2–4 = Tanks 2–4, OPFOR slot = machine 5. **F12** opens lobby chat (the settings overlay moves to
   **Insert** while you are in a session; in the 3D sim F12 opens the overlay as usual).
4. The host presses **START**: everyone gets the briefing, then the battle. Each player simulates their
   own tank locally. After the debrief the host's campaign save is updated (damage, crew KIA, medals)
   and everyone returns to the Waiting Room for the next battle.

Only the host needs the campaign save. Every player should run the same `m1tp2-native` version and the
same mods. The protocol version is checked on join, but mod/config parity is not yet.

## Network requirements

| What | Default | Notes |
|---|---|---|
| TCP session port | `47710` | Host only. Windows Firewall asks once when you first host; allow **Private networks**. |
| UDP discovery port | `47710` | Host answers broadcasts on the same port number. |
| Max players | 5 | Host + 3 wingmen + 1 OPFOR (same as the 1998 session limit). |

Discovery probes the limited broadcast address, every adapter's subnet broadcast, `127.0.0.1` (two copies
on one PC), and any addresses in `NetJoinAddress`. For VPNs such as Tailscale/ZeroTier, or for routed
subnets where broadcasts don't arrive, put the host's address there.

## Settings (`m1tp2_recomp.ini`, or Insert → View → LAN Multiplayer)

```ini
LanMultiplayer = 1      ; 0 = leave stock DirectPlay in place
NetPort = 47710         ; TCP session + UDP discovery port
NetJoinAddress =        ; extra hosts to probe when joining, e.g. 10.0.0.5, 192.168.2.20:47710
NetSyncInterval = 2     ; periodic vehicle resync in seconds (0 = stock 8-16 s)
```

`NetSyncInterval`: the 1998 netcode sends a vehicle's state right away when its driver or gunner input
changes or it fires (about 20 force-resync sites set `obj+0x14C = 0`). Between those events it
dead-reckons and only re-broadcasts every 8–16 s, which suited 28.8k modems. On LAN the default
re-broadcasts every 1.5–2.5 s (patched at `0x421D17`, `0x42C650`, `0x42D3AA`, `0x451061`).

## How it works

M1TP2 calls DirectPlay only through 16 wrapper functions at `0x419B00`–`0x41ABC0` (the COM pointer
`0x479508` is never touched elsewhere). Each wrapper is jump-hooked after its prologue bytes are
checked. If any prologue differs, nothing is patched.

| Wrapper | Replacement |
|---|---|
| `DP_Init` `0x419B00`, `EnumConnections` `0x419FC0`, `InitConnection` `0x41A200` | WSAStartup; every connection type maps to LAN (fixes the IPX/TCP index shift) |
| `EnumSessions` `0x41A340` | ~1.2 s UDP discovery; lists joinable (unlocked, not full) sessions like `DPENUMSESSIONS_AVAILABLE` |
| `HostSession` `0x41A900` / `JoinSession` `0x41A9E0` | TCP listen + UDP responder / connect + HELLO→WELCOME handshake |
| `EnumPlayers` `0x41A660`, `GetPlayerName` `0x41A5E0`, `GetPlayerIndex` `0x41A620` | Publish the player snapshot in the game's own arrays (`0x51A778`/`0x51A77C`/`0x51A790`, local DPID `0x51A794`) |
| `Send` `0x41AB30` | Player index → DPID; `-1` = all others; send-to-self loops back (DirectPlay semantics) |
| `Lock`/`UnlockSession` `0x41AA50`/`0x41AAC0` | Host refuses joins during a battle |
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

### Wire protocol (v1)

UDP discovery: `UdpHeader{ "M1TPLAN1", proto, kind=1 DISCOVER, nonce }` → `UdpOffer{ header kind=2,
sessionId, tcpPort, players, maxPlayers, locked, name[32] }`.

TCP frames: `{ u32 len, u32 kind }` + payload.

| kind | dir | payload |
|---|---|---|
| 1 HELLO | C→H | `u32 proto, char name[32]` |
| 2 WELCOME | H→C | `u32 yourDpid, u32 hostDpid, u32 n, n × {u32 dpid, char name[32]}` |
| 3 REJECT | H→C | `u32 reason` (1 full, 2 battle in progress, 3 version) |
| 4 PLAYER_ADD / 5 PLAYER_DEL | H→C | `u32 dpid (+ name[32])` |
| 6 APP | both | `u32 from, u32 to (0 = all)`, then the stock DirectPlay message (`msg[0]` = game type 0..10) |
| 7 PING / 8 PONG | both | `u32 tick` (every 2 s; link dropped after 60 s of silence) |
| 9 BYE | both | — |

## Testing

`python tests/run_net_lan_test.py` builds `tests/net_lan_harness.cpp` with the real `net_lan.cpp` and
runs a host, three wingmen and a late joiner on loopback. The harness maps the few game addresses the
transport touches and stands in for the stock dispatchers. It checks:

- discovery
- joins and roster order
- 8 KB BattleData delivered intact to each wingman
- broadcast acks
- chat relayed between clients
- send-to-self
- 4,500 sim packets with no loss
- a late joiner can't see a locked session
- leave notifications
- host-loss signalling (`0x47950C`)

## Roadmap

- **Disconnect → AI**: when a wingman drops mid-battle, hand their tank back to the host (`0x51` ownership
  transfer to machine 1) so the AI drives it instead of it freezing.
- **Enhanced Campaign parity**: `CampaignIsActive()` and the Campaign Director don't run on the MP
  campaign path (`0x409E40` bypasses `CampaignMainLoop`). Sync the host's chosen op, town spawns and
  Theater State to clients over a side channel, plus a lobby hash check for mods / `units.json`.
- Optional direct-IP entry and lobby ping display inside the game's own Join screen.

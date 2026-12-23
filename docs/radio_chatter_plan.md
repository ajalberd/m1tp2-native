# Plan: radio calls from friendly units

**Status:** Plan only. No code written.

## Goal

The game ships nine platoon-net radio phrases (phrases 37–45, clips V5xxx) that it never plays. This plan makes friendly units outside your own tank call them on the radio when the matching event happens.

## How the game plays speech

### The voice function

`FUN_00456d30(sender, phraseId, args...)` is cdecl with variable arguments, one argument per `VAR` token.

- **Who can hear it:**
  - If the sender has a vehicle id in its high byte, the phrase plays only when the sender is your own tank.
  - If the sender is side bits (`sender & 0xC000`), the phrase plays when they equal the player's side `DAT_00486e50`.
  - Calling it with `DAT_00486e50` as the sender always plays; HQ and air phrases already work this way.
- **Speech slots:** each call takes one of 8 speech slots at `0x565300` (200 bytes each). It loads the WAVs and schedules them starting *now* (`GetTickCount()/10`).
- **Overlap:** there is no queue between calls. Two calls made close together will probably talk over each other, so we need our own queue.
- **Phrase table:** `DAT_004f0c58`, 128 rows of 16 tokens. VAR tokens are flagged with `0x8000`. `PHRASE.txt` fills only rows 0–69, so rows 70–127 are free for phrases we define ourselves.
- **Clip table:** `DAT_00563300`, 512 rows of 16 bytes holding the name and, at `+0xC`, the duration in hundredths of a second. 388 rows are used.

### Phrase arguments

These are 0-based and confirmed with the preview WAVs.

| VAR base | Meaning | Range |
|---|---|---|
| 148 / 196 | Platoon callsign (CS#): `index = platoon*6 + company` (Red, Iron, Eagle, … / White, Steel, … / Green, … / Blue, …) | 0–23 |
| 172 | Vehicle number (One–Four) | 0–3 |
| 181 | Enemy type (Armor, Vehicles, Troops) | 0–2 |
| 186 | Direction (Direct front, Right front, …, Left front; clockwise) | 0–7 |
| 225 | Damaged / Destroyed | 0–1 |
| 229 | HE / Cluster | 0–1 |

`Vehicle+0x17c` holds the callsign index. You are addressed as "`<cs>` six". Subunits inherit `+0x17c` from their parent in `FUN_0041ae80`.

### Unit structure

- **Groups:** a group (platoon or company) is an object of type 8. Its `TankData+0x7c` holds 12 member ids.
- **A vehicle's groups:** each vehicle has 3 group ids at `TankData+0xa8`.
- **Kill notices:** when a vehicle is killed, the game sends message `0x53` to all 3 of those groups. The vehicle message handler (`0x42b880`) ignores that message, so it is broadcast but never used.

## Hook points

All of these were found in the decompile. Each would be installed with `InstallCallVerified`, like the gunnery and diagnostics hooks.

| Event | Phrase | Hook | Notes |
|---|---|---|---|
| A friendly AI vehicle picks a **new target** | 39 CONTACT (enemy type + direction); 37 SPOTREP for a later contact from the same platoon | Call site `0x416F12` in `FUN_00416b50`. The game calls the voice function there with phrase 15 for every vehicle, and the side filter drops it unless it's your tank. | The new target id is in `Vehicle+0x88`. We work out the enemy type from the target's object type (vehicle / infantry / aircraft) and the direction from the bearing relative to the reporting vehicle's hull (`+0x4C`). |
| A friendly vehicle **is hit or damaged** | 41/42 "taking heavy fire" | The 6 call sites of the damage function `FUN_00408fc0`: `0x409837`, `0x409906`, `0x421AE7`, `0x42BE43`, `0x42D1A5`, `0x450F18` | Compare the target's damage bits (`TankData+0xB4`) and alive byte (`+0x30`) before and after the call. Count hits per platoon in a sliding window, for example 3 or more hits on 2 or more members within 20 s. |
| A friendly vehicle is **damaged or destroyed** | 43/44 CASREP | Same as above. A kill is when the `+0x30` alive byte goes from nonzero to 0. | Gather losses for about 5 s, then report from a surviving member of the same platoon. |
| **Artillery lands** near friendly units | 38 SHELLREP | Call site `0x42DDE4`. That's where an artillery round object (type 4) calls the impact function `FUN_00409760(obj, -1)`. | Report if the impact is within about 300 m of a friendly platoon vehicle other than yours. HE or cluster comes from the round's weapon type (`obj+0x74`); the mapping needs checking. |
| **You hit a friendly** | 45 "Cease fire, you just shot a friendly" | Same damage hook, plus tracking who fired each shell. | Shells don't store who fired them. Hook the 2 callers of shell spawn `FUN_004069c0` (`0x4166C3`, `0x416899`), and missile spawn, to note the shooter. The existing SpawnObject hook would record shooter-by-slot in a side table, and the damage hook looks up the shell id passed as `param_2`. The phrase is spoken by the friendly vehicle that was hit. |
| You **give a platoon an order** | 40 "FRAGO received, wilco" | The order calls in the command dispatcher `FUN_00437fc0`: `0x4d` engage-sector messages at `0x438113`–`0x43817F`, and the `0x4b` order messages. | The ack comes from the platoon that received the order, after about 1.5 s. Orders given on the map screen still need finding. |

## Design

New file `src/radio_chatter.cpp/.h`, following the same pattern as `diagnostics.cpp`.

1. **Event collectors:** the hooks above only record events. They never call the voice function themselves.
2. **Radio queue** (run once per frame from `grBufferSwap`):
   - A pending call is sent only when all 8 speech slots are idle, so radio calls never talk over your crew or each other.
   - **Priority:** friendly fire > CASREP > heavy fire > CONTACT > SPOTREP > SHELLREP > FRAGO ack.
   - Each pending call expires after about 15 s.
   - **Cooldowns:** per platoon and event type. For example CONTACT 60 s, SHELLREP 45 s, heavy fire 60 s, and a global gap of about 4 s between radio calls.
   - **Delay:** a short, realistic delay of 1–3 s after the event.
3. **Who talks:** only friendly units (your side), never your own tank, because its crew already has intercom lines. The reporter must be alive.
4. **Custom phrases** (optional, rows 70+): CASREP and heavy fire have only 2-vehicle and 3-vehicle versions. Single-loss versions would be built from the same clips. An example is "Red six, White two, CASREP, White one destroyed, grid reference updated on IVIS, out". These rows would be written into the phrase table after it loads.
5. **Settings:** INI key `RadioChatter=1` (also saved by the launcher's INI code), an F12 checkbox, and `[RADIO]` log lines for every call sent or dropped. In LAN co-op the host makes the calls of AI platoons and sends them to the wingmen.

## Probe results (2026-11-29, two missions)

- **Callsign:** `Object+0x17C` on every tank is its platoon's callsign index, the same value as on the platoon object. One mission had your platoon as Sword (4) with Saber (10) and Scimitar (16) as the other friendly platoons. Another had you as Red (0).
- **Platoon membership:** `TankData+0xA8` is *not* the platoon. It lists the infantry squads a vehicle carries. A tank's platoon is found by scanning type-8 group objects for its id in their `TankData+0x7C` member list.
- **Vehicle number:** the member slot in that list. You are slot 0.
- **Side:** friendly side was `0x8000`, enemy `0x4000`.
- **Test calls:** they play correctly through `PlayPhrase(g_PlayerSide, …)`. The queue design waits for all speech slots to be idle, so the overlap question no longer matters. Slots were often busy, with 3 active during combat.
- **New-target hook (`0x416F12`):** fires for every side's vehicles, and matches per-frame polling of `+0x88` exactly. Its two extra arguments are:
  - `a0`: target type, using the TGTTYPE order Troops 0, Tank 1, BMP/IFV 2, Vehicle 3, Aircraft 4, Helo 5.
  - `a1`: direction 0–7, already relative to the vehicle, in the same order as V5 POSIT (VAR 186).

  About 20 friendly events per mission versus about 60 enemy ones.
- **Artillery weapon types** (names from the weapon table at `0x46AE3C + i*0x70`, name pointer at `+0x60`):
  - HE: 52 = 155mm HE, 53 = 81mm HE (mortar), 61 = 5in/54 DP.
  - Cluster: 59 = 155mm DPICM, 58 = Rockeye.

## Unknowns to check in-game first (step 1 of implementation; now answered above)

A temporary F12 / log dump of every friendly vehicle would settle these:

- Whether `+0x17c` really is the 0–23 callsign, and where the vehicle number comes from (probably the member slot in the platoon group's `+0x7c` list).
- Whether phrases queued close together actually overlap.
- Which artillery weapon types are HE and which are cluster.
- Whether the target-acquisition call site fires often enough, and not too often, for AI vehicles.

## Out of scope / options

- HQ "you just shot a friendly" (phrase 64, V8018) and "our data shows…" (phrase 63) are also unused. They could come from HQ in addition to or instead of phrase 45.
- Your own unused crew lines ("Stand by for FRAGO", "Good job", "Cease fire") belong to the player and are left out here.

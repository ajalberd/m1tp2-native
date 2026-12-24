"""Run two to four hidden v1.2 game copies through two Dynamic LAN operations.

Uses real UDP discovery and TCP on loopback only. No installed roster
or strategic save is used. Logs remain under build/lan-campaign-runs.
"""
import argparse
import ctypes
import os
from pathlib import Path
import random
import re
import shutil
import socket
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
MENU = "4571a0:1,414eb4:2,"
HOST = ("414eb4:5,44a1b1:8,44a1b1:1,4531ca:2,453569:2,44a1b1:4,"
        "414576:2,413c9f:1,413c9f:7,413c9f:9,")
CLIENT = "414eb4:6,"
BATTLES = "427918:1,40363c:1,427918:1,40363c:1"
REJOINED = "40363c:1,427918:1,40363c:1"  # no briefing when a battle is under way


def prepare(game, binaries, dest):
    dest.mkdir()
    for name in ("Art", "BATTLES", "Campaign", "Cockpits", "Game", "World",
                 "mods", "SOUND", "Napalm", "foliage"):
        if (game / name).is_dir():
            shutil.copytree(game / name, dest / name)
    for name in ("game.cfg", "MAGSND.DLL", "MPSSNDR.DLL", "SMACKW32.DLL",
                 "9xheap.dll", "Glide.dll", "Glide2x.dll", "Glide3x.dll", "m1tp2_recomp.ini"):
        if (game / name).is_file():
            shutil.copyfile(game / name, dest / name)
    exe = game / "M1TP2_bin.exe"
    shutil.copyfile(exe if exe.is_file() else game / "M1TP2.exe", dest / exe.name)
    for name in ("ddraw.dll", "SDL3.dll", "m1tp2_recomp.dll"):
        shutil.copyfile(binaries / name, dest / name)
    (dest / "pltrcd.dat").write_bytes(bytes(8 * 0x508))
    (dest / ".campaign-worker").touch()


def freeze(proc):
    """Stop every thread but keep the sockets open, like a hung PC or a pulled cable."""
    if ctypes.WinDLL("ntdll").NtSuspendProcess(ctypes.c_void_p(int(proc._handle))):
        raise RuntimeError("Could not freeze the client")


def launch(folder, role, port, args, tank, rejoin=False):
    env = {k: v for k, v in os.environ.items() if not k.startswith("M1TP2_")}
    env.update(M1TP2_CAMPAIGN_SCRIPT=MENU + (HOST if role == "host" else CLIENT) +
               (REJOINED if rejoin else "427918:1,40363c:1," + REJOINED if tank == args.leave_tank and args.come_back else BATTLES),
               M1TP2_CAMPAIGN_LAN="host" if tank == 1 else "client", M1TP2_CAMPAIGN_PORT=str(port),
               M1TP2_CAMPAIGN_DYNAMIC="1", M1TP2_CAMPAIGN_SECONDS=str(args.seconds),
               M1TP2_LAN_TANK=str(tank), M1TP2_LAN_PLAYERS=str(args.players),
               SDL_AUDIO_DRIVER="dummy")
    if rejoin:
        env["M1TP2_LAN_REJOIN"] = "1"
    if tank == args.leave_tank:
        env["M1TP2_CAMPAIGN_SECONDS"] = "8"
        if args.come_back:
            env["M1TP2_LAN_COMEBACK"] = "1"
    if args.casualty:
        env["M1TP2_LAN_CASUALTY"] = "1"
    if args.field:
        env["M1TP2_LAN_FIELD"] = "1"
    if args.damage:
        env["M1TP2_LAN_DAMAGE"] = "1"
    if args.support:
        env["M1TP2_LAN_SUPPORT"] = "1"
    if args.drive:
        env["M1TP2_CAMPAIGN_DRIVE"] = "1"
    if args.rough:
        env["M1TP2_LAN_ROUGH"] = "1"
    if args.range:
        env["M1TP2_LAN_RANGE"] = str(args.ranges)
        if tank == 1:
            env["M1TP2_RANGE"] = args.range
    if args.gun:
        env["M1TP2_LAN_GUNS"] = "1"
    if args.orders:
        env["M1TP2_LAN_ORDERS"] = "1"
        if tank == 1:  # Tank 2 has a player, so it goes along although it is not asked for
            env.update(M1TP2_CAMPAIGN_DEPLOY="13,1", M1TP2_CAMPAIGN_WEAR="3")
    if tank == args.mute_tank:
        env["M1TP2_LAN_MUTE"] = "1"
    info = subprocess.STARTUPINFO()
    info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    info.wShowWindow = subprocess.SW_HIDE
    return subprocess.Popen([str(folder / "M1TP2_bin.exe")], cwd=folder,
                            env=env, startupinfo=info)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, default=Path(r"D:\GOG Games\M1 Tank Platoon II"))
    parser.add_argument("--binaries", type=Path, default=ROOT / "build")
    parser.add_argument("--players", type=int, choices=(2, 3, 4), default=2)
    parser.add_argument("--casualty", action="store_true", help="check a remote Tank 2 crew loss at debrief")
    parser.add_argument("--field", action="store_true",
                        help="play attacks: Tank 2 breaks a bunker, then the main objective falls on every PC")
    parser.add_argument("--damage", action="store_true",
                        help="burn, wear and shoot vehicles across PCs, then check what each PC and the campaign keep")
    parser.add_argument("--support", action="store_true",
                        help="buy a barrage and air cover, Tank 2 calls for fire, then the enemy shells a hold")
    parser.add_argument("--orders", action="store_true",
                        help="two players: ammo loads, extra points, reserves, rush repairs and the ammo truck")
    parser.add_argument("--drop-tank", type=int, choices=(2, 3, 4), default=0,
                        help="kill this client mid-battle in op 1 to verify disconnect -> AI handoff")
    parser.add_argument("--freeze", action="store_true",
                        help="with --drop-tank: hang the client instead of killing it")
    parser.add_argument("--rejoin", action="store_true",
                        help="with --drop-tank: start the client again, it must get its tank back in the same battle")
    parser.add_argument("--leave-tank", type=int, choices=(2, 3, 4), default=0,
                        help="this client leaves each battle early and stays in the lobby; the AI takes its tank")
    parser.add_argument("--mute-tank", type=int, choices=(2, 3, 4), default=0,
                        help="this client never sends its debrief report; the result must still be saved")
    parser.add_argument("--seconds", type=int, default=15)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--keep", action="store_true", help="retain scratch copies")
    parser.add_argument("--drive", action="store_true", help="every player drives off with W and halts with N (--seconds 30)")
    parser.add_argument("--rough", action="store_true", help="move other players' vehicles as the stock game does, to compare with --drive")
    parser.add_argument("--range", nargs="?", metavar="SETUP",
                        const="4,3,0,0,12,0,1,1,1,1;14,2,6,20,0;2,2,14,345,0,3",
                        help="the first battle is a practice range; it must leave the campaign alone (--seconds 20)")
    parser.add_argument("--ranges", type=int, choices=(1, 2), default=1, help="with --range: how many of the two battles are practice")
    parser.add_argument("--come-back", action="store_true",
                        help="the client of --leave-tank asks for its tank again and plays the first battle to the end")
    parser.add_argument("--gun", action="store_true",
                        help="a practice range where the commander's .50 cal deals with infantry and scouts (--seconds 50)")
    args = parser.parse_args()
    if args.gun:
        args.range = args.range or "16,1,0,0,5,0,0,0,1,0;11,2,7,15,0"
    if args.come_back and not args.leave_tank:
        parser.error("--come-back needs --leave-tank")
    if args.drop_tank and args.drop_tank > args.players:
        parser.error("--drop-tank must be <= --players")
    if args.mute_tank > args.players or (args.mute_tank and args.casualty and args.mute_tank == 2):
        parser.error("--mute-tank must be a client without the casualty check")
    if args.rejoin and (not args.drop_tank or args.freeze or args.seconds < 45):
        parser.error("--rejoin needs --drop-tank, --seconds 45 or more and no --freeze")
    if args.leave_tank and (args.leave_tank > args.players or args.seconds < 40 or args.drop_tank):
        parser.error("--leave-tank needs that client, --seconds 40 or more and no --drop-tank")
    if args.freeze and (not args.drop_tank or args.seconds < 30):
        parser.error("--freeze needs --drop-tank and --seconds 30 or more")
    if args.range and (args.seconds < 20 or args.casualty or args.field or args.damage or args.support or args.orders):
        parser.error("--range needs --seconds 20 or more and no campaign checks")
    if not 5 <= args.seconds <= 300 or args.timeout <= 0:
        parser.error("Use 5..300 seconds per battle and a positive timeout")
    if args.support and args.seconds < 70:
        parser.error("--support needs --seconds 70 or more, shells take half a minute to arrive")
    if args.orders and (args.players != 2 or args.seconds < 60 or args.support):
        parser.error("--orders needs 2 players, --seconds 60 or more and no --support")
    output = ROOT / "build" / "lan-campaign-runs"
    output.mkdir(parents=True, exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix="lan-", dir=output))
    print(run, flush=True)
    roles = ["host"] + [f"client{i}" for i in range(2, args.players + 1)]
    procs = {}
    passed = False
    rejoined = 0
    feeds = {}
    try:
        for role in roles:
            prepare(args.game, args.binaries, run / role)
        for _ in range(20):
            with socket.socket() as tcp, socket.socket(type=socket.SOCK_DGRAM) as udp:
                port = random.randint(20000, 45000)  # Windows can reserve whole runs of its own picks
                try:
                    tcp.bind(("127.0.0.1", port))
                    udp.bind(("127.0.0.1", port))
                except OSError:
                    continue
                break
        else:
            raise RuntimeError("No available TCP/UDP loopback port")
        deadline = time.monotonic() + args.timeout
        procs["host"] = launch(run / "host", "host", port, args, 1)
        host_log = run / "host" / "m1tp2_recomp.log"
        # The game registers its join callbacks only after campaign setup.
        marker = f"[AUTOPILOT] Waiting Room RC{port}".encode()
        drop_role = f"client{args.drop_tank}" if args.drop_tank else None
        dropped = False
        rejoined = 0
        while time.monotonic() < deadline:
            if len(procs) == 1 and procs["host"].poll() is None:
                if host_log.exists() and marker in host_log.read_bytes():
                    for tank, role in enumerate(roles[1:], 2):
                        procs[role] = launch(run / role, role, port, args, tank)
            if drop_role and not dropped and len(procs) == args.players:
                all_live = all(
                    (run / r / "m1tp2_recomp.log").exists() and
                    f"Operation 1 controlling Tank {t} ".encode() in (run / r / "m1tp2_recomp.log").read_bytes()
                    for t, r in enumerate(roles, 1)
                )
                if all_live:
                    time.sleep(6.0 if args.damage else 2.0)
                    if args.freeze:
                        freeze(procs[drop_role])
                    else:
                        procs[drop_role].kill()
                        procs[drop_role].wait()
                    dropped = True
                    print(f"{'Froze' if args.freeze else 'Dropped'} {drop_role} (Tank {args.drop_tank}) mid-battle", flush=True)
            if drop_role and args.rejoin and dropped and f"AI took over Tank {args.drop_tank} (".encode() in host_log.read_bytes():
                shutil.copyfile(run / drop_role / "m1tp2_recomp.log", run / f"{drop_role}-before.log")
                (run / drop_role / "m1tp2_recomp.log").unlink()
                procs[drop_role] = launch(run / drop_role, drop_role, port, args, args.drop_tank, True)
                print(f"Started {drop_role} again", flush=True)
                rejoined, drop_role = args.drop_tank, None
            if drop_role:
                if dropped:
                    hlog = host_log.read_text(encoding="cp1252", errors="replace") if host_log.exists() else ""
                    h_done = (f"AI took over Tank {args.drop_tank} (" in hlog and
                              ("[COOP] Practice over" in hlog if args.range else "[DYNAMIC] PostBattle " in hlog and
                               "[COOP] Host finished operation, return to lobby=1" in hlog))
                    s_done = all(
                        (run / r / "m1tp2_recomp.log").exists() and
                        "[AUTOPILOT] dialog 0x40363C -> 1" in (run / r / "m1tp2_recomp.log").read_text(encoding="cp1252", errors="replace")
                        for r in roles[1:] if r != drop_role
                    )
                    if h_done and s_done:
                        passed = True
                        break
                survivors = [p.poll() for r, p in procs.items() if r != drop_role]
                if len(procs) == args.players and any(c not in (None, 0) for c in survivors):
                    passed = False
                    break
            else:
                codes = [p.poll() for p in procs.values()]
                if any(codes) or None not in codes:
                    passed = codes == [0] * args.players
                    break
            time.sleep(0.25)
        else:
            print("LAN test timed out")
    finally:
        for p in procs.values():
            if p.poll() is None:
                p.kill()
            p.wait()
        if rejoined:
            args.drop_tank = 0  # from here on a complete run
        for tank, role in enumerate(roles, 1):
            folder = run / role
            log = folder / "m1tp2_recomp.log"
            if log.exists() and role in procs:
                dest = run / f"{role}.log"
                shutil.copyfile(log, dest)
                lines = dest.read_text(encoding="cp1252", errors="replace")
                print(f"{role} exit {procs[role].returncode}  {dest}")
                for line in lines.splitlines():
                    if line.startswith(("[AUTOPILOT]", "[NET]", "[COOP]", "[DYNAMIC]", "[FIELD]", "[STRONGPOINT]", "[OBJECTIVES]", "[WORLD-DYN] Ground", "[DAMAGE]", "[RANGE]", "[SPOTTER]", "[TC GUN]", "[CREW]", "[TACTICS]", "[GUNS]", "[RADIO] game radio", "[HITFX] artillery", "[GUNNERY] Mouse", "[LOADOUT]", "[DEPLOY] Platoon", "[RESUPPLY]", "[DIRECTOR] Hold")):
                        print(line)
                if args.drop_tank and tank == args.drop_tank:
                    passed &= f"Operation 1 controlling Tank {tank} " in lines
                elif args.drop_tank and tank == 1:
                    passed &= f"AI took over Tank {args.drop_tank} (" in lines
                    passed &= ("Ending practice 1" if args.range else "[AUTOPILOT] Ending battle 1") in lines
                    if args.freeze:
                        passed &= " ms in battle" in lines
                    passed &= bool(args.range) or "[DYNAMIC] PostBattle " in lines
                    passed &= ("[COOP] Practice over" if args.range else "[COOP] Host finished operation, return to lobby=1") in lines
                elif args.drop_tank:
                    passed &= f"Operation 1 controlling Tank {tank} " in lines
                    passed &= "[AUTOPILOT] dialog 0x40363C -> 1" in lines
                else:
                    passed &= "[AUTOPILOT] LAN complete (2 debriefs)" in lines and all(
                        f"Operation {n} controlling Tank {tank} " in lines for n in (1, 2))
                    if tank == 1:
                        passed &= lines.count("[DYNAMIC] PostBattle ") == (2 - args.ranges if args.range else 2) and "Reloaded host campaign" in lines
                        if args.mute_tank:
                            passed &= lines.count(f"No report from Tank {args.mute_tank} ") == 2
                        if args.casualty:
                            passed &= "Host confirmed remote gunner casualty" in lines
                passed &= "Practice left the save files CHANGED" not in lines
                passed &= "DIFFERS FROM THE HOST" not in lines and "invalid battlefield" not in lines
                if tank != 1 and tank != args.drop_tank:
                    # Two battles, or the one that a drop test plays.
                    passed &= lines.count("matches the host") >= (1 if args.drop_tank else 2)
                    if tank == args.leave_tank:
                        passed &= "Asked to join the battle" not in lines
                if args.field and tank != args.drop_tank:
                    if "sees the main objective taken" not in lines:
                        print(f"{role} never saw a main objective taken (see how many objectives the host sent)")
                        passed = False
                    if tank == 2:
                        passed &= "Tank 2 broke bunker" in lines
                wants = ["[COMBAT-AI] Ballistics tables ENHANCED", "[DAMAGE] Enhanced damage on"]
                if not (args.range and args.ranges == 2):  # a practice battle has neither
                    wants += ["[TACTICS] Local"] if tank == 1 else ["[FIELD] Received crews=1"]
                if rejoined:
                    wants += {1: [f"AI took over Tank {rejoined} (", f"WING{rejoined} has taken over Tank {rejoined}",
                                  f"Confirmed Tank {rejoined} status="],
                              rejoined: ["Asked to join the battle", "Received crews=1"]}.get(tank, [])
                if args.range:
                    if tank == 2 and not rejoined and not args.gun:  # it finishes a target that lives on the host's PC
                        wants += ["[SPOTTER] TARGET, CEASE FIRE", "Voice line target_cease.wav: loaded"]
                    wants += ["[RANGE] Co-op practice, " + ("host" if tank == 1 else "wingman")]
                    if tank == 1:
                        wants += ["[COOP] Practice over, campaign"]
                        if not args.gun:
                            wants += ["Mouse step 1, turret control 1, locked 1", "Mouse step 2, turret control 0, locked 0"]
                        passed &= lines.count("Practice left the save files alone") == args.ranges
                    if args.gun:
                        wants += ["[TC GUN] Engaging infantry", "The commander took on"] + (["of small arms at the commander"] if args.range.split(";")[0].endswith("1") else []) if tank == 1 else ["Commanders' guns of other tanks: ", "Hatch setting 1", "Voice line V4022: loaded", "Voice line V4021: loaded", "Voice line my_call.wav: loaded", "The commander took on"]
                    if tank != rejoined:
                        over = re.search(r"practice over, (\d+) impacts, (\d+) damaged, (\d+) destroyed", lines)
                        seen = re.findall(rf"Tank {tank} sees (.*)", lines)
                        if args.ranges == 2:  # the second battle's first count depends on the moment it is taken
                            seen = [s for s in seen if " left, " in s]
                        if tank == args.leave_tank:  # it counts once more on its return
                            seen = seen[:1] + seen[-1:]
                        feeds[role] = (*map(int, over.groups()), *seen) if over else None
                if args.drive:
                    find = lambda text: [tuple(map(float, m)) for m in re.findall(rf"Tank {tank} {text}", lines)]
                    drove = find(r"drove (\d+) m, state 22, throttle (-?\d+)")
                    slowed = [float(n) for n in re.findall(rf"Tank {tank} slowed to throttle (-?\d+)", lines)]
                    rest = find(r"stopped, ([\d.]+) m in 1 s, throttle (-?\d+)")
                    steps = [float(n) for n in re.findall(r"largest jump ([\d.]+) m and turret", lines)]
                    print(f"{role} saw another player's tank jump at most {steps} m")
                    if tank <= 2 and not args.rough and (len(steps) < 2 or max(steps) > .3):
                        passed = False
                    # Three times W gives at least 3/4 throttle, one S takes one step off, N stops.
                    # The distance depends on the ground and on the tanks alongside.
                    if not (len(drove) == len(slowed) == len(rest) == 2
                            and all(m >= 5 and gear in (2, 3) for m, gear in drove)
                            and all(s == d[1] - 1 for s, d in zip(slowed, drove))
                            and all(m < 0.5 and gear == 0 for m, gear in rest)):
                        print(f"{role} did not follow the W, S and N keys: {drove}, then {slowed}, then {rest}")
                        passed = False
                if args.leave_tank and tank == 1:
                    if args.come_back:
                        wants += [f"WING{args.leave_tank} has taken over Tank {args.leave_tank}"]
                    wants += [f"WING{args.leave_tank} left the battle - AI took over Tank {args.leave_tank}"]
                if args.drop_tank and args.damage:
                    # The frozen tank was burning. The AI must take it over with its wear.
                    wants += ["From its owner: id=02"] if tank == 1 else []
                elif args.damage:
                    wants += {1: ["From its owner: id=02", "burning", "fire out", "Hit from another PC: id=01"],
                              2: ["From its owner: id=01", "abandoned", "Tank 2 starts with wear"]}.get(tank, ["From its owner: id=02"])
                    if tank == args.players:
                        wants.append(f"Hit from another PC: id=0{tank}")
                    if tank == 1:
                        wants.append(f"Confirmed Tank {args.players} status=3")
                if args.drop_tank and args.damage and tank == 1 and "/   0 with suppression repairs" in lines:
                    print("The burnt tank's wear was not saved")
                    passed = False
                if args.orders:
                    # Tank 2 fired everything. The rounds it loads must show on both PCs.
                    wants += {1: ["3 of 4 tanks (123), 3 slot(s) mapped", "2 of 4 tanks (12), 2 slot(s) mapped",
                                  "[LOADOUT] 3 tank(s): 12 sabot, 20 HEAT", "[RESUPPLY] Called", "[RESUPPLY] Truck arrived",
                                  "rush=1, ordered=1"],
                              2: ["Tank 2 knows tank 2 with 12 20 6 2", "Tank 2 calls the ammo truck",
                                  "[RESUPPLY] From the host"]}[tank]
                    counts = set(re.findall(r"sees Tank 2 with ([1-9]\d*) rounds", lines))
                    reloads = counts if tank == 1 else reloads & counts
                    if not reloads:
                        print(f"{role} never saw Tank 2 reload from the truck, or the PCs disagree")
                        passed = False
                    if tank == 1:
                        paid = sum(int(n) for n in re.findall(r"Bought (\d+) extra", lines))
                        truck = 3 * lines.count("[RESUPPLY] Called")
                        spent = sum(int(n) for n in re.findall(r"Paid (\d+) CP for the battle", lines))
                        if not paid or spent != 2 * paid + truck:
                            print(f"Spent {spent} CP on {paid} extra point(s) and the truck")
                            passed = False
                if args.support:
                    wants += {1: ["Bought support", "ordered=1", "[GUNS]", "NATO mission 1", " CP for the battle, "],
                              2: ["Tank 2 calls"]}.get(tank, [])
                    shells = lines.count("First shell from another PC")
                    # The host flies every shell. One from a wingman means the call was carried out twice.
                    if shells != (0 if tank == 1 else 2):
                        print(f"{role} saw another PC's shells in {shells} battle(s)")
                        passed = False
                    if tank != 1:
                        wants += ["[FIELD] First shell from another PC", "[FIELD] Radio from the host", "knows battery", ", state 2"]
                for want in wants:
                    if want not in lines:
                        print(f"{role} log lacks: {want}")
                        passed = False
                if tank != 1:
                    passed &= "[TACTICS] Local" not in lines
                    passed &= not any((folder / name).exists() for name in (
                        "m1tp2_dynamic_campaign.bin", "m1tp2_theater_state.bin", "m1tp2_repairs.bin"))
                    passed &= (folder / "pltrcd.dat").read_bytes() == bytes(8 * 0x508)
            else:
                passed = False
            if not args.keep and folder.exists():
                shutil.rmtree(folder)
    if args.range:
        # Every PC has the same targets and the same hit feed. A last line may still be on its way at the end.
        print("Range as each PC saw it:", *feeds.items(), sep="\n  ")
        first = feeds.get("host")
        for role, seen in feeds.items():
            if not first or not seen or abs(seen[0] - first[0]) > 3 or seen[2:] != first[2:] or not (seen[2] or args.gun):
                print(f"{role} differs from the host, or nothing was destroyed")
                passed = False
    print("LAN campaign smoke test", "PASS" if passed else "FAIL")
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())

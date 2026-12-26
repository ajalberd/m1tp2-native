"""Run the Windows game in a private working directory and report range telemetry."""
import argparse
import csv
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
ENEMIES = ("btr90", "shilka", "bmp2", "bmp3", "t72", "t80", "t90", "2s6", "btr80", "bmp1", "target", "brdm2", "brdm3", "shilka-static", "bunker-mg", "bunker-at", "infantry",
           "sa3", "p15", "zpu23", "sa13", "sa15", "t72m1", "mtlb", "srbm", "smerch", "bm24", "2s19", "sm240", "zil", "fueler",
           "mi24", "mi28", "ka36", "mi8", "su25")
FRIENDLY = ("ah64a", "ah64d", "a10", "uav", "oh58d", "rah66", "ah1w", "av8b")
UNITS = ENEMIES + FRIENDLY  # indices match proving_grounds.h
AIRCRAFT = UNITS[ENEMIES.index("mi24"):]
STATIC = ("sa3", "p15", "zpu23")
BUNKERS = ("bunker-mg", "bunker-at")
COVERS = ("none", "net", "trench", "revetment", "revetment-net")
SITES = ("iraq", "poland", "ntc")
SKIES = ("midday", "overcast", "dawn", "dusk", "twilight", "night", "sandstorm")


def summarize(path, observer=None):
    with path.open(encoding="cp1252", newline="") as stream:
        rows = list(csv.DictReader(stream))
    if not rows or rows[-1]["event"] != "end" or not any(r["event"] == "state" for r in rows):
        raise RuntimeError("Incomplete simulation")
    result = dict(log=str(path), setup=rows[0]["setup"], seconds=int(rows[-1]["tick"])/100)
    if any(None in row or None in row.values() for row in rows):
        raise RuntimeError("Invalid telemetry columns")
    if observer:
        if not any(r["event"]=="state" and r["side"]=="blue" and r["id"]==observer for r in rows):
            raise RuntimeError("Observer missing from telemetry")
        if any(r["event"] in ("shot","hit") and observer in (r["target_id"],r["id"]) for r in rows):
            raise RuntimeError("Observer participated in the exercise")
        result["observer"] = observer
        rows = [r for r in rows if observer not in (r["id"],r["target_id"])]
    result["enhanced_damage"] = any(r.get("enhanced_damage") == "1" for r in rows if r["event"]=="state")
    result["fire_events"] = [(r["event"],r["id"],int(r["tick"])/100) for r in rows
                             if r["event"] in ("fire","test fire","extinguished","abandoned","cookoff","burnout")]
    events = [r for r in rows if r["event"].startswith("bunker_")]
    if events:
        result["bunker_events"] = [(r["event"], int(r["tick"])/100, r["weapon"]) for r in events]
    for side in ("blue", "red"):
        shots = [r for r in rows if r["side"] == side and r["event"] == "shot"]
        hits = [r for r in rows if r["side"] == side and r["event"] == "hit"]
        if side == "blue":
            hits += [r for r in events if r["event"] != "bunker_ready"]
            hits.sort(key=lambda r: int(r["tick"]))
        struck = {r["projectile"] for r in hits}
        states = [r for r in rows if r["side"] == side and r["event"] == "state"]
        selected = next((r for r in states if r["target_side"] in ("blue", "red")
                         and r["target_side"] != side), None)
        kills = [r for r in hits if r["event"] == "bunker_destroyed" or (r["killed"] == "1" and r["predicted"] == "0")]
        delayed = [r for r in rows if r["event"] in ("abandoned","burnout","cookoff")
                   and r["projectile"] in struck and r["projectile"] != "0"]
        kills = sorted(kills + delayed, key=lambda r: int(r["tick"]))
        result[side] = dict(shots=len(shots), impacts=len(hits), delayed_losses=len(delayed),
                            first_enemy_selected_sample_s=int(selected["tick"])/100 if selected else None,
                            unmatched=sum(r["projectile"] not in struck for r in shots),
                            first_shot_s=int(shots[0]["tick"])/100 if shots else None,
                            first_hit_s=int(hits[0]["tick"])/100 if hits else None,
                            kills=len(kills), first_kill_s=int(kills[0]["tick"])/100 if kills else None,
                            predicted_lethal=sum(r["killed"] == r["predicted"] == "1" for r in hits))
    return result


def bail_report(log, native):
    """What the wrecks do after their crews have left, and how soon the crews climbed out."""
    with log.open(encoding="cp1252", newline="") as stream:
        rows = list(csv.DictReader(stream))
    out = {}
    text = native.read_text(encoding="cp1252", errors="replace")
    ticks = {i: int(t) for t, i in re.findall(r"\[DAMAGE\] tick=(\d+) id=(\d+) unit=\d+ abandoned", text)}
    exits = {i: int(t) for t, i in re.findall(r"\[BAILOUT\] tick=(\d+) id=(\d+)", text)}
    alive = {i: int(n) for i, n in re.findall(r"id=(\d+) crew out, survivors before=\d+ after=(\d+)", text)}
    for left in (r for r in rows if r["event"] == "abandoned"):
        mine = [r for r in rows if r["id"] == left["id"]]
        after = [r for r in mine if int(r["tick"]) > int(left["tick"])]
        last = next((r for r in reversed(after) if r["event"] == "state"), left)
        out[left["id"]] = dict(shots_before=sum(r["event"] == "shot" for r in mine if r not in after),
                               shots_after=sum(r["event"] == "shot" for r in after),
                               rolled_m=round(((float(last["x_m"])-float(left["x_m"]))**2 +
                                               (float(last["z_m"])-float(left["z_m"]))**2)**.5, 1),
                               survivors=alive.get(left["id"], 0),
                               crew_out_s=(exits[left["id"]]-ticks[left["id"]])/100 if left["id"] in exits else None)
    return out


def run(game, setup, seconds, output, binaries, snapshot=False, seed=None, damage=None, fire_test=False, interior=False, crew=None, hold_blue=False, drive_test=False, ally=None, campaign_ai=False, battle=None, sight=False, sabot=False, facing=None, bail_test=False, thermal=False):
    output = output.resolve()
    assets = ("Art", "BATTLES", "Campaign", "Cockpits", "Game", "World", "mods", "SOUND", "Napalm", "foliage")
    if any((game / name).resolve() in (output, *output.parents) for name in assets):
        raise ValueError("Output must be outside the asset directories")
    output.mkdir(parents=True, exist_ok=True)
    scratch = Path(tempfile.mkdtemp(prefix="worker-", dir=output))
    try:
        for name in assets:
            if (game / name).is_dir():
                shutil.copytree(game / name, scratch / name)
        for name in ("game.cfg", "pltrcd.dat", "MAGSND.DLL", "MPSSNDR.DLL", "SMACKW32.DLL",
                     "9xheap.dll", "Glide.dll", "Glide2x.dll", "Glide3x.dll", "m1tp2_recomp.ini"):
            if (game / name).is_file():
                shutil.copyfile(game / name, scratch / name)
        exe = scratch / "M1TP2_bin.exe"
        shutil.copyfile(game / ("M1TP2_bin.exe" if (game / exe.name).exists() else "M1TP2.exe"), exe)
        for name in ("ddraw.dll", "SDL3.dll", "m1tp2_recomp.dll"):
            shutil.copyfile(binaries / name, scratch / name)
        if battle:
            shutil.copyfile(battle, scratch / ".range-battle")
        (scratch / ".range-worker").touch()
        env = dict(os.environ, M1TP2_RANGE=setup, M1TP2_RANGE_AUTO_SECONDS=str(seconds),
                   SDL_AUDIO_DRIVER="dummy")
        env.pop("M1TP2_RANGE_CAMPAIGN_AI", None)
        if campaign_ai:
            env["M1TP2_RANGE_CAMPAIGN_AI"] = "1"
        env.pop("M1TP2_RANGE_ALLY", None)
        if ally is not None:
            env["M1TP2_RANGE_ALLY"] = str(ally)
        env.pop("M1TP2_RANGE_DRIVE", None)
        if drive_test:
            env["M1TP2_RANGE_DRIVE"] = "1"
        env.pop("M1TP2_RANGE_HOLD_BLUE", None)
        if hold_blue:
            env["M1TP2_RANGE_HOLD_BLUE"] = "1"
        env.pop("M1TP2_RANGE_CREW", None)
        if crew is not None:
            env["M1TP2_RANGE_CREW"] = str(crew)
        env.pop("M1TP2_RANGE_SEED", None)
        env.pop("M1TP2_RANGE_FIRES", None)
        env.pop("M1TP2_RANGE_BAIL", None)
        if bail_test:
            env["M1TP2_RANGE_BAIL"] = "1"
        env.pop("M1TP2_RANGE_INTERIOR", None)
        env.pop("M1TP2_RANGE_SABOT", None)
        if sabot:
            env["M1TP2_RANGE_SABOT"] = "1"
        env.pop("M1TP2_RANGE_BUNKER_YAW", None)
        if facing:
            env["M1TP2_RANGE_BUNKER_YAW"] = facing
        env.pop("M1TP2_RANGE_SIGHT", None)
        if sight:
            env["M1TP2_RANGE_SIGHT"] = str(sight)
        if thermal:
            env["M1TP2_RANGE_THERMAL"] = "1"
        if interior:
            env["M1TP2_RANGE_INTERIOR"] = "1"
        if fire_test:
            env["M1TP2_RANGE_FIRES"] = "1"
        if damage:
            env["M1TP2_DEV"] = "1"  # reads settings that are fixed for players
            with (scratch / "m1tp2_recomp.ini").open("a") as f:
                f.write(f"\nEnhancedDamage = {int(damage=='enhanced')}\n")
        if seed is not None:
            env["M1TP2_RANGE_SEED"] = str(seed)
        if snapshot:
            env["M1TP2_RANGE_SNAPSHOT"] = str(snapshot)
        info = subprocess.STARTUPINFO()
        info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        info.wShowWindow = subprocess.SW_HIDE
        process = subprocess.run([str(exe)], cwd=scratch, env=env, startupinfo=info,
                                 timeout=seconds * 2 + 35)
        # Clean stock exits can return a nonzero value. Require both teardown
        # records and a complete range session instead of relying on exit code.
        native = scratch / "m1tp2_recomp.log"
        if not native.exists() or b"=== M1TP2 Native Recomp Shutdown ===" not in native.read_bytes():
            raise RuntimeError(f"Game did not shut down cleanly ({process.returncode})")
        log, = (scratch / "RangeLogs").glob("*.csv")
        observer = None
        if ally is not None:
            lines = native.read_text(encoding="cp1252", errors="replace").splitlines()
            observer = next((line.split()[-1] for line in lines if line.startswith("[RANGE] Observer ")), None)
            if not observer:
                # Compatibility with the first requisition trials, before explicit observer logging.
                with log.open(encoding="cp1252", newline="") as stream:
                    observer = next(r["id"] for r in csv.DictReader(stream)
                                    if r["event"]=="state" and r["side"]=="blue")
        report = summarize(log, observer)
        if report["setup"] != setup or report["seconds"] < seconds:
            raise RuntimeError(f"Exercise ended early or used the wrong setup: {report}")
        if battle:
            if "[RANGE] Loaded battle fixture" not in native.read_text(encoding="cp1252",errors="replace"):
                raise RuntimeError("Battle fixture missing")
            report["battle"] = str(battle)
            report.pop("setup")  # nominal range parameters do not describe a custom mission
            shutil.copyfile(battle, output / log.with_suffix(".txt").name)
        if campaign_ai:
            if "[TACTICS] Local platoon maneuvers enabled" not in native.read_text(encoding="cp1252",errors="replace"):
                raise RuntimeError("Missing campaign AI")
            report["campaign_ai"] = True
        if seed is not None:
            if f"[RANGE] Seed {seed}" not in native.read_text(encoding="cp1252", errors="replace").splitlines():
                raise RuntimeError("Requested seed was not applied. Rebuild the game DLL.")
            report["seed"] = seed
        if ally is not None:
            if f"[RANGE] Requisition platoon {ally}" not in native.read_text(encoding="cp1252",errors="replace").splitlines():
                raise RuntimeError("Missing test platoon")
            report["ally"] = ally
        if drive_test:
            with log.open(encoding="cp1252", newline="") as stream:
                rows = list(csv.DictReader(stream))
            for event in ("key", "drive"):
                if [int(r["drive_scan"]) for r in rows if r["event"] == event] != [48,31,80,31]:
                    raise RuntimeError(f"Unexpected {event} sequence")
            states = [r for r in rows if r["event"]=="state" and r["side"]=="blue"]
            samples = [next(r for r in states if int(r["tick"])>=t) for t in (600,1300,1700,2300)]
            speeds = [float(r["speed_mps"]) for r in samples]
            if ([int(r["drive_mode"]) for r in samples] != [3,0,4,0] or
                    not (speeds[0]>0 and speeds[1]==0 and speeds[2]<0 and speeds[3]==0)):
                raise RuntimeError(f"Unexpected drive response {speeds}")
            report["drive_speeds_mps"] = speeds
        if crew is not None:
            if f"commander={crew} gunner={crew} driver={crew} loader={crew}" not in native.read_text(encoding="cp1252", errors="replace"):
                raise RuntimeError("Requested crew was not applied")
            report["crew"] = crew
        if fire_test and setup.endswith(",0,0,0,0"):
            trace = native.read_text(encoding="cp1252", errors="replace")
            if "[DAMAGE] turret throw" not in trace or "survivors before=4 after=4" not in trace:
                raise RuntimeError("Missing turret throw or crew survival")
        if bail_test:
            report["bail"] = bail_report(log, native)
        dest = output / log.name
        shutil.copyfile(log, dest)
        shutil.copyfile(scratch / "m1tp2_recomp.log", dest.with_suffix(".log"))
        report["log"] = str(dest)
        if snapshot:
            frame = scratch / "Game" / "range-shot.bmp"
            shutil.copyfile(frame, dest.with_suffix(".bmp"))
            report["snapshot"] = str(dest.with_suffix(".bmp"))
    except BaseException:
        print(f"Worker files retained at {scratch}", file=sys.stderr)
        raise
    if scratch.resolve().parent == output.resolve() and scratch.name.startswith("worker-"):
        shutil.rmtree(scratch)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, default=Path(r"D:\GOG Games\M1 Tank Platoon II"))
    parser.add_argument("--output", type=Path, default=ROOT / "build" / "range-runs")
    parser.add_argument("--binaries", type=Path, default=ROOT / "build")
    parser.add_argument("--enemy", choices=(*ENEMIES, "brdm"), default="btr90")
    parser.add_argument("--site", choices=SITES, default="iraq")
    parser.add_argument("--sky", choices=SKIES, default="midday")
    parser.add_argument("--distance", type=int, default=1200, help="100 to 6000 metres in 100 m increments")
    parser.add_argument("--bearing", type=int, default=0)
    parser.add_argument("--count", type=int, choices=range(1,6), default=1, help="up to 4 including bunkers, or 5 SA-3 launchers")
    parser.add_argument("--group", action="append", default=[], metavar="ENEMY:COUNT:METRES:BEARING[:move|:drill|:attack|:defend|:COVER|@RIGHT,AHEAD...]", help="add another enemy group or a friendly flight (%s), up to seven times" % ", ".join(FRIENDLY))
    parser.add_argument("--seconds", type=int, default=60)
    parser.add_argument("--seed", type=int, help="initial game RNG state at planner start, incremented per repeat")
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--live", action="store_true", help="allow real damage and finite ammunition")
    parser.add_argument("--damage", choices=("stock","enhanced"), help="override damage in the worker only")
    parser.add_argument("--battle", type=Path, help="use a trusted battle.txt fixture in place of the generated exercise")
    parser.add_argument("--campaign-ai", action="store_true", help="campaign contact reactions on unsplit platoons")
    parser.add_argument("--ally", type=int, choices=(*range(1,17),31,32,33,34,80,81), help="test campaign attachment by platoon ID, with observer behind it")
    parser.add_argument("--crew", type=int, choices=range(4), help="test an Abrams crew from Poor (0) to Excellent (3) in the worker only")
    parser.add_argument("--fire-test", action="store_true", help="controlled fires on four T-72s and the player, with both sides holding fire")
    parser.add_argument("--bail-test", action="store_true", help="enemy crews bail out at 15 s while they fire at a protected player, whose tank then burns")
    parser.add_argument("--bunker-sabot", action="store_true", help="fire one sabot shot in the bunker recovery drill")
    parser.add_argument("--cover", choices=COVERS, default="none", help="build cover around the enemy")
    parser.add_argument("--bunker-facing", metavar="DEG[:DEG]", help="turn the slit away from the player, optionally to a second angle at 15 s")
    view = parser.add_mutually_exclusive_group()
    view.add_argument("--interior", action="store_true", help="request the gunner pit instead of exterior")
    view.add_argument("--sight", nargs="?", type=int, const=1, choices=(1, 10), help="request the gunner primary sight, at 3x or with 10 at 10x")
    parser.add_argument("--thermal", action="store_true", help="with --sight: thermal picture, gun laid on the nearest target, no labels")
    parser.add_argument("--snapshot", type=int, nargs="?", const=3, metavar="SECONDS", help="save a BMP, at three seconds by default")
    parser.add_argument("--drive-test", action="store_true", help="send speed, stop, reverse and stop with overlapping ammo keys")
    parser.add_argument("--hold-blue", action="store_true", help="keep the Abrams AI gunner on hold fire")
    parser.add_argument("--attack", action="store_true", help="the main target attacks with campaign orders and tactics")
    parser.add_argument("--defend", action="store_true", help="the main target defends with campaign orders and tactics")
    parser.add_argument("--maneuver", action="store_true", help="independent support and moving tanks or relocating BTR-90s")
    parser.add_argument("--hold-red", action="store_true")
    args = parser.parse_args()
    if not 5 <= args.seconds <= 300 or args.repeat < 1:
        parser.error("Use 5-300 seconds and a positive repeat count")
    if args.distance not in range(100,6001,100) or args.bearing not in range(360):
        parser.error("Invalid distance or bearing")
    if args.sky == "sandstorm" and args.site != "iraq":
        parser.error("Sandstorms require Iraq")
    if args.bunker_sabot and (args.enemy not in BUNKERS or args.fire_test or args.ally or args.battle or args.drive_test or args.hold_blue):
        parser.error("--bunker-sabot requires a single bunker exercise")
    if args.bunker_sabot and args.count != 1:
        parser.error("--bunker-sabot requires --count 1")
    def can_cover(enemy, cover):
        return cover == "none" or not (enemy == "shilka" or enemy in AIRCRAFT or
                                       enemy in (*BUNKERS, "infantry") and cover.startswith("revetment"))
    if not args.fire_test and not can_cover(args.enemy, args.cover):
        parser.error(f"{args.enemy} cannot use {args.cover} cover")
    if args.bunker_facing and (args.enemy not in BUNKERS or not re.fullmatch(r"-?\d{1,3}(:-?\d{1,3})?", args.bunker_facing)):
        parser.error("--bunker-facing takes degrees and a bunker target")
    if args.battle and (args.ally or args.maneuver or args.drive_test or args.fire_test or args.crew is not None):
        parser.error("Use --battle without scripted tests, formations or --crew")
    if args.campaign_ai and args.maneuver:
        parser.error("Choose --campaign-ai or --maneuver")
    if args.ally and (args.fire_test or args.drive_test or args.crew is not None or args.hold_blue):
        parser.error("Use --ally without scripted tests, --crew or --hold-blue")
    if args.drive_test:
        if args.fire_test:
            parser.error("Use one scripted test at a time")
        args.hold_blue = args.hold_red = True
        args.seconds = max(24, args.seconds)
    if args.fire_test:
        args.enemy, args.count, args.hold_red, args.damage = "t72", 4, True, "enhanced"
        args.seconds = max(10, args.seconds)
    def limit(enemy):
        return 1 if enemy == "infantry" else 5 if enemy == "sa3" else 4
    if args.count > limit(args.enemy):
        parser.error(f"--count is limited to {limit(args.enemy)} for {args.enemy}")
    groups = ""
    for text in args.group:
        match = re.fullmatch(r"([\w-]+):(\d):(\d+):(\d+)(?::(move|drill|attack|defend|" + "|".join(COVERS[1:]) + "))?((?:@-?\d+,-?\d+){0,4})", text)
        enemy, count, metres, bearing = (match[1], *map(int, match.group(2, 3, 4))) if match else ("", 0, 0, 0)
        if (enemy not in UNITS or not 1 <= count <= limit(enemy) or metres not in range(100,6001,100)
                or bearing not in range(360) or (match[5] == "move" and enemy in STATIC + BUNKERS + AIRCRAFT)
                or match[5] in COVERS and not can_cover(enemy, match[5])):
            parser.error(f"Invalid --group {text}")
        groups += f";{UNITS.index(enemy)},{count},{metres//100},{bearing},{5 if match[6] else {'move': 1, 'drill': 2, 'attack': 3, 'defend': 4}.get(match[5], 0)}"
        if match[5] in COVERS:
            groups += f",{COVERS.index(match[5])}"
        groups += match[6]
    if len(args.group) > 7 or groups and (args.fire_test or args.battle or args.drive_test):
        parser.error("Use at most seven --group options, without scripted tests or --battle")
    protected = int(not args.live)
    setup = ",".join(map(str, (ENEMIES.index("brdm2" if args.enemy == "brdm" else args.enemy), args.count, SITES.index(args.site),
                              SKIES.index(args.sky), args.distance//100, args.bearing,
                              protected, protected, protected, int(not args.hold_red))))
    if args.bail_test:
        fields = setup.split(",")
        fields[6:10] = "1", "0", "1", "1"
        setup = ",".join(fields)
    maneuver = 3 if args.attack else 4 if args.defend else int(args.maneuver and not args.fire_test)
    if args.cover != "none":
        setup += f",{maneuver},{COVERS.index(args.cover)}"
    elif maneuver:
        setup += f",{maneuver}"
    setup += groups
    if args.seed is not None and not 0 <= args.seed <= 0xffffffff:
        parser.error("Seed must be a 32-bit unsigned integer")
    for i in range(args.repeat):
        seed = None if args.seed is None else (args.seed + i) & 0xffffffff
        report = run(args.game, setup, args.seconds, args.output, args.binaries, args.snapshot, seed, args.damage, args.fire_test, args.interior, args.crew, args.hold_blue, args.drive_test, args.ally, args.campaign_ai, args.battle, args.sight, args.bunker_sabot, args.bunker_facing, args.bail_test, args.thermal)
        if args.damage and report["enhanced_damage"] != (args.damage=="enhanced"):
            raise RuntimeError("Damage model override failed")
        if args.fire_test:
            expected = ["test fire"]*5 + ["extinguished"]*2 + ["abandoned","burnout","cookoff"] if args.live else []
            assert sorted(e[0] for e in report["fire_events"]) == sorted(expected), report
        print(json.dumps(report), flush=True)
        if args.bail_test:
            wrecks = report["bail"].values()
            assert wrecks and any(w["shots_before"] for w in wrecks), "The enemy never fired"
            for w in wrecks:
                # The game keeps a loader even for three-man crews. If only he is left, nobody climbs out.
                out = w["crew_out_s"] is not None or w["survivors"] < 2
                assert not w["shots_after"] and w["rolled_m"] < 60 and out, report["bail"]
            assert any(e[0] == "extinguished" for e in report["fire_events"]), "The player's fire was not put out"


if __name__ == "__main__":
    main()

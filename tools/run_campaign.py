"""Drive a campaign in a private copy of the game with a scripted autopilot.

The installed game and its saves are never written: everything runs in a
scratch folder under --output, and the native log is kept next to it.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def run(game, output, binaries, script, deploy="", casualty="", wear="", kill_red="", pick_front="", seconds=20, timeout=600, keep=False, capture_board=False, overlay=None, lose="", rest=""):
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    scratch = Path(tempfile.mkdtemp(prefix="campaign-", dir=output))
    assets = ("Art", "BATTLES", "Campaign", "Cockpits", "Game", "World", "mods", "SOUND", "Napalm", "foliage")
    for name in assets:
        if (game / name).is_dir():
            shutil.copytree(game / name, scratch / name)
    for name in ("game.cfg", "pltrcd.dat", "MAGSND.DLL", "MPSSNDR.DLL", "SMACKW32.DLL",
                 "9xheap.dll", "Glide.dll", "Glide2x.dll", "Glide3x.dll", "m1tp2_recomp.ini"):
        if (game / name).is_file():
            shutil.copyfile(game / name, scratch / name)
    if overlay:
        shutil.copytree(overlay, scratch, dirs_exist_ok=True)
    exe = scratch / "M1TP2_bin.exe"
    shutil.copyfile(game / ("M1TP2_bin.exe" if (game / exe.name).exists() else "M1TP2.exe"), exe)
    for name in ("ddraw.dll", "SDL3.dll", "m1tp2_recomp.dll"):
        shutil.copyfile(binaries / name, scratch / name)
    (scratch / ".campaign-worker").touch()
    env = dict(os.environ, M1TP2_CAMPAIGN_SCRIPT=script, M1TP2_CAMPAIGN_DEPLOY=deploy,
               M1TP2_CAMPAIGN_CASUALTY=casualty, M1TP2_CAMPAIGN_WEAR=wear, M1TP2_CAMPAIGN_LOSE=lose, M1TP2_CAMPAIGN_REST=rest,
               M1TP2_CAMPAIGN_KILL_RED=kill_red,
               M1TP2_CAMPAIGN_PICK_FRONT=pick_front,
               M1TP2_CAMPAIGN_SECONDS=str(seconds), SDL_AUDIO_DRIVER="dummy")
    env["M1TP2_CAPTURE_BOARD"] = "1" if capture_board else "0"
    for name in [k for k in env if k.startswith("M1TP2_RANGE") or k == "M1TP2_DEPLOY"]:
        env.pop(name)
    info = subprocess.STARTUPINFO()
    info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    info.wShowWindow = subprocess.SW_HIDE
    try:
        code = subprocess.run([str(exe)], cwd=scratch, env=env, startupinfo=info, timeout=timeout).returncode
    except subprocess.TimeoutExpired:
        code = "timeout"
    log = scratch / "m1tp2_recomp.log"
    dest = output / (scratch.name + ".log")
    if log.exists():
        shutil.copyfile(log, dest)
    if capture_board:
        for shot in sorted(scratch.glob("board-?.bmp")):
            dest_shot = output / (scratch.name + "-" + shot.name)
            shutil.copyfile(shot, dest_shot)
            print(dest_shot)
    if not keep:
        shutil.rmtree(scratch, ignore_errors=True)
    return code, dest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, default=Path(r"D:\GOG Games\M1 Tank Platoon II"))
    parser.add_argument("--output", type=Path, default=ROOT / "build" / "campaign-runs")
    parser.add_argument("--binaries", type=Path, default=ROOT / "build")
    parser.add_argument("--script", required=True, help="site:value,... answers for each dialog, in order")
    parser.add_argument("--deploy", default="", help="crews per battle, e.g. 124,124")
    parser.add_argument("--casualty", default="", help="tanks whose gunner dies, per battle, e.g. 4,-")
    parser.add_argument("--wear", default="", help="tanks damaged at battle end, per battle, e.g. 1,-")
    parser.add_argument("--lose", default="", help="tanks destroyed at battle end, per battle, e.g. 2,-")
    parser.add_argument("--rest", default="", help="hours rested before each battle, e.g. 0,24")
    parser.add_argument("--kill-red", default="", help="OPFOR vehicles destroyed per battle, e.g. 4,0")
    parser.add_argument("--pick-front", default="", help="Dynamic mode corridor (0..3) selected per battle, e.g. 3,1")
    parser.add_argument("--seconds", type=int, default=20)
    parser.add_argument("--timeout", type=int, default=600)
    parser.add_argument("--keep", action="store_true", help="keep the scratch game copy")
    parser.add_argument("--overlay", type=Path, help="folder copied over the scratch game, to try uninstalled map files")
    parser.add_argument("--capture-board", action="store_true", help="save all command screen styles before entering battle")
    args = parser.parse_args()
    code, log = run(args.game, args.output, args.binaries, args.script, args.deploy, args.casualty,
                    args.wear, args.kill_red, args.pick_front, args.seconds, args.timeout, args.keep, args.capture_board, args.overlay, args.lose, args.rest)
    print(f"exit {code}")
    if log.exists():
        for line in log.read_text(encoding="cp1252", errors="replace").splitlines():
            if line.startswith(("[AUTOPILOT]", "[DEPLOY]", "[DYNAMIC]", "[DAMAGE] Crew", "[DAMAGE] Platoon", "[DAMAGE] ",
                                "[CREW]", "[DIRECTOR] PostBattle", "[DIRECTOR] Dynamic",
                                "[CAMPAIGN] Relocated", "[CAMPAIGN] Synced")) and not line.startswith("[DAMAGE] tick="):
                print(line)


if __name__ == "__main__":
    main()

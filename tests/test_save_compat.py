"""Campaign files written by each release must open in the current version and carry on.

Builds a writer from every release's own headers (from git tags), then opens the files here.

    python tests/test_save_compat.py
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import io
import subprocess
import sys
import tarfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from run_net_lan_test import ROOT, find_zig  # noqa: E402
import os

RELEASES = {"v2.0.0-rc.2": 2, "v2.0.0-rc.3": 3, "v2.0.0-rc.4": 4, "v2.0.0-rc.5": 5, "v2.0.0-rc.6": 6, "v2.0.0": 6, "v2.0.2": 6, "v2.0.3-rc.1": 6, "v2.1.0": 6, "v2.1.1": 6, "v2.1.2": 6}
OUT = Path(ROOT) / "build" / "save-compat"


def build(zig, include, release, exe):
    env = os.environ.copy()
    env.setdefault("ZIG_GLOBAL_CACHE_DIR", str(Path(ROOT) / "build" / "zig-global-cache"))
    env.setdefault("ZIG_LOCAL_CACHE_DIR", str(Path(ROOT) / "build" / "zig-local-cache"))
    subprocess.check_call([zig, "c++", "-target", "x86-windows-gnu", "-O1", "-UNDEBUG", "-std=c++20", f"-DRELEASE={release}",
                           f"-I{include}", str(Path(ROOT) / "tests" / "save_compat.cpp"), "-o", str(exe)], env=env)


def write_old(zig, tag, release):
    folder = OUT / tag
    folder.mkdir(parents=True, exist_ok=True)
    tar = subprocess.check_output(["git", "-C", ROOT, "archive", tag, "src"])
    with tarfile.open(fileobj=io.BytesIO(tar)) as t:
        t.extractall(folder, filter="data")
    build(zig, folder / "src", release, folder / "writer.exe")
    print(tag, subprocess.check_output([str(folder / "writer.exe"), str(folder)], text=True).strip())
    return str(folder)


def main():
    zig = find_zig(None)
    with ThreadPoolExecutor() as pool:
        old = [pool.submit(write_old, zig, *r) for r in RELEASES.items()]
        reader = pool.submit(build, zig, Path(ROOT) / "src", 0, OUT / "reader.exe")
        OUT.mkdir(parents=True, exist_ok=True)
        folders = [f.result() for f in old]
        reader.result()
    return subprocess.call([str(OUT / "reader.exe"), *folders])


if __name__ == "__main__":
    sys.exit(main())

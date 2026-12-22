"""Loopback end-to-end test of the native LAN transport (src/net_lan.cpp).

Builds tests/net_lan_harness.cpp, then runs one host and three clients (tanks 2-4) on 127.0.0.1,
plus a late joiner that must not see the session once it is locked for battle. A second host on
another port refuses a different build and drops a wingman that goes silent in battle.

    python tests/run_net_lan_test.py [--zig PATH]
"""
import argparse
import os
import shutil
import subprocess
import sys
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def find_zig(arg):
    for c in [arg, os.environ.get("ZIG_EXE"), shutil.which("zig"),
              os.path.join(ROOT, "third_party", "zig", "zig-x86_64-windows-0.14.1", "zig.exe"),
              r"C:\tools\zig\zig-x86_64-windows-0.14.1\zig.exe"]:
        if c and os.path.exists(c):
            return c
    sys.exit("zig not found")


def build(zig):
    out = os.path.join(ROOT, "build", "net_lan_harness.exe")
    cmd = [zig, "c++", "-target", "x86-windows-gnu", "-O1", "-std=c++20", "-DNETLAN_TEST",
           "-I" + os.path.join(ROOT, "src"), "-Wl,--image-base=0x30000000",
           os.path.join(ROOT, "tests", "net_lan_harness.cpp"), os.path.join(ROOT, "src", "net_lan.cpp"),
           "-lws2_32", "-liphlpapi", "-o", out]
    env = os.environ.copy()
    env.setdefault("ZIG_GLOBAL_CACHE_DIR", os.path.join(ROOT, "build", "zig-global-cache"))
    env.setdefault("ZIG_LOCAL_CACHE_DIR", os.path.join(ROOT, "build", "zig-local-cache"))
    subprocess.check_call(cmd, env=env)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--zig")
    args = ap.parse_args()
    exe = build(find_zig(args.zig))

    procs = []
    lines = []
    lock = threading.Lock()

    def start(argv, delay=0.0):
        time.sleep(delay)
        p = subprocess.Popen([exe] + argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        procs.append((argv, p))

        def pump():
            for line in p.stdout:
                with lock:
                    lines.append(line.rstrip())
                    print(line.rstrip(), flush=True)
        t = threading.Thread(target=pump, daemon=True)
        t.start()
        return t

    threads = [start(["host", "3"])]
    time.sleep(0.5)
    threads.append(start(["client", "BRAVO", "2", "1"]))     # leaves first
    threads.append(start(["client", "CHARLIE", "2", "0"]))
    threads.append(start(["client", "DELTA", "2", "0"]))

    threads.append(start(["host-silent"]))
    time.sleep(0.5)
    threads.append(start(["other-build", "GOLF"]))
    procs[-1][1].wait(timeout=60)
    threads.append(start(["silent", "FOXTROT"]))

    # Late joiner: wait until the host has locked the session (battle data sent).
    deadline = time.time() + 30
    while time.time() < deadline:
        with lock:
            if any("Session locked" in l for l in lines):
                break
        time.sleep(0.05)
    threads.append(start(["late", "ECHO"]))

    rc = 0
    for argv, p in procs:
        try:
            r = p.wait(timeout=120)
        except subprocess.TimeoutExpired:
            p.kill()
            r = -1
        if r != 0:
            rc = 1
            print(f"*** {' '.join(argv)} exited {r}")
    for t in threads:
        t.join(timeout=2)
    print("OVERALL:", "PASS" if rc == 0 else "FAIL")
    return rc


if __name__ == "__main__":
    sys.exit(main())

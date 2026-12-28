"""Rebuild only m1tp2_recomp.dll, one object per changed file and several at a time.

Needs one build.ps1 run before, here or in the checkout that M1TP2_SEED names. A second worktree sets M1TP2_SEED and
uses the libraries and generated files from there. M1TP2_JOBS limits the compilers running at once.
Sources come from build.ps1, so there is one list. Release builds still use build.ps1."""
import os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SEED = Path(os.environ.get("M1TP2_SEED") or ROOT)
B, SRC, TP = ROOT / "build", ROOT / "src", SEED / "third_party"
SDL, IM = TP / "SDL3-3.4.20/i686-w64-mingw32", TP / "imgui-1.91.8"
ZIG = os.environ.get("ZIG_EXE") or str(TP / "zig/zig-x86_64-windows-0.14.1/zig.exe")
OUT = B / "fast"
(B / "tmp").mkdir(parents=True, exist_ok=True); OUT.mkdir(exist_ok=True)
if SEED != ROOT:
    for pattern in ("*.inc", "build_info.h", "imgui*.o", "ddraw.dll", "SDL3.dll"):
        for f in (SEED / "build").glob(pattern):
            if not (B / f.name).exists():
                shutil.copy2(f, B / f.name)
# A folder with a Low integrity label cannot write to the user's temp and cache folders.
env = dict(os.environ, TMP=str(B / "tmp"), TEMP=str(B / "tmp"),
           ZIG_GLOBAL_CACHE_DIR=str(SEED / "build" / ".zig-global"), ZIG_LOCAL_CACHE_DIR=str(B / ".zig-local"))
text = (ROOT / "build.ps1").read_text(encoding="utf-8")
block = text[text.index("-shared `"):text.index('-o "$build\\m1tp2_recomp.dll"')]
sources = [SRC / n for n in re.findall(r'\$src\\(\w+\.cpp)', block)]
headers = max(p.stat().st_mtime for p in [*SRC.glob("*.h"), *B.glob("*.inc")])
flags = ["-target", "x86-windows-gnu", "-O2", "-std=c++20"]
inc = [f"-I{p}" for p in (SDL / "include", IM, IM / "backends", TP / "stb", SRC, B)]


def compile_one(source):
    obj = OUT / (source.stem + ".o")
    if obj.exists() and obj.stat().st_mtime > max(source.stat().st_mtime, headers):
        return obj, None
    r = subprocess.run([ZIG, "c++", *flags, "-c", *inc, str(source), "-o", str(obj)], env=env, capture_output=True, text=True)
    return obj, (r.stderr if r.returncode else None)


with ThreadPoolExecutor(int(os.environ.get("M1TP2_JOBS") or max(2, (os.cpu_count() or 4) // 2))) as pool:
    results = list(pool.map(compile_one, sources))
errors = [e for _, e in results if e]
if errors:
    sys.exit("\n".join(errors))
imgui = [str(B / f"{n}.o") for n in ("imgui", "imgui_draw", "imgui_tables", "imgui_widgets", "imgui_impl_sdl3", "imgui_impl_opengl3")]
r = subprocess.run([ZIG, "c++", *flags, "-shared", *(str(o) for o, _ in results), *imgui, str(SDL / "lib/libSDL3.dll.a"),
                    "-lopengl32", "-luser32", "-lkernel32", "-lshell32", "-lws2_32", "-liphlpapi", "-o", str(B / "m1tp2_recomp.dll")], env=env)
sys.exit(r.returncode)

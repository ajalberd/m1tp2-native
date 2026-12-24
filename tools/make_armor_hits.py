"""Builds assets/armor_hits: bullets striking tank armor, heard outside (out_*) and through the hull (in_*).

Sources, both CC0 from opengameart.org:
  100-cc0-metal-and-wood-sfx (rubberduck), metal-impact-sounds (BMacZero)
Usage: python tools/make_armor_hits.py <folder with the unpacked recordings> [report]
Each hit is a real metal impact split in seven bands. Every band is set to the level and decay below, which give
a thump near 250 Hz and a gritty crack past 8 kHz that is gone in about 50 ms.
"""
import subprocess, sys, wave
from pathlib import Path
import numpy as np
from scipy.signal import butter, sosfiltfilt

SR, COUNT = 48000, 12
EDGES = [120, 350, 800, 1600, 3000, 5500, 9000, 16000]
LEVEL = [-6.0, -9.0, -6.5, -5.0, -6.3, -8.9, -9.8]  # dB of each band's energy
DECAY = [.032, .021, .021, .022, .025, .025, .022]    # seconds to fall by 1/e
OUT = Path(__file__).resolve().parents[1] / "assets/armor_hits"
USE = ("metal_hit", "metal_slam", "metal_close", "metal_sheet", "metal_falling", "hammer", "tools_04", "thud", "clink", "bong", "bing")


def load(p):
    raw = subprocess.run(["ffmpeg", "-loglevel", "error", "-i", str(p), "-f", "f32le", "-ac", "1", "-ar", str(SR), "-"],
                         capture_output=True, check=True).stdout
    return np.frombuffer(raw, "<f4").astype(float)


def bands(x):
    return [sosfiltfilt(butter(3, (a, b), "bp", fs=SR, output="sos"), x) for a, b in zip(EDGES, EDGES[1:])]


def env(x, ms=2):
    n = int(ms * SR / 1000)
    return np.sqrt(np.convolve(x * x, np.ones(n) / n, "same") + 1e-14)


def impacts(x, name):
    """Clean single blows: a sharp rise with 0.12 s of recording after it."""
    e = env(x)[::48]
    for i in range(len(e) - 120):
        before = np.median(e[max(0, i - 25):max(1, i - 4)]) if i > 4 else 0
        if e[i] == e[max(0, i - 30):i + 60].max() and e[i] > .3 * e.max() and e[i] > 6 * before:
            s = max(0, i * 48 - 240)
            g = np.zeros(int(.22 * SR))
            part = x[s:s + len(g)]
            g[:len(part)] = part
            if (np.array([np.abs(bands(g)[k][5760:]).max() / np.abs(bands(g)[k]).max() for k in (3, 4)]) < .35).all():  # no second blow
                yield name, i, g / np.abs(g).max()


def shape(g, r):
    t = np.arange(len(g)) / SR
    out = np.zeros(len(g))
    start = env(g).argmax()
    for b, level, tau in zip(bands(g), LEVEL, DECAY):
        tau *= r.uniform(.8, 1.3)
        e = env(b, 6)
        want = np.exp(-np.maximum(0, t - start / SR) / tau)
        b = b * want / np.maximum(e, e.max() * .08)          # this band's own texture on the wanted decay
        out += b / np.sqrt((b * b).sum() + 1e-12) * 10 ** ((level + r.uniform(-2, 2)) / 20)
    out[:48] *= np.linspace(0, 1, 48)
    out[-960:] *= np.linspace(1, 0, 960)
    return out / np.abs(out).max()


def inside(x, r):
    """Armor passes the knock and stops the crack; the hull keeps the low end going a little longer."""
    y = sosfiltfilt(butter(1, 1000, "lp", fs=SR, output="sos"), x) + .05 * x
    low = sosfiltfilt(butter(2, (110, 420), "bp", fs=SR, output="sos"), x)
    for _ in range(5):  # uneven echoes inside the plates, no steady ring
        d = int(r.uniform(.006, .034) * SR)
        y[d:] += low[:-d] * r.uniform(.08, .25) * r.choice((-1, 1))
    y[-960:] *= np.linspace(1, 0, 960)
    return y / np.abs(y).max()


def save(name, x):
    with wave.open(str(OUT / name), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes((x * .9 * 32767).astype("<i2").tobytes())


def main():
    src = Path(sys.argv[1])
    found = []
    for p in sorted(src.rglob("*")):
        if p.suffix.lower() in (".wav", ".ogg") and p.name.startswith(USE):
            found += impacts(load(p), p.name)
    def score(g):  # gritty blows need the least correction, pure ringing the most
        s = np.abs(np.fft.rfft(g[2]))**2 + 1e-12
        s = s[70:2000]
        return np.exp(np.log(s).mean()) / s.mean()
    found.sort(key=score, reverse=True)
    picked, used = [], {}
    for g in found:
        if used.get(g[0], 0) < 2 and len(picked) < COUNT:
            used[g[0]] = used.get(g[0], 0) + 1
            picked.append(g)
    OUT.mkdir(parents=True, exist_ok=True)
    r = np.random.default_rng(7)
    for i, g in enumerate(picked, 1):
        x = shape(g[2], r)
        save(f"out_{i:02}.wav", x)
        save(f"in_{i:02}.wav", inside(x, r))
        print(f"{i:02} {g[0]} at {g[1]} ms, grit {score(g):.2f}")
    print(len(found), "blows found")


if __name__ == "__main__":
    main()

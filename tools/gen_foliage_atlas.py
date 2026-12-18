"""Regenerate the retro and natural foliage atlas with Python, Pillow and NumPy.
The PNG is checked in. Running this script is optional and not part of building the game.
"""

import math
import random as rnd
from math import cos, pi, sin
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

W, H = 2160, 960
CENTER = W // 2


def c(col, v):
    return tuple(max(0, min(255, int(k * v))) for k in col)


R = rnd.uniform


def new():
    global layer, d
    layer = Image.new("RGBA", (W, H))
    d = ImageDraw.Draw(layer)


def stem(x, y, x1, y1, r, r1, light=1):
    a = math.atan2(y1 - y, x1 - x)
    u, v = sin(a), -cos(a)
    b = (79, 67, 52) if species != 2 else (179, 175, 153)
    for l, j, br in [(-1, 1, 0.47), (-0.15, 1, 0.88), (0.64, 1, 1.34)]:
        d.polygon(
            [
                (x + u * r * l, y + v * r * l),
                (x1 + u * r1 * l, y1 + v * r1 * l),
                (x1 + u * r1 * j, y1 + v * r1 * j),
                (x + u * r * j, y + v * r * j),
            ],
            c(b, light * br),
        )
    if r > 4:
        for _ in range(int(r * 7)):
            t = R(0.02, 0.95)
            k = R(-1, 1)
            f = x + (x1 - x) * t + u * k * (r * (1 - t) + r1 * t)
            g = y + (y1 - y) * t + v * k * (r * (1 - t) + r1 * t)
            l = R(0.02, 0.18)
            d.line(
                (f, g, f + (x1 - x) * l + R(-1, 1), g + (y1 - y) * l),
                c(b, light * R(0.32, 1.54)),
                rnd.randint(1, 2),
            )


def leaf(x, y, rx, ry, col, v, angle=0):
    # Branchlets with different exposure, then coloured leaf sprays along their edges.
    m = int(max(8, rx * ry / 69))
    for k in range(m):
        a = R(0, 6.283)
        r = R(0.04, 1.17) ** 0.56
        u = cos(a) * r
        w = sin(a) * r
        f = x + rx * u
        g = y + ry * w + angle * rx * u
        j = R(0.12, 0.27)
        rw = max(2.8, rx * j)
        rh = max(2.6, ry * j * 1.3)
        val = v * max(0.28, 1 - 0.38 * w - 0.19 * u) * R(0.64, 1.2)
        if r < 0.86:
            d.ellipse(
                (f - rw * 0.84, g - rh * 0.78, f + rw * 0.84, g + rh * 0.78),
                c(col, val * 0.77),
            )
        for i in range(20):
            b = R(0, 6.283)
            o = R(0.18, 1.25)
            xx = f + rw * cos(b) * o
            yy = g + rh * sin(b) * o
            s = R(1.1, 4.7)
            l = val * R(0.62, 1.32) * (1 - 0.21 * sin(b))
            cc = c(col, l)
            d.polygon(
                (
                    xx - s,
                    yy,
                    xx + s * 0.7,
                    yy - s * 0.7,
                    xx + s,
                    yy + s * 0.3,
                    xx - s * 0.2,
                    yy + s * 0.9,
                ),
                cc,
            )


def oak(x, y, h, bush=False):
    pal = (87, 90, 57) if not bush else (96, 98, 58)
    if natural:
        pal = (74, 94, 48) if not bush else (95, 109, 52)
    if species == 2:
        pal = (106, 116, 70)
    if species == 6:
        pal = (125, 108, 67)
    L = []

    def branch(x, y, length, a, r, n):
        b = a + R(-0.34, 0.34)
        f = x + cos(b) * length * 0.5
        g = y + sin(b) * length * 0.5
        x1 = f + cos(a) * length * 0.5
        y1 = g + sin(a) * length * 0.5
        stem(x, y, f, g, r, r * 0.79)
        stem(f, g, x1, y1, r * 0.85, max(0.7, r * 0.61))
        if n:
            for side in [-1, 1]:
                ang = a + side * R(0.25, 0.94)
                ang = ang * 0.76 - pi / 2 * 0.24
                branch(x1, y1, length * R(0.56, 0.82), ang, r * R(0.46, 0.76), n - 1)
        else:
            w = h * (R(0.065, 0.113) if not bush else R(0.13, 0.225))

            L.append((x1, y1, w, w * R(0.57, 0.94)))

    if not bush:
        stem(x, y + 1, x - 5, y - h * 0.16, h * 0.035, h * 0.021)
        stem(x - 5, y - h * 0.16, x + 8, y - h * 0.40, h * 0.022, h * 0.017)
        stem(x + 8, y - h * 0.39, x - 4, y - h * 0.59, h * 0.018, h * 0.008)
        for sign in [-1, 1]:
            stem(x + sign * 6, y - 45, x + sign * R(38, 60), y, 10, 3)
        for i in range(12):
            j = i / 11
            ax = x - 4 + j * 12
            ay = y - h * (0.227 + j * 0.264)
            a = -pi / 2 + (-1 if i % 2 else 1) * R(0.55, 1.56) * (1 - j**1.7)
            branch(
                ax,
                ay,
                h * R(0.134, 0.193) * (1.09 if i % 4 else 0.86),
                a,
                h * R(0.01, 0.021),
                4,
            )
    else:
        for i in range(14):
            branch(
                x + R(-0.28, 0.28) * h,
                y,
                h * R(0.26, 0.43),
                -pi / 2 + R(-1.28, 1.28),
                h * 0.015,
                2,
            )
    for i, (px, py, r, s) in enumerate(L):
        if not bush and px > x + h * 0.17 and py > y - h * 0.34:
            continue
        v = (
            0.421
            + (0.25 if bush else 0.35) * (y - py) / h
            + (0.5 * i / len(L))
            - 0.42 * (px - x) / h
        )
        leaf(px, py, r, s, pal, v * R(0.67, 1.21))


def pine(x, y, h):
    stem(x, y, x + 6, y - h * 0.91, h * 0.017, 1.3)
    for i in range(42):
        t = i / 42
        z = y - h * (0.18 + 0.815 * t)
        for sign in [-1, 1]:
            u = x + 6 * t
            length = (1 - t) ** 0.78 * h * R(0.085, 0.226)
            dy = length * (0.46 - 0.62 * t + R(-0.26, 0.24))

            stem(u, z, u + length * sign, z + dy, 3.7 - 3 * t, 0.7)
            for k in range(3):
                d0 = 0.35 + 0.3 * k
                f = u + length * sign * d0
                g = z + dy * d0
                stem(f, g, f + sign * length * 0.16, g - 10, 1.3, 0.6)
                w = 0.44 * length * (1 - 0.24 * d0) + 5
                leaf(
                    f,
                    g - 5,
                    w,
                    w * 0.46 + 6,
                    (56, 77, 55),
                    (0.69 + 0.60 * t) * R(0.75, 1.27) * (0.8 if sign == 1 else 1.1),
                    sign * (0.54 - 0.69 * t),
                )


def palm(x, y, h):
    stem(x, y, x + 18, y - h * 0.54, 18, 11)
    y -= h * 0.54
    for i in range(17):
        side = 1 if i % 2 else -1
        w = R(74, 318) * side
        up = R(76, 220)
        end = R(-140, 160)
        px = x + 18
        py = y
        for k in range(1, 26):
            t = k / 25
            xx = x + 18 + w * t
            yy = y - up * 4 * t * (1 - t) + end * t
            stem(px, py, xx, yy, 4 * (1 - t), 3 * (1 - t))
            for sign in [-1, 1]:
                l = R(40, 95) * sin(t * pi) ** 0.65
                d.polygon(
                    [
                        (xx, yy),
                        (xx + side * 16, yy + 6),
                        (xx + side * l * 0.48, yy + sign * l * 0.43 + l * 0.48),
                    ],
                    c((77, 97, 48), R(0.54, 1.38)),
                )
            px, py = xx, yy


def canopy(x, y):
    for j in range(80):
        a = R(0, pi * 2)
        r = 210 * (1 - j / 80) ** 0.48
        leaf(
            x + cos(a) * r,
            y + sin(a) * r,
            R(50, 108),
            R(50, 100),
            (84, 94, 58) if slot == 14 else (57, 78, 55),
            R(0.62, 1.3),
        )


if __name__ == "__main__":
    atlas = Image.new("RGBA", (1024, 2048))
    for natural in (False, True):
        for slot, seed in enumerate(
            [419, 523, 564, 2812, 232, 29, 999, 436, 116, 94, 309, 290, 153, 49, 12, 49]
        ):
            rnd.seed(seed)
            new()
            species = slot // 2
            if species in (0, 5):
                pine(CENTER, 855, 718)
            elif species == 4:
                palm(CENTER, 855, 715)
            elif slot >= 14:
                canopy(CENTER, 480)
            else:
                oak(CENTER, 855, 620, species in (3, 6))
            x0, y0, x1, y1 = layer.getbbox()
            assert 0 < x0 < x1 < W and 0 < y0 < y1 < H, (slot, layer.getbbox())
            r = max(CENTER - x0, x1 - CENTER)
            width = 128 if species in (0, 2, 5) else 176
            height = 100 if species in (3, 6) else 192
            crop = layer.crop((CENTER - r, y0, CENTER + r, y1))
            if natural:
                # Smooth fine leaf detail. Store premultiplied RGB for filtering.
                a = crop.convert("RGBa").resize((240, 240), Image.Resampling.LANCZOS)
                pixels = np.array(a)
            else:
                # Coarser nearest-neighbour sampling and a small number of tones.
                pixels = np.array(
                    crop.resize((width, height), Image.Resampling.NEAREST)
                )
                pixels[:, :, :3] = (pixels[:, :, :3].clip(0, 247) // 17) * 17 + 8
                pixels[pixels[:, :, 3] == 0] = 0
            # Transparent gutters isolate the tiles through the last mip.
            a = Image.fromarray(pixels).resize((240, 240), Image.Resampling.NEAREST)
            atlas.paste(a, (slot % 4 * 256 + 8, slot // 4 * 256 + 8 + 1024 * natural))
    out = Path(__file__).resolve().parents[1] / "assets/foliage/woodland.png"
    out.parent.mkdir(exist_ok=True, parents=True)
    atlas.save(out, optimize=True)

#!/usr/bin/env python3
"""
M1TP2 Map Studio — Google-Maps-style local web GUI & REST API for viewing and
editing the full 192 km x 192 km theater maps (objects.txt + landmarks.txt + fieldworks.txt).

Features:
  - Full-theater pan & zoom across all 8 theaters (default: Poland)
  - Fast numpy-rendered 1536x1536 layers: Satellite, Topo, 1998 Classic, Height
  - Item/layer filters, hedgerows, strategic sectors, frontlines, 10 km battle boxes
  - Interactive place / move / edit / delete for TOWN 1..4, 6..10, ROAD 1..2, Landmarks
  - Saves safely to mods/populated_worlds/World/<Theater>/ with timestamped backups
  - Exposes local HTTP JSON hooks so scripts or agents can read/place objects too

Usage:
  python tools/map_studio.py
  python tools/map_studio.py --game-dir "D:\\GOG Games\\M1 Tank Platoon II" --port 8765
  python tools/map_studio.py --no-browser
"""

from __future__ import annotations

import argparse
import datetime as dt
import io
import json
import math
import mimetypes
import struct
import threading
import webbrowser
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import parse_qs, urlparse

import numpy as np
from PIL import Image

import m1tp2_modtool as mt

WORLD_MAX_M = 192000
CELL_M = 750  # 256 * 750 = 192,000 m
GRID_N = 256
DESERT_THEATERS = {"iraq", "egypt", "lybia1", "lybia2"}
FRONT_FILES = ["RED.DAT", "GREEN.DAT", "YELLOW.DAT", "BLUE.DAT"]

# Verified real 3D building footprints from Game/3dz.cat: (width_m, depth_m, height_m, roof_hex, kind)
BLDG_SPEC: dict[int, tuple[float, float, float, str, str]] = {
    0:  (11.8, 18.4, 15.6, "#8d5846", "civic"),     # hall_1.3dz
    1:  (11.3, 15.4,  8.4, "#7c4d3a", "barn"),      # barn_1.3dz
    2:  (14.8, 10.1,  8.0, "#754836", "barn"),      # barn_2.3dz
    3:  (12.0, 14.0,  8.2, "#7e503c", "barn"),      # barn_3.3dz
    4:  (13.0, 11.0,  7.8, "#6f4b38", "barn"),      # barn_4.3dz
    5:  (11.5, 13.0,  8.0, "#7a4d3a", "barn"),      # barn_5.3dz
    6:  (11.2,  9.2,  5.6, "#9c5942", "house"),     # house_1.3dz
    7:  (11.5, 10.5,  5.6, "#8b523d", "house"),     # house_2.3dz
    8:  (11.2,  9.2,  5.6, "#a26348", "house"),     # house_3.3dz
    9:  (11.8, 11.1,  8.0, "#b88a62", "house"),     # stuco_1.3dz
    10: (15.8, 11.4,  9.8, "#c2946a", "house"),     # stuco_2.3dz
    11: (12.0, 11.0,  8.0, "#b0845d", "house"),     # stuco_3.3dz
    12: (11.1, 11.8,  8.0, "#7b7870", "house"),     # stone_1.3dz
    13: (31.9, 21.0, 10.0, "#8f8b82", "apts"),      # apts_1.3dz
    14: ( 6.0,  6.0,  5.2, "#95624a", "house"),     # shous_1.3dz
    15: ( 5.8,  5.8,  4.6, "#6f6a60", "shed"),      # shed_1.3dz
    19: (21.8, 18.5,  4.0, "#7d8284", "ware"),      # ware_1.3dz
    20: (10.8,  8.7,  3.6, "#6e7274", "garage"),    # garag_1.3dz
    21: (22.2,  9.8,  4.0, "#999388", "office"),    # off_1.3dz
    22: (22.2,  9.8,  8.1, "#a49d92", "office"),    # off_2.3dz
    23: (24.6, 12.2, 12.2, "#918a80", "office"),    # off_3.3dz
    24: (14.7,  9.8, 10.0, "#b9b4aa", "silo"),      # silo_1.3dz
    25: (14.4, 13.0, 12.8, "#9c968b", "tower"),     # tower_1.3dz
    27: (12.7, 11.0,  5.4, "#5d6844", "tent"),      # tent_1.3dz
    29: ( 8.4,  7.7,  3.0, "#c8b38c", "house"),     # mehos_3.3dz
    30: ( 8.4,  7.7,  3.0, "#bfaa82", "house"),     # mehos_4.3dz
    32: ( 8.4,  7.7,  3.0, "#cbb792", "house"),     # mehos_1.3dz
    33: ( 8.4,  7.7,  3.0, "#c2ae88", "house"),     # mehos_2.3dz
    42: (18.2, 12.6,  1.9, "#6f6449", "berm"),      # emp_1.3dz
    43: (10.1,  6.9,  1.0, "#7c7054", "berm"),      # emp_2.3dz
    51: ( 4.0,  4.0, 39.8, "#d4d4d0", "mast"),      # radio_1.3dz
    53: ( 5.0,  5.0, 32.7, "#c8ced4", "mast"),      # micro_1.3dz
    54: ( 8.8,  9.1,  7.8, "#344e2a", "tree"),      # tree_1.3dz
    55: (10.8, 11.4, 13.8, "#2b4222", "tree"),      # tree_2.3dz
    56: (10.0, 10.0, 11.0, "#38522c", "tree"),      # tree_3.3dz
    57: ( 9.5,  9.5, 10.0, "#2f4725", "tree"),      # tree_4.3dz
    59: (24.6, 17.2, 13.0, "#294020", "tree"),      # clust_1.3dz
    61: ( 4.4,  4.6,  1.9, "#3d5930", "tree"),      # bush_1.3dz
    62: ( 4.8,  4.8,  2.1, "#37502b", "tree"),      # bush_2.3dz
    63: ( 7.5,  7.5,  9.0, "#4b6b33", "tree"),      # palm_1.3dz
    64: ( 8.0,  8.0, 10.0, "#43602d", "tree"),      # palm_2.3dz
    66: ( 5.0,  5.0, 11.0, "#2c4628", "tree"),      # cyprs_1.3dz
}


def _rng_next(state: int) -> int:
    state &= 0xFFFFFFFF
    state ^= (state << 13) & 0xFFFFFFFF
    state ^= (state >> 17) & 0xFFFFFFFF
    state ^= (state << 5) & 0xFFFFFFFF
    return state & 0xFFFFFFFF


def expand_town_layout(tx_m: int, tz_m: int, ttype: int, desert: bool) -> dict[str, Any]:
    """Deterministically matches src/campaign_director.cpp BuildExpandedTown/BuildCustomTown."""
    roads: list[list[float]] = []
    bldgs: list[dict[str, Any]] = []

    if ttype == 4:
        # Twin-runway airfield footprint (~1200m main strip + cross taxiway + hangars)
        roads.append([1, tx_m - 600, tz_m, tx_m + 600, tz_m])
        roads.append([1, tx_m - 420, tz_m + 140, tx_m + 420, tz_m + 140])
        roads.append([2, tx_m - 120, tz_m, tx_m - 120, tz_m + 140])
        roads.append([2, tx_m + 120, tz_m, tx_m + 120, tz_m + 140])
        for ox in (-240, -140, 140, 240):
            bldgs.append({"id": 19, "x": tx_m + ox, "z": tz_m + 190, "deg": 0.0})
        bldgs.append({"id": 25, "x": tx_m, "z": tz_m + 195, "deg": 0.0})
        bldgs.append({"id": 53, "x": tx_m + 55, "z": tz_m + 205, "deg": 0.0})
        return {"roads": roads, "bldgs": bldgs, "runway": [tx_m - 600, tz_m, tx_m + 600, tz_m]}

    if ttype == 6:
        roads.extend([[2, tx_m, tz_m - 100, tx_m, tz_m + 100], [2, tx_m - 100, tz_m, tx_m + 100, tz_m]])
        for bid, dx, dz, deg in [
            (42, 0, -124, 0), (42, 124, -18, 90), (42, -124, -18, 270),
            (43, 26, 100, 90), (43, -26, 100, 270),
            (53, -46, -44, 0), (51, 46, -44, 0),
            (27, -52, -24, 15), (27, 52, -24, -15),
            (43, -68, 68, 45), (43, 68, 68, 315),
        ]:
            bldgs.append({"id": bid, "x": tx_m + dx, "z": tz_m + dz, "deg": deg})
        return {"roads": roads, "bldgs": bldgs}

    if ttype == 7:
        roads.extend([[1, tx_m - 110, tz_m, tx_m + 110, tz_m], [2, tx_m, tz_m - 85, tx_m, tz_m + 85]])
        for bid, dx, dz, deg in [
            (19, -42, -34, 0), (19, 42, -34, 0), (20, -46, 30, 90),
            (24, 34, 26, 0), (24, 46, 26, 0), (24, 58, 26, 0),
            (27, -24, 34, 0), (27, -12, 34, 0), (27, -24, 48, 0), (27, -12, 48, 0),
            (25, 14, -48, 0), (51, 28, -52, 0),
            (42, -78, -64, 45), (42, 78, -64, 315), (42, -78, 64, 135), (42, 78, 64, 225),
        ]:
            bldgs.append({"id": bid, "x": tx_m + dx, "z": tz_m + dz, "deg": deg})
        return {"roads": roads, "bldgs": bldgs}

    if ttype == 8:
        roads.extend([
            [1, tx_m - 130, tz_m, tx_m + 130, tz_m],
            [1, tx_m - 65, tz_m - 75, tx_m - 65, tz_m + 75],
            [1, tx_m + 65, tz_m - 75, tx_m + 65, tz_m + 75],
        ])
        for bid, dx, dz, deg in [
            (19, -34, -34, 0), (19, 24, -34, 0), (19, -34, 34, 0),
            (22, 28, 32, 90), (22, 94, -28, 0),
            (24, 90, 24, 0), (24, 102, 24, 0), (24, 90, 38, 0), (24, 102, 38, 0),
            (20, -94, 26, 0), (25, -94, -34, 0), (51, 0, -62, 0),
        ]:
            bldgs.append({"id": bid, "x": tx_m + dx, "z": tz_m + dz, "deg": deg})
        return {"roads": roads, "bldgs": bldgs}

    if ttype == 9:
        roads.extend([[1, tx_m - 120, tz_m, tx_m + 120, tz_m], [2, tx_m, tz_m - 100, tx_m, tz_m + 100]])
        for bid, dx, dz, deg in [
            (32, -24, -20, 0), (33, -42, -24, 90), (29, -28, -46, 0), (30, 24, -22, 90),
            (32, 42, -20, 0), (33, -26, 26, 0), (30, 26, 28, 90), (25, -16, -34, 0),
            (63, -14, -14, 0), (64, 15, -15, 0), (63, 34, -32, 0), (64, -38, 16, 0),
            (42, -14, 14, 0), (43, 14, 14, 0),
        ]:
            bldgs.append({"id": bid, "x": tx_m + dx, "z": tz_m + dz, "deg": deg})
        return {"roads": roads, "bldgs": bldgs}

    if ttype == 10:
        for i in range(-2, 3):
            bldgs.append({"id": 42, "x": tx_m + i * 32, "z": tz_m + (34 if abs(i) == 2 else 42), "deg": 0})
        bldgs.extend([
            {"id": 43, "x": tx_m - 88, "z": tz_m + 22, "deg": 0},
            {"id": 43, "x": tx_m + 88, "z": tz_m + 22, "deg": 0},
            {"id": 27, "x": tx_m - 18, "z": tz_m - 35, "deg": 0},
            {"id": 51, "x": tx_m + 18, "z": tz_m - 42, "deg": 0},
        ])
        return {"roads": roads, "bldgs": bldgs}

    # Exact TOWN 1 / 2 / 3 layout matching BuildExpandedTown() in campaign_director.cpp
    x256, z256 = tx_m * 256, tz_m * 256
    rng = ((x256 * 2654435761) ^ (z256 * 2246822519) ^ (ttype * 3266489917)) & 0xFFFFFFFF
    if rng == 0:
        rng = 0x13579BDF

    def nxt() -> int:
        nonlocal rng
        rng = _rng_next(rng)
        return rng

    rot_idx = nxt() & 3
    rot_deg = rot_idx * 90.0
    c_r = (1.0, 0.0, -1.0, 0.0)[rot_idx]
    s_r = (0.0, 1.0, 0.0, -1.0)[rot_idx]

    def wx(lx: float, lz: float) -> float: return tx_m + (lx * c_r - lz * s_r)
    def wz(lx: float, lz: float) -> float: return tz_m + (lx * s_r + lz * c_r)
    def add_r(rt: int, x1: float, z1: float, x2: float, z2: float):
        roads.append([rt, wx(x1, z1), wz(x1, z1), wx(x2, z2), wz(x2, z2)])
    def add_b(bid: int, lx: float, lz: float, ldeg: float):
        bldgs.append({"id": bid, "x": wx(lx, lz), "z": wz(lx, lz), "deg": ldeg + rot_deg})
    def jit(r: float) -> float:
        return ((nxt() % 101) - 50) / 50.0 * r

    houses = (32, 33, 29, 30) if desert else (6, 7, 8, 9, 10, 11, 12, 14)
    urban = (21, 22, 23, 13, 32, 33) if desert else (13, 21, 22, 23, 10, 12)
    farms = (15, 20, 19, 29, 30) if desert else (1, 2, 3, 4, 5, 15, 20)
    trees = (63, 64, 66) if desert else (54, 55, 56, 57, 59, 61, 62)

    if ttype == 1:
        add_r(1, -255, 0, 255, 0); add_r(1, 0, -255, 0, 255)
        add_r(1, -210, -120, 210, -120); add_r(1, -210, 120, 210, 120)
        add_r(1, -120, -210, -120, 210); add_r(1, 120, -210, 120, 210)
        add_b(22 if desert else 0, -30, -30, 0)
        add_b(25, 32, -32, 90); add_b(13, -32, 32, 180); add_b(21, 32, 32, 270)
        for sx, sz in ((-1,-1),(1,-1),(-1,1),(1,1)):
            add_b(urban[nxt() % len(urban)], sx * 68 + jit(3), sz * 26 + jit(2), 0 if sz > 0 else 180)
            add_b(houses[nxt() % len(houses)], sx * 94 + jit(3), sz * 26 + jit(2), 0 if sz > 0 else 180)
            add_b(urban[nxt() % len(urban)], sx * 26 + jit(2), sz * 68 + jit(3), 270 if sx > 0 else 90)
            add_b(houses[nxt() % len(houses)], sx * 26 + jit(2), sz * 94 + jit(3), 270 if sx > 0 else 90)
            add_b(houses[nxt() % len(houses)], sx * 66 + jit(3), sz * 92 + jit(2), 180 if sz > 0 else 0)
            add_b(houses[nxt() % len(houses)], sx * 92 + jit(2), sz * 64 + jit(3), 90 if sx > 0 else 270)
            add_b(trees[nxt() % len(trees)], sx * 62 + jit(6), sz * 58 + jit(6), 0)
        for side in (-1, 1):
            for i in range(-3, 4):
                if i == 0: continue
                bx = i * 48 + jit(4)
                if abs(abs(bx) - 120) < 22: continue
                add_b(houses[nxt() % len(houses)], bx, side * 148 + jit(3), 0 if side > 0 else 180)
                if (nxt() % 3) != 0:
                    add_b(houses[nxt() % len(houses)], bx + jit(5), side * 184 + jit(4), 180 if side > 0 else 0)
            if side < 0:
                for i in range(-2, 3):
                    if i == 0: continue
                    bz = i * 48 + jit(4)
                    if abs(abs(bz) - 120) < 22: continue
                    add_b(houses[nxt() % len(houses)], -148 + jit(3), bz, 90)
                    if (nxt() & 1) == 0:
                        add_b(farms[nxt() % len(farms)], -186 + jit(4), bz + jit(5), 270)
        for bid, dx, dz, deg in [(19,156,-72,270),(19,156,-34,270),(19,156,42,270),(20,156,82,270),(22,196,-54,0),(24,196,36,0),(24,196,52,0),(24,196,68,0),(51,204,-90,0)]:
            add_b(bid, dx, dz, deg)
        for k in range(10):
            ang = k * 0.6283185 + jit(0.15)
            rad = 215 + jit(25)
            add_b(trees[nxt() % len(trees)], math.cos(ang) * rad, math.sin(ang) * rad, 0)
    elif ttype == 2:
        add_r(1, -185, 0, 185, 0); add_r(1, 0, -185, 0, 185)
        add_r(2, -140, -95, 140, -95); add_r(2, -140, 95, 140, 95)
        add_b(21 if desert else 0, -28, -28, 0)
        add_b(13, 28, -28, 90); add_b(22, -28, 28, 180); add_b(25, 28, 28, 270)
        for s in (-1, 1):
            for i in range(1, 4):
                d = 32 + i * 36
                add_b(houses[nxt() % len(houses)], s * d + jit(3), -26 + jit(2), 180)
                add_b(houses[nxt() % len(houses)], s * d + jit(3), 26 + jit(2), 0)
            for i in range(1, 3):
                d = 28 + i * 34
                add_b(houses[nxt() % len(houses)], -26 + jit(2), s * d + jit(3), 90)
                add_b(houses[nxt() % len(houses)], 26 + jit(2), s * d + jit(3), 270)
            for i in range(-2, 3):
                if i == 0: continue
                pool = farms if abs(i) == 2 else houses
                add_b(pool[nxt() % len(pool)], i * 48 + jit(4), s * 122 + jit(3), 0 if s > 0 else 180)
        add_b(19, 132, -64, 270); add_b(20, 132, 64, 270); add_b(24, -132, -64, 0)
        for k in range(8):
            ang = k * 0.785398 + jit(0.18)
            rad = 148 + jit(18)
            add_b(trees[nxt() % len(trees)], math.cos(ang) * rad, math.sin(ang) * rad, 0)
    else:
        add_r(2, -125, 0, 125, 0); add_r(2, 0, -95, 0, 95)
        for s in (-1, 1):
            for i in range(3):
                bx = s * (26 + i * 34) + jit(3)
                pool = farms if i == 2 else houses
                add_b(pool[nxt() % len(pool)], bx, -24 + jit(2), 180)
                if i < 2 or (nxt() & 1) == 0:
                    add_b(pool[nxt() % len(pool)], bx, 24 + jit(2), 0)
            add_b(houses[nxt() % len(houses)], -24 + jit(2), s * 56 + jit(3), 90)
            add_b(farms[nxt() % len(farms)], 24 + jit(2), s * 56 + jit(3), 270)
        add_b(24, -64, -54, 0); add_b(20, 64, 54, 0)
        for k in range(5):
            ang = k * 1.2566 + jit(0.2)
            rad = 92 + jit(16)
            add_b(trees[nxt() % len(trees)], math.cos(ang) * rad, math.sin(ang) * rad, 0)

    return {"roads": roads, "bldgs": bldgs}

# Strategic sector seeds matching src/sectors.h (Poland — 100% real-geography anchored).
POLAND_SECTORS = [
    {"name": "West Airbase",   "front": 0, "depth": 0, "kind": "airbase",  "gx": 359,  "gz": 855,  "owner": "blue",      "value": 2},
    {"name": "Torun Junction", "front": 0, "depth": 1, "kind": "crossing", "gx": 423,  "gz": 375,  "owner": "blue",      "value": 1},
    {"name": "Bydgoszcz Hub",  "front": 0, "depth": 2, "kind": "city",     "gx": 746,  "gz": 393,  "owner": "contested", "value": 2},
    {"name": "Olsztyn Depot",  "front": 0, "depth": 3, "kind": "depot",    "gx": 1046, "gz": 329,  "owner": "red",       "value": 2},
    {"name": "East Airbase",   "front": 0, "depth": 4, "kind": "airbase",  "gx": 1315, "gz": 287,  "owner": "red",       "value": 2},
    {"name": "Poznan Staging", "front": 1, "depth": 0, "kind": "depot",    "gx": 431,  "gz": 1038, "owner": "blue",      "value": 2},
    {"name": "Konin Town",     "front": 1, "depth": 1, "kind": "ridge",    "gx": 790,  "gz": 751,  "owner": "blue",      "value": 1},
    {"name": "Plock Junction", "front": 1, "depth": 2, "kind": "crossing", "gx": 918,  "gz": 978,  "owner": "contested", "value": 2},
    {"name": "Ostroleka",      "front": 1, "depth": 3, "kind": "town",     "gx": 1151, "gz": 753,  "owner": "red",       "value": 1},
    {"name": "Bialystok HQ",   "front": 1, "depth": 4, "kind": "city",     "gx": 1627, "gz": 844,  "owner": "red",       "value": 2},
    {"name": "Wroclaw Depot",  "front": 2, "depth": 0, "kind": "depot",    "gx": 435,  "gz": 1369, "owner": "blue",      "value": 2},
    {"name": "Lodz Ridge",     "front": 2, "depth": 1, "kind": "town",     "gx": 760,  "gz": 1280, "owner": "blue",      "value": 1},
    {"name": "Radom City",     "front": 2, "depth": 2, "kind": "city",     "gx": 907,  "gz": 1248, "owner": "contested", "value": 2},
    {"name": "Siedlce Yard",   "front": 2, "depth": 3, "kind": "depot",    "gx": 1140, "gz": 1162, "owner": "red",       "value": 2},
    {"name": "Brest Citadel",  "front": 2, "depth": 4, "kind": "crossing", "gx": 1590, "gz": 1353, "owner": "red",       "value": 2},
    {"name": "Opole City",     "front": 3, "depth": 0, "kind": "city",     "gx": 600,  "gz": 1601, "owner": "blue",      "value": 2},
    {"name": "Kielce Heights", "front": 3, "depth": 1, "kind": "ridge",    "gx": 870,  "gz": 1608, "owner": "blue",      "value": 1},
    {"name": "Tarnow Pass",    "front": 3, "depth": 2, "kind": "crossing", "gx": 1106, "gz": 1650, "owner": "contested", "value": 2},
    {"name": "Lublin Depot",   "front": 3, "depth": 3, "kind": "depot",    "gx": 1338, "gz": 1548, "owner": "red",       "value": 2},
    {"name": "Chelm Sector",   "front": 3, "depth": 4, "kind": "city",     "gx": 1413, "gz": 1689, "owner": "red",       "value": 2},
]

# Strategic sector seeds matching src/sectors.h (Iraq / Operation Desert Storm).
IRAQ_SECTORS = [
    {"name": "Al-Salman FOB",   "front": 0, "depth": 0, "kind": "depot",    "gx": 498,  "gz": 481,  "owner": "blue",      "value": 2},
    {"name": "Tallil Airbase",  "front": 0, "depth": 1, "kind": "airbase",  "gx": 728,  "gz": 141,  "owner": "blue",      "value": 2},
    {"name": "Jalibah Depot",   "front": 0, "depth": 2, "kind": "depot",    "gx": 1010, "gz": 315,  "owner": "contested", "value": 2},
    {"name": "Rumaila Airbase", "front": 0, "depth": 3, "kind": "airbase",  "gx": 1305, "gz": 480,  "owner": "red",       "value": 2},
    {"name": "Basra Refinery",  "front": 0, "depth": 4, "kind": "city",     "gx": 1749, "gz": 190,  "owner": "red",       "value": 2},
    {"name": "KKMC Staging",    "front": 1, "depth": 0, "kind": "depot",    "gx": 446,  "gz": 949,  "owner": "blue",      "value": 2},
    {"name": "Al-Batin Ridge",  "front": 1, "depth": 1, "kind": "airbase",  "gx": 485,  "gz": 764,  "owner": "blue",      "value": 2},
    {"name": "73 Easting",      "front": 1, "depth": 2, "kind": "crossing", "gx": 762,  "gz": 1079, "owner": "contested", "value": 2},
    {"name": "Ali Al-Salem",    "front": 1, "depth": 3, "kind": "airbase",  "gx": 1019, "gz": 938,  "owner": "red",       "value": 2},
    {"name": "Safwan Depot",    "front": 1, "depth": 4, "kind": "depot",    "gx": 1619, "gz": 611,  "owner": "red",       "value": 2},
    {"name": "Hafar Staging",   "front": 2, "depth": 0, "kind": "depot",    "gx": 443,  "gz": 1274, "owner": "blue",      "value": 2},
    {"name": "Al-Jaber Base",   "front": 2, "depth": 1, "kind": "airbase",  "gx": 572,  "gz": 1399, "owner": "blue",      "value": 2},
    {"name": "Mutla Ridge",     "front": 2, "depth": 2, "kind": "ridge",    "gx": 719,  "gz": 1328, "owner": "contested", "value": 2},
    {"name": "Highway 80",      "front": 2, "depth": 3, "kind": "crossing", "gx": 1437, "gz": 1463, "owner": "red",       "value": 2},
    {"name": "Burgan Oilfield", "front": 2, "depth": 4, "kind": "city",     "gx": 1471, "gz": 1252, "owner": "red",       "value": 2},
    {"name": "Khafji Base",     "front": 3, "depth": 0, "kind": "town",     "gx": 334,  "gz": 1586, "owner": "blue",      "value": 1},
    {"name": "SAM Belt West",   "front": 3, "depth": 1, "kind": "ridge",    "gx": 541,  "gz": 1621, "owner": "blue",      "value": 2},
    {"name": "Al-Wafra Field",  "front": 3, "depth": 2, "kind": "airbase",  "gx": 934,  "gz": 1602, "owner": "contested", "value": 2},
    {"name": "Mina Depot",      "front": 3, "depth": 3, "kind": "depot",    "gx": 1352, "gz": 1609, "owner": "red",       "value": 2},
    {"name": "Kuwait City",     "front": 3, "depth": 4, "kind": "city",     "gx": 1680, "gz": 1593, "owner": "red",       "value": 2},
]

THEATER_SECTORS = {
    "poland": POLAND_SECTORS,
    "iraq": IRAQ_SECTORS,
}

# Stylized theater borders & region labels (matching src/campaign_map.cpp, km coords 0..192).
IRAQ_BORDERS = {
    "lines": [
        [[62, 0], [60, 42], [62, 68], [68, 92], [66, 118]],
        [[66, 118], [62, 146], [74, 174], [112, 178], [192, 176]],
        [[66, 118], [94, 116], [122, 108], [150, 96], [192, 92]],
    ],
    "labels": [
        {"name": "SAUDI ARABIA", "kmX": 26,  "kmZ": 80},
        {"name": "IRAQ",         "kmX": 120, "kmZ": 60},
        {"name": "KUWAIT",       "kmX": 120, "kmZ": 134},
    ],
}

THEATER_BORDERS = {
    "iraq": IRAQ_BORDERS,
}


def find_ci_child(parent: Path, name: str) -> Path | None:
    if not parent.is_dir():
        return None
    low = name.lower()
    for ch in parent.iterdir():
        if ch.name.lower() == low:
            return ch
    return None


def lerp_rgb(a: np.ndarray, b: np.ndarray, t: np.ndarray) -> np.ndarray:
    t = np.clip(t, 0.0, 1.0)[..., None]
    return a * (1.0 - t) + b * t


def upsample_bilinear(grid: np.ndarray, out_n: int) -> np.ndarray:
    """Fast bilinear upsample of a 256x256 float32 grid to (out_n, out_n)."""
    img = Image.fromarray(grid.astype(np.float32), mode="F")
    return np.asarray(img.resize((out_n, out_n), resample=Image.Resampling.BILINEAR), dtype=np.float32)


def upsample_bicubic(grid: np.ndarray, out_n: int) -> np.ndarray:
    """Smooth bicubic upsample of a float32 grid to (out_n, out_n) — zero blocky facets."""
    img = Image.fromarray(grid.astype(np.float32), mode="F")
    return np.asarray(img.resize((out_n, out_n), resample=Image.Resampling.BICUBIC), dtype=np.float32)


def smooth_fbm(out_n: int, seed: int, octaves: tuple[tuple[int, float], ...]) -> np.ndarray:
    """Smooth multi-octave value noise (zero harsh single-pixel static)."""
    rng = np.random.default_rng(seed)
    acc = np.zeros((out_n, out_n), dtype=np.float32)
    w_sum = 0.0
    for grid_n, amp in octaves:
        base = rng.standard_normal((grid_n, grid_n)).astype(np.float32)
        acc += upsample_bicubic(base, out_n) * amp
        w_sum += amp
    return acc / max(1e-5, w_sum)


def _sample_grid_fast(grid: np.ndarray, fx: np.ndarray, fz: np.ndarray) -> np.ndarray:
    """Fast smooth bilinear lookup (4x faster than 16-tap Catmull-Rom; pair with pre-smoothed grids)."""
    H, W = grid.shape
    ix = np.floor(fx).astype(np.int32)
    iz = np.floor(fz).astype(np.int32)
    tx = fx - ix
    tz = fz - iz
    x0 = np.clip(ix, 0, W - 1)
    x1 = np.clip(ix + 1, 0, W - 1)
    z0 = np.clip(iz, 0, H - 1)
    z1 = np.clip(iz + 1, 0, H - 1)
    return ((grid[z0, x0] * (1.0 - tx) + grid[z0, x1] * tx) * (1.0 - tz)
            + (grid[z1, x0] * (1.0 - tx) + grid[z1, x1] * tx) * tz)


def _world_value_noise(wx: np.ndarray, wz: np.ndarray, cell_m: float, seed: int) -> np.ndarray:
    """World-locked smooth bilinear value noise in [-1, 1] so zoomed tiles match seamlessly."""
    fx = wx / cell_m
    fz = wz / cell_m
    ix = np.floor(fx).astype(np.int64)
    iz = np.floor(fz).astype(np.int64)
    tx = fx - ix
    tz = fz - iz
    # Quintic smoothstep for zero grid creases
    ux = tx * tx * tx * (tx * (tx * 6.0 - 15.0) + 10.0)
    uz = tz * tz * tz * (tz * (tz * 6.0 - 15.0) + 10.0)

    def h2(x: np.ndarray, z: np.ndarray) -> np.ndarray:
        n = (x * 374761393 + z * 668265263 + seed * 1442695041) & 0xFFFFFFFF
        n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
        n = (n ^ (n >> 16)) & 0xFFFFFFFF
        return (n.astype(np.float32) / 2147483647.5) - 1.0

    a = h2(ix, iz)
    b = h2(ix + 1, iz)
    c = h2(ix, iz + 1)
    d = h2(ix + 1, iz + 1)
    return (a * (1.0 - ux) + b * ux) * (1.0 - uz) + (c * (1.0 - ux) + d * ux) * uz


class WorldCache:
    def __init__(self, game_dir: Path, mod_name: str):
        self.game_dir = game_dir
        self.mod_name = mod_name
        self.lock = threading.Lock()
        self.raw_cache: dict[str, dict[str, Any]] = {}
        self.layer_cache: dict[tuple[str, str], bytes] = {}
        self.cat_blob: bytes | None = None
        self.cat_index: dict[int, tuple[int, int]] = {}
        self.tex_cache: dict[str, dict[int, np.ndarray]] = {}
        self._load_cat()

    def _load_cat(self) -> None:
        cat_p = self.game_dir / "Game" / "m1.cat"
        if not cat_p.is_file():
            return
        try:
            blob, entries = mt.read_cat(cat_p)
            self.cat_blob = blob
            self.cat_index = {h: (off, sz) for h, off, sz in entries}
        except Exception:
            self.cat_blob = None

    def _grab_cat(self, name: str) -> bytes | None:
        if not self.cat_blob:
            return None
        for cand in (name, name.lower(), name.upper()):
            h = mt.catalog_hash(cand)
            hit = self.cat_index.get(h)
            if hit:
                return self.cat_blob[hit[0]:hit[0] + hit[1]]
        return None

    def load_world_textures(self, world: str) -> dict[int, np.ndarray]:
        """Load actual 256x256 RGB terrain PCX textures from Game/m1.cat using Tiles.txt."""
        key = world.lower()
        with self.lock:
            if key in self.tex_cache:
                return self.tex_cache[key]

        tex: dict[int, np.ndarray] = {}
        sdir = self.resolve_stock_dir(world)
        tiles_p = find_ci_child(sdir, "Tiles.txt") if sdir else None
        if tiles_p and self.cat_blob:
            txt = tiles_p.read_text(errors="ignore")
            pal_name = r"pics\world1.pcx"
            pcx_dir = "pics\\"
            tex_names: dict[int, str] = {}
            for line in txt.splitlines():
                ls = line.strip()
                if ls.startswith("DAYPAL:"):
                    pal_name = ls.split(":", 1)[1].strip()
                elif ls.startswith("PCXDIR:"):
                    pcx_dir = ls.split(":", 1)[1].strip().rstrip("\\/") + "\\"
                elif ls.startswith("RP:"):
                    p = ls.split()
                    if len(p) >= 4 and p[3] == "0" and p[1] != "0":
                        try:
                            tex_names[int(p[2])] = p[1]
                        except ValueError:
                            pass
            pal_raw = self._grab_cat(pal_name)
            pal = Image.open(io.BytesIO(pal_raw)).getpalette() if pal_raw else None
            for tid, fn in tex_names.items():
                if tid not in (0, 1, 2, 3, 4, 5, 6, 7, 11):
                    continue
                raw = self._grab_cat(pcx_dir + fn)
                if not raw:
                    continue
                try:
                    im = Image.open(io.BytesIO(raw))
                    if im.mode == "P" and pal:
                        im.putpalette(pal)
                    arr = np.asarray(im.convert("RGB"), dtype=np.uint8)
                    # Lift 12:00 noon daylight slightly for natural outdoor monitor contrast
                    tex[tid] = np.clip(arr.astype(np.float32) * 1.12 + 4.0, 0, 255).astype(np.uint8)
                except Exception:
                    pass
        with self.lock:
            self.tex_cache[key] = tex
        return tex

    def world_root(self) -> Path:
        return self.game_dir / "World"

    def mod_world_root(self) -> Path:
        return self.game_dir / "mods" / self.mod_name / "World"

    def list_worlds(self) -> list[str]:
        wr = self.world_root()
        if not wr.is_dir():
            return []
        out = []
        for p in sorted(wr.iterdir(), key=lambda x: x.name.lower()):
            if p.is_dir() and find_ci_child(p, "height.dat") and find_ci_child(p, "terrain.dat"):
                out.append(p.name)
        return out

    def resolve_stock_dir(self, world: str) -> Path | None:
        return find_ci_child(self.world_root(), world)

    def resolve_mod_dir(self, world: str, create: bool = False) -> Path:
        existing = find_ci_child(self.mod_world_root(), world)
        if existing:
            return existing
        d = self.mod_world_root() / world
        if create:
            d.mkdir(parents=True, exist_ok=True)
        return d

    def load_raw(self, world: str) -> dict[str, Any]:
        key = world.lower()
        with self.lock:
            if key in self.raw_cache:
                return self.raw_cache[key]

        sdir = self.resolve_stock_dir(world)
        if not sdir:
            raise FileNotFoundError(f"Unknown world: {world}")

        h_path = find_ci_child(sdir, "height.dat")
        t_path = find_ci_child(sdir, "terrain.dat")
        tr_path = find_ci_child(sdir, "treerun.dat")

        height = np.fromfile(h_path, dtype="<u4", count=65536).reshape((GRID_N, GRID_N)).astype(np.float32)
        terrain = np.fromfile(t_path, dtype="<u2", count=65536).reshape((GRID_N, GRID_N))
        if tr_path and tr_path.is_file():
            treerun = np.fromfile(tr_path, dtype="<u2", count=65536).reshape((GRID_N, GRID_N))
        else:
            treerun = np.zeros((GRID_N, GRID_N), dtype=np.uint16)

        t_lo = (terrain & 0x0F).astype(np.uint8)
        t_hi = ((terrain >> 8) & 0x0F).astype(np.uint8)

        data = {
            "name": sdir.name,
            "desert": sdir.name.lower() in DESERT_THEATERS,
            "height": height,
            "terrain": terrain,
            "t_lo": t_lo,
            "t_hi": t_hi,
            "treerun": treerun,
            "h_min": float(height.min()),
            "h_max": float(height.max()),
        }
        with self.lock:
            self.raw_cache[key] = data
        return data

    def load_frontlines(self, world: str) -> list[dict[str, Any]]:
        sdir = self.resolve_stock_dir(world)
        if not sdir:
            return []
        camp_p = find_ci_child(sdir, "campaign.dat")
        if not camp_p or not camp_p.is_file():
            return []
        b = camp_p.read_bytes()
        if len(b) < 0x640:
            return []
        lines: list[dict[str, Any]] = []
        colors = ["#e0483e", "#4cd964", "#f0c43c", "#3e9be0"]
        for fi, fname in enumerate(FRONT_FILES):
            fmatch = find_ci_child(sdir, fname)
            max_n = 50
            if fmatch and fmatch.is_file():
                fb = fmatch.read_bytes()
                if len(fb) >= 4:
                    cnt = struct.unpack_from("<i", fb, 0)[0]
                    if 1 <= cnt <= 50:
                        max_n = cnt
            pts = []
            base_off = fi * 0x190
            for ni in range(max_n):
                x, z = struct.unpack_from("<ii", b, base_off + ni * 8)
                if 0 <= x <= WORLD_MAX_M and 0 <= z <= WORLD_MAX_M and (x or z):
                    pts.append([x, z])
            if pts:
                lines.append({"name": fname.replace(".DAT", ""), "color": colors[fi], "points": pts})
        return lines

    def load_objects(self, world: str) -> tuple[list[dict[str, Any]], list[dict[str, Any]], str]:
        mdir = self.resolve_mod_dir(world, create=False)
        sdir = self.resolve_stock_dir(world)
        obj_p = find_ci_child(mdir, "objects.txt") if mdir.is_dir() else None
        source = "mod"
        if not obj_p:
            obj_p = find_ci_child(sdir, "objects.txt") if sdir else None
            source = "stock"
        towns: list[dict[str, Any]] = []
        roads: list[dict[str, Any]] = []
        if obj_p and obj_p.is_file():
            for line in obj_p.read_text(errors="ignore").splitlines():
                p = line.strip().split()
                if not p or p[0].startswith("//") or p[0].startswith("#"):
                    continue
                if p[0] == "TOWN" and len(p) >= 4:
                    try:
                        tp, x, z = int(p[1]), int(p[2]), int(p[3])
                        if 0 <= x <= WORLD_MAX_M and 0 <= z <= WORLD_MAX_M:
                            towns.append({"type": tp, "x": x, "z": z})
                    except ValueError:
                        pass
                elif p[0] == "ROAD" and len(p) >= 6:
                    try:
                        tp, x1, z1, x2, z2 = int(p[1]), int(p[2]), int(p[3]), int(p[4]), int(p[5])
                        if (x1 != x2 or z1 != z2) and all(0 <= v <= WORLD_MAX_M for v in (x1, z1, x2, z2)):
                            roads.append({"type": tp, "x1": x1, "z1": z1, "x2": x2, "z2": z2})
                    except ValueError:
                        pass
        return towns, roads, f"{source}:{obj_p}" if obj_p else "none"

    def load_landmarks(self, world: str) -> tuple[list[dict[str, Any]], str]:
        mdir = self.resolve_mod_dir(world, create=False)
        sdir = self.resolve_stock_dir(world)
        lm_p = find_ci_child(mdir, "landmarks.txt") if mdir.is_dir() else None
        source = "mod"
        if not lm_p:
            lm_p = find_ci_child(sdir, "landmarks.txt") if sdir else None
            source = "stock"
        out: list[dict[str, Any]] = []
        if lm_p and lm_p.is_file():
            for line in lm_p.read_text(encoding="utf-8", errors="ignore").splitlines():
                line = line.strip()
                if not line or line.startswith("#"):
                    continue
                parts = [x.strip() for x in line.split("|")]
                if len(parts) < 5:
                    continue
                try:
                    tier = max(1, min(3, int(parts[0])))
                    kind = parts[1] or "city"
                    gx, gz = int(parts[2]), int(parts[3])
                    name = parts[4]
                    bonus = parts[5] if len(parts) >= 6 else ""
                    if 0 <= gx <= 1920 and 0 <= gz <= 1920 and name:
                        out.append({"tier": tier, "kind": kind, "gx": gx, "gz": gz, "name": name, "bonus": bonus})
                except ValueError:
                    continue
        return out, f"{source}:{lm_p}" if lm_p else "none"

    def get_hedgerows(self, world: str) -> list[list[int]]:
        raw = self.load_raw(world)
        tr = raw["treerun"]
        # Return compact [tx, tz, mask] list where mask bits 1=N edge, 2=W edge, 4=diag.
        ys, xs = np.nonzero(tr & 0x07)
        return [[int(x), int(y), int(tr[y, x] & 0x07)] for x, y in zip(xs.tolist(), ys.tolist())]

    def sample_point(self, world: str, x_m: int, z_m: int) -> dict[str, Any]:
        raw = self.load_raw(world)
        x_m = max(0, min(WORLD_MAX_M - 1, int(x_m)))
        z_m = max(0, min(WORLD_MAX_M - 1, int(z_m)))
        tx = min(255, x_m // CELL_M)
        tz = min(255, z_m // CELL_M)
        lx = (x_m - tx * CELL_M) / CELL_M
        lz = (z_m - tz * CELL_M) / CELL_M
        t_code = int(raw["t_hi"][tz, tx] if lx > lz else raw["t_lo"][tz, tx])
        t_names = {
            0: "Light Grass", 1: "Dark Grass", 2: "Farmland Light", 3: "Farmland Dark",
            4: "Scrub / Transition", 5: "Rocky / Highland", 6: "Dense Forest", 7: "Water",
            14: "Forest Edge",
        }
        h = float(raw["height"][tz, tx])
        r = 1
        x0, x1 = max(0, tx - r), min(256, tx + r + 1)
        z0, z1 = max(0, tz - r), min(256, tz + r + 1)
        patch_h = raw["height"][z0:z1, x0:x1]
        patch_t = raw["t_lo"][z0:z1, x0:x1]
        slope = float(patch_h.max() - patch_h.min())
        has_water = bool((patch_t == 7).any() or (raw["t_hi"][z0:z1, x0:x1] == 7).any())
        has_forest = bool((patch_t == 6).any() or (raw["t_hi"][z0:z1, x0:x1] == 6).any())
        return {
            "x": x_m, "z": z_m, "gx": x_m // 100, "gz": z_m // 100,
            "tileX": tx, "tileZ": tz,
            "height": round(h, 1),
            "terrainCode": t_code,
            "terrain": t_names.get(t_code, f"Type {t_code}"),
            "slope": round(slope, 1),
            "waterNear": has_water,
            "forestNear": has_forest,
            "goodSmallSite": (not has_water) and slope <= 95,
            "goodLargeSite": (not has_water) and (not has_forest) and slope <= 55,
            "treerun": int(raw["treerun"][tz, tx] & 0x0F),
        }

    def render_region(self, world: str, x0: float, z0: float, x1: float, z1: float,
                      size: int = 896, style: str = "daylight") -> bytes:
        """Render a crisp, smooth Google-Earth aerial crop (zero hard 750m pixels, organic crowns & fields)."""
        raw = self.load_raw(world)
        tex = self.load_world_textures(world)
        desert = raw["desert"]
        is_sat = (style.lower() == "satellite")
        N = max(256, min(1024, int(size)))
        x0 = max(0.0, min(float(WORLD_MAX_M), float(x0)))
        z0 = max(0.0, min(float(WORLD_MAX_M), float(z0)))
        x1 = max(x0 + 40.0, min(float(WORLD_MAX_M), float(x1)))
        z1 = max(z0 + 40.0, min(float(WORLD_MAX_M), float(z1)))

        xs = np.linspace(x0, x1, N, dtype=np.float32)
        zs = np.linspace(z0, z1, N, dtype=np.float32)
        wx, wz = np.meshgrid(xs, zs)

        # Organic world-locked domain warp breaks up 750 m tile squares into natural curved terrain!
        n_warp_x = _world_value_noise(wx, wz, 420.0, 101) * 165.0 + _world_value_noise(wx, wz, 140.0, 102) * 48.0
        n_warp_z = _world_value_noise(wx, wz, 420.0, 201) * 165.0 + _world_value_noise(wx, wz, 140.0, 202) * 48.0
        fx = np.clip((wx + n_warp_x) / CELL_M - 0.5, 0.0, 254.99)
        fz = np.clip((wz + n_warp_z) / CELL_M - 0.5, 0.0, 254.99)
        fx_clean = np.clip(wx / CELL_M - 0.5, 0.0, 254.99)
        fz_clean = np.clip(wz / CELL_M - 0.5, 0.0, 254.99)

        t_lo = raw["t_lo"]
        t_hi = raw["t_hi"]
        wood_g = 0.5 * ((t_lo == 6).astype(np.float32) + (t_hi == 6).astype(np.float32)
                        + 0.7 * ((t_lo == 14).astype(np.float32) + (t_hi == 14).astype(np.float32)))
        wat_g = 0.5 * ((t_lo == 7).astype(np.float32) + (t_hi == 7).astype(np.float32))
        fld_lt_g = 0.5 * ((t_lo == 2).astype(np.float32) + (t_hi == 2).astype(np.float32))
        fld_dk_g = 0.5 * ((t_lo == 3).astype(np.float32) + (t_hi == 3).astype(np.float32))
        dkg_g = 0.5 * ((t_lo == 1).astype(np.float32) + (t_hi == 1).astype(np.float32))
        rock_g = 0.5 * (((t_lo == 4) | (t_lo == 5)).astype(np.float32) + ((t_hi == 4) | (t_hi == 5)).astype(np.float32))

        # Use bicubic-upsampled 512x512 biome grids + fast bilinear sampling -> silky smooth & 4x faster!
        wood = np.clip(_sample_grid_fast(upsample_bicubic(wood_g, 512), fx * 2.0, fz * 2.0), 0.0, 1.0)
        fx_w = np.clip((wx + n_warp_x * 0.35) / CELL_M - 0.5, 0.0, 254.99)
        fz_w = np.clip((wz + n_warp_z * 0.35) / CELL_M - 0.5, 0.0, 254.99)
        wat = np.clip(_sample_grid_fast(upsample_bicubic(wat_g, 512), fx_w * 2.0, fz_w * 2.0), 0.0, 1.0)
        fld_lt = np.clip(_sample_grid_fast(upsample_bicubic(fld_lt_g, 512), fx * 2.0, fz * 2.0), 0.0, 1.0)
        fld_dk = np.clip(_sample_grid_fast(upsample_bicubic(fld_dk_g, 512), fx * 2.0, fz * 2.0), 0.0, 1.0)
        dkg = np.clip(_sample_grid_fast(upsample_bicubic(dkg_g, 512), fx * 2.0, fz * 2.0), 0.0, 1.0)
        rock = np.clip(_sample_grid_fast(upsample_bicubic(rock_g, 512), fx * 2.0, fz * 2.0), 0.0, 1.0)

        h_interp = _sample_grid_fast(upsample_bicubic(raw["height"], 512), fx_clean * 2.0, fz_clean * 2.0)
        h_span = max(1.0, raw["h_max"] - raw["h_min"])
        elev = np.clip((h_interp - raw["h_min"]) / h_span, 0.0, 1.0)

        # Multi-scale smooth organic surface detail (adds crisp 3.5m meadow/soil detail up close!)
        m_macro = _world_value_noise(wx, wz, 220.0, 301)
        m_mid = _world_value_noise(wx, wz, 55.0, 302)
        m_fine = _world_value_noise(wx, wz, 14.0, 303)
        m_per_px = max(0.5, (x1 - x0) / N)
        m_micro = _world_value_noise(wx, wz, 3.8, 304) if m_per_px < 4.5 else 0.0

        # Blend real m1.cat PCX texture softly where available (dual-scale so it never looks like stretched 1998 texels)
        def sample_pcx(tid: int, fb: tuple[float, float, float]) -> np.ndarray:
            if tid not in tex:
                return np.broadcast_to(np.array(fb, dtype=np.float32), (N, N, 3)).copy()
            arr = tex[tid]
            u1 = ((wx % 260.0) / 260.0 * 255.0).astype(np.int32) & 255
            v1 = ((wz % 260.0) / 260.0 * 255.0).astype(np.int32) & 255
            u2 = (((wx + 73.0) % 92.0) / 92.0 * 255.0).astype(np.int32) & 255
            v2 = (((wz + 41.0) % 92.0) / 92.0 * 255.0).astype(np.int32) & 255
            # Blend 55% smooth biome mean + 30% macro PCX + 15% fine PCX -> crisp & organic!
            mean_c = arr.reshape(-1, 3).mean(axis=0).astype(np.float32)
            return mean_c * 0.52 + arr[v1, u1].astype(np.float32) * 0.32 + arr[v2, u2].astype(np.float32) * 0.16

        if is_sat:
            if desert:
                c_grass = np.array([178, 154, 112], dtype=np.float32) + m_macro[..., None] * 10.0 + m_mid[..., None] * 5.0
                c_dkg = np.array([154, 132, 94], dtype=np.float32)
                c_flt = np.array([196, 174, 128], dtype=np.float32)
                c_fdk = np.array([148, 126, 86], dtype=np.float32)
                c_rock = np.array([142, 120, 92], dtype=np.float32)
                c_forest = np.array([62, 82, 46], dtype=np.float32)
                c_w_sh = np.array([68, 134, 154], dtype=np.float32)
                c_w_dp = np.array([26, 78, 118], dtype=np.float32)
            else:
                # Lush true-color Google Earth Central Europe satellite palette
                c_grass = np.array([92, 114, 64], dtype=np.float32) + (m_macro * 9.0 + m_mid * 6.0 + m_fine * 4.5 + m_micro * 4.5)[..., None]
                c_dkg = np.array([72, 95, 50], dtype=np.float32)
                c_flt = np.array([152, 138, 86], dtype=np.float32)
                c_fdk = np.array([104, 92, 62], dtype=np.float32)
                c_rock = np.array([136, 126, 102], dtype=np.float32)
                c_forest = np.array([38, 62, 34], dtype=np.float32)
                c_w_sh = np.array([54, 114, 140], dtype=np.float32)
                c_w_dp = np.array([24, 68, 108], dtype=np.float32)
            out = c_grass
            out = lerp_rgb(out, c_dkg + m_mid[..., None] * 4.0, np.clip(dkg * 1.15, 0.0, 1.0))
        else:
            # 12:00 Day: anchored to the real m1.cat PCX ground textures!
            out = sample_pcx(0, (108, 115, 63))
            out = lerp_rgb(out, sample_pcx(1, (102, 110, 58)), np.clip(dkg * 1.15, 0.0, 1.0))
            c_flt = sample_pcx(2, (169, 130, 86))
            c_fdk = sample_pcx(3, (133, 100, 67))
            c_rock = sample_pcx(5, (141, 121, 92))
            c_forest = sample_pcx(6, (62, 74, 44)) * 0.88
            c_w_sh = np.array([58, 108, 134], dtype=np.float32)
            c_w_dp = np.array([34, 78, 112], dtype=np.float32)
            out = out + (m_macro * 6.0 + m_mid * 3.5)[..., None]

        # Realistic agricultural crop parcels & plow rows inside farmland masks
        parcel_ang = 0.22
        rx = wx * math.cos(parcel_ang) - wz * math.sin(parcel_ang)
        rz = wx * math.sin(parcel_ang) + wz * math.cos(parcel_ang)
        px_id = np.floor(rx / 240.0).astype(np.int64)
        pz_id = np.floor(rz / 180.0).astype(np.int64)
        parcel_h = (((px_id * 1103515245 + pz_id * 12345) & 0xFFFF).astype(np.float32) / 65535.0) - 0.5
        plow = np.sin(rx * (2.0 * math.pi / 18.0)) * 3.5
        fld_tint = (parcel_h * 18.0 + plow)[..., None]
        out = lerp_rgb(out, c_flt + fld_tint, np.clip(fld_lt * 1.15, 0.0, 0.92))
        out = lerp_rgb(out, c_fdk + fld_tint * 0.8, np.clip(fld_dk * 1.15, 0.0, 0.92))
        out = lerp_rgb(out, c_rock + m_mid[..., None] * 6.0, np.clip(rock * 1.1, 0.0, 0.85))
        # Subtle highland sun-baked elevation shift
        out = lerp_rgb(out, out * np.array([1.08, 1.04, 0.96], dtype=np.float32) + 8.0, np.clip((elev - 0.55) * 1.3, 0.0, 0.5))

        # Organic dense forest canopies with individual shaded tree-crown domes!
        f_mask = np.clip((wood - 0.16 + m_mid * 0.12) * 2.4, 0.0, 1.0)
        if f_mask.max() > 0.01:
            # Two-layer world-locked crown domes (~22 m & ~11 m tree canopies)
            cr1 = _world_value_noise(wx, wz, 22.0, 501)
            cr2 = _world_value_noise(wx, wz, 10.5, 502)
            # Crown directional lighting (12:00 noon slightly NW-lit crown tops + dark crevices between trees)
            cr_off = _world_value_noise(wx - 4.5, wz - 5.5, 22.0, 501)
            crown_lit = np.clip((cr1 - cr_off) * 1.6 + cr1 * 0.45 + cr2 * 0.35, -0.7, 0.8)
            canopy = c_forest * (0.84 + crown_lit[..., None] * 0.38)
            # Soft cast shadow halo just SE of forest edge
            f_edge_sh = np.clip((_sample_grid_fast(upsample_bicubic(wood_g, 512), np.clip((wx - 22.0 + n_warp_x) / CELL_M - 0.5, 0, 254.99) * 2.0,
                                                   np.clip((wz - 26.0 + n_warp_z) / CELL_M - 0.5, 0, 254.99) * 2.0) - 0.25) * 2.2, 0.0, 1.0)
            out = lerp_rgb(out, out * 0.72, np.clip(f_edge_sh - f_mask, 0.0, 1.0) * 0.45)
            out = lerp_rgb(out, canopy, f_mask * 0.96)

        # Crisp smooth shoreline water with shallow rim & soft ripple glint
        wat_soft = np.clip((wat - 0.28) / 0.12, 0.0, 1.0)
        if wat_soft.max() > 0.01:
            depth_t = np.clip((wat - 0.30) / 0.52, 0.0, 1.0)
            w_col = lerp_rgb(c_w_sh, c_w_dp, depth_t) + m_fine[..., None] * 2.5
            # Soft dark riverbank right at shoreline transition
            bank = np.clip(1.0 - np.abs(wat - 0.30) / 0.08, 0.0, 1.0)
            out = lerp_rgb(out, out * 0.72, bank * 0.45)
            out = lerp_rgb(out, w_col, wat_soft)

        # Smooth Lambertian terrain hillshade (true surface normals, zero stair-stepping!)
        gy, gx = np.gradient(h_interp)
        m_per_px = max(0.5, (x1 - x0) / N)
        # Normalize gradients to world rise/run (height units ~= 0.25m)
        nx = -(gx * 0.25) / m_per_px
        nz = -(gy * 0.25) / m_per_px
        ny = np.ones_like(nx)
        inv_l = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz)
        # 12:00 high sun (slight NW angle for depth perception)
        lx_s, ly_s, lz_s = (-0.32, 0.90, -0.30) if not is_sat else (-0.42, 0.83, -0.37)
        ndotl = (nx * lx_s + ny * ly_s + nz * lz_s) * inv_l
        shade = np.clip((ndotl - ly_s) * (155.0 if is_sat else 115.0), -26.0, 26.0)
        out = out + np.where(wat_soft > 0.5, 0.0, shade)[..., None]

        rgb = np.clip(out, 0, 255).astype(np.uint8)
        buf = io.BytesIO()
        Image.fromarray(rgb, mode="RGB").save(buf, format="PNG", compress_level=1)
        return buf.getvalue()

    def render_layer(self, world: str, style: str) -> bytes:
        style = style.lower()
        if style not in {"daylight", "satellite", "topo", "classic", "height"}:
            style = "daylight"
        key = (world.lower(), style)
        with self.lock:
            if key in self.layer_cache:
                return self.layer_cache[key]

        raw = self.load_raw(world)
        N = 2048 if style in {"daylight", "satellite"} else 1536
        h_sm = raw["height"].copy()
        for _ in range(2):
            hp = np.pad(h_sm, 1, mode="edge")
            h_sm = (
                hp[:-2, :-2] + 2 * hp[:-2, 1:-1] + hp[:-2, 2:]
                + 2 * hp[1:-1, :-2] + 4 * hp[1:-1, 1:-1] + 2 * hp[1:-1, 2:]
                + hp[2:, :-2] + 2 * hp[2:, 1:-1] + hp[2:, 2:]
            ) / 16.0

        h_raw = raw["height"]
        h = upsample_bicubic(h_sm, N)
        h_min, h_max = float(h_raw.min()), float(h_raw.max())
        h_span = max(1.0, h_max - h_min)
        elev = np.clip((h - h_min) / h_span, 0.0, 1.0)

        t_lo = raw["t_lo"]
        t_hi = raw["t_hi"]
        wood_g = 0.5 * ((t_lo == 6).astype(np.float32) + (t_hi == 6).astype(np.float32)
                        + 0.65 * ((t_lo == 14).astype(np.float32) + (t_hi == 14).astype(np.float32)))
        wat_g = 0.5 * ((t_lo == 7).astype(np.float32) + (t_hi == 7).astype(np.float32))
        fld_lt_g = 0.5 * ((t_lo == 2).astype(np.float32) + (t_hi == 2).astype(np.float32))
        fld_dk_g = 0.5 * ((t_lo == 3).astype(np.float32) + (t_hi == 3).astype(np.float32))
        rock_g = 0.5 * (((t_lo == 4) | (t_lo == 5)).astype(np.float32) + ((t_hi == 4) | (t_hi == 5)).astype(np.float32))
        dkgrass_g = 0.5 * ((t_lo == 1).astype(np.float32) + (t_hi == 1).astype(np.float32))
        tree_g = (raw["treerun"] > 0).astype(np.float32)

        # Smooth multi-octave fBm (zero single-pixel digital static!)
        fbm_macro = smooth_fbm(N, 199801, ((64, 0.6), (192, 0.4)))
        fbm_detail = smooth_fbm(N, 199802, ((192, 0.5), (512, 0.5)))

        # Domain-warp biome masks slightly so 750 m squares become organic Google Earth shapes!
        if style in {"daylight", "satellite"}:
            lin = np.linspace(0.0, 510.0, N, dtype=np.float32)
            gx_i, gz_i = np.meshgrid(lin, lin)
            wx_d = smooth_fbm(N, 199803, ((64, 0.7), (160, 0.3))) * 1.10
            wz_d = smooth_fbm(N, 199804, ((64, 0.7), (160, 0.3))) * 1.10
            fx = np.clip(gx_i + wx_d, 0.0, 510.99)
            fz = np.clip(gz_i + wz_d, 0.0, 510.99)
            wood = np.clip(_sample_grid_fast(upsample_bicubic(wood_g, 512), fx, fz), 0.0, 1.0)
            wat = np.clip(_sample_grid_fast(upsample_bicubic(wat_g, 512), np.clip(gx_i + wx_d * 0.3, 0, 510.99), np.clip(gz_i + wz_d * 0.3, 0, 510.99)), 0.0, 1.0)
            fld_lt = np.clip(_sample_grid_fast(upsample_bicubic(fld_lt_g, 512), fx, fz), 0.0, 1.0)
            fld_dk = np.clip(_sample_grid_fast(upsample_bicubic(fld_dk_g, 512), fx, fz), 0.0, 1.0)
            rock = np.clip(_sample_grid_fast(upsample_bicubic(rock_g, 512), fx, fz), 0.0, 1.0)
            dkgrass = np.clip(_sample_grid_fast(upsample_bicubic(dkgrass_g, 512), fx, fz), 0.0, 1.0)
            tree_line = np.clip(upsample_bicubic(tree_g, N), 0.0, 1.0)
        else:
            wood = np.clip(upsample_bicubic(wood_g, N), 0.0, 1.0)
            wat = np.clip(upsample_bicubic(wat_g, N), 0.0, 1.0)
            fld_lt = np.clip(upsample_bicubic(fld_lt_g, N), 0.0, 1.0)
            fld_dk = np.clip(upsample_bicubic(fld_dk_g, N), 0.0, 1.0)
            rock = np.clip(upsample_bicubic(rock_g, N), 0.0, 1.0)
            dkgrass = np.clip(upsample_bicubic(dkgrass_g, N), 0.0, 1.0)
            tree_line = np.clip(upsample_bicubic(tree_g, N), 0.0, 1.0)

        # True smooth surface-normal lighting from bicubic height
        gy, gx = np.gradient(h)
        slope_nw = np.clip(-(gx * 0.72 + gy * 0.72) * (10.5 / max(1.0, h_span / 120.0)), -1.0, 1.0)
        slope_mag = np.sqrt(gx * gx + gy * gy)
        desert = raw["desert"]

        if style == "height":
            g = np.clip(elev * 230.0 + slope_nw * 24.0 + 10.0, 0, 255).astype(np.uint8)
            rgb = np.stack([g, g, g], axis=-1)
        elif style in {"daylight", "satellite"}:
            is_sat = (style == "satellite")
            tex = self.load_world_textures(world)
            def tmean(tid: int, fb: tuple[float, float, float]) -> np.ndarray:
                if tid in tex:
                    return tex[tid].reshape(-1, 3).mean(axis=0).astype(np.float32)
                return np.array(fb, dtype=np.float32)

            if is_sat:
                if desert:
                    c_g0, c_g1 = np.array([178, 154, 112], np.float32), np.array([154, 132, 94], np.float32)
                    c_fl, c_fd = np.array([196, 174, 128], np.float32), np.array([148, 126, 86], np.float32)
                    c_rk, c_wd = np.array([142, 120, 92], np.float32), np.array([62, 82, 46], np.float32)
                    c_ws, c_wdp = np.array([68, 134, 154], np.float32), np.array([26, 78, 118], np.float32)
                else:
                    c_g0, c_g1 = np.array([92, 114, 64], np.float32), np.array([72, 95, 50], np.float32)
                    c_fl, c_fd = np.array([150, 136, 86], np.float32), np.array([104, 92, 62], np.float32)
                    c_rk, c_wd = np.array([136, 126, 102], np.float32), np.array([38, 62, 34], np.float32)
                    c_ws, c_wdp = np.array([54, 114, 140], np.float32), np.array([24, 68, 108], np.float32)
            else:
                c_g0, c_g1 = tmean(0, (108, 115, 63)), tmean(1, (102, 110, 58))
                c_fl, c_fd = tmean(2, (169, 130, 86)), tmean(3, (133, 100, 67))
                c_rk, c_wd = tmean(5, (141, 121, 92)), tmean(6, (62, 74, 44)) * 0.86
                c_ws = np.array([58, 108, 134], np.float32)
                c_wdp = np.array([34, 78, 112], np.float32)

            rgb = np.broadcast_to(c_g0, (N, N, 3)).copy()
            rgb += fbm_macro[..., None] * 7.5 + fbm_detail[..., None] * 4.5
            rgb = lerp_rgb(rgb, c_g1 + fbm_detail[..., None] * 3.5, np.clip(dkgrass * 1.15, 0.0, 1.0))

            # Subtle organic agricultural field parcels (looks like real aerial farmland)
            yy, xx = np.indices((N, N), dtype=np.float32)
            rx = xx * 0.97 - yy * 0.24
            rz = xx * 0.24 + yy * 0.97
            pid = (np.floor(rx / 10.0).astype(np.int32) * 37 + np.floor(rz / 8.0).astype(np.int32) * 17) & 31
            p_var = ((pid.astype(np.float32) / 31.0) - 0.5) * 14.0
            rgb = lerp_rgb(rgb, c_fl + p_var[..., None], np.clip(fld_lt * 1.15, 0.0, 0.90))
            rgb = lerp_rgb(rgb, c_fd + p_var[..., None] * 0.8, np.clip(fld_dk * 1.15, 0.0, 0.90))
            rgb = lerp_rgb(rgb, c_rk + fbm_detail[..., None] * 5.0, np.clip(rock * 1.1, 0.0, 0.82))
            # Subtle warm highland elevation tint
            rgb = lerp_rgb(rgb, rgb * np.array([1.08, 1.03, 0.94], np.float32) + 9.0, np.clip((elev - 0.54) * 1.35, 0.0, 0.52))

            # Lush smooth forest canopies with subtle crown clusters (zero single-pixel static!)
            w_mask = np.clip((wood - 0.16 + fbm_detail * 0.10) * 2.4, 0.0, 1.0)
            crown = np.clip(fbm_detail * 0.22 + fbm_macro * 0.10, -0.25, 0.28)[..., None]
            rgb = lerp_rgb(rgb, c_wd * (0.92 + crown), w_mask * 0.95)
            h_mask = np.clip((tree_line - 0.35) * 1.6, 0.0, 1.0)
            rgb = lerp_rgb(rgb, c_wd * 0.65, h_mask * 0.26)

            # Anti-aliased shorelines + sky-lit deep water
            wat_soft = np.clip((wat - 0.27) / 0.12, 0.0, 1.0)
            depth_t = np.clip((wat - 0.29) / 0.52, 0.0, 1.0)
            w_col = lerp_rgb(c_ws, c_wdp, depth_t) + fbm_detail[..., None] * 2.0
            bank = np.clip(1.0 - np.abs(wat - 0.29) / 0.08, 0.0, 1.0)
            rgb = lerp_rgb(rgb, rgb * 0.72, bank * 0.42)
            rgb = lerp_rgb(rgb, w_col, wat_soft)

            # Smooth Lambertian hillshade (silky rolling hills!)
            sun_gain = 26.0 if is_sat else 20.0
            noon_sun = np.clip(-(gx * (0.48 if is_sat else 0.32) + gy * (0.56 if is_sat else 0.42)) * (9.5 / max(1.0, h_span / 120.0)), -1.0, 1.0)
            shade = np.where(wat_soft > 0.5, 0.0, noon_sun * sun_gain + elev * 8.0 - 3.0)
            rgb = np.clip(rgb + shade[..., None], 0, 255).astype(np.uint8)
        elif style == "topo":
            c_land = np.array([234, 228, 206], dtype=np.float32) if not desert else np.array([236, 222, 192], dtype=np.float32)
            c_high = np.array([210, 195, 160], dtype=np.float32)
            c_wood = np.array([170, 202, 152], dtype=np.float32)
            c_wat = np.array([124, 184, 214], dtype=np.float32)
            c_cont = np.array([126, 98, 68], dtype=np.float32)

            rgb = lerp_rgb(c_land, c_high, elev * 0.75)
            rgb = lerp_rgb(rgb, c_wood, np.clip((wood - 0.20) * 1.9, 0.0, 0.85))
            rgb = rgb + slope_nw[..., None] * 18.0
            # Contour lines (16 intermediate, bold every 4th).
            step = max(12.0, h_span / 18.0)
            cpos = h / step
            cfrac = np.abs(cpos - np.round(cpos))
            lw = np.clip(0.055 * (slope_mag / max(0.05, step) + 0.35), 0.02, 0.14)
            is_c = cfrac < lw
            is_idx = is_c & ((np.round(cpos).astype(np.int32) % 4) == 0)
            rgb = lerp_rgb(rgb, c_cont, np.where(is_idx, 0.58, np.where(is_c, 0.26, 0.0)))
            is_wat = wat > 0.28
            rgb = np.where(is_wat[..., None], c_wat + np.where(wat < 0.55, -24.0, 0.0)[..., None], rgb)
            rgb = np.clip(rgb, 0, 255).astype(np.uint8)

        else:  # classic 1998 M1TP2 theater look
            tile_cols = np.array([
                [91, 100, 63], [71, 81, 50], [116, 110, 70], [88, 85, 53],
                [138, 126, 87], [124, 106, 75], [40, 62, 33], [35, 128, 236],
            ], dtype=np.float32)
            base_g = 0.5 * (tile_cols[np.minimum(t_lo, 5)] + tile_cols[np.minimum(t_hi, 5)])
            rgb = np.stack([upsample_bilinear(base_g[..., c], N) for c in range(3)], axis=-1)
            rgb = lerp_rgb(rgb, np.array([178, 160, 116], dtype=np.float32), np.clip((elev - 0.44) * 1.4, 0.0, 0.72))
            yy, xx = np.indices((N, N))
            bayer = np.array([[0.12, 0.62], [0.87, 0.37]], dtype=np.float32)[yy & 1, xx & 1]
            w_amt = np.clip((wood - 0.22) * 2.2 + fbm_detail * 0.08, 0.0, 1.0)
            dark_dot = w_amt > bayer
            f_col = np.where(dark_dot[..., None], np.array([27, 46, 22], dtype=np.float32), np.array([54, 77, 42], dtype=np.float32))
            rgb = lerp_rgb(rgb, f_col, np.clip(w_amt * 1.25, 0.0, 0.92))
            rgb = rgb + slope_nw[..., None] * 30.0 + fbm_detail[..., None] * 3.5
            is_wat = wat > 0.26
            w_col = np.array([35, 128, 236], dtype=np.float32) + np.where(wat < 0.62, -42.0, 0.0)[..., None]
            rgb = np.where(is_wat[..., None], w_col, rgb)
            rgb = np.clip(rgb, 0, 255).astype(np.uint8)

        buf = io.BytesIO()
        Image.fromarray(rgb, mode="RGB").save(buf, format="PNG", optimize=False, compress_level=3)
        png_bytes = buf.getvalue()
        with self.lock:
            self.layer_cache[key] = png_bytes
        return png_bytes

    @staticmethod
    def fieldwork_line(item: dict[str, Any]) -> str:
        def coord(key: str) -> int:
            v = round(float(item[key]))
            if not 0 <= v <= WORLD_MAX_M:
                raise ValueError("Fieldwork outside theater")
            return v

        x, z = coord("x"), coord("z")
        if item["kind"] == "net":
            angle = round(float(item["angle"])) % 360
            return f"NET {x} {z} {angle}"
        if item["kind"] == "revet":
            return f"REVET {x} {z} {round(float(item['angle'])) % 360}"
        if item["kind"] == "trench":
            x2, z2 = coord("x2"), coord("z2")
            if not 4 <= math.hypot(x2 - x, z2 - z) <= 500:
                raise ValueError("Trench length must be 4 to 500 m")
            return f"TRENCH {x} {z} {x2} {z2}"
        raise ValueError("Unknown fieldwork type")

    def load_fieldworks(self, world: str) -> list[dict[str, Any]]:
        path = self.resolve_mod_dir(world) / "fieldworks.txt"
        works = []
        if not path.is_file():
            return works
        for num, line in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), 1):
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            parts = line.split()
            keys = {"TRENCH": ("x", "z", "x2", "z2"), "NET": ("x", "z", "angle"),
                    "REVET": ("x", "z", "angle")}.get(parts[0])
            if not keys or len(parts) != len(keys) + 1:
                raise ValueError(f"Invalid fieldwork at {path} line {num}")
            item = dict(zip(keys, map(int, parts[1:])))
            item["kind"] = parts[0].lower()
            self.fieldwork_line(item)
            works.append(item)
        return works

    def save_world(self, world: str, towns: list[dict[str, Any]], roads: list[dict[str, Any]],
                   landmarks: list[dict[str, Any]],
                   fieldworks: list[dict[str, Any]] | None = None) -> dict[str, Any]:
        # Older clients omit this key. Preserve any existing placements.
        records = None if fieldworks is None else [self.fieldwork_line(f) for f in fieldworks]
        mdir = self.resolve_mod_dir(world, create=True)
        stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S-%f")
        backup_dir = self.game_dir / "mods" / self.mod_name / "_backups" / f"{world}-{stamp}"

        obj_path = mdir / "objects.txt"
        lm_path = mdir / "landmarks.txt"
        fw_path = mdir / "fieldworks.txt"
        if obj_path.exists() or lm_path.exists() or fw_path.exists():
            backup_dir.mkdir(parents=True, exist_ok=True)
            if fw_path.exists():
                (backup_dir / "fieldworks.txt").write_bytes(fw_path.read_bytes())
            if obj_path.exists():
                (backup_dir / "objects.txt").write_bytes(obj_path.read_bytes())
            if lm_path.exists():
                (backup_dir / "landmarks.txt").write_bytes(lm_path.read_bytes())

        # Ensure mod.txt exists so VFS describes the mod cleanly.
        mod_txt = self.game_dir / "mods" / self.mod_name / "mod.txt"
        if not mod_txt.exists():
            mod_txt.write_text(
                f"Name: {self.mod_name}\n"
                "Description: Populated worlds & custom Map Studio objects/landmarks\n",
                encoding="utf-8",
            )

        lines = [
            f"// Edited via M1TP2 Map Studio on {stamp}",
            "// Format: ROAD <type> <x1> <z1> <x2> <z2> | TOWN <type> <x> <z>",
        ]
        clean_roads = 0
        for r in roads:
            tp = int(r.get("type", 1))
            x1, z1 = int(round(r["x1"])), int(round(r["z1"]))
            x2, z2 = int(round(r["x2"])), int(round(r["z2"]))
            if x1 == x2 and z1 == z2:
                continue
            if not all(0 <= v <= WORLD_MAX_M for v in (x1, z1, x2, z2)):
                continue
            lines.append(f"ROAD {tp} {x1} {z1} {x2} {z2}")
            clean_roads += 1

        clean_towns = 0
        for t in towns:
            tp = int(t.get("type", 3))
            x, z = int(round(t["x"])), int(round(t["z"]))
            if not (0 <= x <= WORLD_MAX_M and 0 <= z <= WORLD_MAX_M):
                continue
            lines.append(f"TOWN {tp} {x} {z}")
            clean_towns += 1

        obj_path.write_text("\n".join(lines) + "\n", encoding="utf-8")

        lm_lines = [
            f"# M1TP2 Dynamic Campaign Landmarks & Major Cities — {world}",
            "# Format: tier|kind|gx|gz|name|bonus",
            "# tier: 1 = Notable Landmark, 2 = Key City / Hub, 3 = Major City",
            "# Edit visually anytime with:  python tools/map_studio.py",
        ]
        clean_lms = 0
        for lm in landmarks:
            tier = max(1, min(3, int(lm.get("tier", 1))))
            kind = str(lm.get("kind", "city")).replace("|", " ").strip() or "city"
            gx = max(0, min(1920, int(round(lm["gx"]))))
            gz = max(0, min(1920, int(round(lm["gz"]))))
            name = str(lm.get("name", "")).replace("|", " ").strip()
            bonus = str(lm.get("bonus", "")).replace("|", " ").strip()
            if not name:
                continue
            lm_lines.append(f"{tier}|{kind}|{gx}|{gz}|{name}|{bonus}")
            clean_lms += 1

        lm_path.write_text("\n".join(lm_lines) + "\n", encoding="utf-8")

        if records is not None and (records or fw_path.exists()):
            header = "# TRENCH x z x2 z2 | NET x z angle | REVET x z facing (metres, degrees clockwise from east)"
            fw_path.write_text("\n".join([header, *records]) + "\n", encoding="ascii")

        return {
            "ok": True,
            "savedFieldworks": len(records or []),
            "objectsPath": str(obj_path),
            "landmarksPath": str(lm_path),
            "backupDir": str(backup_dir) if backup_dir.exists() else "",
            "savedRoads": clean_roads,
            "savedTowns": clean_towns,
            "savedLandmarks": clean_lms,
        }


def make_handler(cache: WorldCache, html_path: Path):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt: str, *args: Any) -> None:
            # Keep terminal quiet except on save/errors
            pass

        def send_json(self, obj: Any, status: int = 200) -> None:
            body = json.dumps(obj).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def send_bytes(self, data: bytes, ctype: str, cache_ctrl: str = "no-store") -> None:
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", cache_ctrl)
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self) -> None:
            parsed = urlparse(self.path)
            path = parsed.path
            qs = parse_qs(parsed.query)

            if path in ("/", "/index.html"):
                self.send_bytes(html_path.read_bytes(), "text/html; charset=utf-8")
                return

            if path == "/api/worlds":
                worlds = cache.list_worlds()
                info = []
                for w in worlds:
                    towns, roads, src = cache.load_objects(w)
                    lms, _ = cache.load_landmarks(w)
                    info.append({
                        "name": w, "towns": len(towns), "roads": len(roads),
                        "landmarks": len(lms), "modActive": src.startswith("mod:"),
                    })
                self.send_json({"gameDir": str(cache.game_dir), "modName": cache.mod_name, "worlds": info})
                return

            parts = [p for p in path.split("/") if p]
            if len(parts) >= 4 and parts[0] == "api" and parts[1] == "world":
                world = parts[2]
                sub = parts[3]
                try:
                    if sub == "data":
                        raw = cache.load_raw(world)
                        towns, roads, obj_src = cache.load_objects(world)
                        lms, lm_src = cache.load_landmarks(world)
                        frontlines = cache.load_frontlines(world)
                        sectors = THEATER_SECTORS.get(world.lower(), [])
                        borders = THEATER_BORDERS.get(world.lower(), {"lines": [], "labels": []})
                        hedges = cache.get_hedgerows(world)
                        self.send_json({
                            "world": raw["name"],
                            "desert": raw["desert"],
                            "extentM": WORLD_MAX_M,
                            "hMin": raw["h_min"],
                            "hMax": raw["h_max"],
                            "borders": borders,
                            "objectsSource": obj_src,
                            "landmarksSource": lm_src,
                            "fieldworks": cache.load_fieldworks(world),
                            "towns": towns,
                            "roads": roads,
                            "landmarks": lms,
                            "sectors": sectors,
                            "frontlines": frontlines,
                            "hedgerows": hedges,
                        })
                        return
                    if sub == "layer" and len(parts) == 5 and parts[4].endswith(".png"):
                        style = parts[4][:-4]
                        png = cache.render_layer(world, style)
                        self.send_bytes(png, "image/png", cache_ctrl="public, max-age=300")
                        return
                    if sub == "region.png":
                        x0 = float(qs.get("x0", ["0"])[0])
                        z0 = float(qs.get("z0", ["0"])[0])
                        x1 = float(qs.get("x1", [str(WORLD_MAX_M)])[0])
                        z1 = float(qs.get("z1", [str(WORLD_MAX_M)])[0])
                        sz = int(float(qs.get("size", ["896"])[0]))
                        st = qs.get("style", ["daylight"])[0]
                        png = cache.render_region(world, x0, z0, x1, z1, sz, st)
                        self.send_bytes(png, "image/png", cache_ctrl="no-store")
                        return
                    if sub == "detail":
                        raw = cache.load_raw(world)
                        towns, _, _ = cache.load_objects(world)
                        x0 = float(qs.get("x0", ["0"])[0]) - 700.0
                        z0 = float(qs.get("z0", ["0"])[0]) - 700.0
                        x1 = float(qs.get("x1", [str(WORLD_MAX_M)])[0]) + 700.0
                        z1 = float(qs.get("z1", [str(WORLD_MAX_M)])[0]) + 700.0
                        out_roads: list[list[float]] = []
                        out_bldgs: list[dict[str, Any]] = []
                        out_runways: list[list[float]] = []
                        for t in towns:
                            if not (x0 <= t["x"] <= x1 and z0 <= t["z"] <= z1):
                                continue
                            lay = expand_town_layout(t["x"], t["z"], t["type"], raw["desert"])
                            out_roads.extend(lay["roads"])
                            if "runway" in lay:
                                out_runways.append(lay["runway"])
                            for b in lay["bldgs"]:
                                sp = BLDG_SPEC.get(b["id"])
                                if not sp:
                                    continue
                                w, d, h, col, kind = sp
                                out_bldgs.append({
                                    "x": round(b["x"], 1), "z": round(b["z"], 1),
                                    "deg": round(b["deg"], 1),
                                    "w": w, "d": d, "h": h, "c": col, "k": kind,
                                })
                        self.send_json({"roads": out_roads, "bldgs": out_bldgs, "runways": out_runways})
                        return
                    if sub == "sample":
                        x_m = int(float(qs.get("x", ["0"])[0]))
                        z_m = int(float(qs.get("z", ["0"])[0]))
                        self.send_json(cache.sample_point(world, x_m, z_m))
                        return
                except FileNotFoundError as e:
                    self.send_json({"error": str(e)}, status=404)
                    return
                except Exception as e:
                    self.send_json({"error": str(e)}, status=500)
                    return

            ctype, _ = mimetypes.guess_type(path)
            self.send_json({"error": "Not found"}, status=404)

        def do_POST(self) -> None:
            parsed = urlparse(self.path)
            parts = [p for p in parsed.path.split("/") if p]
            if len(parts) == 4 and parts[0] == "api" and parts[1] == "world" and parts[3] == "save":
                world = parts[2]
                length = int(self.headers.get("Content-Length", "0"))
                if length <= 0 or length > 16 * 1024 * 1024:
                    self.send_json({"error": "Invalid body length"}, status=400)
                    return
                try:
                    payload = json.loads(self.rfile.read(length).decode("utf-8"))
                    res = cache.save_world(
                        world,
                        payload.get("towns", []),
                        payload.get("roads", []),
                        payload.get("landmarks", []),
                        payload.get("fieldworks"),
                    )
                    print(f"[SAVE] {world}: {res['savedTowns']} towns, {res['savedRoads']} roads, {res['savedLandmarks']} landmarks -> {res['objectsPath']}")
                    self.send_json(res)
                except Exception as e:
                    self.send_json({"error": str(e)}, status=500)
                return
            self.send_json({"error": "Not found"}, status=404)

    return Handler


def main() -> int:
    ap = argparse.ArgumentParser(description="M1TP2 Map Studio — Google-Maps-style theater map viewer & editor")
    ap.add_argument("--game-dir", default=r"D:\GOG Games\M1 Tank Platoon II", help="Path to M1TP2 game directory")
    ap.add_argument("--mod-name", default="populated_worlds", help="Target VFS mod folder under mods/")
    ap.add_argument("--port", type=int, default=8765, help="Local HTTP port")
    ap.add_argument("--no-browser", action="store_true", help="Do not auto-open browser")
    args = ap.parse_args()

    game_dir = Path(args.game_dir)
    if not (game_dir / "World").is_dir():
        raise SystemExit(f"World directory not found under: {game_dir}")

    html_path = Path(__file__).with_name("map_studio.html")
    if not html_path.is_file():
        raise SystemExit(f"Frontend HTML missing: {html_path}")

    cache = WorldCache(game_dir, args.mod_name)
    server = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(cache, html_path))
    url = f"http://127.0.0.1:{args.port}/"
    print(f"M1TP2 Map Studio running at {url}")
    print(f"  Game Dir : {game_dir}")
    print(f"  Save Mod : mods\\{args.mod_name}\\World\\<Theater>\\")
    print(f"  REST API : {url}api/worlds  |  {url}api/world/Poland/data  |  POST {url}api/world/Poland/save")
    print("Press Ctrl+C to stop.")

    if not args.no_browser:
        threading.Timer(0.4, lambda: webbrowser.open(url)).start()

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nShutting down Map Studio.")
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

#!/usr/bin/env python3
"""
M1TP2 Map Studio — Google-Maps-style local web GUI & REST API for viewing and
editing the full 192 km x 192 km theater maps (objects.txt + landmarks.txt).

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

WORLD_MAX_M = 192000
CELL_M = 750  # 256 * 750 = 192,000 m
GRID_N = 256
DESERT_THEATERS = {"iraq", "egypt", "lybia1", "lybia2"}
FRONT_FILES = ["RED.DAT", "GREEN.DAT", "YELLOW.DAT", "BLUE.DAT"]

# Strategic sector seeds matching src/sectors.h (Poland).
POLAND_SECTORS = [
    {"name": "West Airbase",   "front": 0, "depth": 0, "kind": "airbase",  "gx": 359,  "gz": 855,  "owner": "blue",      "value": 2},
    {"name": "Torun Crossing", "front": 0, "depth": 1, "kind": "crossing", "gx": 560,  "gz": 760,  "owner": "blue",      "value": 1},
    {"name": "Bydgoszcz Hub",  "front": 0, "depth": 2, "kind": "city",     "gx": 780,  "gz": 620,  "owner": "contested", "value": 2},
    {"name": "Olsztyn Depot",  "front": 0, "depth": 3, "kind": "depot",    "gx": 1060, "gz": 420,  "owner": "red",       "value": 2},
    {"name": "East Airbase",   "front": 0, "depth": 4, "kind": "airbase",  "gx": 1315, "gz": 287,  "owner": "red",       "value": 2},
    {"name": "Poznan Staging", "front": 1, "depth": 0, "kind": "depot",    "gx": 420,  "gz": 1040, "owner": "blue",      "value": 2},
    {"name": "Konin Ridge",    "front": 1, "depth": 1, "kind": "ridge",    "gx": 650,  "gz": 990,  "owner": "blue",      "value": 1},
    {"name": "Plock Bridge",   "front": 1, "depth": 2, "kind": "crossing", "gx": 920,  "gz": 890,  "owner": "contested", "value": 2},
    {"name": "Ostroleka",      "front": 1, "depth": 3, "kind": "town",     "gx": 1220, "gz": 740,  "owner": "red",       "value": 1},
    {"name": "Bialystok HQ",   "front": 1, "depth": 4, "kind": "city",     "gx": 1520, "gz": 620,  "owner": "red",       "value": 2},
    {"name": "Wroclaw Depot",  "front": 2, "depth": 0, "kind": "depot",    "gx": 460,  "gz": 1340, "owner": "blue",      "value": 2},
    {"name": "Lodz West",      "front": 2, "depth": 1, "kind": "town",     "gx": 720,  "gz": 1260, "owner": "blue",      "value": 1},
    {"name": "Radom Road",     "front": 2, "depth": 2, "kind": "city",     "gx": 980,  "gz": 1180, "owner": "contested", "value": 2},
    {"name": "Siedlce Yard",   "front": 2, "depth": 3, "kind": "depot",    "gx": 1280, "gz": 1080, "owner": "red",       "value": 2},
    {"name": "Brest Crossing", "front": 2, "depth": 4, "kind": "crossing", "gx": 1560, "gz": 990,  "owner": "red",       "value": 2},
    {"name": "Opole Valley",   "front": 3, "depth": 0, "kind": "town",     "gx": 520,  "gz": 1600, "owner": "blue",      "value": 1},
    {"name": "Kielce Heights", "front": 3, "depth": 1, "kind": "ridge",    "gx": 780,  "gz": 1540, "owner": "blue",      "value": 1},
    {"name": "Vistula South",  "front": 3, "depth": 2, "kind": "crossing", "gx": 1040, "gz": 1460, "owner": "contested", "value": 2},
    {"name": "Lublin Depot",   "front": 3, "depth": 3, "kind": "depot",    "gx": 1300, "gz": 1380, "owner": "red",       "value": 2},
    {"name": "Chelm Sector",   "front": 3, "depth": 4, "kind": "city",     "gx": 1560, "gz": 1300, "owner": "red",       "value": 2},
]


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


class WorldCache:
    def __init__(self, game_dir: Path, mod_name: str):
        self.game_dir = game_dir
        self.mod_name = mod_name
        self.lock = threading.Lock()
        self.raw_cache: dict[str, dict[str, Any]] = {}
        self.layer_cache: dict[tuple[str, str], bytes] = {}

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

    def render_layer(self, world: str, style: str) -> bytes:
        style = style.lower()
        if style not in {"satellite", "topo", "classic", "height"}:
            style = "satellite"
        key = (world.lower(), style)
        with self.lock:
            if key in self.layer_cache:
                return self.layer_cache[key]

        raw = self.load_raw(world)
        N = 1536
        h_sm = raw["height"].copy()
        # Two light 3x3 Gaussian passes remove tile stair-stepping while keeping ridges crisp.
        for _ in range(2):
            hp = np.pad(h_sm, 1, mode="edge")
            h_sm = (
                hp[:-2, :-2] + 2 * hp[:-2, 1:-1] + hp[:-2, 2:]
                + 2 * hp[1:-1, :-2] + 4 * hp[1:-1, 1:-1] + 2 * hp[1:-1, 2:]
                + hp[2:, :-2] + 2 * hp[2:, 1:-1] + hp[2:, 2:]
            ) / 16.0

        h_raw = raw["height"]
        h = upsample_bilinear(h_sm, N)
        h_min, h_max = float(h_raw.min()), float(h_raw.max())
        h_span = max(1.0, h_max - h_min)
        elev = np.clip((h - h_min) / h_span, 0.0, 1.0)

        t_lo = raw["t_lo"]
        t_hi = raw["t_hi"]
        wood_g = 0.5 * ((t_lo == 6).astype(np.float32) + (t_hi == 6).astype(np.float32)
                        + 0.65 * ((t_lo == 14).astype(np.float32) + (t_hi == 14).astype(np.float32)))
        wat_g = 0.5 * ((t_lo == 7).astype(np.float32) + (t_hi == 7).astype(np.float32))
        field_g = 0.5 * (((t_lo == 2) | (t_lo == 3)).astype(np.float32) + ((t_hi == 2) | (t_hi == 3)).astype(np.float32))
        rock_g = 0.5 * (((t_lo == 4) | (t_lo == 5)).astype(np.float32) + ((t_hi == 4) | (t_hi == 5)).astype(np.float32))
        dkgrass_g = 0.5 * ((t_lo == 1).astype(np.float32) + (t_hi == 1).astype(np.float32))
        tree_g = (raw["treerun"] > 0).astype(np.float32)

        wood = upsample_bilinear(wood_g, N)
        wat = upsample_bilinear(wat_g, N)
        field = upsample_bilinear(field_g, N)
        rock = upsample_bilinear(rock_g, N)
        dkgrass = upsample_bilinear(dkgrass_g, N)
        tree_line = upsample_bilinear(tree_g, N)

        # Deterministic spatial noise for organic forest canopies and farmland micro-texture.
        rng = np.random.default_rng(19980615)
        n_fine = rng.standard_normal((N, N)).astype(np.float32)
        n_med = upsample_bilinear(rng.standard_normal((512, 512)).astype(np.float32), N)

        # NW directional sunlight hillshade.
        gy, gx = np.gradient(h)
        slope_nw = np.clip(-(gx * 0.72 + gy * 0.72) * (10.5 / max(1.0, h_span / 120.0)), -1.0, 1.0)
        slope_mag = np.sqrt(gx * gx + gy * gy)

        desert = raw["desert"]

        if style == "height":
            g = np.clip(elev * 230.0 + slope_nw * 24.0 + 10.0, 0, 255).astype(np.uint8)
            rgb = np.stack([g, g, g], axis=-1)
        elif style == "satellite":
            if desert:
                c_low = np.array([176, 152, 108], dtype=np.float32)
                c_mid = np.array([196, 169, 121], dtype=np.float32)
                c_high = np.array([154, 126, 92], dtype=np.float32)
                c_field = np.array([148, 134, 88], dtype=np.float32)
                c_wood = np.array([78, 92, 54], dtype=np.float32)
                c_water_deep = np.array([34, 92, 132], dtype=np.float32)
                c_water_sh = np.array([76, 136, 152], dtype=np.float32)
            else:
                # Lush Central European satellite palette (meadows, patchwork fields, dark pine canopy).
                c_low = np.array([74, 98, 56], dtype=np.float32)
                c_mid = np.array([102, 118, 70], dtype=np.float32)
                c_high = np.array([138, 126, 96], dtype=np.float32)
                c_field = np.array([138, 132, 78], dtype=np.float32)
                c_wood = np.array([36, 62, 34], dtype=np.float32)
                c_water_deep = np.array([28, 78, 122], dtype=np.float32)
                c_water_sh = np.array([58, 122, 146], dtype=np.float32)

            rgb = lerp_rgb(c_low, c_mid, np.clip(elev * 1.45, 0.0, 1.0))
            rgb = lerp_rgb(rgb, c_high, np.clip((elev - 0.56) * 2.1, 0.0, 1.0))
            rgb = lerp_rgb(rgb, rgb * 0.84, dkgrass * 0.65)

            # Subtle field patchwork pattern.
            yy, xx = np.indices((N, N))
            patch = (((xx // 14) + (yy // 18)) & 1).astype(np.float32) * 0.14 - 0.07
            rgb = lerp_rgb(rgb, c_field * (1.0 + patch[..., None]), field * 0.82)
            rgb = lerp_rgb(rgb, np.array([128, 118, 94], dtype=np.float32), rock * 0.55)

            # Organic pine canopy with textured crowns.
            w_mask = np.clip((wood - 0.18 + n_med * 0.11) * 2.1, 0.0, 1.0)
            crown_var = np.clip(n_med * 0.16 + n_fine * 0.08, -0.22, 0.22)[..., None]
            rgb = lerp_rgb(rgb, c_wood * (1.0 + crown_var), w_mask * 0.94)
            # Subtle hedgerow darkness.
            h_mask = np.clip((tree_line - 0.35) * 1.8, 0.0, 1.0)
            rgb = lerp_rgb(rgb, np.array([28, 48, 26], dtype=np.float32), h_mask * 0.32)

            # Water bodies with crisp shoreline & depth fade.
            is_wat = wat > 0.28
            shore_t = np.clip((wat - 0.28) / 0.52, 0.0, 1.0)
            w_col = lerp_rgb(c_water_sh, c_water_deep, shore_t)
            w_edge = is_wat & (wat < 0.44)
            rgb = np.where(is_wat[..., None], w_col, rgb)
            rgb = np.where(w_edge[..., None], rgb * 0.72, rgb)

            # Natural hillshade + micro grain.
            shade = np.where(is_wat, n_fine * 2.0, slope_nw * 34.0 + n_fine * 3.8 + n_med * 2.6)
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
            w_amt = np.clip((wood - 0.22) * 2.2 + n_fine * 0.08, 0.0, 1.0)
            dark_dot = w_amt > bayer
            f_col = np.where(dark_dot[..., None], np.array([27, 46, 22], dtype=np.float32), np.array([54, 77, 42], dtype=np.float32))
            rgb = lerp_rgb(rgb, f_col, np.clip(w_amt * 1.25, 0.0, 0.92))
            rgb = rgb + slope_nw[..., None] * 30.0 + n_fine[..., None] * 3.5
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

    def save_world(self, world: str, towns: list[dict[str, Any]], roads: list[dict[str, Any]],
                   landmarks: list[dict[str, Any]]) -> dict[str, Any]:
        mdir = self.resolve_mod_dir(world, create=True)
        stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S")
        backup_dir = self.game_dir / "mods" / self.mod_name / "_backups" / f"{world}-{stamp}"

        obj_path = mdir / "objects.txt"
        lm_path = mdir / "landmarks.txt"
        if obj_path.exists() or lm_path.exists():
            backup_dir.mkdir(parents=True, exist_ok=True)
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

        return {
            "ok": True,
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
                        sectors = POLAND_SECTORS if world.lower() == "poland" else []
                        hedges = cache.get_hedgerows(world)
                        self.send_json({
                            "world": raw["name"],
                            "desert": raw["desert"],
                            "extentM": WORLD_MAX_M,
                            "hMin": raw["h_min"],
                            "hMax": raw["h_max"],
                            "objectsSource": obj_src,
                            "landmarksSource": lm_src,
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

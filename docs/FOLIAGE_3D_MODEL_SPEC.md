# M1TP2 Native 3D Foliage Asset Specification

This specification defines the exact format, geometry, material, scale, and validation requirements for custom 3D tree and foliage models consumed by **M1TP2 Native** (`src/foliage_3d.cpp`, OpenGL 3.3 Core instanced renderer).

Any model-generation agent, Blender script, or artist following this spec can drop `.obj` + `.mtl` files into the asset directory and the engine will automatically load them in place of its built-in procedural fallback meshes.

---

## 1. Delivery Location & File Naming

- **Repository staging folder (copied automatically by `build.ps1`):**
  `m1tp2-native/assets/foliage/`
- **Live game install override folder (loaded directly at runtime):**
  `<GameDir>/foliage/` (e.g. `D:\GOG Games\M1 Tank Platoon II\foliage\`)

### Required & Optional Species Catalog

The engine supports **up to 2 variants per species** (`_01` required/primary, `_02` optional secondary silhouette for extra visual variety). A valid OBJ overrides its slot in all three tree styles. Missing or invalid files use the selected built-in style. The build embeds `assets/foliage/woodland.png` for styles B and C. To regenerate the atlas, run `python tools/gen_foliage_atlas.py` with Pillow and NumPy installed.

| Slot ID | Primary Filename | Optional Variant | Role / Theater | Target Height (m) | Target Canopy Diameter (m) | Max Triangles |
| :--- | :--- | :--- | :--- | :---: | :---: | :---: |
| **Pine / Conifer** | `pine_01.obj` | `pine_02.obj` | European treelines & forests (`Poland`, `Mold`, `Vlad`) | `14.0 – 17.0 m` | `5.0 – 7.5 m` | `<= 350` |
| **Broadleaf / Oak** | `oak_01.obj` | `oak_02.obj` | European treelines, forests & open copses | `12.0 – 15.0 m` | `7.5 – 10.5 m` | `<= 350` |
| **Birch / Slender** | `birch_01.obj` | `birch_02.obj` | European treelines & forest edges (lighter bark & airy crown) | `11.0 – 14.0 m` | `4.5 – 6.5 m` | `<= 300` |
| **Hedgerow Bush** | `bush_01.obj` | `bush_02.obj` | Tank-hull-height undergrowth along treelines & forest floors | `2.2 – 3.5 m` | `3.5 – 5.5 m` | `<= 160` |
| **Desert Date Palm** | `palm_01.obj` | `palm_02.obj` | Desert oases, villages & wadis (`Iraq`, `Egypt`, `Lybia`, `NTC`) | `9.0 – 12.0 m` | `5.5 – 7.0 m` | `<= 300` |
| **Cypress** | `cypress_01.obj` | `cypress_02.obj` | Mediterranean / Middle-East windbreaks & towns | `10.0 – 13.0 m` | `2.2 – 3.2 m` | `<= 220` |
| **Desert Scrub** | `scrub_01.obj` | `scrub_02.obj` | Low arid sagebrush / dry thornbush scatter on desert maps | `0.9 – 1.8 m` | `1.8 – 3.0 m` | `<= 120` |

> **Scale note:** At runtime the engine applies random per-instance variation (`scaleY` in `0.78 – 1.25`, `scaleXZ` in `0.82 – 1.22`, full `0 – 360°` yaw rotation). Author each model at the **canonical 1.0× height** listed above (in meters!).

---

## 2. File Format (Wavefront `.obj` + `.mtl`)

To keep runtime loading zero-dependency, deterministic, and fast (< 5 ms total at mission load):

- **Geometry:** Standard ASCII **Wavefront `.obj`** (`v`, `vn`, `f`, `usemtl`, `mtllib`).
  - **Triangulated faces only** (`f v1//vn1 v2//vn2 v3//vn3` or `f v1/vt1/vn1 ...`; quads are accepted and fan-triangulated, but pre-triangulated meshes are preferred).
  - **Outward-facing vertex normals (`vn`)** required on every face; counter-clockwise (CCW) front-face winding.
  - **Flat or gently faceted normals** look sharp and cohesive alongside M1TP2's 1998 tank & building 3DZ geometry (think *GHPC* / *Steel Beasts* / *Tiny Combat Arena* rather than blurry alpha-cards).
  - **No negative/relative face indices** (`f -1 ...`) if avoidable (positive 1-based indices preferred, though standard parser handles both).
- **Materials:** Companion **Wavefront `.mtl`** referenced by `mtllib <name>.mtl` (same directory).
  - **Untextured solid/faceted vertex-lit materials (`Kd r g b`) are strongly preferred** for v1! They render with zero alpha-halo artifacts, stay razor-sharp at 4× MSAA / 3440×1440 ultrawide, and integrate cleanly with per-instance color variation, directional sunlight, atmospheric fog, and Thermal FLIR shading.
  - *(Optional future/v2 texture support: `vt` UVs + `map_Kd <file>.png` are permitted to be omitted; if a model relies strictly on `Kd` material colors, it works immediately with zero texture binding overhead.)*

---

## 3. Coordinate System & Pivot Rules

| Property | Exact Requirement |
| :--- | :--- |
| **Up Axis** | **`+Y` is UP** (standard OpenGL / Wavefront OBJ convention; **NOT** Blender's default `+Z` up — export with `Forward = -Z`, `Up = +Y`!) |
| **Units** | **1.0 unit = 1.0 meter** |
| **Origin / Pivot `(0, 0, 0)`** | Centered horizontally `(X=0, Z=0)` at the **exact base of the trunk/bush** |
| **Root Skirt (Ground Embed)** | Extend the trunk base or bush bottom **`-0.35 m` to `-0.50 m` below `Y = 0`** so trees planted on steep hillside slopes never show a floating gap on the downhill side! |
| **Bounding Symmetry** | Keep canopy visual center roughly near `(X=0, Z=0)` (slight organic asymmetry ±0.5–1.0 m is great; avoid huge off-center offsets that swing wildly when rotated). |

---

## 4. Material Naming Tags (Drives Wind Sway, Tint & Thermal FLIR!)

The engine inspects each `usemtl <name>` prefix (case-insensitive) to assign **per-vertex shader behavior** automatically:

| Material Prefix | Example Names | Wind Sway | Per-Instance Hue/Val Variation | Thermal (TIS/FLIR) Signature |
| :--- | :--- | :---: | :---: | :--- |
| `bark*` / `trunk*` / `wood*` | `bark_dark`, `bark_birch`, `trunk_palm` | **Minimal** (base `0.0`, top of trunk `~0.15`) | Subtle brightness only (`±8%`) | **Warmer** solid wood signature (darker/brighter contrast vs cool air) |
| `foliage*` / `leaf*` / `needle*` / `frond*` / `canopy*` / `bush*` | `foliage_pine_dark`, `foliage_pine_top`, `foliage_oak_mid`, `frond_palm` | **Full** (scales smoothly with vertex height `Y / maxY`) | **Rich natural variation** (olive/forest/pine/sage shifts across instances) | **Cooler** textured foliage contrast (distinct from hot armored vehicles!) |
| `shadow*` / `base*` | `base_moss`, `base_dirt` | **None (`0.0`)** | None | Ambient ground temperature |

### Multi-Tone Canopy Tip (Highly Recommended!)
Because the engine uses material `Kd` colors + directional sunlight + hemisphere ambient shading, using **2 to 3 slightly different `Kd` materials per tree** makes low-poly 3D trees look **dramatically** richer without needing textures:
- **`pine_01`:** `bark_pine` `(0.26, 0.18, 0.12)`, `foliage_pine_deep` `(0.11, 0.22, 0.11)` on lower/inner boughs, `foliage_pine_mid` `(0.16, 0.29, 0.14)` on mid boughs, `foliage_pine_sun` `(0.21, 0.35, 0.16)` on upper sunlit crown tips.
- **`oak_01`:** `bark_oak` `(0.29, 0.21, 0.14)`, `foliage_oak_shadow` `(0.15, 0.27, 0.11)`, `foliage_oak_mid` `(0.22, 0.36, 0.14)`, `foliage_oak_sun` `(0.29, 0.42, 0.16)`.
- **`birch_01`:** `bark_birch` `(0.72, 0.70, 0.65)` with dark bands `bark_birch_knot` `(0.22, 0.20, 0.18)`, `foliage_birch_mid` `(0.26, 0.42, 0.15)`, `foliage_birch_sun` `(0.36, 0.48, 0.18)`.
- **`bush_01`:** `bark_twig` `(0.24, 0.18, 0.12)` (optional inner core), `foliage_bush_low` `(0.13, 0.24, 0.10)`, `foliage_bush_top` `(0.20, 0.33, 0.13)`.
- **`palm_01`:** `bark_palm` `(0.38, 0.30, 0.21)`, `foliage_frond_dark` `(0.21, 0.34, 0.15)`, `foliage_frond_sun` `(0.30, 0.43, 0.18)`.
- **`cypress_01`:** `bark_cypress` `(0.28, 0.21, 0.15)`, `foliage_cypress_deep` `(0.11, 0.23, 0.12)`, `foliage_cypress_top` `(0.17, 0.30, 0.14)`.
- **`scrub_01`:** `bark_dry` `(0.38, 0.31, 0.22)`, `foliage_scrub_dry` `(0.34, 0.35, 0.20)`, `foliage_scrub_sage` `(0.28, 0.33, 0.21)`.

> Keep linear/sRGB `Kd` values **natural and slightly desaturated** (avoid neon greens `G > 0.55`!). M1TP2's terrain palette is realistic military muted olive/tan, so muted natural greens blend seamlessly into Poland, Mold, Vlad, and Desert terrain.

---

## 5. Artistic & Gameplay Silhouette Guidelines (Tank Sim Readability)

1. **Readable from BOTH 50 m AND 3,000 m (10× GPS Sight):**
   - Avoid razor-thin branches or tiny twigs (< 0.15 m thick) that shimmer/alias at 1–3 km.
   - Use **bold, layered 3D volumes**:
     - **Pines:** Distinct stepped/tiered conical bough skirts (3–5 irregular tiered cones with slight droop and jagged bottom rims, visible trunk under the lowest skirt ~2.0–3.0 m above ground).
     - **Oaks/Broadleaves:** Sturdy trunk splitting into 2–3 thick primary boughs supporting 4–6 overlapping, organically deformed icosphere/polyhedron foliage clusters with visible air pockets between upper and lower crown.
     - **Birches:** Slender, slightly curved pale trunk with 3–4 airy, lighter-green clustered canopy puffs.
     - **Hedgerow Bushes:** Wide, grounded, overlapping irregular mounds (`2.2–3.5 m` tall) — critical for visually blocking tank-hull height (`~2.4 m`) along treelines!
     - **Palms:** Gently curved segmented trunk + 7–9 arched 3D V-folded frond blades radiating from a crown head (not flat single planes, so they read cleanly from above and below).
     - **Desert Scrub:** Low, irregular multi-tuft sagebrush clumps (`0.9–1.8 m` tall) with woody stem clusters.
2. **Closed / Solid 3D Volumes (No Paper-Thin Single-Sided Quads):**
   - Because the renderer enables backface culling (`GL_CULL_FACE`) for GPU speed and clean shadows, **every canopy lobe, cone skirt, trunk, and palm frond must be a closed solid 3D mesh (or double-walled thickness)** with consistent outward CCW normals. Never use zero-thickness single-sided planes!
3. **Tank Crush-Down Compatibility:**
   - When an armored vehicle drives over a tree/bush, the engine tilts/flattens the instance smoothly around its `(0, 0, 0)` base pivot. Keeping the trunk/base centered at `(0, 0, 0)` ensures clean toppling/crushing with zero floating pivots.

---

## 6. Automated Validation Checklist (For the Model-Generating Agent)

Before handing off `.obj` + `.mtl` files, verify every file passes all checks:

- [ ] **File pair exists:** `<name>.obj` and `<name>.mtl` (and `mtllib <name>.mtl` uses basename only, no absolute paths!).
- [ ] **Up axis is `+Y`:** `maxY` matches the target height in Section 1; `minY` is between `-0.50` and `-0.25` (root skirt below `Y = 0`).
- [ ] **Centered at base:** `|(minX + maxX) / 2| < 0.8 m` and `|(minZ + maxZ) / 2| < 0.8 m`.
- [ ] **Triangle budget respected:** `<= Max Triangles` per Section 1 table.
- [ ] **Normals present & outward CCW:** Every face has `vn` indices; zero `NaN`/`Inf` vertices or zero-length normals.
- [ ] **Closed / solid geometry:** No zero-thickness single-sided cards; looks solid from side view, 45° chase view, and straight top-down view.
- [ ] **Material naming tags:** Every `usemtl` starts with `bark*` / `trunk*` / `wood*` or `foliage*` / `leaf*` / `needle*` / `frond*` / `canopy*` / `bush*`.
- [ ] **Muted realistic palette:** No neon greens (`Kd.g <= 0.52`), realistic military terrain harmony.

### Quick Python Validation Snippet
An authoring agent can run this check on every exported `.obj`:
```python
def validate_obj(path, max_tris, min_h, max_h):
    verts, tris, mats = [], 0, set()
    with open(path) as f:
        for line in f:
            p = line.strip().split()
            if not p: continue
            if p[0] == "v": verts.append(tuple(map(float, p[1:4])))
            elif p[0] == "f": tris += len(p) - 3
            elif p[0] == "usemtl": mats.add(p[1])
    xs, ys, zs = zip(*verts)
    assert tris <= max_tris, f"{path}: {tris} tris > {max_tris}"
    assert -0.60 <= min(ys) <= -0.15, f"{path}: minY={min(ys):.2f} (need root skirt -0.50..-0.25)"
    assert min_h <= max(ys) <= max_h, f"{path}: maxY={max(ys):.2f} outside [{min_h}, {max_h}]"
    assert abs((min(xs)+max(xs))/2) < 1.0 and abs((min(zs)+max(zs))/2) < 1.0, f"{path}: off-center pivot"
    assert len(mats) >= 2, f"{path}: expected >= 2 materials (bark + foliage)"
    print(f"OK: {path} ({len(verts)} verts, {tris} tris, Y=[{min(ys):.2f}, {max(ys):.2f}], mats={sorted(mats)})")
```

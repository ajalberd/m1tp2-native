#include "foliage_3d.h"
#include "forest_cover.h"
#include "foliage_mesh.h"
#include "common.h"
#include "vehicle_trace.h"
#include "gl_loader.h"
#include "world_dynamic.h"
#include "world_lighting.h"
#include <windows.h>
#include <stb_image.h>
#include <algorithm>
#include <cmath>

namespace m1 {
namespace {
using namespace plants;
constexpr int N = 64;
constexpr float Units = 256.f;
struct Instance {
    Vec pos;
    float width, height, yaw, tint;
    float fallX = 0, fallZ = 0, fallTime = -1;
    float detail = 0;
};
bool isBrush(int slot) { return slot / 2 == Bush || slot / 2 == Scrub; }
struct Plant {
    Instance instance;
    int slot, density;
    bool scatter;
};
struct Box {
    float left, top, right, bottom;
};
struct Grove {
    float x, z, radius, topY;
};
struct Tile {
    std::vector<Plant> plants;
    std::vector<Box> avoid;
    std::vector<Grove> groves;
    // Extra woodland is resident only around the camera. Save fallen stems
    // by deterministic index so revisiting a stand won't regrow a trail.
    int detailStart = -1;
    struct Fallen {
        int index;
        float x, z, time;
    };
    std::vector<Fallen> fallen;
    void unloadDetail() {
        if (detailStart < 0) return;
        fallen.clear();
        for (int i = detailStart; i < int(plants.size()); ++i) {
            auto& a = plants[i].instance;
            if (a.fallTime >= 0) fallen.push_back({i, a.fallX, a.fallZ, a.fallTime});
        }
        plants.resize(detailStart);
        plants.shrink_to_fit();
        detailStart = -1;
    }
};
struct Vehicle {
    uintptr_t key;
    float x, z;
};
struct Landscape {
    Tile tiles[N * N];
    float x0, z0, size;
    Vehicle previous[512]{};
    uint32_t lastTick = ~0u;
    bool refreshFootprints = false;
    int total = 0;
    bool hasWoodland = false;
    TerrainQuery lookup = nullptr;
    int residentX = -1, residentZ = -1;
    int cell(float p, float origin) const { return int(std::floor((p - origin) / size)); }
    int limit(float p, float origin) const { return std::clamp(cell(p, origin), 0, N - 1); }
    void exclude(Box b) {
        for (int z = limit(b.top, z0); z <= limit(b.bottom, z0); ++z)
            for (int x = limit(b.left, x0); x <= limit(b.right, x0); ++x) tiles[z * N + x].avoid.push_back(b);
    }
    void pass(int i, uintptr_t key, float x, float z, float time, uint32_t heading) {
        Vehicle old = previous[i];
        previous[i] = {key, x, z};
        float dx = x - old.x, dz = z - old.z, dist = std::sqrt(dx * dx + dz * dz);
        // On spawn or a position jump clear only the current footprint. Never
        // draw a trail between two vehicles that happened to reuse a slot.
        bool initial = old.key != key || dist > 30.f;
        // A camera jump can bring a new stand into a parked vehicle's footprint.
        if (!initial && dist < .001f) {
            if (!refreshFootprints) return;
            initial = true;
        }
        if (initial) {
            old = previous[i];
            dist = 0;
        }
        float angle = heading * (6.28318530718f / 4294967296.f);
        float fx = initial ? -std::sin(angle) : dx / dist;
        float fz = initial ? -std::cos(angle) : dz / dist;
        // Sweep a rounded hull along the motion vector, including its nose
        // and rear. A shrub touches the hull before its root reaches a track.
        constexpr float halfLength = 3.75f, halfWidth = 1.85f, margin = 8.f;
        for (int tz = limit(std::min(z, old.z) - margin, z0); tz <= limit(std::max(z, old.z) + margin, z0); ++tz)
            for (int tx = limit(std::min(x, old.x) - margin, x0); tx <= limit(std::max(x, old.x) + margin, x0);
                 ++tx)
                for (auto& plant : tiles[tz * N + tx].plants) {
                    auto& p = plant.instance;
                    if (p.fallTime >= 0) continue;
                    float rx = p.pos.x - old.x, rz = p.pos.z - old.z;
                    float along = rx * fx + rz * fz;
                    float side = std::abs(rx * fz - rz * fx);
                    float endGap = std::max({-along - halfLength, along - dist - halfLength, 0.f});
                    float sideGap = std::max(side - halfWidth, 0.f);
                    float radius = plant.slot / 2 == Bush ? 1.9f : plant.slot / 2 == Scrub ? 1.f : .35f;
                    radius *= p.width;
                    if (endGap * endGap + sideGap * sideGap > radius * radius) continue;
                    p.fallX = fx;
                    p.fallZ = fz;
                    p.fallTime = time;
                }
    }
} world;

struct Random {
    uint32_t seed;
    float next() {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return float(seed >> 8) / 16777216.f;
    }
    float jitter(float r) { return (2 * next() - 1) * r; }
};

struct Map {
    const int *terrain, *edges, *heights;
    TerrainQuery lookup;
    bool desert;
};

// Interpolate on the same diagonal as 0x43F080, without changing its global forest flag.
float ground(const int* h, float x, float z) {
    float y = h[0] * (1 - std::max(x, z)) + h[66] * std::min(x, z);
    return (y + (x > z ? h[1] : h[65]) * std::abs(x - z)) / Units;
}

void populateTile(const Map& map, int tx, int tz, bool detail) {
    float bx = world.x0 + world.size * tx, bz = world.z0 + world.size * tz;
    int base = (tz * N + tx) * 2;
    uint32_t seed = uint32_t(bx * Units) * 2654435761u ^ uint32_t(bz * Units) * 2246822519u;
    Random rng{seed | 1u};
    auto tree = [&]() {
        float v = rng.next();
        if (map.desert) return v < .73f ? Palm : Cypress;
        return v < .4f ? Pine : v < .78f ? Oak : Birch;
    };
    Species shrub = map.desert ? Scrub : Bush;
    auto add = [&](float x, float z, Species species, int level, bool scatter, bool woods = false) {
        // Draw all random values before rejection so roads and buildings only affect local plants.
        Instance p{
            {x, 0, z}, 1.02f + rng.jitter(.2f), 1.015f + rng.jitter(.235f), rng.next() * 6.283185f, rng.jitter(1)};
        if (species == Bush && !woods && !scatter) p.width *= 1.2f;
        int slot = 2 * species + int(rng.next() > .5f);
        int ix = world.cell(x, world.x0), iz = world.cell(z, world.z0);
        if (ix < 0 || iz < 0 || ix >= N || iz >= N) return;
        int id = iz * N + ix;
        float u = (x - world.x0) / world.size - ix, v = (z - world.z0) / world.size - iz;
        int type = map.terrain[2 * id + (u > v)];
        if (woods && !IsDenseForest(type)) return;
        if (scatter && (type < 0 || type > 5)) return;
        auto& tile = world.tiles[id];
        for (const auto& b : tile.avoid)
            if (x >= b.left && x <= b.right && z >= b.top && z <= b.bottom) return;
        int t = map.lookup(int(x * Units), int(z * Units));
        if (t == 7 || t == 11 || t == 12 || type == 7) return;
        // Clear tall trees inside high-voltage powerline right-of-way cuts, leaving low scrub/brush
        if (!isBrush(slot) && WorldInfraInPowerlineCut(x, z)) return;
        p.pos.y = ground(map.heights + iz * 65 + ix, u, v);
        p.detail = detail ? 1.f : 0.f;
        tile.plants.push_back({p, slot, level, scatter});
        if (!detail) ++world.total;
    };
    if (detail) {
        // Jitter a stratified grid to fill the old gaps between isolated
        // groves. Leave occasional small glades and keep roads and sites clear.
        constexpr int cells = 68;
        float pitch = world.size / cells;
        rng.seed ^= 0x724b86a2u;
        for (int z = 0; z < cells; ++z) {
            for (int x = 0; x < cells; ++x) {
                float u = x + .5f + rng.jitter(.39f), v = z + .5f + rng.jitter(.39f);
                if (!IsDenseForest(map.terrain[base + (u > v)])) continue;
                float px = bx + u * pitch, pz = bz + v * pitch;
                float glade = std::sin(px * .041f + pz * .012f) + std::sin(pz * .047f);
                if (glade > 1.62f) continue;
                float choice = rng.next();
                int level = choice < .52f ? 0 : choice < .81f ? 1 : 2;
                add(px, pz, tree(), level, false, true);
                if (rng.next() < .46f) {
                    float dx = rng.jitter(4.f), dz = rng.jitter(4.f);
                    float sx = px + dx, sz = pz + dz;
                    if (sx >= bx && sz >= bz && sx < bx + world.size && sz < bz + world.size)
                        add(sx, sz, shrub, level, false, true);
                }
            }
        }
        return;
    }
    for (int edge = 0; edge < 2; ++edge) {
        if (!map.edges[base + edge]) continue;
        // The original wall starts and ends one eighth of a tile from each corner.
        for (int row = 0; row < 2; ++row) {
            int count = row ? 160 : 36;
            for (int i = 0; i < count; ++i) {
                float along = world.size * (.125f + .75f * (i + .5f + rng.jitter(.32f)) / count);
                float cross = (i % 2 ? 1.f : -1.f) * (row ? 1.15f : 4.f) + rng.jitter(row ? 1.f : 2.8f);
                int level = row ? (i % 6 == 1 ? 2 : i % 6 == 4 ? 1 : 0) : (i % 4 == 1 ? 2 : i % 4 == 3 ? 1 : 0);
                add(bx + (edge ? along : cross), bz + (edge ? cross : along), row ? shrub : tree(), level, false);
            }
        }
    }
    for (int half = 0; half < 2; ++half) {
        int type = map.terrain[base + half];
        bool woods = IsDenseForest(type);
        if (!woods && (type < 0 || type > 5 || rng.next() > (map.desert ? .42f : .22f))) continue;
        // Trace exposed edges clockwise in map coordinates. Offset both layers
        // into the woods so fields stay clear and adjacent triangles share no seam.
        if (woods) {
            auto border = [&](int nx, int nz, int other, float x, float z, float dx, float dz) {
                if (nx >= 0 && nz >= 0 && nx < N && nz < N &&
                    IsDenseForest(map.terrain[2 * (nz * N + nx) + other]))
                    return;
                float length = std::sqrt(dx * dx + dz * dz);
                int count = int(world.size * length / 5.f);
                for (int i = 0; i < count; ++i) {
                    float t = (i + .5f + rng.jitter(.4f)) / count;
                    float offset = ((i % 3 == 1 ? 15.f : 6.f) + rng.jitter(5.f)) / length;
                    float px = bx + (x + dx * t) * world.size, pz = bz + (z + dz * t) * world.size;
                    add(px - dz * offset, pz + dx * offset, tree(), i % 3, false, true);
                    offset = (3.f + rng.jitter(2.5f)) / length;
                    add(px - dz * offset, pz + dx * offset, shrub, (i + 1) % 3, false, true);
                }
            };
            if (half) {
                border(tx, tz - 1, 0, 0, 0, 1, 0);
                border(tx + 1, tz, 0, 1, 0, 0, 1);
                border(tx, tz, 0, 1, 1, -1, -1);
            } else {
                border(tx - 1, tz, 1, 0, 1, 0, -1);
                border(tx, tz + 1, 1, 1, 1, -1, 0);
                border(tx, tz, 1, 0, 0, 1, 1);
            }
        }
        int groups = woods ? 22 : 1;
        for (int k = 0; k < groups; ++k) {
            float u = rng.next(), v = rng.next();
            if ((u > v) != bool(half)) std::swap(u, v);
            float cx = bx + u * world.size, cz = bz + v * world.size;
            bool grove = woods || rng.next() < (map.desert ? .09f : .67f);
            int count = grove ? 8 : map.desert ? 4 : 1;
            Species main = grove ? tree() : (map.desert ? Scrub : tree());
            float sumX = 0.f, sumZ = 0.f, maxY = -1e9f;
            int placed = 0;
            int prevTotal = world.total;
            for (int j = 0; j < count; ++j) {
                float radius = j == 0 ? 0 : (woods ? 30.f : 19.f);
                float x = cx + rng.jitter(radius), z = cz + rng.jitter(radius);
                if (woods && (x < bx || z < bz || x >= bx + world.size || z >= bz + world.size ||
                              ((x - bx > z - bz) != bool(half))))
                    continue;
                Species species = j >= 6 ? shrub : (grove && j % 3 == 2 ? tree() : main);
                int before = world.total;
                add(x, z, species, j < 3 || j == 6 ? 0 : j < 5 ? 1 : 2, !woods, woods);
                if (!woods && grove && !map.desert && world.total > before) {
                    int ix = world.cell(x, world.x0), iz = world.cell(z, world.z0);
                    if (ix >= 0 && iz >= 0 && ix < N && iz < N) {
                        const auto& p = world.tiles[iz * N + ix].plants.back().instance;
                        sumX += p.pos.x;
                        sumZ += p.pos.z;
                        maxY = std::max(maxY, p.pos.y + 14.f);
                        ++placed;
                    }
                }
            }
            (void)prevTotal;
            // Record open-field temperate groves so LOS/fire-control cannot see straight through thick 3D clusters.
            if (!woods && grove && !map.desert && placed >= 4) {
                float gx = sumX / placed, gz = sumZ / placed;
                int ix = world.limit(gx, world.x0), iz = world.limit(gz, world.z0);
                world.tiles[iz * N + ix].groves.push_back({gx, gz, 14.f, maxY});
            }
        }
    }
}

// A 48 km world can contain millions of additional trees. Stream the
// detailed interiors by camera tile instead of retaining them all in 32-bit memory.
constexpr float detailRadius = 1800.f;
void updateWoodland(Vec eye) {
    if (!world.lookup || !world.hasWoodland) return;
    int cx = world.limit(eye.x, world.x0), cz = world.limit(eye.z, world.z0);
    if (world.residentX == cx && world.residentZ == cz) return;
    world.residentX = cx;
    world.residentZ = cz;
    Map map{&mem<int>(addr::g_WorldTerrainGrid), &mem<int>(addr::g_TreerunGrid), &mem<int>(addr::g_WorldHeights),
            world.lookup, false};
    int radius = int(std::ceil(detailRadius / world.size));
    for (int id = 0; id < N * N; ++id) {
        int tx = id % N, tz = id / N;
        auto& tile = world.tiles[id];
        if (std::abs(cx - tx) > radius || std::abs(cz - tz) > radius) {
            tile.unloadDetail();
            continue;
        }
        if (tile.detailStart >= 0 ||
            (!IsDenseForest(map.terrain[2 * id]) && !IsDenseForest(map.terrain[2 * id + 1])))
            continue;
        tile.detailStart = int(tile.plants.size());
        populateTile(map, tx, tz, true);
        world.refreshFootprints = true;
        for (auto f : tile.fallen) {
            if (f.index >= int(tile.plants.size())) continue;
            auto& a = tile.plants[f.index].instance;
            a.fallTime = f.time;
            a.fallX = f.x;
            a.fallZ = f.z;
        }
    }
}

void updateTrails(uint32_t tick) {
    if (tick == world.lastTick && !world.refreshFootprints) return;
    world.lastTick = tick;
    int count = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < count; ++i) {
        auto p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (p < 0x10000 || p >= 0x80000000u || mem<int>(p + 0x38) != 1) {
            world.previous[i] = {};
            continue;
        }
        world.pass(i, p, mem<int>(p + 0x40) / Units, mem<int>(p + 0x48) / Units, tick * .01f,
                   mem<uint32_t>(p + 0x4C));
    }
    world.refreshFootprints = false;
}
} // namespace

void FoliageWorldLoaded(bool desert, TerrainQuery terrain) {
    for (auto& t : world.tiles) {
        t = Tile{};
    }
    std::fill_n(world.previous, 512, Vehicle{});
    world.total = 0;
    world.lookup = nullptr;
    world.residentX = world.residentZ = -1;
    world.lastTick = ~0u;
    world.refreshFootprints = false;
    world.size = mem<int>(addr::g_WorldTileSize) / Units;
    if (world.size != 750 || !terrain) {
        LogPrintf("[FOLIAGE] Unsupported grid, retaining stock treelines\n");
        return;
    }
    world.x0 = mem<int>(addr::g_WorldOriginX) / Units;
    world.z0 = mem<int>(addr::g_WorldOriginZ) / Units;
    // Use the contiguous pool, including buildings which straddle tile/triangle boundaries.
    int buildings = std::clamp(mem<int>(addr::g_BuildingCount), 0, 3000);
    for (int i = 0; i < buildings; ++i) {
        auto b = &mem<int>(addr::g_BuildingPool + 72 * i);
        // Forest billboard bounds can span a whole diagonal tile.
        if (b[1] == 1 || b[1] == 2) continue;
        world.exclude({std::min(b[2], b[5]) / Units - 10, std::min(b[4], b[7]) / Units - 10,
                       std::max(b[2], b[5]) / Units + 10, std::max(b[4], b[7]) / Units + 10});
    }
    int towns = std::clamp(mem<int>(addr::g_TownCount), 0, 30);
    for (int i = 0; i < towns; ++i) {
        auto t = &mem<int>(addr::g_TownList + 12 * i);
        float x = t[1] / Units, z = t[2] / Units,
              r = t[0] == 1   ? 275.f
                  : t[0] == 2 ? 195.f
                  : t[0] == 3 ? 145.f
                              : 350.f;
        world.exclude({x - r, z - r, x + r, z + r});
    }
    auto types = &mem<int>(addr::g_WorldTerrainGrid);
    auto edges = &mem<int>(addr::g_TreerunGrid);
    // Single battles can bypass the director. Stock arid worlds have neither woods nor edges.
    bool hasWoods = std::any_of(types, types + 8192, IsDenseForest) ||
                    std::any_of(edges, edges + 8192, [](int v) { return v != 0; });
    world.hasWoodland = hasWoods;
    desert = desert || !hasWoods;
    world.lookup = desert ? nullptr : terrain;
    Map map{types, edges, &mem<int>(addr::g_WorldHeights), terrain, desert};
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) populateTile(map, x, z, false);
    LogPrintf("[FOLIAGE] %d base plants across 64x64 tiles (%s, all densities), %d buildings, %d sites\n",
              world.total, desert ? "arid" : "temperate", buildings, towns);
}

namespace {

constexpr auto VS = R"GLSL(
layout(location=0) in vec3 pos;
layout(location=1) in vec3 normal;
layout(location=2) in vec3 color;
layout(location=3) in vec2 material;
layout(location=4) in vec3 root;
layout(location=5) in vec4 shape;
layout(location=6) in vec3 fall;
layout(location=7) in vec2 texCoord;
layout(location=8) in float detailPlant;
flat out float detail, cardKind;
out vec2 leafUV;
uniform mat3 camera;
uniform vec3 eye, light;
uniform vec4 projection; // focal X, center X/Y, zoom
uniform vec2 clockWind;
uniform bool thermal, night, brush;
#ifdef SUN_PASS
uniform bool overhead, solidCaster;
uniform float sunWidth;
vec4 projectCaster(vec3 p) {
    return vec4((overhead ? aoCoord(p) : sunCoord(p,sunSnap,sunWidth))*2.-1.,1.);
}
#endif
out vec3 rgb, surfaceNormal;
out vec3 delta;
out float depthW;
void main() {
    leafUV=texCoord;
    detail=detailPlant;
    cardKind=material.x;
#ifdef SUN_PASS
    if(solidCaster) {
        leafUV=vec2(-1.);
        gl_Position=projectCaster(pos);
        return;
    }
#endif
    float c=cos(shape.z),s=sin(shape.z);
    mat2 yaw=mat2(c,s,-s,c);
    vec3 scale=shape.xyx;
    vec3 p=pos*scale, n=normal/scale;
    p.xz=yaw*p.xz;
    n.xz=yaw*n.xz;
    float t=fall.z<0.0?0.0:smoothstep(0.0,brush?.12:.72,clockWind.x-fall.z);
    if(brush && fall.z>=0.0) {
        // Press low plants down at first contact. Rotating a whole crown
        // sideways leaves its wide branches sticking through the vehicle.
        float compression=mix(.29,.07,t);
        p.xz+=fall.xy*max(p.y,0.)*.28*t;
        p.y*=compression;
        n.y/=compression;
    } else if(t>0.0) {
        vec3 axis=vec3(fall.y,0,-fall.x);
        float a=t*1.48;
        mat3 k=mat3(0,axis.z,0,-axis.z,0,axis.x,0,-axis.x,0);
        mat3 tilt=mat3(1)+sin(a)*k+(1.0-cos(a))*k*k;
        p=tilt*p;
        n=tilt*n;
        p.y*=1.0-.66*t;
    }
    float phase=clockWind.x*1.42+dot(root.xz,vec2(.051,.023));
    p.xz+=vec2(.16,.062)*sin(phase)*material.y*clockWind.y*(1.0-t);
    delta=(root-eye)+p;
#ifdef SUN_PASS
    gl_Position=projectCaster(delta);
    return;
#endif
    vec3 v=camera*delta;
    // The game's matrix already divides Z by zoom. Y increases down the 480-line screen.
    vec2 xy=vec2(projection.x*v.x,-512.0*v.y)+vec2(projection.y-320.,240.-projection.z)*v.z;
    // Terrain uses 256 world units/m shifted left twice. 3DZ uses
    // Q14 shifted right 12. Both divide by 32 at Glide submission.
    depthW=v.z*projection.w*32.0;
    gl_Position=vec4(xy/vec2(320,240),v.z-.2/projection.w,v.z);
    n=normalize(n);
    surfaceNormal=n;
    float diffuse=max(0.0,dot(n,normalize(sunDirection)));
    float sun=mix(.89+.07*n.y,.63+.46*diffuse+.11*n.y,directSun);
    float variation=shape.w;
    vec3 tint=material.x>1.5?vec3(1)+vec3(.22,.11,-.09)*variation:
                              vec3(1+material.x*.08*variation);
    // Cutouts already have shaded lower branches baked into the atlas.
    float base=texCoord.x>=0.?.91:.63;
    rgb=color*light*tint*sun*mix(base,1.,smoothstep(0.,1.8,pos.y));
    if(night) {
        float value=texCoord.x>=0.?.3:dot(color*tint,vec3(.21,.72,.07));
        // The stock night palette has a substantial blue ambient floor.
        // Keep that in shadow and add moonlight to sky-facing facets.
        float skyView=clamp(.5+.5*n.y,0.,1.);
        float moon=max(0.,dot(n,normalize(vec3(-.48,.7,.52))));
        vec3 ambient=vec3(.31,.30,.43)+.26*value+.11*skyView;
        rgb=light*(ambient+vec3(.30,.29,.25)*moon)*mix(.78,1.,smoothstep(0.,1.8,pos.y));
    }
    // Low plants match the stock bushes' own heat texture, a shade warmer than the ground.
    if(thermal) rgb=light*(brush?.61+.04*diffuse+.03*variation:
                           (material.x==1.0?.49:.32)+.06*diffuse+.04*variation);
}
)GLSL";

// Both light projections and the visible surface must use the same cutout.
constexpr auto cutoutFS = R"GLSL(
in vec2 leafUV;
uniform sampler2D foliageAtlas;
vec3 leafColor() {
    if(leafUV.x<0.) return vec3(1.);
    vec4 texel=texture(foliageAtlas,leafUV);
    if(texel.a<.32) discard;
    return texel.rgb/texel.a;
}
)GLSL";

constexpr auto FS = R"GLSL(
uniform bool thermal, night, brush;
in vec3 rgb, surfaceNormal;
in vec3 delta;
in float depthW;
flat in float detail, cardKind;
uniform float detailRadius;
uniform vec3 fogColor;
uniform vec4 atmosphere; // near, far, gamma, radius
out vec4 result;
void main() {
    // Compute the plane normal before any texture discard. The interpolated
    // lighting normals follow the shape of the tree, not the leaf plane.
    vec3 plane=cross(dFdx(delta),dFdy(delta));
    vec3 albedo=leafColor();
    if(thermal) albedo=vec3(brush && leafUV.x>=0.?.80+.55*min(.7,dot(albedo,vec3(.33))):1.);
    else if(night) albedo=mix(vec3(1.),albedo,.25);
    float d=length(delta);
    float radius=detail>.5?min(atmosphere.w,detailRadius):atmosphere.w;
    float coverage=smoothstep(.65,3.5,d)*(1.-smoothstep(.85*radius,radius,d));
    // Crown tops fill aerial views. At ground level they would form a shelf.
    // Feather angled sprays as they turn edge-on to avoid thin spikes.
    if(cardKind==3.) coverage*=smoothstep(.36,.65,-delta.y/max(.001,d));
    if(leafUV.x>=0. && cardKind!=3.) {
        float facing=abs(dot(normalize(plane),delta))/max(.001,d);
        coverage*=cardKind==4.?smoothstep(.36,.64,facing):smoothstep(.20,.40,facing);
    }
    if(coverage<1. && coverage<=fract(52.982*fract(dot(floor(gl_FragCoord.xy),vec2(.06711056,.00583715))))) discard;
    float fog=atmosphere.y>atmosphere.x?clamp((depthW-atmosphere.x)/(atmosphere.y-atmosphere.x),0.,1.):0.;
    vec3 c=mix(haze(illuminate(rgb*albedo,delta,normalize(surfaceNormal),false),delta),fogColor,fog);
    if(atmosphere.z>.05 && abs(atmosphere.z-1.)>.01) c=pow(max(c,vec3(0)),vec3(1./atmosphere.z));
    result=vec4(c,1);
    gl_FragDepth=log2(1.+clamp(depthW,.25,524287.))/19.;
}
)GLSL";

GLuint program = 0, vao = 0, geometry = 0, instances = 0;
lighting3d::Uniforms plantLighting;
constexpr float duskSoftness = .75f, gogglesLift = 1.3f;
GLuint atlas = 0;
void initAtlas() {
    static const char png[] =
#include "foliage_png.inc"
        ;
    int width, height, channels;
    auto pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(png), sizeof(png) - 1, &width, &height,
                                        &channels, 4);
    if (!pixels || width != 1024 || height != 2048) {
        LogPrintf("[FOLIAGE] Cannot read texture atlas, using faceted meshes\n");
        stbi_image_free(pixels);
        return;
    }
    gl::ActiveTexture(GL_TEXTURE3);
    glGenTextures(1, &atlas);
    glBindTexture(GL_TEXTURE_2D, atlas);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    stbi_image_free(pixels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl::GenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    gl::ActiveTexture(GL_TEXTURE0);
}

struct DepthMap {
    GLuint fbo = 0, depth = 0;
    int size = 0;

    void release() {
        if (fbo) gl::DeleteFramebuffers(1, &fbo);
        if (depth) glDeleteTextures(1, &depth);
        fbo = depth = 0;
    }
    void init(int dimension, bool compare) {
        size = dimension;
        glGenTextures(1, &depth);
        gl::ActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, depth);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT,
                     nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, compare ? GL_COMPARE_REF_TO_TEXTURE : GL_NONE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, compare ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, compare ? GL_LINEAR : GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
        gl::ActiveTexture(GL_TEXTURE0);
        gl::GenFramebuffers(1, &fbo);
        gl::BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        bool ok = gl::CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
        if (!ok) {
            LogPrintf("[FOLIAGE] %d px lighting framebuffer unavailable\n", size);
            release();
        }
    }
} sunlight, closelight, overhead;

struct CasterPass {
    GLuint shader = 0, solidVao = 0, solidVbo = 0;
    GLint eye, snap, wind, brush, sun, aoSnap, topDown, solid, width;
    std::vector<Vec> vertices;

    void init(const std::string& header) {
        auto fs = std::string("#version 330 core\n") + cutoutFS + "void main(){leafColor();}";
        shader = gl::BuildProgram((header + "#define SUN_PASS\n" + VS).c_str(), fs.c_str(), "WorldCasters");
        if (!shader) return;
        auto loc = [this](const char* name) { return gl::GetUniformLocation(shader, name); };
        gl::UseProgram(shader);
        gl::Uniform1i(loc("foliageAtlas"), 3);
        eye = loc("eye");
        snap = loc("sunSnap");
        wind = loc("clockWind");
        brush = loc("brush");
        sun = loc("sunDirection");
        aoSnap = loc("aoSnap");
        topDown = loc("overhead");
        solid = loc("solidCaster");
        width = loc("sunWidth");
        gl::GenVertexArrays(1, &solidVao);
        gl::BindVertexArray(solidVao);
        gl::GenBuffers(1, &solidVbo);
        gl::BindBuffer(GL_ARRAY_BUFFER, solidVbo);
        gl::EnableVertexAttribArray(0);
        gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vec), nullptr);
        gl::BindVertexArray(0);
        sunlight.init(lighting3d::shadowSize, true);
        closelight.init(lighting3d::shadowSize, true);
        overhead.init(lighting3d::aoSize, false);
    }
    void release() {
        sunlight.release();
        closelight.release();
        overhead.release();
        if (shader) gl::DeleteProgram(shader);
        if (solidVao) gl::DeleteVertexArrays(1, &solidVao);
        if (solidVbo) gl::DeleteBuffers(1, &solidVbo);
        shader = solidVao = solidVbo = 0;
    }

    // Only the top and sides are visible from the two light projections.
    void addBox(Vec base, float w, float d, float h, float c = 1, float s = 0, float taper = 1) {
        Vec v[8];
        for (int i = 0; i < 8; ++i) {
            float scale = i < 4 ? 1 : taper;
            float x = (i & 1 ? w : -w) * scale, z = (i & 2 ? d : -d) * scale;
            v[i] = {base.x + c * x + s * z, base.y + (i < 4 ? 0 : h), base.z - s * x + c * z};
        }
        constexpr int faces[] = {4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 1, 3, 7,
                                 1, 7, 5, 3, 2, 6, 3, 6, 7, 2, 0, 4, 2, 4, 6};
        for (int i : faces) vertices.push_back(v[i]);
    }

    static constexpr double Turn = 6.283185307179586 / 4294967296.;
    // Hull, turret and gun at their true size and heading. Each is a little smaller than the model:
    // the sloping plates would otherwise lie inside their own caster and shade themselves.
    void addVehicle(uint32_t p, Vec at) {
        const auto* v = shape::of(mem<int>(p + 0x74));
        if (!v || shape::aircraft(v->unit)) return;
        const double yaw = mem<uint32_t>(p + 0x4c) * Turn, turretYaw = mem<uint32_t>(p + 0x78) * Turn;
        const shape::V3 middle{at.x * Units, at.y * Units, at.z * Units};
        const auto level = shape::upright(middle, yaw);
        const auto hull = mem<int>(p + 0x50) || mem<int>(p + 0x54) ? shape::hullPose(p, middle) : level;
        addShape(v->hull, hull, .92f, .80f, .84f);
        if (!v->turret.halfWidth) return;
        shape::V3 m = hull.at;
        for (auto [axis, k] : {std::pair{hull.right, v->mount[0]}, {hull.up, v->mount[1]}, {hull.back, v->mount[2]}})
            m = {m.x + axis.x * k, m.y + axis.y * k, m.z + axis.z * k};
        const auto turret = shape::upright(m, turretYaw);
        addShape(v->turret, turret, .88f, .82f, .80f);
        const int length = shape::gunLength(v->unit);
        if (length) addShape({26, short(v->turret.front - length), v->turret.front, short(v->turret.top * .42f),
                              short(v->turret.top * .42f + 52)}, turret, 1, 1, 1);
    }
    void addShape(const shape::Box& b, const shape::Pose& at, float side, float high, float taper) {
        Vec v[8];
        for (int i = 0; i < 8; ++i) {
            const double k = i < 4 ? side : side * taper;
            const double x = (i & 1 ? b.halfWidth : -b.halfWidth) * k, z = (i & 2 ? b.back : b.front) * k;
            const double y = i < 4 ? b.bottom : b.bottom + (b.top - b.bottom) * high;
            v[i] = {float((at.at.x + at.right.x * x + at.up.x * y + at.back.x * z) / Units),
                    float((at.at.y + at.right.y * x + at.up.y * y + at.back.y * z) / Units),
                    float((at.at.z + at.right.z * x + at.up.z * y + at.back.z * z) / Units)};
        }
        constexpr int faces[] = {4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 1, 3, 7,
                                 1, 7, 5, 3, 2, 6, 3, 6, 7, 2, 0, 4, 2, 4, 6};
        for (int i : faces) vertices.push_back(v[i]);
    }

    // Stock models arrive at Glide already projected. Use world-space bounds
    // in the depth passes only and leave the visible geometry untouched.
    void collectSolids(Vec origin, float range) {
        vertices.clear();
        int buildings = std::clamp(mem<int>(addr::g_BuildingCount), 0, 3000);
        for (int i = 0; i < buildings; ++i) {
            auto b = &mem<int>(addr::g_BuildingPool + 72 * i);
            if (b[1] || b[17] || IsSceneryVegetation(b[16])) continue;
            float x0 = b[2] / Units - origin.x, x1 = b[5] / Units - origin.x;
            float z0 = b[4] / Units - origin.z, z1 = b[7] / Units - origin.z;
            float w = std::abs(x1 - x0) * .5f, d = std::abs(z1 - z0) * .5f;
            float h = std::abs(b[6] / Units - b[3] / Units);
            Vec base{(x0 + x1) * .5f, std::min(b[3], b[6]) / Units - origin.y, (z0 + z1) * .5f};
            if (w < .1f || d < .1f || h < .2f || w > 375 || d > 375 || h > 256) continue;
            if (std::abs(base.x) > range + w || std::abs(base.z) > range + d) continue;
            addBox(base, w, d, h);
        }
        int objects = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
        for (int i = 0; i < objects; ++i) {
            uint32_t p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
            if (p < 0x10000 || p >= 0x80000000u || mem<int>(p + 0x38) != 1) continue;
            Vec base{mem<int>(p + 0x40) / Units - origin.x, mem<int>(p + 0x44) / Units - origin.y,
                     mem<int>(p + 0x48) / Units - origin.z};
            if (std::abs(base.x) > range + 6 || std::abs(base.z) > range + 6) continue;
            addVehicle(p, base);
        }
        WorldInfraCollectCasters(origin, range, vertices);
        if (!vertices.empty()) {
            gl::BindBuffer(GL_ARRAY_BUFFER, solidVbo);
            gl::BufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vec), vertices.data(), GL_STREAM_DRAW);
        }
    }
} casters;
struct Range {
    int first, count, distantCount;
    bool cutout;
};
struct Batch {
    Range styles[3];
    std::vector<Instance> closeInstances, farInstances;
    void clear() {
        closeInstances.clear();
        farInstances.clear();
    }
    void add(const Instance& p, float distance2, float zoom) {
        float limit = 150.f * zoom;
        (distance2 <= limit * limit ? closeInstances : farInstances).push_back(p);
    }
} batches[Slots];
struct Uniforms {
    GLint camera, eye, light, projection, clockWind, thermal, night, fogColor, atmosphere, brush;
} u;

void attribute(GLuint index, int components, int stride, size_t offset, bool instanced = false) {
    gl::EnableVertexAttribArray(index);
    gl::VertexAttribPointer(index, components, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offset));
    if (instanced) gl::VertexAttribDivisor(index, 1);
}
} // namespace

void FoliageInit() {
    std::string header = std::string("#version 330 core\n") + lighting3d::sunGLSL;
    program = gl::BuildProgram((header + VS).c_str(), (header + lighting3d::surfaceGLSL + cutoutFS + FS).c_str(),
                               "Foliage3D");
    if (!program) return;
    plantLighting.init(program);
    gl::Uniform1i(gl::GetUniformLocation(program, "foliageAtlas"), 3);
    gl::Uniform1f(gl::GetUniformLocation(program, "detailRadius"), detailRadius);
    initAtlas();
    casters.init(header);
    auto loc = [](const char* name) { return gl::GetUniformLocation(program, name); };
    u = {loc("camera"),  loc("eye"),   loc("light"),    loc("projection"), loc("clockWind"),
         loc("thermal"), loc("night"), loc("fogColor"), loc("atmosphere"), loc("brush")};
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH - 1);
    std::string folder = exe;
    folder.resize(folder.find_last_of("\\/") + 1);
    folder += "foliage\\";
    Mesh vertices;
    int external = 0;
    for (int i = 0; i < Slots; ++i) {
        Mesh m;
        auto path = folder + Name(i) + (i % 2 ? "_02.obj" : "_01.obj");
        bool custom = ReadObj(path, m);
        if (custom)
            ++external;
        else {
            if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES)
                LogPrintf("[FOLIAGE] Invalid mesh %s, using fallback\n", path.c_str());
            m = MakeMesh(i);
        }
        for (int style = 0; style < 3; ++style) {
            if (style && (custom || !atlas)) {
                batches[i].styles[style] = batches[i].styles[0];
                continue;
            }
            int distant = int(m.size());
            if (style) m = MakeCutout(i, style == 2, distant);
            batches[i].styles[style] = {int(vertices.size()), int(m.size()), distant, style != 0};
            vertices.insert(vertices.end(), m.begin(), m.end());
        }
    }
    gl::GenVertexArrays(1, &vao);
    gl::BindVertexArray(vao);
    gl::GenBuffers(1, &geometry);
    gl::BindBuffer(GL_ARRAY_BUFFER, geometry);
    gl::BufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vertex), vertices.data(), GL_STATIC_DRAW);
    attribute(0, 3, sizeof(Vertex), offsetof(Vertex, pos));
    attribute(1, 3, sizeof(Vertex), offsetof(Vertex, normal));
    attribute(2, 3, sizeof(Vertex), offsetof(Vertex, color));
    attribute(3, 2, sizeof(Vertex), offsetof(Vertex, tag));
    attribute(7, 2, sizeof(Vertex), offsetof(Vertex, u));
    gl::GenBuffers(1, &instances);
    gl::BindBuffer(GL_ARRAY_BUFFER, instances);
    attribute(4, 3, sizeof(Instance), offsetof(Instance, pos), true);
    attribute(5, 4, sizeof(Instance), offsetof(Instance, width), true);
    attribute(6, 3, sizeof(Instance), offsetof(Instance, fallX), true);
    attribute(8, 1, sizeof(Instance), offsetof(Instance, detail), true);
    gl::BindVertexArray(0);
    LogPrintf("[FOLIAGE] Shader OK, %d external and %d built-in meshes\n", external, Slots - external);
}

void FoliageShutdown() {
    casters.release();
    if (atlas) glDeleteTextures(1, &atlas);
    atlas = 0;
    if (program) gl::DeleteProgram(program);
    if (vao) gl::DeleteVertexArrays(1, &vao);
    if (geometry) gl::DeleteBuffers(1, &geometry);
    if (instances) gl::DeleteBuffers(1, &instances);
    program = vao = geometry = instances = 0;
}

bool FoliageReady() {
    return program && world.total && (g_cfg.foliageMode == 2 || (g_cfg.foliageMode == 1 && world.hasWoodland));
}

bool FoliageTraceOpenGrove(double sx, double sy, double sz, double ex, double ey, double ez, double& hitT) {
    if (!world.total || g_cfg.foliageMode < 2 || world.size <= 0.f) return false;
    double x0 = sx / Units, y0 = sy / Units, z0 = sz / Units;
    double x1 = ex / Units, y1 = ey / Units, z1 = ez / Units;
    double dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
    double len2 = dx * dx + dz * dz;
    if (len2 < 1.0) return false;
    constexpr float pad = 24.f;
    int tx0 = world.limit(float(std::min(x0, x1)) - pad, world.x0);
    int tx1 = world.limit(float(std::max(x0, x1)) + pad, world.x0);
    int tz0 = world.limit(float(std::min(z0, z1)) - pad, world.z0);
    int tz1 = world.limit(float(std::max(z0, z1)) + pad, world.z0);
    double best = 1.0;
    bool found = false;
    for (int tz = tz0; tz <= tz1; ++tz) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            for (const auto& g : world.tiles[tz * N + tx].groves) {
                double edgePad = double(g.radius) + 4.0;
                double sdx = x0 - g.x, sdz = z0 - g.z;
                double edx = x1 - g.x, edz = z1 - g.z;
                // Don't blind a unit sitting inside or right beside the edge of a grove.
                if (sdx * sdx + sdz * sdz <= edgePad * edgePad) continue;
                if (edx * edx + edz * edz <= edgePad * edgePad) continue;
                double b = sdx * dx + sdz * dz;
                double c = sdx * sdx + sdz * sdz - double(g.radius) * double(g.radius);
                double disc = b * b - len2 * c;
                if (disc < 0.0) continue;
                double t = (-b - std::sqrt(disc)) / len2;
                if (t <= 0.0 || t >= best) continue;
                if (y0 + dy * t <= double(g.topY)) {
                    best = t;
                    found = true;
                }
            }
        }
    }
    if (found) hitT = best;
    return found;
}

static void drawPlants(GLint brushLoc, bool sunPass, int& draws, int& triangles) {
    gl::ActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, atlas);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindVertexArray(vao);
    gl::BindBuffer(GL_ARRAY_BUFFER, instances);
    int style = std::clamp(g_cfg.foliageStyle, 0, 2);
    for (int slot = 0; slot < Slots; ++slot) {
        auto& b = batches[slot];
        const auto& mesh = b.styles[style];
        if (b.closeInstances.empty() && b.farInstances.empty()) continue;
        if (mesh.cutout || sunPass)
            glDisable(GL_CULL_FACE);
        else
            glEnable(GL_CULL_FACE);
        gl::Uniform1i(brushLoc, isBrush(slot));
        auto draw = [&](const std::vector<Instance>& group, int vertices) {
            if (group.empty()) return;
            int count = int(group.size());
            gl::BufferData(GL_ARRAY_BUFFER, count * sizeof(Instance), group.data(), GL_STREAM_DRAW);
            gl::DrawArraysInstanced(GL_TRIANGLES, mesh.first, vertices, count);
            if (!sunPass) g_stats.foliageVisible += count;
            ++draws;
            triangles += count * vertices / 3;
        };
        draw(b.closeInstances, mesh.count);
        draw(b.farInstances, mesh.distantCount);
    }
    gl::BindVertexArray(0);
    gl::ActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, 0);
    gl::ActiveTexture(GL_TEXTURE0);
}

// Include off-screen plants so turning the camera cannot remove their shadows.
static bool gatherCasters(Vec eye, float range) {
    for (auto& b : batches) b.clear();
    bool any = false;
    for (int z = world.limit(eye.z - range, world.z0); z <= world.limit(eye.z + range, world.z0); ++z)
        for (int x = world.limit(eye.x - range, world.x0); x <= world.limit(eye.x + range, world.x0); ++x)
            for (const auto& p : world.tiles[z * N + x].plants) {
                if (p.density > g_cfg.foliageDensity || (p.scatter && g_cfg.foliageMode < 2)) continue;
                const auto& a = p.instance.pos;
                if (std::abs(a.x - eye.x) > range || std::abs(a.z - eye.z) > range) continue;
                float dx = a.x - eye.x, dz = a.z - eye.z;
                batches[p.slot].add(p.instance, dx * dx + dz * dz, 1.f);
                any = true;
            }
    return any;
}

void FoliagePrepare(bool plants, int& draws, int& triangles) {
    uint32_t ticks = mem<uint32_t>(addr::g_GameTicks);
    if (plants) {
        updateWoodland(lighting3d::scene.eye);
        updateTrails(ticks);
    }
    auto& scene = lighting3d::scene;
    bool useSun = scene.daylight && sunlight.fbo && closelight.fbo;
    bool useAO = !scene.thermal && g_cfg.ambientOcclusion && overhead.fbo;
    if (!useSun && !useAO) return;
    constexpr float sunRange = lighting3d::shadowWidth * .5f + 80.f;
    constexpr float closeRange = lighting3d::closeShadowWidth * .5f + 60.f;
    constexpr float aoRange = lighting3d::aoWidth * .5f + 20.f;
    Vec eye = scene.eye, sun = scene.sky.sun;
    casters.collectSolids(eye, useSun ? sunRange : aoRange);
    gl::UseProgram(casters.shader);
    gl::Uniform3f(casters.eye, eye.x, eye.y, eye.z);
    gl::Uniform3f(casters.sun, sun.x, sun.y, sun.z);
    gl::Uniform2f(casters.aoSnap, scene.aoX, scene.aoZ);
    gl::Uniform2f(casters.wind, ticks * .01f, g_cfg.foliageWind ? 1.f : 0.f);
    auto renderDepth = [&](const DepthMap& map, bool topDown) -> GLuint {
        const bool close = &map == &closelight;
        gl::Uniform2f(casters.snap, close ? scene.closeSnapX : scene.snapX, close ? scene.closeSnapZ : scene.snapZ);
        gl::Uniform1f(casters.width, close ? lighting3d::closeShadowWidth : lighting3d::shadowWidth);
        bool hasPlants = plants && gatherCasters(eye, topDown ? aoRange : close ? closeRange : sunRange);
        if (!hasPlants && casters.vertices.empty()) return 0;
        gl::BindFramebuffer(GL_FRAMEBUFFER, map.fbo);
        glViewport(0, 0, map.size, map.size);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glClearDepth(1.);
        glClear(GL_DEPTH_BUFFER_BIT);
        gl::Uniform1i(casters.topDown, topDown);
        if (!casters.vertices.empty()) {
            gl::Uniform1i(casters.solid, true);
            gl::BindVertexArray(casters.solidVao);
            glDrawArrays(GL_TRIANGLES, 0, GLsizei(casters.vertices.size()));
            gl::BindVertexArray(0);
            ++draws;
            triangles += int(casters.vertices.size() / 3);
        }
        if (hasPlants) {
            gl::Uniform1i(casters.solid, false);
            drawPlants(casters.brush, true, draws, triangles);
        }
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl::ActiveTexture(topDown ? GL_TEXTURE2 : close ? GL_TEXTURE5 : GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, map.depth);
        gl::ActiveTexture(GL_TEXTURE0);
        return map.depth;
    };
    if (useSun) {
        scene.shadow = renderDepth(sunlight, false);
        // Bound even when nothing is close: an empty map means full sun.
        scene.closeShadow = scene.shadow ? renderDepth(closelight, false) : 0;
    }
    if (useAO) scene.occlusion = renderDepth(overhead, true);
}

void FoliageDraw(const FoliageFrame& f, int& draws, int& triangles) {
    uint32_t ticks = mem<uint32_t>(addr::g_GameTicks);
    auto& scene = lighting3d::scene;
    Vec eye = scene.eye;
    auto m = scene.camera;
    float zoom = scene.zoom, cx = scene.cx, cy = scene.cy;
    bool thermal = scene.thermal;
    constexpr float ranges[] = {2000, 3000, 4000, 6000};
    float radius = ranges[std::clamp(g_cfg.drawDistMode, 0, 3)];
    for (auto& b : batches) b.clear();
    float maxSlopeX = std::max(cx, 640 - cx) / f.focalX, maxSlopeY = std::max(cy, 480 - cy) / 512;
    for (int z = world.limit(eye.z - radius, world.z0); z <= world.limit(eye.z + radius, world.z0); ++z)
        for (int x = world.limit(eye.x - radius, world.x0); x <= world.limit(eye.x + radius, world.x0); ++x)
            for (const auto& p : world.tiles[z * N + x].plants) {
                if (p.density > g_cfg.foliageDensity || (p.scatter && g_cfg.foliageMode < 2)) continue;
                auto& a = p.instance.pos;
                float dx = a.x - eye.x, dy = a.y - eye.y, dz = a.z - eye.z;
                float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > radius * radius || (p.instance.detail && d2 > detailRadius * detailRadius)) continue;
                float depth = dx * m[2] + dy * m[5] + dz * m[8];
                if (depth * zoom < -25 || std::abs(dx * m[0] + dy * m[3] + dz * m[6]) > maxSlopeX * depth + 80 ||
                    std::abs(dx * m[1] + dy * m[4] + dz * m[7]) > maxSlopeY * depth + 55)
                    continue;
                batches[p.slot].add(p.instance, d2, zoom);
            }
    bool night = scene.night;
    // Leaves stand out a little from dark ground at dusk, and more through the goggles, which see the near infrared
    // that they reflect. The goggles' palette is all green.
    Vec light = lighting3d::objectLight(f.palette, thermal, scene.worldDesert, duskSoftness), fog{f.fogR, f.fogG, f.fogB};
    if (night) fog = light = scene.sky.horizon;
    const Vec ground = lighting3d::groundLevel(f.palette, scene.worldDesert);
    const bool goggles = !thermal && ground.y > 3 * ground.x && ground.y > 3 * ground.z;
    if (goggles) light = {light.x * gogglesLift, light.y * gogglesLift, light.z * gogglesLift};
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    gl::UseProgram(program);
    gl::UniformMatrix3fv(u.camera, 1, GL_FALSE, m);
    gl::Uniform3f(u.eye, eye.x, eye.y, eye.z);
    gl::Uniform3f(u.light, light.x, light.y, light.z);
    gl::Uniform4f(u.projection, f.focalX, cx, cy, zoom);
    gl::Uniform2f(u.clockWind, ticks * .01f, g_cfg.foliageWind ? 1.f : 0.f);
    gl::Uniform1i(u.thermal, thermal);
    gl::Uniform1i(u.night, night);
    gl::Uniform3f(u.fogColor, fog.x, fog.y, fog.z);
    gl::Uniform4f(u.atmosphere, f.fogNear, f.fogFar, f.gamma, radius);
    plantLighting.bind();
    drawPlants(u.brush, false, draws, triangles);
    glDisable(GL_CULL_FACE);
}
} // namespace m1

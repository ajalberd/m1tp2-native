#include "bunker.h"
#include "crewman.h"
#include "bailout.h"
#include "tc_gun.h"
#include "vehicle_trace.h"
#include "proving_grounds.h"
#include "fieldworks.h"
#include "vfs_mod.h"
#include "world_dynamic.h"
#include "common.h"
#include "forest_cover.h"
#include "gl_loader.h"
#include "net_lan.h"
#include "patch.h"
#include "world_lighting.h"
#include "launcher_data.h"
#include "installations.h"
#include <map>
#include <windows.h>
#include <stb_image.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <queue>
#include <string>
#include <vector>

namespace m1 {
namespace world_dyn {

using plants::Vec;

constexpr int   kGrid   = 64;
constexpr int   kVerts  = 65;
constexpr float kUnits  = 256.f;
constexpr float kTileM  = 750.f;
constexpr float kPi     = 3.14159265359f;

inline float sampleGround(const int* heights, float xM, float zM, float x0, float z0) {
    float lx = std::clamp((xM - x0) / kTileM, 0.f, float(kGrid) - 1e-4f);
    float lz = std::clamp((zM - z0) / kTileM, 0.f, float(kGrid) - 1e-4f);
    int tx = std::clamp(int(lx), 0, kGrid - 1);
    int tz = std::clamp(int(lz), 0, kGrid - 1);
    float u = lx - tx, v = lz - tz;
    const int* h = heights + tz * kVerts + tx;
    float a = float(h[0]), b = float(h[1]), c = float(h[kVerts]), d = float(h[kVerts + 1]);
    return (u > v ? a + (b - a) * u + (d - b) * v : a + (c - a) * v + (d - c) * u) / kUnits;
}

inline Vec crossVec(Vec a, Vec b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec normVec(Vec v) {
    float d = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return d > 1e-6f ? Vec{v.x / d, v.y / d, v.z / d} : Vec{0, 1, 0};
}

// ==================== Phase A1: Pronounced Rolling Hills & Valleys ====================

static void updateSectorElevationStats() {
    const int* heights = &mem<int>(addr::g_WorldHeights);
    double sum = 0.0;
    int mn = heights[0], mx = heights[0];
    for (int i = 0; i < kVerts * kVerts; ++i) {
        int h = heights[i];
        sum += h;
        mn = std::min(mn, h);
        mx = std::max(mx, h);
    }
    lighting3d::scene.meanWorldY = float((sum / double(kVerts * kVerts)) / kUnits);
    lighting3d::scene.reliefSpanY = std::max(20.f, float(mx - mn) / kUnits * 0.45f);
}

// ==================== Phase B2: 3D Pylon, Utility Pole & Wire Geometry ====================

struct StaticVert {
    Vec pos;
    Vec normal;
    Vec color;
    float tag; // 0 = metal/static, 1 = wood pole, 2 = nodding pumpjack beam, 3 = burning oil flame, 4 = oil smoke plume
};

struct PoleInst {
    Vec pos;
    float yaw;
    float scaleY;
    float fallX;
    float fallZ;
    float fallTime;
    int   wireStart; // index into tile's pole-wire pairs, or -1
};

struct SpanSeg {
    float x1, z1, x2, z2;
};

struct WireSeg {
    Vec a, b;
    float sag;
    float width;
    int   poleIdxA; // >=0 for crushable road pole, -1 for HV pylon, -2 for raised desert oil pipeline
    int   poleIdxB;
};

struct OilStationAnchor {
    float x, z;
    float yaw;
    bool  burning; // true on GulfOil (Iraq/Kuwait), false on NorthAfrica
};

struct InfraTile {
    std::vector<PoleInst> pylons;
    std::vector<PoleInst> poles;
    std::vector<PoleInst> pumpjacks;
    std::vector<PoleInst> derricks;
    std::vector<PoleInst> flares;
    std::vector<WireSeg>  wires;
};

struct InfraWorld {
    InfraTile tiles[kGrid * kGrid];
    std::vector<SpanSeg> hvCorridors;
    std::vector<OilStationAnchor> oilStations;
    WorldTheater activeTheater = WorldTheater::Auto;
    float x0 = 0.f, z0 = 0.f;
    int totalPylons    = 0;
    int totalPoles     = 0;
    int totalPumpjacks = 0;
    int totalDerricks  = 0;
    int totalFlares    = 0;
    int totalWires     = 0;
    uint32_t lastCrushTick = ~0u;
    bool loaded = false;

    int clampTile(float v, float origin) const {
        return std::clamp(int((v - origin) / kTileM), 0, kGrid - 1);
    }
    void clear() {
        for (auto& t : tiles) {
            t.pylons.clear();
            t.poles.clear();
            t.pumpjacks.clear();
            t.derricks.clear();
            t.flares.clear();
            t.wires.clear();
        }
        fieldworks::active.clear();
        fieldworks::fromMap=0;
        bunker::sites.clear();
        hvCorridors.clear();
        totalPylons = totalPoles = totalPumpjacks = totalDerricks = totalFlares = totalWires = 0;
        lastCrushTick = ~0u;
        loaded = false;
    }
} infra;

static WorldTheater resolveTheater(bool desert) {
    if (infra.activeTheater != WorldTheater::Auto) return infra.activeTheater;
    return desert ? WorldTheater::GulfOil : WorldTheater::EuroTemperate;
}

static const char* theaterName(WorldTheater t) {
    switch (t) {
        case WorldTheater::GulfOil:       return "gulf-oil";
        case WorldTheater::NorthAfrica:   return "north-africa";
        case WorldTheater::EuroTemperate: return "euro";
        default:                          return "auto";
    }
}

// Procedural 3D steel lattice pylon (~24m tall) & wooden roadside T-pole (~9.5m tall)
static void pushTri(std::vector<StaticVert>& out, Vec a, Vec b, Vec c, Vec col, float tag) {
    Vec n = normVec(crossVec({b.x - a.x, b.y - a.y, b.z - a.z}, {c.x - a.x, c.y - a.y, c.z - a.z}));
    out.push_back({a, n, col, tag});
    out.push_back({b, n, col, tag});
    out.push_back({c, n, col, tag});
}

static void pushBeam(std::vector<StaticVert>& out, Vec a, Vec b, float rA, float rB, Vec col, float tag) {
    Vec d = {b.x - a.x, b.y - a.y, b.z - a.z};
    float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len < 1e-4f) return;
    Vec dir = {d.x / len, d.y / len, d.z / len};
    Vec ref = std::fabs(dir.y) < 0.92f ? Vec{0, 1, 0} : Vec{1, 0, 0};
    Vec u = normVec(crossVec(ref, dir));
    Vec v = crossVec(dir, u);
    Vec bot[4], top[4];
    constexpr float ox[4] = {-1, 1, 1, -1};
    constexpr float oz[4] = {-1, -1, 1, 1};
    for (int i = 0; i < 4; ++i) {
        bot[i] = {a.x + (u.x * ox[i] + v.x * oz[i]) * rA,
                  a.y + (u.y * ox[i] + v.y * oz[i]) * rA,
                  a.z + (u.z * ox[i] + v.z * oz[i]) * rA};
        top[i] = {b.x + (u.x * ox[i] + v.x * oz[i]) * rB,
                  b.y + (u.y * ox[i] + v.y * oz[i]) * rB,
                  b.z + (u.z * ox[i] + v.z * oz[i]) * rB};
    }
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) & 3;
        pushTri(out, bot[i], bot[j], top[j], col, tag);
        pushTri(out, bot[i], top[j], top[i], col, tag);
    }
    pushTri(out, top[0], top[1], top[2], col, tag);
    pushTri(out, top[0], top[2], top[3], col, tag);
}

static std::vector<StaticVert> buildSteelPylonMesh() {
    std::vector<StaticVert> v;
    const Vec steel     = {0.42f, 0.44f, 0.46f};
    const Vec steelDark = {0.31f, 0.33f, 0.35f};
    const Vec insulator = {0.58f, 0.62f, 0.64f};

    // 4 tapered corner legs from (-0.6m root skirt, +/-2.2m) to (24.0m, +/-0.35m)
    constexpr float sx[4] = {-1, 1, 1, -1};
    constexpr float sz[4] = {-1, -1, 1, 1};
    auto legPos = [&](int idx, float y) -> Vec {
        float t = std::clamp(y / 24.f, 0.f, 1.f);
        float w = 2.15f * (1.f - t) * (1.f - 0.35f * t) + 0.36f * t;
        return {sx[idx] * w, y, sz[idx] * w};
    };
    for (int i = 0; i < 4; ++i) {
        pushBeam(v, legPos(i, -0.6f), legPos(i, 12.f), 0.16f, 0.13f, steel, 0.f);
        pushBeam(v, legPos(i, 12.f), legPos(i, 24.f), 0.13f, 0.10f, steel, 0.f);
    }
    // Horizontal rings & X-bracing bays
    constexpr float bays[] = {0.5f, 5.5f, 10.5f, 15.5f, 20.5f, 23.8f};
    for (int b = 0; b < 5; ++b) {
        float y0 = bays[b], y1 = bays[b + 1];
        for (int i = 0; i < 4; ++i) {
            int j = (i + 1) & 3;
            pushBeam(v, legPos(i, y1), legPos(j, y1), 0.09f, 0.09f, steelDark, 0.f);
            pushBeam(v, legPos(i, y0), legPos(j, y1), 0.075f, 0.075f, steelDark, 0.f);
            pushBeam(v, legPos(j, y0), legPos(i, y1), 0.075f, 0.075f, steelDark, 0.f);
        }
    }
    // Two wide cross-arms along local X (so yaw aligns corridor along local Z!)
    // Lower cross-arm at y = 17.5m (span +-6.2m), Upper cross-arm at y = 21.8m (span +-4.6m)
    auto addArm = [&](float y, float halfSpan) {
        Vec lTip = {-halfSpan, y, 0.f};
        Vec rTip = { halfSpan, y, 0.f};
        Vec lTop = {-1.1f, y + 1.4f, 0.f};
        Vec rTop = { 1.1f, y + 1.4f, 0.f};
        pushBeam(v, {-halfSpan, y, -0.22f}, {halfSpan, y, -0.22f}, 0.11f, 0.11f, steel, 0.f);
        pushBeam(v, {-halfSpan, y,  0.22f}, {halfSpan, y,  0.22f}, 0.11f, 0.11f, steel, 0.f);
        pushBeam(v, lTip, lTop, 0.09f, 0.09f, steelDark, 0.f);
        pushBeam(v, rTip, rTop, 0.09f, 0.09f, steelDark, 0.f);
        // Insulator hangers at tips
        pushBeam(v, lTip, {lTip.x, y - 1.1f, 0.f}, 0.12f, 0.09f, insulator, 0.f);
        pushBeam(v, rTip, {rTip.x, y - 1.1f, 0.f}, 0.12f, 0.09f, insulator, 0.f);
    };
    addArm(17.5f, 6.2f);
    addArm(21.8f, 4.6f);
    // Earth peak cap
    pushBeam(v, {0.f, 23.6f, 0.f}, {0.f, 25.0f, 0.f}, 0.14f, 0.05f, steel, 0.f);
    return v;
}

static std::vector<StaticVert> buildWoodPoleMesh() {
    std::vector<StaticVert> v;
    const Vec wood      = {0.30f, 0.22f, 0.14f};
    const Vec woodDark  = {0.22f, 0.16f, 0.10f};
    const Vec insulator = {0.55f, 0.58f, 0.60f};
    // Main vertical timber pole (-0.5m root skirt to 9.5m)
    pushBeam(v, {0.f, -0.5f, 0.f}, {0.f, 9.5f, 0.f}, 0.17f, 0.11f, wood, 1.f);
    // T-crossarm along local X at y = 8.9m (+-1.45m)
    pushBeam(v, {-1.45f, 8.9f, 0.f}, {1.45f, 8.9f, 0.f}, 0.08f, 0.08f, woodDark, 1.f);
    // Diagonal braces
    pushBeam(v, {0.f, 8.1f, 0.f}, {-0.9f, 8.9f, 0.f}, 0.045f, 0.045f, woodDark, 1.f);
    pushBeam(v, {0.f, 8.1f, 0.f}, { 0.9f, 8.9f, 0.f}, 0.045f, 0.045f, woodDark, 1.f);
    // Ceramic insulators
    pushBeam(v, {-1.25f, 8.9f, 0.f}, {-1.25f, 9.2f, 0.f}, 0.06f, 0.05f, insulator, 0.f);
    pushBeam(v, { 1.25f, 8.9f, 0.f}, { 1.25f, 9.2f, 0.f}, 0.06f, 0.05f, insulator, 0.f);
    return v;
}

// ==================== OpenGL 3.3 Shaders & State ====================

struct PoleGpuInst {
    Vec pos;
    float yaw, scaleY, fallX, fallZ, fallTime;
};

struct WireVert {
    Vec pos;
    Vec color;
};

constexpr auto kInfraVS = R"GLSL(
layout(location=0) in vec3 pos;
layout(location=1) in vec3 normal;
layout(location=2) in vec3 color;
layout(location=3) in float tag;
layout(location=4) in vec3 root;
layout(location=5) in vec2 xform;    // yaw, scaleY
layout(location=6) in vec3 fall;     // dirX, dirZ, fallTime
uniform mat3 camera;
uniform vec3 eye, light;
uniform vec4 projection; // focalX, cx, cy, zoom
uniform float nowSec;
uniform bool thermal, night;
out vec3 rgb, surfaceNormal, delta;
out float depthW, emissive;
void main() {
    vec3 lp = pos;
    vec3 ln = normal;
    emissive = 0.;
    float phase = root.x * 0.037 + root.z * 0.029;
    if (tag > 1.5 && tag < 2.5) {
        // Animated nodding oil pumpjack walking beam around pivot (0, 4.45, 0)
        float pitch = sin(nowSec * 1.35 + phase) * 0.23;
        float cp = cos(pitch), sp = sin(pitch);
        vec3 q = lp - vec3(0., 4.45, 0.);
        lp = vec3(q.x, q.y * cp - q.z * sp, q.y * sp + q.z * cp) + vec3(0., 4.45, 0.);
        ln = vec3(ln.x, ln.y * cp - ln.z * sp, ln.y * sp + ln.z * cp);
    } else if (tag > 2.5 && tag < 3.5) {
        // Flickering Kuwaiti oil well flame spire
        float fl = 0.86 + 0.22 * sin(nowSec * 9.3 + phase * 3.1 + lp.y * 0.7)
                        + 0.12 * cos(nowSec * 15.7 + phase * 5.3);
        float wS = 0.90 + 0.18 * sin(nowSec * 11.4 + lp.y * 0.9 + phase);
        lp.x *= wS;
        lp.z *= wS;
        lp.y = 4.3 + (lp.y - 4.3) * fl;
        emissive = 1.;
    } else if (tag > 3.5) {
        // Billowing black oil-fire smoke column swaying slowly in the desert wind
        float hFrac = clamp((lp.y - 10.5) / 34.0, 0., 1.);
        lp.x += sin(nowSec * 0.85 + hFrac * 3.8 + phase) * (1.8 * hFrac);
        lp.z += cos(nowSec * 0.72 + hFrac * 3.1 + phase * 1.7) * (1.5 * hFrac);
    }
    float c = cos(xform.x), s = sin(xform.x);
    vec3 p = vec3(lp.x * c - lp.z * s, lp.y * xform.y, lp.x * s + lp.z * c);
    vec3 n = vec3(ln.x * c - ln.z * s, ln.y, ln.x * s + ln.z * c);
    float t = fall.z > 0. ? clamp((nowSec - fall.z) * 1.65, 0., 1.) : 0.;
    if (t > 0.) {
        vec3 axis = vec3(fall.y, 0., -fall.x);
        float a = t * 1.52;
        mat3 k = mat3(0., axis.z, 0., -axis.z, 0., axis.x, 0., -axis.x, 0.);
        mat3 tilt = mat3(1.) + sin(a) * k + (1. - cos(a)) * k * k;
        p = tilt * p;
        n = tilt * n;
    }
    delta = (root - eye) + p;
    vec3 v = camera * delta;
    vec2 xy = vec2(projection.x * v.x, -512.0 * v.y) + vec2(projection.y - 320., 240. - projection.z) * v.z;
    depthW = v.z * projection.w * 32.0;
    gl_Position = vec4(xy / vec2(320., 240.), v.z - .2 / projection.w, v.z);
    n = normalize(n);
    surfaceNormal = n;
    float diffuse = max(0., dot(n, normalize(sunDirection)));
    float sun = mix(.82 + .12 * n.y, .55 + .52 * diffuse + .08 * n.y, directSun);
    rgb = color * light * sun;
    if (emissive > .5) {
        rgb = color * (1.05 + 0.25 * sin(nowSec * 12.1 + phase));
    } else if (tag > 3.5) {
        // Dense oily black smoke column stays dramatically dark against bright desert sand
        rgb = color * mix(0.65, 1.0, diffuse);
    } else if (night) {
        float moon = max(0., dot(n, normalize(vec3(-.48, .7, .52))));
        rgb = light * (vec3(.24, .26, .38) + vec3(.22, .22, .20) * moon);
    }
    if (thermal) {
        if (tag > 2.5 && tag < 3.5) {
            rgb = light * 1.0; // Blazing incandescent oil-well fire beacon in TIS thermal!
        } else if (tag > 3.5) {
            rgb = light * 0.62; // Warm rising oily smoke column in TIS thermal
        } else if (tag > 1.5) {
            rgb = light * (0.56 + 0.08 * diffuse); // Warm operating pumpjack motor/beam
        } else {
            rgb = light * ((tag > .5 ? .42 : .28) + .06 * diffuse);
        }
    }
}
)GLSL";

constexpr auto kInfraFS = R"GLSL(
uniform vec3 fogColor;
uniform vec4 atmosphere; // near, far, gamma, radius
in vec3 rgb, surfaceNormal, delta;
in float depthW, emissive;
out vec4 result;
void main() {
    float d = length(delta);
    float fade = 1. - smoothstep(.86 * atmosphere.w, atmosphere.w, d);
    if (fade <= .01) discard;
    float fog = atmosphere.y > atmosphere.x ? clamp((depthW - atmosphere.x) / (atmosphere.y - atmosphere.x), 0., 1.) : 0.;
    vec3 lit = (emissive > .5) ? rgb : illuminate(rgb, delta, normalize(surfaceNormal), false);
    vec3 c = mix(haze(lit, delta), fogColor, fog);
    if (atmosphere.z > .05 && abs(atmosphere.z - 1.) > .01) c = pow(max(c, vec3(0.)), vec3(1. / atmosphere.z));
    result = vec4(c, 1.);
    gl_FragDepth = log2(1. + clamp(depthW, .25, 524287.)) / 19.;
}
)GLSL";

constexpr auto kWireVS = R"GLSL(
layout(location=0) in vec3 worldPos;
layout(location=1) in vec3 color;
uniform mat3 camera;
uniform vec3 eye, light;
uniform vec4 projection;
uniform bool thermal, night;
out vec3 rgb, delta, grainPos;
out float depthW;
void main() {
    delta = worldPos - eye;
    // A 64 m origin keeps the noise steady at theater coordinates. Its lattices repeat there.
    grainPos = worldPos - floor(eye / 64.) * 64.;
    vec3 v = camera * delta;
    vec2 xy = vec2(projection.x * v.x, -512.0 * v.y) + vec2(projection.y - 320., 240. - projection.z) * v.z;
    depthW = v.z * projection.w * 32.0;
    gl_Position = vec4(xy / vec2(320., 240.), v.z - .2 / projection.w, v.z);
    rgb = thermal ? light * .25 : (night ? light * vec3(.20, .22, .32) : color * light);
}
)GLSL";

constexpr auto kWireFS = R"GLSL(
uniform vec3 fogColor;
uniform vec4 atmosphere;
uniform float grain;
in vec3 rgb, delta, grainPos;
in float depthW;
out vec4 result;
float hash(vec3 cell, float period) {
    uvec3 q = uvec3(ivec3(mod(cell, period)));
    uint h = q.x * 374761393u + q.y * 668265263u + q.z * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 1023u) / 1023.;
}
float blotch(vec3 p, float period) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3. - 2. * f);
    vec4 a = vec4(hash(i, period), hash(i + vec3(1,0,0), period), hash(i + vec3(0,1,0), period), hash(i + vec3(1,1,0), period));
    vec4 b = vec4(hash(i + vec3(0,0,1), period), hash(i + vec3(1,0,1), period), hash(i + vec3(0,1,1), period), hash(i + vec3(1), period));
    a = mix(a, b, f.z);
    a.xy = mix(a.xz, a.yw, f.x);
    return mix(a.x, a.y, f.y);
}
void main() {
    vec3 base = rgb;
    if (grain > 0.) {
        // 6 cm speckle over hand-sized and metre-sized stains. Each fades out before it can shimmer.
        vec3 w = fwidth(grainPos);
        float pixel = max(w.x, max(w.y, w.z));
        float speck = (hash(floor(grainPos * 16.), 1024.) - .5) * (1. - smoothstep(.03, .10, pixel));
        float mid = (blotch(grainPos * 4., 256.) - .5) * (1. - smoothstep(.12, .4, pixel));
        float wide = (blotch(grainPos + 17., 64.) - .5) * (1. - smoothstep(.5, 1.6, pixel));
        float tone = 1. + grain * (.17 * speck + .24 * mid + .20 * wide);
        base *= tone * mix(vec3(1.), vec3(1.03, 1., .95), clamp(grain * (mid + wide) * 1.5, -1., 1.));
    }
    float fog = atmosphere.y > atmosphere.x ? clamp((depthW - atmosphere.x) / (atmosphere.y - atmosphere.x), 0., 1.) : 0.;
    vec3 c = mix(haze(base, delta), fogColor, fog);
    if (atmosphere.z > .05 && abs(atmosphere.z - 1.) > .01) c = pow(max(c, vec3(0.)), vec3(1. / atmosphere.z));
    result = vec4(c, 1.);
    gl_FragDepth = log2(1. + clamp(depthW, .25, 524287.)) / 19.;
}
)GLSL";

// Retro 1998 pixel-art cutout renderer for Kuwait/Iraq & North Africa oilfields
// Uses embedded 1024x256 RGBA atlas (assets/oilfield/oilfield.png) matching woodland.png's cutout style!
struct OilCutoutVert {
    Vec worldPos;
    Vec normal;
    float u, v;
    float kind;  // 0=pumpjack, 1=derrick sprite, 2=wellhead, 3=oil smoke, 4=stock fire, 5=stock lattice
    float hFrac; // 0 at ground/bottom, 1 at top
    float phase; // deterministic per-instance animation phase
};

constexpr auto kOilVS = R"GLSL(
layout(location=0) in vec3 worldPos;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 uv;
layout(location=3) in vec3 meta; // x=kind, y=hFrac, z=phase
uniform mat3 camera;
uniform vec3 eye, light;
uniform vec4 projection;
uniform float nowSec;
uniform bool thermal, night, stockFx;
out vec2 vUV;
out vec3 vMeta, surfaceNormal, delta, vLight;
out float depthW;
void main() {
    vec3 wp = worldPos;
    float kind = meta.x;
    float hFrac = meta.y;
    float phase = meta.z;
    if (kind < 0.5) {
        // Subtle vertical bob/nod along upper beam of retro pixel-art pumpjack
        float upper = smoothstep(0.42, 0.95, hFrac);
        float side = (fract(uv.x * 4.0) - 0.5) * 2.0; // -1..+1 across pumpjack width
        wp.y += sin(nowSec * 1.45 + phase) * 0.42 * upper * side;
    } else if (kind > 1.5 && kind < 2.5 && !stockFx) {
        // Lively horizontal shimmer & vertical flicker on the upper flame gusher (wellhead base stays planted!)
        float flame = smoothstep(0.32, 0.95, hFrac);
        wp.x += sin(nowSec * 11.5 + phase * 3.7 + hFrac * 5.0) * 0.28 * flame;
        wp.z += cos(nowSec * 9.8 + phase * 2.9 + hFrac * 4.0) * 0.28 * flame;
        wp.y += sin(nowSec * 14.2 + phase * 5.1) * 0.55 * flame;
    } else if (kind > 3.5 && kind < 4.5) {
        // Stock fire frames animate themselves; add a slight heat sway at the tips
        float tip = smoothstep(0.35, 1.0, hFrac);
        wp.x += sin(nowSec * 6.3 + phase * 3.1) * 0.35 * tip;
        wp.z += cos(nowSec * 5.7 + phase * 2.3) * 0.35 * tip;
    } else if (kind > 2.5 && kind < 3.5) {
        // The base stays attached to the well while the top drifts.
        float sway = smoothstep(0.05, 1.0, hFrac);
        wp.x += sin(nowSec * 0.95 + phase * 2.3 + hFrac * 2.6) * 1.45 * sway;
        wp.z += cos(nowSec * 0.82 + phase * 1.9 + hFrac * 2.1) * 1.15 * sway;
    }
    delta = wp - eye;
    vec3 v = camera * delta;
    vec2 xy = vec2(projection.x * v.x, -512.0 * v.y) + vec2(projection.y - 320., 240. - projection.z) * v.z;
    depthW = v.z * projection.w * 32.0;
    gl_Position = vec4(xy / vec2(320., 240.), v.z - .2 / projection.w, v.z);
    vUV = uv;
    if (kind > 2.5 && kind < 4.5) {
        // Fire & smoke cards carry slot-local UVs (0..1 of a 128px slot). With stockFx the slot
        // cycles through the game's own fire00..13 / smok3..8 frames; otherwise smoke uses sprite cell 3.
        if (stockFx) {
            bool fire = kind > 3.5;
            float frames = fire ? 14.0 : 24.0;
            float f = mod(floor(nowSec * (fire ? 12.0 : 8.0) + phase * 7.0), frames);
            vec2 slot = vec2(mod(f, 8.0), floor(f / 8.0)) * 128.0 + vec2(0.0, fire ? 256.0 : 512.0);
            vUV = (slot + uv * 128.0) / 1024.0;
        } else {
            vUV = (vec2(776.0, 8.0) + uv * 240.0) / 1024.0;
        }
    }
    vMeta = meta;
    surfaceNormal = normalize(normal);
    vLight = light;
}
)GLSL";

constexpr auto kOilFS = R"GLSL(
uniform sampler2D oilAtlas;
uniform float nowSec;
uniform bool thermal, night, stockFx;
uniform vec3 fogColor;
uniform vec4 atmosphere; // near, far, gamma, radius
in vec2 vUV;
in vec3 vMeta, surfaceNormal, delta, vLight;
in float depthW;
out vec4 result;
void main() {
    float d = length(delta);
    float fade = 1. - smoothstep(.86 * atmosphere.w, atmosphere.w, d);
    if (fade <= .01) discard;

    vec4 texel = texture(oilAtlas, vUV);
    if (texel.a < 0.38) discard;
    vec3 albedo = clamp(texel.rgb / texel.a, 0.0, 1.0);

    float kind  = vMeta.x;
    float hFrac = vMeta.y;
    float phase = vMeta.z;
    vec3 n = normalize(surfaceNormal);
    float diffuse = max(0., dot(n, normalize(sunDirection)));
    float sun = mix(.84 + .10 * n.y, .62 + .46 * diffuse + .08 * n.y, directSun);

    // Incandescent flame: every stock fire texel, or the sprite gusher on Cell 2; fiery smoke base glow
    bool isSmoke = kind > 2.5 && kind < 3.5;
    bool isFlame = (kind > 3.5 && kind < 4.5) ||
                   (kind > 1.5 && kind < 2.5 && hFrac > 0.26 && albedo.r > 0.56 && albedo.r > albedo.b * 1.85);
    bool isSmokeGlow = (isSmoke && hFrac < 0.30 && albedo.r > 0.34 && albedo.r > albedo.b * 1.75);

    vec3 lit;
    if (thermal) {
        if (isFlame) {
            lit = vLight * 1.08; // Blazing incandescent Kuwaiti oil-well beacon in M1IP/M1A2 TIS!
        } else if (isSmoke) {
            // Rising oil-fire smoke plume cools smoothly with altitude in thermal
            float luma = dot(albedo, vec3(0.299, 0.587, 0.114));
            float temp = mix(0.72, 0.34, hFrac) + (luma - 0.15) * 0.25;
            if (isSmokeGlow) temp = max(temp, 0.88);
            lit = vLight * clamp(temp, 0.26, 0.95);
        } else if (kind < 0.5) {
            // Warm operating pumpjack engine/beam
            lit = vLight * (0.48 + 0.14 * dot(albedo, vec3(0.3, 0.5, 0.2)));
        } else {
            // Weathered steel derrick or blackened wellhead iron
            lit = vLight * (0.30 + 0.10 * dot(albedo, vec3(0.3, 0.5, 0.2)));
        }
    } else if (isFlame) {
        // Stock fire frames are drawn dim in the 8-bit palette; boost them so the blaze reads as emissive
        float pulse = (kind > 3.5 ? 1.32 : 1.04) + 0.16 * sin(nowSec * 12.7 + phase * 4.1 + hFrac * 6.0);
        lit = albedo * pulse;
    } else if (night) {
        if (isSmokeGlow) {
            lit = albedo * 0.92;
        } else if (isSmoke) {
            lit = albedo * vec3(0.28, 0.28, 0.32);
        } else {
            lit = albedo * vLight * vec3(0.36, 0.38, 0.50);
        }
    } else if (isSmoke) {
        // Oily black Kuwaiti smoke stays richly dark against desert sand, preserving fiery base glow.
        // The stock wreck smoke is mid-grey, so crude-oil fires darken it further.
        lit = isSmokeGlow ? albedo * 1.05 : albedo * (stockFx ? mix(0.50, 0.66, diffuse) : mix(0.78, 1.05, diffuse));
    } else {
        lit = illuminate(albedo * vLight * sun, delta, n, false);
    }

    float fog = atmosphere.y > atmosphere.x ? clamp((depthW - atmosphere.x) / (atmosphere.y - atmosphere.x), 0., 1.) : 0.;
    vec3 c = mix(haze(lit, delta), fogColor, fog);
    if (atmosphere.z > .05 && abs(atmosphere.z - 1.) > .01) c = pow(max(c, vec3(0.)), vec3(1. / atmosphere.z));
    result = vec4(clamp(c, 0.0, 1.0), 1.0);
    gl_FragDepth = log2(1. + clamp(depthW, .25, 524287.)) / 19.;
}
)GLSL";

GLuint g_poleProg = 0, g_poleVao = 0, g_poleVbo = 0, g_poleInstVbo = 0;
GLuint g_wireProg = 0, g_wireVao = 0, g_wireVbo = 0;
GLuint g_oilProg  = 0, g_oilVao  = 0, g_oilVbo  = 0, g_oilTex = 0;
int g_pylonFirst = 0, g_pylonCount = 0;
int g_poleFirst  = 0, g_poleCount  = 0;
lighting3d::Uniforms g_infraLighting;
lighting3d::Uniforms g_oilLighting;

struct PoleUniforms {
    GLint camera, eye, light, projection, nowSec, thermal, night, fogColor, atmosphere;
} g_pu{};

struct WireUniforms {
    GLint camera, eye, light, projection, thermal, night, fogColor, atmosphere, air, grain;
} g_wu{};

struct OilUniforms {
    GLint camera, eye, light, projection, nowSec, thermal, night, fogColor, atmosphere, oilAtlas, stockFx;
} g_ou{};

std::vector<PoleGpuInst>   g_pylonBatch, g_poleBatch, g_pumpBatch, g_derrickBatch, g_flareBatch;
std::vector<Vec>           g_torches; // flames at the top of refinery flare stacks
std::vector<WireVert>      g_wireBatch;
std::vector<OilCutoutVert> g_oilBatch;

// Stock 1998 art reused from the player's own m1.cat (never redistributed with the mod):
//   fire00..fire13.pcx  : 14-frame burning-vehicle flame loop (left flame of each 256x128 sheet)
//   smok3..smok8.pcx    : 24-frame steady wreck smoke column (4 x 64x128 frames per sheet, fiery base)
//   micro_1.pcx         : grey X-braced steel lattice bay of the stock radio/microwave masts
// Packed below the embedded 1024x256 sprite row into one 1024x1024 atlas:
//   y 256..511 : 16 x 128x128 slots (fire frames 0..13, slot 14 = lattice bay)
//   y 512..895 : 24 x 128x128 slots (smoke frames, 64px column centred in each slot)
constexpr int kOilAtlasW = 1024, kOilAtlasH = 1024;
constexpr int kFireFrames = 14, kSmokeFrames = 24, kLatticeSlot = 14;
bool g_oilStockFx = false;
std::string g_stockCatPath;

static GLuint g_blastTex = 0;
static std::string stockCatalogPath() {
    if (!g_stockCatPath.empty()) return g_stockCatPath;
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH - 1);
    std::string dir = exe;
    dir.resize(dir.find_last_of("\\/") + 1);
    for (const char* rel : {"Game\\m1.cat", "m1.cat", "..\\Game\\m1.cat"}) {
        std::string p = dir + rel;
        if (GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
    }
    return {};
}

// Copies a stock PCX region into a 128x128 atlas slot, bottom-aligned and horizontally centred.
// Palette index 0 (the game's chroma key) becomes alpha 0 with RGB 0, i.e. premultiplied, so the
// shader's rgb/a un-premultiply stays fringe-free under mipmapping exactly like the sprite row.
static void blitStockSlot(std::vector<uint8_t>& atlas, const launcher::PcxTexture256& t,
                          int sx, int sy, int sw, int sh, int slotX, int slotY, int scale) {
    int dw = sw * scale, dh = sh * scale;
    int ox = slotX + (128 - dw) / 2;
    int oy = slotY + 128 - dh;
    for (int y = 0; y < dh; ++y) {
        for (int x = 0; x < dw; ++x) {
            const uint8_t* s = &t.rgba[(size_t(sy + y / scale) * 256 + size_t(sx + x / scale)) * 4];
            uint8_t* d = &atlas[(size_t(oy + y) * kOilAtlasW + size_t(ox + x)) * 4];
            if (s[3]) {
                d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255;
            } else {
                d[0] = d[1] = d[2] = d[3] = 0;
            }
        }
    }
}

// The game locks m1.cat for itself once it runs, so the frames are read while the DLL loads.
static std::map<std::string, launcher::Bytes> g_stockArt;
static bool readStockArt() {
    if (!g_stockArt.empty()) return true;
    const auto path = stockCatalogPath();
    launcher::CatIndex cat;
    if (path.empty() || !cat.open(path)) return false;
    auto take = [&](const std::string& name) {
        for (const char* pre : {"pics\\", "dpics\\"}) {
            auto bytes = cat.readEntry(pre + name);
            if (!bytes.empty()) { g_stockArt[name] = std::move(bytes); return; }
        }
    };
    char name[16];
    for (int i = 0; i < 14; ++i) for (const char* format : {"fire%02d.pcx", "arty%02d.pcx", "expl%03d.pcx", "big%02d.pcx"}) {
        std::snprintf(name, sizeof name, format, i);
        take(name);
    }
    for (int i = 0; i < 9; ++i) take("smok" + std::to_string(i) + ".pcx");
    for (int i = 0; i < 7; ++i) take("hit" + std::to_string(i) + ".pcx");
    take("micro_1.pcx");
    return !g_stockArt.empty();
}
static launcher::PcxTexture256 stockArt(const std::string& name) {
    const auto it = g_stockArt.find(name);
    return it == g_stockArt.end() ? launcher::PcxTexture256{} : launcher::DecodeVehiclePcx(it->second);
}

static bool loadStockOilFx(std::vector<uint8_t>& atlas) {
    if (!readStockArt()) {
        LogPrintf("[WORLD-DYN] m1.cat could not be read (%s, error %lu), oilfields fall back to sprite fire/smoke\n",
                  stockCatalogPath().c_str(), GetLastError());
        return false;
    }
    auto load = stockArt;
    for (int i = 0; i < kFireFrames; ++i) {
        char name[16];
        std::snprintf(name, sizeof(name), "fire%02d.pcx", i);
        auto t = load(name);
        if (!t.valid() || t.srcW < 128 || t.srcH < 128) return false;
        blitStockSlot(atlas, t, 0, 0, 128, 128, (i % 8) * 128, 256 + (i / 8) * 128, 1);
    }
    for (int s = 0; s < kSmokeFrames / 4; ++s) {
        auto t = load("smok" + std::to_string(s + 3) + ".pcx");
        if (!t.valid() || t.srcW < 256 || t.srcH < 128) return false;
        for (int c = 0; c < 4; ++c) {
            int i = s * 4 + c;
            blitStockSlot(atlas, t, c * 64, 0, 64, 128, (i % 8) * 128, 512 + (i / 8) * 128, 1);
        }
    }
    // One grey X-braced bay (posts at x=96 and x=122, chords at rows 28..50), scaled 4x.
    auto lattice = load("micro_1.pcx");
    if (!lattice.valid()) return false;
    blitStockSlot(atlas, lattice, 96, 28, 27, 23, (kLatticeSlot % 8) * 128, 256 + (kLatticeSlot / 8) * 128, 4);
    return true;
}

static void initBlastTexture() {
    if (g_blastTex) return;
    if (!readStockArt()) return;
    constexpr int W = 2048, H = 1536; // see impacts::Reel for the layout
    std::vector<uint8_t> atlas(size_t(W) * H * 4, 0);
    auto copy = [&](const char* name, int sx, int size, int dx, int dy) {
        auto t = stockArt(name);
        if (!t.valid()) return false;
        for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
            const uint8_t* s = &t.rgba[(size_t(y) * 256 + sx + x) * 4];
            if (s[3]) std::memcpy(&atlas[(size_t(dy + y) * W + dx + x) * 4], s, 4);
        }
        return true;
    };
    bool ok = true;
    char name[16];
    for (int i = 0; i < 28; ++i) {
        std::snprintf(name, sizeof name, i < 14 ? "arty%02d.pcx" : "expl%03d.pcx", i % 14);
        ok &= copy(name, 0, 256, i % 8 * 256, i / 8 * 256);
        std::snprintf(name, sizeof name, "big%02d.pcx", i / 2);
        ok &= copy(name, i % 2 * 128, 128, i % 16 * 128, 1024 + i / 16 * 128);
        if (i >= 14) continue;
        std::snprintf(name, sizeof name, "hit%d.pcx", i / 2);
        ok &= copy(name, i % 2 * 128, 128, i * 128, 1280);
        std::snprintf(name, sizeof name, "fire%02d.pcx", i);
        ok &= copy(name, 0, 128, i * 128, 1408);
    }
    LogPrintf("[WORLD-DYN] Long-range bursts from stock explosion frames: %s\n", ok ? "yes" : "no");
    if (!ok) return;
    gl::ActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &g_blastTex);
    glBindTexture(GL_TEXTURE_2D, g_blastTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, atlas.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl::GenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
}

static void initOilAtlas() {
    if (g_oilTex) return;
    static const char png[] =
#include "oilfield_png.inc"
        ;
    int width = 0, height = 0, channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(png),
                                            int(sizeof(png) - 1), &width, &height, &channels, 4);
    if (!pixels || width != 1024 || height != 256) {
        LogPrintf("[WORLD-DYN] Failed to decode oilfield cutout atlas (%dx%d)\n", width, height);
        if (pixels) stbi_image_free(pixels);
        return;
    }
    std::vector<uint8_t> atlas(size_t(kOilAtlasW) * kOilAtlasH * 4, 0);
    std::memcpy(atlas.data(), pixels, size_t(width) * height * 4);
    stbi_image_free(pixels);
    g_oilStockFx = loadStockOilFx(atlas);
    LogPrintf("[WORLD-DYN] Oilfield stock fire/smoke/lattice from m1.cat: %s\n", g_oilStockFx ? "yes" : "no");
    gl::ActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &g_oilTex);
    glBindTexture(GL_TEXTURE_2D, g_oilTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kOilAtlasW, kOilAtlasH, 0, GL_RGBA, GL_UNSIGNED_BYTE, atlas.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl::GenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
}

static Vec paletteLight(const uint32_t* palette, bool thermal) {
    Vec sum{};
    for (int i = 1; i < 255; ++i) {
        auto c = palette[i];
        sum.x += float(c & 255);
        sum.y += float((c >> 8) & 255);
        sum.z += float((c >> 16) & 255);
    }
    float peak = std::max({sum.x, sum.y, sum.z});
    if (peak < 1.f) return {1, 1, 1};
    float base = thermal ? 0.f : .18f;
    float scale = (thermal ? 1.f : std::clamp(peak / 24000.f, .18f, .96f)) / peak;
    return {base + sum.x * scale, base + sum.y * scale, base + sum.z * scale};
}

// Earthworks have to blend with the stock ground at every hour. Palette entries
// 104-111 are its middle tones, so compare them with their clear daytime colour.
static Vec groundLight(const uint32_t* palette, bool dry, bool night) {
    float r=0,g=0,b=0;
    for (int i=104;i<112;++i) {
        r+=float(palette[i]&255);
        g+=float((palette[i]>>8)&255);
        b+=float((palette[i]>>16)&255);
    }
    const Vec day=dry ? Vec{169,152,122} : Vec{63,73,47};
    // The mesh already darkens its own night colours by this much.
    const float k=1.03f/8/(night ? .47f : 1.f);
    auto part=[&](float sum,float full) { return std::clamp(sum*k/full,.05f,1.3f); };
    return {part(r,day.x),part(g,day.y),part(b,day.z)};
}

static bool pointNearAnyBuilding(float xM, float zM, float marginM) {
    int count = std::clamp(mem<int>(addr::g_BuildingCount), 0, 3000);
    for (int i = 0; i < count; ++i) {
        const int* b = &mem<int>(addr::g_BuildingPool + 72 * i);
        if (b[1] == 1 || b[1] == 2) continue;
        float x0 = std::min(b[2], b[5]) / kUnits - marginM;
        float x1 = std::max(b[2], b[5]) / kUnits + marginM;
        float z0 = std::min(b[4], b[7]) / kUnits - marginM;
        float z1 = std::max(b[4], b[7]) / kUnits + marginM;
        if (xM >= x0 && xM <= x1 && zM >= z0 && zM <= z1) return true;
    }
    return false;
}

static bool pointNearAnyTown(float xM, float zM, float extraM) {
    int towns = std::clamp(mem<int>(addr::g_TownCount), 0, 30);
    for (int i = 0; i < towns; ++i) {
        const int* t = &mem<int>(addr::g_TownList + 12 * i);
        float tx = t[1] / kUnits, tz = t[2] / kUnits;
        float r = (t[0] == 1 ? 260.f : t[0] == 2 ? 185.f : t[0] == 3 ? 135.f : 310.f) + extraM;
        float dx = xM - tx, dz = zM - tz;
        if (dx * dx + dz * dz < r * r) return true;
    }
    return false;
}

// Aircraft need the approaches and taxiways clear of poles.
static bool nearRunway(float x, float z) {
    for (const auto& s : installations::active) {
        const auto o = s.world(0, 0), a = s.world(1, 0), b = s.world(0, 1);
        const float u = (x - o.x) * (a.x - o.x) + (z - o.z) * (a.z - o.z), v = (x - o.x) * (b.x - o.x) + (z - o.z) * (b.z - o.z);
        if (s.kind == installations::Kind::Airfield ? std::fabs(u) < 800 && v > -90 && v < 290 : std::fabs(u) < 125 && std::fabs(v) < 105) return true;
    }
    return false;
}

static void addCatenaryWire(std::vector<WireVert>& out, Vec a, Vec b, float sag, float halfW, Vec eye, Vec col) {
    constexpr int kSegs = 8;
    Vec dir = {b.x - a.x, 0.f, b.z - a.z};
    float len = std::sqrt(dir.x * dir.x + dir.z * dir.z);
    if (len < 1.f) return;
    // Ribbon width scales slightly with distance so powerlines stay cleanly visible without aliasing
    Vec mid = {(a.x + b.x) * .5f - eye.x, (a.y + b.y) * .5f - eye.y, (a.z + b.z) * .5f - eye.z};
    float dist = std::sqrt(mid.x * mid.x + mid.y * mid.y + mid.z * mid.z);
    float w = std::max(halfW, std::min(0.32f, dist * 0.00028f));
    Vec side = {-dir.z / len * w, 0.f, dir.x / len * w};
    Vec prev = a;
    for (int s = 1; s <= kSegs; ++s) {
        float t = float(s) / float(kSegs);
        float droop = 4.f * t * (1.f - t) * sag;
        Vec cur = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t - droop, a.z + (b.z - a.z) * t};
        // Crossed horizontal + vertical thin ribbon so wire reads from both ground and overhead views
        Vec p0 = {prev.x - side.x, prev.y, prev.z - side.z};
        Vec p1 = {prev.x + side.x, prev.y, prev.z + side.z};
        Vec c0 = {cur.x - side.x, cur.y, cur.z - side.z};
        Vec c1 = {cur.x + side.x, cur.y, cur.z + side.z};
        out.push_back({p0, col}); out.push_back({p1, col}); out.push_back({c1, col});
        out.push_back({p0, col}); out.push_back({c1, col}); out.push_back({c0, col});
        Vec q0 = {prev.x, prev.y - w, prev.z};
        Vec q1 = {prev.x, prev.y + w, prev.z};
        Vec d0 = {cur.x, cur.y - w, cur.z};
        Vec d1 = {cur.x, cur.y + w, cur.z};
        out.push_back({q0, col}); out.push_back({q1, col}); out.push_back({d1, col});
        out.push_back({q0, col}); out.push_back({d1, col}); out.push_back({d0, col});
        prev = cur;
    }
}

static void updatePoleCrush(uint32_t ticks) {
    if (ticks == infra.lastCrushTick) return;
    infra.lastCrushTick = ticks;
    float nowSec = ticks * 0.01f;
    int count = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < count; ++i) {
        uint32_t p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (p < 0x10000 || p >= 0x80000000u || mem<int>(p + 0x38) != 1) continue;
        float vx = mem<int>(p + 0x40) / kUnits;
        float vz = mem<int>(p + 0x48) / kUnits;
        float angle = mem<uint32_t>(p + 0x4C) * (6.28318530718f / 4294967296.f);
        float fx = -std::sin(angle), fz = -std::cos(angle);
        int tx = infra.clampTile(vx, infra.x0);
        int tz = infra.clampTile(vz, infra.z0);
        for (int dz = -1; dz <= 1; ++dz) {
            int nz = tz + dz;
            if (nz < 0 || nz >= kGrid) continue;
            for (int dx = -1; dx <= 1; ++dx) {
                int nx = tx + dx;
                if (nx < 0 || nx >= kGrid) continue;
                auto& tile = infra.tiles[nz * kGrid + nx];
                for (auto& pole : tile.poles) {
                    if (pole.fallTime > 0.f) continue;
                    float ox = pole.pos.x - vx, oz = pole.pos.z - vz;
                    if (ox * ox + oz * oz > 9.5f) continue; // ~3.1m crush radius
                    float d = std::sqrt(ox * ox + oz * oz);
                    pole.fallX = d > 0.25f ? (ox / d) : fx;
                    pole.fallZ = d > 0.25f ? (oz / d) : fz;
                    pole.fallTime = nowSec > 0.01f ? nowSec : 0.01f;
                }
            }
        }
    }
}

// ==================== Hooks ====================

using FopenFn = void*(__cdecl*)(const char*, const char*);
using AddRoadFileFn = void(__cdecl*)(int, int, int, int, int);

static void addPipeSpan(std::vector<WireVert>& out, Vec a, Vec b, float halfW, Vec col) {
    Vec dir = {b.x - a.x, 0.f, b.z - a.z};
    float len = std::sqrt(dir.x * dir.x + dir.z * dir.z);
    if (len < 2.f) return;
    Vec side = {-dir.z / len * halfW, 0.f, dir.x / len * halfW};
    Vec topCol  = {col.x * 1.12f, col.y * 1.12f, col.z * 1.10f};
    Vec sideCol = {col.x * 0.78f, col.y * 0.78f, col.z * 0.76f};
    Vec pierCol = {0.42f, 0.39f, 0.34f};

    // Raised horizontal pipe box-ribbon (top & vertical walls)
    Vec aL = {a.x - side.x, a.y + halfW * 0.7f, a.z - side.z};
    Vec aR = {a.x + side.x, a.y + halfW * 0.7f, a.z + side.z};
    Vec bL = {b.x - side.x, b.y + halfW * 0.7f, b.z - side.z};
    Vec bR = {b.x + side.x, b.y + halfW * 0.7f, b.z + side.z};
    out.push_back({aL, topCol}); out.push_back({aR, topCol}); out.push_back({bR, topCol});
    out.push_back({aL, topCol}); out.push_back({bR, topCol}); out.push_back({bL, topCol});

    Vec aB = {a.x, a.y - halfW, a.z}, aT = {a.x, a.y + halfW, a.z};
    Vec bB = {b.x, b.y - halfW, b.z}, bT = {b.x, b.y + halfW, b.z};
    out.push_back({aB, sideCol}); out.push_back({aT, sideCol}); out.push_back({bT, sideCol});
    out.push_back({aB, sideCol}); out.push_back({bT, sideCol}); out.push_back({bB, sideCol});

    // Concrete pipe support stanchions every ~26m down to the ground
    int piers = std::max(2, int(len / 26.f));
    for (int i = 1; i < piers; ++i) {
        float t = float(i) / float(piers);
        Vec p = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
        Vec sL = {p.x - side.x * 0.75f, p.y - 1.65f, p.z - side.z * 0.75f};
        Vec sR = {p.x + side.x * 0.75f, p.y - 1.65f, p.z + side.z * 0.75f};
        Vec tL = {p.x - side.x * 0.75f, p.y - halfW * 0.4f, p.z - side.z * 0.75f};
        Vec tR = {p.x + side.x * 0.75f, p.y - halfW * 0.4f, p.z + side.z * 0.75f};
        out.push_back({sL, pierCol}); out.push_back({sR, pierCol}); out.push_back({tR, pierCol});
        out.push_back({sL, pierCol}); out.push_back({tR, pierCol}); out.push_back({tL, pierCol});
    }
}

static void detectTheaterFromPath(const char* path) {
    if (!path || !path[0]) return;
    char low[260];
    size_t n = 0;
    for (; path[n] && n + 1 < sizeof(low); ++n) {
        unsigned char c = static_cast<unsigned char>(path[n]);
        low[n] = (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : char(c);
    }
    low[n] = '\0';
    if (std::strstr(low, "iraq")) {
        infra.activeTheater = WorldTheater::GulfOil;
    } else if (std::strstr(low, "egypt") || std::strstr(low, "lybia") || std::strstr(low, "ntc")) {
        infra.activeTheater = WorldTheater::NorthAfrica;
    } else if (std::strstr(low, "poland") || std::strstr(low, "mold") || std::strstr(low, "vlad")) {
        infra.activeTheater = WorldTheater::EuroTemperate;
    }
}

// The exercise uses a temporary 65x65 map. Keep all vertices supporting
// the 6 km firing circle level, then blend back to the real terrain.
static void levelRange(int* heights,float x0,float z0,float x,float z) {
    float h=sampleGround(heights,x,z,x0,z0)*kUnits;
    for (int j=0;j<kVerts;j++) for (int i=0;i<kVerts;i++) {
        float d=std::hypot(x0+i*kTileM-x,z0+j*kTileM-z);
        float t=std::clamp((d-7200.f)/4500.f,0.f,1.f);
        if (t>=1) continue;
        auto& v=heights[j*kVerts+i];
        v=int(std::lround(h+(v-h)*(t*t*(3-2*t))));
    }
    updateSectorElevationStats();
}

static void* __cdecl Hook_OpenObjectsTxt(const char* path, const char* mode) {
    // Runs right after height.dat, terrain.dat, treerun.dat & world.txt finish loading
    // and immediately before objects.txt places roads, towns, buildings & 2D contours.
    detectTheaterFromPath(path);
    WorldDynamicEnhanceRelief();
    if (range::levelIraqRange() && mem<int>(addr::g_WorldTileSize)==int(kTileM*kUnits)) {
        const auto& map=range::sites[0];
        levelRange(&mem<int>(addr::g_WorldHeights),mem<int>(addr::g_WorldOriginX)/kUnits,
                   mem<int>(addr::g_WorldOriginZ)/kUnits,map.x*100.f,map.z*100.f);
    }
    return reinterpret_cast<FopenFn>(addr::CrtFopen)(path, mode);
}

static void __cdecl Hook_AddRoadFromFile(int type, int x1, int z1, int x2, int z2) {
    if (g_cfg.smartRoads) {
        int dx = x2 - x1, dz = z2 - z1;
        // Skip degenerate zero-length road stubs shipped in stock objects.txt
        if (std::abs(dx) < 10 * 256 && std::abs(dz) < 10 * 256) return;
    }
    reinterpret_cast<AddRoadFileFn>(addr::AddRoadFromFile)(type, x1, z1, x2, z2);
}

} // namespace world_dyn

WorldTheater WorldDynamicGetTheater() {
    return world_dyn::infra.activeTheater;
}

void WorldDynamicSetTheater(WorldTheater t) {
    world_dyn::infra.activeTheater = t;
}

void WorldDynamicInstallHooks() {
    if (!world_dyn::readStockArt()) LogPrintf("[WORLD-DYN] Stock explosion art is not readable\n");
    bool okOpen = InstallCallVerified(addr::CallOpenObjectsTxt, addr::CrtFopen,
                                      reinterpret_cast<void*>(&world_dyn::Hook_OpenObjectsTxt));
    bool okRoad = InstallCallVerified(addr::CallAddRoadFromFile, addr::AddRoadFromFile,
                                      reinterpret_cast<void*>(&world_dyn::Hook_AddRoadFromFile));
    LogPrintf("[WORLD-DYN] Relief & SmartRoad hooks (PreObjects=%s, RoadFilter=%s, relief=%d, detail=%d, powerlines=%d, roads=%d)\n",
              okOpen ? "OK" : "SKIP", okRoad ? "OK" : "SKIP",
              g_cfg.terrainRelief, g_cfg.terrainDetail ? 1 : 0,
              g_cfg.worldPowerlines ? 1 : 0, g_cfg.smartRoads ? 1 : 0);
}

void WorldDynamicEnhanceRelief() {
    using namespace world_dyn;
    if (mem<int>(addr::g_WorldTileSize) != int(kTileM * kUnits)) return;
    int* heights = &mem<int>(addr::g_WorldHeights);
    // The game loads 64 of the 65 rows and columns. The last ones kept the previous map, so the relief below
    // came out differently on two PCs that had not played the same battles before.
    for (int i = 0; i < kVerts; ++i) heights[i * kVerts + kGrid] = heights[i * kVerts + kGrid - 1];
    std::memcpy(heights + kGrid * kVerts, heights + (kGrid - 1) * kVerts, kVerts * sizeof *heights);
    if (g_cfg.terrainRelief <= 0) {
        updateSectorElevationStats();
        return;
    }

    const int* terrain = &mem<int>(addr::g_WorldTerrainGrid);
    const float orgX = float(mem<int>(addr::g_WorldOriginX)) / kUnits;
    const float orgZ = float(mem<int>(addr::g_WorldOriginZ)) / kUnits;
    const int mode = std::clamp(g_cfg.terrainRelief, 0, 2);
    const float gain = (mode == 2) ? 2.75f : 1.90f;
    const float waveAmp = (mode == 2) ? 28.0f : 16.5f;
    const float maxStepM = (mode == 2) ? 122.0f : 84.0f; // <= ~9.2 deg / ~6.4 deg across 750m tile

    // 1. Lock any vertex touching a lake/water triangle (terrain == 7) so water stays 100% flat!
    uint8_t waterDist[kVerts * kVerts];
    std::memset(waterDist, 2, sizeof(waterDist));
    for (int tz = 0; tz < kGrid; ++tz) {
        for (int tx = 0; tx < kGrid; ++tx) {
            int base = (tz * kGrid + tx) * 2;
            if (terrain[base] != 7 && terrain[base + 1] != 7) continue;
            waterDist[tz * kVerts + tx] = 0;
            waterDist[tz * kVerts + (tx + 1)] = 0;
            waterDist[(tz + 1) * kVerts + tx] = 0;
            waterDist[(tz + 1) * kVerts + (tx + 1)] = 0;
        }
    }
    // 1-ring smooth basin shoulder around water
    for (int vz = 0; vz < kVerts; ++vz) {
        for (int vx = 0; vx < kVerts; ++vx) {
            if (waterDist[vz * kVerts + vx] == 0) continue;
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = vx + dx, nz = vz + dz;
                    if (nx >= 0 && nx < kVerts && nz >= 0 && nz < kVerts &&
                        waterDist[nz * kVerts + nx] == 0) {
                        waterDist[vz * kVerts + vx] = 1;
                    }
                }
            }
        }
    }

    // 2. Compute sector mean elevation of dry vertices
    double sumDry = 0.0;
    int dryCount = 0;
    float origM[kVerts * kVerts];
    for (int i = 0; i < kVerts * kVerts; ++i) {
        origM[i] = float(heights[i]) / kUnits;
        if (waterDist[i] != 0) {
            sumDry += origM[i];
            ++dryCount;
        }
    }
    const float meanM = dryCount > 0 ? float(sumDry / double(dryCount)) : 50.f;

    // 3. Amplify local DEM relief + add world-continuous rolling ridges & valleys
    float outM[kVerts * kVerts];
    for (int vz = 0; vz < kVerts; ++vz) {
        for (int vx = 0; vx < kVerts; ++vx) {
            int idx = vz * kVerts + vx;
            if (waterDist[idx] == 0) {
                outM[idx] = origM[idx];
                continue;
            }
            float wx = orgX + vx * kTileM;
            float wz = orgZ + vz * kTileM;
            // Deterministic multi-axis rolling ridge/valley undulation in absolute world coordinates
            float w1 = std::sin(wx * 0.00185f + wz * 0.00112f + 0.7f);
            float w2 = std::cos(wx * 0.00095f - wz * 0.00230f + 1.9f);
            float w3 = std::sin((wx - wz) * 0.00275f + 2.4f) * 0.55f;
            float ridge = (w1 * 0.55f + w2 * 0.45f + w3 * 0.35f) * waveAmp;
            float blend = (waterDist[idx] == 1) ? 0.35f : 1.0f;
            float target = meanM + (origM[idx] - meanM) * gain + ridge;
            // Keep valleys naturally above water floor and non-negative
            outM[idx] = std::max(2.0f, origM[idx] + (target - origM[idx]) * blend);
        }
    }

    // 4. Tank-safe slope limiter (3 relaxation passes; never moves water vertices)
    for (int pass = 0; pass < 3; ++pass) {
        for (int vz = 0; vz < kVerts; ++vz) {
            for (int vx = 0; vx < kVerts; ++vx) {
                int i = vz * kVerts + vx;
                auto relax = [&](int j) {
                    float diff = outM[i] - outM[j];
                    if (std::fabs(diff) <= maxStepM) return;
                    float excess = (diff > 0 ? diff - maxStepM : diff + maxStepM);
                    if (waterDist[i] == 0) {
                        outM[j] += excess;
                    } else if (waterDist[j] == 0) {
                        outM[i] -= excess;
                    } else {
                        outM[i] -= excess * 0.5f;
                        outM[j] += excess * 0.5f;
                    }
                };
                if (vx + 1 < kVerts) relax(i + 1);
                if (vz + 1 < kVerts) relax(i + kVerts);
            }
        }
    }

    int minH = 0x7FFFFFFF;
    float minM = 1e9f, maxM = -1e9f;
    for (int i = 0; i < kVerts * kVerts; ++i) {
        int h = std::max(0, int(std::lround(outM[i] * kUnits)));
        heights[i] = h;
        minH = std::min(minH, h);
        minM = std::min(minM, outM[i]);
        maxM = std::max(maxM, outM[i]);
    }
    mem<int>(addr::g_WorldMinHeight) = minH;
    updateSectorElevationStats();

    // Carve natural whole-tile glades & maneuver corridors through oversized dense-forest masses
    // using smooth low-frequency 2D value noise (never random half-tile sawtooth triangles!).
    // Runs before objects.txt & PostObjectsLoad so 2D map, 3D terrain, foliage, LOS & pathfinding stay 100% in sync.
    int* terrMut = &mem<int>(addr::g_WorldTerrainGrid);
    int origForest = 0, clearedForest = 0;
    uint8_t isForest[kGrid * kGrid * 2];
    for (int i = 0; i < kGrid * kGrid * 2; ++i) {
        isForest[i] = IsDenseForest(terrMut[i]) ? 1 : 0;
        origForest += isForest[i];
    }
    if (origForest > 20) {
        auto hash2 = [](int x, int z) -> float {
            uint32_t h = uint32_t(x * 73856093) ^ uint32_t(z * 19349663) ^ 0x9E3779B9u;
            h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15;
            return float(h & 0xFFFFu) / 65535.f;
        };
        auto smoothNoise = [&](float fx, float fz) -> float {
            int ix = int(std::floor(fx)), iz = int(std::floor(fz));
            float u = fx - ix, v = fz - iz;
            u = u * u * (3.f - 2.f * u);
            v = v * v * (3.f - 2.f * v);
            float a = hash2(ix, iz),     b = hash2(ix + 1, iz);
            float c = hash2(ix, iz + 1), d = hash2(ix + 1, iz + 1);
            return (a * (1.f - u) + b * u) * (1.f - v) + (c * (1.f - u) + d * u) * v;
        };
        const int baseTx = int(std::lround(orgX / kTileM));
        const int baseTz = int(std::lround(orgZ / kTileM));
        for (int tz = 0; tz < kGrid; ++tz) {
            for (int tx = 0; tx < kGrid; ++tx) {
                int i0 = (tz * kGrid + tx) * 2;
                if (!isForest[i0] && !isForest[i0 + 1]) continue;
                // Count dense-forest triangles in the 3x3 tile neighborhood (max 18 tris)
                int nbr = 0;
                for (int dz = -1; dz <= 1; ++dz) {
                    int nz = tz + dz;
                    if (nz < 0 || nz >= kGrid) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        int nx = tx + dx;
                        if (nx < 0 || nx >= kGrid) continue;
                        nbr += isForest[(nz * kGrid + nx) * 2 + 0] + isForest[(nz * kGrid + nx) * 2 + 1];
                    }
                }
                // Carve whole tiles coherently along smooth noise valleys so woods stay rounded & organic
                float n = smoothNoise((baseTx + tx) * 0.42f, (baseTz + tz) * 0.42f);
                bool carveTile = (nbr >= 12 && n > 0.52f) || (nbr >= 9 && n > 0.63f);
                if (carveTile) {
                    if (isForest[i0])     { terrMut[i0]     = 0; ++clearedForest; }
                    if (isForest[i0 + 1]) { terrMut[i0 + 1] = 0; ++clearedForest; }
                }
            }
        }
    }
    LogPrintf("[WORLD-DYN] Enhanced terrain relief (mode=%d gain=%.2fx): elev=[%.1fm..%.1fm] mean=%.1fm (forests: %d -> %d tris)\n",
              mode, gain, minM, maxM, lighting3d::scene.meanWorldY, origForest, origForest - clearedForest);
}

struct PlannedRoad {
    int type;
    float x1, z1, x2, z2;
};

namespace world_dyn {

static std::vector<PlannedRoad> planRoadNetwork(TerrainQuery terrain) {
    std::vector<PlannedRoad> out;
    if (!g_cfg.smartRoads || !terrain) return out;
    if (mem<int>(addr::g_WorldTileSize) != int(kTileM * kUnits)) return out;

    const float x0 = float(mem<int>(addr::g_WorldOriginX)) / kUnits;
    const float z0 = float(mem<int>(addr::g_WorldOriginZ)) / kUnits;
    const float x1 = x0 + kGrid * kTileM;
    const float z1 = z0 + kGrid * kTileM;
    const int* heights = &mem<int>(addr::g_WorldHeights);

    // Active mission battle box (typically ~10x10km); fall back to central 10x10km if unset in synthetic tests
    float bx0 = float(mem<int>(addr::g_BattleMinX)) / kUnits;
    float bx1 = float(mem<int>(addr::g_BattleMaxX)) / kUnits;
    float bz0 = float(mem<int>(addr::g_BattleMinZ)) / kUnits;
    float bz1 = float(mem<int>(addr::g_BattleMaxZ)) / kUnits;
    if (bx1 - bx0 < 1500.f || bz1 - bz0 < 1500.f ||
        bx0 < x0 - 100.f || bx1 > x1 + 100.f || bz0 < z0 - 100.f || bz1 > z1 + 100.f) {
        bx0 = x0 + 19000.f; bx1 = x0 + 29000.f;
        bz0 = z0 + 19000.f; bz1 = z0 + 29000.f;
    }
    bx0 = std::clamp(bx0, x0 + 150.f, x1 - 150.f);
    bx1 = std::clamp(bx1, x0 + 150.f, x1 - 150.f);
    bz0 = std::clamp(bz0, z0 + 150.f, z1 - 150.f);
    bz1 = std::clamp(bz1, z0 + 150.f, z1 - 150.f);

    struct TownNode {
        int type;
        float x, z;
        float streetR;
        std::vector<std::pair<float, float>> anchors; // outer endpoints of this town's own local streets
        bool connected = false;
    };
    std::vector<TownNode> towns;
    int townCount = std::clamp(mem<int>(addr::g_TownCount), 0, 30);
    for (int i = 0; i < townCount; ++i) {
        const int* t = &mem<int>(addr::g_TownList + 12 * i);
        float tx = t[1] / kUnits, tz = t[2] / kUnits;
        if (tx < bx0 + 120.f || tx > bx1 - 120.f || tz < bz0 + 120.f || tz > bz1 - 120.f) continue;
        float r = (t[0] == 1 ? 290.f : t[0] == 2 ? 220.f : 185.f);
        towns.push_back({t[0], tx, tz, r, {}, false});
    }
    if (towns.empty()) return out;

    struct RSeg { float ax, az, bx, bz; };
    std::vector<RSeg> extRoads;
    int roadCount = std::clamp(mem<int>(addr::g_RoadCount), 0, 4096);
    for (int i = 0; i < roadCount; ++i) {
        const int* r = &mem<int>(addr::g_RoadSegments + 20 * i);
        float ax = r[0] / kUnits, az = r[1] / kUnits, bx = r[2] / kUnits, bz = r[3] / kUnits;
        float dx = bx - ax, dz = bz - az;
        if (dx * dx + dz * dz < 100.f) continue;

        // Check if this segment is merely an interior street inside a single town
        int ownerTown = -1;
        for (int ti = 0; ti < int(towns.size()); ++ti) {
            float lim = towns[ti].streetR + 85.f;
            float lim2 = lim * lim;
            float da2 = (ax - towns[ti].x) * (ax - towns[ti].x) + (az - towns[ti].z) * (az - towns[ti].z);
            float db2 = (bx - towns[ti].x) * (bx - towns[ti].x) + (bz - towns[ti].z) * (bz - towns[ti].z);
            if (da2 <= lim2 && db2 <= lim2) {
                ownerTown = ti;
                break;
            }
        }
        if (ownerTown >= 0) {
            towns[ownerTown].anchors.push_back({ax, az});
            towns[ownerTown].anchors.push_back({bx, bz});
        } else {
            extRoads.push_back({ax, az, bx, bz});
        }
    }

    auto isBlockedPt = [&](float wx, float wz) -> bool {
        if (wx < x0 + 40.f || wx > x1 - 40.f || wz < z0 + 40.f || wz > z1 - 40.f) return true;
        int tt = terrain(int(std::lround(wx * kUnits)), int(std::lround(wz * kUnits)));
        return tt == 7 || IsDenseForest(tt);
    };

    auto nearAnyTown = [&](float wx, float wz, float padM) -> bool {
        for (const auto& t : towns) {
            float r = t.streetR + padM;
            float dx = wx - t.x, dz = wz - t.z;
            if (dx * dx + dz * dz <= r * r) return true;
        }
        return false;
    };

    // Build fast 150m terrain-awareness grid covering active battle box (+600m border)
    constexpr float kCell = 150.f;
    float gx0 = std::max(x0 + 150.f, bx0 - 600.f);
    float gz0 = std::max(z0 + 150.f, bz0 - 600.f);
    float gx1 = std::min(x1 - 150.f, bx1 + 600.f);
    float gz1 = std::min(z1 - 150.f, bz1 + 600.f);
    int gw = std::clamp(int(std::ceil((gx1 - gx0) / kCell)) + 1, 8, 96);
    int gh = std::clamp(int(std::ceil((gz1 - gz0) / kCell)) + 1, 8, 96);
    std::vector<uint8_t> cellFlag(gw * gh, 0); // 0=open, 1=margin near forest/water, 2=blocked
    std::vector<float> cellH(gw * gh, 0.f);
    std::vector<uint8_t> cellHasRoad(gw * gh, 0);

    auto cellPos = [&](int cx, int cz) -> std::pair<float, float> {
        return {gx0 + cx * kCell, gz0 + cz * kCell};
    };
    auto toCell = [&](float wx, float wz) -> std::pair<int, int> {
        int cx = std::clamp(int(std::lround((wx - gx0) / kCell)), 0, gw - 1);
        int cz = std::clamp(int(std::lround((wz - gz0) / kCell)), 0, gh - 1);
        return {cx, cz};
    };

    for (int cz = 0; cz < gh; ++cz) {
        for (int cx = 0; cx < gw; ++cx) {
            auto [wx, wz] = cellPos(cx, cz);
            cellH[cz * gw + cx] = sampleGround(heights, wx, wz, x0, z0);
            bool inTown = nearAnyTown(wx, wz, 20.f);
            // Keep road cells strictly clear of 45-degree forest/lake diagonals (+-52m hard clearance outside towns!)
            bool nearHard = !inTown && (
                isBlockedPt(wx + 52.f, wz) || isBlockedPt(wx - 52.f, wz) ||
                isBlockedPt(wx, wz + 52.f) || isBlockedPt(wx, wz - 52.f));
            if (isBlockedPt(wx, wz) || nearHard) {
                cellFlag[cz * gw + cx] = 2;
            } else if (isBlockedPt(wx + 95.f, wz) || isBlockedPt(wx - 95.f, wz) ||
                       isBlockedPt(wx, wz + 95.f) || isBlockedPt(wx, wz - 95.f)) {
                cellFlag[cz * gw + cx] = 1;
            }
        }
    }

    auto markRoadOnGrid = [&](float ax, float az, float bx, float bz) {
        float dist = std::hypot(bx - ax, bz - az);
        int steps = std::max(1, int(dist / (kCell * 0.6f)));
        for (int k = 0; k <= steps; ++k) {
            float f = float(k) / float(steps);
            auto [cx, cz] = toCell(ax + (bx - ax) * f, az + (bz - az) * f);
            cellHasRoad[cz * gw + cx] = 1;
        }
    };
    for (const auto& s : extRoads) markRoadOnGrid(s.ax, s.az, s.bx, s.bz);

    auto segmentClear = [&](float ax, float az, float bx, float bz, bool checkMargin) -> bool {
        float dist = std::hypot(bx - ax, bz - az);
        if (dist < 1.f) return true;
        float nx = -(bz - az) / dist, nz = (bx - ax) / dist;
        int steps = std::max(4, int(dist / 42.f));
        for (int k = 1; k < steps; ++k) {
            float f = float(k) / float(steps);
            float px = ax + (bx - ax) * f;
            float pz = az + (bz - az) * f;
            if (isBlockedPt(px, pz)) return false;
            if (checkMargin && !nearAnyTown(px, pz, 20.f)) {
                if (isBlockedPt(px + nx * 26.f, pz + nz * 26.f) ||
                    isBlockedPt(px - nx * 26.f, pz - nz * 26.f)) {
                    return false;
                }
            }
        }
        return true;
    };

    // Terrain-aware 8-connected A* router that avoids water & dense forests and follows gentle valleys
    auto routeRoad = [&](float sx, float sz, float ex, float ez, std::vector<std::pair<float, float>>& poly) -> bool {
        poly.clear();
        auto [scx, scz] = toCell(sx, sz);
        auto [ecx, ecz] = toCell(ex, ez);
        const int N = gw * gh;
        const int sIdx = scz * gw + scx;
        const int eIdx = ecz * gw + ecx;
        if (sIdx == eIdx) return false;

        std::vector<float> gScore(N, 1e30f);
        std::vector<int> parent(N, -1);
        using QItem = std::pair<float, int>;
        std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> pq;
        gScore[sIdx] = 0.f;
        pq.push({std::hypot(float(ecx - scx), float(ecz - scz)) * kCell, sIdx});

        static constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
        static constexpr int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
        static constexpr float kStep[8] = {1.f, 1.f, 1.f, 1.f, 1.4142135f, 1.4142135f, 1.4142135f, 1.4142135f};

        bool found = false;
        while (!pq.empty()) {
            auto [fCur, u] = pq.top();
            pq.pop();
            if (u == eIdx) { found = true; break; }
            int ux = u % gw, uz = u / gw;
            if (fCur > gScore[u] + std::hypot(float(ecx - ux), float(ecz - uz)) * kCell * 1.15f + 1.f) continue;

            for (int d = 0; d < 8; ++d) {
                int vx = ux + kDx[d], vz = uz + kDz[d];
                if (vx < 0 || vx >= gw || vz < 0 || vz >= gh) continue;
                int v = vz * gw + vx;
                // Hard-block water and dense forest (except exact start/end cell inside a town)
                if (cellFlag[v] == 2 && v != eIdx) continue;
                // Prevent diagonal corner-cutting AND verify the edge itself never clips a 45-deg forest/lake tip!
                if (d >= 4 && (cellFlag[uz * gw + vx] == 2 || cellFlag[vz * gw + ux] == 2)) continue;
                auto [upx, upz] = cellPos(ux, uz);
                auto [vpx, vpz] = cellPos(vx, vz);
                if (v != eIdx && !segmentClear(upx, upz, vpx, vpz, false)) continue;

                float edge = kStep[d] * kCell;
                float dh = std::fabs(cellH[v] - cellH[u]);
                edge += dh * 6.5f; // valley-following slope preference
                if (cellFlag[v] == 1) edge += 140.f; // stay comfortably off forest/water margins
                if (cellHasRoad[v]) edge *= 0.72f;   // prefer merging with existing road corridors

                float ng = gScore[u] + edge;
                if (ng < gScore[v]) {
                    gScore[v] = ng;
                    parent[v] = u;
                    float h = std::hypot(float(ecx - vx), float(ecz - vz)) * kCell;
                    pq.push({ng + h, v});
                }
            }
        }
        if (!found) return false;

        std::vector<std::pair<float, float>> raw;
        for (int cur = eIdx; cur != -1; cur = parent[cur]) {
            raw.push_back(cellPos(cur % gw, cur / gw));
            if (cur == sIdx) break;
        }
        std::reverse(raw.begin(), raw.end());
        if (raw.size() < 2) return false;
        raw.front() = {sx, sz};
        raw.back()  = {ex, ez};

        // Smooth grid zig-zags into clean valley-following legs via greedy LOS shortcutting
        poly.push_back(raw[0]);
        size_t i = 0;
        while (i + 1 < raw.size()) {
            size_t best = i + 1;
            for (size_t j = std::min(raw.size() - 1, i + 7); j > i + 1; --j) {
                float dist = std::hypot(raw[j].first - raw[i].first, raw[j].second - raw[i].second);
                if (dist > 780.f) continue;
                float hA = sampleGround(heights, raw[i].first, raw[i].second, x0, z0);
                float hB = sampleGround(heights, raw[j].first, raw[j].second, x0, z0);
                if (dist > 250.f && std::fabs(hB - hA) / dist > 0.085f) continue;
                if (segmentClear(raw[i].first, raw[i].second, raw[j].first, raw[j].second, true)) {
                    best = j;
                    break;
                }
            }
            poly.push_back(raw[best]);
            i = best;
        }
        return poly.size() >= 2;
    };

    auto emitPolyline = [&](int roadType, const std::vector<std::pair<float, float>>& poly) {
        // Subdivide into <=235m legs so M1TP2's AddRoad (which bisects >250m with random +-15 deg bends)
        // follows our exact terrain-cleared valley polyline without kinking into lakes or dense forest!
        for (size_t k = 0; k + 1 < poly.size(); ++k) {
            float ax = poly[k].first, az = poly[k].second;
            float bx = poly[k + 1].first, bz = poly[k + 1].second;
            float dist = std::hypot(bx - ax, bz - az);
            if (dist < 25.f) continue;
            int sub = std::max(1, int(std::ceil(dist / 235.f)));
            for (int s = 0; s < sub; ++s) {
                float f0 = float(s) / float(sub);
                float f1 = float(s + 1) / float(sub);
                float sx = ax + (bx - ax) * f0, sz = az + (bz - az) * f0;
                float ex = ax + (bx - ax) * f1, ez = az + (bz - az) * f1;
                out.push_back({roadType, sx, sz, ex, ez});
                extRoads.push_back({sx, sz, ex, ez});
                markRoadOnGrid(sx, sz, ex, ez);
            }
        }
    };

    auto pickTownAnchor = [&](const TownNode& t, float targetX, float targetZ) -> std::pair<float, float> {
        float bestX = t.x, bestZ = t.z;
        float bestD2 = (t.x - targetX) * (t.x - targetX) + (t.z - targetZ) * (t.z - targetZ);
        for (const auto& a : t.anchors) {
            if (isBlockedPt(a.first, a.second)) continue;
            float d2 = (a.first - targetX) * (a.first - targetX) + (a.second - targetZ) * (a.second - targetZ);
            if (d2 < bestD2) {
                bestD2 = d2;
                bestX = a.first;
                bestZ = a.second;
            }
        }
        return {bestX, bestZ};
    };

    auto nearestExtRoadPt = [&](float tx, float tz, float& outX, float& outZ) -> float {
        float bestD2 = 1e30f;
        outX = tx; outZ = tz;
        for (const auto& s : extRoads) {
            float dx = s.bx - s.ax, dz = s.bz - s.az;
            float l2 = dx * dx + dz * dz;
            if (l2 < 1.f) continue;
            float u = std::clamp(((tx - s.ax) * dx + (tz - s.az) * dz) / l2, 0.f, 1.f);
            float px = s.ax + dx * u, pz = s.az + dz * u;
            float d2 = (tx - px) * (tx - px) + (tz - pz) * (tz - pz);
            if (d2 < bestD2) {
                bestD2 = d2;
                outX = px;
                outZ = pz;
            }
        }
        return bestD2 < 1e29f ? std::sqrt(bestD2) : 1e9f;
    };

    const bool hadStockHighways = !extRoads.empty();
    // A map file joins a site to where a highway should be, but the game bends long highways at
    // random, so the link often stops in a field. Such loose ends do not count as a way out.
    if (hadStockHighways) {
        const int n = int(extRoads.size());
        std::vector<int> group(n);
        for (int i = 0; i < n; ++i) group[i] = i;
        auto root = [&](int i) { while (group[i] != i) i = group[i] = group[group[i]]; return i; };
        auto onto = [](float px, float pz, const RSeg& s) {
            const float dx = s.bx - s.ax, dz = s.bz - s.az;
            const float u = std::clamp(((px - s.ax) * dx + (pz - s.az) * dz) / std::max(1.f, dx * dx + dz * dz), 0.f, 1.f);
            return std::hypot(px - s.ax - dx * u, pz - s.az - dz * u) < 14.f;
        };
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < i; ++j) {
                const auto &a = extRoads[i], &b = extRoads[j];
                if (std::min(a.ax, a.bx) > std::max(b.ax, b.bx) + 14 || std::max(a.ax, a.bx) < std::min(b.ax, b.bx) - 14 ||
                    std::min(a.az, a.bz) > std::max(b.az, b.bz) + 14 || std::max(a.az, a.bz) < std::min(b.az, b.bz) - 14) continue;
                if (onto(a.ax, a.az, b) || onto(a.bx, a.bz, b) || onto(b.ax, b.az, a) || onto(b.bx, b.bz, a)) group[root(i)] = root(j);
            }
        std::vector<float> length(n, 0.f);
        for (int i = 0; i < n; ++i) length[root(i)] += std::hypot(extRoads[i].bx - extRoads[i].ax, extRoads[i].bz - extRoads[i].az);
        if (*std::max_element(length.begin(), length.end()) >= 1500.f) {
            std::vector<RSeg> highways;
            for (int i = 0; i < n; ++i) if (length[root(i)] >= 1500.f) highways.push_back(extRoads[i]);
            extRoads = std::move(highways);
        }
    }

    // A town is served when a highway crosses its streets or meets the end of one. One that only
    // passes by gets joined below. Blocks whose avenues meet share their highway.
    for (auto& t : towns) {
        float rx, rz;
        const float d = nearestExtRoadPt(t.x, t.z, rx, rz);
        t.connected = d <= (t.type <= 3 && !t.anchors.empty() ? t.streetR * .45f : t.streetR + 140.f);
        for (const auto& a : t.anchors) t.connected |= nearestExtRoadPt(a.first, a.second, rx, rz) < 35.f;
    }
    auto shareRoads = [&] {
        for (bool more = true; more;) {
            more = false;
            for (auto& t : towns) {
                if (t.connected) continue;
                for (const auto& o : towns) {
                    if (!o.connected || std::hypot(o.x - t.x, o.z - t.z) > o.streetR + t.streetR + 60.f) continue;
                    for (const auto& a : t.anchors)
                        for (const auto& b : o.anchors) t.connected |= std::hypot(a.first - b.first, a.second - b.second) < 35.f;
                }
                more |= t.connected;
            }
        }
    };
    shareRoads();

    std::vector<std::pair<float, float>> poly;
    int routesBuilt = 0;

    // 1. If stock highways exist in the battle box, connect isolated towns to nearest external road (or each other)
    // 2. If NO stock highways exist in the battle box (rural sector!), link towns into a paved MST spine first
    if (!hadStockHighways && towns.size() >= 2) {
        // Seed MST with town closest to battle box center
        float bcx = (bx0 + bx1) * 0.5f, bcz = (bz0 + bz1) * 0.5f;
        int seed = 0;
        float bestC = 1e30f;
        for (int i = 0; i < int(towns.size()); ++i) {
            float d2 = (towns[i].x - bcx) * (towns[i].x - bcx) + (towns[i].z - bcz) * (towns[i].z - bcz);
            if (d2 < bestC) { bestC = d2; seed = i; }
        }
        towns[seed].connected = true;

        for (size_t iter = 1; iter < towns.size(); ++iter) {
            int bestFrom = -1, bestTo = -1;
            float bestDist = 1e9f;
            float bestRx = 0.f, bestRz = 0.f;
            bool toRoad = false;
            for (int i = 0; i < int(towns.size()); ++i) {
                if (towns[i].connected) continue;
                // Option A: join any already-built inter-town road segment
                float rx, rz;
                float dRoad = nearestExtRoadPt(towns[i].x, towns[i].z, rx, rz);
                if (dRoad < bestDist && dRoad <= 8500.f) {
                    bestDist = dRoad; bestFrom = i; bestTo = -1; bestRx = rx; bestRz = rz; toRoad = true;
                }
                // Option B: link directly to a connected town
                for (int j = 0; j < int(towns.size()); ++j) {
                    if (!towns[j].connected) continue;
                    float d = std::hypot(towns[i].x - towns[j].x, towns[i].z - towns[j].z);
                    if (d < bestDist && d <= 8500.f) {
                        bestDist = d; bestFrom = i; bestTo = j; toRoad = false;
                    }
                }
            }
            if (bestFrom < 0) break;
            float sx, sz, ex, ez;
            if (toRoad) {
                auto a = pickTownAnchor(towns[bestFrom], bestRx, bestRz);
                sx = a.first; sz = a.second; ex = bestRx; ez = bestRz;
            } else {
                auto a = pickTownAnchor(towns[bestFrom], towns[bestTo].x, towns[bestTo].z);
                auto b = pickTownAnchor(towns[bestTo], towns[bestFrom].x, towns[bestFrom].z);
                sx = a.first; sz = a.second; ex = b.first; ez = b.second;
            }
            if (routeRoad(sx, sz, ex, ez, poly)) {
                emitPolyline(1, poly); // paved rural highway spine (also gets roadside utility poles!)
                ++routesBuilt;
            }
            towns[bestFrom].connected = true;
        }
    } else if (hadStockHighways) {
        // Connect each isolated town to nearest external highway or already-connected town
        for (size_t iter = 0; iter < towns.size(); ++iter) {
            int bestIdx = -1;
            float bestDist = 1e9f;
            float tx = 0.f, tz = 0.f;
            for (int i = 0; i < int(towns.size()); ++i) {
                if (towns[i].connected) continue;
                float rx, rz;
                float d = nearestExtRoadPt(towns[i].x, towns[i].z, rx, rz);
                if (d < bestDist && d <= 6500.f) {
                    bestDist = d; bestIdx = i; tx = rx; tz = rz;
                }
            }
            if (bestIdx < 0) break;
            auto a = pickTownAnchor(towns[bestIdx], tx, tz);
            bool routed = routeRoad(a.first, a.second, tx, tz, poly);
            if (!routed && std::hypot(tx - a.first, tz - a.second) < 300.f) {
                poly = {a, {tx, tz}}; // too close for the route grid
                routed = segmentClear(a.first, a.second, tx, tz, false);
            }
            if (routed) {
                int rType = (towns[bestIdx].type <= 2 || towns[bestIdx].type >= 7 || bestDist > 1600.f) ? 1 : 2;
                emitPolyline(rType, poly);
                ++routesBuilt;
            }
            towns[bestIdx].connected = true;
            shareRoads();
        }
        // A refinery has a road in and a road out.
        for (const auto& t : towns) {
            if (std::none_of(installations::active.begin(), installations::active.end(), [&](const auto& s) {
                    const auto c = s.world(0, 0);
                    return s.kind == installations::Kind::Refinery && std::hypot(c.x - t.x, c.z - t.z) < 60.f;
                })) continue;
            float rx, rz;
            nearestExtRoadPt(t.x, t.z, rx, rz);
            for (const auto& s : extRoads) // the way it leaves, not where it touches the gate
                for (auto [px, pz] : {std::pair{s.ax, s.az}, std::pair{s.bx, s.bz}})
                    if (const float d = std::hypot(px - t.x, pz - t.z); d > 300.f && d < 700.f) { rx = px; rz = pz; }
            const float fx = rx - t.x, fz = rz - t.z, fl = std::max(1.f, std::hypot(fx, fz));
            float best = 4200.f, ex = 0, ez = 0;
            for (const auto& s : extRoads) {
                const float mx = (s.ax + s.bx) * .5f, mz = (s.az + s.bz) * .5f, d = std::hypot(mx - t.x, mz - t.z);
                if (d < 420.f || d >= best || ((mx - t.x) * fx + (mz - t.z) * fz) / (d * fl) > .3f) continue;
                best = d; ex = mx; ez = mz;
            }
            bool already = false; // a road that side of the site at its gate
            for (const auto& s : extRoads)
                for (auto [px, pz] : {std::pair{s.ax, s.az}, std::pair{s.bx, s.bz}})
                    already |= std::hypot(px - t.x, pz - t.z) < 420.f && (px - t.x) * fx + (pz - t.z) * fz < -60.f * fl;
            if (best >= 4200.f || already) continue;
            const auto a = pickTownAnchor(t, ex, ez);
            if (routeRoad(a.first, a.second, ex, ez, poly)) {
                emitPolyline(1, poly);
                ++routesBuilt;
            }
        }
    }

    // 3. In rural sectors with zero stock highways, extend up to 2 paved country-road exits
    //    to opposite open-valley edges of the battle box so the road network doesn't dead-end!
    if (!hadStockHighways) {
        struct EdgeExit { int side; int townIdx; float ex, ez; float score; };
        std::vector<EdgeExit> candidates;
        // Sides: 0=North(bz0), 1=South(bz1), 2=West(bx0), 3=East(bx1)
        for (int side = 0; side < 4; ++side) {
            EdgeExit best{side, -1, 0.f, 0.f, 1e9f};
            for (int s = 1; s <= 15; ++s) {
                float f = float(s) / 16.f;
                float ex = (side == 2) ? (bx0 + 180.f) : (side == 3) ? (bx1 - 180.f) : (bx0 + (bx1 - bx0) * f);
                float ez = (side == 0) ? (bz0 + 180.f) : (side == 1) ? (bz1 - 180.f) : (bz0 + (bz1 - bz0) * f);
                if (isBlockedPt(ex, ez) || isBlockedPt(ex + 50.f, ez) || isBlockedPt(ex - 50.f, ez) ||
                    isBlockedPt(ex, ez + 50.f) || isBlockedPt(ex, ez - 50.f)) {
                    continue;
                }
                // Find closest town to this open boundary pass
                for (int ti = 0; ti < int(towns.size()); ++ti) {
                    float d = std::hypot(ex - towns[ti].x, ez - towns[ti].z);
                    if (d < 450.f || d > 5800.f) continue;
                    // Prefer gentle elevation change and shorter clean distance to edge
                    float dh = std::fabs(sampleGround(heights, ex, ez, x0, z0) -
                                         sampleGround(heights, towns[ti].x, towns[ti].z, x0, z0));
                    float sc = d + dh * 8.f;
                    if (sc < best.score) best = {side, ti, ex, ez, sc};
                }
            }
            if (best.townIdx >= 0) candidates.push_back(best);
        }
        std::sort(candidates.begin(), candidates.end(), [](const EdgeExit& a, const EdgeExit& b) {
            return a.score < b.score;
        });

        int exitsBuilt = 0;
        int firstSide = -1;
        for (int pass = 0; pass < 2 && exitsBuilt < 2; ++pass) {
            for (const auto& c : candidates) {
                if (exitsBuilt >= 2) break;
                if (exitsBuilt == 1) {
                    if (c.side == firstSide) continue;
                    bool opp = ((firstSide ^ 1) == c.side);
                    if (pass == 0 && !opp) continue;
                    if (pass == 1 && opp) continue;
                }
                auto a = pickTownAnchor(towns[c.townIdx], c.ex, c.ez);
                if (routeRoad(a.first, a.second, c.ex, c.ez, poly)) {
                    emitPolyline(1, poly);
                    ++routesBuilt;
                    ++exitsBuilt;
                    if (firstSide < 0) firstSide = c.side;
                }
            }
        }
    }

    if (routesBuilt > 0) {
        LogPrintf("[WORLD-DYN] Smart roads built %d terrain-safe route(s) (%d road legs, %s)\n",
                  routesBuilt, int(out.size()), hadStockHighways ? "linked to highways" : "rural town spine + box exits");
    }
    return out;
}

} // namespace world_dyn

void WorldDynamicBuildRoadSpurs(TerrainQuery terrain) {
    using namespace world_dyn;
    if (!g_cfg.smartRoads || !terrain) return;
    auto planned = planRoadNetwork(terrain);
    if (planned.empty()) return;

    auto addRoad = reinterpret_cast<AddRoadFileFn>(addr::AddRoadFromFile);
    int emitted = 0;
    for (const auto& leg : planned) {
        if (mem<int>(addr::g_DecalPoolUsed) >= 3200 || mem<int>(addr::g_RoadCount) >= 3800) break;
        addRoad(leg.type,
                int(std::lround(leg.x1 * kUnits)), int(std::lround(leg.z1 * kUnits)),
                int(std::lround(leg.x2 * kUnits)), int(std::lround(leg.z2 * kUnits)));
        ++emitted;
    }
    if (emitted < int(planned.size())) {
        LogPrintf("[WORLD-DYN] Smart roads stopped early at %d/%d legs (decal/road pool headroom)\n",
                  emitted, int(planned.size()));
    }
}

namespace world_dyn {
static uint32_t fnv(uint32_t h, const void* p, size_t n) {
    for (auto b = static_cast<const uint8_t*>(p); n--; ++b) h = (h ^ *b) * 16777619u;
    return h;
}
static uint32_t groundHash = 0;
} // namespace world_dyn

uint32_t WorldDynamicGround() { return world_dyn::groundHash; }

void WorldDynamicPopulateLandmarks(bool desert, TerrainQuery terrain) {
    using namespace world_dyn;
    // Relief, towns and roads are final here. The buildings added below join the checksum.
    const int roads = std::clamp(mem<int>(addr::g_RoadCount), 0, 4096), towns = std::clamp(mem<int>(addr::g_TownCount), 0, 30);
    const uint32_t relief = fnv(2166136261u, &mem<int>(addr::g_WorldHeights), 4 * kVerts * kVerts);
    const uint32_t woods = fnv(relief, &mem<int>(addr::g_WorldTerrainGrid), 8 * kGrid * kGrid);
    const uint32_t places = fnv(woods, &mem<int>(addr::g_TownList), 12 * towns);
    groundHash = fnv(places, &mem<int>(addr::g_RoadSegments), 20 * roads);
    LogPrintf("[WORLD-DYN] Ground checksum: relief %08X, woods %08X, %d towns %08X, %d roads %08X\n", relief, woods, towns, places,
              roads, groundHash);
    if ((!g_cfg.expandedTowns && !g_cfg.smartRoads) || !terrain) return;
    if (mem<int>(addr::g_WorldTileSize) != int(kTileM * kUnits)) return;

    const float x0 = float(mem<int>(addr::g_WorldOriginX)) / kUnits;
    const float z0 = float(mem<int>(addr::g_WorldOriginZ)) / kUnits;
    const float x1 = x0 + kGrid * kTileM;
    const float z1 = z0 + kGrid * kTileM;
    const int* heights = &mem<int>(addr::g_WorldHeights);

    float bx0 = float(mem<int>(addr::g_BattleMinX)) / kUnits;
    float bx1 = float(mem<int>(addr::g_BattleMaxX)) / kUnits;
    float bz0 = float(mem<int>(addr::g_BattleMinZ)) / kUnits;
    float bz1 = float(mem<int>(addr::g_BattleMaxZ)) / kUnits;
    if (bx1 - bx0 < 1500.f || bz1 - bz0 < 1500.f) return;
    bx0 = std::clamp(bx0, x0 + 300.f, x1 - 300.f);
    bx1 = std::clamp(bx1, x0 + 300.f, x1 - 300.f);
    bz0 = std::clamp(bz0, z0 + 300.f, z1 - 300.f);
    bz1 = std::clamp(bz1, z0 + 300.f, z1 - 300.f);

    using SpawnBldgFn = void(__cdecl*)(int bldgId, int x256, int z256, int hdgBam);
    auto spawnBldg = reinterpret_cast<SpawnBldgFn>(0x441E10u);

    auto degToBam = [](float deg) -> int {
        return int(std::lround((deg / 360.f) * 4294967296.0));
    };

    auto nearAnyRoad = [&](float wx, float wz, float padM) -> bool {
        int rc = std::clamp(mem<int>(addr::g_RoadCount), 0, 4096);
        float pad2 = padM * padM;
        for (int i = 0; i < rc; ++i) {
            const int* r = &mem<int>(addr::g_RoadSegments + 20 * i);
            float ax = r[0] / kUnits, az = r[1] / kUnits, bx = r[2] / kUnits, bz = r[3] / kUnits;
            float dx = bx - ax, dz = bz - az;
            float l2 = dx * dx + dz * dz;
            if (l2 < 1.f) continue;
            float u = std::clamp(((wx - ax) * dx + (wz - az) * dz) / l2, 0.f, 1.f);
            float px = ax + dx * u, pz = az + dz * u;
            if ((wx - px) * (wx - px) + (wz - pz) * (wz - pz) < pad2) return true;
        }
        return false;
    };

    auto isOpenSpot = [&](float wx, float wz, float radM) -> bool {
        if (wx < bx0 + 350.f || wx > bx1 - 350.f || wz < bz0 + 350.f || wz > bz1 - 350.f) return false;
        static constexpr float kOff[5][2] = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (const auto& o : kOff) {
            int tt = terrain(int(std::lround((wx + o[0] * radM) * kUnits)),
                             int(std::lround((wz + o[1] * radM) * kUnits)));
            if (tt == 7 || tt == 11 || tt == 12 || IsDenseForest(tt)) return false;
        }
        return true;
    };

    std::vector<std::pair<float, float>> placed;
    auto tooClosePlaced = [&](float wx, float wz, float minD) -> bool {
        float d2 = minD * minD;
        for (const auto& p : placed) {
            if ((wx - p.first) * (wx - p.first) + (wz - p.second) * (wz - p.second) < d2) return true;
        }
        return false;
    };

    auto tryPlaceBldg = [&](int id, float wx, float wz, float deg) -> bool {
        if (mem<int>(addr::g_BuildingCount) >= 2650) return false;
        int x256 = int(std::lround(wx * kUnits)), z256 = int(std::lround(wz * kUnits));
        int tt = terrain(x256, z256);
        if (tt == 7 || tt == 11 || tt == 12 || IsDenseForest(tt)) return false;
        if (pointNearAnyBuilding(wx, wz, 8.f)) return false;
        const int added[] = {id, x256, z256, degToBam(deg)};
        groundHash = fnv(groundHash, added, sizeof added);
        spawnBldg(id, x256, z256, added[3]);
        return true;
    };

    // Safe stock building IDs (never kBldgTree5 = 58 which is corrupt in 3dz.cat!)
    constexpr int kBarn1 = 1, kBarn2 = 2, kBarn3 = 3, kHouse1 = 6, kHouse2 = 7, kStuco1 = 9, kStone1 = 12;
    constexpr int kMehos1 = 32, kMehos2 = 33, kWare = 19, kSilo = 24, kShed1 = 15, kTent = 27, kRadio = 51;
    constexpr int kGarage = 20, kEmp1 = 42, kEmp2 = 43;
    constexpr int kTree1 = 54, kTree2 = 55, kTree3 = 56, kBush1 = 61, kPalm1 = 63;

    const WorldTheater theater = resolveTheater(desert);
    infra.oilStations.clear();
    int depots = 0, ridges = 0, farms = 0, oilStations = 0, oases = 0;

    // 0. Theater-Specific Landmark Complexes:
    //    - GulfOil (Iraq/Kuwait): 2-3 Oilfield Gathering & Tank-Farm Stations (paired with 3D pumpjacks,
    //      derricks, raised pipelines & burning Kuwaiti oil wells in WorldInfraOnWorldLoaded!)
    //    - NorthAfrica (Egypt/Libya/NTC): 1-2 Desert Pipeline Pumping Stations + up to 4 Oasis Palm Groves
    // M1TP2_RANGE_TANKFARM=x:z puts an oil station at a point in metres, to test what it stops.
    if (char spot[24]{}; range::automated() && GetEnvironmentVariableA("M1TP2_RANGE_TANKFARM", spot, sizeof spot)) {
        float x = 0, z = 0;
        if (std::sscanf(spot, "%f:%f", &x, &z) == 2 && installations::place(installations::Kind::Station, x, z, 0)) {
            const float y = sampleGround(&mem<int>(addr::g_WorldHeights), x, z, mem<int>(addr::g_WorldOriginX) / 256.f, mem<int>(addr::g_WorldOriginZ) / 256.f);
            int along = 0, across = 0; // metres from the middle at which the outer tank still stops a line of sight
            for (int k = -14; k <= 14; ++k) {
                along += CoverBuildingBetween({x + 28 + k, y + 5, z - 220}, {x + 28 + k, y + 5, z + 5});
                across += CoverBuildingBetween({x + 230, y + 5, z - 20 + k}, {x + 15, y + 5, z - 20 + k});
            }
            LogPrintf("[RANGE] Oil tank, 20 m wide: stops %d m of it from the front, %d m from the side\n", along, across);
        }
    }
    if (theater == WorldTheater::GulfOil || theater == WorldTheater::NorthAfrica) {
        const int maxOil = (theater == WorldTheater::GulfOil) ? 3 : 2;
        for (float wz = bz0 + 1100.f; wz <= bz1 - 1100.f && oilStations < maxOil; wz += 1800.f) {
            for (float wx = bx0 + 1100.f; wx <= bx1 - 1100.f && oilStations < maxOil; wx += 1800.f) {
                if (mem<int>(addr::g_BuildingCount) >= 2560) break;
                uint32_t h = uint32_t(int(wx) * 2654435761u) ^ uint32_t(int(wz) * 2246822519u);
                h ^= h >> 16; h *= 0x85EBCA6Bu; h ^= h >> 13;
                if ((h % 100u) > (theater == WorldTheater::GulfOil ? 68u : 45u)) continue;
                float jx = wx + float(int(h & 255u) - 128) * 2.5f;
                float jz = wz + float(int((h >> 8) & 255u) - 128) * 2.5f;
                if (!isOpenSpot(jx, jz, 110.f) || pointNearAnyTown(jx, jz, 520.f) ||
                    nearAnyRoad(jx, jz, 120.f) || tooClosePlaced(jx, jz, 2100.f)) continue;

                float yawRad = float((h >> 16) % 4u) * (kPi * 0.5f);
                float deg = yawRad * (180.f / kPi);
                float c = std::cos(yawRad), s = std::sin(yawRad);
                auto placeLocal = [&](int id, float lx, float lz, float dOff = 0.f) {
                    tryPlaceBldg(id, jx + lx * c - lz * s, jz + lx * s + lz * c, deg + dOff);
                };
                // Crude oil storage tank farm + pump house + separator silo + perimeter sand berms
                installations::place(installations::Kind::Station, jx, jz, int((h >> 16) % 4u));
                placeLocal(kWare,  -20.f,  52.f);
                placeLocal(kRadio,  12.f,  50.f);
                placeLocal(kEmp1,  -64.f,   0.f,  90.f);
                placeLocal(kEmp2,   64.f,   0.f, 270.f);

                infra.oilStations.push_back({jx, jz, yawRad, theater == WorldTheater::GulfOil});
                placed.push_back({jx, jz});
                ++oilStations;
            }
        }
    }

    if (theater == WorldTheater::NorthAfrica) {
        // Desert Oasis / Wadi Palm Groves tucked in lower depressions
        for (float wz = bz0 + 800.f; wz <= bz1 - 800.f && oases < 4; wz += 1350.f) {
            for (float wx = bx0 + 800.f; wx <= bx1 - 800.f && oases < 4; wx += 1350.f) {
                if (mem<int>(addr::g_BuildingCount) >= 2580) break;
                float hgt = sampleGround(heights, wx, wz, x0, z0);
                if (hgt > lighting3d::scene.meanWorldY + 2.f) continue;
                if (!isOpenSpot(wx, wz, 55.f) || pointNearAnyTown(wx, wz, 380.f) ||
                    nearAnyRoad(wx, wz, 60.f) || tooClosePlaced(wx, wz, 1250.f)) continue;
                tryPlaceBldg(kMehos1, wx - 16.f, wz - 10.f, 0.f);
                tryPlaceBldg(kShed1,  wx + 18.f, wz - 14.f, 90.f);
                tryPlaceBldg(kPalm1,  wx - 24.f, wz + 16.f, 0.f);
                tryPlaceBldg(kPalm1,  wx -  6.f, wz + 22.f, 0.f);
                tryPlaceBldg(kPalm1,  wx + 14.f, wz + 18.f, 0.f);
                tryPlaceBldg(kPalm1,  wx + 28.f, wz +  6.f, 0.f);
                tryPlaceBldg(kPalm1,  wx +  2.f, wz - 26.f, 0.f);
                placed.push_back({wx, wz});
                ++oases;
            }
        }
    }

    // 1. Roadside Logistics / Fuel Waystations (up to 2 along paved highways outside towns)
    int rc = std::clamp(mem<int>(addr::g_RoadCount), 0, 4096);
    for (int i = 0; i < rc && depots < 2 && mem<int>(addr::g_BuildingCount) < 2600; i += 7) {
        const int* r = &mem<int>(addr::g_RoadSegments + 20 * i);
        if (r[4] != 1) continue;
        float ax = r[0] / kUnits, az = r[1] / kUnits, bx = r[2] / kUnits, bz = r[3] / kUnits;
        float dx = bx - ax, dz = bz - az, len = std::hypot(dx, dz);
        if (len < 60.f) continue;
        float nx = -dz / len, nz = dx / len;
        float side = ((i & 1) ? 1.f : -1.f);
        float wx = (ax + bx) * 0.5f + nx * side * 52.f;
        float wz = (az + bz) * 0.5f + nz * side * 52.f;
        if (!isOpenSpot(wx, wz, 42.f) || pointNearAnyTown(wx, wz, 340.f) ||
            nearAnyRoad(wx, wz, 32.f) || tooClosePlaced(wx, wz, 1400.f)) continue;

        float roadDeg = std::atan2(dx, dz) * (180.f / kPi);
        float fx = dx / len, fz = dz / len;
        tryPlaceBldg(kWare,   wx,              wz,              roadDeg);
        tryPlaceBldg(kGarage, wx + fx * 28.f,  wz + fz * 28.f,  roadDeg);
        tryPlaceBldg(kSilo,  wx - fx * 26.f,  wz - fz * 26.f,  0.f);
        tryPlaceBldg(kSilo,  wx - fx * 26.f + nx * side * 16.f, wz - fz * 26.f + nz * side * 16.f, 0.f);
        tryPlaceBldg(kRadio,  wx + nx * side * 24.f, wz + nz * side * 24.f, 0.f);
        placed.push_back({wx, wz});
        ++depots;
    }

    // 2. Hilltop Hull-Down Tank Revetment Lines (up to 4 commanding ridge crests)
    struct CrestCand { float x, z, h; };
    std::vector<CrestCand> crests;
    for (float wz = bz0 + 600.f; wz <= bz1 - 600.f; wz += 450.f) {
        for (float wx = bx0 + 600.f; wx <= bx1 - 600.f; wx += 450.f) {
            if (!isOpenSpot(wx, wz, 55.f) || pointNearAnyTown(wx, wz, 320.f) || nearAnyRoad(wx, wz, 55.f)) continue;
            float h = sampleGround(heights, wx, wz, x0, z0);
            if (h > lighting3d::scene.meanWorldY + 4.f) crests.push_back({wx, wz, h});
        }
    }
    std::sort(crests.begin(), crests.end(), [](const CrestCand& a, const CrestCand& b) { return a.h > b.h; });
    for (const auto& c : crests) {
        if (ridges >= 4 || mem<int>(addr::g_BuildingCount) >= 2620) break;
        if (tooClosePlaced(c.x, c.z, 1100.f)) continue;
        // Orient berm line perpendicular to the valley downhill slope so it overlooks the lower ground!
        float hx = sampleGround(heights, c.x + 120.f, c.z, x0, z0) - sampleGround(heights, c.x - 120.f, c.z, x0, z0);
        float hz = sampleGround(heights, c.x, c.z + 120.f, x0, z0) - sampleGround(heights, c.x, c.z - 120.f, x0, z0);
        float downAng = std::atan2(-hx, -hz);
        float deg = downAng * (180.f / kPi);
        float fx = std::sin(downAng), fz = std::cos(downAng);
        float rx = fz, rz = -fx;
        tryPlaceBldg(kEmp1,  c.x,             c.z,             deg);
        tryPlaceBldg(kEmp2,  c.x - rx * 34.f, c.z - rz * 34.f, deg);
        tryPlaceBldg(kEmp2,  c.x + rx * 34.f, c.z + rz * 34.f, deg);
        tryPlaceBldg(kTent,  c.x - fx * 28.f - rx * 14.f, c.z - fz * 28.f - rz * 14.f, deg);
        tryPlaceBldg(kRadio, c.x - fx * 32.f + rx * 16.f, c.z - fz * 32.f + rz * 16.f, 0.f);
        placed.push_back({c.x, c.z});
        ++ridges;
    }

    // 3. Isolated Rural Farmsteads / Homesteads & Orchards (up to 6 across clearings & valleys)
    for (float wz = bz0 + 650.f; wz <= bz1 - 650.f && farms < 6; wz += 950.f) {
        for (float wx = bx0 + 650.f; wx <= bx1 - 650.f && farms < 6; wx += 950.f) {
            if (mem<int>(addr::g_BuildingCount) >= 2640) break;
            uint32_t h = uint32_t(int(wx) * 2654435761u) ^ uint32_t(int(wz) * 2246822519u);
            h ^= h >> 16; h *= 0x85EBCA6Bu; h ^= h >> 13;
            if ((h % 100u) > 48u) continue;
            float jx = wx + (float(int(h & 255u) - 128) * 2.2f);
            float jz = wz + (float(int((h >> 8) & 255u) - 128) * 2.2f);
            if (!isOpenSpot(jx, jz, 45.f) || pointNearAnyTown(jx, jz, 340.f) ||
                nearAnyRoad(jx, jz, 42.f) || tooClosePlaced(jx, jz, 820.f)) continue;

            float deg = float((h >> 16) % 4u) * 90.f;
            int houseId = desert ? ((h & 1u) ? kMehos1 : kMehos2)
                                 : ((h % 4u == 0u) ? kHouse1 : (h % 4u == 1u) ? kHouse2 : (h % 4u == 2u) ? kStuco1 : kStone1);
            int barnId  = desert ? kShed1 : ((h % 3u == 0u) ? kBarn1 : (h % 3u == 1u) ? kBarn2 : kBarn3);
            int treeA   = desert ? kPalm1 : ((h & 2u) ? kTree1 : kTree2);
            int treeB   = desert ? kPalm1 : ((h & 4u) ? kTree3 : kBush1);
            tryPlaceBldg(houseId, jx,        jz,        deg);
            tryPlaceBldg(barnId,  jx + 24.f, jz + 10.f, deg + 90.f);
            tryPlaceBldg((h & 8u) ? kSilo : kGarage, jx - 20.f, jz + 16.f, deg);
            tryPlaceBldg(treeA,   jx - 26.f, jz - 18.f, 0.f);
            tryPlaceBldg(treeB,   jx + 28.f, jz - 22.f, 0.f);
            placed.push_back({jx, jz});
            ++farms;
        }
    }

    if (depots + ridges + farms + oilStations + oases > 0) {
        LogPrintf("[WORLD-DYN] Populated battle box landmarks (%s): %d oil stations, %d oases, %d farmsteads, %d hilltop berms, %d depots\n",
                  theaterName(theater), oilStations, oases, farms, ridges, depots);
    }
}

unsigned BlastTexture() { return world_dyn::g_blastTex; }

void WorldInfraInit() {
    using namespace world_dyn;
    if (g_poleProg) return;
    std::string header = std::string("#version 330 core\n") + lighting3d::sunGLSL;
    g_poleProg = gl::BuildProgram((header + kInfraVS).c_str(),
                                  (header + lighting3d::surfaceGLSL + kInfraFS).c_str(),
                                  "WorldInfraPoles");
    g_wireProg = gl::BuildProgram((header + kWireVS).c_str(),
                                  (header + lighting3d::surfaceGLSL + kWireFS).c_str(),
                                  "WorldInfraWires");
    g_oilProg  = gl::BuildProgram((header + kOilVS).c_str(),
                                  (header + lighting3d::surfaceGLSL + kOilFS).c_str(),
                                  "WorldInfraOilCutouts");
    if (!g_poleProg || !g_wireProg || !g_oilProg) {
        WorldInfraShutdown();
        return;
    }
    g_infraLighting.init(g_poleProg);
    auto ploc = [](const char* n) { return gl::GetUniformLocation(g_poleProg, n); };
    g_pu = {ploc("camera"), ploc("eye"), ploc("light"), ploc("projection"),
            ploc("nowSec"), ploc("thermal"), ploc("night"), ploc("fogColor"), ploc("atmosphere")};

    auto wloc = [](const char* n) { return gl::GetUniformLocation(g_wireProg, n); };
    g_wu = {wloc("camera"), wloc("eye"), wloc("light"), wloc("projection"),
            wloc("thermal"), wloc("night"), wloc("fogColor"), wloc("atmosphere"), wloc("air"), wloc("grain")};

    g_oilLighting.init(g_oilProg);
    auto oloc = [](const char* n) { return gl::GetUniformLocation(g_oilProg, n); };
    g_ou = {oloc("camera"), oloc("eye"), oloc("light"), oloc("projection"),
            oloc("nowSec"), oloc("thermal"), oloc("night"), oloc("fogColor"), oloc("atmosphere"),
            oloc("oilAtlas"), oloc("stockFx")};
    initOilAtlas();
    initBlastTexture();

    std::vector<StaticVert> verts;
    auto pylon = buildSteelPylonMesh();
    g_pylonFirst = 0;
    g_pylonCount = int(pylon.size());
    verts.insert(verts.end(), pylon.begin(), pylon.end());

    auto pole = buildWoodPoleMesh();
    g_poleFirst = int(verts.size());
    g_poleCount = int(pole.size());
    verts.insert(verts.end(), pole.begin(), pole.end());

    gl::GenVertexArrays(1, &g_poleVao);
    gl::BindVertexArray(g_poleVao);
    gl::GenBuffers(1, &g_poleVbo);
    gl::BindBuffer(GL_ARRAY_BUFFER, g_poleVbo);
    gl::BufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(StaticVert), verts.data(), GL_STATIC_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(StaticVert), reinterpret_cast<void*>(offsetof(StaticVert, pos)));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(StaticVert), reinterpret_cast<void*>(offsetof(StaticVert, normal)));
    gl::EnableVertexAttribArray(2);
    gl::VertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(StaticVert), reinterpret_cast<void*>(offsetof(StaticVert, color)));
    gl::EnableVertexAttribArray(3);
    gl::VertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(StaticVert), reinterpret_cast<void*>(offsetof(StaticVert, tag)));

    gl::GenBuffers(1, &g_poleInstVbo);
    gl::BindBuffer(GL_ARRAY_BUFFER, g_poleInstVbo);
    gl::EnableVertexAttribArray(4);
    gl::VertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(PoleGpuInst), reinterpret_cast<void*>(offsetof(PoleGpuInst, pos)));
    gl::VertexAttribDivisor(4, 1);
    gl::EnableVertexAttribArray(5);
    gl::VertexAttribPointer(5, 2, GL_FLOAT, GL_FALSE, sizeof(PoleGpuInst), reinterpret_cast<void*>(offsetof(PoleGpuInst, yaw)));
    gl::VertexAttribDivisor(5, 1);
    gl::EnableVertexAttribArray(6);
    gl::VertexAttribPointer(6, 3, GL_FLOAT, GL_FALSE, sizeof(PoleGpuInst), reinterpret_cast<void*>(offsetof(PoleGpuInst, fallX)));
    gl::VertexAttribDivisor(6, 1);
    gl::BindVertexArray(0);

    gl::GenVertexArrays(1, &g_wireVao);
    gl::BindVertexArray(g_wireVao);
    gl::GenBuffers(1, &g_wireVbo);
    gl::BindBuffer(GL_ARRAY_BUFFER, g_wireVbo);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(WireVert), reinterpret_cast<void*>(offsetof(WireVert, pos)));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(WireVert), reinterpret_cast<void*>(offsetof(WireVert, color)));
    gl::BindVertexArray(0);

    gl::GenVertexArrays(1, &g_oilVao);
    gl::BindVertexArray(g_oilVao);
    gl::GenBuffers(1, &g_oilVbo);
    gl::BindBuffer(GL_ARRAY_BUFFER, g_oilVbo);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(OilCutoutVert), reinterpret_cast<void*>(offsetof(OilCutoutVert, worldPos)));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(OilCutoutVert), reinterpret_cast<void*>(offsetof(OilCutoutVert, normal)));
    gl::EnableVertexAttribArray(2);
    gl::VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(OilCutoutVert), reinterpret_cast<void*>(offsetof(OilCutoutVert, u)));
    gl::EnableVertexAttribArray(3);
    gl::VertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(OilCutoutVert), reinterpret_cast<void*>(offsetof(OilCutoutVert, kind)));
    gl::BindVertexArray(0);

    LogPrintf("[WORLD-DYN] Infrastructure shaders OK (pylon=%d, pole=%d tris, oilAtlas=%s)\n",
              g_pylonCount / 3, g_poleCount / 3, g_oilTex ? (g_oilStockFx ? "1024x1024 cutouts + stock fx" : "1024x1024 cutouts") : "missing");
}

void WorldInfraShutdown() {
    using namespace world_dyn;
    if (g_poleProg)    { gl::DeleteProgram(g_poleProg); g_poleProg = 0; }
    if (g_wireProg)    { gl::DeleteProgram(g_wireProg); g_wireProg = 0; }
    if (g_oilProg)     { gl::DeleteProgram(g_oilProg);  g_oilProg  = 0; }
    if (g_poleVao)     { gl::DeleteVertexArrays(1, &g_poleVao); g_poleVao = 0; }
    if (g_poleVbo)     { gl::DeleteBuffers(1, &g_poleVbo); g_poleVbo = 0; }
    if (g_poleInstVbo) { gl::DeleteBuffers(1, &g_poleInstVbo); g_poleInstVbo = 0; }
    if (g_wireVao)     { gl::DeleteVertexArrays(1, &g_wireVao); g_wireVao = 0; }
    if (g_wireVbo)     { gl::DeleteBuffers(1, &g_wireVbo); g_wireVbo = 0; }
    if (g_oilVao)      { gl::DeleteVertexArrays(1, &g_oilVao); g_oilVao = 0; }
    if (g_oilVbo)      { gl::DeleteBuffers(1, &g_oilVbo); g_oilVbo = 0; }
    if (g_blastTex)    { glDeleteTextures(1, &g_blastTex); g_blastTex = 0; }
    if (g_oilTex)      { glDeleteTextures(1, &g_oilTex); g_oilTex = 0; }
    if (lighting3d::scene.heightTex) {
        glDeleteTextures(1, &lighting3d::scene.heightTex);
        lighting3d::scene.heightTex = 0;
    }
}

bool WorldFieldworkBlocks(plants::Vec from,plants::Vec to,const plants::Vec* shooter,float& entry) {
    using namespace world_dyn;
    auto ground=[](float x,float z) {
        return sampleGround(&mem<int>(addr::g_WorldHeights),x,z,infra.x0,infra.z0);
    };
    bool hit=false;
    for (const auto& p:fieldworks::active) {
        float t;
        if (shooter && p.mans(*shooter)) continue;
        if (fieldworks::blocks(p,from,to,ground,t) && (!hit || t<entry)) { entry=t; hit=true; }
    }
    return hit;
}

bool WorldFieldworkConceals(plants::Vec from,plants::Vec to) {
    const auto now=mem<unsigned>(addr::g_GameTicks);
    for (const auto& p:fieldworks::active) if (fieldworks::conceals(p,from,to,now)) return true;
    return false;
}

bool WorldPoleInPicture(plants::Vec from,plants::Vec subject) {
    using namespace world_dyn;
    if (!g_cfg.worldPowerlines || !infra.loaded) return false;
    const float dx=subject.x-from.x, dz=subject.z-from.z, far2=std::max(1.f,dx*dx+dz*dz);
    auto covers=[&](const std::vector<PoleInst>& all,float width) {
        for (const auto& p:all) {
            if (p.fallTime>0) continue;
            const float px=p.pos.x-from.x, pz=p.pos.z-from.z, t=(px*dx+pz*dz)/far2;
            if (t<=0 || t>=.95f) continue;
            // The nearer the pole, the closer to the line it has to stand to hide the 5 m around the subject.
            if (std::hypot(px-dx*t,pz-dz*t)<width+2.5f*t) return true;
        }
        return false;
    };
    const int tx=infra.clampTile(from.x,infra.x0), tz=infra.clampTile(from.z,infra.z0);
    for (int z=std::max(0,tz-1);z<=std::min(kGrid-1,tz+1);++z) for (int x=std::max(0,tx-1);x<=std::min(kGrid-1,tx+1);++x) {
        const auto& tile=infra.tiles[z*kGrid+x];
        if (covers(tile.poles,.3f) || covers(tile.pylons,3) || covers(tile.derricks,3) || covers(tile.pumpjacks,3)) return true;
    }
    return false;
}

bool WorldInfraReady() {
    using namespace world_dyn;
    if (g_wireProg && (!tc_gun::bodies().empty() || !bailout::parties.empty() || !bailout::repairs.empty())) return true;
    if ((!bunker::sites.empty() || !fieldworks::active.empty() || !installations::active.empty()) && g_wireProg) return true;
    return g_poleProg != 0 && g_wireProg != 0 && g_cfg.worldPowerlines && infra.loaded &&
           (infra.totalPylons > 0 || infra.totalPoles > 0 ||
            infra.totalPumpjacks > 0 || infra.totalDerricks > 0 || infra.totalFlares > 0);
}

bool WorldInfraInPowerlineCut(float xM, float zM) {
    using namespace world_dyn;
    if (!g_cfg.worldPowerlines || infra.hvCorridors.empty()) return false;
    constexpr float kHalfWidth2 = 19.0f * 19.0f; // 38m cleared forest swath under HV lines
    for (const auto& s : infra.hvCorridors) {
        float minX = std::min(s.x1, s.x2) - 20.f, maxX = std::max(s.x1, s.x2) + 20.f;
        float minZ = std::min(s.z1, s.z2) - 20.f, maxZ = std::max(s.z1, s.z2) + 20.f;
        if (xM < minX || xM > maxX || zM < minZ || zM > maxZ) continue;
        float dx = s.x2 - s.x1, dz = s.z2 - s.z1;
        float l2 = dx * dx + dz * dz;
        if (l2 < 1.f) continue;
        float t = std::clamp(((xM - s.x1) * dx + (zM - s.z1) * dz) / l2, 0.f, 1.f);
        float px = s.x1 + dx * t, pz = s.z1 + dz * t;
        float ex = xM - px, ez = zM - pz;
        if (ex * ex + ez * ez <= kHalfWidth2) return true;
    }
    return false;
}

void WorldInfraOnWorldLoaded(bool desert, TerrainQuery terrain) {
    using namespace world_dyn;
    infra.clear();
    lighting3d::scene.worldDesert = desert;
    updateSectorElevationStats();

    if (mem<int>(addr::g_WorldTileSize) != int(kTileM * kUnits)) return;
    const int* heights = &mem<int>(addr::g_WorldHeights);
    const int* terrGrid = &mem<int>(addr::g_WorldTerrainGrid);
    infra.x0 = float(mem<int>(addr::g_WorldOriginX)) / kUnits;
    infra.z0 = float(mem<int>(addr::g_WorldOriginZ)) / kUnits;
    const float spanM = kGrid * kTileM;

    fieldworks::active=fieldworks::load(VfsFieldworksPath(),infra.x0,infra.z0,spanM);
    fieldworks::fromMap=fieldworks::active.size();
    ++fieldworks::loads;
    if (!fieldworks::active.empty()) LogPrintf("[FIELDWORKS] Loaded %u placements\n",unsigned(fieldworks::active.size()));

    // Upload the 65x65 sector heightfield as a smooth R32F texture so ground & thin 14m roads
    // get exact, flicker-free analytical terrain normals instead of integer-640x480 vertex-snapping dFdx/dFdy!
    if (g_poleProg != 0) {
        float hMeters[kVerts * kVerts];
        for (int i = 0; i < kVerts * kVerts; ++i) hMeters[i] = float(heights[i]) / kUnits;
        if (!lighting3d::scene.heightTex) glGenTextures(1, &lighting3d::scene.heightTex);
        glBindTexture(GL_TEXTURE_2D, lighting3d::scene.heightTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, kVerts, kVerts, 0, GL_RED, GL_FLOAT, hMeters);
        glBindTexture(GL_TEXTURE_2D, 0);
        lighting3d::scene.heightOrgX = infra.x0;
        lighting3d::scene.heightOrgZ = infra.z0;
    }

    auto isWaterAt = [&](float xM, float zM) -> bool {
        float lx = (xM - infra.x0) / kTileM, lz = (zM - infra.z0) / kTileM;
        if (lx < 0.f || lz < 0.f || lx >= kGrid || lz >= kGrid) return true;
        int tx = int(lx), tz = int(lz);
        int half = (lx - tx > lz - tz) ? 1 : 0;
        if (terrGrid[(tz * kGrid + tx) * 2 + half] == 7) return true;
        if (terrain) return terrain(int(xM * kUnits), int(zM * kUnits)) == 7;
        return false;
    };

    // 1. Build 2 realistic cross-sector High-Voltage Transmission Corridors (dog-legged lines)
    // Positioned deterministically around the sector center (~24km) so battles naturally encounter them!
    const float cx = infra.x0 + spanM * 0.5f;
    const float cz = infra.z0 + spanM * 0.5f;
    struct Waypoint { float x, z; };
    std::vector<std::vector<Waypoint>> corridors = {
        {
            {infra.x0 + 1200.f, cz - 4200.f},
            {cx - 6500.f,       cz - 1800.f},
            {cx + 1800.f,       cz + 1100.f},
            {cx + 9800.f,       cz - 1400.f},
            {infra.x0 + spanM - 1200.f, cz + 2600.f},
        },
        {
            {cx - 3200.f, infra.z0 + 1200.f},
            {cx - 900.f,  cz - 7200.f},
            {cx + 3100.f, cz + 2200.f},
            {cx + 1600.f, cz + 10800.f},
            {cx + 5400.f, infra.z0 + spanM - 1200.f},
        }
    };

    // Register forest cut segments first so foliage_3d sees exact right-of-way corridors
    for (const auto& line : corridors) {
        for (size_t i = 0; i + 1 < line.size(); ++i) {
            infra.hvCorridors.push_back({line[i].x, line[i].z, line[i + 1].x, line[i + 1].z});
        }
    }

    // Place steel lattice pylons every ~265m along each corridor + 3 sagging catenary cables
    constexpr float kPylonSpacing = 265.f;
    for (const auto& line : corridors) {
        bool hasPrev = false;
        Vec prevPos{};
        float prevYaw = 0.f;
        for (size_t seg = 0; seg + 1 < line.size(); ++seg) {
            float ax = line[seg].x, az = line[seg].z;
            float bx = line[seg + 1].x, bz = line[seg + 1].z;
            float dx = bx - ax, dz = bz - az;
            float segLen = std::sqrt(dx * dx + dz * dz);
            if (segLen < 100.f) continue;
            // Local +Z rotates to (-sin(yaw), 0, cos(yaw)), so yaw = atan2(-dx, dz) aligns
            // local +Z with corridor (dx, dz) and cross-arms (local X) perpendicular to wires!
            float yaw = std::atan2(-dx, dz);
            int steps = std::max(1, int(segLen / kPylonSpacing));
            for (int k = (seg == 0 ? 0 : 1); k <= steps; ++k) {
                float f = float(k) / float(steps);
                float px = ax + dx * f;
                float pz = az + dz * f;
                if (isWaterAt(px, pz)) continue;
                if (pointNearAnyBuilding(px, pz, 22.f) || pointNearAnyTown(px, pz, 12.f) || nearRunway(px, pz)) continue;
                float py = sampleGround(heights, px, pz, infra.x0, infra.z0);
                int tx = infra.clampTile(px, infra.x0);
                int tz = infra.clampTile(pz, infra.z0);
                auto& tile = infra.tiles[tz * kGrid + tx];
                tile.pylons.push_back({{px, py, pz}, yaw, 1.f, 0.f, 0.f, 0.f, -1});
                ++infra.totalPylons;

                if (hasPrev) {
                    float spanDx = px - prevPos.x, spanDz = pz - prevPos.z;
                    float spanD = std::sqrt(spanDx * spanDx + spanDz * spanDz);
                    if (spanD >= 40.f && spanD <= 580.f) {
                        // Connect all 4 phase conductors hanging from the 4 insulator tips!
                        auto armPt = [](Vec base, float yw, float lx, float ly) -> Vec {
                            float c = std::cos(yw), s = std::sin(yw);
                            return {base.x + lx * c, base.y + ly, base.z + lx * s};
                        };
                        float sag = std::clamp(spanD * 0.017f, 1.8f, 6.5f);
                        int wtx = infra.clampTile((px + prevPos.x) * 0.5f, infra.x0);
                        int wtz = infra.clampTile((pz + prevPos.z) * 0.5f, infra.z0);
                        auto& wtile = infra.tiles[wtz * kGrid + wtx];
                        constexpr float armX[4] = {-6.2f, 6.2f, -4.6f, 4.6f};
                        constexpr float armY[4] = {16.4f, 16.4f, 20.7f, 20.7f};
                        for (int cIdx = 0; cIdx < 4; ++cIdx) {
                            Vec pA = armPt(prevPos, prevYaw, armX[cIdx], armY[cIdx]);
                            Vec pB = armPt({px, py, pz}, yaw, armX[cIdx], armY[cIdx]);
                            wtile.wires.push_back({pA, pB, sag, 0.065f, -1, -1});
                            ++infra.totalWires;
                        }
                    }
                }
                prevPos = {px, py, pz};
                prevYaw = yaw;
                hasPrev = true;
            }
        }
    }

    // 2. Roadside Wooden Utility / Telegraph Poles along paved highways (road type == 1)
    // AddRoad (0x444B79) recursively bisects long highways into ~70-250m wavy sub-segments,
    // so accept segments >= 30m and chain wires cleanly across segment/tile boundaries!
    int roadCount = std::clamp(mem<int>(addr::g_RoadCount), 0, 4096);
    constexpr float kPoleSpacing = 82.f;
    constexpr float kShoulderOffset = 11.5f;
    constexpr float kMinPoleDist2 = 44.f * 44.f;

    auto poleTooClose = [&](float xM, float zM) -> bool {
        int tx = infra.clampTile(xM, infra.x0), tz = infra.clampTile(zM, infra.z0);
        for (int dz = -1; dz <= 1; ++dz) {
            int nz = tz + dz;
            if (nz < 0 || nz >= kGrid) continue;
            for (int dx = -1; dx <= 1; ++dx) {
                int nx = tx + dx;
                if (nx < 0 || nx >= kGrid) continue;
                for (const auto& ep : infra.tiles[nz * kGrid + nx].poles) {
                    float ex = ep.pos.x - xM, ez = ep.pos.z - zM;
                    if (ex * ex + ez * ez < kMinPoleDist2) return true;
                }
            }
        }
        return false;
    };

    for (int i = 0; i < roadCount; ++i) {
        const int* r = &mem<int>(addr::g_RoadSegments + 20 * i);
        if (r[4] != 1) continue; // Main paved highways only (keeps dirt trails rustic & uncluttered)
        float ax = r[0] / kUnits, az = r[1] / kUnits;
        float bx = r[2] / kUnits, bz = r[3] / kUnits;
        float dx = bx - ax, dz = bz - az;
        float len = std::sqrt(dx * dx + dz * dz);
        if (len < 30.f) continue;

        // Perpendicular shoulder vector (consistent side based on segment direction)
        float nx = -dz / len, nz = dx / len;
        float yaw = std::atan2(-dx, dz);
        int count = std::max(1, int(std::round(len / kPoleSpacing)));

        for (int k = 0; k <= count; ++k) {
            float f = float(k) / float(count);
            float px = ax + dx * f + nx * kShoulderOffset;
            float pz = az + dz * f + nz * kShoulderOffset;
            if (px < infra.x0 + 20.f || px > infra.x0 + spanM - 20.f ||
                pz < infra.z0 + 20.f || pz > infra.z0 + spanM - 20.f) {
                continue;
            }
            if (isWaterAt(px, pz) || pointNearAnyBuilding(px, pz, 7.5f) || nearRunway(px, pz) || poleTooClose(px, pz)) {
                continue;
            }
            float py = sampleGround(heights, px, pz, infra.x0, infra.z0);
            int tx = infra.clampTile(px, infra.x0);
            int tz = infra.clampTile(pz, infra.z0);
            int tid = tz * kGrid + tx;
            auto& tile = infra.tiles[tid];

            // Find closest already-placed road pole within 125m (same road alignment) to string wires cleanly
            int bestTile = -1, bestIdx = -1;
            float bestD2 = 125.f * 125.f;
            Vec bestPos{};
            float bestYaw = yaw;
            for (int odz = -1; odz <= 1; ++odz) {
                int nzT = tz + odz;
                if (nzT < 0 || nzT >= kGrid) continue;
                for (int odx = -1; odx <= 1; ++odx) {
                    int nxT = tx + odx;
                    if (nxT < 0 || nxT >= kGrid) continue;
                    int ntid = nzT * kGrid + nxT;
                    const auto& ntile = infra.tiles[ntid];
                    for (int pi = 0; pi < int(ntile.poles.size()); ++pi) {
                        const auto& ep = ntile.poles[pi];
                        float ex = px - ep.pos.x, ez = pz - ep.pos.z;
                        float d2 = ex * ex + ez * ez;
                        if (d2 >= 25.f * 25.f && d2 < bestD2) {
                            // Require reasonably aligned highway heading (within ~55 deg)
                            float dYaw = std::fabs(std::sin(yaw - ep.yaw));
                            if (dYaw < 0.82f) {
                                bestD2 = d2;
                                bestTile = ntid;
                                bestIdx = pi;
                                bestPos = ep.pos;
                                bestYaw = ep.yaw;
                            }
                        }
                    }
                }
            }

            int curIdx = int(tile.poles.size());
            tile.poles.push_back({{px, py, pz}, yaw, 1.f, 0.f, 0.f, 0.f, -1});
            ++infra.totalPoles;

            if (bestTile >= 0) {
                float cA = std::cos(bestYaw), sA = std::sin(bestYaw);
                float cB = std::cos(yaw),     sB = std::sin(yaw);
                // Link both wires; only bind crushable index when both poles live in this tile
                int idxA = (bestTile == tid) ? bestIdx : -1;
                for (float lx : {-1.25f, 1.25f}) {
                    Vec pA = {bestPos.x + lx * cA, bestPos.y + 9.15f, bestPos.z + lx * sA};
                    Vec pB = {px + lx * cB,        py + 9.15f,        pz + lx * sB};
                    tile.wires.push_back({pA, pB, 0.72f, 0.032f, idxA, curIdx});
                    ++infra.totalWires;
                }
            }
        }
    }

    // 3. Theater-Specific 3D Oilfields (Iraq/Kuwait GulfOil & NorthAfrica desert pipeline stations):
    //    Animated nodding pumpjacks, 28m drilling derricks, raised steel pipelines, and (on Iraq/Kuwait)
    //    iconic burning oil wellheads with flickering flames & towering black smoke plumes!
    const WorldTheater theater = resolveTheater(desert);
    if (theater == WorldTheater::GulfOil || theater == WorldTheater::NorthAfrica) {
        std::vector<OilStationAnchor> stations = infra.oilStations;
        if (stations.empty() && theater == WorldTheater::GulfOil) {
            // Standalone single-battle or test fallback: synthesize 2 Kuwaiti oilfield anchors in the battle box
            float bx0 = float(mem<int>(addr::g_BattleMinX)) / kUnits;
            float bx1 = float(mem<int>(addr::g_BattleMaxX)) / kUnits;
            float bz0 = float(mem<int>(addr::g_BattleMinZ)) / kUnits;
            float bz1 = float(mem<int>(addr::g_BattleMaxZ)) / kUnits;
            if (bx1 - bx0 < 1500.f || bz1 - bz0 < 1500.f ||
                bx0 < infra.x0 || bx1 > infra.x0 + spanM || bz0 < infra.z0 || bz1 > infra.z0 + spanM) {
                bx0 = cx - 4500.f; bx1 = cx + 4500.f;
                bz0 = cz - 4500.f; bz1 = cz + 4500.f;
            }
            float fpts[2][2] = {
                { bx0 + (bx1 - bx0) * 0.30f, bz0 + (bz1 - bz0) * 0.36f },
                { bx0 + (bx1 - bx0) * 0.72f, bz0 + (bz1 - bz0) * 0.66f },
            };
            for (int i = 0; i < 2; ++i) {
                if (!isWaterAt(fpts[i][0], fpts[i][1]) && !pointNearAnyTown(fpts[i][0], fpts[i][1], 240.f)) {
                    stations.push_back({fpts[i][0], fpts[i][1], i ? (kPi * 0.5f) : 0.f, true});
                }
            }
        }

        auto placePipe = [&](float ax, float az, float bx, float bz) {
            float ay = sampleGround(heights, ax, az, infra.x0, infra.z0) + 1.35f;
            float by = sampleGround(heights, bx, bz, infra.x0, infra.z0) + 1.35f;
            int wtx = infra.clampTile((ax + bx) * 0.5f, infra.x0);
            int wtz = infra.clampTile((az + bz) * 0.5f, infra.z0);
            infra.tiles[wtz * kGrid + wtx].wires.push_back({{ax, ay, az}, {bx, by, bz}, 0.f, 0.24f, -2, -2});
            ++infra.totalWires;
        };

        for (size_t si = 0; si < stations.size(); ++si) {
            const auto& st = stations[si];
            float c = std::cos(st.yaw), s = std::sin(st.yaw);
            auto toWorld = [&](float lx, float lz) -> std::pair<float, float> {
                return { st.x + lx * c - lz * s, st.z + lx * s + lz * c };
            };
            auto spotOk = [&](float wx, float wz) -> bool {
                if (wx < infra.x0 + 60.f || wx > infra.x0 + spanM - 60.f ||
                    wz < infra.z0 + 60.f || wz > infra.z0 + spanM - 60.f) return false;
                if (isWaterAt(wx, wz) || pointNearAnyBuilding(wx, wz, 14.f) || pointNearAnyTown(wx, wz, 90.f)) return false;
                return true;
            };

            // 1 tall 28m Steel Oil Drilling Derrick overlooking the gathering station
            {
                auto [dx, dz] = toWorld(0.f, -115.f);
                if (spotOk(dx, dz)) {
                    float dy = sampleGround(heights, dx, dz, infra.x0, infra.z0);
                    int tx = infra.clampTile(dx, infra.x0), tz = infra.clampTile(dz, infra.z0);
                    infra.tiles[tz * kGrid + tx].derricks.push_back({{dx, dy, dz}, st.yaw, 1.f, 0.f, 0.f, 0.f, -1});
                    ++infra.totalDerricks;
                    placePipe(st.x, st.z, dx, dz);
                }
            }

            // Grid of animated nodding Pumpjacks (6 on GulfOil, 3 on NorthAfrica) linked by raised steel pipes
            static constexpr float kPumpOffsets[6][2] = {
                {-155.f, -135.f}, { 155.f, -135.f},
                {-220.f,   45.f}, { 220.f,   45.f},
                {-145.f,  195.f}, { 145.f,  195.f},
            };
            const int pumpCount = st.burning ? 6 : 3;
            for (int pi = 0; pi < pumpCount; ++pi) {
                auto [px, pz] = toWorld(kPumpOffsets[pi][0], kPumpOffsets[pi][1]);
                if (!spotOk(px, pz)) continue;
                float py = sampleGround(heights, px, pz, infra.x0, infra.z0);
                int tx = infra.clampTile(px, infra.x0), tz = infra.clampTile(pz, infra.z0);
                float pyaw = st.yaw + ((pi & 1) ? kPi * 0.5f : 0.f);
                infra.tiles[tz * kGrid + tx].pumpjacks.push_back({{px, py, pz}, pyaw, 1.f, 0.f, 0.f, 0.f, -1});
                ++infra.totalPumpjacks;
                placePipe(st.x, st.z, px, pz);
            }

            // Iconic Burning Kuwaiti Oil Wells (GulfOil / Iraq theater): 2 per oilfield complex!
            if (st.burning) {
                static constexpr float kFlareOffsets[2][2] = {
                    {-295.f, -210.f}, { 280.f,  160.f},
                };
                for (int fi = 0; fi < 2; ++fi) {
                    auto [fx, fz] = toWorld(kFlareOffsets[fi][0], kFlareOffsets[fi][1]);
                    if (!spotOk(fx, fz)) continue;
                    float fy = sampleGround(heights, fx, fz, infra.x0, infra.z0);
                    int tx = infra.clampTile(fx, infra.x0), tz = infra.clampTile(fz, infra.z0);
                    // Align all smoke columns to the same desert prevailing wind direction!
                    infra.tiles[tz * kGrid + tx].flares.push_back({{fx, fy, fz}, 0.35f, 1.f, 0.f, 0.f, 0.f, -1});
                    ++infra.totalFlares;
                    placePipe(st.x, st.z, fx, fz);
                }
            }
        }
    }

    // Wells around each refinery on an oil field.
    if (theater == WorldTheater::GulfOil) for (const auto& site : installations::active) {
        if (site.kind != installations::Kind::Refinery) continue;
        static constexpr float wells[][2] = {{-185, -70}, {-170, 95}, {-60, 175}, {75, 185}, {190, 20}, {180, -120}, {10, -180}, {-120, -190}};
        for (const auto& w : wells) {
            const auto p = site.world(w[0], w[1]);
            if (p.x < infra.x0 + 60 || p.x > infra.x0 + spanM - 60 || p.z < infra.z0 + 60 || p.z > infra.z0 + spanM - 60 ||
                isWaterAt(p.x, p.z) || pointNearAnyBuilding(p.x, p.z, 14)) continue;
            const int tx = infra.clampTile(p.x, infra.x0), tz = infra.clampTile(p.z, infra.z0);
            infra.tiles[tz * kGrid + tx].pumpjacks.push_back({{p.x, sampleGround(heights, p.x, p.z, infra.x0, infra.z0), p.z}, w[0], 1.f, 0.f, 0.f, 0.f, -1});
            ++infra.totalPumpjacks;
        }
    }

    infra.loaded = true;
    LogPrintf("[WORLD-DYN] Infrastructure built (%s): %d HV pylons, %d road poles, %d pumpjacks, %d derricks, %d burning wells, %d wire/pipe spans\n",
              theaterName(theater), infra.totalPylons, infra.totalPoles,
              infra.totalPumpjacks, infra.totalDerricks, infra.totalFlares, infra.totalWires);
}

void WorldInfraCollectCasters(plants::Vec eye, float range, std::vector<plants::Vec>& outVerts) {
    using namespace world_dyn;
    if (!g_cfg.worldPowerlines || !infra.loaded) return;

    auto addBox = [&](Vec base, float w, float d, float h, float c, float s) {
        Vec v[8];
        for (int i = 0; i < 8; ++i) {
            float x = (i & 1 ? w : -w), z = (i & 2 ? d : -d);
            v[i] = {base.x + c * x - s * z, base.y + (i < 4 ? 0.f : h), base.z + s * x + c * z};
        }
        constexpr int faces[] = {4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 1, 3, 7,
                                 1, 7, 5, 3, 2, 6, 3, 6, 7, 2, 0, 4, 2, 4, 6};
        for (int idx : faces) outVerts.push_back(v[idx]);
    };

    for (const auto& s : installations::active) for (const auto& p : s.pieces) {
        if (p.wrecked || (p.shape != installations::Shape::Shelter && p.shape != installations::Shape::Hangar)) continue;
        const auto at = s.world(p.u, p.v);
        if (std::fabs(at.x - eye.x) > range || std::fabs(at.z - eye.z) > range) continue;
        const float y = sampleGround(&mem<int>(addr::g_WorldHeights), at.x, at.z, infra.x0, infra.z0);
        const bool across = s.turn & 1;
        addBox({at.x - eye.x, y + p.h * .7f - eye.y, at.z - eye.z}, (across ? p.d : p.w) * .42f, (across ? p.w : p.d) * .5f, p.h * .3f, 1, 0);
    }
    int z0 = infra.clampTile(eye.z - range, infra.z0), z1 = infra.clampTile(eye.z + range, infra.z0);
    int x0 = infra.clampTile(eye.x - range, infra.x0), x1 = infra.clampTile(eye.x + range, infra.x0);
    for (int tz = z0; tz <= z1; ++tz) {
        for (int tx = x0; tx <= x1; ++tx) {
            const auto& tile = infra.tiles[tz * kGrid + tx];
            for (const auto& p : tile.pylons) {
                if (std::fabs(p.pos.x - eye.x) > range || std::fabs(p.pos.z - eye.z) > range) continue;
                float c = std::cos(p.yaw), s = std::sin(p.yaw);
                Vec rel = {p.pos.x - eye.x, p.pos.y - eye.y, p.pos.z - eye.z};
                addBox(rel, 1.3f, 1.3f, 24.f, c, s);
                addBox({rel.x, rel.y + 17.2f, rel.z}, 6.2f, 0.4f, 0.8f, c, s);
            }
            for (const auto& p : tile.poles) {
                if (p.fallTime > 0.f) continue;
                if (std::fabs(p.pos.x - eye.x) > range || std::fabs(p.pos.z - eye.z) > range) continue;
                float c = std::cos(p.yaw), s = std::sin(p.yaw);
                Vec rel = {p.pos.x - eye.x, p.pos.y - eye.y, p.pos.z - eye.z};
                addBox(rel, 0.22f, 0.22f, 9.5f, c, s);
                addBox({rel.x, rel.y + 8.8f, rel.z}, 1.45f, 0.16f, 0.22f, c, s);
            }
            for (const auto& p : tile.derricks) {
                if (std::fabs(p.pos.x - eye.x) > range || std::fabs(p.pos.z - eye.z) > range) continue;
                float c = std::cos(p.yaw), s = std::sin(p.yaw);
                Vec rel = {p.pos.x - eye.x, p.pos.y - eye.y, p.pos.z - eye.z};
                addBox(rel, 2.2f, 2.2f, 28.f, c, s);
            }
            for (const auto& p : tile.pumpjacks) {
                if (std::fabs(p.pos.x - eye.x) > range || std::fabs(p.pos.z - eye.z) > range) continue;
                float c = std::cos(p.yaw), s = std::sin(p.yaw);
                Vec rel = {p.pos.x - eye.x, p.pos.y - eye.y, p.pos.z - eye.z};
                addBox(rel, 1.1f, 3.2f, 5.2f, c, s);
            }
        }
    }
}

void WorldInfraDraw(const FoliageFrame& f, int& draws, int& triangles) {
    using namespace world_dyn;
    g_stats.infraVisible = 0;
    if (!WorldInfraReady()) return;

    uint32_t ticks = mem<uint32_t>(addr::g_GameTicks);
    updatePoleCrush(ticks);

    const auto& scene = lighting3d::scene;
    Vec eye = scene.eye;
    const float* m = scene.camera;
    float zoom = scene.zoom, cx = scene.cx, cy = scene.cy;
    bool thermal = scene.thermal, night = scene.night;
    constexpr float ranges[] = {2000.f, 3000.f, 4000.f, 6000.f};
    float radius = ranges[std::clamp(g_cfg.drawDistMode, 0, 3)];
    float poleRadius = std::min(radius, 2400.f * std::min(zoom, 2.5f));
    float wireRadius = std::min(radius, 2200.f * std::min(zoom, 2.5f));
    float maxSlopeX = std::max(cx, 640.f - cx) / f.focalX;
    float maxSlopeY = std::max(cy, 480.f - cy) / 512.f;

    g_pylonBatch.clear();
    g_poleBatch.clear();
    g_pumpBatch.clear();
    g_derrickBatch.clear();
    g_flareBatch.clear();
    g_wireBatch.clear();
    g_torches.clear();

    auto inFrustum = [&](Vec pos, float padX, float padY, float maxR2) -> bool {
        float dx = pos.x - eye.x, dy = pos.y - eye.y, dz = pos.z - eye.z;
        if (dx * dx + dy * dy + dz * dz > maxR2) return false;
        float depth = dx * m[2] + dy * m[5] + dz * m[8];
        if (depth * zoom < -25.f) return false;
        if (std::fabs(dx * m[0] + dy * m[3] + dz * m[6]) > maxSlopeX * depth + padX) return false;
        if (std::fabs(dx * m[1] + dy * m[4] + dz * m[7]) > maxSlopeY * depth + padY) return false;
        return true;
    };

    const Vec wireColorHV   = {0.14f, 0.15f, 0.17f};
    const Vec wireColorRoad = {0.16f, 0.15f, 0.14f};
    const Vec pipeColorOil  = {0.54f, 0.51f, 0.45f};

    for (const auto& fort:bunker::sites) if (inFrustum(fort.base,6,4,6100.f*6100.f)) {
        float distance=std::hypot(eye.x-fort.base.x,eye.z-fort.base.z);
        bunker::mesh(fort,g_wireBatch,distance<900.f*zoom,thermal,night);
    }
    auto ground=[&](float x,float z) {
        return sampleGround(&mem<int>(addr::g_WorldHeights),x,z,infra.x0,infra.z0);
    };
    // The campaign's desert flag is unset in training and standalone battles.
    const bool dry=infra.activeTheater==WorldTheater::GulfOil || infra.activeTheater==WorldTheater::NorthAfrica;
    for (const auto& p:fieldworks::active) {
        Vec center{p.x,ground(p.x,p.z),p.z};
        float pad=p.length*.5f+6;
        if (!inFrustum(center,pad,pad,(radius+pad)*(radius+pad))) continue;
        bool detail=std::hypot(eye.x-p.x,eye.z-p.z)<550.f*zoom+pad;
        fieldworks::mesh(p,g_wireBatch,ground,detail,dry,thermal,night);
    }
    installations::grid={infra.x0,infra.z0,kTileM};
    for (auto& s:installations::active) for (auto& p:s.pieces) {
        using installations::Shape;
        Vec c=s.world(p.u,p.v);
        c.y=ground(c.x,c.z)+p.h*.5f;
        const float pad=installations::reach(p);
        if (!inFrustum(c,pad,pad+p.h,(6100+pad)*(6100+pad))) continue;
        if (!p.wrecked) {
            int when=0;
            for (auto i:p.boxes) when=std::max(when,mem<int>(addr::g_BuildingPool+72*i+0x44));
            p.wrecked=when!=0;
            // The whole structure falls at once, so none of it stays solid but unseen.
            if (when) for (auto i:p.boxes) mem<int>(addr::g_BuildingPool+72*i+0x44)=when;
        }
        const bool paved=p.shape==Shape::Pave, detail=paved || std::hypot(eye.x-c.x,eye.z-c.z)<650.f*zoom+pad;
        const auto look=thermal?installations::Look::Thermal:night?installations::Look::Night:installations::Look::Day;
        const auto sun=scene.sky.sun;
        auto& mesh=p.baked[detail];
        const int key=int(look)|p.wrecked<<2|dry<<3|(int(sun.x*50+60)*200+int(sun.z*50+60))<<4;
        if (mesh.key!=key) {
            mesh.v.clear(); mesh.key=key;
            installations::bake(s,p,mesh.v,ground,detail,dry,look,sun);
        }
        const size_t first=g_wireBatch.size(), n=mesh.v.size()/6;
        static_assert(sizeof(WireVert)==24);
        g_wireBatch.resize(first+n);
        if (n) std::memcpy(static_cast<void*>(&g_wireBatch[first]),mesh.v.data(),n*24);
        // Paving lies in the terrain. Slide it 1.5% toward the eye: the same pixels, but clear of the ground.
        if (paved) for (size_t i=first;i<first+n;i++) {
            auto& q=g_wireBatch[i].pos;
            q={q.x+(eye.x-q.x)*.015f,q.y+(eye.y-q.y)*.015f,q.z+(eye.z-q.z)*.015f};
        }
        const float base=c.y-p.h*.5f;
        if (p.shape==Shape::Flare && !p.wrecked) g_torches.push_back({c.x,base+p.h+1.5f,c.z});
        if (p.wrecked && installations::burns(p.shape) && p.shape!=Shape::Column) // a holed tank burns to the end of the battle
            g_flareBatch.push_back({{c.x,base,c.z},.35f,1.f,0.f,0.f,0.f});
    }
    const GLsizei fortVerts=GLsizei(g_wireBatch.size());
    const int view=mem<int>(addr::g_CurrentView);
    for (const auto& b:tc_gun::bodies()) {
        // From inside his own tank the player is behind armor or is the man himself.
        if (b.id==mem<uint32_t>(addr::g_PlayerVehicleId) && view!=8) continue;
        const auto p=reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(b.id);
        if (p<0x10000 || p>=0x80000000 || mem<uint32_t>(p)!=b.id || mem<int>(p+0x38)!=1 || mem<int>(p+0x74)!=0) continue;
        const auto td=mem<uint32_t>(p+0x288);
        if (td<0x10000 || td>=0x80000000 || !mem<uint8_t>(td+0x30)) continue;
        const auto hull=crewman::hullFrame(p);
        const float reach=1200.f*zoom;
        if (!inFrustum(hull.at,4,5,reach*reach)) continue;
        auto yaw=[&](uint32_t at) { return float(int32_t(mem<uint32_t>(at)-mem<uint32_t>(p+0x4c))*(6.28318530718/4294967296.)); };
        const auto ring=crewman::cupola(hull,yaw(p+0x78),yaw(td+0x128));
        const float dx=eye.x-ring.at.x,dy=eye.y-ring.at.y,dz=eye.z-ring.at.z;
        crewman::mesh(ring,{b.rise,b.aim,b.look},{scene.sky.sun,thermal,night,dry},
                      dx*dx+dy*dy+dz*dz<3600.f*zoom*zoom,g_wireBatch);
    }
    auto drawMan=[&](const bailout::Act& a,bool west) {
        const float reach=1500.f*zoom;
        if (!a.seen || !inFrustum(a.at,2,3,reach*reach)) return;
        const float dx=eye.x-a.at.x,dy=eye.y-a.at.y,dz=eye.z-a.at.z;
        bailout::mesh(a,west,{scene.sky.sun,thermal,night,dry},dx*dx+dy*dy+dz*dz<6400.f*zoom*zoom,ground,g_wireBatch);
    };
    const uint32_t clock=mem<uint32_t>(addr::g_GameTicks);
    for (const auto& party:bailout::parties) if (party.set) for (const auto& man:party.men)
        drawMan(bailout::act(man,(clock-party.start)/100.f,ground),party.west);
    for (const auto& r:bailout::repairs) if (r.party.set) for (const auto& man:r.party.men)
        drawMan(bailout::repairing(man,(clock-r.party.start)/100.f,r.home ? (clock-r.home)/100.f : -1.f,ground),r.party.west);
    const GLsizei crewVerts=GLsizei(g_wireBatch.size())-fortVerts;
    int z0 = infra.clampTile(eye.z - radius, infra.z0), z1 = infra.clampTile(eye.z + radius, infra.z0);
    int x0 = infra.clampTile(eye.x - radius, infra.x0), x1 = infra.clampTile(eye.x + radius, infra.x0);
    if (!g_cfg.worldPowerlines || !infra.loaded) z1=-1;
    for (int tz = z0; tz <= z1; ++tz) {
        for (int tx = x0; tx <= x1; ++tx) {
            const auto& tile = infra.tiles[tz * kGrid + tx];
            for (const auto& p : tile.pylons) {
                if (!inFrustum(p.pos, 32.f, 45.f, radius * radius)) continue;
                g_pylonBatch.push_back({p.pos, p.yaw, p.scaleY, p.fallX, p.fallZ, p.fallTime});
            }
            for (const auto& p : tile.poles) {
                if (!inFrustum(p.pos, 14.f, 20.f, poleRadius * poleRadius)) continue;
                g_poleBatch.push_back({p.pos, p.yaw, p.scaleY, p.fallX, p.fallZ, p.fallTime});
            }
            for (const auto& p : tile.pumpjacks) {
                if (!inFrustum(p.pos, 14.f, 16.f, radius * radius)) continue;
                g_pumpBatch.push_back({p.pos, p.yaw, p.scaleY, p.fallX, p.fallZ, p.fallTime});
            }
            for (const auto& p : tile.derricks) {
                if (!inFrustum(p.pos, 36.f, 52.f, radius * radius)) continue;
                g_derrickBatch.push_back({p.pos, p.yaw, p.scaleY, p.fallX, p.fallZ, p.fallTime});
            }
            for (const auto& p : tile.flares) {
                if (!inFrustum(p.pos, 48.f, 70.f, radius * radius)) continue;
                g_flareBatch.push_back({p.pos, p.yaw, p.scaleY, p.fallX, p.fallZ, p.fallTime});
            }
            for (const auto& w : tile.wires) {
                if (w.poleIdxA >= 0 && tile.poles[w.poleIdxA].fallTime > 0.f) continue;
                if (w.poleIdxB >= 0 && tile.poles[w.poleIdxB].fallTime > 0.f) continue;
                Vec mid = {(w.a.x + w.b.x) * .5f, (w.a.y + w.b.y) * .5f, (w.a.z + w.b.z) * .5f};
                if (w.poleIdxA == -2) {
                    if (!inFrustum(mid, 180.f, 30.f, radius * radius)) continue;
                    addPipeSpan(g_wireBatch, w.a, w.b, w.width, pipeColorOil);
                } else {
                    float rLim = (w.poleIdxA < 0) ? wireRadius : std::min(wireRadius, 1400.f * std::min(zoom, 2.5f));
                    if (!inFrustum(mid, 180.f, 80.f, rLim * rLim)) continue;
                    addCatenaryWire(g_wireBatch, w.a, w.b, w.sag, w.width, eye,
                                    w.poleIdxA < 0 ? wireColorHV : wireColorRoad);
                }
            }
        }
    }

    const bool hasPoles = !g_pylonBatch.empty() || !g_poleBatch.empty();
    const bool hasOil   = !g_pumpBatch.empty() || !g_derrickBatch.empty() || !g_flareBatch.empty() || !g_torches.empty();
    if (!hasPoles && !hasOil && g_wireBatch.empty()) return;

    Vec light = paletteLight(f.palette, thermal);
    Vec fog = {f.fogR, f.fogG, f.fogB};
    if (night) fog = light = scene.sky.horizon;
    const float nowSec = ticks * 0.01f;

    glDisable(GL_BLEND);

    if (hasPoles) {
        glEnable(GL_CULL_FACE);
        gl::UseProgram(g_poleProg);
        gl::UniformMatrix3fv(g_pu.camera, 1, GL_FALSE, m);
        gl::Uniform3f(g_pu.eye, eye.x, eye.y, eye.z);
        gl::Uniform3f(g_pu.light, light.x, light.y, light.z);
        gl::Uniform4f(g_pu.projection, f.focalX, cx, cy, zoom);
        gl::Uniform1f(g_pu.nowSec, nowSec);
        gl::Uniform1i(g_pu.thermal, thermal);
        gl::Uniform1i(g_pu.night, night);
        gl::Uniform3f(g_pu.fogColor, fog.x, fog.y, fog.z);
        gl::Uniform4f(g_pu.atmosphere, f.fogNear, f.fogFar, f.gamma, radius);
        g_infraLighting.bind();

        gl::BindVertexArray(g_poleVao);
        gl::BindBuffer(GL_ARRAY_BUFFER, g_poleInstVbo);
        auto drawInstBatch = [&](const std::vector<PoleGpuInst>& batch, int first, int count) {
            if (batch.empty() || count <= 0) return;
            gl::BufferData(GL_ARRAY_BUFFER, batch.size() * sizeof(PoleGpuInst), batch.data(), GL_STREAM_DRAW);
            gl::DrawArraysInstanced(GL_TRIANGLES, first, count, GLsizei(batch.size()));
            g_stats.infraVisible += int(batch.size());
            ++draws;
            triangles += int(batch.size()) * (count / 3);
        };
        drawInstBatch(g_pylonBatch, g_pylonFirst, g_pylonCount);
        drawInstBatch(g_poleBatch,  g_poleFirst,  g_poleCount);
        gl::BindVertexArray(0);
    }

    if (!g_wireBatch.empty()) {
        glDisable(GL_CULL_FACE);
        gl::UseProgram(g_wireProg);
        gl::UniformMatrix3fv(g_wu.camera, 1, GL_FALSE, m);
        gl::Uniform3f(g_wu.eye, eye.x, eye.y, eye.z);
        gl::Uniform3f(g_wu.light, light.x, light.y, light.z);
        gl::Uniform4f(g_wu.projection, f.focalX, cx, cy, zoom);
        gl::Uniform1i(g_wu.thermal, thermal);
        gl::Uniform1i(g_wu.night, night);
        gl::Uniform3f(g_wu.fogColor, fog.x, fog.y, fog.z);
        gl::Uniform4f(g_wu.atmosphere, f.fogNear, f.fogFar, f.gamma, radius);
        if (g_wu.air >= 0) {
            const auto& sky = scene.sky;
            gl::Uniform4f(g_wu.air, sky.horizon.x, sky.horizon.y, sky.horizon.z, sky.haze);
        }
        gl::BindVertexArray(g_wireVao);
        gl::BindBuffer(GL_ARRAY_BUFFER, g_wireVbo);
        gl::BufferData(GL_ARRAY_BUFFER, g_wireBatch.size() * sizeof(WireVert), g_wireBatch.data(), GL_STREAM_DRAW);
        // Fortifications get the weathering pass. Wire night/thermal shaders use
        // a constant tint, so keep the baked face shading in those views.
        GLsizei first=0;
        if (fortVerts || crewVerts) {
            gl::Uniform1i(g_wu.thermal,0);
            gl::Uniform1i(g_wu.night,0);
            gl::Uniform1f(g_wu.grain,thermal?.3f:1.f);
            const auto earth=thermal ? light : groundLight(f.palette,dry,night);
            gl::Uniform3f(g_wu.light,earth.x,earth.y,earth.z);
            if (fortVerts) { glDrawArrays(GL_TRIANGLES,0,fortVerts); ++draws; }
            first=fortVerts+crewVerts;
            if (crewVerts) { // the grain is fixed to the ground and would crawl over a moving tank
                gl::Uniform1f(g_wu.grain,0);
                glDrawArrays(GL_TRIANGLES,fortVerts,crewVerts);
                ++draws;
            }
            gl::Uniform3f(g_wu.light,light.x,light.y,light.z);
            gl::Uniform1i(g_wu.thermal,thermal);
            gl::Uniform1i(g_wu.night,night);
        }
        gl::Uniform1f(g_wu.grain,0);
        if (first<GLsizei(g_wireBatch.size())) {
            glDrawArrays(GL_TRIANGLES,first,GLsizei(g_wireBatch.size())-first);
            ++draws;
        }
        gl::BindVertexArray(0);
        triangles += int(g_wireBatch.size()) / 3;
    }

    // Retro 1998 pixel-art cutout renderer for Kuwait/Iraq & North Africa oilfield structures
    if (hasOil && g_oilProg && g_oilTex) {
        g_oilBatch.clear();
        Vec rightXZ = normVec({m[0], 0.f, m[6]});
        if (rightXZ.x * rightXZ.x + rightXZ.z * rightXZ.z < 0.01f) rightXZ = {1.f, 0.f, 0.f};

        // One upright quad. (u0,v0)-(u1,v1) is the texture rect: atlas pixels for sprite/lattice kinds,
        // slot-local 0..1 for fire & smoke (the vertex shader resolves the animated frame).
        auto emitQuad = [&](Vec p00, Vec p10, Vec p11, Vec p01, Vec nL, Vec nR, Vec nT,
                            float u0, float v0, float u1, float v1, float kind, float phase) {
            g_oilBatch.push_back({p00, nL, u0, v1, kind, 0.f, phase});
            g_oilBatch.push_back({p10, nR, u1, v1, kind, 0.f, phase});
            g_oilBatch.push_back({p11, nT, u1, v0, kind, 1.f, phase});
            g_oilBatch.push_back({p00, nL, u0, v1, kind, 0.f, phase});
            g_oilBatch.push_back({p11, nT, u1, v0, kind, 1.f, phase});
            g_oilBatch.push_back({p01, nT, u0, v0, kind, 1.f, phase});
        };
        auto emitCardUV = [&](Vec base, Vec across, float height, float u0, float v0, float u1, float v1,
                              float kind, float phase, bool flipU) {
            if (flipU) std::swap(u0, u1);
            Vec p00 = {base.x - across.x, base.y,          base.z - across.z};
            Vec p10 = {base.x + across.x, base.y,          base.z + across.z};
            Vec p11 = {base.x + across.x, base.y + height, base.z + across.z};
            Vec p01 = {base.x - across.x, base.y + height, base.z - across.z};
            // Rounded vertical-card lighting normal (matches woodland.png cutouts in foliage_mesh.cpp!)
            Vec faceN = normVec({-across.z, 0.35f, across.x});
            Vec nL = normVec({-across.x * 0.15f + faceN.x, 0.45f, -across.z * 0.15f + faceN.z});
            Vec nR = normVec({ across.x * 0.15f + faceN.x, 0.45f,  across.z * 0.15f + faceN.z});
            emitQuad(p00, p10, p11, p01, nL, nR, normVec({0.f, 0.85f, 0.f}), u0, v0, u1, v1, kind, phase);
        };
        auto emitCard = [&](Vec base, Vec across, float height, int cell, float kind, float phase, bool flipU) {
            emitCardUV(base, across, height, (cell * 256.f + 8.f) / 1024.f, 8.f / 1024.f,
                       (cell * 256.f + 248.f) / 1024.f, 248.f / 1024.f, kind, phase, flipU);
        };
        auto across = [&](float halfW) { return Vec{rightXZ.x * halfW, 0.f, rightXZ.z * halfW}; };

        // 1. Pumpjacks (Cell 0): 11.5m x 11.5m retro cylindrical cutout (preserves 1:1 sprite aspect!)
        for (const auto& p : g_pumpBatch) {
            float phase = p.pos.x * 0.037f + p.pos.z * 0.029f;
            bool flipU = (std::sin(p.yaw * 2.0f + phase) < 0.f);
            emitCard({p.pos.x, p.pos.y - 0.35f, p.pos.z}, across(5.75f), 11.5f * p.scaleY, 0, 0.f, phase, flipU);
            ++g_stats.infraVisible;
        }

        // 2. Oil drilling derricks
        for (const auto& d : g_derrickBatch) {
            float phase = d.pos.x * 0.019f + d.pos.z * 0.023f;
            float c = std::cos(d.yaw), s = std::sin(d.yaw);
            float h = 29.0f * d.scaleY;
            Vec base = {d.pos.x, d.pos.y - 0.35f, d.pos.z};
            if (!g_oilStockFx) {
                // Fallback: 2 perpendicular crossed sprite cards (Cell 1)
                emitCard(base, { c * 14.5f, 0.f, s * 14.5f}, h, 1, 1.f, phase, false);
                emitCard(base, {-s * 14.5f, 0.f, c * 14.5f}, h, 1, 1.f, phase, true);
                ++g_stats.infraVisible;
                continue;
            }
            // True 3D tapered 4-legged tower skinned with the stock radio-mast lattice bay (micro_1.pcx):
            // each storey of each face is split into near-square X-braced bays, see-through like the
            // game's own masts. Back faces show through the gaps, so the lattice reads in depth.
            constexpr float lu0 = ((kLatticeSlot % 8) * 128.f + 10.f) / 1024.f;
            constexpr float lu1 = ((kLatticeSlot % 8) * 128.f + 118.f) / 1024.f;
            constexpr float lv0 = (256.f + (kLatticeSlot / 8) * 128.f + 36.f) / 1024.f;
            constexpr float lv1 = (256.f + (kLatticeSlot / 8) * 128.f + 128.f) / 1024.f;
            constexpr int kStoreys = 9;
            const float baseHalf = 4.4f, topHalf = 0.95f;
            auto corner = [&](int k, float half, float y) {
                // k = 0..3 counter-clockwise legs in the derrick's yawed frame
                float lx = (k == 0 || k == 3) ? -half : half;
                float lz = (k < 2) ? -half : half;
                return Vec{base.x + c * lx - s * lz, base.y + y, base.z + s * lx + c * lz};
            };
            for (int st = 0; st < kStoreys; ++st) {
                float y0 = h * st / kStoreys, y1 = h * (st + 1) / kStoreys;
                float w0 = baseHalf + (topHalf - baseHalf) * (float(st) / kStoreys);
                float w1 = baseHalf + (topHalf - baseHalf) * (float(st + 1) / kStoreys);
                int bays = std::max(1, int(std::lround((w0 + w1) / (y1 - y0))));
                for (int face = 0; face < 4; ++face) {
                    Vec a0 = corner(face, w0, y0), b0 = corner((face + 1) % 4, w0, y0);
                    Vec a1 = corner(face, w1, y1), b1 = corner((face + 1) % 4, w1, y1);
                    Vec mid = {(a0.x + b0.x) * .5f - base.x, 0.f, (a0.z + b0.z) * .5f - base.z};
                    Vec n = normVec({mid.x, 0.35f * std::max(1.f, std::sqrt(mid.x * mid.x + mid.z * mid.z)), mid.z});
                    auto lerp = [](Vec p, Vec q, float t) {
                        return Vec{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.z + (q.z - p.z) * t};
                    };
                    for (int bIdx = 0; bIdx < bays; ++bIdx) {
                        float t0 = float(bIdx) / bays, t1 = float(bIdx + 1) / bays;
                        emitQuad(lerp(a0, b0, t0), lerp(a0, b0, t1), lerp(a1, b1, t1), lerp(a1, b1, t0),
                                 n, n, n, lu0, lv0, lu1, lv1, 5.f, phase);
                    }
                }
            }
            // Crown platform: a horizontal lattice grating capping the tower
            {
                Vec c0 = corner(0, topHalf * 1.6f, h), c1 = corner(1, topHalf * 1.6f, h);
                Vec c2 = corner(2, topHalf * 1.6f, h), c3 = corner(3, topHalf * 1.6f, h);
                Vec up = {0.f, 1.f, 0.f};
                emitQuad(c0, c1, c2, c3, up, up, up, lu0, lv0, lu1, lv1, 5.f, phase);
            }
            // Drill floor grating one storey up (the "derrick floor" over the substructure)
            {
                float y = h / kStoreys;
                float w = baseHalf + (topHalf - baseHalf) / kStoreys;
                Vec up = {0.f, 1.f, 0.f};
                emitQuad(corner(0, w, y), corner(1, w, y), corner(2, w, y), corner(3, w, y),
                         up, up, up, lu0, lv0, lu1, lv1, 5.f, phase);
            }
            ++g_stats.infraVisible;
        }

        if (g_oilStockFx) for (const auto& t : g_torches) {
            const float phase = t.x * .023f + t.z * .031f;
            emitCardUV(t, across(3.6f), 7.5f, 0.f, 40.f / 128.f, 110.f / 128.f, 1.f, 4.f, phase, false);
        }

        // 3. Burning Kuwaiti oil wells
        for (const auto& fl : g_flareBatch) {
            float phase = fl.pos.x * 0.023f + fl.pos.z * 0.031f;
            bool flipF = (std::sin(phase * 7.0f) < 0.f);
            if (!g_oilStockFx) {
                // Cell 3 already includes an ember bed at x=68 of the 256px
                // sprite. Register it on the well in billboard space. Stacking
                // a second copy higher up also duplicated the burning base.
                emitCard({fl.pos.x, fl.pos.y - .30f, fl.pos.z}, across(8.75f), 17.5f, 2, 2.f, phase, flipF);
                constexpr float halfW=23.f;
                constexpr float offset=halfW*(1.f-2.f*(68.f-8.f)/240.f);
                Vec root={fl.pos.x+rightXZ.x*offset,fl.pos.y+8.f,fl.pos.z+rightXZ.z*offset};
                emitCardUV(root,across(halfW),56.f,0.f,0.f,1.f,1.f,3.f,phase,false);
                ++g_stats.infraVisible;
                continue;
            }
            // Wellhead iron only (rows 174..248 of Cell 2, flame cropped off), 4.2m tall
            constexpr float wh = 4.2f, wPxH = 74.f;
            emitCardUV({fl.pos.x, fl.pos.y - 0.30f, fl.pos.z}, across(wh * 128.f / wPxH), wh,
                       512.f / 1024.f, 174.f / 1024.f, 768.f / 1024.f, 248.f / 1024.f, 2.f, phase, flipF);
            // Stock fire00..13 loop roaring off the stack: flame body sits in x 0..110, y 40..128 of its slot
            Vec top = {fl.pos.x, fl.pos.y + wh - 0.9f, fl.pos.z};
            float fu1 = 110.f / 128.f, fv0 = 40.f / 128.f;
            emitCardUV(top, across(8.0f), 14.f, 0.f, fv0, fu1, 1.f, 4.f, phase, false);
            emitCardUV({top.x + rightXZ.x * 1.6f, top.y - 0.4f, top.z + rightXZ.z * 1.6f}, across(5.6f), 10.f,
                       fu1, fv0, 0.f, 1.f, 4.f, phase + 0.93f, false);
            // Stock smok3..8 wreck-smoke loop as a towering crude-oil plume (column x 32..96, y 16..128).
            // Its fiery base sits at u~0.2 of the column, so each card is shifted right to plant that
            // base in the wellhead flame; two full frames at different phases give volume without seams.
            float su0 = 32.f / 128.f, su1 = 96.f / 128.f, sv0 = 16.f / 128.f;
            constexpr float kBaseU = 13.f / 64.f;
            for (int k = 0; k < 2; ++k) {
                float hgt = k ? 66.f : 80.f;
                float halfW = hgt * (64.f / 112.f) * .5f;
                float shift = (.5f - kBaseU) * 2.f * halfW + (k ? 1.2f : 0.f);
                Vec b = {top.x + rightXZ.x * shift, top.y + (k ? 3.f : 4.f), top.z + rightXZ.z * shift};
                emitCardUV(b, across(halfW), hgt, su0, sv0, su1, 1.f, 3.f, phase + k * 1.9f, false);
            }
            ++g_stats.infraVisible;
        }

        glDisable(GL_CULL_FACE);
        gl::UseProgram(g_oilProg);
        gl::UniformMatrix3fv(g_ou.camera, 1, GL_FALSE, m);
        gl::Uniform3f(g_ou.eye, eye.x, eye.y, eye.z);
        gl::Uniform3f(g_ou.light, light.x, light.y, light.z);
        gl::Uniform4f(g_ou.projection, f.focalX, cx, cy, zoom);
        gl::Uniform1f(g_ou.nowSec, nowSec);
        gl::Uniform1i(g_ou.thermal, thermal);
        gl::Uniform1i(g_ou.night, night);
        gl::Uniform3f(g_ou.fogColor, fog.x, fog.y, fog.z);
        gl::Uniform4f(g_ou.atmosphere, f.fogNear, f.fogFar, f.gamma, radius);
        g_oilLighting.bind();
        gl::ActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, g_oilTex);
        gl::Uniform1i(g_ou.oilAtlas, 0);
        gl::Uniform1i(g_ou.stockFx, g_oilStockFx);

        gl::BindVertexArray(g_oilVao);
        gl::BindBuffer(GL_ARRAY_BUFFER, g_oilVbo);
        gl::BufferData(GL_ARRAY_BUFFER, g_oilBatch.size() * sizeof(OilCutoutVert), g_oilBatch.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(g_oilBatch.size()));
        gl::BindVertexArray(0);
        glBindTexture(GL_TEXTURE_2D, 0);
        ++draws;
        triangles += int(g_oilBatch.size()) / 3;
    }

    glDisable(GL_CULL_FACE);
}

} // namespace m1

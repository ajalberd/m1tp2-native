#include "bunker.h"
#include "damage_model.h"
#include "vehicle_trace.h"
#include "fieldworks.h"
#include "radio_chatter.h"
#include "proving_grounds.h"
#include "forest_cover.h"
#include "foliage_3d.h"
#include "world_dynamic.h"
#include "net_lan.h"
#include "common.h"
#include "patch.h"
#include <algorithm>
#include <cmath>

namespace m1 {
namespace cover {
constexpr int size = 64;
constexpr int tile = 750 * 256;
constexpr int canopyHeight = 0x1554; // Native canopy query for terrain 6/14.
constexpr int lineHeight = 0x1400;   // Native treerun height.
constexpr uint32_t checkLos = 0x43FDF0;
using Query = int(__cdecl*)(int*, int*, int*, int, int, int, uint32_t, int);

struct Point {
    int x, y, z;
};
struct Hit {
    double t = 1;
    int result = 0;
    void record(double at, int code) {
        if (at < t || (!result && at == t)) {
            t = at;
            result = code;
        }
    }
};

// Use the map's triangles and treeruns even where no detailed trees are
// resident. Work in world units so a segment ending exactly on a tile
// boundary finds the same edge in either direction.
Hit trace(Point start, Point end, bool solidLines) {
    Hit hit;
    if (mem<int>(addr::g_WorldTileSize) != tile) return hit;
    const int* terrain = &mem<int>(addr::g_WorldTerrainGrid);
    const int* lines = &mem<int>(addr::g_TreerunGrid);
    const int* heights = &mem<int>(addr::g_WorldHeights);
    double x = double(start.x) - mem<int>(addr::g_WorldOriginX);
    double z = double(start.z) - mem<int>(addr::g_WorldOriginZ);
    double dx = double(end.x) - start.x;
    double dz = double(end.z) - start.z;
    double dy = double(end.y) - start.y;

    // Cut only at grid boundaries and the NW-SE triangle diagonals. A
    // fixed-distance sample can miss a thin corner or a whole flight step.
    double cuts[2 + 2 * (size + 1) + (2 * size + 1)] = {0, 1};
    int count = 2;
    auto split = [&](double a, double da, int low, int axis) {
        if (da == 0) return;
        int first = std::max(low, int(std::ceil(std::min(a, a + da) / tile)));
        int last = std::min(size, int(std::floor(std::max(a, a + da) / tile)));
        for (int k = first; k <= last; ++k) {
            double t = (k * tile - a) / da;
            if (t < 0 || t > 1) continue;
            if (t > 0 && t < 1) cuts[count++] = t;
            if (!solidLines || axis == 2 || k == size || t > hit.t) continue;
            // The actual hedgerow occupies the middle 3/4 of a tile edge.
            double along = (axis == 0 ? z + dz * t : x + dx * t) / tile;
            if (along < 0 || along >= size) continue;
            int cell = int(along);
            double f = along - cell;
            if (f < .125 || f > .875) continue;
            int tx = axis == 0 ? k : cell, tz = axis == 0 ? cell : k;
            if (!lines[(tz * size + tx) * 2 + axis]) continue;
            auto h = heights + tz * (size + 1) + tx;
            double ground = h[0] * (1 - f) + h[axis == 0 ? size + 1 : 1] * f;
            if (start.y + dy * t <= ground + lineHeight) hit.record(t, -2 - axis);
        }
    };
    split(x, dx, 0, 0);
    split(z, dz, 0, 1);
    split(x - z, dx - dz, -size, 2);
    std::sort(cuts, cuts + count);
    for (int i = 1; i < count; ++i) {
        double a = cuts[i - 1], b = cuts[i];
        if (a >= hit.t) break;
        if (b - a < 1e-12) continue;
        double mid = (a + b) * .5;
        double mx = (x + mid * dx) / tile, mz = (z + mid * dz) / tile;
        if (mx < 0 || mz < 0 || mx >= size || mz >= size) continue;
        int tx = int(mx), tz = int(mz);
        bool upper = mx - tx > mz - tz;
        if (!IsDenseForest(terrain[(tz * size + tx) * 2 + upper])) continue;

        // The ground and the segment are both linear inside one triangle.
        // Test the whole interval, including descending through the canopy.
        auto h = heights + tz * (size + 1) + tx;
        auto clearance = [&](double t) {
            double u = (x + dx * t) / tile - tx, v = (z + dz * t) / tile - tz;
            double ground = h[0] * (1 - std::max(u, v)) + h[size + 2] * std::min(u, v) +
                            h[upper ? 1 : size + 1] * std::abs(u - v);
            return start.y + t * dy - ground - canopyHeight;
        };
        double ca = clearance(a), cb = clearance(b);
        if (ca <= 0)
            hit.record(a, -1);
        else if (cb <= 0)
            hit.record(a + (b - a) * ca / (ca - cb), -1);
    }
    return hit;
}

int query(Query native, bool spotting, bool passTreelines, int* x, int* y, int* z,
          int sx, int sy, int sz, uint32_t self, int flags) {
    // Dense forests (terrain 6/14) always block both spotting and projectiles.
    // Thin treelines (treerun.dat) never stop shells/projectiles (passTreelines=true) and
    // honor treelineSpotting for spotting & fire-control checks.
    bool solidLines = !passTreelines && (!spotting || !g_cfg.treelineSpotting);
    int origX = *x, origY = *y, origZ = *z;
    Hit hit = trace({sx, sy, sz}, {origX, origY, origZ}, solidLines);
    // Open-field 3D groves (foliageMode == 2) block spotting & fire-control just like trees you see,
    // while shells already in flight (passTreelines) punch cleanly through them.
    if (!passTreelines) {
        double groveT = 1.0;
        if (FoliageTraceOpenGrove(double(sx), double(sy), double(sz),
                                  double(origX), double(origY), double(origZ), groveT)) {
            hit.record(groveT, -1);
        }
    }
    auto runNative = [&](int* ex, int* ey, int* ez) -> int {
        int cx = sx, cy = sy, cz = sz;
        int tx = *ex, ty = *ey, tz = *ez;
        for (int attempt = 0; attempt < 4; ++attempt) {
            int result = native(ex, ey, ez, cx, cy, cz, self, flags);
            // When projectiles pass through thin treelines, ignore native 2D treerun billboard hits (-2/-3)
            // and continue tracing from just past the treerun plane so hills/buildings/tanks behind it still collide!
            if (!passTreelines || (result != -2 && result != -3)) return result;
            double dx = double(tx) - double(*ex);
            double dy = double(ty) - double(*ey);
            double dz = double(tz) - double(*ez);
            double rem = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (rem < 12.0) {
                *ex = tx; *ey = ty; *ez = tz;
                return 0;
            }
            double step = std::min(16.0, rem * 0.5) / rem;
            cx = *ex + int(std::round(dx * step));
            cy = *ey + int(std::round(dy * step));
            cz = *ez + int(std::round(dz * step));
            *ex = tx; *ey = ty; *ez = tz;
        }
        return 0;
    };
    if (!hit.result) return runNative(x, y, z);
    // Clip before the native trace so nearer objects and terrain still win,
    // and the game never records a hit on a unit beyond cover.
    auto clip = [&](int a, int b) { return int(std::round(a + hit.t * (double(b) - a))); };
    *x = clip(sx, origX);
    *y = clip(sy, origY);
    *z = clip(sz, origZ);
    if (*x == sx && *y == sy && *z == sz) return hit.result;
    int result = runNative(x, y, z);
    return result ? result : hit.result;
}

// Legacy 2-flag overload preserved for unit tests & spotting/fire-control checks
int query(Query native, bool spotting, int* x, int* y, int* z, int sx, int sy, int sz, uint32_t self, int flags) {
    return query(native, spotting, false, x, y, z, sx, sy, sz, self, flags);
}

template <bool spotting, bool passTreelines, bool nets = false>
int __cdecl check(int* x, int* y, int* z, int sx, int sy, int sz, uint32_t self, int flags) {
    auto native=reinterpret_cast<Query>(checkLos);
    const plants::Vec from{sx/256.f,sy/256.f,sz/256.f},to{*x/256.f,*y/256.f,*z/256.f};
    if constexpr (nets)
        if (WorldFieldworkConceals(from,to)) return -1;
    if constexpr (passTreelines) if (self) {
        float t=1,bank=1;
        const auto* shelter=bunker::struck(from,to,t);
        // APFSDS goes through a sand berm. Everything else bursts on it.
        bool earth=false;
        if (!fieldworks::active.empty() && mem<int>(self+0x74)!=22) {
            plants::Vec shooter;
            const bool known=RadioShooterPosition(self,shooter.x,shooter.z);
            earth=WorldFieldworkBlocks(from,to,known?&shooter:nullptr,bank) && (!shelter || bank<t);
        }
        if (earth) t=bank;
        if (shelter || earth) {
            auto clip=[&](int a,int b){ return a+int(std::lround((b-a)*t)); };
            *x=clip(sx,*x); *y=clip(sy,*y); *z=clip(sz,*z);
            if (*x!=sx || *y!=sy || *z!=sz) {
                int hit=query(native,false,true,x,y,z,sx,sy,sz,self,flags);
                if (hit && (earth || unsigned(hit)!=shelter->id)) return hit;
            }
            if (!earth) range::bunkerHit(self,shelter->id);
            return -1; // stock terrain impact, including explosion and projectile cleanup
        }
    }
    return query(native,spotting,passTreelines,x,y,z,sx,sy,sz,self,flags);
}

struct LongHit { uint32_t round = 0, target = 0; int offset[3]{}; } longHits[32];
unsigned longHead = 0;

// One flight step of a round. The stock vehicle box covers the middle 4 m of a target, so also test
// the true shape of the shooter's enemies. It only adds hits, and never on the shooter's own side.
int __cdecl flight(int* x, int* y, int* z, int sx, int sy, int sz, uint32_t self, int flags) {
    const int stock = check<false, true>(x, y, z, sx, sy, sz, self, flags);
    if (stock == -4 && self && mem<int>(self + 0x38) == 6 && range::automated())
        LogPrintf("[COVER] Missile %08X (weapon %d) bursts on a building at (%d,%d)m, %d m up\n", mem<uint32_t>(self), mem<int>(self + 0x74),
                  *x / 256, *z / 256, (*y - reinterpret_cast<int(__cdecl*)(int, int)>(0x43F080)(*x, *z)) / 256);
    // In co-op the shooter's PC decides what a round hits.
    if (!self || (NetLanSessionActive() && mem<uint32_t>(self) >> 24 != mem<uint32_t>(addr::g_LocalMachineId))) return stock;
    const shape::V3 from{double(sx), double(sy), double(sz)};
    shape::V3 dir{double(*x) - sx, double(*y) - sy, double(*z) - sz};
    double best = std::sqrt(shape::dot(dir, dir));
    if (best < 1) return stock;
    dir = {dir.x / best, dir.y / best, dir.z / best};
    const uint32_t shooter = RadioShooter(self);
    if (!shooter) return stock;
    auto side = [](uint32_t p) { return mem<uint32_t>(mem<uint32_t>(p + 0x288) + 0x30) & 0xC000u; };
    const uint32_t mine = side(shooter);
    const bool shell = damage::tankRound(mem<int>(self + 0x74));
    const uint32_t hit = shape::trace(from, dir, best, [&](uint32_t t) {
        const uint32_t td = mem<uint32_t>(t + 0x288);
        if (td < 0x10000 || td >= 0x80000000 || !mem<uint8_t>(td + 0x30) || side(t) == mine) return false;
        // Only aimed tank rounds need the full length of an aircraft.
        return (mem<int>(t + 0x38) == 1 || shell) && !bunker::find(mem<uint32_t>(t));
    });
    if (!hit || mem<int>(hit) == stock) return stock;
    const auto* s = shape::of(mem<int>(hit + 0x74));
    const bool turret = mem<int>(hit + 0x38) == 1 && s && sy + dir.y * best - mem<int>(hit + 0x44) > s->hull.top;
    const auto struck = shape::facing(dir, turret);
    longHits[longHead++ % 32] = {mem<uint32_t>(self), mem<uint32_t>(hit), {int(struck.x), int(struck.y), int(struck.z)}};
    *x = sx + int(std::lround(dir.x * best));
    *y = sy + int(std::lround(dir.y * best));
    *z = sz + int(std::lround(dir.z * best));
    return mem<int>(hit);
}
} // namespace cover

bool CoverLongHit(uint32_t round, uint32_t target, uint32_t& dx, uint32_t& dy, uint32_t& dz) {
    for (auto& h : cover::longHits) {
        if (!round || h.round != round || h.target != target) continue;
        dx = uint32_t(h.offset[0]); dy = uint32_t(h.offset[1]); dz = uint32_t(h.offset[2]);
        h = {};
        return true;
    }
    return false;
}

void InstallForestCoverHooks() {
    // Dense forests (6/14) always block spotting, fire-control, and projectiles.
    // Thin treelines (treerun.dat) block spotting and fire-control when treelineSpotting is off
    // (default, matching 3D hedgerows), or honor native sprite gap checks when on.
    int ok = 0;
    // Camouflage nets affect acquisition only. 0x4169FF is the player's aimed designation ray,
    // which can see through the holes in the mesh.
    ok += InstallCallVerified(0x415E08, cover::checkLos, reinterpret_cast<void*>(&cover::check<true, false, true>));
    ok += InstallCallVerified(0x4169FF, cover::checkLos, reinterpret_cast<void*>(&cover::check<true, false>));
    // Range, aircraft and ground-unit fire-control checks: obey treeline & 3D grove cover just like spotting
    // so AI tanks cannot lock on and fire through solid treelines.
    for (uint32_t site : {0x4161F2, 0x405482, 0x405591, 0x405CCC, 0x420F02})
        ok += InstallCallVerified(site, cover::checkLos, reinterpret_cast<void*>(&cover::check<true, false>));
    // All three projectile flight-step paths: shells & rounds punch cleanly through thin treelines, still blocked by dense forest!
    for (uint32_t site : {0x407025, 0x407DC9, 0x4086D8})
        ok += InstallCallVerified(site, cover::checkLos, reinterpret_cast<void*>(&cover::flight));
    LogPrintf("[COVER] %d/10 terrain and treeline checks installed, spotting gaps %s, 3D groves block sight, shells pass thin treelines\n", ok,
              g_cfg.treelineSpotting ? "on" : "off");
}

bool CoverHasLineOfSight(const uint8_t* observer, const uint8_t* target, int32_t targetId, int32_t targetType) {
    if (!observer || !target) return false;
    int sx = *reinterpret_cast<const int32_t*>(observer + 0x40);
    int sy = *reinterpret_cast<const int32_t*>(observer + 0x44) + 0x1D4; // native eye height (0x415DF4)
    int sz = *reinterpret_cast<const int32_t*>(observer + 0x48);
    int ex = *reinterpret_cast<const int32_t*>(target + 0x40);
    int ey = *reinterpret_cast<const int32_t*>(target + 0x44) + (targetType == 9 ? 0 : 0x1D4);
    int ez = *reinterpret_cast<const int32_t*>(target + 0x48);
    uint32_t self = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(observer));
    if (WorldFieldworkConceals({sx/256.f,sy/256.f,sz/256.f},{ex/256.f,ey/256.f,ez/256.f}))
        return false;
    int hit = cover::query(reinterpret_cast<cover::Query>(cover::checkLos),
                           /*spotting=*/true, /*passTreelines=*/false,
                           &ex, &ey, &ez, sx, sy, sz, self, 0x10);
    return hit == 0 || hit == targetId;
}

bool CoverSeesPoint(const float (&from)[3], const float (&to)[3], uint32_t unit) {
    int e[3], s[3];
    for (int i = 0; i < 3; ++i) { e[i] = int(to[i] * 256); s[i] = int(from[i] * 256); }
    auto& struck = mem<uint32_t>(0x4B01D0); // the building the last test ran into
    const auto kept = struck;
    const int hit = cover::query(reinterpret_cast<cover::Query>(cover::checkLos), true, false,
                                 &e[0], &e[1], &e[2], s[0], s[1], s[2], unit, 0x10);
    struck = kept;
    return hit == 0 || (unit && hit == mem<int>(unit));
}

bool CoverBuildingBetween(const float (&from)[3], const float (&to)[3]) {
    int e[3], s[3];
    for (int i = 0; i < 3; ++i) { e[i] = int(to[i] * 256); s[i] = int(from[i] * 256); }
    auto& struck = mem<uint32_t>(0x4B01D0);
    const auto kept = struck;
    constexpr int noVehicles = 8, building = -4;
    const int hit = reinterpret_cast<cover::Query>(cover::checkLos)(&e[0], &e[1], &e[2], s[0], s[1], s[2], 0, noVehicles);
    struck = kept;
    return hit == building;
}
} // namespace m1

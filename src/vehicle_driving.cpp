#include "vehicle_driving.h"
#include "crew.h"
#include "common.h"
#include "evasion.h"
#include "glide_gl.h"
#include "net_lan.h"
#include "patch.h"
#include "strongpoint.h"
#include "threat.h"
#include "vehicle_damage.h"
#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace m1 {
namespace driving {
constexpr float units = 256.f;
constexpr float radians = 6.28318530718f / 4294967296.f;
constexpr uint32_t hitBuilding = 0x4B01D0;
bool installed = false;

bool crossableTreelines() {
    return installed && GlideReplacesForests();
}

// Leave all seven stock driver terrain checks in place. 0x43F3C0 rejects
// water and either forest triangle (6 or 14), never a thin treerun.
bool treeContact(int result, uint32_t node) {
    if (result == -2 || result == -3) return true;
    // A raised forest floor is -4 with no node. Kinds 1 and 2 are
    // forest boundary walls, separate from the crossable treerun grid.
    if (result != -4 || !node) return false;
    uint32_t offset = node - addr::g_BuildingPool;
    if (offset >= 3000 * 72 || offset % 72) return false;
    int kind = mem<int>(node + 4);
    return kind == 0 && IsSceneryVegetation(mem<int>(node + 64));
}

// Intercept only the driver's forward and bumper probes. Retain native
// contact reporting for solid scenery and other vehicles.
int __cdecl probe(int* x, int* y, int* z, int sx, int sy, int sz, uint32_t self, int flags) {
    auto original = reinterpret_cast<decltype(&probe)>(0x43FDF0);
    if (!crossableTreelines() || !self || mem<int>(self + 0x38) != 1)
        return original(x, y, z, sx, sy, sz, self, flags);
    auto& node = mem<uint32_t>(hitBuilding);
    uint32_t previous = node;
    node = 0;
    int ex = *x, ey = *y, ez = *z;
    int result = original(x, y, z, sx, sy, sz, self, flags);
    bool ignore = treeContact(result, node);
    if (ignore || !node) node = previous;
    if (!ignore) return result;
    *x = ex;
    *y = ey;
    *z = ez;
    return 0;
}

// Local, vehicle-relative metres. Inflate footprints by half the vehicle
// width plus steering clearance. Moving obstacles use relative velocity.
struct Obstacle {
    float left, top, right, bottom, vx, vz;
    int id;
    float entry(float dx, float dz, float seconds) const {
        dx -= vx * seconds;
        dz -= vz * seconds;
        float entryTime = 0, exitTime = 1;
        auto slab = [&](float low, float high, float delta) {
            if (std::abs(delta) < .0001f) return low <= 0 && high >= 0;
            float a = low / delta, b = high / delta;
            entryTime = std::max(entryTime, std::min(a, b));
            exitTime = std::min(exitTime, std::max(a, b));
            return entryTime < exitTime;
        };
        if (!slab(left, right, dx) || !slab(top, bottom, dz)) return 1;
        // Don't trap a vehicle already inside the margin when moving away.
        if (!entryTime && dx * (left + right) + dz * (top + bottom) <= 0) return 1;
        return entryTime;
    }
};

struct Corridor {
    Obstacle nearby[64];
    int count = 0;
    bool collect(uint32_t self, float x, float z, float reach) {
        int buildings = std::clamp(mem<int>(addr::g_BuildingCount), 0, 3000);
        for (int i = 0; i < buildings; ++i) {
            auto b = &mem<int>(addr::g_BuildingPool + 72 * i);
            if (b[1] || b[17] || IsSceneryVegetation(b[16])) continue;
            constexpr float margin = 3.f;
            float l = std::min(b[2], b[5]) / units - x - margin, r = std::max(b[2], b[5]) / units - x + margin;
            float t = std::min(b[4], b[7]) / units - z - margin, f = std::max(b[4], b[7]) / units - z + margin;
            if (l > reach || r < -reach || t > reach || f < -reach) continue;
            if (count == 64) return false;
            nearby[count++] = {l, t, r, f, 0, 0, 0};
        }
        int objects = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
        for (int i = 0; i < objects; ++i) {
            auto p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
            if (p == self || p < 0x10000 || p >= 0x80000000u || mem<int>(p + 0x38) != 1) continue;
            float dx = mem<int>(p + 0x40) / units - x, dz = mem<int>(p + 0x48) / units - z;
            if (std::abs(dx) > reach + 60 || std::abs(dz) > reach + 60) continue;
            if (count == 64) return false;
            nearby[count++] = {dx - 5, dz - 5, dx + 5, dz + 5, mem<int>(p + 0x58) / units,
                               mem<int>(p + 0x60) / units, mem<int>(p)};
        }
        return count != 0;
    }

    float clearance(float dx, float dz, float reach, float speed, int& traffic) const {
        float distance = 1;
        for (int i = 0; i < count; ++i) {
            // Predict both vehicles over the same interval. Extending only our
            // distance by the static safety margin causes swerving in convoys.
            float travel = nearby[i].id ? std::min(reach, speed * 3.f) : reach;
            float hit = nearby[i].entry(dx * travel, dz * travel, travel / speed);
            if (hit < distance) {
                distance = hit;
                traffic = nearby[i].id;
            }
        }
        return distance;
    }
};

using Blocked = int(__cdecl*)(int, int);

// Cached macro A* detour around large dense forests and lakes so vehicles pick the genuinely
// shorter side and cut diagonally across open ground instead of wall-hugging or entering bays.
namespace {

struct CachedRoute {
    uint32_t self = 0;
    int goalX = 0, goalZ = 0;
    int attemptTick = -100000;
    int losCheckTick = -100000;
    int legCheckTick = -100000;
    int lastSeenTick = -100000;
    float lastX = 0.f, lastZ = 0.f;
    size_t nextWp = 1;
    bool losBlocked = false;
    bool valid = false;
    std::vector<std::pair<float, float>> pts;
};

constexpr int kRouteCacheSize = 64;
CachedRoute g_routes[kRouteCacheSize];
int g_lastPlanTick = -100000;
int g_plansThisTick = 0;

// Fast inline terrain reader matching stock 0x43F3C0 bit-for-bit (water=7, dense forest=6/14),
// avoiding x86 indirect call + division overhead during A* and LOS checks while still supporting
// arbitrary synthetic Blocked callbacks in unit tests.
struct FastBlocked {
    Blocked fallback;
    const int* grid = nullptr;
    int orgX = 0, orgZ = 0;
    static constexpr int kTile = 750 * 256;
    static constexpr int kSpan = 64 * kTile;

    explicit FastBlocked(Blocked b) : fallback(b) {
        if (b == reinterpret_cast<Blocked>(0x43F3C0) && mem<int>(addr::g_WorldTileSize) == kTile) {
            grid = &mem<int>(addr::g_WorldTerrainGrid);
            orgX = mem<int>(addr::g_WorldOriginX);
            orgZ = mem<int>(addr::g_WorldOriginZ);
        }
    }

    bool elevation(float x,float z,float& out) const {
        if (!grid) return false;
        float u=(x*units-orgX)/kTile,v=(z*units-orgZ)/kTile;
        if (u<0 || v<0 || u>=64 || v>=64) return false;
        int ix=int(u), iz=int(v);
        u-=ix; v-=iz;
        const auto* h=&mem<int>(addr::g_WorldHeights)+(iz*65+ix);
        out=(h[0]*(1-std::max(u,v))+h[66]*std::min(u,v)+(u>v?h[1]:h[65])*std::abs(u-v))/units;
        return true;
    }

    inline int operator()(int wx, int wz) const {
        if (!grid) return fallback(wx, wz);
        int dx = wx - orgX, dz = wz - orgZ;
        if (dx < 0 || dx >= kSpan || dz < 0 || dz >= kSpan) return 0;
        int tx = dx / kTile, tz = dz / kTile;
        int rx = dx - tx * kTile, rz = dz - tz * kTile;
        int upper = (rx > rz) ? 1 : 0;
        int tt = grid[(tz * 64 + tx) * 2 + upper];
        return (tt == 6 || tt == 14 || tt == 7) ? 1 : 0;
    }
};

bool lineBlocked(float ax, float az, float bx, float bz, float stepM, float marginM,
                 const FastBlocked& blocked, float startOffsetM = 0.f) {
    float dx = bx - ax, dz = bz - az;
    float dist = std::sqrt(dx * dx + dz * dz);
    if (dist < 1.f) return false;
    float nx = -dz / dist, nz = dx / dist;
    int steps = std::max(2, int(dist / stepM));
    int kStart = 1;
    if (startOffsetM > 0.f) {
        kStart = std::max(1, int(std::ceil((startOffsetM / dist) * steps)));
    }
    for (int k = kStart; k < steps; ++k) {
        float f = float(k) / float(steps);
        float px = ax + dx * f, pz = az + dz * f;
        if (blocked(int(px * units), int(pz * units))) return true;
        if (marginM > 0.f) {
            if (blocked(int((px + nx * marginM) * units), int((pz + nz * marginM) * units)) ||
                blocked(int((px - nx * marginM) * units), int((pz - nz * marginM) * units))) {
                return true;
            }
        }
    }
    return false;
}

bool computeMacroRoute(float sx, float sz, float ex, float ez, const FastBlocked& blocked,
                       std::vector<std::pair<float, float>>& out) {
    out.clear();
    // Padded bounding box so A* can cleanly swing around multi-kilometer forests & lakes
    constexpr float kPad = 2400.f;
    float minX = std::min(sx, ex) - kPad;
    float maxX = std::max(sx, ex) + kPad;
    float minZ = std::min(sz, ez) - kPad;
    float maxZ = std::max(sz, ez) + kPad;
    if (mem<int>(addr::g_WorldTileSize) == 750 * 256) {
        float orgX = mem<int>(addr::g_WorldOriginX) / units;
        float orgZ = mem<int>(addr::g_WorldOriginZ) / units;
        minX = std::max(minX, orgX + 60.f);
        maxX = std::min(maxX, orgX + 48000.f - 60.f);
        minZ = std::max(minZ, orgZ + 60.f);
        maxZ = std::min(maxZ, orgZ + 48000.f - 60.f);
    }
    float spanX = maxX - minX, spanZ = maxZ - minZ;
    if (spanX < 100.f || spanZ < 100.f) return false;

    constexpr int kMaxDim = 48;
    constexpr int kMaxN = kMaxDim * kMaxDim;
    float cell = std::clamp(std::max(spanX, spanZ) / 42.f, 95.f, 200.f);
    int gw = std::clamp(int(std::ceil(spanX / cell)) + 1, 8, kMaxDim);
    int gh = std::clamp(int(std::ceil(spanZ / cell)) + 1, 8, kMaxDim);
    const int N = gw * gh;

    auto cellPos = [&](int cx, int cz) -> std::pair<float, float> {
        return {minX + cx * cell, minZ + cz * cell};
    };
    auto toCell = [&](float wx, float wz) -> std::pair<int, int> {
        return {std::clamp(int(std::lround((wx - minX) / cell)), 0, gw - 1),
                std::clamp(int(std::lround((wz - minZ) / cell)), 0, gh - 1)};
    };

    // Quick reject before sampling the grid if start and goal already land in the same cell
    auto [scx, scz] = toCell(sx, sz);
    auto [ecx, ecz] = toCell(ex, ez);
    if (scx == ecx && scz == ecz) return false;

    // Static reusable scratch buffers -> zero heap allocations during live gameplay!
    static uint8_t s_flag[kMaxN];
    static float s_gScore[kMaxN];
    static int s_parent[kMaxN];
    struct HeapItem { float f; int idx; };
    static HeapItem s_heap[kMaxN * 2];

    for (int cz = 0; cz < gh; ++cz) {
        int wz256 = int((minZ + cz * cell) * units);
        int row = cz * gw;
        for (int cx = 0; cx < gw; ++cx) {
            int wx256 = int((minX + cx * cell) * units);
            s_flag[row + cx] = blocked(wx256, wz256) ? 2 : 0;
        }
    }
    // Single O(N) integer pass to mark 1-cell buffer margin around blocked forest/water cells
    for (int cz = 0; cz < gh; ++cz) {
        int row = cz * gw;
        for (int cx = 0; cx < gw; ++cx) {
            if (s_flag[row + cx] != 0) continue;
            if ((cx > 0 && s_flag[row + cx - 1] == 2) ||
                (cx + 1 < gw && s_flag[row + cx + 1] == 2) ||
                (cz > 0 && s_flag[row - gw + cx] == 2) ||
                (cz + 1 < gh && s_flag[row + gw + cx] == 2)) {
                s_flag[row + cx] = 1;
            }
        }
    }

    // If start or goal cell snapped onto a blocked corner, pick the nearest clear neighbor
    auto snapOpen = [&](int& cx, int& cz) -> bool {
        if (s_flag[cz * gw + cx] != 2) return true;
        int bestX = -1, bestZ = -1, bestD2 = 999;
        for (int dz = -3; dz <= 3; ++dz) {
            for (int dx = -3; dx <= 3; ++dx) {
                int nx = cx + dx, nz = cz + dz;
                if (nx < 0 || nx >= gw || nz < 0 || nz >= gh) continue;
                if (s_flag[nz * gw + nx] == 2) continue;
                int d2 = dx * dx + dz * dz;
                if (d2 < bestD2) { bestD2 = d2; bestX = nx; bestZ = nz; }
            }
        }
        if (bestX < 0) return false;
        cx = bestX; cz = bestZ;
        return true;
    };
    if (!snapOpen(scx, scz) || !snapOpen(ecx, ecz)) return false;
    int sIdx = scz * gw + scx;
    int eIdx = ecz * gw + ecx;
    if (sIdx == eIdx) return false;

    for (int i = 0; i < N; ++i) {
        s_gScore[i] = 1e30f;
        s_parent[i] = -1;
    }

    int heapSz = 0;
    auto heapPush = [&](float f, int idx) {
        if (heapSz >= kMaxN * 2) return;
        int p = heapSz++;
        while (p > 0) {
            int par = (p - 1) >> 1;
            if (s_heap[par].f <= f) break;
            s_heap[p] = s_heap[par];
            p = par;
        }
        s_heap[p] = {f, idx};
    };
    auto heapPop = [&]() -> HeapItem {
        HeapItem top = s_heap[0];
        HeapItem last = s_heap[--heapSz];
        int p = 0;
        while (true) {
            int l = (p << 1) + 1;
            if (l >= heapSz) break;
            int r = l + 1;
            int sm = (r < heapSz && s_heap[r].f < s_heap[l].f) ? r : l;
            if (last.f <= s_heap[sm].f) break;
            s_heap[p] = s_heap[sm];
            p = sm;
        }
        if (heapSz > 0) s_heap[p] = last;
        return top;
    };

    auto octileH = [&](int x0, int z0) -> float {
        float dx = float(std::abs(ecx - x0));
        float dz = float(std::abs(ecz - z0));
        float mn = dx < dz ? dx : dz;
        float mx = dx > dz ? dx : dz;
        return (mx + 0.4142135f * mn) * cell;
    };

    s_gScore[sIdx] = 0.f;
    heapPush(octileH(scx, scz), sIdx);

    static constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    static constexpr int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    static constexpr float kStep[8] = {1.f, 1.f, 1.f, 1.f, 1.4142135f, 1.4142135f, 1.4142135f, 1.4142135f};

    bool found = false;
    while (heapSz > 0) {
        HeapItem cur = heapPop();
        int u = cur.idx;
        if (u == eIdx) { found = true; break; }
        int ux = u % gw, uz = u / gw;
        if (cur.f > s_gScore[u] + octileH(ux, uz) * 1.15f + 1.f) continue;

        for (int d = 0; d < 8; ++d) {
            int vx = ux + kDx[d], vz = uz + kDz[d];
            if (vx < 0 || vx >= gw || vz < 0 || vz >= gh) continue;
            int v = vz * gw + vx;
            if (s_flag[v] == 2) continue;
            if (d >= 4 && (s_flag[uz * gw + vx] == 2 || s_flag[vz * gw + ux] == 2)) continue;
            float edge = kStep[d] * cell + (s_flag[v] == 1 ? 95.f : 0.f);
            float ng = s_gScore[u] + edge;
            if (ng < s_gScore[v]) {
                s_gScore[v] = ng;
                s_parent[v] = u;
                heapPush(ng + octileH(vx, vz), v);
            }
        }
    }
    if (!found) return false;

    static std::pair<float, float> s_raw[kMaxN];
    int rawCount = 0;
    for (int cur = eIdx; cur != -1 && rawCount < kMaxN; cur = s_parent[cur]) {
        s_raw[rawCount++] = cellPos(cur % gw, cur / gw);
        if (cur == sIdx) break;
    }
    if (rawCount < 2) return false;
    std::reverse(s_raw, s_raw + rawCount);
    s_raw[0] = {sx, sz};
    if (!blocked(int(ex * units), int(ez * units))) s_raw[rawCount - 1] = {ex, ez};

    // Greedy line-of-sight string-pulling so tanks cut diagonally across open ground cleanly
    out.push_back(s_raw[0]);
    int i = 0;
    while (i + 1 < rawCount) {
        int best = i + 1;
        int limit = std::min(rawCount - 1, i + 20);
        for (int j = limit; j > i + 1; --j) {
            if (!lineBlocked(s_raw[i].first, s_raw[i].second, s_raw[j].first, s_raw[j].second,
                             42.f, 28.f, blocked)) {
                best = j;
                break;
            }
        }
        out.push_back(s_raw[best]);
        i = best;
    }
    return out.size() >= 2;
}

bool getMacroWaypoint(uint32_t self, float x, float z, int rawGoalX, int rawGoalZ,
                      const FastBlocked& blocked, float& targetX, float& targetZ) {
    float ex = rawGoalX / units, ez = rawGoalZ / units;
    float dist = std::hypot(ex - x, ez - z);
    if (dist < 90.f) return false;

    int ticks = mem<int>(addr::g_GameTicks);
    if (ticks < g_lastPlanTick || ticks != g_lastPlanTick) {
        g_lastPlanTick = ticks;
        g_plansThisTick = 0;
    }

    CachedRoute* slot = nullptr;
    CachedRoute* oldest = &g_routes[0];
    for (auto& r : g_routes) {
        if (r.self == self) { slot = &r; break; }
        if (!r.valid || r.lastSeenTick < oldest->lastSeenTick) oldest = &r;
    }
    if (!slot) {
        slot = oldest;
        slot->self = self;
        slot->valid = false;
        slot->losBlocked = false;
        slot->attemptTick = -100000;
        slot->losCheckTick = -100000;
        slot->legCheckTick = -100000;
        slot->lastSeenTick = -100000;
    }

    // Reset slot cleanly if mission/test clock rewound
    if (ticks < slot->lastSeenTick) {
        slot->valid = false;
        slot->losBlocked = false;
        slot->attemptTick = -100000;
        slot->losCheckTick = -100000;
        slot->legCheckTick = -100000;
    }

    const bool goalChanged =
        std::abs(slot->goalX - rawGoalX) > 20 * 256 ||
        std::abs(slot->goalZ - rawGoalZ) > 20 * 256;

    // Hysteresis: activate detour if direct LOS hits forest/water within 14m; release only once
    // direct LOS is cleanly open with 28m clearance. Throttled to every ~0.12s per vehicle!
    if (goalChanged || (ticks - slot->losCheckTick) >= 12) {
        bool alreadyActive = slot->valid && !goalChanged;
        float clearMargin = alreadyActive ? 28.f : 14.f;
        slot->losBlocked = lineBlocked(x, z, ex, ez, 45.f, clearMargin, blocked);
        slot->losCheckTick = ticks;
        if (!slot->losBlocked) {
            slot->valid = false;
            slot->goalX = rawGoalX;
            slot->goalZ = rawGoalZ;
            slot->lastSeenTick = ticks;
            return false;
        }
    } else if (!slot->losBlocked) {
        slot->lastSeenTick = ticks;
        return false;
    }

    // Determine whether we need a new A* route, with strict per-vehicle cooldowns so failed
    // or forest-edge goals NEVER thrash A* every frame!
    bool needRecompute = false;
    if (goalChanged) {
        needRecompute = true;
    } else if (!slot->valid || slot->pts.size() < 2) {
        if ((ticks - slot->attemptTick) >= 300) needRecompute = true; // 3.0s retry cooldown on failed plan
    } else {
        if ((ticks - slot->attemptTick) > 2000 || std::hypot(x - slot->lastX, z - slot->lastZ) > 350.f) {
            needRecompute = true;
        } else if (slot->nextWp < slot->pts.size() && (ticks - slot->legCheckTick) >= 25) {
            slot->legCheckTick = ticks;
            auto [wx, wz] = slot->pts[slot->nextWp];
            // Check center-line starting 18m ahead so skirting a forest edge never triggers thrashing
            if ((ticks - slot->attemptTick) >= 120 &&
                lineBlocked(x, z, wx, wz, 42.f, 0.f, blocked, 18.f)) {
                needRecompute = true;
            }
        }
    }

    // Global per-tick A* cap (1 vehicle per tick) eliminates multi-platoon order stutter completely!
    if (needRecompute && g_plansThisTick < 1) {
        ++g_plansThisTick;
        slot->goalX = rawGoalX;
        slot->goalZ = rawGoalZ;
        slot->attemptTick = ticks;
        slot->legCheckTick = ticks;
        slot->nextWp = 1;
        slot->valid = computeMacroRoute(x, z, ex, ez, blocked, slot->pts);
    }
    slot->lastSeenTick = ticks;
    slot->lastX = x;
    slot->lastZ = z;
    if (!slot->valid || slot->pts.size() < 2) return false;

    // Advance waypoint smoothly when within 85m OR when direct LOS opens to a later waypoint
    while (slot->nextWp + 1 < slot->pts.size()) {
        auto [wx, wz] = slot->pts[slot->nextWp];
        if (std::hypot(wx - x, wz - z) < 85.f) {
            ++slot->nextWp;
            continue;
        }
        if (slot->losCheckTick == ticks) {
            auto [nx, nz] = slot->pts[slot->nextWp + 1];
            if (!lineBlocked(x, z, nx, nz, 42.f, 28.f, blocked)) {
                ++slot->nextWp;
                continue;
            }
        }
        break;
    }
    targetX = slot->pts[slot->nextWp].first;
    targetZ = slot->pts[slot->nextWp].second;
    return true;
}

} // namespace

int steer(uint32_t self, int stock, int* yield, Blocked blockedFn) {
    if (mem<int>(self + 0x38) != 1) return stock;
    float speed = mem<int>(self + 0x70) / units;
    float x = mem<int>(self + 0x40) / units, z = mem<int>(self + 0x48) / units;
    int rawGoalX = mem<int>(self + 0x8C), rawGoalZ = mem<int>(self + 0x94);
    float gx = rawGoalX / units - x, gz = rawGoalZ / units - z;
    float goal = std::sqrt(gx * gx + gz * gz);
    if (goal < 6.f) return stock;

    FastBlocked blocked(blockedFn);

    // Effective lookahead stays >= 18m even when stalled nose-first against a concave forest/lake wall
    float effSpeed = std::max(speed, 2.5f);
    auto crewSkill=crew::skills(mem<unsigned>(self));
    float proficiency=crewSkill ? std::max(0,crewSkill->driver)/3.f : 0.f;
    float reach = std::min(goal, std::clamp(10.f + effSpeed * (3.f+proficiency), 18.f, 60.f+10.f*proficiency));
    float heading = mem<uint32_t>(self + 0x4C) * radians;
    float fwdX = -std::sin(heading), fwdZ = -std::cos(heading);

    // If the tank somehow ended up slightly inside dense forest / water, steer straight toward the nearest open exit.
    if (blocked(int(x * units), int(z * units))) {
        auto data = mem<uint32_t>(self + 0x288);
        int previous = data && mem<int>(data + 0x14C) > mem<int>(addr::g_GameTicks) ? mem<int>(data + 0x144) : 0;
        float bestExit = -1e9f;
        bool foundExit = false;
        int exitTurn = 0;
        constexpr int escapeAngles[] = {0, -15, 15, -30, 30, -45, 45, -65, 65, -85, 85, -110, 110, -135, 135, -160, 160, 180};
        for (int degrees : escapeAngles) {
            float a = heading + degrees * .01745329252f;
            float dx = -std::sin(a), dz = -std::cos(a);
            float exitDist = -1.f;
            for (float d = 4.f; d <= 64.f; d += 4.f) {
                if (!blocked(int((x + dx * d) * units), int((z + dz * d) * units)) &&
                    !blocked(int((x + dx * (d + 8.f)) * units), int((z + dz * (d + 8.f)) * units))) {
                    exitDist = d;
                    break;
                }
            }
            if (exitDist < 0.f) continue;
            foundExit = true;
            float goalDot = (dx * gx + dz * gz) / goal;
            float score = -exitDist * 0.15f + goalDot * 1.1f - std::abs(degrees) * 0.002f;
            if (previous && degrees != 0 && degrees != 180 && ((previous < 0) == (degrees < 0))) score += 0.65f;
            if (score > bestExit + .0001f) {
                bestExit = score;
                exitTurn = (degrees == 180) ? 0x7FFFFF80 : int(degrees * (4294967296. / 360.));
            }
        }
        return foundExit ? exitTurn : stock;
    }

    // Macro A* detour: if a large dense forest or lake blocks the straight line to the waypoint,
    // steer toward the string-pulled A* carrot around it so tanks cut diagonally instead of wall-hugging!
    float navX = rawGoalX / units, navZ = rawGoalZ / units;
    const bool macroDetour = getMacroWaypoint(self, x, z, rawGoalX, rawGoalZ, blocked, navX, navZ);
    float steerGx = navX - x, steerGz = navZ - z;
    float steerGoal = std::sqrt(steerGx * steerGx + steerGz * steerGz);
    if (steerGoal < 4.f) {
        steerGx = gx; steerGz = gz; steerGoal = goal;
    }

    // Measure terrain clearance (dense forests 6/14 & water 7) along a ray, checking hull shoulder width
    auto terrainClear = [&](float dx, float dz, float maxDist) -> float {
        float sx = -dz, sz = dx; // perpendicular hull shoulder
        for (float d = 4.f; d <= maxDist + 0.01f; d += 4.f) {
            float step = std::min(d, maxDist);
            float px = x + dx * step, pz = z + dz * step;
            if (blocked(int(px * units), int(pz * units))) return std::max(0.f, (step - 4.f) / maxDist);
            if (step <= 16.f) {
                float shoulder = (step < 7.f) ? 1.6f : 3.2f;
                if (blocked(int((px + sx * shoulder) * units), int((pz + sz * shoulder) * units)) ||
                    blocked(int((px - sx * shoulder) * units), int((pz - sz * shoulder) * units))) {
                    return std::max(0.f, (step - 4.f) / maxDist);
                }
            }
        }
        return 1.f;
    };

    Corridor path;
    bool hasObs = path.collect(self, x, z, reach);
    int traffic = 0;
    float obsStraight = hasObs ? path.clearance(fwdX, fwdZ, reach, effSpeed, traffic) : 1.f;
    float terrStraight = terrainClear(fwdX, fwdZ, reach);
    float straight = std::min(obsStraight, terrStraight);

    // When following a macro A* detour and the carrot heading itself is locally clear of buildings/traffic/walls,
    // steer smoothly straight onto the A* carrot (always returning non-zero so stock doesn't pull back into the forest!)
    if (macroDetour) {
        float cdx = steerGx / steerGoal, cdz = steerGz / steerGoal;
        int carrotTraffic = 0;
        float cObs  = hasObs ? path.clearance(cdx, cdz, reach, effSpeed, carrotTraffic) : 1.f;
        float cTerr = terrainClear(cdx, cdz, std::min(reach, steerGoal));
        if (cObs >= 1.f && cTerr >= 1.f) {
            float desiredAng = std::atan2(-cdx, -cdz);
            float err = std::remainder(desiredAng - heading, 6.28318530718f);
            float maxRad = 179.f * .01745329252f;
            int turn = int(std::clamp(err, -maxRad, maxRad) / radians);
            if (turn == 0) turn = 1;       // keep ebx != 0 so M1TP2 tracks the carrot instead of raw blocked waypoint
            if (turn == -5) turn = -6;     // avoid M1TP2's 0x41BFC2 magic -5 (1/8 crawl speed) sentinel!
            return turn;
        }
    }

    // Only ease off on the final straight approach to an assigned position.
    // Do not redirect the tank, change its orders or override a collision.
    if (crewSkill && crewSkill->driver>=2 && goal<=27 && speed>0 && !stock && !macroDetour &&
        straight>=1 && blocked.grid && (gx*fwdX+gz*fwdZ)>.95f*goal) {
        auto id=mem<unsigned>(self+0x88);
        auto target=id && id!=UINT32_MAX ? reinterpret_cast<unsigned(__cdecl*)(unsigned)>(addr::FindObjectById)(id) : 0;
        if (target && mem<int>(target+0x38)==1) {
            float dx=mem<int>(target+0x40)/units-x, dz=mem<int>(target+0x48)/units-z;
            float range=std::hypot(dx,dz),base;
            if (range>120 && (dx*fwdX+dz*fwdZ)>.85f*range && blocked.elevation(x,z,base)) {
                float high=0,slope=(mem<int>(target+0x44)/units-base)/range;
                for (float d=8;d<=64;d+=8) {
                    float height;
                    if (!blocked.elevation(x+dx*d/range,z+dz*d/range,height)) break;
                    high=std::max(high,height-base-d*slope);
                }
                if (crewSkill->useCrest(goal,high)) return -5; // 0x41bfc2 crawl
            }
        }
    }
    // If completely clear ahead and moving (or stock driver isn't flagging an obstacle), keep stock behavior
    if (!macroDetour && straight >= 1.f && (speed >= 0.5f || stock == 0)) return stock;
    // If stopped on completely open ground with no terrain/obstacle blockage near goal direction, leave stock alone
    if (!macroDetour && speed < 0.5f && terrStraight >= 1.f && obsStraight >= 1.f) {
        float gTerr = terrainClear(gx / goal, gz / goal, std::min(goal, 24.f));
        if (gTerr >= 1.f) return stock;
    }

    // Reuse the game's avoidance memory to prevent left/right oscillation in concave corners.
    auto data = mem<uint32_t>(self + 0x288);
    int previous = data && mem<int>(data + 0x14C) > mem<int>(addr::g_GameTicks) ? mem<int>(data + 0x144) : 0;
    const bool trapped = (terrStraight < 0.45f || speed < 0.5f || macroDetour);

    float best = -100.f;
    int turn = 0;
    int bestTraffic = 0;
    // Full 360-degree scan: gentle detours up to +-85 deg, plus deep concave-corner escapes (+-110..180 deg)
    constexpr int angles[] = {-15, 15, -30, 30, -45, 45, -65, 65, -85, 85, -110, 110, -135, 135, -160, 160, 180};
    for (int degrees : angles) {
        if (!trapped && std::abs(degrees) > 90) continue;
        float a = heading + degrees * .01745329252f;
        float dx = -std::sin(a), dz = -std::cos(a);
        int other = 0;
        float cObs  = hasObs ? path.clearance(dx, dz, reach, effSpeed, other) : 1.f;
        float cTerr = terrainClear(dx, dz, reach);
        float clear = std::min(cObs, cTerr);
        if (clear < 1.f && clear <= straight + .05f) continue;

        // When escaping a concave forest/lake pocket, reward directions that stay open at 45m & 90m
        float openBonus = 0.f;
        if (trapped && cTerr >= 1.f) {
            if (!blocked(int((x + dx * 45.f) * units), int((z + dz * 45.f) * units))) openBonus += 0.6f;
            if (!blocked(int((x + dx * 90.f) * units), int((z + dz * 90.f) * units))) openBonus += 0.6f;
        }
        float goalDot = (dx * steerGx + dz * steerGz) / steerGoal;
        float turnPen = std::abs(degrees) * (trapped ? .0035f : .006f);
        float score = clear * 5.5f + openBonus + goalDot * (1.35f+.45f*proficiency) - turnPen;
        if (previous && degrees != 180 && ((previous < 0) == (degrees < 0))) score += trapped ? .65f : .25f;
        if (score <= best + .0001f) continue;
        best = score;
        bestTraffic = other;
        turn = (degrees == 180) ? 0x7FFFFF80 : int(degrees * (4294967296. / 360.));
    }
    if (!turn) return stock;
    if (traffic > 0 || bestTraffic > 0) *yield = traffic > 0 ? traffic : bestTraffic;
    return turn;
}

// 0x41c511 uses the acceleration divisor to brake from reverse.
// At 100 Hz integer division can yield zero every frame, leaving a
// manually halted tank rolling backwards forever. Apply the forward
// brake rate to this stalled step. Native physics settles the last 0.89 m/s.
int reverseBrake(int speed,int dt,int acceleration) {
    if (speed>=-227 || dt<=0 || acceleration<2 || -int64_t(speed)*dt>=acceleration/2) return speed;
    return std::min(0,speed+std::max(1,1140*std::min(dt,20)/300));
}
// SA-3, P15 and ZPU-23 have zero top speed and a zero acceleration divisor.
// 0x41c51e divides by half of it, the native MulDiv saturates to INT_MAX and
// the emplacement leaves the map on the first tick. Give it a brake, keep its
// spawn heading and skip the route logic. Towed sites never drive.
bool holdEmplacement(uint32_t self) {
    unsigned unit = mem<unsigned>(self + 0x74);
    if (mem<int>(self + 0x38) != 1 || unit >= unsigned(addr::kUnitTypeCount) ||
        mem<int>(0x479A50 + unit * 128) != 0) return false;
    auto td = mem<uint32_t>(self + 0x288);
    if (!td) return false;
    auto& divisor = mem<int>(td + 0xa4);
    if (divisor < 2) divisor = 1000;
    mem<int>(self + 0x70) = 0;
    mem<int>(self + 0x98) = mem<int>(self + 0x4c);
    return true;
}
// 0x41c009 cuts the demanded speed to an eighth while yielding. On a slope that
// falls under the 0x41c55c stall floor, so a tank beside a wreck never moves off
// again. Keep the turn around it, but do not wait for something that cannot move.
bool waitFor(uint32_t self, uint32_t id) {
    const int count = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < count; ++i) {
        auto other = mem<uint32_t>(addr::g_ObjectSlots + i * 4);
        if (!other || mem<uint32_t>(other) != id) continue;
        if (mem<int>(other + 0x38) != 1) return true;
        auto td = mem<uint32_t>(other + 0x288);
        if (!td) return true;
        if (!mem<uint8_t>(td + 0x30) || mem<int>(td + 0x24) == -1 || (mem<int>(td + 0xb4) & 3)) return false;
        // The player decides when to pull around a parked vehicle.
        const bool manual = mem<uint32_t>(self) == mem<uint32_t>(addr::g_PlayerVehicleId) &&
                            mem<int>(self + 0x294) == 0x22;
        return !manual || std::abs(mem<int>(other + 0x70)) >= 228;
    }
    return true;
}
// Every PC moves every vehicle between updates from its owner, so AI crews must steer the same
// way everywhere. Another player's tank follows that player's own controls.
bool remotePlayer(uint32_t self) {
    const uint32_t owner = mem<uint32_t>(self) >> 24;
    if (!NetLanSessionActive() || owner == (mem<uint32_t>(addr::g_LocalMachineId) & 0xFF)) return false;
    const auto td = mem<uint32_t>(self + 0x288);
    return td && mem<uint32_t>(td + 0xe8) == owner;
}
// Stock turns every halted unit to +98, which is 0 (north) until an order changes it. A squad that has
// taken its positions then stands with its back to an enemy in the south. A halted soldier faces his
// target, or the way his platoon faced when it came into the battle.
void faceFront(uint32_t self) {
    static std::unordered_map<uint32_t, uint32_t> front;
    static uint32_t last = 0;
    const uint32_t now = mem<uint32_t>(addr::g_GameTicks);
    if (now < last) front.clear(); // another battle
    last = now;
    const uint32_t deployed = front.try_emplace(mem<uint32_t>(self), mem<uint32_t>(self + 0x4c)).first->second;
    if (mem<int>(self + 0x70)) return;
    const uint32_t id = mem<uint32_t>(self + 0x88);
    const uint32_t target = id && id != ~0u ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id) : 0;
    mem<uint32_t>(self + 0x98) = !target ? deployed : uint32_t(int64_t(
        std::atan2(double(mem<int>(self + 0x40)) - mem<int>(target + 0x40), double(mem<int>(self + 0x48)) - mem<int>(target + 0x48)) *
        (4294967296. / 6.28318530718)));
}
// The game adds speed * dt / 100 to the position in whole units of 4 mm and drops the rest. At 100 steps a second a tank
// that pulls away stood still up to 0.4 m/s and then went faster in jumps of 0.4 m/s, so the ground stuttered past.
extern "C" int __cdecl Impl_MoveStep(int speed, int dt, uint32_t self, int axis) {
    static struct { uint32_t id; int left[2]; } rest[1024]{};
    const uint32_t id = mem<uint32_t>(self);
    auto& r = rest[(id ^ (id >> 24) * 61) & 1023];
    if (r.id != id) r = {id, {0, 0}};
    return wholeStep(speed, dt, r.left[axis]);
}
// Both calls are divide(speed, dt, 100) with the vehicle in esi.
#define M1_MOVE_STEP(name, axis) \
    __attribute__((naked)) void name() { \
        asm volatile( \
            "movl 4(%esp),%eax\n\t" \
            "movl 8(%esp),%ecx\n\t" \
            "pushl $" axis "\n\t" \
            "pushl %esi\n\t" \
            "pushl %ecx\n\t" \
            "pushl %eax\n\t" \
            "call _Impl_MoveStep\n\t" \
            "addl $16,%esp\n\t" \
            "ret\n\t"); \
    }
M1_MOVE_STEP(moveStepX, "0")
M1_MOVE_STEP(moveStepZ, "1")
#undef M1_MOVE_STEP
bool manualPlayer(uint32_t self) {
    const uint32_t id = mem<uint32_t>(self);
    return id && id == mem<uint32_t>(addr::g_PlayerVehicleId) &&
           mem<int>(self + 0x294) == 0x22 && !evasion::autoDriving(id);
}
int __cdecl driver(uint32_t self, int* yield, int* contact) {
    if (holdEmplacement(self) || strongpoint::hold(self)) {
        *yield = *contact = 0;
        return 0;
    }
    if (mem<int>(self + 0x38) == 13) faceFront(self);
    const bool manual = installed && manualPlayer(self);
    if (manual) {
        auto td=mem<unsigned>(self+0x288);
        if (td && !(mem<int>(td+0x14)&127)) {
            auto& speed=mem<int>(self+0x70);
            speed=reverseBrake(speed,mem<int>(0x4810cc),mem<int>(td+0xa4));
        }
    }
    int stock = reinterpret_cast<decltype(&driver)>(0x41B320)(self, yield, contact);
    if (manual) {
        // Keep physical collision (*contact) intact, but never let AI steering or yielding fight manual controls.
        if (auto td = mem<unsigned>(self + 0x288))
            mem<int>(td + 0x144) = mem<int>(td + 0x148) = mem<int>(td + 0x14c) = 0;
        *yield = 0;
        return 0;
    }
    if (!installed || !g_cfg.betterDriving || remotePlayer(self)) return stock;
    // Keep vehicle-to-vehicle bump physics intact (*contact > 0), but allow escaping forest/wall pin (*contact <= 0)
    int turn = *contact > 0 ? stock : steer(self, stock, yield, reinterpret_cast<Blocked>(0x43F3C0));
    if (*yield > 0 && !waitFor(self, *yield)) *yield = 0;
    return turn;
}

// A tank with a broken track cannot move: 0x41c17a sets its speed to 0 and its ordered heading to the present one.
// The other track still drives, so the player can turn the hull on the spot with his usual orders. The other tank
// crews turn the front to whoever shoots at them, or else to their target.
struct { uint32_t id, tick; } pivot;
struct Turner { uint32_t tick = 0, look = 0; float x = 0, z = 0; bool foe = false, turning = false; };
std::unordered_map<uint32_t, Turner> turners;
bool faceFoe(uint32_t self, uint32_t heading, uint32_t now) {
    const uint32_t id = mem<uint32_t>(self);
    if (id == mem<uint32_t>(addr::g_PlayerVehicleId) || !turnsFront(mem<int>(self + 0x74)) || !damage::oneTrack(self) ||
        strongpoint::held(id)) return false;
    if (NetLanSessionActive() && id >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xFF)) return false; // its owner turns it
    auto& t = turners[id];
    if (now < t.tick || now - t.tick > 50) t = {}; // new to this, or another battle
    t.tick = now;
    if (!t.look || now - t.look >= 300) { // he does not swing between two of them
        t.look = now;
        const auto* alarm = threat::of(id);
        const uint32_t aim = mem<uint32_t>(self + 0x88);
        const uint32_t target = aim && aim != ~0u ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(aim) : 0;
        if (alarm && alarm->within(2000, int(now))) { t.foe = true; t.x = alarm->x; t.z = alarm->z; }
        else if (target && mem<int>(target + 0x38) == 1) { t.foe = true; t.x = mem<int>(target + 0x40) / units; t.z = mem<int>(target + 0x48) / units; }
        else t.foe = false;
    }
    if (!t.foe || mem<int>(self + 0x70)) return false;
    const double dx = mem<int>(self + 0x40) / units - t.x, dz = mem<int>(self + 0x48) / units - t.z;
    if (dx * dx + dz * dz < 25) return false;
    const uint32_t want = uint32_t(int64_t(std::atan2(dx, dz) * (4294967296. / 6.28318530718)));
    const bool was = t.turning;
    t.turning = keepsTurning(int32_t(want - heading), was);
    if (t.turning && !was) LogPrintf("[DRIVING] t=%u %08X turns its front to the enemy on one track, %.0f degrees\n", now, id,
                                     int32_t(want - heading) / 11930464.7);
    if (!t.turning) return false;
    mem<uint32_t>(self + 0x98) = want;
    return true;
}
extern "C" void __cdecl Impl_Immobile(uint32_t self, uint32_t heading) {
    const uint32_t id = mem<uint32_t>(self), now = mem<uint32_t>(addr::g_GameTicks), td = mem<uint32_t>(self + 0x288);
    if (damage::enabled() && mem<int>(self + 0x38) == 1 && td && mem<uint8_t>(td + 0x30) && (mem<uint32_t>(td + 0xb4) & 1))
        mem<int>(self + 0x70) = brokenTrackBrake(mem<int>(self + 0x70), mem<int>(0x4810cc));
    if (id == mem<uint32_t>(addr::g_PlayerVehicleId) && mem<int>(self + 0x294) == 0x22 && damage::oneTrack(self)) {
        const bool going = pivot.id == id && now - pivot.tick < 50; // an order from before the hit is over
        pivot = {id, now};
        if (going) return;
    }
    if (faceFoe(self, heading, now)) return;
    mem<uint32_t>(self + 0x98) = heading;
}
extern "C" int __cdecl Impl_HullTurn(int turn, int low, int high, uint32_t self) {
    turn = std::clamp(turn, low, high);
    const uint32_t now = mem<uint32_t>(addr::g_GameTicks);
    if (pivot.id != mem<uint32_t>(self) || pivot.tick != now) {
        const auto t = turners.empty() ? turners.end() : turners.find(mem<uint32_t>(self));
        if (t == turners.end() || t->second.tick != now || !t->second.turning) return turn;
    }
    turn = pivotStep(turn);
    if (std::abs(turn) > 0x100000 && now % 25 == 0) mem<int>(self + 0x14c) = 0; // the other PCs hear of it now
    return turn;
}
__attribute__((naked)) void immobile() { // for mov [esi+98],ecx
    asm volatile("pushal\n\tpushl %ecx\n\tpushl %esi\n\tcall _Impl_Immobile\n\taddl $8,%esp\n\tpopal\n\tret\n\t");
}
__attribute__((naked)) void hullTurn() { // clamp(turn, low, high) with the vehicle in esi
    asm volatile(
        "pushl %esi\n\t"
        "pushl 16(%esp)\n\t"
        "pushl 16(%esp)\n\t"
        "pushl 16(%esp)\n\t"
        "call _Impl_HullTurn\n\t"
        "addl $16,%esp\n\t"
        "ret\n\t");
}
bool turnsOnTrack(uint32_t id) {
    const auto self = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id);
    return self && pivot.id == id && damage::oneTrack(self) &&
           std::abs(int64_t(int32_t(mem<uint32_t>(self + 0x98) - mem<uint32_t>(self + 0x4c)))) > 0x100000;
}

// A battle drill on the map (message 0x36, slot 6) gives a vehicle a new place to go but keeps the speed of its last
// order. A tank that was halted, or that stood still when you drove it, still has Stop (3) there: it took the drill
// and never moved. Ordering it somewhere means it should go, at the speed a new waypoint gets.
using Message = void(__cdecl*)(uint32_t, int, int, int, int, int, int, int);
constexpr uint32_t kVehicleMessage = 0x42B880, kVehicleMessageSet = 0x42E605;
void __cdecl vehicleMessage(uint32_t self, int message, int kind, int slot, int a, int b, int c, int d) {
    reinterpret_cast<Message>(kVehicleMessage)(self, message, kind, slot, a, b, c, d);
    if (message == 0x36 && mem<int>(self + 0x38) == 1) strongpoint::sentTo(mem<uint32_t>(self));
    if (message != 0x36 || slot != 6 || mem<int>(self + 0x38) != 1 || mem<int>(self + 0x3d0) != 3) return;
    const auto td = mem<uint32_t>(self + 0x288);
    if (!td || (mem<uint32_t>(td + 0x30) & 0xc000) != (mem<uint32_t>(0x486E50) & 0xc000)) return;
    mem<int>(self + 0x3d0) = 5;
    LogPrintf("[DRIVING] %08X was halted, moves out on the battle drill\n", mem<uint32_t>(self));
}

// Issue #27: Pressing '/' (0x438895) prints "Smoke Generator ON/OFF" based on the player's td+0xB8
// and calls 0x419630(playerId, 0x2D, x, z), which only toggles ONE waypoint slot (slot 6 when manual
// or without waypoints, else slot 0). Wingmen following waypoints read slots 0..5 while a manual
// player reads slot 6, so only one tank toggled. Sync td+0xB8 and all slots 0..6 across the platoon.
void __cdecl smokeGenOrder(uint32_t playerId, int order, int x, int z) {
    const auto find = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById);
    const auto stock = reinterpret_cast<void(__cdecl*)(uint32_t, int, int, int)>(0x419630);
    const uint32_t player = playerId ? find(playerId) : 0u;
    const uint32_t pTd = (player >= 0x10000 && player < 0x80000000u) ? mem<uint32_t>(player + 0x288) : 0u;
    const bool turnOn = pTd && mem<int>(pTd + 0xB8) == 0;
    stock(playerId, order, x, z);
    if (!pTd || order != 0x2D) return;
    int synced = 0;
    uint32_t curId = playerId;
    for (int i = 0; i < 8 && curId; ++i) {
        const uint32_t obj = find(curId);
        if (obj < 0x10000 || obj >= 0x80000000u) break;
        const uint32_t td = mem<uint32_t>(obj + 0x288);
        if (td < 0x10000 || td >= 0x80000000u) break;
        if (mem<uint8_t>(td + 0x30)) {
            mem<int>(td + 0xB8) = turnOn ? 1 : 0;
            for (int s = 0; s < 7; ++s) mem<int>(obj + 0x2C0 + s * 0x2C) = turnOn ? 0x18 : 0x17;
            mem<int>(td + 0x10) = mem<int>(addr::g_GameTicks) - 1;
            ++synced;
        }
        curId = mem<uint32_t>(td + 0x8C);
        if (curId == playerId) break;
    }
    LogPrintf("[SMOKE-GEN] Platoon smoke generators %s (%d tank(s))\n", turnOn ? "ON" : "OFF", synced);
}
} // namespace driving

void VehicleDrivingInstallHooks() {
    const uint32_t handler = reinterpret_cast<uint32_t>(&driving::vehicleMessage);
    const bool drills = mem<uint32_t>(driving::kVehicleMessageSet) == driving::kVehicleMessage &&
                        WriteBytes(driving::kVehicleMessageSet, &handler, sizeof handler);
    LogPrintf("[DRIVING] Battle drills for halted vehicles %s\n", drills ? "OK" : "SKIP");
    int ok = InstallCallVerified(0x41BEAC, 0x41B320, reinterpret_cast<void*>(&driving::driver));
    for (uint32_t site : {0x41B3CC, 0x41B7A2, 0x41B8C3, 0x41B9CD})
        ok += InstallCallVerified(site, 0x43FDF0, reinterpret_cast<void*>(&driving::probe));
    driving::installed = ok == 5;
    const bool smooth = InstallCallVerified(0x41C636, 0x45B58B, reinterpret_cast<void*>(&driving::moveStepX)) &&
                        InstallCallVerified(0x41C653, 0x45B58B, reinterpret_cast<void*>(&driving::moveStepZ));
    constexpr uint8_t stop[] = {0x89, 0x8E, 0x98, 0, 0, 0};
    bool pivots = !std::memcmp(reinterpret_cast<const void*>(0x41C187), stop, sizeof stop) &&
                  InstallCallVerified(0x41C5D5, 0x41E660, reinterpret_cast<void*>(&driving::hullTurn));
    if (pivots) {
        uint8_t call[] = {0xE8, 0, 0, 0, 0, 0x90};
        const int32_t rel = int32_t(reinterpret_cast<uint32_t>(&driving::immobile) - (0x41C187 + 5));
        std::memcpy(call + 1, &rel, 4);
        pivots = WriteBytes(0x41C187, call, sizeof call);
    }
    LogPrintf("[DRIVING] Turning on one track %s\n", pivots ? "OK" : "FAILED");
    LogPrintf("[DRIVING] Smooth movement steps %s\n", smooth ? "OK" : "FAILED");
    const bool smokeGen = InstallCallVerified(0x4388C0, 0x419630, reinterpret_cast<void*>(&driving::smokeGenOrder));
    LogPrintf("[DRIVING] Platoon smoke generator sync %s\n", smokeGen ? "OK" : "SKIP");
    LogPrintf("[DRIVING] %d/5 movement hooks, %s\n", ok, driving::installed ? "OK" : "stock fallback");
}
} // namespace m1

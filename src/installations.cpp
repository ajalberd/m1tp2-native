// Places refinery and airfield structures in the battle and makes them solid.
#include "common.h"
#include "installations.h"

namespace m1::installations {
namespace {
// Two building types the stock maps never use. Their table rows are filled in for each box.
constexpr uint32_t table = 0x46CCB0, rowSize = 60; // explosion, model, width, height, depth, value, strength, wreck...
constexpr int roomInPool = 2750;
bool loading = false;

int ground(int x, int z) { return reinterpret_cast<int(__cdecl*)(int, int)>(0x43F080)(x, z); }

// The terrain triangle a point is on. The pool keeps one list of boxes for each.
int triangle(int x, int z) {
    const int size = mem<int>(addr::g_WorldTileSize);
    x -= mem<int>(addr::g_WorldOriginX);
    z -= mem<int>(addr::g_WorldOriginZ);
    if (size <= 0 || x < 0 || z < 0 || x / size > 63 || z / size > 63) return -1;
    return (z / size * 64 + x / size) * 2 + (x % size > z % size);
}

// The stock function refuses a box that overlaps another, stands on some kinds of ground or crosses the seam between
// two triangles. An oil tank is two crossed boxes, so half of it let everything through. Add the box to the list of
// every triangle it touches instead.
void solid(std::vector<uint32_t>& out, int id, float x, float z, float w, float d, float h) {
    const int before = mem<int>(addr::g_BuildingCount);
    if (before >= roomInPool) return;
    int* row = &mem<int>(table + rowSize * id);
    constexpr int margin = 0x492; // the game widens every building by this much
    row[2] = int(w * 256) - margin; row[3] = int(h * 256); row[4] = int(d * 256) - margin;
    const int cx = int(x * 256), cz = int(z * 256);
    reinterpret_cast<int(__cdecl*)(int, int, int, int)>(0x441E10)(id, cx, cz, 0);
    if (mem<int>(addr::g_BuildingCount) > before) { out.push_back(uint32_t(before)); return; }
    int* box = &mem<int>(0x4C94B8); // as the call above has filled it in: corners from the middle at +8, +10h, +14h and +1Ch
    const int left = box[2], near_ = box[4], right = box[5], far_ = box[7];
    int done[8], n = 0;
    for (int i = 0; i <= 4; ++i) for (int k = 0; k <= 4; ++k) {
        const int px = cx + left + (right - left) * i / 4, pz = cz + near_ + (far_ - near_) * k / 4, t = triangle(px, pz);
        if (t < 0 || n == 8 || std::find(done, done + n, t) != done + n) continue;
        done[n++] = t;
        box[2] = left + cx - px; box[5] = right + cx - px; // the same box, seen from a point on that triangle
        box[4] = near_ + cz - pz; box[7] = far_ + cz - pz;
        const int at = mem<int>(addr::g_BuildingCount);
        reinterpret_cast<int(__cdecl*)(int, int, int, int*)>(0x4418B0)(px, pz, 0, box);
        if (mem<int>(addr::g_BuildingCount) > at) out.push_back(uint32_t(at));
    }
}
} // namespace

void beginWorld() { if (!loading) { active.clear(); loading = true; } }
void endWorld() { beginWorld(); loading = false; }

const Site* place(Kind kind, float x, float z, int turn) {
    auto terrain = reinterpret_cast<int(__cdecl*)(int, int)>(0x4417E0u);
    for (const auto& s : active) if (std::hypot(s.x - x, s.z - z) < 150) return nullptr;
    Site site{kind, x, z};
    if (turn >= 0) site.turn = turn & 3;
    else {
        // Lay it out along the flattest direction, off water and woods.
        const float half = kind == Kind::Airfield ? 600.f : 115.f, side = kind == Kind::Airfield ? 260.f : 90.f;
        float best = 1e9f;
        const unsigned first = (unsigned(int(x)) * 2654435761u ^ unsigned(int(z)) * 2246822519u) >> 29;
        for (unsigned k = 0; k < 4; ++k) {
            Site probe{kind, x, z, int((first + k) & 3)};
            float low = 1e9f, high = -1e9f, cost = 0;
            for (int i = -4; i <= 4; ++i) for (float v : {kind == Kind::Airfield ? 0.f : -side, side * .5f, side}) {
                const auto p = probe.world(half * i / 4, v);
                const int px = int(p.x * 256), pz = int(p.z * 256), t = terrain(px, pz);
                const float y = ground(px, pz) / 256.f;
                low = std::min(low, y); high = std::max(high, y);
                if (t == 6 || t == 7 || t == 14) cost += 40;
            }
            cost += high - low;
            if (cost < best) { best = cost; site.turn = probe.turn; }
        }
    }
    layout(site);
    // An invisible model: these boxes are drawn from our own meshes.
    for (int id : {solidId, hardId}) {
        int* row = &mem<int>(table + rowSize * id);
        row[0] = 12; row[1] = -1; row[6] = id == hardId ? 700 : 50;
    }
    int boxes = 0;
    for (auto& p : site.pieces) {
        const float c = std::cos(p.yaw), s = std::sin(p.yaw);
        const bool across = site.turn & 1;
        for (const auto& b : solids(p)) {
            const auto at = site.world(p.u + b.u * c - b.v * s, p.v + b.u * s + b.v * c);
            solid(p.boxes, hard(p.shape) ? hardId : solidId, at.x, at.z, across ? b.d : b.w, across ? b.w : b.d, b.h);
        }
        boxes += int(p.boxes.size());
    }
    active.push_back(std::move(site));
    LogPrintf("[WORLD] Built %s at (%d,%d)m: %u structures, %d solid boxes, turn %d\n",
              kind == Kind::Airfield ? "airfield" : kind == Kind::Refinery ? "refinery" : "oil station",
              int(x), int(z), unsigned(active.back().pieces.size()), boxes, active.back().turn);
    return &active.back();
}
} // namespace m1::installations

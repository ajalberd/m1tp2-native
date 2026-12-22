#pragma once
#include "common.h"
#include "foliage_mesh.h"
#include <algorithm>

namespace m1::gunfire {
using plants::Vec;

// Weapon rows at 0x46AE38, not unit IDs. A BMP-3, for instance, alternates
// between its 30 mm, 100 mm, coax and missiles. Only the 30 mm belongs here.
// Effect kind 19 alone would also pick up grenades and mortars.
constexpr int calibre(int ammo) {
    switch (ammo) {
    case 32: case 33: case 34: case 35: return 20;
    case 46: case 47: case 57: return 23;
    case 28: case 29: case 60: return 25;
    case 30: case 31: case 44: case 45: case 55: case 56: return 30;
    default: return 0;
    }
}

struct Shot {
    Vec muzzle;
    uint32_t tick, shooter;
    float scale, variation;
    bool smoke, superseded;
    float flash(uint32_t now) const {
        if (superseded) return 0;
        float t = float(now - tick) / (5.f + 3.f * variation);
        return std::max(0.f, 1.f - t * t);
    }
};

// Cosmetic only. Keep no game object pointers, allocate no simulation slots
// and never draw random numbers from the game. Times are in 10 ms ticks.
constexpr unsigned capacity = 1024, lifetime = 76;
struct Pool {
    Shot shots[capacity];
    unsigned next = 0, count = 0, total = 0, peak = 0, replaced = 0;

    Shot& recent(unsigned i) { return shots[(next + capacity - 1 - i) % capacity]; }
    void expire(uint32_t now) {
        while (count && now - recent(count - 1).tick >= lifetime) --count;
    }
    void record(uint32_t now, uint32_t shooter, int type, int ammo, Vec muzzle) {
        bool pkm=type==13 && (ammo==67 || ammo==63);
        int mm = pkm ? 10 : calibre(ammo);
        if (!mm || (!pkm && type != 1 && type != 9 && type != 14)) return;
        expire(now);
        // Fast rotary guns still flicker on each shot. Limit lingering gas
        // per vehicle, and don't leave stationary clouds behind passing jets.
        bool smoke = !pkm && type != 14;
        for (unsigned i = 0; i < count && now - recent(i).tick < 18; ++i) {
            auto& prev = recent(i);
            if (prev.shooter != shooter) continue;
            prev.superseded = true; // one light per firing vehicle
            if (prev.smoke) smoke = false;
        }
        ++total;
        uint32_t hash = shooter * 16777619u ^ now ^ total * 2654435761u;
        hash ^= hash >> 16;
        shots[next] = {muzzle, now, shooter, mm / 30.f, float(hash & 255) / 255.f, smoke, false};
        next = (next + 1) % capacity;
        if (count < capacity) ++count;
        else ++replaced;
        peak = std::max(peak, count);
    }
};
inline Pool pool{};
} // namespace m1::gunfire

#pragma once
#include "foliage_mesh.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace m1::dust {
using plants::Vec;

// Dust thrown up by moving ground vehicles. Cosmetic only: it takes none of
// the game's 512 objects, draws none of its random numbers and does not affect
// spotting. Times are in 10 ms ticks, distances in metres.
constexpr unsigned capacity = 3072, lifetime = 700;
constexpr float spacing = 2.4f; // one pair of puffs, one from each track, per 2.4 m

struct Puff {
    Vec at;            // ground contact
    float dx, dz;      // direction of travel
    uint32_t born;
    float strength, variation;

    float age(uint32_t now) const { return float(now-born)/lifetime; }
    float radius(float t) const { return (1.15f+5.4f*std::sqrt(t))*(.7f+.6f*variation)*(.45f+.55f*strength); }
    float opacity(float t) const { return (.42f+.3f*variation)*std::sqrt(strength)*std::min(1.f,t*22)*(1-t)*std::sqrt(1-t); }
    Vec position(float t) const {
        // Carried along behind the vehicle at first, then drifts and lifts.
        float carry = 2.2f*std::sqrt(t), wind = 6.f*t;
        return {at.x+dx*carry+wind,at.y+.5f*radius(t)+2.4f*t*variation,at.z+dz*carry+.35f*wind};
    }
};
struct Trail { float x, z; uint32_t tick; };

struct Pool {
    Puff puffs[capacity];
    unsigned next = 0, count = 0, total = 0;
    std::unordered_map<uint32_t,Trail> trails;

    Puff& recent(unsigned i) { return puffs[(next+capacity-1-i)%capacity]; }
    void clear() { next = count = total = 0; trails.clear(); }
    void expire(uint32_t now) {
        while (count && now-recent(count-1).born >= lifetime) --count;
        if (trails.size() > 512) trails.clear();
    }
    // Call each frame with every live ground vehicle. Emission follows distance
    // covered, so it does not depend on the frame rate or on extra view passes.
    void move(uint32_t now,uint32_t id,Vec p,float dryness) {
        auto [it,fresh] = trails.try_emplace(id,Trail{p.x,p.z,now});
        auto& last = it->second;
        if (fresh) return;
        float dx = p.x-last.x, dz = p.z-last.z, d = std::hypot(dx,dz);
        uint32_t ticks = now-last.tick;
        if (d > 40 || ticks > 300) { last = {p.x,p.z,now}; return; } // placed elsewhere, or idling
        if (d < spacing || !ticks) return;
        dx /= d; dz /= d;
        float speed = d*100/ticks;
        float strength = dryness*std::clamp((speed-1.5f)/8.5f,0.f,1.f);
        last = {p.x,p.z,now};
        if (strength < .04f) return;
        int steps = std::min(6,int(d/spacing));
        for (int i=0;i<steps;++i) for (int side : {-1,1}) {
            uint32_t hash = (id*16777619u) ^ (++total*2654435761u);
            hash ^= hash>>15;
            float back = 3.1f+i*spacing, jitter = float(hash>>8&255)/255-.5f;
            puffs[next] = {{p.x-dx*back-dz*(side*1.35f+jitter),p.y,p.z-dz*back+dx*(side*1.35f+jitter)},
                           dx,dz,now,strength,float(hash&255)/255};
            next = (next+1)%capacity;
            if (count < capacity) ++count;
        }
    }
};
inline Pool pool{};
} // namespace m1::dust

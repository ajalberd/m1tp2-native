#pragma once
#include "foliage_mesh.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace m1::impacts {
using plants::Vec;

// What a round throws up where it lands. The stock sprites suit a large HE burst, but a
// sabot hit is a half-second spark and a miss is a small puff the colour of the ground,
// so at 2 km neither can be seen. Cosmetic only, like vehicle dust: no game objects, no
// game random numbers. Times are in 10 ms ticks, distances in metres.
enum class Size : uint8_t { None, Bullet, Autocannon, Shot, Burst, Shell };

// Weapon rows at 0x46AE38.
constexpr Size size(int weapon) {
    switch (weapon) {
    case 48: case 49: case 65: case 67: return Size::Bullet;
    case 28: case 29: case 30: case 31: case 32: case 33: case 34: case 35: case 36: case 37:
    case 44: case 45: case 46: case 47: case 55: case 56: case 57: case 60: return Size::Autocannon;
    case 22: case 26: case 38: case 39: return Size::Shot; // sabot
    case 52: case 61: return Size::Shell;                 // heavy artillery
    case 62: case 63: case 66: case 68: return Size::None; // rifles, and smoke that draws its own cloud
    default: return weapon >= 0 && weapon < 69 ? Size::Burst : Size::None;
    }
}
struct Look {
    float flash, flashTicks, flashPixels; // radius, time, and the least it shrinks to on screen
    float plume, height, dustPixels;      // the same for dirt and smoke
    int life, puffs;
};
constexpr Look look(Size s) {
    switch (s) {
    case Size::Bullet:     return {0,   0,  0,  .55f, .8f, 1.2f,  70, 1};
    case Size::Autocannon: return {1.4f,14, 6,  2.2f, 2.5f,4,    200, 2};
    case Size::Shot:       return {4.2f,30, 14, 5.5f, 9,   9,    450, 5};
    case Size::Burst:      return {6,   34, 17, 7,    11,  11,   600, 6};
    case Size::Shell:      return {8,   38, 19, 9,    16,  13,   700, 7};
    default:               return {};
    }
}

struct Impact {
    Vec at;
    uint32_t tick;
    Size kind;
    bool vehicle; // struck a vehicle: sparks and dark smoke rather than dirt
    float variation;

    float flash(uint32_t now) const {
        const auto l = look(kind);
        // Dirt swallows the flash of a solid shot that misses.
        if (l.flash <= 0 || (!vehicle && (kind == Size::Shot || kind == Size::Autocannon))) return 0;
        const float t = float(now-tick)/l.flashTicks;
        return std::max(0.f,1-t*t);
    }
    // Puff i of the column, t from 0 to 1 over its life. The column is thrown up fast, then hangs and drifts.
    Vec position(int i,float t) const {
        const auto l = look(kind);
        const float up = l.puffs > 1 ? float(i)/(l.puffs-1) : .5f, a = 2.4f*i+6.28f*variation;
        const float rise = 1-std::pow(1-std::min(1.f,t*5),2.f), spread = l.plume*(.25f+.5f*t);
        return {at.x+std::cos(a)*spread*(1-.4f*up)+5*t*t,
                at.y+radius(t)*.35f+l.height*up*rise*(vehicle ? .7f : 1.f)+1.5f*t,
                at.z+std::sin(a)*spread*(1-.4f*up)+1.7f*t*t};
    }
    float radius(float t) const { return look(kind).plume*(.3f+.45f*std::sqrt(t))*(.8f+.4f*variation); }
    float opacity(float t) const { return (vehicle ? .8f : .9f)*std::min(1.f,t*30+.3f)*(1-t*t)*std::sqrt(1-t); }
};

constexpr unsigned capacity = 512, longest = 700;
struct Pool {
    Impact hits[capacity];
    unsigned next = 0, count = 0, total = 0;

    Impact& recent(unsigned i) { return hits[(next+capacity-1-i)%capacity]; }
    void clear() { next = count = total = 0; }
    void expire(uint32_t now) { while (count && now-recent(count-1).tick >= longest) --count; }
    void record(uint32_t now,int weapon,Vec at,bool vehicle) {
        const auto kind = size(weapon);
        if (kind == Size::None || (kind == Size::Bullet && vehicle)) return;
        uint32_t hash = now*16777619u ^ (++total*2654435761u);
        hash ^= hash>>15;
        hits[next] = {at,now,kind,vehicle,float(hash&255)/255};
        next = (next+1)%capacity;
        if (count < capacity) ++count;
    }
};
inline Pool pool{};
} // namespace m1::impacts

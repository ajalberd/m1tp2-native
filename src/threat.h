#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

// Crews that notice being shot at. The stock game told nobody: a round that missed by a metre changed nothing,
// and after a hit only the smoke launchers answered.
namespace m1::threat {
struct Alarm {
    uint32_t shooter = 0;
    int last = -100000;     // tick of the latest round that came close
    int count = 0;          // rounds in this spell of fire, a pause of 20 s starts a new one
    float x = 0, z = 0;     // where the shot came from, metres
    bool hit = false;       // one of them struck

    static constexpr int spell = 2000;
    void add(uint32_t from, float fx, float fz, bool struck, int now) {
        if (now - last > spell) { count = 0; hit = false; }
        shooter = from;
        last = now;
        x = fx;
        z = fz;
        hit |= struck;
        ++count;
    }
    bool within(int ticks, int now) const { return count > 0 && now >= last && now - last <= ticks; }
};

// A rifle caliber machine gun does nothing to an armored helicopter, but its crew hears a long burst on the skin.
// It works once in a while. Otherwise the coax alone would keep a flight away for good.
struct Burst {
    static constexpr int hits = 8, window = 400, calm = 3000;
    static constexpr int apart = 16; // the player's coax at full rate counts no more than the six a second of a stock burst
    int since = 0, count = 0, scared = -100000, last = -100000;
    bool add(int now) { // true when the crew has had enough
        if (now >= scared && now - scared < calm) return false;
        if (now >= last && now - last < apart) return false;
        last = now;
        if (!count || now < since || now - since > window) { since = now; count = 0; }
        if (++count < hits) return false;
        count = 0;
        scared = now;
        return true;
    }
};

// How far from a crew the line of fire passes, or a negative number when the round never gets there.
// Yaw is the game's: zero looks along -z and positive turns to -x.
inline float passes(float dx, float dz, double yaw, float reach) {
    const double fx = -std::sin(yaw), fz = -std::cos(yaw);
    const double along = dx * fx + dz * fz;
    if (along < 40 || along > reach) return -1;
    return float(std::abs(dx * fz - dz * fx));
}
inline constexpr float kNearGround = 14, kNearAir = 30; // metres a crew notices
inline constexpr float kNearMates = 120;                // a hit on a neighbour warns the crews this close

struct Point { float x = 0, z = 0; };
float ground(Point p); // with woods and buildings, metres
// Nothing between two points that hides one from the other. Heights are absolute.
bool clear(Point a, float ha, Point b, float hb);
bool building(Point a, float ha, Point b, float hb); // a building or an oil tank stands in between

// A round has left the barrel. It counts when it arrives.
void shot(uint32_t shooterObject, int weapon, uint32_t yaw);
void struck(uint32_t victimObject, uint32_t shooterId, int weapon);
void flash(uint32_t shooterId); // fired on another PC
void hear(uint32_t victimId, uint32_t shooterId, int delay, float x, float z, bool hit); // worked out on another PC
const Alarm* of(uint32_t id);
const int* fired(uint32_t id); // tick of its latest main gun round or missile
void frame();
void reset(); // a new battle
} // namespace m1::threat

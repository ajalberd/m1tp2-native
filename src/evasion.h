#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

// Enemy tanks under fire. The stock crews drove on in a straight line, or sat where they were, until something hit them.
// A crew that cannot answer (too far, or in the dark) now makes itself hard to hit. On an attack it still goes forward:
// it weaves, and uses a fold in the ground on the way. Halted, it backs into cover and comes back when it is quiet.
// Only the driver's next few metres change. Orders, formations, targets and fire stay with the stock game.
namespace m1::evasion {
struct Point { float x = 0, z = 0; };
inline float apart(Point a, Point b) { return std::hypot(a.x - b.x, a.z - b.z); }

enum class Act : uint8_t { None, Weave, Cover, Shift };
inline const char* name(Act a) {
    constexpr const char* names[] = {"carries on", "weaves", "goes for cover", "shifts"};
    return names[int(a)];
}
struct Situation {
    int sinceShot = 1 << 30; // ticks since a round came close
    int shots = 0;           // in this spell of fire
    bool hit = false;
    bool answers = false;    // sees the shooter, and has a weapon that reaches it
    bool advancing = false;  // the platoon has somewhere to go
    bool dugIn = false;      // in prepared cover, or a halt that was ordered for ambush
    bool cover = false;      // there is some close by
};
constexpr int kNerve = 1500;      // ticks a crew keeps evading after the last round
constexpr int kQuiet = 2500;      // and stays in cover
inline Act decide(const Situation& s) {
    if (s.dugIn || s.shots <= 0 || s.sinceShot > kNerve) return Act::None;
    if (s.advancing) return s.answers ? (s.sinceShot < 600 ? Act::Weave : Act::None) : s.cover && s.shots > 1 ? Act::Cover : Act::Weave;
    if (s.answers) return s.sinceShot < 500 && (s.hit || s.shots > 1) ? Act::Shift : Act::None; // a new place, then it shoots again
    return s.cover ? Act::Cover : Act::Shift;
}
// The next leg of a weave: a point ahead, to one side of the way to the goal. Over any two legs it still gains ground.
inline Point leg(Point at, Point goal, float degrees, float metres) {
    const float d = apart(at, goal);
    if (d < 1) return goal;
    const float a = degrees * .0174532925f, dx = (goal.x - at.x) / d, dz = (goal.z - at.z) / d;
    const float c = std::cos(a), s = std::sin(a);
    return {at.x + (dx * c - dz * s) * metres, at.z + (dx * s + dz * c) * metres};
}
constexpr float kReach = 150; // how far it goes for cover

bool active();
// Around the stock movement of one vehicle. begin() changes its goal for this frame, end() puts the orders back.
bool begin(uint32_t p);
void end(uint32_t p);
void reset();
} // namespace m1::evasion

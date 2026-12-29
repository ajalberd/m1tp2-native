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

enum class Act : uint8_t { None, Weave, Cover, Shift, Face };
inline const char* name(Act a) {
    constexpr const char* names[] = {"carries on", "weaves", "goes for cover", "shifts", "holds, front to them"};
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
    bool rush = false;       // an attack in the dark without a thermal sight: the only way to see is to get close
    bool distant = false;        // the player's driver: all of them are where the front armor holds
};
constexpr int kNerve = 1500;      // ticks a crew keeps evading after the last round
constexpr float kRushFrom = 3500, kRushEnds = 1000; // metres to the nearest of ours
constexpr int kQuiet = 2500;      // and stays in cover
inline Act decide(const Situation& s) {
    if (s.rush && s.advancing) return Act::Weave;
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
// The player's own tank after Auto Drive (A). He told the driver to get them out of there, so the driver does not wait
// for the gunner to settle it, and with nowhere to hide he keeps moving.
inline Act decideAuto(const Situation& s) {
    if (s.distant) return Act::Face;
    if (s.shots <= 0 || s.sinceShot > kQuiet) return Act::None;
    if (s.advancing) return s.cover && !s.answers ? Act::Cover : Act::Weave;
    return s.cover ? Act::Cover : Act::Shift;
}
// Far off, an Abrams is better halted with its front to them. A T-90's sabot (880, 580 at 2400 m) gets through the front of
// the hull (686) out to 2.2 km and through its side (305) at 4 km, so a tank that weaves there shows them what they need.
// They all have to be that far away and near enough to one direction for the front to cover them.
constexpr float kFar = 2500, kFarEnough = 2300, kFrontCovers = 35; // metres to start, metres to go on, degrees
inline bool faceThem(Point at, const Point* foes, int count, bool already, Point& to) {
    float dx = 0, dz = 0;
    for (int i = 0; i < count; ++i) {
        const float d = apart(at, foes[i]);
        if (d < (already ? kFarEnough : kFar)) return false;
        dx += (foes[i].x - at.x) / d; dz += (foes[i].z - at.z) / d;
    }
    const float l = std::hypot(dx, dz);
    if (count <= 0 || l < .01f) return false;
    for (int i = 0; i < count; ++i)
        if ((foes[i].x - at.x) * dx + (foes[i].z - at.z) * dz < std::cos(kFrontCovers * .0174532925f) * l * apart(at, foes[i])) return false;
    to = {at.x + dx / l * kFar, at.z + dz / l * kFar};
    return true;
}
// The next move of a tank that has to stay around `post` in the open. Two or three slanted dashes ahead, then slanted
// back in reverse, which the stock driver does by himself for a goal close behind. The front stays to the threat.
constexpr float kDash = 42, kRoom = 45; // metres. He turns round for a goal more than 45.7 m behind
inline Point dodge(Point at, Point post, Point threat, float side, bool& back) {
    const float d = apart(at, threat);
    if (d < 1) return at;
    const float dx = (threat.x - at.x) / d, dz = (threat.z - at.z) / d;
    const float ahead = (at.x - post.x) * dx + (at.z - post.z) * dz;
    if (ahead > kRoom || d < 150) back = true;
    else if (ahead < 5) back = false;
    const float a = side * (back ? 160.f : 36.f) * .0174532925f, c = std::cos(a), s = std::sin(a);
    return {at.x + (dx * c - dz * s) * kDash, at.z + (dx * s + dz * c) * kDash};
}
// Where to steer for a place behind him, so that he backs up to it: the stock driver turns round for anything farther.
constexpr float kBackStep = 38;
inline Point backTo(Point at, Point to) {
    const float d = apart(at, to);
    return d <= kBackStep ? to : Point{at.x + (to.x - at.x) / d * kBackStep, at.z + (to.z - at.z) / d * kBackStep};
}
constexpr float kReach = 150; // how far it goes for cover
constexpr int kAtgmHoldTicks = 2500; // ATGM carriers stay concealed instead of charging after firing or acquiring armor

// Thin-skinned anti-tank missile carriers (BMP-3, BMP-2, BMP-1, BRDM-3 TD) that should hold cover rather than rush tanks.
inline constexpr bool atgmCarrier(int unit) { return unit == 31 || unit == 32 || unit == 33 || unit == 38; }

// True when any wrecked hull lies between `from` and `to` (within `radius` metres of the sightline).
inline bool blockedByWreck(Point from, Point to, const Point* wrecks, int count, float radius = 3.2f) {
    const float dx = to.x - from.x, dz = to.z - from.z, lenSq = dx * dx + dz * dz;
    if (lenSq < 16.f) return false;
    for (int i = 0; i < count; ++i) {
        const float wx = wrecks[i].x - from.x, wz = wrecks[i].z - from.z;
        const float t = (wx * dx + wz * dz) / lenSq;
        if (t <= 0.02f || t >= 0.98f) continue;
        if (apart(wrecks[i], from) < 4.f || apart(wrecks[i], to) < 4.f) continue;
        const float px = from.x + t * dx - wrecks[i].x, pz = from.z + t * dz - wrecks[i].z;
        if (px * px + pz * pz <= radius * radius) return true;
    }
    return false;
}

// The player pressed A. Holds until he drives himself, changes tank or a new battle begins.
// Pressed again while the driver holds for a distant enemy, it means: go anyway.
void autoDrive(uint32_t p);
void playerDrives(); // he took the controls
bool autoDriving(uint32_t id);
bool active();
// Around the stock movement of one vehicle. begin() changes its goal for this frame, end() puts the orders back.
bool begin(uint32_t p);
void end(uint32_t p);
void reset();
} // namespace m1::evasion

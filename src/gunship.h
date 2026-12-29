#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

// Enemy attack helicopters. The stock crew flew straight at its target, 3 m lower each moment it could still see it,
// and broke off only where a hill offered cover. On open ground it ended up over the tank it was shooting at.
// Now it attacks from a distance: low to a firing point, up, shoot, and away to another one on a new bearing.
// A missile that needs guiding keeps it in view until it arrives, which is the time to shoot it down.
namespace m1::gunship {
struct Point { float x = 0, z = 0; };
inline float apart(Point a, Point b) { return std::hypot(a.x - b.x, a.z - b.z); }

enum class Phase : uint8_t { Move, Wait, Attack, Guide, Run, Land };
inline const char* name(Phase p) {
    constexpr const char* names[] = {"moves", "waits", "attacks", "guides", "runs in", "lands"};
    return names[int(p)];
}

constexpr float kThere = 90;            // metres
constexpr float kLow = 7, kHighest = 75; // above the ground
constexpr float kNever = 1000;          // never closer than this to a target that can shoot back
constexpr float kGun = 1700, kRocket = 2700, kPassEnds = 1200, kPassArmor = 1800;
constexpr float kReported = 6000;       // metres at which a crew takes on a target its side has reported
constexpr int kReportLasts = 3000;      // ticks
constexpr float kContact = 3500;        // metres between their tanks and ours when they call their helicopters
constexpr int kCallAnyway = 30000;      // ticks. Without a tank fight they come after five minutes
constexpr float kFlash = 4200;          // metres at which a muzzle flash shows at night
constexpr float kFlashNear = 60;       // metres a target may move and still be hit by fire at its flash
constexpr float kDarkSight = 1300;     // metres at which a Mi-24 sees a tank in the dark
constexpr int kFlashLasts = 900;        // ticks the crew remembers the place
constexpr int kGrace = 4500; // ticks from finding an attacking player to the first shot
constexpr float kWarned = 4000;        // metres at which an attacking player gets his warning
constexpr float kJink = 14;     // metres per second from side to side under fire
constexpr int kRise = 900;      // ticks to get up over its cover, on top of the limit for the attack
constexpr int kAttackLimit = 1100, kRunLimit = 5500, kMoveLimit = 8000, kGuideLimit = 3200;

// Between 6 and 61 m from his point, and slower than 13.4 m/s ahead, the stock pilot flies at 6 m or so, whatever height he
// is given (0x404764). There his point has to be where he is. Faster than that he would cut the power on it (0x404B6C).
// The heading is the game's: zero looks along -z and positive turns to -x.
inline bool ownPoint(float left, float vx, float vz, double heading) {
    return left < 65 && -(vx * std::sin(heading) + vz * std::cos(heading)) < 12;
}
// How far off a crew with a thermal sight fights when it is dark: 3.6 km in the last light, 3.1 km at full night.
inline float darkReach(float lowVis) { return 4000.f - 600.f * std::clamp((lowVis - .55f) / .45f, 0.f, 1.f); }
// The nearest and farthest firing points for a missile with this reach.
inline Point ring(float reach) {
    const float farthest = std::clamp(reach * .9f, 1700.f, 3800.f);
    return {std::max(1500.f, farthest * .68f), farthest};
}
struct Site {
    Point at;
    bool masked = false;      // out of sight of the target down low
    float pop = 25;           // metres above the ground to see it from there
    float travel = 0;         // from here
    float turn = 0;           // radians round the target from the present bearing
    float fromMate = 5000;    // to the nearest other helicopter, or the point it is going to
    float cross = -1;         // radians between this bearing and the nearest one of another helicopter, or none
    float airDefense = 9000;  // to the nearest anti-aircraft vehicle
    float hullOff = 1.6f;     // radians between the front of the target's hull and this bearing
};
inline float score(const Site& s, bool shotAt) {
    float v = s.masked ? 45.f : 0.f;
    v -= s.travel / 32.f;
    v += 42.f * std::min(std::abs(s.turn), 1.4f);
    if (shotAt && std::abs(s.turn) < .45f) v -= 40;
    if (s.fromMate < 500) v -= 60; else if (s.fromMate < 1000) v -= 15;
    if (s.cross >= 0) v += 30.f * std::min(s.cross, 1.4f); // a hull can only face one of them
    if (s.airDefense < 3500) v -= 45;
    v += 35.f * std::min(1.f - std::cos(s.hullOff), 1.2f); // the front of a tank stops every missile it has, the flank does not
    v -= std::max(0.f, s.pop - 30.f) * .4f;
    return v;
}
// A place to set down the infantry team.
struct Drop {
    float travel = 0, walk = 0;   // metres from here, and for the men
    float behind = 0;             // 0 on the side the helicopter comes from, 2 behind the target
    float flank = 0;              // 0 ahead of the target's hull, 2 at its rear
    float beside = 0;             // 1 square to the way the target will come
};
inline float score(const Drop& d) {
    return 25 * d.behind + 40 * std::min(d.flank, 1.3f) + 40 * d.beside - d.travel / 120 - d.walk / 5;
}
// The way to a firing point: around the target, not over it.
inline Point heading(Point at, Point to, Point prey, float keep) {
    const float dx = to.x - at.x, dz = to.z - at.z, len2 = dx * dx + dz * dz;
    if (len2 < 1) return to;
    const float t = std::clamp(((prey.x - at.x) * dx + (prey.z - at.z) * dz) / len2, 0.f, 1.f);
    const Point closest{at.x + dx * t, at.z + dz * t};
    const float miss = apart(closest, prey), here = apart(at, prey);
    if (here < keep) { // too close already: straight out, bending towards the point
        const float l = std::sqrt(len2), ox = (at.x - prey.x) / std::max(here, 1.f), oz = (at.z - prey.z) / std::max(here, 1.f);
        return {at.x + (ox * 1.2f + dx / l) * 400, at.z + (oz * 1.2f + dz / l) * 400};
    }
    if (miss >= keep || t <= 0 || t >= 1) return to;
    // Pass on the side the line already leans to.
    const float side = dx * (prey.z - at.z) - dz * (prey.x - at.x) >= 0 ? 1.f : -1.f;
    const float a = std::asin(std::clamp(keep * 1.1f / std::max(here, keep * 1.1f), 0.f, 1.f));
    const float bx = (prey.x - at.x) / here, bz = (prey.z - at.z) / here, c = std::cos(a), s = std::sin(-side * a);
    return {at.x + (bx * c - bz * s) * here, at.z + (bx * s + bz * c) * here};
}
// The stock pilot flies at a twenty-fifth of the distance to go, per second. A point farther out on the same line
// makes him hurry, and close to the end he gets the real one.
inline Point hurry(Point at, Point to, float left) {
    const float d = apart(at, to);
    if (d < 1 || left < 220) return to;
    const float farthest = std::clamp(left * 3.2f, 700.f, 2600.f);
    return {at.x + (to.x - at.x) / d * farthest, at.z + (to.z - at.z) / d * farthest};
}
// A weave for a helicopter in view: metres to the side of its line.
inline float weave(int now, uint32_t id, float size) {
    const float t = now / 100.f + float(id % 97);
    return size * (.65f * std::sin(t * 1.15f) + .35f * std::sin(t * 2.3f + 1.f));
}
// With a missile ready it mostly uses that. While the crew readies the next one, or a mate guides his, it goes in with
// rockets and the gun.
constexpr int kMissileGap = 1600; // ticks from one launch to the next
// In a big attack on a line without anti-aircraft vehicles the crews press on: the next missile comes sooner, and it
// takes more than a few shots from tank guns to turn them away.
constexpr int kBoldGap = 900, kBoldNerve = 3;
inline bool givesWay(bool shotAt, bool bold, int alarms) { return shotAt && (!bold || alarms > kBoldNerve); }
// With usable missiles a crew stays at standoff whenever heavy armor is known to be around, even while cooling down or
// while a mate guides his. Rockets and gun are for soft targets without tanks nearby, or once missiles are gone.
inline bool runsIn(bool hasMissiles, bool missileReady, bool guns, bool tanksAround, int roll) {
    if (!guns) return false;
    if (tanksAround) return !hasMissiles;
    if (!missileReady) return true;
    return roll < 75;
}

void fly(uint32_t p);                 // before the stock pilot
bool blocked(uint32_t p);              // something solid stands between it and its target on the ground
int weapon(uint32_t p, int chosen);   // the one for this part of the attack, or -1 to hold fire
bool controls(uint32_t p);
bool freeHands(uint32_t p);             // not in the middle of an attack or a landing
bool blind(uint32_t p);                    // in the dark without a thermal sight
bool marked(uint32_t p, uint32_t target);  // a flash gave this target away to it
// A wire-guided missile corrects towards the sight of its launcher, which nobody in a stock helicopter kept on the target:
// each AT-5 passed 5 m over it. Given where the missile is from there, this makes the error the one to the target.
void beam(int x, int y, int z, int* yaw, int* pitch);
void reset(); // a new battle
void install();
} // namespace m1::gunship

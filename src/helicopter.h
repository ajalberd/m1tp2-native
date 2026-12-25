#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace m1 {
void HelicopterInstallHooks();

// Our own helicopters. The stock crew looked at its orders only when it had nothing else to do: a waypoint waited for
// the end of a 20 to 35 s hover, or for the target to die, and a contact it could not hit sent it to a new hiding
// place again and again. Now a new order comes first, and a crew with nothing to do looks for the enemy.
namespace helicopter {
// Which targets a crew may take up. Called with the weapon it would use, or -1.
bool takes(uint32_t p, int weapon);

constexpr float kThere = 300, kNewOrder = 50;            // metres
constexpr float kLeg = 1000;                             // covered between two fights on the way
constexpr float kWaypointLeash = 4000, kFreeLeash = 8000; // how far from its point it hunts
constexpr float kStandoff = 3000, kClosest = 1000;
constexpr int kFight = 1200, kLook = 600;                // ticks: the longest fight on the way, a look around
constexpr int kReported = 12000;                         // a contact on the map is this old at most

struct Point { float x = 0, z = 0; };
inline float apart(Point a, Point b) { return std::hypot(a.x - b.x, a.z - b.z); }

struct Pilot {
    Point goal, next, from;
    bool known = false, onWay = false, leg = false;
    int fightUntil = 0;
    uint32_t prey = 0;
    int lookUntil = 0, side = 1, tick = 0;

    // The point it is ordered to, with the one after it on a route. True when it must drop everything and go.
    bool order(Point to, Point after, Point at) {
        const bool first = !std::exchange(known, true);
        const bool route = !first && apart(to, next) < 1 && apart(to, goal) >= 1;
        next = after;
        if (!first && apart(to, goal) < kNewOrder) return false;
        goal = to;
        onWay = !first && apart(at, goal) > kThere; // where it starts, it may hunt at once
        prey = 0;
        fightUntil = lookUntil = 0;
        if (first || route) return false;
        from = at;
        leg = onWay;
        return true;
    }
    // False while it still has to cover ground, so a run of targets cannot pin it down short of its waypoint.
    bool free(Point at) {
        if (leg && apart(at, from) >= kLeg) leg = false;
        return !onWay || !leg;
    }
    bool takes(Point at, Point target, float reach, bool waypoint) {
        const float d = apart(at, target);
        if (onWay) return free(at) && d <= reach;
        return d <= reach || apart(target, goal) <= (waypoint ? kWaypointLeash : kFreeLeash);
    }
    // On the way with a target: true when the fight has lasted long enough.
    bool moveOn(Point at, int now) {
        if (!fightUntil) fightUntil = now + kFight;
        if (now - fightUntil < 0) return false;
        fightUntil = 0;
        from = at;
        leg = true;
        return true;
    }
};
// Where to look for a contact from: closer each time, from a new side, but not on top of it.
inline Point hunt(Point at, Point prey, int side, float reach) {
    const float d = std::max(apart(at, prey), 1.f);
    const float to = std::min(std::max(std::min(d * .75f, std::min(kStandoff, reach * .7f)), kClosest), d);
    const float turn = .45f * float(side), c = std::cos(turn), s = std::sin(turn);
    const float x = (at.x - prey.x) / d * to, z = (at.z - prey.z) / d * to;
    return {prey.x + x * c - z * s, prey.z + x * s + z * c};
}
} // namespace helicopter
} // namespace m1

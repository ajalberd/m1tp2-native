#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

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

// Turning around to back up a few metres costs the shot. Hold the nose on the
// target throughout the firing band. Once the missiles are gone use the shorter rack.
inline float firingRange(float distance, float reach) {
    const float outer = std::min(5500.f, reach * .94f);
    return distance >= outer * .78f && distance <= outer ? distance : outer * .9f;
}
// The player's start can be only 1.5 km from the rear boundary. In that case come in
// on the rear flank. Leave room along the edge for two wingmen and for grid rounding.
struct Entry { Point lead, across; };
inline Entry entry(Point centre, Point friendly, Point target) {
    const float d = std::max(1.f, apart(target, friendly));
    const Point back{(friendly.x - target.x) / d, (friendly.z - target.z) / d};
    Entry best{};
    float score = -1e9f;
    auto consider = [&](Point at, Point across) {
        const float distance = apart(at, friendly);
        if (distance < 5300) return;
        const float rear = (at.x - friendly.x) * back.x + (at.z - friendly.z) * back.z;
        const float value = rear - 1.25f * (distance - 5300);
        if (value > score) { best = {at, across}; score = value; }
    };
    for (float edge : {-4800.f, 4800.f}) for (int k = -43; k <= 43; ++k) {
        consider({centre.x + edge, centre.z + k * 100}, {0, 1});
        consider({centre.x + k * 100, centre.z + edge}, {1, 0});
    }
    return best;
}

struct Pilot {
    Point goal, next, from;
    Point station;
    uint32_t watching = 0;
    int scoutAt = 0, lowUntil = 0, shiftAt = 0;
    bool afterShot = false;
    bool masking(int now, bool guiding) {
        if (guiding) return false;
        if (std::exchange(afterShot, false)) lowUntil = now + 550;
        return now < lowUntil;
    }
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
// How an aircraft notices another one: how far off, how far to each side, and how long it takes. Ours have the better
// radar picture and warning, so they are usually first, even while they work on ground targets. Not always.
struct AirSight { float range, halfView; int notice; }; // metres, degrees, ticks
// busy: with a ground target. dark: 0 to 1. roll: 0 to 99, the luck of this sighting.
inline AirSight airSight(bool blue, bool busy, float dark, bool thermal, int roll) {
    AirSight s = blue ? AirSight{7000, 120, 150 + 3 * roll} : AirSight{5500, 90, 250 + 4 * roll};
    if (busy) {
        s.range -= blue ? 1000 : 1500;
        s.halfView -= blue ? 20 : 30;
        s.notice += blue ? 100 : 200;
    }
    s.range *= 1 - dark * (blue ? .15f : thermal ? .25f : .45f);
    if (!blue) s.notice = int(s.notice * (1 + dark * (thermal ? .2f : .5f)));
    return s;
}
inline int luck(uint32_t observer, uint32_t target, int since) {
    uint32_t h = (observer * 2654435761u) ^ (target * 2246822519u) ^ (uint32_t(since) * 3266489917u);
    h = (h ^ (h >> 15)) * 2246822519u;
    return int((h ^ (h >> 13)) % 100);
}
struct Sighting {
    static constexpr int forgets = 400; // ticks out of view
    uint32_t id = 0;
    int since = 0, last = -100000;
    bool noticed = false;
    void view(int now) {
        if (now - last > forgets) { since = now; noticed = false; }
        last = now;
    }
};
// Aircraft against aircraft. The stock crews hardly ever fired their Stingers and SA-16 at one.
struct Lock {
    static constexpr int hold = 100, gap = 900; // ticks to lock on, and from one missile to the next
    std::vector<Sighting> sky;
    uint32_t foe = 0;
    int since = 0, nextLook = 0, nextShot = 0;
    uint32_t incoming = 0;
    int checkAt = 0, breakUntil = 0;
    Point escape;
    // The target it could fire at now, or 0. True when it may.
    bool track(uint32_t seen, int now) {
        if (seen != foe) { foe = seen; since = now; }
        return foe && now >= nextShot && now - since >= hold;
    }
};
void reset(); // a new battle
// The crew has noticed this aircraft. Always true for observers that another PC flies.
bool noticed(uint32_t observer, uint32_t target);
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

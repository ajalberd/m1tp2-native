#pragma once
#include "crewman.h"
#include "vehicle_shape.h"
#include <utility>
#include <vector>

// The crew leaves an abandoned vehicle: out of the hatches, over the side, away from the enemy and down flat.
// They are only seen. Nobody can shoot them and they are not counted twice. The two men who fix a track can be killed.
namespace m1::bailout {
using crewman::Vec, crewman::Frame, crewman::Light, crewman::mix, crewman::unit, crewman::dot, crewman::cross;
using crewman::operator+, crewman::operator-, crewman::operator*;

enum Seat { Loader, Driver, Gunner, Commander }; // order of the crew in the game's tank data
struct Man {
    Vec hatch{}, edge{}, land{}, goal{}; // where he climbs out, jumps, lands and takes cover
    float delay = 0, speed = 4.6f;
    bool door = false;           // from the cab of a truck, no climbing
};
struct Party {
    uint32_t vehicle = 0, start = 0;
    int unit = 0;
    unsigned crew = 0;           // one bit per seat, the men who are alive
    bool set = false, burning = false, west = false;
    Vec was{};                     // where the vehicle stood a moment ago, to see whether it still rolls
    uint32_t seen = 0;
    bool rolling = true;
    Vec run{};                     // the way they take
    uint32_t aim[2]{};           // turret and gun stay where the crew left them
    std::vector<Man> men;
};
inline std::vector<Party> parties;
// Two men outside to fix a track. They climb back in when the job is done.
struct Repair {
    Party party;
    Frame hull{};       // where the tank stood when their way was last worked out
    int side = 0;       // of the broken track: 1 right, -1 left, 0 away from the enemy
    uint32_t home = 0;  // when they start back, 0 while they work
    uint32_t fell[2]{}; // when he was killed out there, 0 = alive. In the order of the men in the party
    bool bodies() const { return fell[0] || fell[1]; }
};
inline std::vector<Repair> repairs;

inline int seats(int unit) { // men in the vehicle, without passengers
    switch (unit) {
    case 0: case 51: case 53: return 4;
    case 5: case 6: case 7: case 8: case 21: case 22: case 23: case 42: case 43: case 90: return 2;
    default: return 3;
    }
}
unsigned hit(uint32_t vehicle, Vec burst, Vec from, int weapon, bool struck, float (*roll)()); // seats of the men it kills
struct Target { Vec at{}, side{}; int man = -1; }; // side: outward from the hull
bool waiting(uint32_t vehicle);                    // told to get out, but the tank still rolls
std::vector<Target> targets(uint32_t vehicle);     // the men of the repair party who are outside and alive
unsigned shoot(uint32_t vehicle, int man);         // the seat of the man who falls, as a bit
void fall(uint32_t vehicle, unsigned men); // on the other PCs: bit 0 and 1
unsigned fallen(uint32_t vehicle);
inline bool truck(int unit) { return seats(unit) == 2; }
// The game keeps four men for everything. Russian tanks have no loader, trucks two men in the cab.
inline unsigned aboard(int unit, unsigned crew) {
    return crew & (seats(unit) == 4 ? 15u : seats(unit) == 3 ? 14u : (1u << Driver | 1u << Commander));
}
inline float chance(uint32_t seed, int n) { // 0 to 1, the same on every PC
    uint32_t h = seed * 2654435761u + uint32_t(n) * 40503u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return float(h & 0xffff) / 65535;
}
// hull: how the vehicle lies. turret: its yaw relative to the hull. away: from the enemy.
template <class Ground, class Free>
void plan(Party& party, const Frame& hull, float turret, Vec away, Ground ground, Free free) {
    const auto* v = shape::of(party.unit);
    if (!v) return;
    constexpr float m = 1 / 256.f;
    const float half = v->hull.halfWidth * m, front = v->hull.front * m, back = v->hull.back * m;
    const bool turreted = v->turret.halfWidth > 0;
    const float deck = (turreted ? std::min(v->hull.top, v->mount[1]) : v->hull.top) * m;
    auto world = [&](float x, float y, float z) { return hull.at + hull.right * x + hull.up * y + hull.back * z; };
    const Vec run = unit(Vec{away.x, 0, away.z});
    const Vec right = unit(Vec{hull.right.x, 0, hull.right.z});
    const float side = dot(run, right) >= 0 ? 1.f : -1.f; // everybody uses the side that the enemy does not see
    party.run = run;
    party.men.clear();
    int order = 0;
    for (const int seat : {Commander, Loader, Gunner, Driver}) {
        if (!(party.crew >> seat & 1)) continue;
        const float luck = chance(party.vehicle, seat);
        Man man;
        float x = 0, y = deck, z = 0;
        if (truck(party.unit)) {
            man.door = true;
            x = side * half; y = 1; z = front + 1.6f; // both by the door on the safe side
        } else if (seat == Driver) z = front + (back - front) * .24f;
        else if (turreted) {
            // The gunner of a four-man tank follows the commander. In the others he has the left hatch.
            const bool left = seat == Loader || (seat == Gunner && seats(party.unit) == 3);
            const float tx = (left ? -.42f : .42f) * std::min(v->turret.halfWidth * m, 1.3f), tz = .3f, c = std::cos(turret), s = std::sin(turret);
            x = v->mount[0] * m + tx * c + tz * s; z = v->mount[2] * m - tx * s + tz * c;
            y = v->mount[1] * m + std::min(v->turret.top * m, .82f);
        } else { x = seat == Commander ? .4f : -.4f; z = front + (back - front) * .4f; }
        const float off = side;
        const float spot = std::clamp(z + (luck - .5f) * 1.6f, front + .8f, back - .8f);
        man.hatch = world(x, y, z);
        man.edge = man.door ? man.hatch : world(off * (half - .15f), deck, spot);
        man.land = world(off * (half + 1.1f), 0, man.door ? z : spot);
        man.land.y = ground(man.land.x, man.land.z);
        man.delay = (party.burning ? .1f : .4f) + order * (party.burning ? .75f : 1.15f) + luck * .3f;
        if (seat == Gunner && seats(party.unit) == 4) man.delay += .5f;
        man.speed = (party.burning ? 5.2f : 4.5f) + .5f * luck;
        // Clear of the hull first, then on. Something solid in the way makes them bend off.
        const Vec out = right * off;
        const float distance = 26 + 12 * chance(party.vehicle, seat + 10);
        for (const float turn : {0.f, .5f, -.5f, 1.f, -1.f, 1.5f, -1.5f}) {
            const float a = (order - 1.5f) * .22f + turn, c = std::cos(a), s = std::sin(a);
            Vec way{run.x * c - run.z * s, 0, run.x * s + run.z * c};
            if (const float clear = dot(way, out); clear < .4f) way = unit(way + out * (.45f - clear));
            man.goal = man.land + way * distance;
            man.goal.y = ground(man.goal.x, man.goal.z);
            if (free(man.land, man.goal)) break;
            man.goal = man.land + way * (distance * .3f);
            man.goal.y = ground(man.goal.x, man.goal.z);
        }
        party.men.push_back(man);
        ++order;
    }
}

// What a man does at a moment. Weights from 0 to 1.
struct Act {
    bool seen = false;
    Vec at{}, ahead{0, 0, -1};
    float stride = 0, run = 0, crouch = 0, air = 0, prone = 0;
    float work = 0, beat = 0;    // hands on the track
    bool dead = false;
};
inline float smooth(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * (3 - 2 * t); }
constexpr float climbing = 1.f, dropping = .65f;
template <class Ground>
Act act(const Man& m, float t, Ground ground) {
    Act a;
    t -= m.delay;
    if (t < 0) return a;
    a.seen = true;
    auto toward = [](Vec from, Vec to) { const Vec d{to.x - from.x, 0, to.z - from.z}; return dot(d, d) > 1e-4f ? unit(d) : Vec{0, 0, -1}; };
    const Vec go = toward(m.edge, m.land), away = toward(m.land, m.goal);
    if (!m.door) {
        if (t < climbing) { // he pushes himself up through the hatch
            const float k = smooth(t / climbing);
            a.at = m.hatch + Vec{0, -1.55f * (1 - k), 0};
            a.ahead = toward(m.hatch, m.edge);
            a.crouch = .35f + .65f * k;
            return a;
        }
        t -= climbing;
        const Vec path = m.edge - m.hatch;
        const float reach = std::sqrt(path.x * path.x + path.z * path.z), walk = std::max({reach / 2.6f, std::abs(path.y) / 1.5f, .1f});
        if (t < walk) {
            const float k = t / walk;
            // Off the turret onto the deck in the first half of the way.
            a.at = mix(m.hatch, m.edge, k);
            a.at.y = m.hatch.y + path.y * smooth(k * 1.7f - .35f);
            a.ahead = toward(m.hatch, m.edge);
            a.crouch = .75f; a.run = .55f; a.stride = reach * k;
            return a;
        }
        t -= walk;
    }
    const float falling = std::clamp(std::sqrt(std::max(0.f, m.edge.y - m.land.y) / 4.6f), .4f, 1.1f); // as long as a man falls
    if (t < falling) {
        const float k = t / falling;
        a.at = mix(m.edge, m.land, k);
        a.at.y = m.edge.y + (m.land.y - m.edge.y) * k * k + .28f * 4 * k * (1 - k) * (1 - k);
        a.ahead = go;
        a.air = std::sin(3.1415927f * std::min(1.f, k * 1.15f)); a.air = std::max(0.f, a.air);
        a.crouch = .5f * k;
        return a;
    }
    t -= falling;
    const Vec d = m.goal - m.land;
    const float reach = std::sqrt(d.x * d.x + d.z * d.z);
    // From standing to full speed in the first second.
    auto covered = [&](float s) { return s < 1 ? m.speed * s * s * .5f : m.speed * (s - .5f); };
    const float whole = reach > m.speed * .5f ? reach / m.speed + .5f : std::sqrt(2 * reach / m.speed);
    const float gone = std::min(reach, covered(std::min(t, whole)));
    a.at = m.land + away * gone;
    a.at.y = ground(a.at.x, a.at.z);
    a.ahead = unit(mix(go, away, smooth(t * 2.5f)) + away * .01f);
    a.stride = gone;
    const float down = t - whole;
    a.prone = smooth(down / dropping);
    a.run = down > 0 ? 1 - smooth(down / .3f) : std::min(1.f, .25f + t);
    a.crouch = std::max(0.f, .7f * (1 - t * 2.2f));
    return a;
}

// The driver and one more, beside the track on the side of `away`, a metre or two apart along the track.
template <class Ground>
void planRepair(Party& party, const Frame& hull, float turret, Vec away, Ground ground) {
    const auto* v = shape::of(party.unit);
    unsigned two = 0;
    int n = 0;
    for (const int seat : {Driver, Loader, Gunner, Commander}) if (n < 2 && party.crew >> seat & 1) { two |= 1u << seat; ++n; }
    party.crew = two;
    party.burning = false;
    plan(party, hull, turret, away, ground, [](Vec, Vec) { return true; });
    if (!v) return;
    constexpr float m = 1 / 256.f;
    const float half = v->hull.halfWidth * m, front = v->hull.front * m, back = v->hull.back * m;
    const float deck = (v->turret.halfWidth > 0 ? std::min(v->hull.top, v->mount[1]) : v->hull.top) * m;
    const float side = dot(party.run, unit(Vec{hull.right.x, 0, hull.right.z})) >= 0 ? 1.f : -1.f;
    auto world = [&](float x, float y, float z) { return hull.at + hull.right * x + hull.up * y + hull.back * z; };
    int i = 0;
    for (auto& man : party.men) {
        const float z = front + (back - front) * (i ? .62f : .36f); // the driver is the last in the plan and works in the rear
        man.edge = world(side * (half - .15f), deck, z);
        man.land = world(side * (half + 1.1f), 0, z);
        man.goal = world(side * (half + .78f), 0, z);
        for (Vec* p : {&man.land, &man.goal}) p->y = ground(p->x, p->z);
        man.delay = .5f + 1.3f * i;
        ++i;
    }
}
// The tank was pushed or turned after they got out: the places beside it go along. Not those of the dead.
template <class Ground>
void follow(Repair& r, const Frame& now, Ground ground) {
    const Vec moved = now.at - r.hull.at;
    if (dot(moved, moved) < .02f * .02f && dot(now.back, r.hull.back) > .99995f) return;
    auto carry = [&](Vec q) {
        const Vec d = q - r.hull.at;
        return now.at + now.right * dot(d, r.hull.right) + now.up * dot(d, r.hull.up) + now.back * dot(d, r.hull.back);
    };
    for (size_t i = 0; i < r.party.men.size(); ++i) {
        if (i < 2 && r.fell[i]) continue;
        Man& m = r.party.men[i];
        for (Vec* q : {&m.hatch, &m.edge, &m.land, &m.goal}) *q = carry(*q);
        for (Vec* q : {&m.land, &m.goal}) q->y = ground(q->x, q->z);
    }
    r.hull = now;
}
// Seconds a man needs for each part of the way.
struct Way { float walk, fall, step = .8f; };
inline Way way(const Man& m) {
    const Vec path = m.edge - m.hatch;
    return {std::max({std::sqrt(path.x * path.x + path.z * path.z) / 2.6f, std::abs(path.y) / 1.5f, .1f}),
            std::clamp(std::sqrt(std::max(0.f, m.edge.y - m.land.y) / 4.6f), .4f, 1.1f)};
}
constexpr float hoist = 2.2f; // getting up on the deck takes this much longer than jumping off
inline float homeward(const Man& m) { const Way w = way(m); return w.step + w.fall * hoist + w.walk + climbing; }
// t: since they were told to get out. back: since they were told to return, negative while they work.
template <class Ground>
Act repairing(const Man& m, float t, float back, Ground ground) {
    const Way w = way(m);
    const float down = m.delay + climbing + w.walk + w.fall, there = down + w.step;
    const bool homing = back >= 0;
    float s = homing ? std::min(t - back, there) : t; // how far along the way out he is
    if (homing) for (const auto [from, slow] : {std::pair{down, 1.f}, {down - w.fall, hoist}, {0.f, 1.f}}) {
        const float room = std::max(0.f, s - from) * slow;
        if (back < room) { s -= back / slow; break; }
        s -= room / slow; back -= room;
    }
    const Vec go = unit(Vec{m.land.x - m.edge.x, 0, m.land.z - m.edge.z});
    if (s < down) {
        Act a = act(m, s, ground);
        if (homing && a.seen) {
            a.stride = -a.stride;
            a.ahead = a.ahead * -1.f;
            if (s >= down - w.fall) { a.air = 0; a.crouch = .7f; }
        }
        return a;
    }
    // He turns to the track, gets down to it and works.
    Act a;
    a.seen = true;
    const float k = smooth((s - down) / w.step), angle = homing ? 3.1415927f : 3.1415927f * k;
    a.ahead = go * std::cos(angle) + Vec{-go.z, 0, go.x} * std::sin(angle);
    a.at = mix(m.land, m.goal, k);
    a.at.y = ground(a.at.x, a.at.z);
    a.crouch = std::max(.5f * (1 - k), .9f * smooth(k * 2 - 1));
    if (homing) a.crouch = std::max(a.crouch, .7f * (1 - k));
    a.work = homing ? smooth(k * 3 - 2) : smooth((s - there) / .5f);
    a.beat = t * 5.5f;
    return a;
}

// Joints of a man 1.8 m tall: x to his right, y up, z ahead. Index 0 is the left side.
struct Body { Vec pelvis, chest, neck, head, shoulder[2], elbow[2], hand[2], hip[2], knee[2], foot[2], toe[2]; };
inline Vec joint(Vec from, Vec& to, float upper, float lower, Vec toward) { // elbow or knee
    const Vec line = to - from;
    const float d = std::clamp(std::sqrt(dot(line, line)), .05f, upper + lower - .004f);
    const Vec dir = unit(line), bend = unit(toward - dir * dot(toward, dir));
    const float along = (d * d + upper * upper - lower * lower) / (2 * d);
    to = from + dir * d;
    return from + dir * along + bend * std::sqrt(std::max(0.f, upper * upper - along * along));
}
inline Body body(const Act& a) {
    Body b;
    const float phase = a.stride * 6.2831853f / 2.5f, lean = .06f + .26f * a.run * (1 - a.crouch) + .85f * a.crouch;
    const float bob = .035f * a.run * std::cos(2 * phase);
    const Vec up{0, std::cos(lean), std::sin(lean)};
    b.pelvis = {0, .91f - .36f * a.crouch - .02f * a.run + bob, -.12f * a.crouch};
    b.chest = b.pelvis + up * .33f; b.neck = b.pelvis + up * .53f;
    b.head = b.neck + mix(up, {0, 1, .15f}, .6f) * .17f;
    for (int i : {0, 1}) {
        const float side = i ? 1.f : -1.f, p = phase + (i ? 0.f : 3.1415927f), back = -std::sin(p);
        b.hip[i] = b.pelvis + Vec{side * .1f, -.03f, 0};
        const float swing = .40f * a.run;
        b.foot[i] = {side * (.11f + .05f * a.crouch), .09f + .40f * a.run * std::max(0.f, back) * (.6f - .4f * std::cos(p)), swing * std::cos(p)};
        b.foot[i] = mix(b.foot[i], {side * .16f, .24f + .06f * side, .12f + .14f * side}, a.air);
        b.knee[i] = joint(b.hip[i], b.foot[i], .44f, .43f, {side * .15f, 0, 1});
        const float kick = .5f * a.run * std::max(0.f, back);
        b.toe[i] = b.foot[i] + unit(Vec{side * .12f, -.12f - kick, 1}) * .17f;
        b.shoulder[i] = b.neck - up * .07f + Vec{side * .19f, 0, 0};
        const float pull = -.85f * std::cos(p) * a.run; // the arm goes against the leg
        Vec elbow = b.shoulder[i] + unit(Vec{side * .22f, -std::cos(pull), std::sin(pull) - .1f}) * .29f;
        Vec hand = elbow + unit(Vec{-side * .2f, -std::cos(pull + 1.35f * (.25f + .75f * a.run)), std::sin(pull + 1.35f * (.25f + .75f * a.run))}) * .27f;
        const Vec low{side * .24f, .16f, .38f}, wide{side * .62f, b.shoulder[i].y + .10f, .12f};
        hand = mix(mix(hand, low, a.crouch * (1 - a.run)), wide, a.air);
        if (a.work > 0) hand = mix(hand, Vec{side * .13f, .52f + .07f * std::sin(a.beat + i * 2.4f), .60f + .05f * std::cos(a.beat * .7f + i)}, a.work);
        b.elbow[i] = joint(b.shoulder[i], hand, .29f, .28f, elbow - b.shoulder[i] + Vec{side * .1f, 0, -.35f});
        b.hand[i] = hand;
    }
    if (a.prone > 0) { // flat on his stomach, head up
        const float k = a.prone;
        auto to = [&](Vec& v, float x, float y, float z) { v = mix(v, {x, y, z}, k); };
        to(b.pelvis, 0, .15f, 0); to(b.chest, 0, .17f, .33f); to(b.neck, 0, a.dead ? .15f : .25f, .52f); to(b.head, 0, a.dead ? .12f : .34f, .66f);
        for (int i : {0, 1}) {
            const float s = i ? 1.f : -1.f;
            to(b.shoulder[i], s * .19f, .20f, .45f); to(b.elbow[i], s * .34f, .06f, .63f); to(b.hand[i], s * .10f, .06f, .78f);
            to(b.hip[i], s * .10f, .14f, -.03f); to(b.knee[i], s * (i ? .30f : .16f), .09f, i ? -.36f : -.46f);
            to(b.foot[i], s * (i ? .24f : .24f), .07f, i ? -.76f : -.88f); to(b.toe[i], s * .38f, .05f, i ? -.86f : -.98f);
        }
    }
    return b;
}

template <class Ground, class Batch>
void mesh(const Act& a, bool west, const Light& light, bool detail, Ground ground, Batch& out) {
    if (!a.seen) return;
    Body b = body(a);
    const Vec ahead = a.ahead, right{-ahead.z, 0, ahead.x};
    const float base = a.prone > 0 ? ground(a.at.x, a.at.z) : 0;
    auto place = [&](Vec& p) {
        p = a.at + right * p.x + ahead * p.z + Vec{0, p.y, 0};
        if (a.prone > 0) p.y += (ground(p.x, p.z) - base) * a.prone; // he lies along the slope
    };
    for (auto* p : {&b.pelvis, &b.chest, &b.neck, &b.head}) place(*p);
    for (int i : {0, 1}) for (auto* p : {&b.shoulder[i], &b.elbow[i], &b.hand[i], &b.hip[i], &b.knee[i], &b.foot[i], &b.toe[i]}) place(*p);
    const Vec chestAhead = unit(cross(right, unit(b.neck - b.pelvis))) * -1.f;

    struct Cloth { Vec color; float heat; };
    auto shade = [&](const Cloth& c, Vec n) {
        if (light.thermal) return Vec{1, 1, 1} * (c.heat * (.88f + .12f * n.y));
        const Vec lit = c.color * (.52f + .12f * n.y + .46f * std::max(0.f, dot(n, light.sun)));
        return light.night ? Vec{lit.x * .42f, lit.y * .45f, lit.z * 1.f} : lit; // the blue of the game's nights
    };
    auto tri = [&](Vec p, Vec q, Vec r, Vec cp, Vec cq, Vec cr) { out.push_back({p, cp}); out.push_back({q, cq}); out.push_back({r, cr}); };
    struct Ring { Vec at; float wide, deep; };
    const int sides = detail ? 9 : 5;
    auto tube = [&](std::initializer_list<Ring> rings, Vec across, const Cloth& cloth) {
        const Ring* r = rings.begin();
        const int n = int(rings.size());
        auto edge = [&](int k, int j, Vec& p, Vec& nrm) {
            const Vec dir = unit(r[std::min(k + 1, n - 1)].at - r[std::max(k - 1, 0)].at);
            Vec u = across - dir * dot(across, dir);
            u = unit(dot(u, u) > 1e-4f ? u : cross(dir, ahead));
            const Vec v = cross(dir, u);
            const float t = 6.2831853f * j / sides, c = std::cos(t), s = std::sin(t);
            p = r[k].at + u * (c * r[k].wide) + v * (s * r[k].deep);
            nrm = unit(u * (c / std::max(.01f, r[k].wide)) + v * (s / std::max(.01f, r[k].deep)));
        };
        for (int i = 0; i + 1 < n; ++i) for (int j = 0; j < sides; ++j) {
            Vec p[4], q[4];
            edge(i, j, p[0], q[0]); edge(i, j + 1, p[1], q[1]); edge(i + 1, j + 1, p[2], q[2]); edge(i + 1, j, p[3], q[3]);
            const Vec c0 = shade(cloth, q[0]), c1 = shade(cloth, q[1]), c2 = shade(cloth, q[2]), c3 = shade(cloth, q[3]);
            tri(p[0], p[1], p[2], c0, c1, c2); tri(p[0], p[2], p[3], c0, c2, c3);
        }
    };
    const Cloth suit = west ? Cloth{light.dry ? Vec{.56f, .49f, .35f} : Vec{.31f, .34f, .20f}, .82f}
                            : Cloth{light.dry ? Vec{.42f, .37f, .25f} : Vec{.21f, .22f, .17f}, .82f};
    const Cloth vest = west ? Cloth{light.dry ? Vec{.45f, .40f, .29f} : Vec{.24f, .27f, .17f}, .70f} : Cloth{suit.color * .88f, .78f};
    const Cloth helmet = west ? Cloth{light.dry ? Vec{.50f, .47f, .35f} : Vec{.34f, .37f, .25f}, .62f} : Cloth{{.09f, .09f, .085f}, .60f};
    const Cloth skin{{.62f, .45f, .33f}, 1.f}, boot{{.12f, .10f, .08f}, .60f}, belt{{.13f, .12f, .09f}, .62f};
    // Trunk: hips, waist, ribs and shoulders.
    tube({{mix(b.pelvis, b.chest, -.22f), .02f, .02f}, {mix(b.pelvis, b.chest, -.18f), .145f, .115f}, {mix(b.pelvis, b.chest, .3f), .150f, .118f}}, right, suit);
    tube({{mix(b.pelvis, b.chest, .22f), .158f, .126f}, {mix(b.pelvis, b.chest, .38f), .158f, .126f}}, right, belt);
    tube({{mix(b.pelvis, b.chest, .34f), .152f, .122f}, {b.chest, .180f, .138f}, {mix(b.chest, b.neck, .55f), .186f, .130f}}, right, vest);
    tube({{mix(b.chest, b.neck, .5f), .188f, .118f}, {mix(b.chest, b.neck, .82f), .150f, .098f}, {b.neck, .065f, .065f}}, right, suit);
    tube({{mix(b.chest, b.neck, .9f), .058f, .058f}, {mix(b.neck, b.head, .5f), .055f, .055f}}, right, skin);
    for (int i : {0, 1}) {
        tube({{mix(b.shoulder[i], b.neck, .25f), .055f, .055f}, {b.shoulder[i], .070f, .068f}, {mix(b.shoulder[i], b.elbow[i], .6f), .056f, .056f},
              {b.elbow[i], .052f, .052f}, {mix(b.elbow[i], b.hand[i], .85f), .036f, .036f}}, right, suit);
        tube({{mix(b.elbow[i], b.hand[i], .82f), .032f, .032f}, {b.hand[i], .044f, .036f}, {b.hand[i] + unit(b.hand[i] - b.elbow[i]) * .07f, .012f, .012f}}, right, west ? vest : skin);
        tube({{mix(b.hip[i], b.pelvis, .3f), .075f, .080f}, {b.hip[i], .092f, .098f}, {mix(b.hip[i], b.knee[i], .55f), .080f, .084f}, {b.knee[i], .062f, .064f},
              {mix(b.knee[i], b.foot[i], .35f), .062f, .066f}, {mix(b.knee[i], b.foot[i], .75f), .050f, .052f}}, right, suit);
        tube({{mix(b.knee[i], b.foot[i], .62f), .054f, .056f}, {b.foot[i], .050f, .056f}, {b.foot[i] + Vec{0, -.055f, 0} * (1 - a.prone), .046f, .050f}}, right, boot);
        const Vec heel = b.foot[i] - unit(b.toe[i] - b.foot[i]) * .07f + Vec{0, -.045f, 0};
        tube({{heel, .02f, .02f}, {heel + unit(b.toe[i] - b.foot[i]) * .02f, .044f, .042f}, {b.toe[i] + Vec{0, -.045f, 0} * (1 - a.prone), .042f, .030f},
              {b.toe[i] + unit(b.toe[i] - b.foot[i]) * .03f + Vec{0, -.045f, 0} * (1 - a.prone), .015f, .012f}}, right, boot);
    }
    { // head: face in front, helmet over the rest
        const Vec look = unit(ahead + Vec{0, -.1f + .1f * a.prone, 0}), up = unit(cross(cross(look, Vec{0, 1, 0}), look));
        const Vec across = unit(cross(look, up));
        auto ball = [&](Vec at, Vec size, float low, float from, float to, const Cloth& cloth) {
            const int rows = detail ? 5 : 3, cols = detail ? 11 : 6;
            auto point = [&](int i, int j, Vec& p, Vec& n) {
                const float lat = low + (1.5707f - low) * i / rows, lon = from + (to - from) * j / cols;
                const Vec d{std::cos(lat) * std::sin(lon), std::sin(lat), std::cos(lat) * std::cos(lon)};
                p = at + across * (d.x * size.x) + up * (d.y * size.y) + look * (d.z * size.z);
                n = unit(across * (d.x / size.x) + up * (d.y / size.y) + look * (d.z / size.z));
            };
            for (int i = 0; i < rows; ++i) for (int j = 0; j < cols; ++j) {
                Vec p[4], n[4];
                point(i, j, p[0], n[0]); point(i, j + 1, p[1], n[1]); point(i + 1, j + 1, p[2], n[2]); point(i + 1, j, p[3], n[3]);
                const Vec c0 = shade(cloth, n[0]), c1 = shade(cloth, n[1]), c2 = shade(cloth, n[2]), c3 = shade(cloth, n[3]);
                tri(p[0], p[1], p[2], c0, c1, c2); tri(p[0], p[2], p[3], c0, c2, c3);
            }
        };
        constexpr float round = 6.2831853f;
        ball(b.head, {.078f, .115f, .095f}, -1.5f, 0, round, skin);
        ball(b.head + up * .02f, {.112f, .125f, .130f}, .32f, 0, round, helmet);
        ball(b.head + up * .015f, {.110f, .125f, .126f}, -.75f, .95f, round - .95f, helmet);
    }
}

void reset();
void frame();
// crew: one bit per seat. Called on the PC that owns the vehicle, and on the others from its report.
void leave(uint32_t vehicle, int unit, unsigned crew, bool burning);
// Two of the crew get out to fix a track, and climb back in after goHome.
void repair(uint32_t vehicle, int unit, unsigned crew, int side = 0);
void goHome(uint32_t vehicle);
constexpr uint32_t homeTicks = 650; // enough for both to be inside again
// What a man of the repair party looks like now. t: since they set out, back: since they were called in or -1, down: since
// he was killed or -1.
template <class Ground>
Act shown(const Man& m, float t, float back, float down, Ground ground) {
    if (down < 0) return repairing(m, t, back, ground);
    Act a = repairing(m, t - down, back < 0 ? -1.f : std::max(0.f, back - down), ground);
    // From the deck he drops beside the tank.
    const float k = smooth(down / .6f);
    const Vec out = unit(Vec{m.land.x - m.edge.x, 0, m.land.z - m.edge.z}), spot{m.land.x, 0, m.land.z};
    a.at.x += (spot.x - a.at.x) * k; a.at.z += (spot.z - a.at.z) * k;
    a.at.y += (ground(a.at.x, a.at.z) - a.at.y) * k;
    a.ahead = unit(Vec{-out.z, 0, out.x} + out * .25f);
    a.seen = a.dead = true;
    a.stride = a.run = a.work = a.air = 0;
    a.crouch *= 1 - k;
    a.prone = k;
    return a;
}
// The seat of a man in the party. They stand in it in the order of plan().
inline int seatOf(const Party& p, int man) {
    for (const int seat : {Commander, Loader, Gunner, Driver}) if (p.crew >> seat & 1 && !man--) return seat;
    return -1;
}
// Chance that a round kills a man at the track. struck: it hit his tank. from: -1 to 1, 1 = it came from his side.
// dist: metres from the burst to him. The hull stops what comes from the other side.
// Chance that one burst of a machine gun or rifle kills a man at the track. They kneel in the open and do not move.
constexpr float covered = -.12f; // from: further round than this, the hull hides them
inline float burstRisk(int weapon, float dist, float from) {
    if (from < covered) return 0;
    const float base = weapon == 62 || weapon == 66 ? .08f : weapon == 63 || weapon == 67 ? .14f : .20f; // rifles, light machine guns, mounted guns
    return base * std::clamp(200 / std::max(dist, 1.f), .2f, 2.f);
}
enum class Round { Small, Cannon, Solid, Blast, Artillery };
inline float deadly(Round r, bool struck, float from, float dist) {
    if (r == Round::Small) return 0;
    if (struck && r != Round::Artillery) {
        const float open = from > .2f ? 1.f : from < -.2f ? 0.f : .5f;
        return r == Round::Cannon ? .35f * open : open;
    }
    if (r == Round::Cannon || r == Round::Solid) return 0;
    const float sure = r == Round::Artillery ? 6.f : 3.f, none = r == Round::Artillery ? 35.f : 15.f;
    const float close = std::clamp((none - dist) / (none - sure), 0.f, 1.f);
    return close * close * (from < -.2f ? .2f : 1.f);
}
} // namespace m1::bailout

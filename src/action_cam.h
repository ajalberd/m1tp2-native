#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// The action camera: a director that cuts between the fights going on around the player.
namespace m1::action_cam {
struct Vec { float x = 0, y = 0, z = 0; };
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float length(Vec v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
inline Vec level(Vec v, Vec otherwise) { // horizontal direction
    const float n = std::hypot(v.x, v.z);
    return n > .01f ? Vec{v.x / n, 0, v.z / n} : otherwise;
}
inline Vec turned(Vec v, float degrees) {
    const float a = degrees * .01745329f, c = std::cos(a), s = std::sin(a);
    return {v.x * c - v.z * s, v.y, v.x * s + v.z * c};
}

// What there is to see. Times are in game ticks, 100 a second.
enum class Kind { Escape, Kill, Missile, Incoming, Hit, Strike, Aim, Nest, Blast, Move };
struct Rule { float worth; int fresh, hold; }; // a cue is stale after fresh ticks, the shot lasts hold ticks
inline Rule rule(Kind k) {
    switch (k) {
    case Kind::Escape:   return {115, 200, 1250};  // the crew bails out
    case Kind::Kill:     return {100, 350, 480};
    case Kind::Missile:  return {85, 60, 2000};  // until it lands
    case Kind::Incoming: return {80, 25, 420};   // a tank round is on its way to this unit
    case Kind::Hit:      return {68, 120, 360};
    case Kind::Strike:   return {64, 60, 520};
    case Kind::Aim:      return {58, 30, 560};
    case Kind::Nest:     return {50, 80, 420};
    case Kind::Blast:    return {46, 60, 380};
    case Kind::Move:     return {14, 60, 560};
    }
    return {};
}
struct Cue {
    Kind kind = Kind::Move;
    uint32_t who = 0, other = 0; // the unit to watch, and the one it deals with
    Vec at;                      // where, for a cue without a unit
    uint32_t tick = 0;
    float dist = 0;              // metres from the player
    bool own = false;            // the player's tank or platoon has a part in it
};

// Remembers what was on screen, so that the camera does not keep going back to the same tank.
class Director {
public:
    static constexpr int shortest = 220, quickest = 110; // a cut never comes sooner than quickest
    void reset() { *this = {}; }
    float score(const Cue& c, uint32_t now) const {
        const auto r = rule(c.kind);
        const int age = std::max(0, int32_t(now - c.tick));
        if (age > r.fresh) return 0;
        float s = r.worth / (1 + std::max(0.f, c.dist) / 3000);
        s *= 1 - .4f * age / r.fresh;
        if (c.own) s *= 1.25f;
        for (const auto& seen : past) {
            const int ago = int32_t(now - seen.end);
            if (!seen.used || ago > 2000) continue;
            if (c.who && seen.who == c.who && c.kind != Kind::Kill && c.kind != Kind::Escape) s *= .35f + .65f * std::max(0, ago) / 2000;
            if (seen.kind == c.kind && ago < 800) s *= .8f;
        }
        return s;
    }
    // Worth leaving the present shot for?
    bool cuts(const Cue& c, uint32_t now) const {
        const float s = score(c, now);
        if (s <= 0) return false;
        if (!running || int32_t(now - until) >= 0) return true;
        const int shown = int32_t(now - start);
        if (shown < quickest || (c.kind == kind && kind != Kind::Kill)) return false;
        return s > value * (shown < shortest ? 2.f : 1.3f);
    }
    void show(const Cue& c, uint32_t now) {
        leave(now);
        value = std::max(score(c, now), .6f * rule(c.kind).worth); // an old acquaintance is not cut short
        running = true; kind = c.kind; who = c.who; start = now;
        until = now + rule(c.kind).hold;
    }
    // The present shot gets new life: the tank it watches fired, or was hit.
    void extend(uint32_t now, int ticks) { if (int32_t(now + ticks - until) > 0) until = now + ticks; }
    void end(uint32_t now) { if (int32_t(until - now) > 0) until = now; }
    bool over(uint32_t now) const { return !running || int32_t(now - until) >= 0; }
    bool running = false;
    Kind kind = Kind::Move;
    uint32_t who = 0, start = 0, until = 0;
    float value = 0;
private:
    struct Seen { bool used = false; Kind kind = Kind::Move; uint32_t who = 0, end = 0; } past[6];
    unsigned next = 0;
    void leave(uint32_t now) {
        if (running) past[next++ % 6] = {true, kind, who, now};
        running = false;
    }
};

// dir points from the subject to what it deals with. turn is measured from there, so 0 looks it in the face and 180
// looks over its shoulder. The lens is long: a tank fills the picture from 25 m away.
enum class Angle { Shoulder, Front, Side, Wide, AirChase, AirFront, Ride, Escape, Count };
struct Setup { float turn, dist, up, ahead, zoom, drift; }; // ahead: how far past the subject it looks
inline Setup setup(Angle a) {
    switch (a) {
    case Angle::Shoulder: return {161, 22, 4.6f, 15, 1.6f, 6};
    case Angle::Front:    return {34, 25, 3.0f, 0, 2.1f, 13};
    case Angle::Side:     return {82, 27, 3.4f, 2, 2.0f, 12};
    case Angle::Wide:     return {128, 52, 12, 8, 1.6f, 14};
    case Angle::AirChase: return {158, 34, 4, 12, 1.6f, 10};
    case Angle::Escape:   return {46, 31, 3.0f, 6, 1.7f, 14}; // ahead of the men, with the tank behind them
    case Angle::AirFront: return {38, 36, -3, 0, 1.8f, 14};
    default:              return {174, 14, 1.6f, 25, 1.4f, 0};
    }
}
struct Pose { Vec eye, look; float zoom = 1; };
// t runs from 0 to 1 over the shot: the camera drifts round the subject and closes in.
inline Pose frame(Angle a, float side, Vec subject, Vec dir, float t, float lift = 0) {
    const auto s = setup(a);
    t = std::clamp(t, 0.f, 1.f);
    const float dist = s.dist * (1.06f - .14f * t) + lift * .8f;
    Vec eye = subject + turned(dir, side * (s.turn - s.drift * t)) * dist;
    eye.y += s.up + lift;
    return {eye, subject + dir * s.ahead, s.zoom};
}
// How far the picture has moved with a crew that runs from its vehicle, in metres after so many seconds.
inline float along(float seconds) {
    const float t = std::clamp((seconds - 2.5f) / 6.5f, 0.f, 1.f);
    return 24 * t * t * (3 - 2 * t);
}
// The angles to try for a cue, best first. n differs from shot to shot.
inline std::vector<Angle> angles(Kind k, bool air, unsigned n) {
    using enum Angle;
    std::vector<Angle> all;
    if (k == Kind::Missile) return {Ride};
    if (k == Kind::Escape) return {Escape, Side, Wide};
    if (air) all = {AirChase, AirFront};
    else switch (k) {
    case Kind::Aim: case Kind::Nest: all = {Shoulder, Front, Side}; break;
    case Kind::Incoming: all = {Front, Shoulder, Side}; break;
    case Kind::Kill: case Kind::Hit: all = {Front, Wide, Side}; break;
    case Kind::Blast: return {Wide, Side};
    default: all = {Side, Front, Wide, Shoulder}; break;
    }
    std::rotate(all.begin(), all.begin() + n % all.size(), all.end());
    if (!air) all.push_back(Wide);
    return all;
}

constexpr double turnUnits = 4294967296. / 6.283185307179586;
inline int32_t yaw(Vec d) { return int32_t(uint32_t(int64_t(std::atan2(-d.x, -d.z) * turnUnits))); }
inline int32_t pitch(Vec d) { return int32_t(std::atan2(d.y, std::hypot(d.x, d.z)) * turnUnits); }

void install();
void reset();                                             // a battle starts or ends
void frame();                                             // once per frame, before the picture
void toggle();                                            // the U key
bool on();
void shot(uint32_t shooter, int weapon);                  // a shell left the barrel
void escape(uint32_t vehicle, Vec run);                   // its crew bails out and runs that way
void spare(uint32_t vehicle);                              // it was given up, do not report it as a kill
void hit(uint32_t target, uint32_t shooter, int weapon, bool killed);
const char* caption(float& alpha);                        // what is on screen, or nullptr
} // namespace m1::action_cam

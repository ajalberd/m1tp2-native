#pragma once
#include "common.h"
#include "foliage_mesh.h"
#include "vehicle_trace.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

// The commander of an M1A2, standing in his cupola behind the .50 cal.
namespace m1::crewman {
using plants::Vec;
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(Vec a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline Vec unit(Vec a) { const float n = std::sqrt(dot(a, a)); return n > 1e-6f ? a * (1 / n) : Vec{0, 1, 0}; }
inline Vec mix(Vec a, Vec b, float k) { return a + (b - a) * k; }

// Axes of the cupola in the world: unit vectors, back is away from the muzzle. Everything below is in metres
// from its pivot in the turret roof. The rim of the ring is .15 m up and .35 m out.
struct Frame { Vec at, right, up, back; };
constexpr float rim = .145f;
// The turret model and its cupola, from the game's own files: 1/256 m, x right, y up, z back.
constexpr float turretMount[] = {0, 345, -89}, cupolaMount[] = {141, 225, 87};

inline Frame turned(const Frame& f, float yaw) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    return {f.at, f.right * c - f.back * s, f.up, f.right * s + f.back * c};
}
inline Frame moved(Frame f, const float (&m)[3]) {
    f.at = f.at + (f.right * m[0] + f.up * m[1] + f.back * m[2]) * (1 / 256.f);
    return f;
}
// hull: where the vehicle stands and how it lies. The yaws are relative to the hull.
inline Frame cupola(const Frame& hull, float turretYaw, float cupolaYaw) {
    Frame f = moved(turned(moved(hull, turretMount), turretYaw), cupolaMount);
    return turned(f, cupolaYaw - turretYaw);
}

// Where a vehicle of the running battle stands and how it lies.
inline Frame hullFrame(uint32_t p) {
    uint8_t m[64]{};
    reinterpret_cast<shape::BuildRotFn>(0x45918F)(mem<int>(p + 0x54), mem<int>(p + 0x50), mem<int>(p + 0x4c), m);
    auto axis = [&](int x, int y, int z) { const auto v = shape::turned(m, x, y, z); return Vec{float(v.x), float(v.y), float(v.z)}; };
    return {{mem<int>(p + 0x40) / 256.f, mem<int>(p + 0x44) / 256.f, mem<int>(p + 0x48) / 256.f},
            axis(0x100000, 0, 0), axis(0, 0x100000, 0), axis(0, 0, 0x100000)};
}

struct Pose {
    float rise = 1;  // 0 inside with the hatch shut, 1 standing in it
    float aim = 0;   // 0 hands on the rim, 1 on the gun
    float look = 0;  // head turned from the gun, radians to the right
};
struct Light { Vec sun; bool thermal = false, night = false, dry = false; };

template <class Batch>
void mesh(const Frame& f, const Pose& pose, const Light& light, bool detail, Batch& out) {
    const int sides = detail ? 12 : 7;
    auto world = [&](Vec p) { return f.at + f.right * p.x + f.up * p.y + f.back * p.z; };
    auto shade = [&](Vec color, float heat, Vec n) {
        const Vec w = f.right * n.x + f.up * n.y + f.back * n.z;
        const float lit = .50f + .12f * w.y + .46f * std::max(0.f, dot(w, light.sun));
        if (light.thermal) return Vec{1, 1, 1} * (heat * (.86f + .14f * n.y));
        return color * (lit * (light.night ? .47f : 1.f));
    };
    auto tri = [&](Vec a, Vec b, Vec c, Vec ca, Vec cb, Vec cc) {
        out.push_back({world(a), ca}); out.push_back({world(b), cb}); out.push_back({world(c), cc});
    };
    struct Cloth { Vec color; float heat; bool camo; };
    // Blotches of the pattern sit on the cloth, so they move with him.
    auto dye = [&](const Cloth& c, int a, int b) {
        if (!c.camo) return c.color;
        const unsigned h = unsigned(a * 73 + b * 151 + a * b * 37) % 11;
        const Vec tan = light.dry ? Vec{.60f, .53f, .40f} : Vec{.50f, .45f, .33f}, dark{.20f, .21f, .13f};
        return h < 3 ? mix(c.color, tan, .75f) : h < 5 ? mix(c.color, dark, .7f) : c.color;
    };
    // An elliptic tube through a row of rings, closed at both ends.
    struct Ring { Vec at; float a, b; };
    auto tube = [&](const Ring* r, int n, Vec side, const Cloth& cloth, int seed) {
        for (int i = 0; i + 1 < n; ++i) {
            auto edge = [&](int k, int j, Vec& p, Vec& nrm) {
                const Vec dir = unit(r[std::min(k + 1, n - 1)].at - r[std::max(k - 1, 0)].at);
                const Vec u = unit(side - dir * dot(side, dir)), v = cross(dir, u);
                const float t = 6.2831853f * j / sides, c = std::cos(t), s = std::sin(t);
                p = r[k].at + u * (c * r[k].a) + v * (s * r[k].b);
                const float slope = (r[std::max(k - 1, 0)].a - r[std::min(k + 1, n - 1)].a) /
                                    std::max(.01f, std::sqrt(dot(r[std::min(k + 1, n - 1)].at - r[std::max(k - 1, 0)].at,
                                                                r[std::min(k + 1, n - 1)].at - r[std::max(k - 1, 0)].at)));
                nrm = unit(u * (c / std::max(r[k].a, .01f)) + v * (s / std::max(r[k].b, .01f)));
                nrm = unit(nrm + dir * std::clamp(slope, -3.f, 3.f));
            };
            for (int j = 0; j < sides; ++j) {
                Vec p[4], q[4];
                edge(i, j, p[0], q[0]); edge(i, j + 1, p[1], q[1]); edge(i + 1, j + 1, p[2], q[2]); edge(i + 1, j, p[3], q[3]);
                Vec c[4];
                for (int k = 0; k < 4; ++k) c[k] = shade(dye(cloth, i + seed, (j / 2) % (sides / 2)), cloth.heat, q[k]);
                tri(p[0], p[1], p[2], c[0], c[1], c[2]);
                tri(p[0], p[2], p[3], c[0], c[2], c[3]);
            }
        }
    };
    // Part of an ellipsoid between two heights (-1 bottom, 1 top), turned with the head or not.
    auto ball = [&](Vec at, Vec r, float yaw, float low, float high, float from, float to, const Cloth& cloth) {
        const int rows = detail ? 6 : 4, cols = detail ? 14 : 8;
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        auto point = [&](int i, int j, Vec& p, Vec& n) {
            const float lat = std::asin(low) + (std::asin(high) - std::asin(low)) * i / rows, lon = from + (to - from) * j / cols;
            const Vec d{std::cos(lat) * std::sin(lon), std::sin(lat), -std::cos(lat) * std::cos(lon)}; // lon 0 is the front
            const Vec m = unit({d.x / r.x, d.y / r.y, d.z / r.z}), e{d.x * r.x, d.y * r.y, d.z * r.z};
            p = at + Vec{e.x * cy - e.z * sy, e.y, e.x * sy + e.z * cy};
            n = {m.x * cy - m.z * sy, m.y, m.x * sy + m.z * cy};
        };
        for (int i = 0; i < rows; ++i) for (int j = 0; j < cols; ++j) {
            Vec p[4], n[4], c[4];
            point(i, j, p[0], n[0]); point(i, j + 1, p[1], n[1]); point(i + 1, j + 1, p[2], n[2]); point(i + 1, j, p[3], n[3]);
            for (int k = 0; k < 4; ++k) c[k] = shade(dye(cloth, i, j), cloth.heat, n[k]);
            tri(p[0], p[1], p[2], c[0], c[1], c[2]);
            tri(p[0], p[2], p[3], c[0], c[2], c[3]);
        }
    };
    constexpr float whole = 3.1415927f;
    const Vec green = light.dry ? Vec{.43f, .41f, .29f} : Vec{.31f, .34f, .20f};
    const Cloth jacket{green, .80f, true}, vest{light.dry ? Vec{.45f, .40f, .29f} : Vec{.25f, .28f, .17f}, .66f, false};
    const Cloth shell{light.dry ? Vec{.50f, .47f, .35f} : Vec{.36f, .39f, .26f}, .60f, false}, rubber{{.075f, .078f, .07f}, .40f, false};
    const Cloth skin{{.62f, .45f, .33f}, 1.f, false}, glove{{.21f, .21f, .15f}, .66f, false};
    // The average of the turret roof in the game's own desert and woodland paint, before shading.
    const Cloth steel{light.dry ? Vec{.86f, .79f, .66f} : Vec{.47f, .51f, .36f}, .80f, false};
    const Cloth lens{{.17f, .20f, .21f}, .34f, false}, inside{{.035f, .038f, .032f}, .5f, false};

    // The lid leans back behind him. It folds down before the hatch is dark.
    const float rise = std::clamp(pose.rise, 0.f, 1.f), open = std::clamp(rise * 2.5f, 0.f, 1.f), lift = std::clamp((rise - .15f) / .85f, 0.f, 1.f);
    if (open <= 0) return;
    {
        const float tilt = open * 2.3f, c = std::cos(tilt), s = std::sin(tilt); // 0 lies on the ring
        const Vec hinge{0, rim + .015f, .33f};
        auto lid = [&](float x, float along, float thick) { // along: from the hinge outward
            return hinge + Vec{x, along * s + thick * c, -along * c + thick * s};
        };
        const Vec outer{0, c, s};
        for (int face : {0, 1}) for (int i = 0; i < 8; ++i) {
            auto rimPoint = [&](int k, float r, float h) {
                const float t = whole * (k + .5f) / 4;
                return lid(r * std::sin(t), .33f - r * std::cos(t), h);
            };
            const float h = face ? .045f : 0.f;
            const Vec n = face ? outer : outer * -1.f, m = shade(steel.color * (face ? 1.f : .8f), steel.heat, n);
            tri(lid(0, .33f, h), rimPoint(i, .31f, h), rimPoint(i + 1, .31f, h), m, m, m);
            if (face) {
                const Vec e = shade(steel.color * .75f, steel.heat, unit(rimPoint(i, 1, 0) - rimPoint(i, 0, 0)));
                tri(rimPoint(i, .31f, 0), rimPoint(i + 1, .31f, 0), rimPoint(i + 1, .31f, h), e, e, e);
                tri(rimPoint(i, .31f, 0), rimPoint(i + 1, .31f, h), rimPoint(i, .31f, h), e, e, e);
            } else { // padding on the inner side
                const Vec p = shade({.17f, .155f, .125f}, steel.heat, n);
                tri(lid(0, .33f, -.02f), rimPoint(i, .22f, -.02f), rimPoint(i + 1, .22f, -.02f), p, p, p);
            }
        }
        // The dark hole he stands in. The model's own ring is solid.
        const Vec hole = light.thermal ? Vec{1, 1, 1} * inside.heat : inside.color;
        for (int i = 0; i < 12; ++i) {
            auto e = [&](int k) { return Vec{.28f * std::sin(whole * k / 6), rim + .012f, .02f - .28f * std::cos(whole * k / 6)}; };
            tri({0, rim + .012f, .02f}, e(i), e(i + 1), hole, hole, hole);
        }
    }
    if (lift <= 0) return;

    const float drop = (1 - lift) * .78f, lean = .05f * pose.aim;
    auto up = [&](float x, float y, float z) { return Vec{x, y - drop, z - lean * std::max(0.f, y - rim) * 2.2f}; };
    { // chest and vest. What is below the rim is inside the tank and hidden by it.
        const Ring body[] = {{up(0, .02f, .03f), .165f, .12f}, {up(0, .14f, .03f), .17f, .125f}, {up(0, .25f, .03f), .185f, .13f},
                             {up(0, .335f, .035f), .19f, .12f}, {up(0, .385f, .04f), .15f, .095f}, {up(0, .425f, .045f), .075f, .07f}};
        tube(body, 6, {1, 0, 0}, jacket, 1);
        const Ring plate[] = {{up(0, .03f, .03f), .172f, .137f}, {up(0, .15f, .03f), .18f, .145f}, {up(0, .27f, .03f), .178f, .148f}, {up(0, .345f, .035f), .135f, .13f}};
        tube(plate, 4, {1, 0, 0}, vest, 1);
        const Ring neck[] = {{up(0, .39f, .035f), .066f, .066f}, {up(0, .47f, .02f), .058f, .062f}};
        tube(neck, 2, {1, 0, 0}, skin, 1);
        const Ring collar[] = {{up(0, .385f, .04f), .10f, .085f}, {up(0, .425f, .035f), .078f, .076f}};
        tube(collar, 2, {1, 0, 0}, jacket, 5);
        if (detail) for (int side : {-1, 1}) { // pouches
            const Ring pouch[] = {{up(side * .085f, .17f, -.115f), .001f, .001f}, {up(side * .085f, .172f, -.115f), .042f, .028f},
                                  {up(side * .085f, .245f, -.118f), .042f, .028f}, {up(side * .085f, .247f, -.118f), .001f, .001f}};
            tube(pouch, 4, {1, 0, 0}, {vest.color * .85f, vest.heat, false}, 1);
        }
    }
    for (int side : {-1, 1}) { // arms, bent at the elbow to reach the hands
        const Vec shoulder = up(side * .185f, .345f, .035f);
        const Vec rest{side * .285f, rim + .045f - drop, -.10f}, grip{.01f + side * .06f, .345f - drop, -.28f};
        const Vec hand = mix(rest, grip, pose.aim);
        constexpr float upper = .27f, fore = .25f;
        const Vec reach = hand - shoulder;
        const float d = std::clamp(std::sqrt(dot(reach, reach)), .08f, upper + fore - .005f);
        const Vec dir = unit(reach), hang = unit(Vec{side * .6f, -.62f, .5f});
        const Vec bend = unit(hang - dir * dot(hang, dir));
        const float along = (d * d + upper * upper - fore * fore) / (2 * d);
        const Vec elbow = shoulder + dir * along + bend * std::sqrt(std::max(0.f, upper * upper - along * along));
        const Vec wrist = shoulder + dir * d;
        const Vec tip = unit(wrist - elbow);
        const Ring a[] = {{shoulder + Vec{-side * .035f, .015f, 0}, .055f, .06f}, {shoulder, .068f, .072f}, {mix(shoulder, elbow, .5f), .058f, .06f},
                          {mix(shoulder, elbow, .86f), .055f, .056f}, {mix(elbow, wrist, .14f), .054f, .055f}, {mix(elbow, wrist, .45f), .047f, .047f}, {mix(elbow, wrist, .9f), .036f, .036f}};
        tube(a, 7, {0, .3f, 1}, jacket, 3 + side);
        const Ring g[] = {{wrist - tip * .035f, .032f, .032f}, {wrist + tip * .01f, .036f, .042f}, {wrist + tip * .055f, .034f, .04f}, {wrist + tip * .085f, .012f, .016f}};
        tube(g, 4, {0, 1, 0}, glove, 1);
    }
    { // helmet, face, goggles and boom microphone. `look` turns them together.
        const float look = pose.look, c = std::cos(look), s = std::sin(look);
        const Vec head = up(0, .575f, .012f);
        auto turn = [&](float x, float y, float z) { return head + Vec{x * c - z * s, y, x * s + z * c}; };
        ball(turn(0, -.012f, -.012f), {.077f, .112f, .092f}, look, -.98f, .55f, -whole, whole, skin);
        ball(turn(0, .012f, .012f), {.112f, .128f, .130f}, look, .34f, .999f, -whole, whole, shell);
        ball(turn(0, .012f, .014f), {.110f, .125f, .127f}, look, -.62f, .36f, .95f, 2 * whole - .95f, shell); // back and sides
        for (int side : {-1, 1}) ball(turn(side * .092f, -.032f, .008f), {.034f, .056f, .046f}, look, -.98f, .98f, -whole, whole, rubber);
        ball(turn(0, .024f, -.012f), {.098f, .040f, .108f}, look, -.85f, .85f, -1.2f, 1.2f, rubber);
        if (detail) {
            ball(turn(0, .024f, -.017f), {.088f, .030f, .108f}, look, -.8f, .8f, -.85f, .85f, lens);
            ball(turn(0, -.022f, -.098f), {.014f, .022f, .018f}, look, -.98f, .98f, -whole, whole, skin); // nose
            const Ring boom[] = {{turn(-.10f, -.06f, -.02f), .006f, .006f}, {turn(-.078f, -.078f, -.075f), .006f, .006f}, {turn(-.024f, -.078f, -.108f), .006f, .006f}};
            tube(boom, 3, {0, 1, 0}, rubber, 1);
            ball(turn(-.012f, -.078f, -.108f), {.018f, .011f, .012f}, look, -.98f, .98f, -whole, whole, rubber);
        }
    }
}
} // namespace m1::crewman

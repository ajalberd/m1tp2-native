#pragma once
// Refinery and airfield structures. Each piece is one mesh with its own solid boxes in the
// stock building pool, so vehicles, shells and sight lines meet it like any other building,
// and the stock damage rules decide when it is wrecked.
#include "foliage_mesh.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace m1::installations {
using plants::Vec;
enum class Kind : uint8_t { Refinery, Airfield, Station };
enum class Shape : uint8_t {
    Pave, Bund, Rack, Tank, Sphere, Drum, Column, Furnace, Flare, Exchanger,   // refinery
    Shelter, Hangar, Tower, Jet, Windsock,                                     // airfield
};
enum class Look : uint8_t { Day, Night, Thermal };

// Site coordinates in metres: u runs along the runway or the main road, v to its right.
struct Piece {
    Shape shape;
    float u, v, yaw;            // yaw in site coordinates, radians
    float w, d, h;              // length along local u, depth along local v, height
    int style = 0;
    std::vector<uint32_t> boxes{}; // records in the building pool
    bool wrecked = false;
    // Baked vertices, rebuilt when the piece or the view mode changes.
    struct Baked { std::vector<float> v; int key = -1; } baked[2]{};
};
struct Site {
    Kind kind;
    float x, z;
    int turn = 0;               // quarter turns, because stock collision boxes are axis aligned
    std::vector<Piece> pieces{};
    Vec world(float u, float v) const {
        constexpr float c[] = {1, 0, -1, 0}, s[] = {0, 1, 0, -1};
        return {x + u * c[turn] - v * s[turn], 0, z + u * s[turn] + v * c[turn]};
    }
};
inline std::vector<Site> active;    // current battle
inline constexpr int solidId = 44, hardId = 45; // building types of the solid boxes
// installations.cpp. Objects load between beginWorld and endWorld. A negative turn picks the flattest.
void beginWorld();
void endWorld();
const Site* place(Kind kind, float x, float z, int turn = -1);

inline constexpr float halfPi = 1.5707963f, runwayLength = 1200, runwayWidth = 45;

inline void layout(Site& s) {
    auto add = [&](Shape shape, float u, float v, float w, float d, float h, float yaw = 0, int style = 0) {
        s.pieces.push_back({shape, u, v, yaw, w, d, h, style});
    };
    if (s.kind == Kind::Station) { // where the wells of a field are gathered
        add(Shape::Bund, 0, -20, 92, 36, 1.5f);
        for (int i = -1; i <= 1; ++i) add(Shape::Tank, i * 28.f, -20, 20, 20, i ? 9.f : 11.f, i * 1.3f, i + 4);
        add(Shape::Exchanger, -20, 24, 20, 12, 7, 0, 0);
        for (int i = 0; i < 2; ++i) add(Shape::Drum, 8.f + 10 * i, 24, 4, 14, 4.6f, 0, i);
        add(Shape::Flare, 44, 32, 3, 3, 28);
        return;
    }
    if (s.kind == Kind::Refinery) {
        add(Shape::Pave, 62, -52, 104, 84, 0, 0, 3);
        // Tank farm. The burning distance between tanks is what a bund is for.
        add(Shape::Bund, -65, -52, 104, 84, 1.5f);
        for (int i = 0; i < 6; ++i) add(Shape::Tank, -33.f - 31 * (i % 3), i < 3 ? -30.f : -72.f, 23, 23, i % 3 == 1 ? 13.f : 11.f, i * 1.1f, i);
        // Process unit.
        add(Shape::Rack, -2, -51, 216, 6, 6);
        add(Shape::Column, 28, -34, 5.4f, 5.4f, 39, 0, 0);
        add(Shape::Column, 42, -34, 6.6f, 6.6f, 28, 0, 1);
        add(Shape::Column, 55, -34, 4, 4, 33, 0, 2);
        add(Shape::Furnace, 78, -32, 18, 11, 12);
        add(Shape::Exchanger, 32, -70, 20, 12, 10, 0, 0);
        add(Shape::Exchanger, 60, -70, 20, 12, 13, 0, 1);
        add(Shape::Tank, 92, -73, 15, 15, 8, .4f, 7);
        // Gas storage.
        for (int i = 0; i < 3; ++i) add(Shape::Sphere, -34.f - 26 * i, 36, 15, 15, 17, i * .7f, i);
        for (int i = 0; i < 4; ++i) add(Shape::Drum, -30.f - 19 * i, 70, 5, 20, 5.6f, 0, i);
        add(Shape::Flare, 98, 78, 3, 3, 46);
        return;
    }
    add(Shape::Pave, 0, 0, runwayLength, runwayWidth, 0, 0, 0);
    add(Shape::Pave, 0, 105, 1000, 18, 0, 0, 1);
    for (float u : {-491.f, 0.f, 491.f}) add(Shape::Pave, u, 59, 74, 18, 0, halfPi, 1);
    add(Shape::Pave, 0, 164, 260, 100, 0, 0, 2);
    for (float u : {-65.f, 0.f, 65.f}) add(Shape::Hangar, u, 238, 40, 44, 13, 0, u ? 1 : 0);
    add(Shape::Tower, 160, 172, 13, 13, 25);
    int k = 0;
    for (float u : {-430.f, -345.f, -260.f, 260.f, 345.f, 430.f}) {
        add(Shape::Pave, u, 137, 46, 15, 0, halfPi, 1);
        add(Shape::Shelter, u, 176, 25, 34, 9.5f, 0, k++);
    }
    add(Shape::Jet, -88, 150, 17, 11, 5, .35f, 0);
    add(Shape::Jet, -62, 152, 17, 11, 5, .35f, 0);
    add(Shape::Jet, 60, 146, 17, 11, 5, -2.9f, 1);
    add(Shape::Jet, 345, 164, 17, 11, 5, -halfPi, 0);
    add(Shape::Windsock, -150, 60, 1, 1, 7);
    for (int i = 0; i < 3; ++i) add(Shape::Drum, 196.f + 12 * i, 232, 4, 14, 4.6f, 0, i);
}

// Solid parts of a piece for the building pool, in the piece's own coordinates.
struct Box { float u, v, w, d, h; };
inline std::vector<Box> solids(const Piece& p) {
    switch (p.shape) {
        case Shape::Tank: case Shape::Sphere: { // a cross of two boxes fits a circle better than its square
            const float a = p.w * .92f, b = p.w * .5f;
            return {{0, 0, a, b, p.h}, {0, 0, b, a, p.h}};
        }
        case Shape::Shelter: return {{-p.w * .42f, 0, p.w * .16f, p.d, p.h * .6f}, {p.w * .42f, 0, p.w * .16f, p.d, p.h * .6f},
                                     {0, p.d * .46f, p.w * .7f, p.d * .08f, p.h}};
        case Shape::Hangar:  return {{-p.w * .48f, 0, p.w * .04f, p.d, p.h * .7f}, {p.w * .48f, 0, p.w * .04f, p.d, p.h * .7f},
                                     {0, p.d * .48f, p.w * .92f, p.d * .04f, p.h}};
        case Shape::Tower: return {{0, 0, 6, 6, p.h}, {0, 6, p.w, 8, 4}};
        case Shape::Jet: return {{0, 0, 9, 6, 2.6f}};
        case Shape::Furnace: case Shape::Exchanger: case Shape::Drum: case Shape::Column: case Shape::Flare:
            return {{0, 0, p.w, p.d, p.h}};
        default: return {}; // paving, pipes overhead, a low bund
    }
}
// Radius of everything the piece draws, with the pipes that run to its neighbours.
inline float reach(const Piece& p) { return std::hypot(p.w, p.d) * .5f + (p.shape == Shape::Column ? 30 : 8); }
inline bool hard(Shape s) { return s == Shape::Shelter; }
inline bool burns(Shape s) { return s == Shape::Tank || s == Shape::Sphere || s == Shape::Column; }

// The terrain triangles in metres, or size zero for flat ground.
struct Grid { float x0, z0, size; };
inline Grid grid{};

// Writes position and colour, six floats a vertex, with light baked for each face.
template <class Ground>
void bake(const Site& site, const Piece& p, std::vector<float>& out, Ground ground, bool detail, bool dry, Look look, Vec sun) {
    const float cy = std::cos(p.yaw), sy = std::sin(p.yaw);
    auto plan = [&](float a, float b) { return site.world(p.u + a * cy - b * sy, p.v + a * sy + b * cy); };
    // Rigid pieces stand on the lowest ground under them.
    float floor = 1e9f;
    for (float a : {-.5f, 0.f, .5f}) for (float b : {-.5f, 0.f, .5f}) {
        const auto q = plan(a * p.w, b * p.d);
        floor = std::min(floor, ground(q.x, q.z));
    }
    auto at = [&](Vec a) { auto q = plan(a.x, a.z); q.y = floor + a.y; return q; };
    auto draped = [&](Vec a) { auto q = plan(a.x, a.z); q.y = ground(q.x, q.z) + a.y; return q; };
    auto sub = [](Vec a, Vec b) { return Vec{a.x - b.x, a.y - b.y, a.z - b.z}; };
    auto tone = [](Vec c, float k) { return Vec{c.x * k, c.y * k, c.z * k}; };
    auto vary = [](int i, float range = .1f) { return 1 + range * (float((i * 37 + 11) % 17) / 8 - 1); };
    float heat = .26f; // thermal brightness of the part being drawn

    auto lit = [&](Vec a, Vec b, Vec c, Vec col, Vec inside, bool open) {
        const Vec e = sub(b, a), f = sub(c, a);
        Vec n{e.y * f.z - e.z * f.y, e.z * f.x - e.x * f.z, e.x * f.y - e.y * f.x};
        const float l = std::max(1e-6f, std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z));
        n = {n.x / l, n.y / l, n.z / l};
        const Vec o = sub({(a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3, (a.z + b.z + c.z) / 3}, inside);
        if (open ? n.y < 0 : n.x * o.x + n.y * o.y + n.z * o.z < 0) n = {-n.x, -n.y, -n.z};
        const float direct = std::max(0.f, n.x * sun.x + n.y * sun.y + n.z * sun.z);
        const float light = look == Look::Thermal ? .85f + .15f * n.y : .58f + .09f * n.y + .44f * direct;
        if (look == Look::Thermal) col = {heat, heat, heat};
        return tone(col, look == Look::Night ? light * .46f : light);
    };
    auto put = [&](Vec q, Vec c) { out.insert(out.end(), {q.x, q.y, q.z, c.x, c.y, c.z}); };
    auto tri = [&](Vec a, Vec b, Vec c, Vec col, Vec inside, bool open = false) {
        const auto k = lit(a, b, c, col, inside, open);
        put(a, k); put(b, k); put(c, k);
    };
    auto quad = [&](Vec a, Vec b, Vec c, Vec d, Vec col, Vec inside, bool open = false) {
        const auto k = lit(a, b, c, col, inside, open);
        for (auto q : {a, b, c, a, c, d}) put(q, k);
    };

    const Vec steel{.47f, .465f, .44f}, dark{.27f, .265f, .25f}, rust{.45f, .345f, .25f}, paint{.77f, .745f, .67f};
    const Vec concrete = dry ? Vec{.66f, .615f, .52f} : Vec{.56f, .555f, .53f};
    const Vec glass{.13f, .16f, .17f}, soot{.13f, .12f, .11f}, black{.05f, .048f, .045f}, red{.56f, .22f, .16f};

    // Box with an optional taper and a turn in plan.
    auto box = [&](float u, float v, float y0, float y1, float w, float d, Vec col, float taper = 1, float yaw = 0, float lean = 0) {
        const float c = std::cos(yaw), s = std::sin(yaw);
        Vec q[8];
        for (int i = 0; i < 8; ++i) {
            const float k = i < 4 ? 1 : taper, a = ((i + 1) & 2 ? .5f : -.5f) * w * k, b = (i & 2 ? .5f : -.5f) * d * k;
            q[i] = at({u + a * c - b * s + (i < 4 ? 0 : lean), i < 4 ? y0 : y1, v + a * s + b * c});
        }
        const Vec in = at({u + lean * .5f, (y0 + y1) * .5f, v});
        for (int i = 0; i < 4; ++i) { const int j = (i + 1) & 3; quad(q[i], q[j], q[j + 4], q[i + 4], col, in); }
        quad(q[4], q[5], q[6], q[7], col, in);
        if (y0 > .5f) quad(q[0], q[1], q[2], q[3], col, in);
    };
    // Upright cylinder or cone. The colour callback gets the face number.
    auto turned = [&](float u, float v, float y0, float y1, float r0, float r1, int seg, auto colour, bool cap = true) {
        const Vec in = at({u, (y0 + y1) * .5f, v}), top = at({u, y1, v});
        for (int i = 0; i < seg; ++i) {
            const float a = 6.2831853f * i / seg, b = 6.2831853f * (i + 1) / seg;
            const Vec l0 = at({u + std::cos(a) * r0, y0, v + std::sin(a) * r0}), h0 = at({u + std::cos(b) * r0, y0, v + std::sin(b) * r0});
            const Vec l1 = at({u + std::cos(a) * r1, y1, v + std::sin(a) * r1}), h1 = at({u + std::cos(b) * r1, y1, v + std::sin(b) * r1});
            if (r1 < .02f) { tri(l0, h0, top, colour(i), in); continue; }
            quad(l0, h0, h1, l1, colour(i), in);
            if (cap) tri(l1, h1, top, tone(colour(0), .96f), in);
        }
    };
    auto plain = [](Vec c) { return [c](int) { return c; }; };
    // Pipe or beam between two points of the piece.
    auto tube = [&](Vec a, Vec b, float r, int seg, Vec col, bool drape = false) {
        const Vec p0 = drape ? draped(a) : at(a), p1 = drape ? draped(b) : at(b);
        Vec t = sub(p1, p0);
        const float l = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
        if (l < .01f) return;
        t = {t.x / l, t.y / l, t.z / l};
        Vec s = std::abs(t.y) > .9f ? Vec{1, 0, 0} : Vec{-t.z, 0, t.x};
        const float sl = std::sqrt(s.x * s.x + s.z * s.z); s = {s.x / sl, 0, s.z / sl};
        const Vec n{s.y * t.z - s.z * t.y, s.z * t.x - s.x * t.z, s.x * t.y - s.y * t.x};
        auto rim = [&](Vec o, int i) {
            const float a = 6.2831853f * (i + .5f) / seg, c = std::cos(a) * r, k = std::sin(a) * r;
            return Vec{o.x + s.x * c + n.x * k, o.y + s.y * c + n.y * k, o.z + s.z * c + n.z * k};
        };
        const Vec in{(p0.x + p1.x) * .5f, (p0.y + p1.y) * .5f, (p0.z + p1.z) * .5f};
        for (int i = 0; i < seg; ++i) quad(rim(p0, i), rim(p0, i + 1), rim(p1, i + 1), rim(p1, i), col, in);
    };
    auto rubble = [&](int n, float w, float d, float top, Vec col) {
        for (int i = 0; i < n; ++i)
            box((float(i * 29 % 23) / 22 - .5f) * w, (float(i * 17 % 19) / 18 - .5f) * d, -.4f, top * (.3f + .7f * float(i * 13 % 11) / 10),
                1.2f + 2.f * float(i * 7 % 5) / 4, 1 + 1.6f * float(i * 5 % 7) / 6, tone(i % 3 ? col : soot, vary(i)), .6f, i * .9f, .5f);
    };
    // Gallery with a handrail round a vessel.
    auto gallery = [&](float y, float r, int seg, float from = 0, float turn = 6.2831853f) {
        for (int i = 0; i < seg; ++i) {
            const float a = from + turn * i / seg, b = from + turn * (i + 1) / seg;
            auto o = [&](float t, float k, float up) { return at({std::cos(t) * k, y + up, std::sin(t) * k}); };
            quad(o(a, r, 0), o(b, r, 0), o(b, r + 1.1f, 0), o(a, r + 1.1f, 0), dark, at({0, y - 1, 0}));
            quad(o(a, r + 1.1f, .95f), o(b, r + 1.1f, .95f), o(b, r + 1.1f, 1.1f), o(a, r + 1.1f, 1.1f), rust, at({0, y, 0}));
            tube({std::cos(a) * (r + 1.1f), y, std::sin(a) * (r + 1.1f)}, {std::cos(a) * (r + 1.1f), y + 1, std::sin(a) * (r + 1.1f)}, .05f, 3, rust);
        }
    };
    const bool gone = p.wrecked;
    const float R = p.w * .5f;

    switch (p.shape) {
    case Shape::Pave: {
        // Slabs follow the ground. The renderer lifts them clear of the terrain.
        const float step = p.style == 0 ? 20.f : p.style == 1 ? 18.f : 13.f;
        const int nu = std::max(1, int(std::lround(p.w / step))), nv = p.style < 2 ? (detail ? 3 : 1) : std::max(1, int(std::lround(p.d / step)));
        const Vec asphalt = dry ? Vec{.445f, .42f, .37f} : Vec{.36f, .36f, .355f};
        const Vec base = p.style == 0 ? asphalt : p.style == 3 ? tone(concrete, .84f) : tone(concrete, .95f);
        heat = .32f;
        auto strip = [&](float a, float b, float c, float d, Vec col, float lift) {
            const auto k = lit({0, 0, 0}, {1, 0, 0}, {0, 0, 1}, col, {0, -1, 0}, false);
            // Cut along the terrain triangles, so the ground never cuts through a slab.
            std::vector<std::vector<Vec>> parts{{plan(a, c), plan(b, c), plan(b, d), plan(a, d)}};
            for (int axis = 0; axis < 3 && grid.size > 0; ++axis) {
                auto across = [&](Vec q) {
                    const float x = (q.x - grid.x0) / grid.size, z = (q.z - grid.z0) / grid.size;
                    return axis == 0 ? x : axis == 1 ? z : x - z;
                };
                std::vector<std::vector<Vec>> cut;
                for (auto& poly : parts) {
                    float lo = 1e9f, hi = -1e9f;
                    for (auto q : poly) { lo = std::min(lo, across(q)); hi = std::max(hi, across(q)); }
                    for (int line = int(std::floor(lo)) + 1; float(line) < hi; ++line) {
                        std::vector<Vec> below, above;
                        for (size_t i = 0; i < poly.size(); ++i) {
                            const Vec p0 = poly[i], p1 = poly[(i + 1) % poly.size()];
                            const float s0 = across(p0) - line, s1 = across(p1) - line;
                            (s0 < 0 ? below : above).push_back(p0);
                            if (s0 < 0 == s1 < 0) continue;
                            const float t = s0 / (s0 - s1);
                            const Vec m{p0.x + (p1.x - p0.x) * t, 0, p0.z + (p1.z - p0.z) * t};
                            below.push_back(m); above.push_back(m);
                        }
                        cut.push_back(std::move(below));
                        poly = std::move(above);
                    }
                    cut.push_back(std::move(poly));
                }
                parts = std::move(cut);
            }
            for (auto& poly : parts) {
                for (auto& q : poly) q.y = ground(q.x, q.z) + lift;
                for (size_t i = 2; i < poly.size(); ++i) { put(poly[0], k); put(poly[i - 1], k); put(poly[i], k); }
            }
        };
        for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
            Vec col = tone(base, vary(i * 5 + j * 3, .05f));
            if (p.style == 0 && nv == 3 && j == 1) col = tone(col, .9f); // rubber and oil along the middle
            strip(p.w * (float(i) / nu - .5f), p.w * (float(i + 1) / nu - .5f), p.d * (float(j) / nv - .5f), p.d * (float(j + 1) / nv - .5f), col, .05f);
        }
        const Vec white{.80f, .77f, .69f};
        heat = .36f;
        if (p.style == 0) {
            for (float u = -p.w * .5f + 75; u < p.w * .5f - 80; u += 50) strip(u, u + 30, -.5f, .5f, white, .07f);
            for (int e : {-1, 1}) for (int i = 0; i < 8; ++i) {
                const float v = (i - 3.5f) * 4.6f, a = e * (p.w * .5f - 8), b = e * (p.w * .5f - 38);
                strip(std::min(a, b), std::max(a, b), v - .9f, v + .9f, white, .07f);
            }
            if (detail) for (float side : {-1.f, 1.f}) for (int i = 0; i < nu; ++i)
                strip(p.w * (float(i) / nu - .5f), p.w * (float(i + 1) / nu - .5f), side * 21.4f - .25f, side * 21.4f + .25f, white, .07f);
            // Filled bomb craters.
            for (int i = 0; i < 5; ++i) {
                const float u = -430.f + 205 * i + 31 * (i % 3), v = (i % 2 ? 9.f : -11.f), r = 4.5f + i % 3;
                strip(u - r, u + r, v - r * .8f, v + r * .8f, tone(dry ? Vec{.62f, .55f, .44f} : asphalt, .72f + .1f * (i % 3)), .075f);
            }
        } else if (p.style == 1) {
            for (int i = 0; i < nu; ++i) strip(p.w * (float(i) / nu - .5f), p.w * (float(i + 1) / nu - .5f), -.22f, .22f, {.66f, .55f, .25f}, .07f);
        } else if (detail) {
            for (int i = 0; i < 9; ++i) { // oil stains
                const float u = (float(i * 31 % 23) / 22 - .5f) * p.w * .8f, v = (float(i * 13 % 17) / 16 - .5f) * p.d * .8f;
                strip(u - 1.5f - i % 3, u + 1.5f + i % 3, v - 1.4f, v + 1.4f, tone(base, .72f), .065f);
            }
        }
        return;
    }
    case Shape::Bund: {
        const Vec earth = dry ? Vec{.63f, .565f, .455f} : Vec{.40f, .35f, .26f};
        for (int e = 0; e < 4; ++e) {
            const bool along = e & 1;
            const float len = along ? p.d : p.w, off = (along ? p.w : p.d) * .5f * (e < 2 ? 1 : -1);
            const int n = detail ? int(len / 10) : 3;
            auto q = [&](float t, float across, float y) { return draped(along ? Vec{off + across, y, t} : Vec{t, y, off + across}); };
            for (int i = 0; i < n; ++i) {
                const float a = len * (float(i) / n - .5f), b = len * (float(i + 1) / n - .5f);
                const Vec in = q((a + b) * .5f, 0, -2);
                quad(q(a, -2.6f, -.2f), q(b, -2.6f, -.2f), q(b, -.6f, p.h), q(a, -.6f, p.h), tone(earth, vary(i, .04f)), in);
                quad(q(a, -.6f, p.h), q(b, -.6f, p.h), q(b, .6f, p.h), q(a, .6f, p.h), tone(earth, vary(i + 3, .04f)), in);
                quad(q(a, .6f, p.h), q(b, .6f, p.h), q(b, 2.6f, -.2f), q(a, 2.6f, -.2f), tone(earth, vary(i + 5, .04f)), in);
            }
        }
        return;
    }
    case Shape::Rack: {
        const int bays = int(p.w / 12);
        const float x0 = -p.w * .5f;
        for (int i = 0; i <= bays; ++i) {
            if (!detail && i % 2) continue;
            const float u = x0 + p.w * i / bays;
            for (float v : {-p.d * .5f, p.d * .5f}) tube({u, -.5f, v}, {u, p.h + 1.6f, v}, .16f, 4, rust, true);
            tube({u, p.h - .3f, -p.d * .5f}, {u, p.h - .3f, p.d * .5f}, .14f, 4, rust, true);
            tube({u, p.h + 1.5f, -p.d * .5f}, {u, p.h + 1.5f, p.d * .5f}, .12f, 4, rust, true);
        }
        const Vec pipe[] = {paint, steel, tone(rust, 1.15f), tone(paint, .85f), {.50f, .54f, .46f}, steel};
        heat = .44f;
        for (int k = 0; k < 6; ++k) for (int i = 0; i < bays; i += 3) {
            const float a = x0 + p.w * i / bays, b = x0 + p.w * std::min(i + 3, bays) / bays, r = .2f + .09f * (k * 5 % 4);
            const float v = -p.d * .5f + .8f + (k % 3) * 2.1f, y = (k < 3 ? p.h : p.h + 1.75f) + r;
            tube({a, y, v}, {b, y, v}, r, detail ? 6 : 4, pipe[k], true);
        }
        return;
    }
    case Shape::Tank: {
        const int seg = detail ? 24 : 12, rings = detail ? 4 : 1;
        const Vec skin = tone(p.style % 3 == 1 ? Vec{.70f, .67f, .60f} : paint, vary(p.style, .05f));
        heat = p.style % 3 == 0 ? .50f : .38f;
        if (gone) {
            heat = .8f;
            for (int i = 0; i < seg; ++i) { // torn shell with a crumpled rim
                const float a = 6.2831853f * i / seg, b = 6.2831853f * (i + 1) / seg;
                auto top = [&](int k) { return p.h * (.42f + .42f * float((k % seg) * 11 % 7) / 6); };
                auto o = [&](float t, float r, float y) { return at({std::cos(t) * r, y, std::sin(t) * r}); };
                const Vec in = at({0, p.h * .3f, 0});
                quad(o(a, R, -1), o(b, R, -1), o(b, R, p.h * .35f), o(a, R, p.h * .35f), tone(i % 4 ? rust : skin, .55f * vary(i)), in);
                quad(o(a, R, p.h * .35f), o(b, R, p.h * .35f), o(b, R * .9f, top(i + 1)), o(a, R * .9f, top(i)), tone(soot, 1.3f * vary(i)), in);
                tri(o(a, R * .97f, 1.2f), o(b, R * .97f, 1.2f), at({0, 1.4f, 0}), black, at({0, 0, 0}));
            }
            return;
        }
        for (int k = 0; k < rings; ++k)
            turned(0, 0, k ? p.h * k / rings : -2.f, p.h * (k + 1) / rings, R, R, seg, [&](int i) {
                const float streak = detail && (i * 7 + p.style * 5) % 9 == 0 ? .84f : 1;
                return tone(skin, vary(i * 3 + k * 7, .035f) * streak * (k ? 1 : .95f));
            }, false);
        turned(0, 0, p.h, p.h + R * .16f, R, .01f, seg, [&](int i) { return tone(skin, .97f * vary(i, .03f)); });
        turned(0, 0, p.h - .25f, p.h + .1f, R + .16f, R + .16f, seg, plain(tone(skin, .78f)), false);
        if (!detail) return;
        // Spiral stair, vent and rim rail.
        for (int i = 0; i < 18; ++i) {
            const float a = .5f + i * .105f, y = p.h * i / 18;
            box(std::cos(a) * (R + .55f), std::sin(a) * (R + .55f), y, y + .18f, 1.2f, 1.1f, dark, 1, a);
            tube({std::cos(a) * (R + 1.05f), y, std::sin(a) * (R + 1.05f)}, {std::cos(a) * (R + 1.05f), y + 1.1f, std::sin(a) * (R + 1.05f)}, .04f, 3, rust);
        }
        for (int i = 0; i < seg; ++i) {
            const float a = 6.2831853f * i / seg, b = 6.2831853f * (i + 1) / seg;
            tube({std::cos(a) * R, p.h + 1, std::sin(a) * R}, {std::cos(b) * R, p.h + 1, std::sin(b) * R}, .04f, 3, rust);
            if (i % 2 == 0) tube({std::cos(a) * R, p.h, std::sin(a) * R}, {std::cos(a) * R, p.h + 1, std::sin(a) * R}, .04f, 3, rust);
        }
        turned(0, 0, p.h + R * .14f, p.h + R * .16f + .9f, .5f, .5f, 8, plain(steel));
        tube({-R - 5, .7f, 0}, {-R + .5f, .7f, 0}, .28f, 6, steel);
        box(-R - 3, 0, -.5f, 1.5f, .8f, .8f, red);
        return;
    }
    case Shape::Sphere: {
        const int seg = detail ? 20 : 10, rows = detail ? 10 : 5;
        const float cy0 = p.h - R;
        heat = .30f;
        for (int i = 0; i < 10; ++i) {
            const float a = .6283185f * i;
            tube({std::cos(a) * R, -1.5f, std::sin(a) * R}, {std::cos(a) * R * .98f, gone && i % 3 == 0 ? cy0 * .5f : cy0, std::sin(a) * R * .98f}, .28f, detail ? 6 : 4, gone ? soot : tone(paint, .82f));
            if (detail && !gone) tube({std::cos(a) * R, 1.2f, std::sin(a) * R}, {std::cos(a + .6283f) * R, cy0 - 1.5f, std::sin(a + .6283f) * R}, .06f, 3, steel);
        }
        if (gone) heat = .8f;
        const Vec in = at({0, cy0, 0});
        auto o = [&](int i, int k) {
            const float t = 3.1415927f * k / rows, a = 6.2831853f * i / seg, r = std::sin(t) * R;
            const float drop = gone && k < rows / 2 ? -2.5f - float((i % seg) * 7 % 5) : 0;
            return at({std::cos(a) * r, cy0 + std::cos(t) * R + drop, std::sin(a) * r});
        };
        for (int k = 0; k < rows; ++k) for (int i = 0; i < seg; ++i) {
            if (gone && k < rows / 2 - 1) continue;
            const Vec col = gone ? tone(soot, 1.4f * vary(i + k)) : tone(k == rows / 2 ? tone(paint, .8f) : paint, vary(i * 3 + k, .03f));
            quad(o(i, k), o(i + 1, k), o(i + 1, k + 1), o(i, k + 1), col, in);
        }
        if (detail && !gone) {
            for (int i = 0; i < 16; ++i) { // stair to the crown
                const float t = i / 16.f, a = -.4f, y = p.h * t, off = std::abs(y - cy0) / R, r = off < 1 ? R * std::sqrt(1 - off * off) + 1 : 1.f;
                box(std::cos(a) * r, std::sin(a) * r, p.h * t, p.h * t + .2f, 1.3f, 1, dark);
            }
            turned(0, 0, p.h - .1f, p.h + .8f, 1.6f, 1.6f, 10, plain(dark));
        }
        return;
    }
    case Shape::Drum: {
        const int seg = detail ? 12 : 8;
        const float r = R, y = p.h - r, half = p.d * .5f;
        const Vec skin = gone ? soot : p.style % 2 ? tone(paint, .92f) : paint;
        heat = gone ? .7f : .32f;
        for (float v : {-half * .55f, half * .55f}) box(0, v, -1, y - r * .4f, p.w * .8f, .7f, concrete);
        tube({0, y, -half + r * .5f}, {0, gone ? y - 1.2f : y, half - r * .5f}, r, seg, skin);
        for (int e : {-1, 1}) for (int i = 0; i < seg; ++i) { // domed ends
            const float a = 6.2831853f * (i + .5f) / seg, b = 6.2831853f * (i + 1.5f) / seg, z = e * (half - r * .5f), dy = gone && e > 0 ? -1.2f : 0;
            const Vec in = at({0, y + dy, 0});
            const Vec q0 = at({std::cos(a) * r, y + dy + std::sin(a) * r, z}), q1 = at({std::cos(b) * r, y + dy + std::sin(b) * r, z});
            const Vec q2 = at({std::cos(b) * r * .6f, y + dy + std::sin(b) * r * .6f, z + e * r * .4f}), q3 = at({std::cos(a) * r * .6f, y + dy + std::sin(a) * r * .6f, z + e * r * .4f});
            quad(q0, q1, q2, q3, skin, in);
            tri(q3, q2, at({0, y + dy, z + e * r * .5f}), skin, in);
        }
        if (detail && !gone) {
            tube({0, y + r - .1f, -half * .3f}, {0, y + r + 1.2f, -half * .3f}, .2f, 5, red);
            tube({0, y + r + .1f, -half * .7f}, {0, y + r + .1f, half * .7f}, .12f, 4, steel);
        }
        return;
    }
    case Shape::Column: {
        const int seg = detail ? 14 : 8;
        const Vec skin = p.style == 1 ? Vec{.63f, .60f, .52f} : p.style == 2 ? tone(steel, 1.18f) : Vec{.74f, .72f, .66f};
        const float top = gone ? p.h * .38f : p.h;
        heat = gone ? .85f : .62f;
        turned(0, 0, -2, 1.6f, R + .7f, R + .5f, seg, plain(concrete));
        const int rings = std::max(1, int(top / 4));
        for (int k = 0; k < rings; ++k) turned(0, 0, 1.6f + (top - 1.6f) * k / rings, 1.6f + (top - 1.6f) * (k + 1) / rings, R, R, seg,
            [&](int i) { return tone(gone ? soot : skin, vary(i * 3 + k * 5, .05f) * (k % 3 == 2 ? .93f : 1)); }, gone && k == rings - 1);
        if (gone) { // the upper part lies beside it
            for (int k = 0; k < 4; ++k) tube({R + 1 + k * 4.5f, R * .8f, -2.f - k}, {R + 5.5f + k * 4.5f, R * .7f, -3.f - k}, R * (1 - .04f * k), seg, tone(soot, 1.2f * vary(k)));
            return;
        }
        turned(0, 0, p.h, p.h + R * .7f, R, R * .35f, seg, plain(tone(skin, .95f)));
        tube({0, p.h + R * .5f, 0}, {0, p.h + R * .5f + 1.8f, 0}, .28f, 6, steel);
        // Overhead line down to the rack, then platforms and a caged ladder.
        tube({0, p.h + R * .5f + 1.8f, 0}, {-R - 1.2f, p.h + R * .5f + 1.8f, -.6f}, .28f, detail ? 6 : 4, steel);
        tube({-R - 1.2f, p.h + R * .5f + 1.8f, -.6f}, {-R - 1.2f, 6, -.6f}, .28f, detail ? 6 : 4, steel);
        tube({-R - 1.2f, 6, -.6f}, {-R - 1.2f, 6, -15}, .28f, detail ? 6 : 4, steel);
        for (float y = p.h * .28f, k = 0; y < p.h; y += p.h * .235f, ++k) {
            if (detail) gallery(y, R, 10, k * 1.3f, 4.4f);
            else turned(0, 0, y, y + .3f, R + 1, R + 1, 8, plain(dark));
        }
        if (detail) {
            for (float s : {-.3f, .3f}) tube({s, 1.6f, R + .35f}, {s, p.h, R + .35f}, .05f, 3, rust);
            for (int i = 0; i < int(p.h / 1.2f); ++i) box(0, R + .35f, 2 + i * 1.2f, 2.08f + i * 1.2f, .6f, .07f, rust);
        }
        return;
    }
    case Shape::Furnace: {
        const float half = p.w * .5f;
        heat = gone ? .7f : .72f;
        for (float a : {-half + 1, 0.f, half - 1}) for (float b : {-p.d * .5f + 1, p.d * .5f - 1}) box(a, b, -2, 2.4f, .8f, .8f, concrete);
        box(0, 0, 2.2f, gone ? 6.f : p.h - 3, p.w, p.d, gone ? soot : Vec{.60f, .53f, .43f});
        if (!gone) box(0, 0, p.h - 3, p.h, p.w, p.d, {.54f, .485f, .40f}, .62f);
        if (detail && !gone) for (int i = 0; i < 7; ++i) for (float b : {-1.f, 1.f})
            box(-half + 1.2f + i * (p.w - 2.4f) / 6, b * (p.d * .5f + .12f), 2.2f, p.h - 3, .35f, .3f, rust);
        for (float a : {-4.5f, 4.5f}) {
            const float full = 34, end = gone && a > 0 ? p.h + 4 : full;
            for (int k = 0; k < 7; ++k) {
                const float y0 = p.h - 1 + (full - p.h + 1) * k / 7, y1 = std::min(end, p.h - 1 + (full - p.h + 1) * (k + 1) / 7);
                if (y0 >= end) break;
                turned(a, 0, y0, y1, 1.35f - .06f * k, 1.29f - .06f * k, detail ? 12 : 7, plain(gone ? tone(soot, 1.3f) : k == 6 ? soot : k % 2 && k > 2 ? Vec{.60f, .30f, .22f} : Vec{.72f, .69f, .61f}), y1 >= end);
            }
        }
        if (gone) rubble(10, p.w * 1.3f, p.d * 1.6f, 2.2f, rust);
        else tube({-half, 5, 0}, {-half - 5, 5, -8}, .4f, 6, steel);
        return;
    }
    case Shape::Flare: {
        const float top = gone ? p.h * .3f : p.h;
        heat = .4f;
        box(0, 0, -2, .8f, 5, 5, concrete);
        turned(0, 0, .8f, top, .75f, .55f, detail ? 10 : 6, plain(gone ? soot : tone(steel, .95f)));
        // Lattice with three legs.
        const int bays = detail ? 11 : 5;
        for (int k = 0; k < 3; ++k) {
            const float a = 2.0943951f * k, b = 2.0943951f * (k + 1);
            auto leg = [&](float t, float y) { const float r = 3.4f - 2.3f * y / p.h; return Vec{std::cos(t) * r, y, std::sin(t) * r}; };
            for (int i = 0; i < bays; ++i) {
                const float y0 = p.h * i / bays, y1 = p.h * (i + 1) / bays;
                if (y1 > top) break;
                const Vec col = i % 4 < 2 ? Vec{.62f, .28f, .20f} : paint;
                tube(leg(a, y0), leg(a, y1), .14f, 4, col);
                tube(leg(a, y0), leg(b, y1), .07f, 3, col);
                tube(leg(a, y1), leg(b, y1), .07f, 3, col);
            }
        }
        if (!gone) turned(0, 0, p.h, p.h + 2.2f, .8f, 1, 8, plain(soot));
        return;
    }
    case Shape::Exchanger: {
        // Open steel frame with vessels on two floors.
        heat = gone ? .7f : .52f;
        const int bays = 3, floors = gone ? 1 : p.style ? 3 : 2;
        const float x0 = -p.w * .5f, z0 = p.d * .5f, step = p.h / (p.style ? 3 : 2);
        for (int i = 0; i <= bays; ++i) for (float v : {-z0, z0}) {
            const float u = x0 + p.w * i / bays;
            tube({u, -2, v}, {u + (gone ? 1.f * (i % 3 - 1) : 0), step * floors + (gone ? float(i % 3) : 0), v}, .2f, 4, gone ? soot : rust);
        }
        for (int f = 1; f <= floors; ++f) {
            const float y = step * f;
            box(0, 0, y - .25f, y, p.w, p.d, gone ? tone(soot, 1.3f) : dark, 1, 0, gone ? .8f : 0);
            if (gone) continue;
            for (float v : {-z0, z0}) tube({x0, y + 1, v}, {-x0, y + 1, v}, .05f, 3, {.62f, .52f, .24f});
            if (f == floors) for (int i = 0; i < 3; ++i) { // cooler fans
                const float u = x0 + p.w * (i + .5f) / 3;
                box(u, 0, y, y + 1.5f, p.w / 3 - .6f, p.d - 1, tone(paint, .82f));
                turned(u, 0, y + 1.5f, y + 2.2f, 2.3f, 2.5f, detail ? 12 : 8, plain(steel));
            }
        }
        for (int f = 0; f < floors; ++f) for (int i = 0; i < 2 + f % 2; ++i) {
            const float v = -z0 + 2.2f + i * (p.d - 4.4f) / (1 + f % 2);
            tube({x0 + 1.5f, step * f + 1.6f, v}, {-x0 - 1.5f, step * f + 1.6f, v}, .95f, detail ? 9 : 6, gone ? soot : tone(i % 2 ? steel : paint, .95f));
        }
        if (detail && !gone) for (int i = 0; i < 4; ++i) tube({x0 + 3 + i * 4.f, 0, -z0 + 1}, {x0 + 3 + i * 4.f, p.h, -z0 + 1}, .16f, 5, i % 2 ? steel : paint);
        if (gone) rubble(8, p.w, p.d, 2, rust);
        return;
    }
    case Shape::Shelter: case Shape::Hangar: {
        // Vaulted roof along local v, with the mouth toward the taxiway.
        const bool bunker = p.shape == Shape::Shelter;
        const int seg = detail ? 12 : 6, ribs = bunker ? 1 : detail ? 5 : 2;
        const float z0 = -p.d * .5f, z1 = p.d * .5f, thick = bunker ? 1.3f : .35f;
        const Vec skin = bunker ? concrete : p.style ? Vec{.56f, .57f, .50f} : Vec{.63f, .60f, .52f};
        heat = bunker ? .30f : .28f;
        auto arch = [&](int i, float inset, float z) {
            const float t = 3.1415927f * i / seg, c = std::cos(t), s = std::sin(t);
            const float a = (R - inset) * (c < 0 ? -1 : 1) * std::pow(std::abs(c), .62f), b = (p.h - inset) * std::pow(std::max(0.f, s), .72f);
            return Vec{a, i == 0 || i == seg ? -1.5f : b, z};
        };
        const Vec in = at({0, 1, 0});
        for (int k = 0; k < ribs; ++k) for (int i = 0; i < seg; ++i) {
            const float a = z0 + p.d * k / ribs, b = z0 + p.d * (k + 1) / ribs;
            // A bomb hole through the crown, or a hangar stripped to its frame.
            const bool hole = gone && (bunker ? i >= seg / 2 - 1 && i <= seg / 2 : (i * 5 + k * 3) % 4 != 0);
            const Vec col = tone(gone ? tone(skin, .62f) : skin, vary(i * 3 + k * 5, .045f));
            if (!hole) {
                quad(at(arch(i, 0, a)), at(arch(i + 1, 0, a)), at(arch(i + 1, 0, b)), at(arch(i, 0, b)), col, in);
                const Vec below = tone(skin, .34f);
                const Vec above = at({0, p.h * 3, 0});
                quad(at(arch(i, thick, a)), at(arch(i + 1, thick, a)), at(arch(i + 1, thick, b)), at(arch(i, thick, b)), below, above);
            } else if (bunker) {
                quad(at(arch(i, 0, a)), at(arch(i + 1, 0, a)), at(arch(i + 1, 0, a + p.d * .3f)), at(arch(i, 0, a + p.d * .3f)), col, in);
                quad(at(arch(i, 0, b - p.d * .25f)), at(arch(i + 1, 0, b - p.d * .25f)), at(arch(i + 1, 0, b)), at(arch(i, 0, b)), col, in);
            } else tube(arch(i, .2f, a), arch(i + 1, .2f, a), .16f, 3, soot);
        }
        for (int i = 0; i < seg; ++i) { // front rim and back wall
            quad(at(arch(i, 0, z0)), at(arch(i + 1, 0, z0)), at(arch(i + 1, thick, z0)), at(arch(i, thick, z0)), tone(skin, gone ? .6f : 1.05f), at({0, 1, z1}));
            tri(at(arch(i, 0, z1)), at(arch(i + 1, 0, z1)), at({0, 0, z1}), tone(skin, gone ? .5f : .95f), at({0, 1, z0}));
            tri(at(arch(i, thick, z1 - .4f)), at(arch(i + 1, thick, z1 - .4f)), at({0, 0, z1 - .4f}), tone(skin, .22f), at({0, 1, z1 + 9}));
        }
        quad(at({-R + thick, .06f, z0}), at({R - thick, .06f, z0}), at({R - thick, .06f, z1}), at({-R + thick, .06f, z1}), tone(concrete, .5f), at({0, -5, 0}));
        if (gone) { rubble(bunker ? 12 : 9, p.w * .7f, p.d * .7f, 2.4f, skin); return; }
        if (bunker) {
            // Sliding steel doors on a rail in front, open by a different amount at each shelter.
            const float open = .25f + .2f * (p.style % 4);
            for (int e : {-1, 1}) box(e * R * (.42f + .55f * open), z0 - .9f, -1, p.h * .80f, R * .86f, .7f, tone(p.style % 2 ? steel : Vec{.50f, .49f, .40f}, .95f), .94f);
            box(0, z0 - .9f, -.2f, .25f, p.w * 1.7f, 1.3f, tone(concrete, .8f));
            if (detail) for (int e : {-1, 1}) box(e * (R + 1.2f), 0, -1, 2.4f, 3.4f, p.d, dry ? Vec{.63f, .565f, .455f} : Vec{.40f, .35f, .26f}, .55f);
        } else {
            for (int e : {-1, 1}) for (int k = 0; k < 2; ++k)
                box(e * (R * .84f - k * R * .30f * (p.style ? .4f : 1)), z0 - .5f - k * .35f, -1, p.h * .66f, R * .32f, .25f, tone(p.style ? Vec{.42f, .46f, .44f} : steel, vary(k + e + 2, .06f)));
            box(0, z0 - .6f, p.h * .66f, p.h * .74f, p.w * .92f, .7f, tone(steel, .8f));
            if (detail) for (int k = 1; k < ribs; ++k) for (int i = 0; i < seg; ++i)
                tube(arch(i, -.12f, z0 + p.d * k / ribs), arch(i + 1, -.12f, z0 + p.d * k / ribs), .14f, 3, tone(skin, .8f));
            turned(0, 0, p.h - .2f, p.h + 1.1f, .7f, .7f, 7, plain(steel));
        }
        return;
    }
    case Shape::Tower: {
        const float shaft = gone ? 9.f : p.h - 6;
        heat = .30f;
        box(0, 6, -2, gone ? 2.4f : 4, p.w, 8, tone(concrete, gone ? .55f : .97f));
        box(0, 0, -2, shaft, 6, 6, tone(concrete, gone ? .6f : 1.04f), .92f);
        if (gone) { box(2, -4, -1, 3, 7, 5, tone(soot, 1.5f), .8f, .5f, 1.2f); rubble(14, 16, 14, 2.2f, concrete); return; }
        if (detail) {
            for (int i = 0; i < 4; ++i) for (int e : {-1, 1}) box(e * 2.92f, .8f, 3.5f + i * 4.f, 5 + i * 4.f, .2f, 1.1f, glass);
            for (int i = 0; i < 5; ++i) box(-5 + i * 2.5f, 10.03f, 1.4f, 2.7f, 1.4f, .15f, glass);
            for (int i = 0; i < 4; ++i) box(0, -2.93f, 3 + i * 4.f, 4.2f + i * 4.f, 1.2f, .2f, glass);
        }
        turned(0, 0, shaft, shaft + 1.2f, 3.6f, 5.4f, 8, plain(tone(concrete, .95f)));
        turned(0, 0, shaft + 1.2f, shaft + 2.2f, 5.4f, 5.4f, 8, plain(tone(paint, .98f)));
        heat = .5f;
        turned(0, 0, shaft + 2.2f, shaft + 4.8f, 4.5f, 5.3f, 8, [&](int i) { return tone(glass, vary(i, .25f)); });
        heat = .3f;
        turned(0, 0, shaft + 4.8f, shaft + 5.4f, 5.9f, 5.7f, 8, plain(tone(paint, .96f)));
        for (int i = 0; i < 8; ++i) {
            const float a = .7853982f * i;
            tube({std::cos(a) * 4.55f, shaft + 2.2f, std::sin(a) * 4.55f}, {std::cos(a) * 5.35f, shaft + 4.8f, std::sin(a) * 5.35f}, .12f, 4, paint);
        }
        tube({1.6f, shaft + 5.3f, 1}, {1.6f, shaft + 12, 1}, .09f, 4, red);
        tube({-1.8f, shaft + 5.3f, -1}, {-1.8f, shaft + 9, -1}, .06f, 3, steel);
        box(-.4f, 1.4f, shaft + 5.4f, shaft + 6.8f, 2.6f, .5f, steel, 1, .5f);
        return;
    }
    case Shape::Jet: {
        // Twin tail fighter, nose toward local +u.
        const Vec camo[] = {{.58f, .53f, .41f}, {.40f, .43f, .34f}, {.62f, .58f, .47f}};
        auto shade = [&](int i) { return gone ? tone(soot, vary(i, .3f)) : camo[(i + p.style) % 3]; };
        heat = gone ? .6f : .34f;
        const float sag = gone ? -.9f : 0;
        const Vec body[] = {{8.6f, 1.75f, .06f}, {6.6f, 1.9f, .5f}, {4, 2.05f, .8f}, {0, 2, 1.45f}, {-4, 2, 1.5f}, {-7, 2, 1.15f}};
        for (int i = 0; i < 5; ++i) {
            const Vec a = body[i], b = body[i + 1];
            auto ring = [&](Vec c, int k) {
                const float t = .7853982f * k + .3926991f;
                return at({c.x, c.y + sag + std::sin(t) * std::min(c.z, .82f), std::cos(t) * c.z});
            };
            for (int k = 0; k < 8; ++k) quad(ring(a, k), ring(a, k + 1), ring(b, k + 1), ring(b, k), shade(i + k / 3), at({(a.x + b.x) * .5f, a.y + sag, 0}));
        }
        const Vec under = at({0, -9, 0});
        for (int e : {-1, 1}) {
            auto s = [&](float a, float y, float b) { return at({a, y + sag, b * e}); };
            quad(s(2.6f, 2.1f, 1.2f), s(-1.4f, 2, 5.7f), s(-3, 2, 5.7f), s(-4.2f, 2.1f, 1.2f), shade(e + 4), under);
            tri(s(5.2f, 2.2f, .7f), s(2.4f, 2.1f, 1.3f), s(2.4f, 2.2f, .6f), shade(2), under);
            quad(s(-5.2f, 2, 1.1f), s(-7.4f, 1.9f, 3.9f), s(-8.4f, 1.9f, 3.9f), s(-7.6f, 2, 1.1f), shade(1), under);
            if (!gone || e > 0) quad(s(-3.8f, 2.6f, 1.3f), s(-6.6f, 5, 1.75f), s(-7.7f, 5, 1.75f), s(-7.3f, 2.4f, 1.3f), shade(e + 3), at({-5, 3, 0}));
            tube({-1.2f, 1.4f + sag, 1.7f * e}, {-1.2f, 0, 1.7f * e}, .1f, 4, dark);
            box(-1.2f, 1.75f * e, 0, .8f, .85f, .35f, black);
            tube({-7, 2 + sag, .75f * e}, {-7.9f, 2 + sag, .75f * e}, .55f, 7, soot);
        }
        box(5.6f, 0, 0, .6f, .6f, .25f, black);
        if (!gone) {
            const Vec g[] = {at({5.9f, 2.5f, 0}), at({4.9f, 3.05f, 0}), at({3, 2.75f, 0})};
            for (int e : {-1, 1}) { tri(g[0], g[1], at({4.6f, 2.4f, .5f * e}), glass, at({4.6f, 2, 0})); tri(g[1], g[2], at({4.6f, 2.4f, .5f * e}), glass, at({4.6f, 2, 0})); }
        }
        return;
    }
    case Shape::Windsock:
        tube({0, -1, 0}, {0, p.h, 0}, .1f, 5, paint);
        for (int i = 0; i < 4; ++i) tube({i * .9f, p.h - i * .18f, 0}, {(i + 1) * .9f, p.h - .18f * (i + 1), 0}, .42f - .07f * i, 7, i % 2 ? paint : Vec{.75f, .32f, .14f});
        return;
    }
}
} // namespace m1::installations

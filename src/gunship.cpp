#include "gunship.h"
#include "forest_cover.h"
#include "patch.h"
#include "combat_ai.h"
#include "campaign_hud.h"
#include "common.h"
#include "objectives.h"
#include "radio_chatter.h"
#include "strongpoint.h"
#include "threat.h"
#include <cstring>
#include <unordered_map>
#include <windows.h>

namespace m1::gunship {
namespace {
enum State { Holding, Hiding, Closing, Attacking, Leaving };
struct Crew {
    uint32_t prey = 0;
    Phase phase = Phase::Move;
    Point spot;
    bool masked = false, begun = false;
    float pop = 25;
    int since = 0, until = 0, seen = 0, ammo = 0, fired = 0, nextLook = 0, nextCall = 0, tick = 0;
    Point nest, watch, from;  // where the team it sets down goes and looks, and where the target was then
    float wide = 3800;        // the way round, in metres from the target
    bool reported = false;    // someone called the landing in
    int landed = 0, tries = 0, dodges = 0, looks = 0;
    int alarms = 0, side = 1, missileAt = 0, freeAt = 0, flash = -100000;
    Point mark; // where the target was at the flash
    bool told = false, tanks = false;
    int sighted = 0; // when this attack got its target in view
};
std::unordered_map<uint32_t, Crew> crews;
int lastTick = 0;
int lineLooked = -1000, contactLooked = -1000;
bool lineOpen = false, contact = false;
uint32_t dice = 0x9E3779B9u;

bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
float ground(Point p) { return threat::ground({p.x, p.z}); }
bool clear(Point a, float ha, Point b, float hb) { return threat::clear({a.x, a.z}, ha, {b.x, b.z}, hb); }
int now() { return mem<int>(addr::g_GameTicks); }
int roll(int n) { dice ^= dice << 13; dice ^= dice >> 17; dice ^= dice << 5; return int(dice % uint32_t(n)); }
uint32_t find(uint32_t id) { return id ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id) : 0; }
uint32_t data(uint32_t p) { const auto td = mem<uint32_t>(p + 0x288); return valid(td) ? td : 0; }
Point at(uint32_t p) { return {mem<int>(p + 0x40) / 256.f, mem<int>(p + 0x48) / 256.f}; }
float height(uint32_t p) { return mem<int>(p + 0x44) / 256.f; }
bool alive(uint32_t p) { const auto td = valid(p) ? data(p) : 0; return td && mem<uint8_t>(td + 0x30); }
double radians(uint32_t bam) { return int32_t(bam) * (6.283185307179586 / 4294967296.); }
uint32_t row(int w) { return 0x46AE38u + uint32_t(w) * 112u; }

struct Rack { bool missiles = false, rockets = false, gun = false; float reach = 0; int missile = -1, cannon = -1, total = 0; };
constexpr int kRockets = 50;
Rack rack(uint32_t td) {
    Rack r;
    for (int i = 0; i < 6; ++i) {
        const int w = mem<int>(td + 0x34 + 4 * i), n = mem<int>(td + 0x4c + 4 * i);
        if (w < 0 || w >= 69 || n <= 0) continue;
        r.total += n;
        const int guidance = mem<int>(row(w) + 40);
        const auto mask = mem<uint32_t>(row(w) + 32);
        if (w == kRockets) r.rockets = true;
        else if (guidance && (mask & 0x1000)) { r.missiles = true; r.missile = w; r.reach = CombatAIWeaponReach(w); }
        else if (!guidance && (mask & 0x3000)) { r.gun = true; if (r.cannon < 0 || mem<int>(row(w) + 12) > mem<int>(row(r.cannon) + 12)) r.cannon = w; }
    }
    return r;
}
// The gunner fires from the first pod that carries rockets and stops when it is empty, with the other one full.
void swapPods(uint32_t td) {
    int empty = -1;
    for (int i = 0; i < 6; ++i) {
        if (mem<int>(td + 0x34 + 4 * i) != kRockets) continue;
        auto& n = mem<int>(td + 0x4c + 4 * i);
        if (n <= 0 && empty < 0) empty = i;
        else if (n > 0 && empty >= 0) { std::swap(n, mem<int>(td + 0x4c + 4 * empty)); return; }
    }
}
bool guiding(uint32_t p) {
    for (int i = 0; i < 8; ++i) if (mem<uint32_t>(p + 0x15c + 4 * i)) return true;
    return false;
}
// The stock gunner fires only while this look (0x405CCC) meets the target. Trees and hedges count there.
bool overTrees(Point from, float high, uint32_t prey) {
    const Point to = at(prey);
    const float a[3] = {from.x, high - 2.4f, from.z}, b[3] = {to.x, height(prey) + 1.8f, to.z};
    return CoverSeesPoint(a, b, prey);
}
bool sees(uint32_t p, uint32_t prey) {
    return clear(at(p), height(p), at(prey), height(prey) + 2) && overTrees(at(p), height(p), prey);
}
// The least height above the ground that shows the target, or 0. One pass along the line of sight.
float popHeight(Point from, uint32_t target) {
    const Point prey = at(target);
    const float preyHeight = height(target);
    const float d = apart(from, prey), top = preyHeight + 2;
    const int steps = std::clamp(int(d / 70), 6, 48);
    float need = -1e9f;
    for (int i = 1; i < steps; ++i) {
        const float t = float(i) / steps;
        if (d * (1 - t) < 30 || d * t < 30) continue;
        need = std::max(need, (ground({from.x + (prey.x - from.x) * t, from.z + (prey.z - from.z) * t}) - top * t) / (1 - t));
    }
    need = std::max(kLow, need - ground(from) + 1);
    // Above a town or a tank farm, if it can get that high.
    while (need <= kHighest && (threat::building({from.x, from.z}, ground(from) + need, {prey.x, prey.z}, top) ||
                                !overTrees(from, ground(from) + need, target))) need += 5;
    return need > kHighest ? 0 : need;
}
bool inside(Point p) {
    constexpr int edge = 300 * 256;
    const int x = int(p.x * 256), z = int(p.z * 256);
    return x > mem<int>(addr::g_BattleMinX) + edge && x < mem<int>(addr::g_BattleMaxX) - edge &&
           z > mem<int>(addr::g_BattleMinZ) + edge && z < mem<int>(addr::g_BattleMaxZ) - edge;
}
template <class F> void mates(uint32_t id, uint32_t prey, F visit) {
    const int t = now();
    for (const auto& [other, c] : crews)
        if (other != id && c.prey == prey && t - c.tick < 200) if (const auto o = find(other); alive(o)) visit(o, c);
}

void enter(uint32_t id, Crew& c, Phase next) {
    if (c.phase != next) LogPrintf("[GUNSHIP] t=%d %08X %s\n", now(), id, name(next));
    c.phase = next;
    c.since = now();
    c.begun = c.told = false;
    c.sighted = 0;
}
void flares(uint32_t p) {
    reinterpret_cast<void(__cdecl*)(int, int, int, int, int)>(0x408ca0)(mem<int>(p + 0x40), mem<int>(p + 0x44), mem<int>(p + 0x48),
                                                                       mem<int>(p + 0x4c), 3);
}
// How far off it can fight: with its missiles by day, as far as it sees by night.
float sight(uint32_t p, const Rack& r) { return !r.missiles || blind(p) ? 3000.f : CombatAIDark() ? std::min(r.reach, darkReach(CombatAILowVis())) : r.reach; }
// The player attacks in this battle.
bool attacked() { return CampaignIsActive() && !objectives::planned.hold && !strongpoint::planned.friendly; }
int airDefense(uint32_t p, Point (&guns)[24]) {
    int found = 0;
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n && found < 24; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || mem<int>(o + 0x38) != 1 || !combat_ai::IsAirDefense(mem<int>(o + 0x74)) || !alive(o)) continue;
        if ((mem<uint32_t>(data(o) + 0x30) ^ mem<uint32_t>(data(p) + 0x30)) & 0xc000) guns[found++] = at(o);
    }
    return found;
}
// Nothing on the line can reach up here.
bool bold(uint32_t p) {
    if (!objectives::planned.push || !CampaignIsActive()) return false;
    if (const int t = now(); t < lineLooked || t - lineLooked >= 200) {
        Point guns[24];
        const bool was = std::exchange(lineOpen, !airDefense(p, guns));
        if (t < lineLooked || lineLooked < 0 || was != lineOpen) LogPrintf("[GUNSHIP] t=%d The line has %s\n", t, lineOpen ? "no air defense, crews press on" : "air defense");
        lineLooked = t;
    }
    return lineOpen;
}
// Where to attack from next.
void choose(uint32_t p, uint32_t id, Crew& c, uint32_t prey, const Rack& r, bool shotAt) {
    const Point me = at(p), him = at(prey);
    const float base = std::atan2(me.x - him.x, me.z - him.z), top = height(prey);
    const auto [closest, farthest] = ring(sight(p, r));
    const double front = radians(mem<uint32_t>(prey + 0x4c));
    Point guns[24];
    const int defenders = airDefense(p, guns);
    float best = -1e9f;
    for (float radius : {closest, (closest + farthest) / 2, farthest}) {
        for (float turn : {-1.5f, -1.05f, -.65f, -.3f, 0.f, .3f, .65f, 1.05f, 1.5f}) {
            Site s;
            s.turn = turn;
            const float a = base + turn;
            s.at = {him.x + std::sin(a) * radius, him.z + std::cos(a) * radius};
            if (!inside(s.at)) continue;
            s.pop = popHeight(s.at, prey);
            if (!s.pop) continue;
            s.masked = s.pop > kLow + 3;
            s.travel = apart(me, s.at);
            if (mem<int>(prey + 0x38) == 1) s.hullOff = float(std::remainder(double(a) - (front + 3.14159265358979), 6.283185307179586));
            for (int i = 0; i < defenders; ++i) s.airDefense = std::min(s.airDefense, apart(guns[i], s.at));
            mates(id, c.prey, [&](uint32_t o, const Crew& m) {
                s.fromMate = std::min({s.fromMate, apart(at(o), s.at), m.phase == Phase::Move ? apart(m.spot, s.at) : 5000.f});
                const Point there = m.phase == Phase::Move || m.phase == Phase::Land ? m.spot : at(o);
                const float other = std::abs(float(std::remainder(double(a) - std::atan2(there.x - him.x, there.z - him.z), 6.283185307179586)));
                s.cross = s.cross < 0 ? other : std::min(s.cross, other);
            });
            const float v = score(s, shotAt) - (c.phase != Phase::Move && s.travel < 400 ? 60.f : 0.f) + float(roll(24)) + (turn * float(c.side) > 0 ? 6.f : 0.f);
            if (v <= best) continue;
            best = v;
            c.spot = s.at;
            c.masked = s.masked;
            c.pop = s.pop;
        }
    }
    if (best < -1e8f) { c.spot = me; c.masked = false; c.pop = 25; } // boxed in: from where it is
    c.side = -c.side;
    LogPrintf("[GUNSHIP] t=%d %08X to a point %.0f m from %08X, %.0f m away%s\n", now(), id, apart(c.spot, him), c.prey,
              apart(c.spot, me), c.masked ? ", hidden" : "");
}
void steer(uint32_t p, uint32_t td, Point to, float above) {
    mem<int>(p + 0x8c) = int(to.x * 256);
    mem<int>(p + 0x94) = int(to.z * 256);
    mem<int>(p + 0x90) = std::max(1, int(above * 256));
    mem<int>(td + 0xd4) = 0;
}
// Turns on the spot. The stock pilot needs six seconds for 70 degrees, a gift to every gunner.
void pivot(uint32_t p, float dt) {
    const auto want = int32_t(mem<uint32_t>(p + 0x98) - mem<uint32_t>(p + 0x4c));
    if (std::abs(want) < 0x02000000) return; // 3 degrees
    const int step = int(24.f * dt * (4294967296. / 360.));
    mem<uint32_t>(p + 0x4c) += uint32_t(std::clamp(int(want), -step, step));
}
// The stock flight model takes 20 s to reach 40 m/s. This adds what a crew under fire gets out of the engines.
void push(uint32_t p, Point want, float dt) {
    constexpr float extra = 6.f; // m/s2
    float dx = want.x - mem<int>(p + 0x58) / 256.f, dz = want.z - mem<int>(p + 0x60) / 256.f;
    const float d = std::hypot(dx, dz);
    if (d < .5f || dt <= 0) return;
    const float k = std::min(1.f, extra * dt / d) * 256;
    mem<int>(p + 0x58) += int(std::lround(dx * k));
    mem<int>(p + 0x60) += int(std::lround(dz * k));
}
void push(uint32_t p, Point me, Point to, float limit, float dt) {
    const float d = std::max(apart(me, to), 1.f), v = std::min(limit, std::sqrt(5.f * d));
    push(p, {(to.x - me.x) / d * v, (to.z - me.z) / d * v}, dt);
}
// A crew that came to a halt near its point rose too late to see over its cover and gave up without a shot, see ownPoint().
// So push() does the moving there, and lift() helps him up.
void lift(uint32_t p, Point me, float above, float dt) {
    const float left = above - (height(p) - ground(me)), climb = mem<int>(p + 0x5c) / 256.f, want = std::min(left * .6f, 7.f);
    if (left > 2 && climb < want) mem<int>(p + 0x5c) += int(std::min(want - climb, 4 * dt) * 256);
}
void hover(uint32_t p, uint32_t td, Point me, Point to, float above, float limit, float dt) {
    steer(p, td, ownPoint(apart(me, to), mem<int>(p + 0x58) / 256.f, mem<int>(p + 0x60) / 256.f, radians(mem<uint32_t>(p + 0x4c))) ? me : to, above);
    push(p, me, to, limit, dt);
    lift(p, me, above, dt);
}
void facing(uint32_t p, Point prey) {
    const Point me = at(p);
    mem<uint32_t>(p + 0x98) = uint32_t(int64_t(std::atan2(double(me.x - prey.x), double(me.z - prey.z)) * (4294967296. / 6.283185307179586)));
}
// The gun of an enemy went off within the last second or so, where this crew could see it.
bool flashed(uint32_t p, uint32_t o) {
    const auto* by = threat::fired(mem<uint32_t>(o));
    return by && now() - *by < 120 && now() >= *by && apart(at(p), at(o)) < kFlash && clear(at(p), height(p) + 2, at(o), height(o) + 2);
}
// One Mi-24 of a battle brings an infantry team, the stock way: its group is at +0xa8. The stock pilot takes a loaded
// helicopter for a transport, flies it to its halt and leaves it on the ground there. So +0xec tells him it is empty.
bool aboard = false;
bool loaded(uint32_t td) { return aboard && mem<uint32_t>(td + 0xa8); }
bool level(Point s) {
    using Fn = int(__cdecl*)(int, int);
    float low = 1e9f, high = -1e9f;
    for (const Point o : {Point{0, 0}, Point{14, 0}, Point{-14, 0}, Point{0, 14}, Point{0, -14}}) {
        const int x = int((s.x + o.x) * 256), z = int((s.z + o.z) * 256);
        if (reinterpret_cast<Fn>(0x43f300)(x, z)) return false; // trees or a house
        const float h = reinterpret_cast<Fn>(0x43f080)(x, z) / 256.f;
        low = std::min(low, h);
        high = std::max(high, h);
    }
    return high - low < 4;
}
// What a man there would see, through woods and hedges too. The same check the crews spot with.
bool open(Point from, Point to, float top, uint32_t unit) {
    const float a[3] = {from.x, ground(from) + 1.8f, from.z}, b[3] = {to.x, top, to.z};
    return CoverSeesPoint(a, b, unit);
}
// The objective the player goes for next, while he attacks.
bool goal(Point& out) {
    if (!attacked()) return false;
    const int i = objectives::now.next(objectives::planned);
    if (i < 0) return false;
    out = {objectives::planned.goals[i].gx * 100.f, objectives::planned.goals[i].gz * 100.f};
    return true;
}
// How wide it can swing around the target without leaving the battle area.
float swing(Point me, Point him, Point spot) {
    const float here = std::atan2(me.x - him.x, me.z - him.z);
    const float turn = float(std::remainder(double(std::atan2(spot.x - him.x, spot.z - him.z) - here), 6.283185307179586));
    for (float wide : {3800.f, 3200.f, 2600.f}) {
        bool fits = true;
        for (int i = 0; i <= 8 && fits; ++i) fits = inside({him.x + std::sin(here + turn * i / 8) * wide, him.z + std::cos(here + turn * i / 8) * wide});
        if (fits) return wide;
    }
    return 2100;
}
// A place to land out of the target's sight, with one close by from where the team can shoot. Behind the target, or beside
// the way an attacker has to come.
bool landing(uint32_t p, Crew& c, uint32_t prey) {
    const Point me = at(p), him = at(prey);
    const float eye = height(prey) + 2, approach = std::atan2(me.x - him.x, me.z - him.z);
    const double front = radians(mem<uint32_t>(prey + 0x4c));
    Point guns[24];
    const int defenders = airDefense(p, guns);
    float best = -1e9f;
    const auto search = [&](Point watch, float top, uint32_t unit, float nearest, float farthest, float along) {
        for (float radius = nearest; radius <= farthest; radius += 100) {
            for (int step = 0; step < 32; ++step) {
                const float a = step * .19634954f;
                const Point s{watch.x + std::sin(a) * radius, watch.z + std::cos(a) * radius};
                if (!inside(s) || apart(s, him) < 1200 || !level(s) || clear(s, ground(s) + 4, him, eye)) continue;
                Drop d;
                Point nest = s;
                for (; d.walk <= 200; d.walk += 25) {
                    nest = {s.x + (watch.x - s.x) / radius * d.walk, s.z + (watch.z - s.z) / radius * d.walk};
                    if (clear(nest, ground(nest) + 1.5f, watch, top) && open(nest, watch, top, unit)) break;
                }
                bool safe = d.walk <= 200;
                for (int i = 0; i < defenders && safe; ++i) safe = apart(guns[i], s) > 3500;
                if (!safe) continue;
                d.travel = apart(me, s);
                if (unit) {
                    d.behind = float(1 - std::cos(double(a - approach)));
                    d.flank = float(1 - std::cos(double(a) - front - 3.14159265358979));
                } else d.beside = std::abs(std::sin(a - along));
                const float v = score(d) + float(roll(12));
                if (v <= best) continue;
                best = v;
                c.spot = s;
                c.nest = nest;
                c.watch = watch;
                c.masked = true;
            }
        }
    };
    Point to;
    const char* where = "on the way to the objective";
    if (goal(to) && apart(to, him) > 2600) {
        const float far_ = apart(to, him);
        const Point watch{to.x + (him.x - to.x) / far_ * 1200, to.z + (him.z - to.z) / far_ * 1200};
        search(watch, ground(watch) + 2, 0, 500, 1100, std::atan2(to.x - him.x, to.z - him.z));
    }
    if (best < -1e8f) {
        where = "around the target";
        search(him, height(prey) + 1.8f, prey, 1250, 1950, 0);
    }
    if (best < -1e8f) return false;
    c.from = him;
    c.wide = swing(me, him, c.spot);
    const float turn = std::abs(float(std::remainder(double(std::atan2(c.spot.x - him.x, c.spot.z - him.z) - approach), 6.283185307179586)));
    LogPrintf("[GUNSHIP] t=%d %08X brings a team %s: %.0f m from %08X, %.0f degrees round, %.0f m away, %.0f m on foot\n", now(),
              mem<uint32_t>(p), where, apart(c.spot, him), c.prey, turn * 57.3f, apart(c.spot, me), apart(c.spot, c.nest));
    return true;
}
void order(uint32_t group, int message, uint32_t from) {
    reinterpret_cast<void(__cdecl*)(uint32_t, int, int, uint32_t, int, int, int, int)>(0x457820)(group, message, 0, from, 0, 0, 0, 0);
}
// The men get out one after the other.
bool stillAboard(uint32_t td) {
    const auto group = find(mem<uint32_t>(td + 0xa8));
    if (!valid(group) || !data(group)) return false;
    for (int i = 0; i < 12; ++i) {
        const auto man = find(mem<uint32_t>(data(group) + 0x7c + 4 * i));
        if (alive(man) && mem<int>(man + 0x38) == 13 && mem<int>(data(man) + 0x18) == 7) return true;
    }
    return false;
}
// The team halts where it can see the target, and faces it.
void send(uint32_t td, Point to, Point prey) {
    const auto bam = uint32_t(int64_t(std::atan2(double(to.x - prey.x), double(to.z - prey.z)) * (4294967296. / 6.283185307179586)));
    const int front = 12 + int(((bam + 0x10000000u) >> 29) & 7u);
    const auto group = find(mem<uint32_t>(td + 0xa8));
    if (!valid(group) || !data(group)) return;
    for (int i = 0; i < 12; ++i) {
        const auto man = find(mem<uint32_t>(data(group) + 0x7c + 4 * i));
        if (!alive(man) || mem<int>(man + 0x38) != 13) continue;
        if (mem<int>(man + 0x28c) <= 0) std::memcpy(reinterpret_cast<void*>(man + 0x2a0), reinterpret_cast<void*>(man + 0x3a8), 44); // fire orders and all
        mem<int>(man + 0x2a0) = int((to.x + 5 * float(i % 3 - 1)) * 256);
        mem<int>(man + 0x2a4) = int((to.z + 5 * float(i / 3)) * 256);
        mem<int>(man + 0x2ac) = front;
        mem<int>(man + 0x28c) = 1;    // one point on the route,
        mem<int>(man + 0x290) = 0;
        mem<int>(man + 0x294) = 0x23; // and walk it, as the stock game does when a team gets out
        mem<int>(data(man) + 0x18) = 0;
    }
}
uint32_t flash(uint32_t p, uint32_t td) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    uint32_t best = 0;
    float nearest = kFlash;
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || mem<int>(o + 0x38) != 1 || !alive(o) || !((mem<uint32_t>(data(o) + 0x30) ^ mem<uint32_t>(td + 0x30)) & 0xc000)) continue;
        const float d = apart(at(p), at(o));
        if (d < nearest && flashed(p, o)) { best = mem<uint32_t>(o); nearest = d; }
    }
    return best;
}
// In the dark a crew makes out that something is there long before it can aim at it.
uint32_t suspect(uint32_t p, uint32_t td) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    uint32_t best = 0;
    float nearest = 3000;
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || mem<int>(o + 0x38) != 1 || !alive(o) || !((mem<uint32_t>(data(o) + 0x30) ^ mem<uint32_t>(td + 0x30)) & 0xc000)) continue;
        const float d = apart(at(p), at(o));
        if (d < nearest && clear(at(p), height(p) + 2, at(o), height(o) + 2)) { best = mem<uint32_t>(o); nearest = d; }
    }
    return best;
}
// What the ground forces have in view and reported. Without it a crew flew straight on until it saw a tank itself, at dusk
// 3 km off, in range of every Abrams. Tanks first, and not all crews at the same one.
uint32_t reported(uint32_t p, uint32_t td) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512), t = now();
    uint32_t best = 0;
    float nearest = 1e9f;
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || mem<int>(o + 0x38) != 1 || !alive(o) || !((mem<uint32_t>(data(o) + 0x30) ^ mem<uint32_t>(td + 0x30)) & 0xc000)) continue;
        const int seen = mem<int>(o + 0x148);
        if (seen <= 0 || t - seen > kReportLasts) continue;
        float d = apart(at(p), at(o));
        if (d >= kReported) continue;
        if (!(mem<uint32_t>(data(o) + 0x30) & 0x1000)) d += 800;
        mates(mem<uint32_t>(p), mem<uint32_t>(o), [&](uint32_t, const Crew&) { d += 400; });
        if (d < nearest) { best = mem<uint32_t>(o); nearest = d; }
    }
    return best;
}
// Heavy armor this crew knows about near the target: reported by its side, or in sight.
bool armorNear(uint32_t p, uint32_t td, Point spot, float reach) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512), t = now();
    const Point me = at(p);
    const float myH = height(p) + 2;
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || mem<int>(o + 0x38) != 1 || !alive(o)) continue;
        const auto od = data(o);
        if (!((mem<uint32_t>(od + 0x30) ^ mem<uint32_t>(td + 0x30)) & 0xc000)) continue;
        if (!(mem<uint32_t>(od + 0x30) & 0x1000)) continue;
        if (apart(at(o), spot) > 3000.f) continue;
        const int seen = mem<int>(o + 0x148);
        if ((seen > 0 && t - seen <= kReportLasts) ||
            (apart(me, at(o)) < reach && clear(me, myH, at(o), height(o) + 2)))
            return true;
    }
    return false;
}
void release(uint32_t p, uint32_t td, Crew& c) {
    c.prey = 0;
    c.phase = Phase::Move;
    mem<uint32_t>(p + 0x88) = mem<uint32_t>(td + 0x68) = 0;
    mem<int>(p + 0x8c) = mem<int>(p + 0x94) = 0; // the stock pilot picks a new place to search from
    mem<int>(td + 0x18) = Holding;
    mem<int>(td + 0xd4) = 0;
    mem<int>(td + 0x10) = now() - 1;
}
} // namespace

// The stock game lets a vehicle carry the infantry platoons in its table row. The Mi-24 had none there.
constexpr uint32_t kCargo = 0x479A00u + 66 * 128 + 0x68, kCargoSite = 0x41AFD8u, kCreate = 0x41D630u;
constexpr int kTeam = 97, kInfantry = 98; // 97 marks the request of a Mi-24, the men are those of 98
bool carried = false;
uint32_t __cdecl createCargo(int platoon, int x, int z, int heading, int side, int formation, int a, int b, int c, int d, int e) {
    if (platoon == kTeam) {
        if (carried || !g_cfg.realisticCombatAI) return 0;
        carried = aboard = true;
        platoon = kInfantry;
        LogPrintf("[GUNSHIP] A Mi-24 carries an infantry team\n");
    }
    return reinterpret_cast<decltype(&createCargo)>(kCreate)(platoon, x, z, heading, side, formation, a, b, c, d, e);
}
// Are their ground forces in the fight? Any combat vehicle has one of ours in view within gun range, or rounds come
// close. What our side sees of them does not count, they know nothing of that.
bool tanksMet() {
    const int t = now();
    if (contact || (t >= contactLooked && t - contactLooked < 50)) return contact;
    contactLooked = t;
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    const auto each = [&](uint32_t side, auto visit) {
        for (int i = 0; i < n; ++i) {
            const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
            if (valid(o) && mem<int>(o + 0x38) == 1 && alive(o) && (mem<uint32_t>(data(o) + 0x30) & 0xc000) == side) visit(o);
        }
    };
    each(0x4000, [&](uint32_t o) {
        if (contact || combat_ai::IsAirDefense(mem<int>(o + 0x74))) return;
        if (const auto* alarm = threat::of(mem<uint32_t>(o)); alarm && alarm->within(1000, t)) { contact = true; return; }
        each(0x8000, [&](uint32_t ours) {
            const int seen = mem<int>(ours + 0x148);
            contact |= seen > 0 && t - seen <= 1000 && apart(at(o), at(ours)) < kContact;
        });
    });
    if (contact) LogPrintf("[GUNSHIP] t=%d Their ground forces are in contact, helicopters may be called\n", t);
    return contact;
}
// The stock commander called his helicopters in the first half minute. They came in ahead of the tanks and drew all the
// fire. Now the call waits until the tanks are in the fight too.
constexpr uint32_t kOnCall = 0x42D710, kOnCallRef = 0x42E730; // set as SpawnObject makes a battery or a flight on call
void __cdecl onCall(uint32_t p) {
    const auto td = data(p);
    if (g_cfg.realisticCombatAI && td && mem<int>(td + 0x58) == 1 && (mem<uint32_t>(td + 0xc) & 0x4000)) {
        const int pid = mem<int>(td + 8);
        if (pid >= 61 && pid <= 63 && now() < kCallAnyway && !tanksMet()) mem<int>(td + 0x64) = std::max(mem<int>(td + 0x64), now() + 100);
    }
    reinterpret_cast<void(__cdecl*)(uint32_t)>(kOnCall)(p);
}
void install() {
    if (mem<uint32_t>(kOnCallRef) == kOnCall) {
        const auto to = uint32_t(reinterpret_cast<uintptr_t>(&onCall));
        WriteBytes(kOnCallRef, &to, 4);
    } else LogPrintf("[GUNSHIP] Calls on contact SKIP\n");
    if (mem<int>(kCargo) != -1 || !InstallCallVerified(kCargoSite, kCreate, reinterpret_cast<void*>(&createCargo))) {
        LogPrintf("[GUNSHIP] Infantry team SKIP\n");
        return;
    }
    WriteBytes(kCargo, &kTeam, 4);
}
void reset() {
    crews.clear();
    lastTick = 0;
    lineLooked = contactLooked = -1000;
    carried = aboard = lineOpen = contact = false;
}
bool controls(uint32_t p) {
    if (!valid(p)) return false;
    const auto it = crews.find(mem<uint32_t>(p));
    return it != crews.end() && it->second.prey && now() >= it->second.tick && now() - it->second.tick < 200;
}

bool freeHands(uint32_t p) {
    if (!controls(p)) return true;
    const auto phase = crews[mem<uint32_t>(p)].phase;
    return phase == Phase::Move || phase == Phase::Wait;
}
bool blind(uint32_t p) { return CombatAIDark() && mem<uint32_t>(p + 0x74) == 66; }
bool marked(uint32_t p, uint32_t target) {
    if (!controls(p) || !blind(p)) return false;
    const auto& c = crews[mem<uint32_t>(p)];
    const auto o = find(target); // whoever moves off after the shot is not there any more
    return c.prey == target && now() - c.flash < kFlashLasts && valid(o) && apart(at(o), c.mark) < kFlashNear;
}

void beam(int x, int y, int z, int* yaw, int* pitch) {
    for (const auto& [id, c] : crews) {
        if (!c.prey || c.phase != Phase::Guide || now() < c.tick || now() - c.tick > 200) continue;
        const auto p = find(id), prey = find(c.prey);
        if (!alive(p) || !valid(prey) || mem<int>(p + 0x40) != x || mem<int>(p + 0x44) + 0x1d4 != y || mem<int>(p + 0x48) != z) continue;
        int dir = 0, up = 0, far_ = 0;
        reinterpret_cast<void(__cdecl*)(int, int, int, int, int, int, int*, int*, int*)>(0x4064f0)(
            mem<int>(prey + 0x40), mem<int>(prey + 0x44) + 0x186, mem<int>(prey + 0x48), x, y, z, &dir, &up, &far_);
        *yaw = int(uint32_t(*yaw) + mem<uint32_t>(p + 0x78) - uint32_t(dir));
        *pitch = int(uint32_t(*pitch) + mem<uint32_t>(p + 0x7c) - uint32_t(up));
        return;
    }
}

bool blocked(uint32_t p) {
    if (!controls(p)) return false;
    const auto prey = find(crews[mem<uint32_t>(p)].prey);
    return valid(prey) && mem<int>(prey + 0x38) != 9 && mem<int>(prey + 0x38) != 14 && mem<uint32_t>(p + 0x88) == mem<uint32_t>(prey) &&
           !sees(p, prey);
}
int weapon(uint32_t p, int chosen) {
    if (!controls(p)) return chosen;
    const auto td = data(p);
    const auto& c = crews[mem<uint32_t>(p)];
    const auto prey = find(c.prey);
    if (!td || !valid(prey)) return chosen;
    if (mem<int>(td + 0x74) > 0 && mem<int>(td + 0x80) >= 0) return mem<int>(td + 0x80); // in a burst
    const Rack r = rack(td);
    const float d = std::hypot(apart(at(p), at(prey)), height(p) - height(prey));
    const bool ground = mem<int>(prey + 0x38) != 9 && mem<int>(prey + 0x38) != 14;
    if (!ground) return chosen;
    if (blocked(p)) return -1;
    if (c.phase == Phase::Run) {
        if (blind(p) && d > kDarkSight && !marked(p, c.prey)) return -1;
        if (r.gun && d < std::min(kGun, CombatAIWeaponReach(r.cannon) * 1.2f) && d > 50) return r.cannon;
        return r.rockets && d < kRocket && d > 300 ? kRockets : -1;
    }
    if (c.phase == Phase::Attack) return r.missiles && !(blind(p) && d > 1400) && d < r.reach && now() >= c.missileAt ? r.missile : -1;
    return -1;
}

void fly(uint32_t p) {
    const int t = now();
    if (t < lastTick) crews.clear(); // a new battle
    lastTick = t;
    if (!g_cfg.realisticCombatAI || !valid(p) || mem<int>(p + 0x38) != 9) return;
    const auto td = data(p);
    if (!td || !mem<uint8_t>(td + 0x30) || mem<int>(td + 0x24) == -1) return;
    const auto id = mem<uint32_t>(p);
    if (id >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff)) return;
    if (mem<int>(td + 0x18) >= Leaving) { crews.erase(id); return; }
    const auto unit = mem<uint32_t>(p + 0x74);
    if (unit < 66 || unit > 68) return; // Mi-24, Mi-28 and Ka-36. The Mi-8 carries troops.
    if (loaded(td)) mem<int>(td + 0xec) = 1;
    if (mem<int>(td + 0x28) == -1 || (mem<uint32_t>(td + 0xb4) & 2)) { // no gunner, or the engine is hit: out of reach first
        const auto it = crews.find(id);
        const auto from = it == crews.end() ? 0 : find(it->second.prey);
        if (valid(from)) {
            const Point me = at(p), him = at(from);
            const float d = std::max(apart(me, him), 1.f);
            constexpr float edge = 310;
            const Point away{std::clamp(me.x + (me.x - him.x) / d * 1800, mem<int>(addr::g_BattleMinX) / 256.f + edge, std::max(mem<int>(addr::g_BattleMaxX) / 256.f, mem<int>(addr::g_BattleMinX) / 256.f + 2 * edge) - edge),
                             std::clamp(me.z + (me.z - him.z) / d * 1800, mem<int>(addr::g_BattleMinZ) / 256.f + edge, std::max(mem<int>(addr::g_BattleMaxZ) / 256.f, mem<int>(addr::g_BattleMinZ) / 256.f + 2 * edge) - edge)};
            if (d < 4500 && apart(me, away) > 300) { // the stock pilot would turn back over the tank that hit it
                if (it->second.phase != Phase::Move) enter(id, it->second, Phase::Move);
                it->second.tick = t; // or the stock pilot and gunner take over again after two seconds
                mem<int>(td + 0x10) = t + 300;
                mem<uint32_t>(p + 0x88) = 0;
                mem<int>(td + 0x18) = Hiding;
                steer(p, td, away, kLow);
                return;
            }
        }
        if (crews.erase(id)) mem<int>(td + 0x10) = t - 1;
        return;
    }
    swapPods(td);
    const Rack r = rack(td);
    auto& c = crews[id];
    const float dt = c.tick ? std::clamp(t - c.tick, 0, 20) / 100.f : 0;
    c.tick = t;
    // In the dark a crew without a thermal sight cannot guide the missiles it has left.
    if (!r.rockets && !r.gun && (!r.missiles || (blind(p) && !guiding(p)))) {
        LogPrintf("[GUNSHIP] t=%d %08X out of ammunition, leaves\n", t, id);
        mem<int>(p + 0x8c) = mem<int>(p + 0x9c);
        mem<int>(p + 0x94) = mem<int>(p + 0xa0);
        mem<int>(td + 0x18) = Leaving;
        crews.erase(id);
        return;
    }
    auto prey = find(c.prey);
    if (c.prey && !alive(prey)) {
        LogPrintf("[GUNSHIP] t=%d %08X target %08X is finished\n", t, id, c.prey);
        release(p, td, c);
        return;
    }
    const auto* alarm = threat::of(id);
    if (!c.prey) {
        auto target = mem<uint32_t>(p + 0x88);
        // It cannot see who shoots, but the flash gives the place away.
        if (!target && alarm && alarm->within(100, t)) target = alarm->shooter;
        if (!target && loaded(td)) // the team is for what the others have found
            for (const auto& [other, m] : crews) if (other != id && m.prey && t - m.tick < 200) target = m.prey;
        if (!target && blind(p) && t >= c.nextLook) { c.nextLook = t + 50; target = flash(p, td); if (!target) target = suspect(p, td); }
        if (!target && !blind(p) && t >= c.nextLook) { c.nextLook = t + 50; target = reported(p, td); }
        prey = find(target);
        if (!target || !alive(prey) || !((mem<uint32_t>(data(prey) + 0x30) ^ mem<uint32_t>(td + 0x30)) & 0xc000)) return;
        const int type = mem<int>(prey + 0x38);
        if (type == 14) mem<uint32_t>(p + 0x88) = mem<uint32_t>(td + 0x68) = 0; // no use chasing a jet with the gun. duel() has the missiles
        if (type != 1 && type != 13) return;
        c = {.missileAt = c.missileAt, .freeAt = c.freeAt, .flash = c.flash, .mark = c.mark};
        c.prey = target;
        c.tick = c.seen = t;
        c.side = roll(2) ? 1 : -1;
        const auto [closest, farthest] = ring(sight(p, r));
        const float d = apart(at(p), at(prey));
        // An attacker who is seen from the air gets a while to act on the warning. It does not run while they are still far off.
        if (!c.freeAt && attacked() && d < kWarned) c.freeAt = t + kGrace;
        const bool may = c.freeAt ? t >= c.freeAt : !attacked();
        const float pop = may && !blind(p) && d > closest * .9f && d < std::max(farthest, sight(p, r) * .95f) ? popHeight(at(p), prey) : 0;
        const bool lands = loaded(td) && type == 1 && landing(p, c, prey);
        if (lands) enter(id, c, Phase::Land); // without cover to land behind it fights, and looks again at its next target
        else if (pop) { // in reach already: from here
            c.spot = at(p);
            c.pop = std::max(pop, 12.f);
            c.until = t;
            enter(id, c, type == 1 && r.missiles && t >= c.missileAt ? Phase::Attack : Phase::Wait);
        } else {
            choose(p, id, c, prey, r, false);
            enter(id, c, Phase::Move);
        }
    }

    const Point me = at(p), him = at(prey);
    const float range = apart(me, him);
    if (!c.freeAt && attacked() && range < kWarned) c.freeAt = t + kGrace;
    const bool dark = blind(p);
    if (dark && t % 25 < 2 && flashed(p, prey)) { c.flash = t; c.mark = him; }
    const bool guess = dark && range > kDarkSight; // it knows the place, not the target
    const Point aim = guess && c.flash > 0 ? c.mark : him;
    // Rounds that came close since the last look. Its own part of the fight decides what it does about them.
    const bool shotAt = alarm && alarm->within(30, t) && alarm->last > c.fired;
    if (shotAt) {
        c.fired = alarm->last;
        ++c.alarms;
        if (!std::exchange(c.told, true)) LogPrintf("[GUNSHIP] t=%d %08X under fire while it %s, %.0f m\n", t, id, name(c.phase), range);
    }
    mem<int>(td + 0x10) = t + 300; // the stock pilot keeps his hands off
    auto& state = mem<int>(td + 0x18);
    auto& target = mem<uint32_t>(p + 0x88);
    auto& nextShot = mem<int>(td + 8);

    if (t >= c.nextLook) {
        c.nextLook = t + 100;
        if (clear(me, height(p), him, height(prey) + 2)) c.seen = t;
        else if (c.phase != Phase::Land && t - c.seen > 9000) { // the way round to a landing is long and out of sight
            release(p, td, c);
            return;
        }
    }
    const auto breakOff = [&](bool fast) {
        flares(p);
        choose(p, id, c, prey, r, c.alarms > 0 || fast);
        c.alarms = 0;
        target = 0;
        state = Hiding;
        enter(id, c, Phase::Move);
    };
    const Point left{(him.z - me.z) / std::max(range, 1.f), -(him.x - me.x) / std::max(range, 1.f)}; // across the line of sight

    static const bool trace = GetEnvironmentVariableA("M1TP2_GUNSHIP_TRACE", nullptr, 0) != 0;
    if (trace && t % 100 < 1) {
        LogPrintf("[TRACE] t=%d %08X %s d=%.0f h=%.0f/%.0f spd=%.0f yaw=%08X want=%08X lay=%08X next=%d rel=%d sel=%d mode=%X burst=%d st=%d tgt=%X los=%d w=%d v=%.0f pop=%.0f need=%.0f vy=%.1f\n",
                  t, id, name(c.phase), range, height(p), height(p) - ground(me), mem<int>(p + 0x70) / 256.f, mem<uint32_t>(p + 0x4c), mem<uint32_t>(p + 0x98),
                  mem<uint32_t>(p + 0x78), nextShot - t, mem<int>(p + 0x144) - t, mem<int>(td + 0x80), mem<int>(td + 0x14), mem<int>(td + 0x74), state, target,
                  sees(p, prey), weapon(p, -9), std::hypot(mem<int>(p + 0x58), mem<int>(p + 0x60)) / 256.f, c.pop, popHeight(me, prey), mem<int>(p + 0x5c) / 256.f);
        for (int i = 0; i < std::clamp(mem<int>(addr::g_ObjectCount), 0, 512); ++i) {
            const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
            if (valid(o) && mem<int>(o + 0x38) == 6 && mem<uint32_t>(o + 0x158) == id)
                LogPrintf("[TRACE]   missile %.0f m from target, h=%.1f vs %.1f yaw=%08X pitch=%08X age=%d/%d spd=%d tgt=%X\n", apart(at(o), him), height(o), height(prey),
                          mem<uint32_t>(o + 0x4c), mem<uint32_t>(o + 0x50), mem<int>(o + 0x13c), mem<int>(o + 0x140), mem<int>(o + 0x70) / 256, mem<uint32_t>(o + 0x88));
        }
    }
    switch (c.phase) {
    case Phase::Move: {
        state = Hiding; // the gunner waits
        const float todo = apart(me, c.spot);
        if (todo < kThere) {
            bool mateBusy = false;
            mates(id, c.prey, [&](uint32_t, const Crew& m) { mateBusy |= m.phase == Phase::Attack || m.phase == Phase::Run; });
            c.until = t + (c.masked ? (bold(p) ? 100 + roll(200) : 250 + roll(500)) : 20 + roll(120)) + (mateBusy ? 150 : 0);
            enter(id, c, Phase::Wait);
            break;
        }
        if (t - c.since > kMoveLimit) {
            // Long enough. If it is in reach here, it attacks from here.
            const auto reach = ring(sight(p, r));
            const float pop = range > reach.x * .9f && range < reach.z ? popHeight(me, prey) : 0;
            if (!pop) { breakOff(false); break; }
            c.spot = me;
            c.pop = pop;
            c.masked = pop > kLow + 3;
            c.until = t;
            enter(id, c, Phase::Wait);
            break;
        }
        if (shotAt && t - c.since > 400 && !c.masked) {
            // Chased from one place to the next it would never shoot. The second time it turns on whoever fires.
            const auto reach = ring(sight(p, r));
            const float pop = ++c.dodges > 1 && range > kNever && range < reach.z ? popHeight(me, prey) : 0;
            if (!pop) { breakOff(true); break; }
            c.dodges = 0;
            c.spot = me;
            c.pop = pop;
            c.masked = false;
            c.until = t;
            enter(id, c, Phase::Wait);
            break;
        }
        Point way = heading(me, c.spot, him, std::max(kNever + 250, .88f * std::min(range, apart(c.spot, him))));
        const float d = std::max(apart(me, way), 1.f);
        const bool watched = c.seen > t - 200;
        const float swing = watched ? weave(t, id, std::min(.35f * d, 260.f)) : 0;
        way = {way.x + (way.z - me.z) / d * swing, way.z - (way.x - me.x) / d * swing};
        push(p, me, way, std::min(62.f, std::sqrt(5.f * todo)), dt);
        steer(p, td, hurry(me, way, todo), watched ? kLow + 6 + 6 * std::sin(t / 140.f + float(id % 7)) : kLow);
        break;
    }
    case Phase::Land: {
        state = Hiding;
        const float todo = apart(me, c.spot), up = height(p) - ground(me);
        const auto leave = [&] {
            LogPrintf("[GUNSHIP] t=%d %08X %s\n", t, id, c.landed ? "takes off" : "does not land");
            c.seen = t;
            breakOff(false); // a team still aboard may get its chance at the next target
        };
        if (!c.reported && todo < 400 && up < 40 && t >= c.nextCall) { // whoever sees it land says so
            c.nextCall = t + 100;
            c.reported = RadioTroopLanding(id);
        }
        if (c.landed) {
            steer(p, td, c.spot, .3f);
            push(p, {0, 0}, dt);
            if (t - c.landed < 1000 || (t - c.landed < 4000 && stillAboard(td))) break;
            send(td, c.nest, c.watch);
            LogPrintf("[GUNSHIP] t=%d %08X has set down its team\n", t, id);
            leave();
            break;
        }
        if (shotAt && todo > 400 && t > c.until) { // hits close together count once
            c.until = t + 500;
            flares(p);
            ++c.tries;
        }
        if (t - c.since > 50000 || c.tries > 1) { leave(); break; } // it may have found its target 9 km away
        if (todo < 25 && up < 9.14f) { // on its wheels, by the game's own measure
            c.landed = t;
            order(mem<uint32_t>(td + 0xa8), 0x3e, id);
            aboard = false;
            break;
        }
        if (apart(him, c.from) > 700 && todo > 1500) { // the target drives on
            c.from = him;
            landing(p, c, prey);
        }
        // Wide around the target first, then straight in behind the cover.
        const float there = std::atan2(c.spot.x - him.x, c.spot.z - him.z), here = std::atan2(me.x - him.x, me.z - him.z);
        const float round = std::abs(float(std::remainder(double(there - here), 6.283185307179586)));
        const Point outside{him.x + std::sin(there) * c.wide, him.z + std::cos(there) * c.wide};
        Point way = apart(c.spot, him) > c.wide * .9f ? heading(me, c.spot, him, c.wide * .8f)
                  : round > .35f ? heading(me, outside, him, std::min(range, c.wide * .92f)) : c.spot;
        if (todo > 400 && c.seen > t - 200) {
            const float d = std::max(apart(me, way), 1.f), swing = weave(t, id, std::min(.35f * d, 220.f));
            way = {way.x + (way.z - me.z) / d * swing, way.z - (way.x - me.x) / d * swing};
        }
        push(p, me, way, std::min(62.f, std::sqrt(4.f * todo)), dt);
        steer(p, td, todo < 250 ? c.spot : hurry(me, way, todo), todo < 60 ? .3f : kLow);
        break;
    }
    case Phase::Wait: {
        state = Hiding;
        steer(p, td, c.spot, c.masked ? 5.f : 12.f);
        push(p, me, c.spot, 8, dt);
        facing(p, him);
        pivot(p, dt);
        if (t < std::max(c.until, c.freeAt) && !shotAt) break;
        const bool armored = (mem<uint32_t>(data(prey) + 0x30) & 0x1000) != 0;
        c.alarms = 0;
        if (guess && t - c.flash > kFlashLasts && r.rockets) { // no flash to aim at
            if (t - c.since < 1500) break;
            if (++c.looks < 2) { breakOff(false); break; } // tries from another side
            c.looks = 0;
            c.flash = t;
            c.mark = him; // nobody gives himself away, so rockets into the area it is
        }
        const bool guns = r.rockets || r.gun;
        const bool hasMissiles = r.missiles && !guess && (!guns || mem<int>(prey + 0x38) == 1);
        const bool ready = hasMissiles && c.missileAt <= t + 200;
        const bool tanksAround = armored || armorNear(p, td, him, sight(p, r));
        c.tanks = tanksAround;
        if (runsIn(hasMissiles, ready, guns, tanksAround, roll(100))) enter(id, c, Phase::Run);
        else if (!ready) { c.until = std::max(c.missileAt, t + 100); break; } // waits in cover for the next missile
        else if (range > ring(sight(p, r)).z + 250) { breakOff(false); break; } // it drove off
        else enter(id, c, Phase::Attack);
        c.ammo = r.total;
        break;
    }
    case Phase::Attack: {
        state = Attacking;
        target = c.prey;
        if (!c.begun) { c.begun = true; c.ammo = r.total; c.pop = std::max({c.pop, popHeight(me, prey), 10.f}) + 5; }
        const bool inSight = sees(p, prey);
        if (inSight && !c.sighted) c.sighted = t;
        if (!inSight && t - c.since > 400) c.pop = std::min(c.pop + 5 * dt, kHighest + 15); // something is still in the way
        // Shot at, it slides from side to side while it lays on.
        const float slide = c.alarms ? weave(t, id, 55) : 0;
        hover(p, td, me, {c.spot.x + left.x * slide, c.spot.z + left.z * slide}, c.pop, c.alarms ? kJink : 8, dt);
        facing(p, him);
        pivot(p, dt);
        // Lays on as soon as the nose is round. The stock crew thinks it over for one to three seconds more.
        const double off = std::remainder(radians(mem<uint32_t>(p + 0x98)) - radians(mem<uint32_t>(p + 0x4c)), 6.283185307179586);
        if (std::abs(off) < .2 && t - c.since > 180 && nextShot > t + 40) nextShot = t + 40;
        if (r.total < c.ammo || guiding(p)) {
            c.missileAt = t + (bold(p) ? kBoldGap : kMissileGap);
            mem<int>(p + 0x144) = std::min(mem<int>(p + 0x144), t + 150); // the rack is busy, the gun and the rockets are not
            const int guidance = r.missile >= 0 ? mem<int>(row(r.missile) + 40) : 1;
            if (guidance == 4 || guidance == 5) breakOff(false); // the missile finds its own way
            else enter(id, c, Phase::Guide);
            break;
        }
        // Shot at before the launch: it is not worth staying for.
        if (givesWay(shotAt, bold(p), c.alarms) || (c.sighted ? t - c.sighted : t - c.since - kRise) > kAttackLimit) breakOff(shotAt);
        break;
    }
    case Phase::Guide: {
        state = Attacking;
        target = c.prey; // the missile follows what the crew holds
        nextShot = std::max(nextShot, t + 100);
        // It has to keep the target in view, but not stand still: a slow slide across, wider once it is shot at.
        const float slide = weave(t, id, c.alarms ? 55.f : 26.f);
        hover(p, td, me, {c.spot.x + left.x * slide, c.spot.z + left.z * slide}, c.pop + (c.alarms ? 9.f : 3.f) * (1 + std::sin(t / 95.f)), c.alarms ? kJink : 8, dt);
        facing(p, him);
        if (t - c.since > 60 && (!guiding(p) || t - c.since > kGuideLimit)) breakOff(false);
        break;
    }
    case Phase::Run: {
        state = Attacking;
        target = c.prey;
        if (!c.begun) { c.begun = true; c.ammo = r.total; }
        // Steady once it can fire, unless somebody shoots at it.
        const float off = range > kRocket ? weave(t, id, 300.f) : c.alarms ? weave(t, id, 160.f) : 0;
        // Told to climb he lifts the nose and hardly gets going, so he hears of the height bit by bit.
        const float high = std::clamp(range * .016f, 18.f, 45.f);
        lift(p, me, high, dt);
        push(p, me, {aim.x + left.x * off, aim.z + left.z * off}, 48, dt);
        steer(p, td, hurry(me, {aim.x + left.x * off, aim.z + left.z * off}, 900), std::min(high, std::max(height(p) - ground(me), kLow) + 1));
        if (range < kRocket && nextShot > t + 15) nextShot = t + 15;
        const float passEnd = c.tanks && r.rockets ? kPassArmor : kPassEnds;
        const bool drawsFire = shotAt && range < 2500;
        if (range < passEnd || apart(me, aim) < passEnd * .8f || drawsFire || t - c.since > kRunLimit) breakOff(drawsFire);
        break;
    }
    }
}
} // namespace m1::gunship

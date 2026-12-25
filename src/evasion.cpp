#include "evasion.h"
#include "combat_ai.h"
#include "common.h"
#include "proving_grounds.h"
#include "strongpoint.h"
#include "threat.h"
#include <unordered_map>

namespace m1::evasion {
namespace {
struct Crew {
    Act act = Act::None;
    Point spot, post;        // where it goes, and where it stood
    bool hasSpot = false, hasPost = false, answers = false, there = false;
    int looks = 0, think = 0, flip = 0, seenShot = 0, rest = 0, restAfter = 0, smokeAfter = 0;
    float side = 1, angle = 30;
};
std::unordered_map<uint32_t, Crew> crews;
struct Orders { int x, z, mode; uint32_t facing; } orders;
int lastTick = 0;
uint32_t dice = 0x2545F491u;

bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
int now() { return mem<int>(addr::g_GameTicks); }
int roll(int n) { dice ^= dice << 13; dice ^= dice >> 17; dice ^= dice << 5; return int(dice % uint32_t(n)); }
uint32_t data(uint32_t p) { const auto td = mem<uint32_t>(p + 0x288); return valid(td) ? td : 0; }
Point at(uint32_t p) { return {mem<int>(p + 0x40) / 256.f, mem<int>(p + 0x48) / 256.f}; }

// The stock driver finds his way around a hut, not through a wood or a river.
bool open(Point a, Point b) {
    constexpr int edge = 25 * 256;
    const int bx = int(b.x * 256), bz = int(b.z * 256);
    if (bx < mem<int>(addr::g_BattleMinX) + edge || bx > mem<int>(addr::g_BattleMaxX) - edge ||
        bz < mem<int>(addr::g_BattleMinZ) + edge || bz > mem<int>(addr::g_BattleMaxZ) - edge) return false;
    const auto blocked = reinterpret_cast<int(__cdecl*)(int, int)>(0x43f3c0);
    const int steps = std::max(4, int(apart(a, b) / 6));
    for (int i = 1; i <= steps; ++i)
        if (blocked(int((a.x + (b.x - a.x) * i / steps) * 256), int((a.z + (b.z - a.z) * i / steps) * 256))) return false;
    return true;
}
bool taken(uint32_t p, Point to) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (valid(o) && o != p && mem<int>(o + 0x38) == 1 && apart(at(o), to) < 18) return true;
    }
    for (const auto& [id, c] : crews)
        if (id != mem<uint32_t>(p) && c.hasSpot && c.act == Act::Cover && apart(c.spot, to) < 18) return true;
    return false;
}
// The nearest place the shooter cannot see. On an attack only what lies ahead counts.
bool cover(uint32_t p, Point me, Point threat, float threatHeight, const Point* ahead, Point& out) {
    float best = 1e9f;
    const float start = float(roll(360)) * .0174532925f;
    for (float radius : {35.f, 65.f, 100.f, kReach}) {
        for (int i = 0; i < 14; ++i) {
            const float a = start + float(i) * .44879895f;
            const Point to{me.x + std::sin(a) * radius, me.z + std::cos(a) * radius};
            if (ahead) {
                const float d = std::max(apart(me, *ahead), 1.f);
                if ((to.x - me.x) * (ahead->x - me.x) + (to.z - me.z) * (ahead->z - me.z) < .35f * radius * d) continue;
            }
            // Turning away shows the side for longer than a few metres more in reverse.
            const float cost = radius + 25 * std::abs(std::sin(std::atan2(to.x - me.x, to.z - me.z) - std::atan2(threat.x - me.x, threat.z - me.z)));
            if (cost >= best || !open(me, to) || taken(p, to) || threat::clear({threat.x, threat.z}, threatHeight, {to.x, to.z}, threat::ground({to.x, to.z}) + 2.2f)) continue;
            best = cost;
            out = to;
        }
        if (best < 1e8f) return true;
    }
    return false;
}
void go(uint32_t p, uint32_t td, Point to, int gear) {
    mem<int>(p + 0x8c) = int(to.x * 256);
    mem<int>(p + 0x94) = int(to.z * 256);
    auto& mode = mem<int>(td + 0x14);
    mode = (mode & ~0xff) | gear;
}
} // namespace

bool active() { return g_cfg.realisticCombatAI && !(range::active() && range::protectsTargets()); }
void reset() { crews.clear(); }

bool begin(uint32_t p) {
    const int t = now();
    if (t < lastTick) reset(); // a new battle
    lastTick = t;
    if (!active() || !valid(p) || mem<int>(p + 0x38) != 1) return false;
    const auto id = mem<uint32_t>(p);
    const auto* alarm = threat::of(id);
    auto it = crews.find(id);
    if (!alarm && it == crews.end()) return false;
    const auto td = data(p);
    const int unit = mem<int>(p + 0x74);
    const bool armor = (unit >= 27 && unit <= 35) || (unit >= 80 && unit <= 87) || unit == 41;
    if (!td || !armor || !mem<uint8_t>(td + 0x30) || (mem<uint32_t>(td + 0x30) & 0xc000) != 0x4000 || id == mem<uint32_t>(addr::g_PlayerVehicleId) ||
        id >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff) || mem<int>(td + 0x18) == 5 || mem<int>(td + 0x24) == -1 ||
        (mem<uint32_t>(td + 0xb4) & 3) || strongpoint::held(id)) {
        if (it != crews.end()) crews.erase(it);
        return false;
    }
    if (it == crews.end()) it = crews.emplace(id, Crew{}).first;
    auto& c = it->second;
    const Point me = at(p), goal{mem<int>(p + 0x8c) / 256.f, mem<int>(p + 0x94) / 256.f};
    const float left = apart(me, goal);
    // One that left its post for cover is still halted.
    const bool advancing = apart(c.hasPost ? c.post : me, goal) > 60 && (mem<int>(td + 0x14) & 127) != 4;
    const int since = alarm ? t - alarm->last : 1 << 30;
    const Point threat = alarm ? Point{alarm->x, alarm->z} : me;

    if (alarm && alarm->last != c.seenShot) {
        c.seenShot = alarm->last;
        c.think = std::min(c.think, t + int(id & 3) * 20); // at once, but not a whole platoon in one frame
        if (alarm->count == 1 || t - c.restAfter > 0) mem<int>(td + 8) = std::min(mem<int>(td + 8), t + 60); // the gunner looks
    }
    if (t >= c.think) {
        c.think = t + 100;
        Situation s;
        s.sinceShot = since;
        s.shots = alarm ? alarm->count : 0;
        s.hit = alarm && alarm->hit;
        s.advancing = advancing;
        const auto shooter = alarm ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(alarm->shooter) : 0;
        // A glimpse is not a fight: it has to see the shooter for three looks before it settles down to answer.
        c.looks = valid(shooter) && CombatAICanAnswer(p, shooter) ? c.looks + 1 : 0;
        s.answers = c.answers = c.looks >= (c.act == Act::None ? 1 : 3) || (c.answers && c.looks > 0);
        const bool keeps = c.act == Act::Cover && c.hasSpot && since < kQuiet && (!c.answers || !c.there);
        Act next = keeps ? Act::Cover : Act::None;
        if (!keeps && s.shots && since <= kNerve) {
            s.cover = false;
            if (!s.answers && (!advancing || s.shots > 1) && t >= c.restAfter && valid(shooter)) {
                s.cover = cover(p, me, threat, mem<int>(shooter + 0x44) / 256.f + 2.5f, advancing ? &goal : nullptr, c.spot);
                if (!s.cover) c.restAfter = t + 800; // no use looking every second
            }
            next = decide(s);
            if (next == Act::Cover) { c.hasSpot = true; c.there = false; c.rest = 0; }
        }
        if (next == Act::Shift && c.act != Act::Shift) c.hasSpot = false;
        if ((next == Act::Cover || next == Act::Shift) && !advancing && !c.hasPost) { c.post = me; c.hasPost = true; }
        if (next != c.act)
            LogPrintf("[EVADE] t=%d %08X unit=%d %s: %d rounds, last %.1f s ago from %.0f m, %s, %s\n", t, id, unit, name(next), s.shots,
                      std::min(since, 99999) / 100., apart(me, threat), s.answers ? "can answer" : "cannot answer", advancing ? "advancing" : "halted");
        c.act = next;
        if (!s.answers && next != Act::None && since < 200 && t >= c.smokeAfter) {
            c.smokeAfter = t + 3000;
            if (roll(100) < (s.hit ? 70 : 45)) CombatAISmoke(p);
        }
    }

    orders = {mem<int>(p + 0x8c), mem<int>(p + 0x94), mem<int>(td + 0x14), mem<uint32_t>(p + 0x98)};
    const auto face = [&](Point to) {
        mem<uint32_t>(p + 0x98) = uint32_t(int64_t(std::atan2(double(me.x - to.x), double(me.z - to.z)) * (4294967296. / 6.283185307179586)));
    };
    // A crew that can answer keeps its halts to fire.
    const bool firing = (mem<int>(td + 0x14) & 0x80) || mem<int>(td + 0xe4) > t;
    switch (c.act) {
    case Act::None:
        if (c.hasPost && !advancing) { // back to where it was told to stand
            if (apart(me, c.post) < 12) c.hasPost = false;
            else if (!firing) { go(p, td, c.post, 2); return true; }
        }
        if (advancing) c.hasPost = false;
        return false;
    case Act::Weave: {
        if (firing && c.answers) return false;
        if (t >= c.flip) {
            c.flip = t + 220 + roll(230);
            c.side = -c.side;
            c.angle = (c.answers ? 14.f : 26.f) + float(roll(14));
        }
        Point to = leg(me, goal, c.side * c.angle, std::min(70.f, left));
        if (!open(me, to)) {
            c.side = -c.side;
            to = leg(me, goal, c.side * c.angle, std::min(70.f, left));
            if (!open(me, to)) return false; // the stock way
        }
        go(p, td, to, 3);
        return true;
    }
    case Act::Cover:
        if (!c.there && apart(me, c.spot) < 10) {
            c.there = true;
            c.rest = t + 500 + roll(500);
        }
        if (c.there && advancing && t > c.rest) { // on an attack it only takes breath there
            c.act = Act::Weave;
            c.hasSpot = false;
            c.restAfter = t + 3000;
            return false;
        }
        if (c.there) { go(p, td, me, 0); face(threat); }
        else go(p, td, c.spot, 3);
        return true;
    case Act::Shift:
        if (firing && c.answers) return false;
        if (!c.hasSpot || apart(me, c.spot) < 10) {
            if (c.hasSpot && c.answers) { c.act = Act::None; c.hasSpot = false; c.hasPost = false; return false; } // shoots from here
            const float d = std::max(apart(me, threat), 1.f);
            c.hasSpot = false;
            for (int i = 0; i < 4 && !c.hasSpot; ++i) {
                c.side = -c.side;
                const float across = c.side * float(28 + roll(25)), back = float(roll(30)) - 5;
                const Point to{me.x + (threat.z - me.z) / d * across - (threat.x - me.x) / d * back,
                               me.z - (threat.x - me.x) / d * across - (threat.z - me.z) / d * back};
                if (c.hasPost && apart(to, c.post) > 90) continue;
                if (open(me, to) && !taken(p, to)) { c.spot = to; c.hasSpot = true; }
            }
            if (!c.hasSpot) return false;
        }
        go(p, td, c.spot, 3);
        return true;
    }
    return false;
}

void end(uint32_t p) {
    const auto td = data(p);
    mem<int>(p + 0x8c) = orders.x;
    mem<int>(p + 0x94) = orders.z;
    mem<int>(td + 0x14) = orders.mode;
    mem<uint32_t>(p + 0x98) = orders.facing;
}
} // namespace m1::evasion

#include "evasion.h"
#include "combat_ai.h"
#include "campaign_hud.h"
#include "common.h"
#include "objectives.h"
#include "overlay_ui.h"
#include "proving_grounds.h"
#include "strongpoint.h"
#include "threat.h"
#include <unordered_map>
#include <vector>

namespace m1::evasion {
namespace {
struct Crew {
    Act act = Act::None;
    Point spot, post;        // where it goes, and where it stood
    Point from, foe;         // the player's driver: where this leg began, and the middle of those who fire
    bool back = false;       // the player's driver: reversing
    bool rush = false, hasSpot = false, hasPost = false, answers = false, there = false;
    int looks = 0, think = 0, arrived = 0, flip = 0, seenShot = 0, rest = 0, restAfter = 0, smokeAfter = 0, screenAfter = 0;
    float side = 1, angle = 30;
};
std::unordered_map<uint32_t, Crew> crews;
struct Orders { int x, z, mode, pause; uint32_t facing; } orders;
uint32_t autoId = 0; // the player's tank while its driver has it
struct Far { // the enemies it halts for, far off
    bool holds = false, anyway = false; // anyway: the player pressed A again
    int look = 0, seen = 0, told = 0;
    Point to;
} farOff;
struct Threat { Point at; float height; };
int lastTick = 0;
uint32_t dice = 0x2545F491u;

bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
int now() { return mem<int>(addr::g_GameTicks); }
int roll(int n) { dice ^= dice << 13; dice ^= dice >> 17; dice ^= dice << 5; return int(dice % uint32_t(n)); }
uint32_t data(uint32_t p) { const auto td = mem<uint32_t>(p + 0x288); return valid(td) ? td : 0; }
Point at(uint32_t p) { return {mem<int>(p + 0x40) / 256.f, mem<int>(p + 0x48) / 256.f}; }

// Enemy tanks, BMPs, BTRs and BRDMs.
bool armored(int unit) { return unit == 38 || unit == 39 || (unit >= 27 && unit <= 35) || (unit >= 80 && unit <= 87) || unit == 41; }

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
// The nearest place the shooter cannot see (terrain, woods, buildings, or a nearby wreck). On an attack only what lies ahead counts.
bool cover(uint32_t p, Point me, const std::vector<Threat>& threats, const Point* ahead, Point& out) {
    const Point threat = threats[0].at;
    std::vector<Point> wrecks;
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n && wrecks.size() < 32; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || o == p || mem<int>(o + 0x38) != 1) continue;
        const auto td = data(o);
        if (td && !mem<uint8_t>(td + 0x30) && apart(at(o), me) < kReach) wrecks.push_back(at(o));
    }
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
            if (cost >= best || !open(me, to) || taken(p, to) ||
                std::any_of(threats.begin(), threats.end(), [&](const Threat& e) {
                    const bool hiddenByWreck = !wrecks.empty() && blockedByWreck(e.at, to, wrecks.data(), int(wrecks.size()));
                    return !hiddenByWreck && threat::clear({e.at.x, e.at.z}, e.height, {to.x, to.z}, threat::ground({to.x, to.z}) + 2.2f); })) continue;
            best = cost;
            out = to;
        }
        if (best < 1e8f) return true;
    }
    return false;
}
// Whoever fired at the player lately. The first one is the latest.
std::vector<Threat> shooters(uint32_t p, uint32_t latest) {
    const auto place = [](uint32_t o) { return Threat{at(o), mem<int>(o + 0x44) / 256.f + 2.5f}; };
    std::vector<Threat> all{place(latest)};
    if (mem<uint32_t>(p) != autoId) return all;
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n && all.size() < 6; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || o == latest || mem<int>(o + 0x38) != 1 || mem<uint32_t>(o + 0x88) != autoId) continue;
        const auto td = data(o);
        const int* fired = threat::fired(mem<uint32_t>(o));
        if (td && mem<uint8_t>(td + 0x30) && fired && now() - *fired < 3000) all.push_back(place(o));
    }
    return all;
}
// The place in the orders the tank follows now, and whether there is any way left to go.
// Without waypoints the game leaves a tank under manual control (0x22), with an order of its own.
bool manual(uint32_t p) { return mem<int>(p + 0x294) == 0x22; }
uint32_t orderOf(uint32_t p) { return manual(p) ? p + 0x3a8 : p + 0x2a0 + 0x2c * uint32_t(std::clamp(mem<int>(p + 0x290), 0, 5)); }
Point ordered(uint32_t p) { const auto o = orderOf(p); return {mem<int>(o) / 256.f, mem<int>(o + 4) / 256.f}; }
bool routed(uint32_t p) { return mem<int>(p + 0x28c) > 0 && !manual(p) && apart(at(p), ordered(p)) > 60; }
// Enemy armor in sight and whoever fires at the player: whether to halt and give them the front.
void lookFar(uint32_t p, uint32_t td) {
    const int t = now();
    if (t < farOff.look) return;
    farOff.look = t + 100;
    std::vector<Point> foes;
    if (const auto* alarm = threat::of(autoId); alarm && t - alarm->last < kQuiet) {
        const auto latest = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(alarm->shooter);
        if (valid(latest) && mem<int>(latest + 0x38) == 9) { farOff.holds = false; return; } // a helicopter has the reach
        if (valid(latest)) for (const auto& e : shooters(p, latest)) foes.push_back(e.at);
        else foes.push_back({alarm->x, alarm->z});
    }
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || o == p || mem<int>(o + 0x38) != 1 || !armored(mem<int>(o + 0x74))) continue;
        const auto d = data(o);
        if (d && mem<uint8_t>(d + 0x30) && (mem<uint32_t>(d + 0x30) & 0xc000) == 0x4000 && CombatAISees(p, o)) foes.push_back(at(o));
    }
    if (foes.empty()) { // a moment of dust or a fold in the ground is not the end of it
        if (t - farOff.seen > 800) farOff.holds = false;
        return;
    }
    const bool was = farOff.holds;
    farOff.holds = !farOff.anyway && faceThem(at(p), foes.data(), int(foes.size()), was, farOff.to);
    farOff.seen = t;
    if (farOff.holds == was) return;
    float nearest = 1e9f;
    for (const auto& f : foes) nearest = std::min(nearest, apart(at(p), f));
    LogPrintf("[EVADE] t=%d The driver %s: %d enemies, nearest %.0f m\n", t, farOff.holds ? "holds, front to them" : "no longer holds",
              int(foes.size()), nearest);
    if (!farOff.holds || t < farOff.told || mem<int>(td + 0x24) == -1 || strongpoint::dugIn(autoId)) return;
    farOff.told = t + 3000;
    OverlayShowToast(routed(p) ? "Driver: they're far off. Halting, front to them. Press A again to go on."
                               : "Driver: they're far off. Holding, front to them.", 4000);
}
void go(uint32_t p, uint32_t td, Point to, int gear) {
    mem<int>(p + 0x8c) = int(to.x * 256);
    mem<int>(p + 0x94) = int(to.z * 256);
    auto& mode = mem<int>(td + 0x14);
    mode = (mode & ~0xff) | gear;
}
// On a push in the dark a crew that cannot see far closes in as fast as it can instead of halting to shoot.
bool blindPush(uint32_t p) {
    return objectives::planned.push && CampaignIsActive() && CombatAIDark() && combat_ai::ThermalReachM(mem<int>(p + 0x74)) <= 0;
}
bool rushes(uint32_t p) {
    float nearest = 1e9f;
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || mem<int>(o + 0x38) != 1) continue;
        const auto d = data(o);
        if (d && mem<uint8_t>(d + 0x30) && (mem<uint32_t>(d + 0x30) & 0xc000) == 0x8000) nearest = std::min(nearest, apart(at(p), at(o)));
    }
    return nearest > kRushEnds && nearest < kRushFrom;
}
} // namespace

bool active() { return g_cfg.realisticCombatAI && !(range::active() && range::protectsTargets()); }
void reset() { crews.clear(); autoId = 0; farOff = {}; }

void autoDrive(uint32_t p) {
    const auto td = valid(p) ? data(p) : 0;
    if (!td || !g_cfg.realisticCombatAI) return;
    const bool anyway = autoId == mem<uint32_t>(p) && (farOff.holds || farOff.anyway);
    autoId = mem<uint32_t>(p);
    crews.erase(autoId);
    farOff = {};
    farOff.anyway = anyway;
    farOff.told = now() + 300; // the message below says it
    lookFar(p, td);
    const bool holds = farOff.holds;
    // A tank that was halted keeps Stop (3) in its order and would sit there with a waypoint ahead of it.
    if (auto& speed = mem<int>(orderOf(p) + 0x28); routed(p) && speed <= 3) speed = 5;
    const auto* alarm = threat::of(autoId);
    const bool fire = alarm && now() - alarm->last < kQuiet, route = routed(p);
    if (mem<int>(td + 0x24) == -1) OverlayShowToast("Your driver is out of action.", 2500);
    else if (mem<uint32_t>(td + 0xb4) & 3) OverlayShowToast("Driver: we can't move.", 2500);
    else if (strongpoint::dugIn(autoId) && !(route && !holds)) OverlayShowToast("Driver: we're dug in. Staying unless they flank us or hit us.", 4000);
    else if (holds) OverlayShowToast(route ? "Driver: they're far off. Halting, front to them. Press A again to go on."
                                           : "Driver: they're far off. Holding, front to them.", 4000);
    else OverlayShowToast(route ? fire ? "Driver: moving out, weaving!" : "Driver: moving out." :
                          fire ? "Driver: getting us out of here!" : "Driver: no waypoints. Holding here until we take fire.", 3000);
    if (route && !holds) strongpoint::leave(autoId);
    LogPrintf("[EVADE] t=%d Auto Drive: %s, %s%s\n", now(), route ? "has a route" : "no route", fire ? "under fire" : "quiet",
              holds ? ", holds for a distant enemy" : anyway ? ", goes anyway" : "");
}

bool autoDriving(uint32_t id) { return id && id == autoId; }

void playerDrives() {
    if (!autoId) return;
    LogPrintf("[EVADE] t=%d The player drives himself\n", now());
    crews.erase(autoId);
    autoId = 0;
    farOff = {};
}

bool begin(uint32_t p) {
    const int t = now();
    if (t < lastTick) reset(); // a new battle
    lastTick = t;
    if (!valid(p) || mem<int>(p + 0x38) != 1) return false;
    const auto id = mem<uint32_t>(p);
    if (id == autoId && id != mem<uint32_t>(addr::g_PlayerVehicleId)) playerDrives(); // he has another tank now
    const bool mine = id == autoId && id && g_cfg.realisticCombatAI; // the player's tank, and he pressed A
    // Protected targets stand still for practice, unless they fight as in a campaign.
    if (!mine && !active() && !(g_cfg.realisticCombatAI && range::tactical(p))) return false;
    const auto* alarm = threat::of(id);
    auto it = crews.find(id);
    const auto td = data(p);
    if (mine && td) lookFar(p, td);
    const bool holds = mine && farOff.holds;
    const bool push = !mine && blindPush(p);
    const auto unitNow = mem<int>(p + 0x74);
    const auto firedAt = (!mine && atgmCarrier(unitNow)) ? threat::fired(id) : nullptr;
    const auto tgtObj = (!mine && atgmCarrier(unitNow) && mem<uint32_t>(p + 0x88))
                            ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(mem<uint32_t>(p + 0x88)) : 0u;
    const bool liveTgt = valid(tgtObj) && data(tgtObj) && mem<uint8_t>(data(tgtObj) + 0x30) != 0;
    const bool atgmHold = !mine && !alarm && atgmCarrier(unitNow) &&
                          (liveTgt || (firedAt && t - *firedAt < kAtgmHoldTicks));
    if (!alarm && !holds && !push && !atgmHold && it == crews.end()) return false;
    if (mine && strongpoint::held(id)) { // the revetment is the best place until it no longer covers him
        const bool fire = alarm && t - alarm->last < kQuiet;
        if ((routed(p) && !holds) || (fire && ((alarm->hit && !holds) || !strongpoint::dugIn(id) || strongpoint::flankedFrom(id, alarm->x, alarm->z))) ||
            (holds && strongpoint::flankedFrom(id, farOff.to.x, farOff.to.z))) {
            LogPrintf("[EVADE] t=%d The driver leaves the revetment: %s\n", t, routed(p) && !holds ? "has a route" : fire && alarm->hit ? "hit" : "flanked");
            strongpoint::leave(id);
        }
    }
    const int unit = mem<int>(p + 0x74);
    const bool armor = armored(unit);
    if (!td || !mem<uint8_t>(td + 0x30) || (!mine && (!armor || (mem<uint32_t>(td + 0x30) & 0xc000) != 0x4000 || id == mem<uint32_t>(addr::g_PlayerVehicleId))) ||
        id >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff) || mem<int>(td + 0x18) == 5 || mem<int>(td + 0x24) == -1 ||
        (mem<uint32_t>(td + 0xb4) & 3) || strongpoint::held(id)) {
        if (it != crews.end()) crews.erase(it);
        return false;
    }
    if (atgmHold) { // ATGM carrier stays concealed in its firing position instead of charging tanks in the open
        orders = {mem<int>(p + 0x8c), mem<int>(p + 0x94), mem<int>(td + 0x14), mem<int>(td + 0xe4), mem<uint32_t>(p + 0x98)};
        const Point me = at(p);
        go(p, td, me, 0);
        if (const auto tgt = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(mem<uint32_t>(p + 0x88)); valid(tgt)) {
            const Point to = at(tgt);
            mem<uint32_t>(p + 0x98) = uint32_t(int64_t(std::atan2(double(me.x - to.x), double(me.z - to.z)) * (4294967296. / 6.283185307179586)));
        }
        return true;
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
    if (t >= c.think || holds != (c.act == Act::Face)) {
        c.think = t + 100;
        Situation s;
        s.sinceShot = since;
        s.shots = alarm ? alarm->count : 0;
        s.hit = alarm && alarm->hit;
        s.advancing = advancing;
        s.distant = holds;
        s.rush = c.rush = push && advancing && rushes(p);
        if (c.rush) { // whoever has grenades fires them on the way in, a few seconds apart, and one in four trails smoke for the rest
            if (t >= c.screenAfter) {
                if (c.screenAfter) CombatAISmoke(p);
                c.screenAfter = t + (c.screenAfter ? 2500 : 0) + 200 + roll(2500);
            }
            if ((id & 3) == 0) CombatAITrailSmoke(p);
        }
        const auto shooter = alarm ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(alarm->shooter) : 0;
        // A glimpse is not a fight: it has to see the shooter for three looks before it settles down to answer.
        c.looks = valid(shooter) && CombatAICanAnswer(p, shooter) ? c.looks + 1 : 0;
        s.answers = c.answers = c.looks >= (c.act == Act::None ? 1 : 3) || (c.answers && c.looks > 0);
        // His own driver leaves good cover only when a round finds them there.
        const bool keeps = !holds && !s.rush && c.act == Act::Cover && c.hasSpot && since < kQuiet &&
                           (mine ? !c.there || alarm->last < c.arrived + 100 : !c.answers || !c.there);
        Act next = keeps ? Act::Cover : Act::None;
        if (holds) next = decideAuto(s);
        else if (!keeps && s.shots && since <= (mine ? kQuiet : kNerve)) {
            s.cover = false;
            if ((!s.answers || (mine && !advancing)) && (mine || !advancing || s.shots > 1) && t >= c.restAfter && valid(shooter)) {
                s.cover = cover(p, me, shooters(p, shooter), advancing ? &goal : nullptr, c.spot);
                if (!s.cover) c.restAfter = t + 800; // no use looking every second
            }
            next = mine ? decideAuto(s) : decide(s);
            if (next == Act::Cover) { c.hasSpot = true; c.there = false; c.rest = 0; }
        }
        if (s.rush) next = Act::Weave;
        if (next == Act::Shift && c.act != Act::Shift) c.hasSpot = false;
        if ((next == Act::Cover || next == Act::Shift) && !advancing && !c.hasPost) { c.post = me; c.hasPost = true; }
        if (next != c.act)
            LogPrintf("[EVADE] t=%d %08X unit=%d %s: %d rounds, last %.1f s ago from %.0f m, %s, %s\n", t, id, unit, name(next), s.shots,
                      std::min(since, 99999) / 100., apart(me, threat), s.answers ? "can answer" : "cannot answer", advancing ? "advancing" : "halted");
        c.act = next;
        // The player fires his own smoke.
        if (!mine && !s.answers && next != Act::None && since < 200 && t >= c.smokeAfter) {
            c.smokeAfter = t + 3000;
            if (roll(100) < (s.hit ? 70 : 45)) CombatAISmoke(p);
        }
    }

    const auto shooter = [&] { return alarm ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(alarm->shooter) : 0u; };
    orders = {mem<int>(p + 0x8c), mem<int>(p + 0x94), mem<int>(td + 0x14), mem<int>(td + 0xe4), mem<uint32_t>(p + 0x98)};
    const auto face = [&](Point to) {
        mem<uint32_t>(p + 0x98) = uint32_t(int64_t(std::atan2(double(me.x - to.x), double(me.z - to.z)) * (4294967296. / 6.283185307179586)));
    };
    // A crew that can answer keeps its halts to fire.
    const bool firing = !mine && (mem<int>(td + 0x14) & 0x80) || mem<int>(td + 0xe4) > t;
    if ((mine && c.act != Act::None) || c.rush) mem<int>(td + 0xe4) = std::min(orders.pause, t); // no stop at a waypoint now
    switch (c.act) {
    case Act::None:
        if (mine && c.hasPost && !advancing) { // quiet again: this is where he stands now, not where they had the range
            if (apart(ordered(p), c.post) < 60) {
                const auto o = orderOf(p);
                mem<int>(o) = mem<int>(p + 0x8c) = mem<int>(p + 0x40);
                mem<int>(o + 4) = mem<int>(p + 0x94) = mem<int>(p + 0x48);
            }
            c.hasPost = false;
            return false;
        }
        if (c.hasPost && !advancing) { // back to where it was told to stand
            if (apart(me, c.post) < 12) c.hasPost = false;
            else if (!firing) { go(p, td, c.post, 2); return true; }
        }
        if (advancing) c.hasPost = false;
        return false;
    case Act::Weave: {
        if (firing && c.answers && !c.rush) return false;
        if (t >= c.flip) {
            c.flip = t + 220 + roll(230);
            c.side = -c.side;
            c.angle = (c.answers || (c.rush && since > kNerve) ? 12.f : 26.f) + float(roll(14));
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
            c.arrived = t;
            c.rest = t + 500 + roll(500);
        }
        if (c.there && advancing && t > c.rest) { // on an attack it only takes breath there
            c.act = Act::Weave;
            c.hasSpot = false;
            c.restAfter = t + 3000;
            return false;
        }
        if (c.there) { go(p, td, me, 0); face(threat); }
        else if (mine && ((c.spot.x - me.x) * (threat.x - me.x) + (c.spot.z - me.z) * (threat.z - me.z)) < -.17f * apart(me, c.spot) * apart(me, threat))
            go(p, td, backTo(me, c.spot), 3); // behind him: in reverse, the front stays to them
        else go(p, td, c.spot, 3);
        return true;
    case Act::Face:
        go(p, td, me, 0);
        face(farOff.to);
        if (!advancing) orders.facing = mem<uint32_t>(p + 0x98); // and stays that way when they are gone
        return true;
    case Act::Shift:
        if (mine) {
            if (!c.hasSpot || apart(me, c.from) > kDash - 6 || t >= c.flip) {
                c.hasSpot = false;
                // The front goes to the middle of all who fire at them.
                c.foe = threat;
                if (const auto from = valid(shooter()) ? shooters(p, shooter()) : std::vector<Threat>{}; !from.empty()) {
                    c.foe = {};
                    for (const auto& e : from) { c.foe.x += e.at.x / float(from.size()); c.foe.z += e.at.z / float(from.size()); }
                }
                for (int i = 0; i < 4 && !c.hasSpot; ++i) {
                    if (i < 2) c.side = -c.side;
                    else { c.back = !c.back; c.side = i == 3 ? -c.side : c.side; }
                    bool back = c.back;
                    const Point to = dodge(me, c.post, c.foe, c.side, back);
                    if (i < 2) c.back = back;
                    if (open(me, to) && !taken(p, to)) { c.spot = to; c.from = me; c.hasSpot = true; }
                }
                c.flip = t + 1200; // stuck behind something
                if (!c.hasSpot) return false;
            }
            // Each leg is a direction, not a place: at speed he would swing wide around a point beside him.
            const float d = std::max(apart(c.from, c.spot), 1.f), dx = (c.spot.x - c.from.x) / d, dz = (c.spot.z - c.from.z) / d;
            if (c.back && mem<int>(p + 0x70) > 0) { // it begins once he backs up
                c.from = me;
                c.spot = {me.x + dx * d, me.z + dz * d};
            }
            const float lead = c.back ? kBackStep : open(me, {me.x + dx * 90, me.z + dz * 90}) ? 90.f : std::max(kDash - apart(me, c.from), 12.f);
            go(p, td, {me.x + dx * lead, me.z + dz * lead}, 3);
            return true;
        }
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
    mem<int>(td + 0xe4) = std::max(orders.pause, mem<int>(td + 0xe4));
    mem<uint32_t>(p + 0x98) = orders.facing;
}
} // namespace m1::evasion

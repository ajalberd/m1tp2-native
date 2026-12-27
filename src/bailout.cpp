#include "bailout.h"
#include "action_cam.h"
#include "common.h"
#include "forest_cover.h"
#include "impacts.h"

namespace m1::bailout {
namespace {
constexpr size_t most = 24; // parties on the field, the oldest go first
bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
uint32_t find(uint32_t id) {
    const auto p = id ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id) : 0;
    return valid(p) && mem<uint32_t>(p) == id ? p : 0;
}
uint32_t data(uint32_t p) { const auto td = p ? mem<uint32_t>(p + 0x288) : 0; return valid(td) ? td : 0; }
Vec place(uint32_t p) { return {mem<int>(p + 0x40) / 256.f, mem<int>(p + 0x44) / 256.f, mem<int>(p + 0x48) / 256.f}; }
float ground(float x, float z) { return reinterpret_cast<int(__cdecl*)(int, int)>(0x43F080)(int(x * 256), int(z * 256)) / 256.f; }
// Away from the nearest enemy who still fights, or out over the back.
Vec cover(uint32_t p, const Frame& hull) {
    const uint32_t side = mem<uint32_t>(data(p) + 0x30) & 0xc000;
    const Vec me = place(p);
    Vec away{hull.back.x, 0, hull.back.z};
    float best = 5000.f * 5000.f;
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        const auto td = valid(o) ? data(o) : 0;
        if (!td || (mem<int>(o + 0x38) != 1 && mem<int>(o + 0x38) != 9 && mem<int>(o + 0x38) != 13) || !mem<uint8_t>(td + 0x30) ||
            (mem<uint32_t>(td + 0x30) & 0xc000) == side) continue;
        const Vec d = me - place(o);
        if (const float reach = d.x * d.x + d.z * d.z; reach < best && reach > 1) { best = reach; away = {d.x, 0, d.z}; }
    }
    return away;
}
} // namespace

void reset() { parties.clear(); repairs.clear(); }
void repair(uint32_t vehicle, int type, unsigned crew, int side) {
    crew = aboard(type, crew);
    if (!crew || !shape::of(type) || !find(vehicle)) return;
    std::erase_if(repairs, [&](const Repair& r) { return r.party.vehicle == vehicle; });
    Repair r;
    r.party.vehicle = vehicle; r.party.unit = type; r.party.crew = crew;
    r.side = side;
    r.party.start = mem<uint32_t>(addr::g_GameTicks);
    repairs.push_back(r);
}
void goHome(uint32_t vehicle) {
    for (auto& r : repairs) if (r.party.vehicle == vehicle && !r.home) r.home = std::max(1u, mem<uint32_t>(addr::g_GameTicks));
}
bool waiting(uint32_t vehicle) {
    for (const auto& r : repairs) if (r.party.vehicle == vehicle) return !r.party.set && !r.home;
    return false;
}
std::vector<Target> targets(uint32_t vehicle) {
    std::vector<Target> all;
    const auto now = mem<uint32_t>(addr::g_GameTicks);
    for (const auto& r : repairs) {
        if (r.party.vehicle != vehicle || !r.party.set) continue;
        for (int i = 0; i < std::min(2, int(r.party.men.size())); ++i) {
            const Man& m = r.party.men[size_t(i)];
            const Act a = repairing(m, (now - r.party.start) / 100.f, r.home ? (now - r.home) / 100.f : -1.f, ground);
            if (a.seen && !r.fell[i]) all.push_back({a.at, unit(Vec{m.land.x - m.edge.x, 0, m.land.z - m.edge.z}), i});
        }
    }
    return all;
}
unsigned shoot(uint32_t vehicle, int man) {
    for (auto& r : repairs) if (r.party.vehicle == vehicle && r.party.set && man >= 0 && man < 2 && !r.fell[man]) {
        r.fell[man] = std::max(1u, mem<uint32_t>(addr::g_GameTicks));
        return 1u << seatOf(r.party, man);
    }
    return 0;
}
void fall(uint32_t vehicle, unsigned men) {
    const auto now = std::max(1u, mem<uint32_t>(addr::g_GameTicks));
    for (auto& r : repairs) if (r.party.vehicle == vehicle && r.party.set)
        for (int i : {0, 1}) if (men >> i & 1 && !r.fell[i]) r.fell[i] = now;
}
unsigned fallen(uint32_t vehicle) {
    for (const auto& r : repairs) if (r.party.vehicle == vehicle) return (r.fell[0] ? 1u : 0u) | (r.fell[1] ? 2u : 0u);
    return 0;
}
unsigned hit(uint32_t vehicle, Vec burst, Vec from, int weapon, bool struck, float (*roll)()) {
    using impacts::Size;
    const auto size = impacts::size(weapon);
    const Round round = size == Size::Shell ? Round::Artillery : size == Size::Burst ? Round::Blast : size == Size::Shot ? Round::Solid :
                        size == Size::Autocannon ? Round::Cannon : Round::Small;
    const auto now = mem<uint32_t>(addr::g_GameTicks);
    unsigned dead = 0;
    if (round == Round::Small) return 0;
    for (auto& r : repairs) {
        if (r.party.vehicle != vehicle || !r.party.set) continue;
        for (int i = 0; i < std::min(2, int(r.party.men.size())); ++i) {
            const Man& m = r.party.men[size_t(i)];
            const Act a = repairing(m, (now - r.party.start) / 100.f, r.home ? (now - r.home) / 100.f : -1.f, ground);
            if (!a.seen || r.fell[i]) continue;
            const Vec side = unit(Vec{m.land.x - m.edge.x, 0, m.land.z - m.edge.z}), hull = place(find(vehicle)), d = burst - a.at;
            const Vec way = struck ? from : burst - hull;
            const float len = std::hypot(way.x, way.z);
            const float open = len > .01f ? (way.x * side.x + way.z * side.z) / len : 0;
            const float chance = deadly(round, struck, open, std::sqrt(dot(d, d)));
            if (chance <= 0 || roll() >= chance) {
                if (chance > 0 || struck) LogPrintf("[REPAIR] tick=%u round %d %s, from %.2f, %.1f m: the man lives (%.0f%%)\n", now, weapon,
                                                    struck ? "hits the tank" : "bursts near", open, std::sqrt(dot(d, d)), chance * 100);
                continue;
            }
            r.fell[i] = std::max(1u, now);
            dead |= 1u << seatOf(r.party, i);
            LogPrintf("[REPAIR] tick=%u round %d %s, from %.2f, %.1f m: seat %d is dead\n", now, weapon,
                      struck ? "hits the tank" : "bursts near", open, std::sqrt(dot(d, d)), seatOf(r.party, i));
        }
    }
    return dead;
}
void frameRepairs(uint32_t now) {
    std::erase_if(repairs, [&](Repair& r) {
        const auto td = data(find(r.party.vehicle));
        if (r.bodies()) { // they stay where they fell. The others are inside, or gone with the tank
            if (!r.home && (!td || !mem<uint8_t>(td + 0x30))) r.home = now - std::min(now - 1, homeTicks);
            return false;
        }
        return !td || !mem<uint8_t>(td + 0x30) || (r.home && (!r.party.set || now - r.home > homeTicks));
    });
    for (auto& r : repairs) {
        const auto p = find(r.party.vehicle);
        if (!data(p) || (r.home && !r.party.set)) continue;
        if (!r.party.set && mem<int>(p + 0x70)) continue; // nobody gets out before the tank stands still
        const Frame hull = crewman::hullFrame(p);
        if (r.party.set) { follow(r, hull, ground); continue; }
        r.hull = hull;
        r.party.west = (mem<uint32_t>(data(p) + 0x30) & 0xc000) == 0x8000;
        planRepair(r.party, hull, float(int32_t(mem<uint32_t>(p + 0x78) - mem<uint32_t>(p + 0x4c)) * (6.28318530718 / 4294967296.)),
                   r.side ? hull.right * float(r.side) : cover(p, hull), ground);
        r.party.start = now;
        r.party.set = true;
        LogPrintf("[REPAIR] tick=%u id=%u, %d man/men out at the %s track\n", now, r.party.vehicle, int(r.party.men.size()),
                  r.side > 0 ? "right" : r.side ? "left" : "far");
    }
}
void leave(uint32_t vehicle, int type, unsigned crew, bool burning) {
    crew = aboard(type, crew);
    if (!crew || !shape::of(type)) return;
    if (const auto p = find(vehicle); !p || mem<int>(p + 0x38) != 1) return; // nobody climbs out of an aircraft in flight
    for (const auto& p : parties) if (p.vehicle == vehicle) return;
    std::erase_if(repairs, [&](const Repair& r) { return r.party.vehicle == vehicle && !r.bodies(); });
    if (parties.size() >= most) parties.erase(parties.begin());
    Party p;
    p.vehicle = vehicle; p.unit = type; p.crew = crew; p.burning = burning;
    p.start = p.seen = mem<uint32_t>(addr::g_GameTicks);
    p.was = place(find(vehicle));
    parties.push_back(p);
    action_cam::spare(vehicle);
}
void frame() {
    const uint32_t now = mem<uint32_t>(addr::g_GameTicks);
    frameRepairs(now);
    std::erase_if(parties, [&](const Party& p) { return !p.set && !find(p.vehicle); });
    for (auto& party : parties) {
        const auto p = find(party.vehicle);
        if (party.set) {
            if (p) for (int i : {0, 1}) mem<uint32_t>(p + 0x78 + 4 * i) = party.aim[i];
            continue;
        }
        // Nobody jumps before the vehicle has stopped.
        // The velocity fields of a dead vehicle are not kept up, so go by the ground it covers.
        const Vec at = place(p);
        if (now - party.seen >= 25) {
            party.rolling = std::hypot(at.x - party.was.x, at.z - party.was.z) > .1f;
            party.was = at;
            party.seen = now;
        }
        if (!data(p) || (party.rolling && now - party.start < 600)) continue;
        const Frame hull = crewman::hullFrame(p);
        party.west = (mem<uint32_t>(data(p) + 0x30) & 0xc000) == 0x8000;
        const float turret = float(int32_t(mem<uint32_t>(p + 0x78) - mem<uint32_t>(p + 0x4c)) * (6.28318530718 / 4294967296.));
        plan(party, hull, turret, cover(p, hull), ground, [&](Vec from, Vec to) {
            return CoverSeesPoint({from.x, from.y + 1.f, from.z}, {to.x, to.y + 1.f, to.z}, p);
        });
        for (int i : {0, 1}) party.aim[i] = mem<uint32_t>(p + 0x78 + 4 * i);
        party.start = now;
        party.set = true;
        LogPrintf("[BAILOUT] tick=%u id=%u unit=%d, %d man/men out, away %.2f %.2f%s\n", now, party.vehicle, party.unit,
                  int(party.men.size()), party.run.x, party.run.z, party.burning ? ", burning" : "");
        Vec way{0, 0, 0}; // where they really go, round their own hull and past what stands about
        for (const auto& man : party.men) way = way + (man.goal - hull.at);
        action_cam::escape(party.vehicle, {way.x, 0, way.z});
    }
}
} // namespace m1::bailout

#include "bailout.h"
#include "action_cam.h"
#include "common.h"
#include "forest_cover.h"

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
void repair(uint32_t vehicle, int type, unsigned crew) {
    crew = aboard(type, crew);
    if (!crew || !shape::of(type) || !find(vehicle)) return;
    std::erase_if(repairs, [&](const Repair& r) { return r.party.vehicle == vehicle; });
    Repair r;
    r.party.vehicle = vehicle; r.party.unit = type; r.party.crew = crew;
    r.party.start = mem<uint32_t>(addr::g_GameTicks);
    repairs.push_back(r);
}
void goHome(uint32_t vehicle) {
    for (auto& r : repairs) if (r.party.vehicle == vehicle && !r.home) r.home = std::max(1u, mem<uint32_t>(addr::g_GameTicks));
}
void frameRepairs(uint32_t now) {
    std::erase_if(repairs, [&](const Repair& r) {
        const auto td = data(find(r.party.vehicle));
        return !td || !mem<uint8_t>(td + 0x30) || (r.home && (!r.party.set || now - r.home > homeTicks));
    });
    for (auto& r : repairs) if (!r.party.set) {
        const auto p = find(r.party.vehicle);
        const Frame hull = crewman::hullFrame(p);
        r.party.west = (mem<uint32_t>(data(p) + 0x30) & 0xc000) == 0x8000;
        planRepair(r.party, hull, float(int32_t(mem<uint32_t>(p + 0x78) - mem<uint32_t>(p + 0x4c)) * (6.28318530718 / 4294967296.)),
                   cover(p, hull), ground);
        r.party.start = now;
        r.party.set = true;
        LogPrintf("[REPAIR] tick=%u id=%u, %d man/men out at the track\n", now, r.party.vehicle, int(r.party.men.size()));
    }
}
void leave(uint32_t vehicle, int type, unsigned crew, bool burning) {
    crew = aboard(type, crew);
    if (!crew || !shape::of(type)) return;
    if (const auto p = find(vehicle); !p || mem<int>(p + 0x38) != 1) return; // nobody climbs out of an aircraft in flight
    for (const auto& p : parties) if (p.vehicle == vehicle) return;
    std::erase_if(repairs, [&](const Repair& r) { return r.party.vehicle == vehicle; });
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

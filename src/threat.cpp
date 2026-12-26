#include "threat.h"
#include "common.h"
#include "coop_field.h"
#include "forest_cover.h"
#include <unordered_map>
#include <vector>

namespace m1::threat {
namespace {
struct Pending { uint32_t id, shooter; int at; float x, z; bool hit; };
std::unordered_map<uint32_t, Alarm> alarms;
std::vector<Pending> pending;
std::unordered_map<uint32_t, int> muzzles;
std::unordered_map<uint32_t, Burst> bursts; // coax on a helicopter
std::unordered_map<uint32_t, int> flights; // missiles somebody was warned of
int lastTick = 0, nextLook = 0;

bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
int now() { return mem<int>(addr::g_GameTicks); }
uint32_t data(uint32_t p) { const auto td = mem<uint32_t>(p + 0x288); return valid(td) ? td : 0; }
float at(uint32_t p, int axis) { return mem<int>(p + 0x40 + 4 * axis) / 256.f; }
uint32_t row(int weapon) { return 0x46AE38u + uint32_t(weapon) * 112u; }
bool local(uint32_t id) { return id >> 24 == (mem<uint32_t>(addr::g_LocalMachineId) & 0xff); }
bool coax(int weapon) { return weapon == 49 || weapon == 65; }
bool matters(int weapon) { return weapon >= 0 && weapon < 62 && weapon != 49; } // no coax or rifles
// Heavy machine guns hose the air around a target. Only their hits count.
bool hose(int weapon) { return weapon == 36 || weapon == 37 || weapon == 48; }

template <class F> void crews(uint32_t shooter, F visit) {
    const auto sd = data(shooter);
    if (!sd) return;
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || o == shooter || (mem<int>(o + 0x38) != 1 && mem<int>(o + 0x38) != 9)) continue;
        const auto td = data(o);
        if (!td || !mem<uint8_t>(td + 0x30) || !((mem<uint32_t>(td + 0x30) ^ mem<uint32_t>(sd + 0x30)) & 0xc000)) continue;
        visit(o);
    }
}
void later(uint32_t victim, uint32_t shooter, float distance, float speed, bool hit) {
    const int delay = int(distance / std::max(speed, 100.f) * 100);
    if (coop::shareNear(mem<uint32_t>(victim), mem<uint32_t>(shooter), delay, at(shooter, 0), at(shooter, 2), hit)) return;
    if (pending.size() > 256) return;
    pending.push_back({mem<uint32_t>(victim), mem<uint32_t>(shooter), now() + delay, at(shooter, 0), at(shooter, 2), hit});
}
} // namespace

float ground(Point p) {
    using Fn = int(__cdecl*)(int, int);
    const int x = int(p.x * 256), z = int(p.z * 256);
    return (reinterpret_cast<Fn>(0x43f080)(x, z) + reinterpret_cast<Fn>(0x43f300)(x, z)) / 256.f;
}
bool building(Point a, float ha, Point b, float hb) { return CoverBuildingBetween({a.x, ha, a.z}, {b.x, hb, b.z}); }
// Ground, woods and buildings between two points. Heights are absolute.
bool clear(Point a, float ha, Point b, float hb) {
    const float d = std::hypot(a.x - b.x, a.z - b.z);
    const int steps = std::clamp(int(d / 70), 6, 48);
    for (int i = 1; i < steps; ++i) {
        const float t = float(i) / steps;
        if (d * (1 - t) < 30 || d * t < 30) continue;
        if (ground({a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t}) > ha + (hb - ha) * t) return false;
    }
    return !building(a, ha, b, hb);
}

void shot(uint32_t shooter, int weapon, uint32_t yaw) {
    if (!valid(shooter) || !matters(weapon) || hose(weapon)) return;
    muzzles[mem<uint32_t>(shooter)] = now();
    if (!local(mem<uint32_t>(shooter))) return; // the PC that runs it tells the others
    const float reach = mem<int>(row(weapon) + 8) / 256.f * 1.6f, speed = mem<int>(row(weapon) + 36) / 256.f;
    crews(shooter, [&](uint32_t o) {
        const float dx = at(o, 0) - at(shooter, 0), dz = at(o, 2) - at(shooter, 2);
        const float miss = passes(dx, dz, yaw * (6.283185307179586 / 4294967296.), reach);
        if (miss < 0 || miss > (mem<int>(o + 0x38) == 9 ? kNearAir : kNearGround)) return;
        // Over their heads, under them or into a hill in between: nobody notices.
        const float d = std::hypot(dx, dz), time = d / std::max(speed, 100.f);
        const float from = at(shooter, 1) + 2.f, to = at(o, 1) + 1.5f;
        const float there = from + d * float(std::tan(mem<int>(shooter + 0x7c) * (6.283185307179586 / 4294967296.))) - 4.9f * time * time;
        if (std::abs(there - to) > 30 || !clear({at(shooter, 0), at(shooter, 2)}, from + 1, {at(o, 0), at(o, 2)}, to + 1)) return;
        later(o, shooter, d, speed, false);
    });
}
void struck(uint32_t victim, uint32_t shooterId, int weapon) {
    const bool rattle = coax(weapon) && valid(victim) && mem<int>(victim + 0x38) == 9;
    if (!valid(victim) || !(matters(weapon) || rattle) || !shooterId) return;
    const auto shooter = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(shooterId);
    if (!valid(shooter) || !data(shooter)) return;
    if (rattle && !bursts[mem<uint32_t>(victim)].add(now())) return;
    crews(shooter, [&](uint32_t o) {
        if (rattle && o != victim) return;
        if (o == victim) later(o, shooter, 0, 100, true);
        else if (mem<int>(o + 0x38) == mem<int>(victim + 0x38) &&
                 std::hypot(at(o, 0) - at(victim, 0), at(o, 2) - at(victim, 2)) < kNearMates) later(o, shooter, 60, 100, false);
    });
}
void flash(uint32_t id) { muzzles[id] = now(); }
void hear(uint32_t victim, uint32_t shooter, int delay, float x, float z, bool hit) {
    if (pending.size() > 256) return;
    flash(shooter);
    pending.push_back({victim, shooter, now() + delay, x, z, hit});
}
const int* fired(uint32_t id) {
    const auto it = muzzles.find(id);
    return it == muzzles.end() ? nullptr : &it->second;
}
const Alarm* of(uint32_t id) {
    const auto it = alarms.find(id);
    return it == alarms.end() || !it->second.count ? nullptr : &it->second;
}
void reset() { alarms.clear(); pending.clear(); flights.clear(); muzzles.clear(); bursts.clear(); lastTick = nextLook = 0; }
void frame() {
    const int t = now();
    if (t < lastTick) reset();
    lastTick = t;
    std::erase_if(pending, [&](const Pending& p) {
        if (t < p.at) return false;
        alarms[p.id].add(p.shooter, p.x, p.z, p.hit, t);
        return true;
    });
    if (t < nextLook) return;
    nextLook = t + 25;
    // A launch is seen, and the crew it is meant for has the time of flight to do something about it.
    const auto find = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById);
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!valid(o) || mem<int>(o + 0x38) != 6 || !mem<uint32_t>(o + 0x88)) continue;
        if (!flights.emplace(mem<uint32_t>(o), t).second) continue;
        if (!mem<uint32_t>(o + 0x158) || !local(mem<uint32_t>(o + 0x158))) continue;
        const auto shooter = find(mem<uint32_t>(o + 0x158)), target = find(mem<uint32_t>(o + 0x88));
        if (valid(shooter) && data(shooter) && valid(target) && (mem<int>(target + 0x38) == 1 || mem<int>(target + 0x38) == 9))
            later(target, shooter, 100, 100, false);
    }
}
} // namespace m1::threat

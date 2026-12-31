#include "helicopter.h"
#include "combat_ai.h"
#include "common.h"
#include "gunship.h"
#include "patch.h"
#include "threat.h"
#include <unordered_map>
#include <windows.h>

namespace m1 {
namespace helicopter {
namespace {
constexpr uint32_t stockFly = 0x4050E0, flySite = 0x42D288;
constexpr uint32_t stockJet = 0x420640, jetSite = 0x421BC8, stockFarJet = 0x420B60, farJetSite = 0x421D96;
constexpr uint32_t stockHide = 0x404DE0, hideSite = 0x405BBD; // after a contact it has no weapon for
constexpr uint32_t postOrder = 0x4195A0, targetValue = 0x415D20;
constexpr uint32_t stockText = 0x448F10, textSites[] = {0x43004D, 0x430549}; // IVIS, Current Action
constexpr uint32_t fireSites[] = {0x405C83, 0x405CEF};
uint32_t shoot = 0; // what those sites called before: the gunnery hook
enum State { Holding, Hiding, Closing, Attacking, Leaving, Unloading };

std::unordered_map<uint32_t, Pilot> pilots;
std::unordered_map<uint32_t, Lock> locks;
uint32_t lastTick;

bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
uint32_t find(uint32_t id) { return id ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id) : 0; }
Point at(uint32_t p) { return {mem<int>(p + 0x40) / 256.f, mem<int>(p + 0x48) / 256.f}; }
Point order(uint32_t p) { return {mem<int>(p) / 256.f, mem<int>(p + 4) / 256.f}; }
uint32_t data(uint32_t p) {
    const auto td = mem<uint32_t>(p + 0x288);
    return valid(td) ? td : 0;
}
bool ours(uint32_t td) { return ((mem<uint32_t>(td + 0x30) ^ mem<uint32_t>(0x486E50)) & 0xc000) == 0; }
// One of our helicopters with a living crew, flown by this PC, and not leaving or still carrying troops.
uint32_t flying(uint32_t p) {
    if (!valid(p) || mem<int>(p + 0x38) != 9) return 0;
    const auto td = data(p);
    if (!td || !mem<int>(td) || !mem<uint8_t>(td + 0x30) || mem<int>(td + 0x24) == -1 || !ours(td)) return 0;
    if (mem<uint32_t>(p) >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff)) return 0;
    if (mem<int>(td + 0x18) >= Leaving || (mem<int>(td + 0xa8) && !mem<int>(td + 0xec))) return 0;
    return td;
}
// A wingman flies its leader's orders. The stock game copies them over every few seconds.
uint32_t leader(uint32_t p, uint32_t td) {
    const auto lead = find(mem<uint32_t>(td + 0x98));
    return valid(lead) && lead != p ? lead : p;
}
bool onRoute(uint32_t p) { return mem<int>(p + 0x294) != 0x22 && mem<int>(p + 0x28c) > 0; }
uint32_t orderedPoint(uint32_t p) { return p + (onRoute(p) ? 0x2a0 : 0x3a8); }

void go(uint32_t p, uint32_t td, Point to) {
    mem<int>(p + 0x8c) = int(to.x * 256);
    mem<int>(p + 0x94) = int(to.z * 256);
    mem<int>(td + 0x18) = Holding;
    mem<int>(td + 0xd4) = 0;
}
// A missile in the air follows the target it holds, so it keeps that one while it flies off.
bool guiding(uint32_t p) {
    for (int i = 0; i < 8; ++i)
        if (mem<uint32_t>(p + 0x15c + 4 * i) && mem<uint32_t>(p + 0x88)) return true;
    return false;
}
void drop(uint32_t p, uint32_t td) { if (!guiding(p)) mem<uint32_t>(p + 0x88) = mem<uint32_t>(td + 0x68) = 0; }

// One of our missiles is on its way to this vehicle.
bool inbound(uint32_t target) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!valid(o) || mem<int>(o + 0x38) != 6 || mem<uint32_t>(o + 0x88) != target) continue;
        const auto shooter = find(mem<uint32_t>(o + 0x158));
        if (const auto td = valid(shooter) ? data(shooter) : 0; td && ours(td)) return true;
    }
    return false;
}
bool apache(uint32_t p) { return mem<int>(p + 0x74) == 55 || mem<int>(p + 0x74) == 56; }
bool hasHellfires(uint32_t p) {
    if (!apache(p)) return false;
    const auto td = data(p);
    for (int i = 0; i < 6; ++i) {
        const int w = mem<int>(td + 0x34 + 4 * i);
        if ((w == 3 || w == 4) && mem<int>(td + 0x4c + 4 * i) > 0) return true;
    }
    return false;
}
// The nearest contact on the map that it has a weapon for. With a reach: one it sees in range, not yet under fire.
uint32_t contact(uint32_t p, const Pilot& pilot, bool route, int now, float reach = 0) {
    const auto me = at(p);
    const bool missiles = hasHellfires(p);
    uint32_t tried[4]{};
    for (auto& t : tried) {
        uint32_t best = 0;
        float nearest = 1e9f;
        const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
        for (int i = 0; i < n; ++i) {
            const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
            if (!valid(o) || o == p || std::find(tried, &t, o) != &t) continue;
            const int type = mem<int>(o + 0x38), seen = mem<int>(o + 0x148);
            if ((type != 1 && type != 9 && type != 13) || (!reach && (seen <= 0 || now - seen > kReported))) continue;
            const auto td = data(o);
            if (!td || !mem<uint8_t>(td + 0x30) || ours(td)) continue;
            if (missiles && type == 13) continue; // don't close on infantry with a full rack
            if (!reinterpret_cast<int(__cdecl*)(uint32_t, uint32_t)>(targetValue)(o, p)) continue;
            const float d = apart(me, at(o));
            if (d >= nearest || (reach && (d > reach || inbound(mem<uint32_t>(o))))) continue;
            if (!reach && apart(at(o), pilot.goal) > (route ? kWaypointLeash : kFreeLeash)) continue;
            nearest = d;
            best = o;
        }
        if (!best) return 0;
        if (CombatAIHeloWeapon(p, mem<uint32_t>(best)) != -1 && (!reach || CombatAISees(p, best))) return best;
        t = best;
    }
    return 0;
}

void steer(uint32_t p, uint32_t td) {
    const int now = mem<int>(addr::g_GameTicks);
    auto& pilot = pilots[mem<uint32_t>(p)];
    const int before = std::exchange(pilot.tick, now);
    const auto lead = leader(p, td);
    const bool route = onRoute(lead);
    const auto point = orderedPoint(lead);
    const int legs = route ? mem<int>(lead + 0x28c) : 1;
    const auto me = at(p);
    const auto goal = order(point);
    auto& state = mem<int>(td + 0x18);
    const auto id = mem<uint32_t>(p);

    if (pilot.order(goal, legs > 1 ? order(point + 0x2c) : goal, me)) {
        LogPrintf("[HELO] %08X new order: to (%.0f, %.0f), %.0f m, breaks off from state %d\n", id, goal.x, goal.z, apart(me, goal), state);
        drop(p, td);
        state = Holding;
    }
    // Wingmen fly 120 m to the side, so that a flight does not meet at one point.
    auto to = goal;
    if (lead != p) {
        const int k = int((id - mem<uint32_t>(lead)) & 7);
        to.x += (k & 1 ? 120.f : -120.f) * float((k + 1) / 2);
    }
    if (pilot.onWay) {
        if (apart(me, to) < kThere) {
            pilot.onWay = pilot.leg = false;
            pilot.lookUntil = 0;
            LogPrintf("[HELO] %08X reached its point\n", id);
            if (lead == p && legs > 1) { // on to the next one, as a tank does
                reinterpret_cast<void(__cdecl*)(uint32_t, int, int, int)>(postOrder)(id, 0x30, 0, 0);
                return;
            }
        } else if (state == Holding) {
            go(p, td, to);
            return;
        } else if (state == Closing || state == Attacking) {
            state = Attacking; // from where it is
            if (!pilot.free(me)) go(p, td, to); // still guiding its last missile
            else if (pilot.moveOn(me, now)) {
                LogPrintf("[HELO] %08X flies on, %.0f m to go\n", id, apart(me, to));
                drop(p, td);
                go(p, td, to);
            } else if (!mem<uint32_t>(p + 0x88)) go(p, td, to);
            return;
        } else return;
    }
    // On station. Holding means no contact of its own: look for one that somebody reported.
    if (state != Holding || mem<uint32_t>(p + 0x88) || mem<int>(point + 0x18) == 2) return;
    const Point dest{mem<int>(p + 0x8c) / 256.f, mem<int>(p + 0x94) / 256.f};
    const bool stopped = apart(me, dest) < 60;
    if (stopped && !pilot.lookUntil) pilot.lookUntil = now + kLook;
    const bool looked = pilot.lookUntil && now - pilot.lookUntil >= 0;
    auto prey = find(pilot.prey);
    if (!looked && valid(prey) && mem<uint8_t>(mem<uint32_t>(prey + 0x288) + 0x30)) return;
    if (!looked && now / 100 == before / 100) return; // the list once a second is enough
    prey = contact(p, pilot, route, now);
    if (!prey) {
        pilot.prey = 0;
        if (looked) pilot.lookUntil = 0;
        return; // the stock search around the point
    }
    const auto target = mem<uint32_t>(prey);
    if (!looked && target == pilot.prey) return;
    if (target != pilot.prey) LogPrintf("[HELO] %08X hunts %08X, %.0f m\n", id, target, apart(me, at(prey)));
    pilot.prey = target;
    pilot.lookUntil = 0;
    const int weapon = CombatAIHeloWeapon(p, target);
    go(p, td, hunt(me, at(prey), pilot.side = -pilot.side, CombatAIWeaponReach(weapon)));
}

uint32_t sideOf(uint32_t td) { return mem<uint32_t>(td + 0x30) & 0xc000; }
// Somebody on this side has a missile on its way to it.
bool chased(uint32_t target, uint32_t side) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!valid(o) || mem<int>(o + 0x38) != 6 || mem<uint32_t>(o + 0x88) != target) continue;
        const auto shooter = find(mem<uint32_t>(o + 0x158));
        if (const auto td = valid(shooter) ? data(shooter) : 0; td && sideOf(td) == side) return true;
    }
    return false;
}
bool aircraft(uint32_t p) { return valid(p) && (mem<int>(p + 0x38) == 9 || mem<int>(p + 0x38) == 14); }

// Only the support object's owner creates the platoon. By this call the stock 20-30 s
// scramble timer has expired and the player has picked the target. Leave initial
// PLATOONs (including the range), artillery, and enemy calls alone.
int __cdecl launch(int pid, int x, int z, int heading, int skill, int form, int tx, int tz, int homeX, int homeZ, int slot) {
    using Create = decltype(&launch);
    const auto create = reinterpret_cast<Create>(0x41D630);
    const auto player = find(mem<uint32_t>(addr::g_PlayerVehicleId));
    const bool support = pid == 17 || pid == 18 || pid == 19 || pid == 20 || (pid >= 21 && pid <= 24) || pid == 89 || pid == 90 || pid == 91;
    if (!support || !valid(player) || !data(player) || sideOf(data(player)) != 0x8000)
        return create(pid, x, z, heading, skill, form, tx, tz, homeX, homeZ, slot);
    const Point centre{(mem<int>(addr::g_BattleMinX) + mem<int>(addr::g_BattleMaxX)) / 512.f,
                       (mem<int>(addr::g_BattleMinZ) + mem<int>(addr::g_BattleMaxZ)) / 512.f};
    const auto start = entry(centre, at(player), {tx / 256.f, tz / 256.f});
    const int ax = int(start.lead.x * 256), az = int(start.lead.z * 256);
    const int id = create(pid, ax, az, heading, skill, form, tx, tz, ax, az, slot);
    const auto group = find(id);
    if (!valid(group) || !data(group) || mem<int>(group + 0x38) != 8) return id;
    auto terrain = reinterpret_cast<int(__cdecl*)(int, int)>(addr::MapTerrainHeight);
    for (int i = 1; i < 5; ++i) {
        const auto wing = find(mem<uint32_t>(data(group) + 0x7c + i * 4));
        if (!aircraft(wing) || mem<uint32_t>(wing) >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff)) continue;
        const int offset = (i & 1 ? 1 : -1) * ((i + 1) / 2) * 220 * 256;
        auto& wx = mem<int>(wing + 0x40);
        auto& wz = mem<int>(wing + 0x48);
        const int above = mem<int>(wing + 0x44) - terrain(wx, wz);
        wx = ax + int(start.across.x * offset);
        wz = az + int(start.across.z * offset);
        mem<int>(wing + 0x44) = terrain(wx, wz) + above;
    }
    LogPrintf("[AIR] t=%d flight %d enters at (%d,%d), %.0f m from platoon, target (%d,%d)\n",
              mem<int>(addr::g_GameTicks), pid, ax / 256, az / 256, apart(start.lead, at(player)), tx / 256, tz / 256);
    return id;
}
Point inside(Point to) {
    return {std::clamp(to.x, mem<int>(addr::g_BattleMinX) / 256.f + 90, mem<int>(addr::g_BattleMaxX) / 256.f - 90),
            std::clamp(to.z, mem<int>(addr::g_BattleMinZ) / 256.f + 90, mem<int>(addr::g_BattleMaxZ) / 256.f - 90)};
}

// Break across the line of an incoming missile, preferably behind a rise. A second
// launch can force another turn. Do not keep reacting to a missile that flew past.
bool evade(uint32_t p, Point& to, int now, bool jet) {
    const auto id = mem<uint32_t>(p);
    auto& lock = locks[id];
    if (now >= lock.checkAt) {
        lock.checkAt = now + 20;
        const auto me = at(p);
        const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
        for (int i = 0; i < n; ++i) {
            const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
            if (!valid(o) || mem<int>(o + 0x38) != 6 || mem<uint32_t>(o + 0x88) != id ||
                !combat_ai::SamHitPercent(mem<int>(o + 0x74)) || mem<uint32_t>(o) == lock.incoming) continue;
            const auto from = at(o);
            const float d = apart(me, from);
            if (d > (jet ? 3400 : 3000) || d < 30) continue;
            const float x = (me.x - from.x) / d, z = (me.z - from.z) / d;
            if (x * mem<int>(o + 0x58) + z * mem<int>(o + 0x60) <= 0) continue;
            if (now < lock.breakUntil - 200) break;
            lock.incoming = mem<uint32_t>(o);
            const float leg = jet ? 1200 : 240;
            float best = -1e9f;
            for (int side : {-1, 1}) {
                const auto turn = inside({me.x + side * z * leg + x * leg * .25f, me.z - side * x * leg + z * leg * .25f});
                const auto top = threat::ground({turn.x, turn.z}) + (jet ? 28 : 5);
                float score = apart(turn, me);
                // Continue an existing bank instead of rolling back through the missile's path.
                if (jet) score += side * (z * mem<int>(p + 0x58) - x * mem<int>(p + 0x60)) / 64.f;
                if (!threat::clear({from.x, from.z}, mem<int>(o + 0x44) / 256.f, {turn.x, turn.z}, top)) score += leg;
                if (score > best) { lock.escape = turn; best = score; }
            }
            lock.breakUntil = now + (jet ? 920 : 680);
            reinterpret_cast<void(__cdecl*)(int, int, int, int, int)>(0x408ca0)(
                mem<int>(p + 0x40), mem<int>(p + 0x44), mem<int>(p + 0x48), mem<int>(p + 0x4c), 3);
            LogPrintf("[AIR] t=%d %08X breaks from %08X at %.0f m\n", now, id, lock.incoming, d);
            break;
        }
    }
    if (now >= lock.breakUntil) return false;
    to = lock.escape;
    return true;
}

// Stock chooses its own flight path again on every pass. Change the controls only
// during the turn, so the flight still returns to its assigned target and egress.
void __cdecl jetControls(uint32_t p) {
    const auto td = data(p);
    const auto move = reinterpret_cast<void(__cdecl*)(uint32_t)>(0x41fb00);
    Point turn;
    if (!g_cfg.realisticCombatAI || !td || !mem<uint8_t>(td + 0x30) || mem<int>(td + 0x24) == -1 ||
        mem<uint32_t>(p) >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff) ||
        !evade(p, turn, mem<int>(addr::g_GameTicks), true)) return move(p);
    const int x = std::exchange(mem<int>(p + 0x8c), int(turn.x * 256));
    const int z = std::exchange(mem<int>(p + 0x94), int(turn.z * 256));
    const int y = std::exchange(mem<int>(p + 0x90), 28 * 256);
    move(p);
    mem<int>(p + 0x8c) = x;
    mem<int>(p + 0x94) = z;
    mem<int>(p + 0x90) = y;
}

// Maximum reach (in metres) of any remaining weapon on the jet compatible with `targetTd`, or 0.
float jetWeaponReach(uint32_t td, uint32_t targetTd) {
    if (!td || !targetTd) return 0.f;
    const uint32_t tFlags = mem<uint32_t>(targetTd + 0x30);
    float best = 0.f;
    for (int i = 0; i < 6; ++i) {
        const int wid = mem<int>(td + 0x34 + 4 * i);
        const int ammo = mem<int>(td + 0x4c + 4 * i);
        if (wid < 0 || wid >= 72 || ammo <= 0) continue;
        const uint32_t wRow = 0x46AE38u + uint32_t(wid) * 112u;
        const uint32_t mask = mem<uint32_t>(wRow + 32u);
        if (mask && (tFlags & mask) == 0) continue;
        best = std::max(best, mem<int>(wRow + 8u) / 256.f);
    }
    return best;
}

// Take visible air defenses on the attack axis first. A wingman with another
// clear shot need not spend his missile on the leader's target. Applies to all
// attack jets (A-10, AV-8B Harrier II, Su-25) on either side.
uint32_t __cdecl jetTarget(uint32_t p, uint32_t order, int mode) {
    const auto stock = reinterpret_cast<uint32_t(__cdecl*)(uint32_t, uint32_t, int)>(0x41fef0)(p, order, mode);
    const int unit = mem<int>(p + 0x74);
    const bool attackJet = unit == 62 || unit == 63 || unit == 70;
    const auto td = data(p);
    if (!g_cfg.realisticCombatAI || !attackJet || !stock || !td ||
        mem<uint32_t>(p) >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff)) return stock;
    const uint32_t mySide = sideOf(td);
    if (mySide != 0x4000 && mySide != 0x8000) return stock;
    const uint32_t foeSide = (mySide == 0x8000) ? 0x4000 : 0x8000;
    const auto lead = leader(p, td);
    const auto leadTd = (lead != p && valid(lead) && aircraft(lead)) ? data(lead) : 0u;
    const bool leadAlive = leadTd && sideOf(leadTd) == mySide && mem<uint8_t>(leadTd + 0x30);
    const auto assigned = leadAlive ? mem<uint32_t>(lead + 0x88) : 0u;
    const bool duplicate = assigned == stock || chased(stock, mySide);
    const auto original = find(stock);
    if (!valid(original) || mem<int>(original + 0x38) != 1 ||
        (!duplicate && combat_ai::IsAirDefense(mem<int>(original + 0x74)))) return stock;
    const auto me = at(p);
    const float origReach = jetWeaponReach(td, data(original));
    const bool origInRange = origReach > 0.f && apart(me, at(original)) <= origReach;
    uint32_t best = stock;
    float score = 9500;
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!valid(o) || mem<int>(o + 0x38) != 1 || mem<uint32_t>(o) == stock || mem<uint32_t>(o) == assigned || !data(o) ||
            sideOf(data(o)) != foeSide || !mem<uint8_t>(data(o) + 0x30)) continue;
        const bool aa = combat_ai::IsAirDefense(mem<int>(o + 0x74));
        if ((!aa && !duplicate) || !reinterpret_cast<int(__cdecl*)(uint32_t, uint32_t)>(targetValue)(o, p)) continue;
        const auto him = at(o);
        const float d = apart(me, him);
        if (d < 1200 || d > 9000) continue;
        const float candReach = jetWeaponReach(td, data(o));
        if (candReach <= 0.f) continue;
        if (!duplicate && origInRange && d > candReach) continue;
        const double yaw = std::atan2(me.x - him.x, me.z - him.z);
        if (std::abs(std::remainder(yaw - mem<uint32_t>(p + 0x4c) * (6.283185307179586 / 4294967296.), 6.283185307179586)) > .28) continue;
        const float value = d - (aa ? 2200 : 0);
        if (value < score && !chased(mem<uint32_t>(o), mySide) && CombatAISees(p, o)) { score = value; best = mem<uint32_t>(o); }
    }
    return best;
}

// A look uses the normal optics, smoke and IVIS report, including its LAN message.
// A Kiowa can report a vehicle even when it cannot engage it.
void scout(uint32_t p, Pilot& pilot, int now) {
    if (now < pilot.scoutAt) return;
    pilot.scoutAt = now + 100;
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!valid(o) || mem<int>(o + 0x38) != 1 || !data(o) || !mem<uint8_t>(data(o) + 0x30) ||
            sideOf(data(o)) != 0x4000 || apart(at(p), at(o)) > combat_ai::kScoutReportM) continue;
        CombatAISees(p, o);
    }
}

// Prefer a rise the crew can see over by popping up, close to its present axis.
Point station(Point me, Point him, float range, int side) {
    const float bearing = std::atan2(me.x - him.x, me.z - him.z);
    const float top = threat::ground({him.x, him.z}) + 2;
    Point best = me;
    float score = -1e9f;
    for (float turn : {0.f, .12f, -.12f, .25f, -.25f}) {
        const float a = bearing + side * turn;
        const auto spot = inside({him.x + range * std::sin(a), him.z + range * std::cos(a)});
        const float h = threat::ground({spot.x, spot.z});
        auto sees = [&](float up) { return threat::clear({spot.x, spot.z}, h + up, {him.x, him.z}, top); };
        float value = -apart(me, spot) - 2 * std::abs(apart(spot, him) - range);
        if (!sees(38)) value -= 2000;
        else if (!sees(6)) value += 750;
        if (value > score) { best = spot; score = value; }
    }
    return best;
}

void __cdecl rotorControls(uint32_t p, int above, int mode) {
    const auto move = reinterpret_cast<void(__cdecl*)(uint32_t, int, int)>(0x404630);
    const auto td = flying(p);
    if (!g_cfg.realisticCombatAI || !td || sideOf(td) != 0x8000) return move(p, above, mode);
    const int now = mem<int>(addr::g_GameTicks);
    const auto me = at(p);
    auto& pilot = pilots[mem<uint32_t>(p)];
    if (apache(p) || mem<int>(p + 0x74) == 59) scout(p, pilot, now);
    Point to;
    const bool breaking = evade(p, to, now, false);
    if (breaking) above = 5 * 256;
    else {
        if (!apache(p) || pilot.onWay || mem<int>(orderedPoint(leader(p, td)) + 0x18) == 2)
            return move(p, above, mode);
        const auto target = mem<uint32_t>(p + 0x88);
        const auto prey = find(target ? target : pilot.prey);
        if (!valid(prey) || (mem<int>(prey + 0x38) != 1 && mem<int>(prey + 0x38) != 13) ||
            !data(prey) || !mem<uint8_t>(data(prey) + 0x30)) {
            pilot.watching = 0;
            return move(p, above, mode);
        }
        const auto him = at(prey);
        const float d = apart(me, him);
        if (pilot.watching != mem<uint32_t>(prey) || now >= pilot.shiftAt) {
            const int weapon = CombatAIHeloWeapon(p, mem<uint32_t>(prey));
            if (weapon < 0) return move(p, above, mode);
            const float reach = CombatAIWeaponReach(weapon);
            const float range = firingRange(d, reach);
            pilot.watching = mem<uint32_t>(prey);
            pilot.shiftAt = now + 1200;
            pilot.station = range == d && CombatAISees(p, prey) ? me : station(me, him, range, pilot.side);
        }
        to = pilot.station;
        const bool masking = pilot.masking(now, guiding(p));
        const bool inPosition = apart(me, to) < 500;
        above = (masking || !inPosition ? 6 : 38) * 256;
        if (target && inPosition && !masking && mem<int>(td + 0x18) == Closing) mem<int>(td + 0x18) = Attacking;
    }
    // Close by, his point is where he is: he takes the height and the speed below does the moving.
    const bool there = !breaking && gunship::ownPoint(apart(me, to), mem<int>(p + 0x58) / 256.f, mem<int>(p + 0x60) / 256.f,
                                                     int32_t(mem<uint32_t>(p + 0x4c)) * (6.283185307179586 / 4294967296.));
    const Point point = there ? me : to;
    const int x = std::exchange(mem<int>(p + 0x8c), int(point.x * 256));
    const int z = std::exchange(mem<int>(p + 0x94), int(point.z * 256));
    const float d = std::max(1.f, apart(me, to));
    const float speed = std::min(breaking ? 40.f : 55.f, std::sqrt(5.f * d));
    // Accelerate towards cover, then brake before crossing the firing position.
    const float dx = (to.x - me.x) * speed / d - mem<int>(p + 0x58) / 256.f;
    const float dz = (to.z - me.z) * speed / d - mem<int>(p + 0x60) / 256.f;
    const float dt = std::clamp(mem<int>(addr::g_FrameDelta), 0, 20) / 100.f;
    const float gain = std::min(1.f, (breaking ? 7.f : 3.f) * dt / std::max(.1f, std::hypot(dx, dz)));
    mem<int>(p + 0x58) += int(dx * gain * 256);
    mem<int>(p + 0x60) += int(dz * gain * 256);
    move(p, above, mode);
    mem<int>(p + 0x8c) = x;
    mem<int>(p + 0x94) = z;
}

// Keeps track of the enemy aircraft this crew has in view. Returns the nearest one it noticed that a missile can reach.
uint32_t watch(uint32_t p, uint32_t td, Lock& lock, int now, float nearest, float farthest) {
    const auto me = at(p);
    const float eye = mem<int>(p + 0x44) / 256.f;
    const auto id = mem<uint32_t>(p);
    const int unit = mem<int>(p + 0x74);
    const bool blue = sideOf(td) != 0x4000, jet = mem<int>(p + 0x38) == 14;
    const auto work = find(mem<uint32_t>(p + 0x88));
    const bool busy = valid(work) && !aircraft(work);
    const float dark = CombatAIDark() ? 1.f : 0.f;
    uint32_t best = 0;
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!aircraft(o)) continue;
        const auto other = data(o);
        if (!other || !mem<uint8_t>(other + 0x30) || sideOf(other) == sideOf(td)) continue;
        const auto to = at(o);
        const auto target = mem<uint32_t>(o);
        const float d = apart(me, to);
        const auto bearing = uint32_t(int64_t(std::atan2(double(me.x - to.x), double(me.z - to.z)) * (4294967296. / 6.283185307179586)));
        const float off = std::abs(int32_t(bearing - mem<uint32_t>(p + 0x4c)) * (360.f / 4294967296.f));
        auto it = std::find_if(lock.sky.begin(), lock.sky.end(), [&](const Sighting& s) { return s.id == target; });
        const int since = it != lock.sky.end() && now - it->last <= Sighting::forgets ? it->since : now;
        const auto sight = airSight(blue, busy, dark, unit == 67 || unit == 68, luck(id, target, since));
        // Once noticed it is not lost again at the edge of the view.
        const bool known = it != lock.sky.end() && it->noticed && now - it->last <= Sighting::forgets;
        if (d > sight.range * (known ? 1.2f : 1.f) || off > sight.halfView + (known ? 30 : 0)) continue;
        if (!threat::clear({me.x, me.z}, eye, {to.x, to.z}, mem<int>(o + 0x44) / 256.f)) continue;
        if (it == lock.sky.end()) { lock.sky.push_back({target}); it = lock.sky.end() - 1; }
        it->view(now);
        if (!it->noticed) {
            if (now - it->since < sight.notice) continue;
            it->noticed = true;
            LogPrintf("[AIR] t=%d %s %08X (unit %d) notices %08X (unit %d), %.0f m, %.1f s%s\n", now, blue ? "blue" : "red", id, unit, target,
                      mem<int>(o + 0x74), d, (now - it->since) / 100.f, busy ? ", busy" : "");
        }
        if (d < nearest || d > farthest || off > (jet ? 45 : 79)) continue;
        farthest = d;
        best = o;
    }
    std::erase_if(lock.sky, [&](const Sighting& s) { return now - s.last > 2000; });
    return best;
}
// A crew with nothing more urgent to do puts an anti-aircraft missile on an enemy aircraft. The missile finds its own way,
// so the attack or the flight goes on as if nothing had happened.
void duel(uint32_t p) {
    if (!g_cfg.realisticCombatAI || !aircraft(p)) return;
    const auto td = data(p);
    const bool jet = mem<int>(p + 0x38) == 14;
    if (!td || !mem<int>(td) || !mem<uint8_t>(td + 0x30) || mem<int>(td + 0x24) == -1 || (!jet && mem<int>(td + 0x28) == -1)) return;
    const auto id = mem<uint32_t>(p);
    if (id >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff)) return;
    const int now = mem<int>(addr::g_GameTicks);
    auto& lock = locks[id];
    if (now < lock.nextLook) return;
    lock.nextLook = now + 25;
    int weapon = -1;
    for (int i = 0; i < 6; ++i) {
        const int w = mem<int>(td + 0x34 + 4 * i);
        if ((w == 8 || w == 21) && mem<int>(td + 0x4c + 4 * i) > 0) weapon = w;
    }
    const float closest = weapon < 0 ? 0 : std::max(400.f, mem<int>(0x46AE38u + uint32_t(weapon) * 112u + 4) / 256.f);
    auto foe = watch(p, td, lock, now, closest, weapon < 0 ? 0 : CombatAIWeaponReach(weapon) * .92f);
    // An AGM-65 needs no more help from its aircraft. A Hellfire, an AT-5 or an AT-9 does.
    const bool leaving = mem<int>(td + 0x18) >= (jet ? 5 : int(Leaving));
    if (leaving || (guiding(p) && !(jet && sideOf(td) != 0x4000)) || !gunship::freeHands(p)) foe = 0;
    if (!lock.track(foe ? mem<uint32_t>(foe) : 0, now) || mem<int>(p + 0x144) > now || mem<int>(td + 0x74) > 0 ||
        chased(lock.foe, sideOf(td))) return;

    int yaw = 0, pitch = 0, dist = 0;
    reinterpret_cast<void(__cdecl*)(int, int, int, int, int, int, int*, int*, int*)>(0x4064f0)(
        mem<int>(foe + 0x40), mem<int>(foe + 0x44), mem<int>(foe + 0x48), mem<int>(p + 0x40), mem<int>(p + 0x44), mem<int>(p + 0x48), &yaw, &pitch, &dist);
    const uint32_t fields[] = {p + 0x78, p + 0x7c, p + 0x88, td + 0x68, td + 0x70, td + 0x74, td + 0x80, td + 0xd8};
    int before[8], slots[8];
    for (int i = 0; i < 8; ++i) before[i] = mem<int>(fields[i]), slots[i] = mem<int>(p + 0x15c + 4 * i);
    mem<int>(p + 0x78) = yaw;
    mem<int>(p + 0x7c) = pitch;
    mem<uint32_t>(p + 0x88) = mem<uint32_t>(td + 0x68) = lock.foe;
    mem<int>(td + 0x70) = dist;
    mem<int>(td + 0x74) = mem<int>(td + 0xd8) = 0;
    mem<int>(td + 0x80) = weapon;
    const int fired = reinterpret_cast<int(__cdecl*)(uint32_t)>(shoot)(p);
    for (int i = 0; i < 8; ++i) mem<int>(fields[i]) = before[i];
    if (!fired) { lock.nextShot = now + 100; return; }
    for (int i = 0; i < 8; ++i) mem<int>(p + 0x15c + 4 * i) = slots[i]; // it is not one to guide
    mem<int>(p + 0x144) = std::min(mem<int>(p + 0x144), now + 150);
    lock.nextShot = now + Lock::gap;
    LogPrintf("[AIR] t=%d %s %08X fires %s at %08X, %d m\n", now, sideOf(td) != 0x4000 ? "blue" : "red", id, weapon == 8 ? "a Stinger" : "an SA-16", lock.foe, dist / 256);
}

// A jet that loses its engine or its pilot flies on into the ground and becomes a wreck there. The stock game marks a
// helicopter as destroyed at that point (0x40575F) but forgot the jet, so everybody kept shooting at the wreck.
void crashed(uint32_t p) {
    const auto td = valid(p) ? data(p) : 0;
    if (!td || mem<int>(td + 0x24) != -1 || !mem<uint8_t>(td + 0x30)) return;
    const uint32_t unit = mem<uint32_t>(p + 0x74);
    if (unit >= 128u) return;
    if (mem<int>(p + 0x3c) != mem<int>(0x479A60 + 128u * unit)) return; // still in the air
    mem<uint32_t>(td + 0x30) &= ~0xffu;
    LogPrintf("[AIR] t=%d jet %08X (unit %u) crashed\n", mem<int>(addr::g_GameTicks), mem<uint32_t>(p), unit);
}
void __cdecl farJet(uint32_t p) { // flown by another PC
    reinterpret_cast<void(__cdecl*)(uint32_t)>(stockFarJet)(p);
    crashed(p);
}
void __cdecl flyJet(uint32_t p) {
    if (mem<uint32_t>(addr::g_GameTicks) < lastTick) { pilots.clear(); locks.clear(); lastTick = 0; }
    lastTick = mem<uint32_t>(addr::g_GameTicks);
    duel(p);
    reinterpret_cast<void(__cdecl*)(uint32_t)>(stockJet)(p);
    crashed(p);
}
void __cdecl fly(uint32_t p) {
    const auto now = mem<uint32_t>(addr::g_GameTicks);
    if (now < lastTick) { pilots.clear(); locks.clear(); } // a new battle
    if (const auto td = flying(p)) steer(p, td);
    else if (valid(p) && data(p) && !ours(data(p))) gunship::fly(p);
    duel(p);
    lastTick = now;
    reinterpret_cast<void(__cdecl*)(uint32_t)>(stockFly)(p);
}
// A missile takes up to 20 s to arrive. The stock flight emptied its racks at one tank in that time: now a second
// missile goes to another target, or waits for the result of the first.
int __cdecl fire(uint32_t p) {
    const auto td = flying(p);
    const auto target = td ? mem<uint32_t>(p + 0x88) : 0;
    if (target && inbound(target)) {
        const int weapon = CombatAIHeloWeapon(p, target);
        if (CombatAIGuided(weapon)) {
            const auto it = pilots.find(mem<uint32_t>(p));
            const auto other = it == pilots.end() || guiding(p) ? 0
                             : contact(p, it->second, false, mem<int>(addr::g_GameTicks), CombatAIWeaponReach(weapon));
            if (other) mem<uint32_t>(p + 0x88) = mem<uint32_t>(td + 0x68) = mem<uint32_t>(other);
            return 0;
        }
    }
    const int fired = reinterpret_cast<int(__cdecl*)(uint32_t)>(shoot)(p);
    if (fired && td && apache(p)) pilots[mem<uint32_t>(p)].afterShot = true;
    return fired;
}
int __cdecl hide(uint32_t p, int x, int z) {
    if (flying(p) || gunship::controls(p)) return 0; // it stays with its orders
    return reinterpret_cast<int(__cdecl*)(uint32_t, int, int)>(stockHide)(p, x, z);
}
extern "C" __attribute__((used)) const char* __cdecl HelicopterAction(const char* stock, uint32_t p) {
    const auto td = flying(p);
    if (!td || mem<uint32_t>(p + 0x88)) return stock;
    const auto it = pilots.find(mem<uint32_t>(p));
    if (it == pilots.end()) return stock;
    return it->second.onWay ? "En Route" : it->second.prey ? "Hunting" : "Searching";
}
// The vehicle is still in EAX when the page asks for the text.
__attribute__((naked)) void actionText() {
    asm volatile("pushl %%eax\n\t"
                 "pushl 8(%%esp)\n\t"
                 "call _HelicopterAction\n\t"
                 "addl $8, %%esp\n\t"
                 "ret\n\t" ::: "memory");
}
} // namespace

void reset() { pilots.clear(); locks.clear(); lastTick = 0; }
bool noticed(uint32_t observer, uint32_t target) {
    const auto id = mem<uint32_t>(observer);
    if (id >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff)) return true;
    const auto it = locks.find(id);
    if (it == locks.end()) return false;
    const int now = mem<int>(addr::g_GameTicks);
    for (const auto& s : it->second.sky) if (s.id == mem<uint32_t>(target)) return s.noticed && now - s.last <= Sighting::forgets;
    return false;
}
bool takes(uint32_t p, int weapon) {
    const auto td = flying(p);
    const auto it = td ? pilots.find(mem<uint32_t>(p)) : pilots.end();
    const auto target = td ? find(mem<uint32_t>(p + 0x88)) : 0;
    if (it == pilots.end() || !valid(target)) return true;
    if (guiding(p)) return true;
    const auto lead = leader(p, td);
    if (!it->second.onWay && mem<int>(target + 0x38) == 13 && hasHellfires(p) &&
        apart(at(p), at(target)) > CombatAIWeaponReach(weapon)) return false;
    if (it->second.onWay && mem<int>(orderedPoint(lead) + 0x18) == 2) return false; // holds its fire
    return it->second.takes(at(p), at(target), CombatAIWeaponReach(weapon), onRoute(lead));
}
} // namespace helicopter

void HelicopterInstallHooks() {
    using namespace helicopter;
    if (GetEnvironmentVariableA("M1TP2_STOCK_FLIGHT", nullptr, 0)) return; // to compare
    gunship::install();
    LogPrintf("[AIR] Called flights %s\n", InstallCallVerified(0x42D847, 0x41D630, reinterpret_cast<void*>(&launch)) ? "OK" : "SKIP");
    bool ok = InstallCallVerified(flySite, stockFly, reinterpret_cast<void*>(&fly)) &&
                    InstallCallVerified(hideSite, stockHide, reinterpret_cast<void*>(&hide));
    shoot = fireSites[0] + 5 + mem<uint32_t>(fireSites[0] + 1);
    for (auto site : fireSites) ok &= InstallCallVerified(site, shoot, reinterpret_cast<void*>(&fire));
    const bool jets = InstallCallVerified(jetSite, stockJet, reinterpret_cast<void*>(&flyJet)) &&
                      InstallCallVerified(farJetSite, stockFarJet, reinterpret_cast<void*>(&farJet));
    bool controls = InstallCallVerified(0x420A69, 0x41FB00, reinterpret_cast<void*>(&jetControls)) &&
                    InstallCallVerified(0x4056DE, 0x404630, reinterpret_cast<void*>(&rotorControls));
    for (auto site : {0x420D45, 0x420DDE})
        controls &= InstallCallVerified(site, 0x41FEF0, reinterpret_cast<void*>(&jetTarget));
    LogPrintf("[AIR] Flight controls %s\n", controls ? "OK" : "SKIP");
    LogPrintf("[AIR] Jets %s\n", jets ? "OK" : "SKIP");
    int text = 0;
    for (auto site : textSites) text += InstallCallVerified(site, stockText, reinterpret_cast<void*>(&actionText));
    LogPrintf("[HELO] Orders and hunting %s, IVIS text %d/2\n", ok ? "OK" : "SKIP", text);
}
} // namespace m1

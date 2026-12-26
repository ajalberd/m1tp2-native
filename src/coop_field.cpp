#include "coop_field.h"
#include "spatial_audio.h"
#include "campaign_coop.h"
#include "common.h"
#include "hit_feedback.h"
#include "net_lan.h"
#include "overlay_ui.h"
#include "patch.h"
#include "proving_grounds.h"
#include "radio_chatter.h"
#include "strongpoint.h"
#include "threat.h"
#include "world_dynamic.h"
#include <algorithm>
#include <map>
#include <unordered_map>
#include <windows.h>

namespace m1::coop {
namespace {
Field sent, received;
bool haveSent = false, haveField = false, dirty = false, warned = false;
uint32_t loadsAtStart = 0, appliedLoad = 0;
DWORD lastSend = 0;
Platoon crews;
bool sentCrews = false, haveCrews = false;
int asked = 0;
DWORD lastAsk = 0;
std::map<uint32_t, int> batteries; // host: the state each battery or flight was last sent with
int bursts = 0;
War lastWar;
bool haveWar = false, warNews = false;
Order heardOrder;
Targets heardTargets;
bool haveOrder = false, haveTargets = false;
DirectorOpInfo sentOrder;
DirectorHvtStatus sentTargets;
template <class T> bool take(T& out, const void* data, uint32_t len) {
    if (len != sizeof out) return false;
    std::memcpy(&out, data, sizeof out);
    return true;
}
void shareOrder() {
    Order o;
    CampaignDirectorGetOp(o.op);
    dynamic::ActiveMission am{};
    if (dynamic::activeMission(am)) std::snprintf(o.op.rewardNote, sizeof o.op.rewardNote, "+%d CP (%s)", am.rewardCp, am.sectorName);
    if (std::memcmp(&o.op, &sentOrder, sizeof sentOrder)) {
        std::memcpy(&sentOrder, &o.op, sizeof sentOrder);
        NetLanSendBattle(&o, sizeof o);
    }
    Targets t;
    CampaignDirectorGetHvtStatus(t.hvt);
    t.hvt.justMetThreshold = false; // the wingman's own screen decides that
    if (std::memcmp(&t.hvt, &sentTargets, sizeof sentTargets)) {
        std::memcpy(&sentTargets, &t.hvt, sizeof sentTargets);
        NetLanSendBattle(&t, sizeof t);
    }
}
struct Muzzle { uint32_t until = 0, changed = 0; int burst = 0; };
struct Lookout { Hatch says; uint32_t at = 0; };
std::unordered_map<uint32_t, Lookout> lookouts; // the other players' commanders
Hatch saidHatch;
uint32_t saidAt = 0;
constexpr uint32_t hatchExpires = 1000; // ticks without news. His PC repeats itself every 300
std::unordered_map<uint32_t, Muzzle> muzzles; // machine guns of vehicles that other PCs run
unsigned gunShots = 0, gunLit = 0;
resupply::Status truck, supply; // as last sent, and as last heard
bool haveSupply = false;

// A wingman speaks only for the vehicles its own PC runs.
bool theirs(uint32_t id, uint32_t from) { return playerTank(from) >= 2 && int(id >> 24) == playerTank(from); }
bool local(uint32_t id) { return id >> 24 == (mem<uint32_t>(addr::g_LocalMachineId) & 0xff); }
int nears = 0;
bool inBattle() {
    return g_stats.inGlide3D && mem<int32_t>(0x4891D0) != 0 && mem<int32_t>(0x4810C0) != 0 &&
           fieldworks::loads != loadsAtStart;
}
void sendCrews() {
    Platoon out;
    if (!damage::platoonWear(out.wear)) return; // not loaded yet
    out.crews = crew::rosters(out.roster);
    if (!out.valid()) { LogPrintf("[FIELD] Crews not sent, the record is invalid\n"); out = Platoon{}; }
    NetLanSendBattle(&out, sizeof out);
    LogPrintf("[FIELD] Sent crews=%u, wear %d/%d/%d/%d\n", out.crews, damage::hullDamage(out.wear[0]), damage::hullDamage(out.wear[1]),
              damage::hullDamage(out.wear[2]), damage::hullDamage(out.wear[3]));
    sentCrews = true;
}
template <class Visit> void ownObjects(Visit visit) {
    const int n = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (p >= 0x10000 && p < 0x80000000 && mem<uint32_t>(p) >> 24 == (mem<uint32_t>(addr::g_LocalMachineId) & 0xff))
            visit(p, mem<int32_t>(p + 0x38));
    }
}
// The stock game sends a battery every 30 to 40 seconds. A wingman's map would show guns as ready long
// after someone else had used them.
void watchBatteries() {
    ownObjects([](uint32_t p, int type) {
        const auto data = mem<uint32_t>(p + 0x288);
        if (type != 10 || data < 0x10000 || data >= 0x80000000) return;
        const int state = mem<int32_t>(data + 0x58);
        const auto [it, fresh] = batteries.try_emplace(mem<uint32_t>(p), state);
        if (!fresh && it->second == state) return;
        it->second = state;
        mem<int32_t>(p + 0x14c) = 0;
    });
}
void host() {
    if (!range::lan()) {
        if (!sentCrews) sendCrews();
        shareOrder();
    }
    watchBatteries();
    if (const auto s = resupply::status(); s != truck) {
        const Supply out{Note::Supply, s};
        if (s.valid()) NetLanSendBattle(&out, sizeof out);
        else LogPrintf("[FIELD] Ammo truck not sent, racks %d %d %d %d %d %d\n", s.full[0][0], s.full[0][1], s.full[0][2],
                       s.full[0][3], s.full[0][4], s.full[0][5]);
        truck = s;
    }
    const DWORD now = GetTickCount();
    if (haveSent && now - lastSend < 200) return;
    const Field field = describe(WorldDynamicGround());
    if (haveSent && !std::memcmp(&field, &sent, sizeof field)) return;
    Field wire = field;
    const uint32_t tick = mem<uint32_t>(addr::g_GameTicks);
    for (uint32_t i = 0; i < wire.bunkers; ++i) wire.fort[i].hitAt = tick - wire.fort[i].hitAt;
    if (!wire.valid()) {
        LogPrintf("[FIELD] Not sent, the battlefield record is invalid\n");
        lastSend = now + 5000;
        return;
    }
    NetLanSendBattle(&wire, sizeof wire);
    if (!haveSent || field.works != sent.works || field.bunkers != sent.bunkers || field.goals != sent.goals)
        LogPrintf("[FIELD] Sent %u works, %u bunkers, %u objectives, ground %08X\n", wire.works, wire.bunkers, wire.goals, wire.ground);
    sent = field;
    haveSent = true;
    lastSend = now;
}
// The stock game sends each object whole once every 12 seconds and small changes in between. A PC that
// finished loading just after that had no tank to take over until the next one.
void sendAll() {
    int count = 0;
    ownObjects([&](uint32_t p, int type) {
        if (type == 8 || type == 10) mem<int32_t>(p + 0x14c) = 0; // platoons, batteries and flights on call
        if (type != 1 && type != 9 && type != 13 && type != 14) return;
        mem<int32_t>(p + 0x14c) = mem<int32_t>(p + 0x150) = 0;
        ++count;
    });
    damage::resend();
    LogPrintf("[FIELD] A player joined the battle, sending %d unit(s) in full\n", count);
}
// An order to a battery runs on the caller's PC as well as its owner's. Each fired the mission, so a
// wingman's call brought twice the shells. Only the owner acts on it now.
using Order = void(__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
constexpr uint32_t supportOrder = 0x42D900, supportOrderRef = 0x42E744; // set as SpawnObject makes a battery
void __cdecl orderSupport(uint32_t p, uint32_t order, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f) {
    if (NetLanSessionActive() && mem<uint32_t>(p) >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff)) return;
    reinterpret_cast<Order>(supportOrder)(p, order, a, b, c, d, e, f);
}
bool haveTank() {
    const auto id = mem<uint32_t>(addr::g_PlayerVehicleId);
    return id && id >> 24 == (mem<uint32_t>(addr::g_LocalMachineId) & 0xff);
}
void wingman() {
    if (asked < 5 && (!asked || !haveTank()) && (!asked || GetTickCount() - lastAsk > 1500)) {
        ++asked;
        lastAsk = GetTickCount();
        const Note ready = Note::Ready;
        NetLanSendBattle(&ready, sizeof ready);
        LogPrintf("[FIELD] In the battle, asked for all units (%d)\n", asked);
    }
    if (std::exchange(haveSupply, false)) resupply::follow(supply);
    if (!haveField || (!dirty && appliedLoad == fieldworks::loads)) return;
    const uint32_t now = mem<uint32_t>(addr::g_GameTicks);
    const bool first = appliedLoad != fieldworks::loads;
    apply(received, now, [](uint32_t id, bool light) { if (!range::lan()) strongpoint::bunkerStruck(id, light); });
    objectives::Plan plan;
    objectives::Progress progress;
    plan.count = int(received.goals);
    progress.banked = received.banked;
    plan.hold = received.hold;
    plan.push = received.hold == 2;
    progress.garrison = int(received.garrison);
    progress.hit = int(received.hit);
    for (int i = 0; i < plan.count; ++i) {
        const auto& g = received.goal[i];
        auto& p = plan.goals[i];
        p.kind = objectives::Kind(g.kind); p.type = g.type; p.gx = g.gx; p.gz = g.gz; p.plain = g.plain;
        std::memcpy(p.name, g.name, sizeof p.name);
        progress.done[i] = g.done;
    }
    objectives::follow(plan, progress);
    dirty = false;
    appliedLoad = fieldworks::loads;
    const uint32_t ground = WorldDynamicGround();
    if (first) LogPrintf("[FIELD] Built %u works, %u bunkers, %u objectives, ground %08X %s\n", received.works, received.bunkers,
                         received.goals, ground, ground == received.ground ? "matches the host" : "DIFFERS FROM THE HOST");
    if (ground != received.ground && !std::exchange(warned, true))
        OverlayShowToast("Your battlefield differs from the host's. Please send both logs.", 8000);
}
// A wire-guided missile steers from its launcher, and the game reads that vehicle without checking for it.
// A PC that joins a battle can hear of the missile first. It waits in place for the launcher to arrive.
constexpr uint32_t flyMissile = 0x408090, flyMissileRef = 0x42E6B2;
void __cdecl followMissile(uint32_t p) {
    const auto guidance = mem<int32_t>(0x46AE60 + mem<int32_t>(p + 0x74) * 0x70);
    if (guidance == 1 && !reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(0x42B760)(p)) return;
    reinterpret_cast<void(__cdecl*)(uint32_t)>(flyMissile)(p);
}

// ---- Smooth movement of other players' vehicles ----
// The stock game moves a vehicle to each update at once, and sends one every few seconds. Here the
// difference between where it is shown and where it really is gets spread over the time to the next update.
// The update itself is kept apart from the shown state (+0x618), so later small updates still fit.
constexpr uint32_t fullUpdate = 0x457A60, fullUpdateRef = 0x457F5A, smallUpdate = 0x457BD0, smallUpdateRef = 0x458014;
constexpr int parts[] = {0x40, 0x48, 0x4c, 0x78, 0x7c, 0x44, 0x50, 0x54}; // x, z, hull, turret, gun, then height, pitch, roll
struct Glide {
    int32_t gap[8]{};   // shown minus true, still to go
    uint32_t at = 0;    // tick of the last update
    uint32_t end = 0;   // tick at which the gap is closed
};
std::unordered_map<uint32_t, Glide> glides;
struct { uint32_t updates, snaps, steps, pushes; float jump, step, turret; int32_t x, z, yaw; uint32_t tick, id, before; } motion{};
uint32_t glideTick;
bool rough() { static const bool off = GetEnvironmentVariableA("M1TP2_LAN_ROUGH", nullptr, 0) != 0; return off; }
bool remote(uint32_t p) { return mem<uint32_t>(p) >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff); }
// The ground sets height and tilt of everything but aircraft.
int partsOf(int type) { return type == 9 || type == 14 ? 8 : type == 1 || type == 13 ? 5 : 0; }
template <uint32_t stock> void __cdecl update(uint32_t p, void* data) {
    const auto now = mem<uint32_t>(addr::g_GameTicks);
    const auto id = mem<uint32_t>(p);
    const auto known = glides.find(id);
    const int n = known != glides.end() && remote(p) ? partsOf(mem<int32_t>(p + 0x38)) : 0;
    int32_t was[8]{};
    for (int i = 0; i < n; ++i) was[i] = mem<int32_t>(p + parts[i]);
    reinterpret_cast<void(__cdecl*)(uint32_t, void*)>(stock)(p, data);
    auto& g = known != glides.end() ? known->second : glides[id];
    const uint32_t since = now - std::exchange(g.at, now);
    std::memset(g.gap, 0, sizeof g.gap);
    if (n != partsOf(mem<int32_t>(p + 0x38))) return;
    for (int i = 0; i < n; ++i) g.gap[i] = int32_t(uint32_t(was[i]) - uint32_t(mem<int32_t>(p + parts[i])));
    const float off = n ? std::hypot(float(g.gap[0]), float(g.gap[1])) / 256 : 0;
    const auto type = mem<int32_t>(p + 0x38);
    ++motion.updates;
    if (off > (type == 1 || type == 13 ? 20.f : 80.f)) ++motion.snaps; // lost touch: go there at once
    else if (n && !rough()) {
        motion.jump = std::max(motion.jump, off);
        for (int i = 0; i < n; ++i) mem<int32_t>(p + parts[i]) = was[i];
        g.end = now + std::clamp(since + 5, 15u, 60u);
        return;
    }
    std::memset(g.gap, 0, sizeof g.gap);
}
void glide() {
    const auto now = mem<uint32_t>(addr::g_GameTicks);
    const uint32_t dt = now - std::exchange(glideTick, now);
    if (!dt || dt > 1000) return;
    const int n = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    for (int k = 0; k < n; ++k) {
        const auto p = mem<uint32_t>(addr::g_ObjectSlots + 4 * k);
        if (p < 0x10000 || p >= 0x80000000) continue;
        const int type = mem<int32_t>(p + 0x38);
        const auto id = mem<uint32_t>(p);
        if (!remote(p)) {
            // Players watch each other's tanks closely: five updates a second. Others on the move get two.
            if (type != 1 || rough()) continue;
            const auto data = mem<uint32_t>(p + 0x288);
            if (data < 0x10000 || data >= 0x80000000 || !mem<uint8_t>(data + 0x30)) continue;
            const bool mine = id == mem<uint32_t>(addr::g_PlayerVehicleId);
            const bool moving = std::abs(mem<int32_t>(p + 0x70)) > 64;
            const auto next = int32_t(now) + (mine ? 20 : 50);
            if ((mine || moving) && mem<int32_t>(p + 0x14c) > next) mem<int32_t>(p + 0x14c) = next;
            continue;
        }
        const int count = partsOf(type);
        const auto it = count ? glides.find(id) : glides.end();
        if (it == glides.end()) continue;
        auto& g = it->second;
        const int32_t left = int32_t(g.end - (now - dt));
        const double share = left <= int32_t(dt) ? 1. : double(dt) / left;
        for (int i = 0; i < count; ++i) {
            const auto step = int32_t(g.gap[i] * share);
            mem<uint32_t>(p + parts[i]) -= uint32_t(step);
            g.gap[i] -= step;
        }
        // For the log: the largest sudden change of another player's tank, as a speed.
        if (type == 1 && id >> 24 == (NetLanIsHost() ? 2u : 1u)) {
            auto& m = motion;
            const int32_t x = mem<int32_t>(p + 0x40), z = mem<int32_t>(p + 0x48), yaw = mem<int32_t>(p + 0x78);
            const auto data = mem<uint32_t>(p + 0x288);
            const bool playing = data >= 0x10000 && data < 0x80000000 && mem<int32_t>(data + 0xe8) == int(id >> 24);
            if (playing) {
                if (m.id == id && m.tick == now - dt) {
                    // Only what the tank's own speed does not explain is a jump. After a slow frame the clock and the
                    // movement can be one frame apart. The game also pushes two vehicles that touch 1 m apart.
                    const float mx = float(x - m.x) / 256, mz = float(z - m.z) / 256;
                    const float vx = float(mem<int32_t>(p + 0x58)) / 25600, vz = float(mem<int32_t>(p + 0x60)) / 25600; // a tick
                    const float off = std::min(std::hypot(mx - vx * m.before, mz - vz * m.before), std::hypot(mx - vx * dt, mz - vz * dt));
                    const bool pushed = std::abs(off - 1) < .1f;
                    const float jump = pushed ? 0 : off;
                    ++m.steps;
                    m.pushes += pushed;
                    if (jump > .3f)
                        LogPrintf("[FIELD] Tank %u jumped: %.2f m in %u or %u ticks at %.1f m/s, tick %u\n", id >> 24, std::hypot(mx, mz),
                                  m.before, dt, std::hypot(vx, vz) * 100, now);
                    m.step = std::max(m.step, jump);
                    m.turret = std::max(m.turret, std::abs(float(int32_t(uint32_t(yaw) - uint32_t(m.yaw)))) * (360.f / 4294967296.f));
                }
                m.id = id; m.x = x; m.z = z; m.yaw = yaw; m.tick = now; m.before = dt;
            }
        }
    }
}
bool installMotion() {
    if (!InstallCallVerified(fullUpdateRef, fullUpdate, reinterpret_cast<void*>(&update<fullUpdate>)) ||
        !InstallCallVerified(smallUpdateRef, smallUpdate, reinterpret_cast<void*>(&update<smallUpdate>))) return false;
    if (rough()) return true; // as the stock game does it, to compare
    // Positions went out rounded down to whole metres. Send them to a sixteenth of one.
    const uint32_t whole = 0xffffff00, fine = 0xfffffff0;
    for (uint32_t at : {0x4581B9u, 0x4581C5u, 0x4581D1u, 0x4583F6u, 0x458402u, 0x45840Eu})
        if (mem<uint8_t>(at) != 0x25 || mem<uint32_t>(at + 1) != whole || !WriteBytes(at + 1, &fine, sizeof fine)) return false;
    return true;
}
} // namespace

bool installSupport() {
    if (!installMotion()) LogPrintf("[FIELD] Smooth movement not available on this game version\n");
    if (mem<uint32_t>(supportOrderRef) != supportOrder) return false;
    if (mem<uint32_t>(flyMissileRef) != flyMissile) return false;
    const auto fly = reinterpret_cast<uint32_t>(&followMissile);
    const auto hook = reinterpret_cast<uint32_t>(&orderSupport);
    return WriteBytes(flyMissileRef, &fly, sizeof fly) && WriteBytes(supportOrderRef, &hook, sizeof hook);
}
// A vehicle's record carries the rounds left in its machine gun burst, and the model shows a flash while there
// are any. Only the owner's PC counts them down, so here a gun caught in a burst would flash until the next record.
void darkenGuns() {
    const int n = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    const uint32_t now = mem<uint32_t>(addr::g_GameTicks), here = mem<uint32_t>(addr::g_LocalMachineId) & 0xff;
    for (int i = 0; i < n; ++i) {
        const auto p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (p < 0x10000 || p >= 0x80000000 || mem<int32_t>(p + 0x38) != 1 || mem<uint32_t>(p) >> 24 == here) continue;
        const auto td = mem<uint32_t>(p + 0x288);
        if (td < 0x10000 || td >= 0x80000000) continue;
        auto& m = muzzles[mem<uint32_t>(p)];
        const bool lit = int32_t(m.until - now) > 0 && mem<uint8_t>(td + 0x30);
        mem<int32_t>(td + 0x134) = lit; // the commander's .50 cal
        gunLit += lit;
        auto& burst = mem<int32_t>(td + 0x74); // the vehicle's own gun
        if (burst > 0 && burst != m.burst) { m.burst = burst; m.changed = now; }
        else if (burst > 0 && now - m.changed > 100) burst = 0; // m.burst stays, so the same record does not light it again
    }
}
void fieldReset() {
    if (gunShots) LogPrintf("[FIELD] Commanders' guns of other tanks: %u rounds, flash in %u frames\n", gunShots, gunLit);
    gunShots = gunLit = 0;
    muzzles.clear();
    lookouts.clear();
    saidHatch = {};
    saidAt = 0;
    if (motion.updates) LogPrintf("[FIELD] Movement: %u updates, %u snaps, largest gap %.1f m. Other player's tank: %u steps, %u pushes, "
                                  "largest jump %.2f m and turret %.2f deg\n", motion.updates, motion.snaps, motion.jump,
                                  motion.steps, motion.pushes, motion.step, motion.turret);
    motion = {};
    glides.clear();
    haveSent = haveField = dirty = warned = sentCrews = haveCrews = false;
    asked = bursts = nears = 0;
    batteries.clear();
    truck = {};
    haveSupply = haveOrder = haveTargets = false;
    std::memset(&sentOrder, 0, sizeof sentOrder);
    std::memset(&sentTargets, 0, sizeof sentTargets);
    if (!NetLanIsHost()) resupply::newBattle(); // no platoon of its own to reset it
    loadsAtStart = appliedLoad = fieldworks::loads;
}
void fieldTick() {
    if (!NetLanSessionActive() || !inBattle()) return;
    glide();
    darkenGuns();
    if (hosting()) host();
    else if (!NetLanIsHost()) wingman();
}
void fieldNote(uint32_t from, const void* data, uint32_t len) {
    Note note{};
    if (len < sizeof note) return;
    std::memcpy(&note, data, sizeof note);
    if (note == Note::Field && len == sizeof(Field) && !NetLanIsHost()) {
        Field in;
        std::memcpy(&in, data, sizeof in);
        if (!in.valid()) { LogPrintf("[FIELD] Ignored an invalid battlefield record\n"); return; }
        received = in;
        haveField = dirty = true;
    } else if (note == Note::Hit && len == sizeof(Hit) && hosting() && inBattle()) {
        Hit hit;
        std::memcpy(&hit, data, sizeof hit);
        LogPrintf("[FIELD] Bunker %08X struck by %08X, weapon %d\n", hit.shelter, from, hit.weapon);
        range::strikeBunker(hit.shelter, hit.weapon, 0);
    } else if (note == Note::Shot && len == sizeof(Shot) && inBattle()) {
        Shot shot;
        std::memcpy(&shot, data, sizeof shot);
        fieldworks::reveal(shot.x, shot.z, mem<uint32_t>(addr::g_GameTicks));
        if (hosting()) NetLanSendBattle(&shot, sizeof shot, from);
    } else if (note == Note::Flash && len == sizeof(Flash) && hosting() && inBattle()) {
        Flash flash;
        std::memcpy(&flash, data, sizeof flash);
        const auto p = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(flash.id);
        // The gun's reload clock is not part of the stock update. Night spotting reads the flash from it.
        if (theirs(flash.id, from) && p >= 0x10000 && p < 0x80000000 && mem<uint32_t>(p) == flash.id && mem<int32_t>(p + 0x38) == 1) {
            mem<uint32_t>(p + 0x144) = mem<uint32_t>(addr::g_GameTicks) + 700;
            threat::flash(flash.id);
        }
    } else if (note == Note::Near && inBattle()) {
        Near in;
        if (!take(in, data, len) || !in.valid()) return;
        if (local(in.victim)) {
            threat::hear(in.victim, in.shooter, in.delay, in.x, in.z, in.hit != 0);
            if (!nears++) LogPrintf("[FIELD] First near miss from another PC, %08X at %08X\n", in.shooter, in.victim);
        } else if (hosting()) NetLanSendBattle(&in, sizeof in, from);
    } else if (note == Note::HeavyGun && len == sizeof(HeavyGun) && inBattle()) {
        HeavyGun in;
        std::memcpy(&in, data, sizeof in);
        if (hosting() && !theirs(in.id, from)) return;
        muzzles[in.id].until = mem<uint32_t>(addr::g_GameTicks) + 20; // the next round follows after 10
        if (const auto p = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(in.id); p >= 0x10000 && p < 0x80000000)
            SpatialAudioPlayOneShot(kSoundHeavyRound, mem<int32_t>(p + 0x40), mem<int32_t>(p + 0x44) + 468, mem<int32_t>(p + 0x48));
        ++gunShots;
        if (hosting()) NetLanSendBattle(&in, sizeof in, from);
    } else if (note == Note::Hatch && len == sizeof(Hatch) && inBattle()) {
        Hatch in;
        std::memcpy(&in, data, sizeof in);
        if (!in.id || in.up > 1 || in.aims > 1 || (hosting() && !theirs(in.id, from))) return;
        auto& l = lookouts[in.id];
        if (l.says.up != in.up) LogPrintf("[FIELD] Commander of %08X is %s\n", in.id, in.up ? "up" : "down");
        l = {in, mem<uint32_t>(addr::g_GameTicks)};
        if (hosting()) NetLanSendBattle(&in, sizeof in, from);
    } else if (note == Note::Damage && len == sizeof(Damage) && inBattle()) {
        Damage in;
        std::memcpy(&in, data, sizeof in);
        if (!in.report.valid() || (hosting() && !theirs(in.report.id, from))) return;
        damage::hear(in.report);
        if (hosting()) NetLanSendBattle(&in, sizeof in, from);
    } else if (note == Note::Ready && len == sizeof(Note) && inBattle()) {
        sendAll();
        if (hosting()) {
            NetLanSendBattle(&note, sizeof note, from);
            shareRange();
            haveSent = sentCrews = false; // the ground, the crews and the truck once more
            truck = {};
            std::memset(&sentOrder, 0, sizeof sentOrder);
            std::memset(&sentTargets, 0, sizeof sentTargets);
        }
    } else if (note == Note::Platoon && len == sizeof(Platoon) && !NetLanIsHost()) {
        Platoon in;
        std::memcpy(&in, data, sizeof in);
        if (!in.valid()) { LogPrintf("[FIELD] Ignored an invalid crew record\n"); return; }
        crews = in;
        haveCrews = true;
        LogPrintf("[FIELD] Received crews=%u\n", in.crews);
    } else if (note == Note::Burst && len == sizeof(Burst) && inBattle()) {
        Burst in;
        std::memcpy(&in, data, sizeof in);
        if (!in.valid()) return;
        // A wingman reports only its own tank's rounds. Every battery and aircraft is the host's.
        if (hosting() && (in.artillery || !theirs(in.shooter, from))) return;
        if (in.artillery && !bursts++) LogPrintf("[FIELD] First shell from another PC, weapon %d\n", in.weapon);
        HitFeedbackRemoteImpact(in.weapon, in.shooter, in.struck, in.x, in.y, in.z, in.artillery);
        if (hosting()) NetLanSendBattle(&in, sizeof in, from);
    } else if (note == Note::Call && len == sizeof(Call) && !NetLanIsHost() && inBattle()) {
        Call in;
        std::memcpy(&in, data, sizeof in);
        if (!in.valid()) return;
        LogPrintf("[FIELD] Radio from the host, phrase %u\n", in.phrase);
        RadioHear(in.side, in.phrase, in.args);
    } else if (note == Note::Guns && len == sizeof(Note) && !NetLanIsHost() && inBattle()) {
        OverlayShowToast("NATO artillery is firing on the enemy.", 4500);
    } else if (note == Note::Over && !NetLanIsHost() && inBattle()) {
        hostLeft();
    } else if (note == Note::Word && !NetLanIsHost() && inBattle()) {
        Word in;
        if (!take(in, data, len)) return;
        in.text[sizeof in.text - 1] = 0;
        OverlayShowToast(in.text, std::min(in.time, 15000u));
    } else if (note == Note::Order && !NetLanIsHost()) {
        if (!take(heardOrder, data, len)) return;
        auto& o = heardOrder.op;
        for (char* s : {o.posture + sizeof o.posture, o.title + sizeof o.title, o.landmark + sizeof o.landmark, o.hvts + sizeof o.hvts,
                        o.allies + sizeof o.allies, o.supportNote + sizeof o.supportNote, o.rewardNote + sizeof o.rewardNote})
            s[-1] = 0;
        if (!haveOrder) LogPrintf("[FIELD] Orders from the host: %s\n", o.title);
        haveOrder = true;
    } else if (note == Note::Targets && !NetLanIsHost()) {
        const bool first = !haveTargets, met = !first && heardTargets.hvt.thresholdMet;
        if (!take(heardTargets, data, len)) return;
        auto& h = heardTargets.hvt;
        h.label[sizeof h.label - 1] = h.bannerText[sizeof h.bannerText - 1] = 0;
        h.justMetThreshold = !first && h.thresholdMet && !met;
        haveTargets = true;
    } else if (note == Note::War && !NetLanIsHost()) {
        War in;
        if (!take(in, data, len)) return;
        if (!in.valid()) { LogPrintf("[FIELD] Ignored an invalid campaign report\n"); return; }
        std::memcpy(&lastWar, &in, sizeof in);
        haveWar = warNews = true;
        LogPrintf("[FIELD] Campaign report: %s, day %d, %s\n", in.report.sectorName, in.slot.clock.day(), in.report.won ? "won" : "not won");
    } else if (note == Note::Supply && len == sizeof(Supply) && !NetLanIsHost()) {
        Supply in;
        std::memcpy(&in, data, sizeof in);
        if (in.truck.valid()) { supply = in.truck; haveSupply = true; }
    } else if (note == Note::SupplyCall && len == sizeof(Note) && hosting() && inBattle()) {
        resupply::requestFrom(playerTank(from));
    } else if (note == Note::RangeLine && range::lan() && inBattle()) {
        RangeLine in;
        if (!take(in, data, len) || in.line.kind > 3) return;
        in.line.text[sizeof in.line.text - 1] = 0;
        for (char* s = in.line.text; *s; ++s) if (*s < ' ' || *s > '~') *s = '?';
        range::hear(in.line);
        if (hosting()) NetLanSendBattle(&in, sizeof in, from);
    } else if (note == Note::Range && !NetLanIsHost()) {
        Range in;
        range::Setup setup;
        if (!take(in, data, len) || in.setup[sizeof in.setup - 1] || !setup.decode(in.setup)) return;
        range::follow(setup);
    } else if (note == Note::Crew && len == sizeof(Crew) && hosting()) {
        Crew in;
        std::memcpy(&in, data, sizeof in);
        if (int(in.slot) + 1 == playerTank(from)) crew::hear(in.slot, in.done);
    }
}
bool reportHit(uint32_t shelter, int weapon) {
    if (!NetLanSessionActive() || NetLanIsHost()) return false;
    // A coax belt lands ten rounds a second. Four reports a second keep the crew down.
    static uint32_t lastShelter;
    static DWORD last;
    const DWORD now = GetTickCount();
    const auto* s = bunker::find(shelter);
    const bool light = s && bunker::effect(weapon, s->friendly) == bunker::Effect::Suppress;
    if (light && shelter == lastShelter && now - last < 250) return true;
    if (light) { lastShelter = shelter; last = now; }
    const Hit hit{Note::Hit, shelter, weapon};
    NetLanSendBattle(&hit, sizeof hit);
    return true;
}
void shareShot(float x, float z) {
    if (!NetLanSessionActive()) return;
    const Shot shot{Note::Shot, x, z};
    NetLanSendBattle(&shot, sizeof shot);
}
void shareFlash(uint32_t shooter) {
    if (!NetLanSessionActive() || NetLanIsHost()) return;
    const Flash flash{Note::Flash, shooter};
    NetLanSendBattle(&flash, sizeof flash);
}
bool shareNear(uint32_t victim, uint32_t shooter, int delay, float x, float z, bool hit) {
    if (!NetLanSessionActive() || local(victim)) return false;
    const Near out{Note::Near, victim, shooter, std::clamp(delay, 0, 3000), x, z, hit};
    if (out.valid()) NetLanSendBattle(&out, sizeof out);
    return true;
}
void shareHeavyGun(uint32_t shooter) {
    if (!NetLanSessionActive()) return;
    const HeavyGun out{Note::HeavyGun, shooter};
    NetLanSendBattle(&out, sizeof out);
}
void shareHatch(uint32_t id, bool up, bool aims, int32_t turned) {
    if (!NetLanSessionActive() || !inBattle()) return;
    const uint32_t now = mem<uint32_t>(addr::g_GameTicks);
    const Hatch out{Note::Hatch, id, up, aims, turned};
    const bool changed = out.id != saidHatch.id || out.up != saidHatch.up || out.aims != saidHatch.aims;
    const bool swung = std::abs(int32_t(uint32_t(turned) - uint32_t(saidHatch.turned))) > 0x2000000; // 3 degrees
    if (!changed && now - saidAt < (swung ? 10u : 300u)) return;
    saidHatch = out;
    saidAt = now;
    NetLanSendBattle(&out, sizeof out);
}
bool hatchUp(uint32_t id) {
    const auto l = lookouts.find(id);
    return l != lookouts.end() && l->second.says.up && mem<uint32_t>(addr::g_GameTicks) - l->second.at < hatchExpires;
}
void hatches(const std::function<void(uint32_t, bool, bool, int32_t)>& see) {
    for (const auto& [id, l] : lookouts) see(id, hatchUp(id), l.says.aims, l.says.turned);
}
void shareDamage(const damage::Report& r) {
    const Damage out{Note::Damage, r};
    NetLanSendBattle(&out, sizeof out);
}
void shareBurst(const Burst& b) {
    if (NetLanSessionActive() && b.valid()) NetLanSendBattle(&b, sizeof b);
}
void shareCall(const Call& c) {
    if (hosting() && c.valid()) NetLanSendBattle(&c, sizeof c);
}
void shareGuns() {
    const Note guns = Note::Guns;
    if (hosting()) NetLanSendBattle(&guns, sizeof guns);
}
void shareWord(const char* text, uint32_t time) {
    if (!hosting()) return;
    Word out;
    out.time = time;
    std::snprintf(out.text, sizeof out.text, "%s", text);
    NetLanSendBattle(&out, sizeof out);
}
void shareOver() {
    const Note over = Note::Over;
    if (hosting()) NetLanSendBattle(&over, sizeof over);
}
void shareWar() {
    if (!NetLanIsHost() || !dynamic::current(lastWar.slot) || !dynamic::lastReport(lastWar.report)) return;
    DirectorBoardState board{};
    CampaignDirectorGetBoard(board);
    std::snprintf(lastWar.world, sizeof lastWar.world, "%s", board.world);
    haveWar = lastWar.valid();
    if (haveWar) NetLanSendAll(&lastWar, sizeof lastWar);
    else LogPrintf("[FIELD] Campaign report not sent, the record is invalid\n");
}
const War* war() { return haveWar && NetLanSessionActive() ? &lastWar : nullptr; }
bool takeWarNews() { return std::exchange(warNews, false); }
const DirectorOpInfo* order() { return haveOrder && NetLanSessionActive() && !NetLanIsHost() ? &heardOrder.op : nullptr; }
const DirectorHvtStatus* targets(bool take) {
    if (!haveTargets || !NetLanSessionActive() || NetLanIsHost()) return nullptr;
    static DirectorHvtStatus out;
    out = heardTargets.hvt;
    if (take) heardTargets.hvt.justMetThreshold = false;
    return &out;
}
void shareLine(const range::Line& line) {
    const RangeLine out{Note::RangeLine, line};
    NetLanSendBattle(&out, sizeof out);
}
void shareRange() {
    if (!hosting() || !range::lan()) return;
    Range out;
    std::snprintf(out.setup, sizeof out.setup, "%s", range::next().encode().c_str());
    NetLanSendBattle(&out, sizeof out);
}
void shareSupplyCall() {
    const Note call = Note::SupplyCall;
    if (NetLanSessionActive() && !NetLanIsHost()) NetLanSendBattle(&call, sizeof call);
}
void shareCrew(uint32_t slot, const crew::Performance& done) {
    const Crew out{Note::Crew, slot, done};
    NetLanSendBattle(&out, sizeof out);
}
const Platoon* platoon() { return haveCrews && NetLanSessionActive() ? &crews : nullptr; }
} // namespace m1::coop

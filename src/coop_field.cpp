#include "coop_field.h"
#include "campaign_coop.h"
#include "common.h"
#include "net_lan.h"
#include "overlay_ui.h"
#include "proving_grounds.h"
#include "strongpoint.h"
#include "world_dynamic.h"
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

// A wingman speaks only for the vehicles its own PC runs.
bool theirs(uint32_t id, uint32_t from) { return playerTank(from) >= 2 && int(id >> 24) == playerTank(from); }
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
void host() {
    if (!sentCrews) sendCrews();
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
    const int n = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    int count = 0;
    for (int i = 0; i < n; ++i) {
        const auto p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (p < 0x10000 || p >= 0x80000000 || mem<uint32_t>(p) >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff)) continue;
        const int type = mem<int32_t>(p + 0x38);
        if (type != 1 && type != 9 && type != 13 && type != 14) continue;
        mem<int32_t>(p + 0x14c) = mem<int32_t>(p + 0x150) = 0;
        ++count;
    }
    LogPrintf("[FIELD] A player joined the battle, sending %d unit(s) in full\n", count);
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
    if (!haveField || (!dirty && appliedLoad == fieldworks::loads)) return;
    const uint32_t now = mem<uint32_t>(addr::g_GameTicks);
    const bool first = appliedLoad != fieldworks::loads;
    apply(received, now, [](uint32_t id, bool light) { strongpoint::bunkerStruck(id, light); });
    objectives::Plan plan;
    objectives::Progress progress;
    plan.count = int(received.goals);
    progress.banked = received.banked;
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
} // namespace

void fieldReset() {
    haveSent = haveField = dirty = warned = sentCrews = haveCrews = false;
    asked = 0;
    loadsAtStart = appliedLoad = fieldworks::loads;
}
void fieldTick() {
    if (!NetLanSessionActive() || !inBattle()) return;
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
        if (theirs(flash.id, from) && p >= 0x10000 && p < 0x80000000 && mem<uint32_t>(p) == flash.id && mem<int32_t>(p + 0x38) == 1)
            mem<uint32_t>(p + 0x144) = mem<uint32_t>(addr::g_GameTicks) + 700;
    } else if (note == Note::Damage && len == sizeof(Damage) && inBattle()) {
        Damage in;
        std::memcpy(&in, data, sizeof in);
        if (!in.report.valid() || (hosting() && !theirs(in.report.id, from))) return;
        damage::hear(in.report);
        if (hosting()) NetLanSendBattle(&in, sizeof in, from);
    } else if (note == Note::Ready && len == sizeof(Note) && inBattle()) {
        sendAll();
        if (hosting()) NetLanSendBattle(&note, sizeof note, from);
    } else if (note == Note::Platoon && len == sizeof(Platoon) && !NetLanIsHost()) {
        Platoon in;
        std::memcpy(&in, data, sizeof in);
        if (!in.valid()) { LogPrintf("[FIELD] Ignored an invalid crew record\n"); return; }
        crews = in;
        haveCrews = true;
        LogPrintf("[FIELD] Received crews=%u\n", in.crews);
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
void shareDamage(const damage::Report& r) {
    const Damage out{Note::Damage, r};
    NetLanSendBattle(&out, sizeof out);
}
void shareCrew(uint32_t slot, const crew::Performance& done) {
    const Crew out{Note::Crew, slot, done};
    NetLanSendBattle(&out, sizeof out);
}
const Platoon* platoon() { return haveCrews && NetLanSessionActive() ? &crews : nullptr; }
} // namespace m1::coop

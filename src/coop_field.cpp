#include "coop_field.h"
#include "campaign_coop.h"
#include "common.h"
#include "hit_feedback.h"
#include "net_lan.h"
#include "overlay_ui.h"
#include "patch.h"
#include "proving_grounds.h"
#include "radio_chatter.h"
#include "strongpoint.h"
#include "world_dynamic.h"
#include <map>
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
resupply::Status truck, supply; // as last sent, and as last heard
bool haveSupply = false;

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
    if (!sentCrews) sendCrews();
    shareOrder();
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
// A wire-guided missile steers from its launcher, and the game reads that vehicle without checking for it.
// A PC that joins a battle can hear of the missile first. It waits in place for the launcher to arrive.
constexpr uint32_t flyMissile = 0x408090, flyMissileRef = 0x42E6B2;
void __cdecl followMissile(uint32_t p) {
    const auto guidance = mem<int32_t>(0x46AE60 + mem<int32_t>(p + 0x74) * 0x70);
    if (guidance == 1 && !reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(0x42B760)(p)) return;
    reinterpret_cast<void(__cdecl*)(uint32_t)>(flyMissile)(p);
}
} // namespace

bool installSupport() {
    if (mem<uint32_t>(supportOrderRef) != supportOrder) return false;
    if (mem<uint32_t>(flyMissileRef) != flyMissile) return false;
    const auto fly = reinterpret_cast<uint32_t>(&followMissile);
    const auto hook = reinterpret_cast<uint32_t>(&orderSupport);
    return WriteBytes(flyMissileRef, &fly, sizeof fly) && WriteBytes(supportOrderRef, &hook, sizeof hook);
}
void fieldReset() {
    haveSent = haveField = dirty = warned = sentCrews = haveCrews = false;
    asked = bursts = 0;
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
        if (hosting()) {
            NetLanSendBattle(&note, sizeof note, from);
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

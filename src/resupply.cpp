#include "resupply.h"
#include "campaign_hud.h"
#include "campaign_coop.h"
#include "campaign_spending.h"
#include "coop_field.h"
#include "common.h"
#include "dynamic_campaign.h"
#include "net_lan.h"
#include "objectives.h"
#include "overlay_ui.h"
#include "proving_grounds.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace m1::resupply {
namespace {
constexpr uint32_t kPlatoonTable = 0x4847E0; // 52-byte rows, five units at +8
constexpr float metre = 256;
constexpr float callDistance = 1800;         // the truck closes up to this before it is called

enum class State { None, Waiting, Coming, Here, Lost };
State state = State::None;
unsigned truck = 0, last = 0;
int full[4][6]{}, given[4]{}, waited[4]{};
bool known[4]{}, parked = false;
int saved[3]{};
unsigned caller = 0, refused = 0, refusals = 0;

bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
uint32_t find(unsigned id) {
    return id && id != ~0u ? reinterpret_cast<uint32_t(__cdecl*)(unsigned)>(addr::FindObjectById)(id) : 0;
}
uint32_t data(uint32_t p) { return mem<uint32_t>(p + 0x288); }
bool alive(uint32_t p) { return valid(p) && valid(data(p)) && mem<uint8_t>(data(p) + 0x30); }
bool canDrive(uint32_t p) { return alive(p) && mem<int>(data(p) + 0x24) >= 0 && !(mem<unsigned>(data(p) + 0xb4) & 3); }
float apart(uint32_t a, uint32_t b) {
    return std::hypot(float(mem<int>(a + 0x40) - mem<int>(b + 0x40)), float(mem<int>(a + 0x48) - mem<int>(b + 0x48))) / metre;
}
bool blocked(int x, int z) {
    return x < mem<int>(addr::g_BattleMinX) + 20 * 256 || x > mem<int>(addr::g_BattleMaxX) - 20 * 256 ||
           z < mem<int>(addr::g_BattleMinZ) + 20 * 256 || z > mem<int>(addr::g_BattleMaxZ) - 20 * 256 ||
           reinterpret_cast<int(__cdecl*)(int, int)>(0x43f3c0)(x, z);
}
template <class F> void ownTanks(F f) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!valid(p) || mem<int>(p + 0x38) != 1 || !alive(p) || (mem<unsigned>(data(p) + 0x30) & 0xc000) != 0x8000) continue;
        const int slot = mem<int>(data(p) + 0xe8) - 1;
        if (slot >= 0 && slot < 4) f(p, slot);
    }
}
bool runs() { return !NetLanSessionActive() || coop::hosting(); } // this PC drives the truck
bool ours(uint32_t p) {
    return !NetLanSessionActive() || mem<unsigned>(p) >> 24 == (mem<unsigned>(addr::g_LocalMachineId) & 0xff);
}
// The tank that called. If it is gone the truck goes on to the platoon leader.
uint32_t leader() {
    uint32_t at = 0;
    if (caller) ownTanks([&](uint32_t p, int slot) { if (slot + 1 == int(caller)) at = p; });
    return at ? at : find(mem<unsigned>(addr::g_PlayerVehicleId));
}
void announce(float away) {
    char text[160], who[24] = "";
    if (caller && NetLanSessionActive()) std::snprintf(who, sizeof who, " to Tank %u", caller);
    std::snprintf(text, sizeof text, "Ammo truck on its way%s, %.1f km out.\nStop within 150 m of it for a minute to reload.", who, away / 1000);
    OverlayShowToast(text, 7000);
}
void tooExpensive() {
    char text[64];
    std::snprintf(text, sizeof text, "The ammo truck costs %d CP", dynamic::spending::kResupplyCp);
    OverlayShowToast(text, 3000);
}
// Skip the empty rear area: the truck followed the advance while nobody needed it.
void closeUp(uint32_t p, uint32_t me) {
    const float d = apart(p, me);
    if (d <= callDistance) return;
    const float ux = (mem<int>(p + 0x40) - mem<int>(me + 0x40)) / (d * metre), uz = (mem<int>(p + 0x48) - mem<int>(me + 0x48)) / (d * metre);
    for (float at = callDistance; at < d; at += 50) for (float side : {0.f, 60.f, -60.f, 150.f, -150.f}) {
        const int x = mem<int>(me + 0x40) + int((ux * at - uz * side) * metre), z = mem<int>(me + 0x48) + int((uz * at + ux * side) * metre);
        bool clear = true;
        for (int k = 0; k < 9 && clear; ++k) clear = !blocked(x + (k % 3 - 1) * 8 * 256, z + (k / 3 - 1) * 8 * 256);
        if (!clear) continue;
        mem<int>(p + 0x40) = mem<int>(p + 0x8c) = x;
        mem<int>(p + 0x48) = mem<int>(p + 0x94) = z;
        mem<unsigned>(p + 0x4c) = mem<unsigned>(p + 0x98) = unsigned(int64_t(std::atan2(ux, uz) * (4294967296. / 6.28318530718)));
        return;
    }
}
int keepGoal[3]{};
} // namespace

void newBattle() {
    state = State::None;
    truck = last = caller = refused = refusals = 0;
    parked = false;
    std::fill_n(&full[0][0], 24, 0);
    std::fill_n(given, 4, 0);
    std::fill_n(waited, 4, 0);
    std::fill_n(known, 4, false);
}

void beginSpawn() {
    int* units = &mem<int>(kPlatoonTable + 52 * platoon + 8);
    for (int i = 0; i < 3; ++i) { saved[i] = units[i + 1]; units[i + 1] = -1; }
}
void endSpawn(int group) {
    int* units = &mem<int>(kPlatoonTable + 52 * platoon + 8);
    for (int i = 0; i < 3; ++i) units[i + 1] = saved[i];
    const auto g = find(unsigned(group));
    if (valid(g) && mem<int>(g + 0x38) == 8 && valid(data(g))) truck = mem<unsigned>(data(g) + 0x7c);
    if (truck) state = State::Waiting;
    LogPrintf("[RESUPPLY] Ammunition truck %x waits in the rear\n", truck);
}

static void dispatch(uint32_t p, uint32_t me, unsigned tank) {
    caller = tank;
    closeUp(p, me);
    state = State::Coming;
    announce(apart(p, me));
    LogPrintf("[RESUPPLY] Called at t=%u, %.0f m away\n", mem<unsigned>(addr::g_GameTicks), apart(p, me));
}

void request() {
    const bool wingman = NetLanSessionActive() && !coop::hosting();
    if (range::active() || (!wingman && !CampaignIsActive()) || mem<int>(addr::g_GamePaused)) return;
    if (wingman && NetLanIsHost()) return; // a classic network game
    if (state == State::None) return OverlayShowToast("No ammo truck in this battle", 2500);
    if (state == State::Coming || state == State::Here) return OverlayShowToast("The ammo truck was already called", 2500);
    const auto p = find(truck), me = find(mem<unsigned>(addr::g_PlayerVehicleId));
    if (state == State::Lost || (!wingman && !canDrive(p))) return OverlayShowToast("The ammo truck is lost", 2500);
    if (!alive(me)) return;
    if (!objectives::banked()) return OverlayShowToast("The ammo truck comes up once the main objective is taken", 3500);
    if (wingman) return coop::shareSupplyCall(); // the host pays and sends it
    switch (dynamic::buyResupply()) {
        case dynamic::Purchase::TooExpensive: return tooExpensive();
        case dynamic::Purchase::Unavailable: return OverlayShowToast("No ammo truck in this battle", 2500);
        default: break;
    }
    dispatch(p, me, NetLanSessionActive() ? 1 : 0);
}
void requestFrom(int tank) {
    if (!coop::hosting() || state != State::Waiting || !objectives::banked()) return;
    const auto p = find(truck);
    uint32_t me = 0;
    ownTanks([&](uint32_t q, int slot) { if (slot + 1 == tank) me = q; });
    if (!canDrive(p) || !me) return;
    const auto bought = dynamic::buyResupply();
    if (bought == dynamic::Purchase::Ok) return dispatch(p, me, unsigned(tank));
    LogPrintf("[RESUPPLY] Tank %d asked for the truck, not enough CP\n", tank);
    refused = unsigned(tank);
    ++refusals;
}

Status status() {
    Status s{uint32_t(state), truck, caller, refused, refusals};
    for (int i = 0; i < 4; ++i) if (known[i]) std::copy_n(full[i], 6, s.full[i]);
    return s;
}
void follow(const Status& s) {
    const auto before = state;
    state = State(s.state);
    truck = s.truck;
    caller = s.caller;
    for (int i = 0; i < 4; ++i) {
        std::copy_n(s.full[i], 6, full[i]);
        known[i] = std::any_of(full[i], full[i] + 6, [](int n) { return n > 0; });
    }
    if (s.refusals != refusals && s.refused == (mem<unsigned>(addr::g_LocalMachineId) & 0xff)) tooExpensive();
    refused = s.refused;
    refusals = s.refusals;
    if (state == before) return;
    LogPrintf("[RESUPPLY] From the host: truck %x, state %u\n", truck, s.state);
    const auto p = find(truck), at = leader();
    if (state == State::Coming && valid(p) && valid(at)) announce(apart(p, at));
    if (state == State::Here) OverlayShowToast("Ammo truck is here. Stay put to reload.", 5000);
    if (state == State::Lost && (before == State::Coming || before == State::Here)) OverlayShowToast("The ammo truck is lost", 5000);
}

// The formation logic keeps its own goal. Only this movement step sees ours.
bool drive(uint32_t p) {
    if (state == State::None || state == State::Lost || mem<unsigned>(p) != truck || !runs() || !canDrive(p)) return false;
    const auto me = leader();
    if (!valid(me)) return false;
    auto &gx = mem<int>(p + 0x8c), &gz = mem<int>(p + 0x94), &mode = mem<int>(data(p) + 0x14);
    keepGoal[0] = gx; keepGoal[1] = gz; keepGoal[2] = mode;
    const float d = apart(p, me);
    // Slow down on the last stretch, stop short of the tank and don't creep after small moves.
    if (state != State::Waiting) parked = d < (parked ? 90.f : 65.f);
    const bool stop = parked || state == State::Waiting;
    // Pull up beside the tank, not into it.
    const float ux = (mem<int>(p + 0x40) - mem<int>(me + 0x40)) / std::max(1.f, d), uz = (mem<int>(p + 0x48) - mem<int>(me + 0x48)) / std::max(1.f, d);
    gx = mem<int>(stop ? p + 0x40 : me + 0x40) - (stop ? 0 : int(uz * 30));
    gz = mem<int>(stop ? p + 0x48 : me + 0x48) + (stop ? 0 : int(ux * 30));
    mode = (mode & ~127) | (stop ? 0 : d < 330 ? 1 : 3);
    return true;
}
void endDrive(uint32_t p) {
    mem<int>(p + 0x8c) = keepGoal[0];
    mem<int>(p + 0x94) = keepGoal[1];
    mem<int>(data(p) + 0x14) = keepGoal[2];
}

void frame() {
    if (state == State::None || !g_stats.inGlide3D || range::active()) return;
    const bool host = runs();
    if (host && !CampaignIsActive()) return;
    const unsigned t = mem<unsigned>(addr::g_GameTicks);
    // Remember the load each tank went in with, before anyone fires.
    if (host && t >= 20) ownTanks([](uint32_t p, int slot) {
        if (known[slot]) return;
        for (int k = 0; k < 6; ++k) full[slot][k] = mem<int>(data(p) + 0x4c + 4 * k);
        known[slot] = true;
    });
    if (t < last) last = t;
    if (t - last < 50) return;
    const int dt = int(std::min(t - last, 100u));
    last = t;
    if (state == State::Lost) return;
    const auto p = find(truck), me = leader();
    if (!host && !canDrive(p)) return; // the host reports how it ended
    if (!canDrive(p)) {
        const bool called = state != State::Waiting;
        state = State::Lost;
        if (called) OverlayShowToast("The ammo truck is lost", 5000);
        LogPrintf("[RESUPPLY] Truck lost at t=%u\n", t);
        return;
    }
    if (state == State::Waiting || !valid(me)) return;
    const float d = apart(p, me);
    if (host && state == State::Coming && d < 90) {
        state = State::Here;
        OverlayShowToast("Ammo truck is here. Stay put to reload.", 5000);
        LogPrintf("[RESUPPLY] Truck arrived at t=%u\n", t);
    }
    if (std::abs(mem<int>(p + 0x70)) > 256) return;
    ownTanks([&](uint32_t q, int slot) {
        if (!ours(q) || !known[slot] || given[slot] >= steps || apart(p, q) > reach || std::abs(mem<int>(q + 0x70)) > 256) return;
        if ((waited[slot] += dt) < stepTicks) return;
        waited[slot] = 0;
        int added = 0, missing = 0;
        for (int k = 0; k < 6; ++k) {
            auto& n = mem<int>(data(q) + 0x4c + 4 * k);
            const int more = refill(n, full[slot][k]);
            n += more;
            added += more;
            missing += std::max(0, full[slot][k] - n);
        }
        given[slot] = missing ? given[slot] + 1 : steps;
        LogPrintf("[RESUPPLY] t=%u tank %d step %d, %d round(s)\n", t, slot + 1, given[slot], added);
        if (mem<unsigned>(q) != mem<unsigned>(addr::g_PlayerVehicleId)) return;
        char text[48];
        if (given[slot] >= steps) std::snprintf(text, sizeof text, "Reload complete");
        else std::snprintf(text, sizeof text, "Reloading, %d%%", given[slot] * 100 / steps);
        OverlayShowToast(text, given[slot] >= steps ? 4000 : 3000);
    });
}
} // namespace m1::resupply

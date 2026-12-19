#include "dynamic_campaign.h"
#include "campaign_director.h"
#include "campaign_hud.h"
#include "common.h"
#include "net_lan.h"
#include "vehicle_damage.h"
#include "imgui.h"
#include <windows.h>
#include <cstdio>

namespace m1::dynamic {
namespace {

CRITICAL_SECTION g_lock;
bool g_lockInit = false;
bool g_loaded   = false;
DynamicCampaignStore g_store{};

void ensureLock() {
    if (!g_lockInit) {
        InitializeCriticalSection(&g_lock);
        g_lockInit = true;
    }
}

std::string storePath() {
    return damage::gameFile(DynamicCampaignStore::kFileName);
}

void ensureLoadedLocked() {
    if (g_loaded) return;
    g_loaded = true;
    std::string path = storePath();
    if (g_store.load(path.c_str())) {
        int active = 0;
        for (const auto& s : g_store.slots) if (s.valid) ++active;
        LogPrintf("[DYNAMIC] Loaded %s (%d campaign slot(s))\n", DynamicCampaignStore::kFileName, active);
    }
}

void logState(const char* event, const DynamicCampaignSlot& s, const DynamicCampaignTick& t) {
    LogPrintf("[DYNAMIC] %s key=%08X theater=%d diff=%d W/L=%d/%d Day %d %02d:00 tick=%d (+%d)\n",
              event, s.campaignKey, s.theaterId, s.difficulty, s.lastWins, s.lastLosses,
              s.clock.day(), s.clock.hourOfDay(), s.clock.lastTick, t.ticksElapsed);
}

void processTickLocked(DynamicCampaignSlot& s, int32_t tickIndex, int32_t battleHours) {
    // Phase 1: clock heartbeat only. Phases 2+ hook formations and enemy AI here.
    LogPrintf("[DYNAMIC] Strategic tick %d (campaign key=%08X, hour=%d, day=%d)\n",
              tickIndex, s.campaignKey, tickIndex * StrategicClock::kTickHours,
              (tickIndex * StrategicClock::kTickHours) / 24 + 1);
    (void)battleHours;
}

} // namespace

void install() {
    ensureLock();
    LogPrintf("[DYNAMIC] Strategic save/clock ready (%s, %dh ticks)\n",
              DynamicCampaignStore::kFileName, StrategicClock::kTickHours);
}

void onCampaignEnter(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts) {
    if (NetLanSessionActive() || !snap.valid || !snap.repairKey) return;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    DynamicCampaignTick tick{};
    DynamicCampaignSlot* s = g_store.sync(snap, ts, &tick);
    if (s && tick.changed) {
        std::string path = storePath();
        bool saved = g_store.save(path.c_str());
        if (tick.created) logState(saved ? "Created" : "Created(save failed)", *s, tick);
        else if (tick.reset) logState(saved ? "Reset" : "Reset(save failed)", *s, tick);
        else logState(saved ? "Synced" : "Synced(save failed)", *s, tick);
    } else if (s) {
        logState("Entered", *s, tick);
    }
    LeaveCriticalSection(&g_lock);
}

int onPostBattle(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts, bool won, bool kia) {
    if (NetLanSessionActive() || !snap.valid || !snap.repairKey) return 0;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    DynamicCampaignTick tick{};
    DynamicCampaignSlot* s = g_store.sync(snap, ts, &tick);
    int elapsed = 0;
    if (s) {
        elapsed = tick.ticksElapsed;
        for (int32_t t = tick.fromTick + 1; t <= tick.toTick; ++t) {
            processTickLocked(*s, t, tick.toHours - tick.fromHours);
        }
        if (tick.changed) {
            std::string path = storePath();
            bool saved = g_store.save(path.c_str());
            LogPrintf("[DYNAMIC] PostBattle won=%d kia=%d key=%08X W/L=%d/%d Day %d %02d:00 tick=%d (+%d) saved=%d\n",
                      won ? 1 : 0, kia ? 1 : 0, s->campaignKey, s->lastWins, s->lastLosses,
                      s->clock.day(), s->clock.hourOfDay(), s->clock.lastTick, elapsed, saved ? 1 : 0);
        }
    }
    LeaveCriticalSection(&g_lock);
    return elapsed;
}

void onCampaignLeave() {
    ensureLock();
    EnterCriticalSection(&g_lock);
    // Keep g_store/g_loaded cached so switching campaigns stays fast; disk already has latest state.
    LeaveCriticalSection(&g_lock);
}

bool current(DynamicCampaignSlot& out) {
    out = DynamicCampaignSlot{};
    if (NetLanSessionActive() || !CampaignIsActive()) return false;
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (!snap.valid || !snap.repairKey) return false;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    const DynamicCampaignSlot* s = g_store.find(snap.repairKey);
    bool ok = false;
    if (s) {
        out = *s;
        ok = true;
    }
    LeaveCriticalSection(&g_lock);
    return ok;
}

void draw() {
    if (!CampaignIsActive() || NetLanSessionActive()) return;
    DynamicCampaignSlot s{};
    if (!current(s)) {
        CampaignSnapshot snap{};
        CampaignGetSnapshot(snap);
        if (snap.valid && snap.repairKey) {
            ImGui::SeparatorText("Strategic clock");
            ImGui::TextDisabled("Waiting for initial campaign sync.");
        }
        return;
    }
    ImGui::SeparatorText("Strategic clock");
    ImGui::Text("Day %d, %02d:00  |  Tick %d  |  Next tick in %dh",
                s.clock.day(), s.clock.hourOfDay(), s.clock.lastTick, s.clock.hoursToNextTick());
    if (s.clock.restHours > 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("(+%dh rest)", s.clock.restHours);
    }
    ImGui::TextDisabled("Save key %08X  |  %dW-%dL  |  %s",
                        s.campaignKey, s.lastWins, s.lastLosses, DynamicCampaignStore::kFileName);
}

} // namespace m1::dynamic

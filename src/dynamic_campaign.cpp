#include "dynamic_campaign.h"
#include "campaign_director.h"
#include "campaign_hud.h"
#include "common.h"
#include "net_lan.h"
#include "vehicle_damage.h"
#include "imgui.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>

namespace m1::dynamic {
namespace {

CRITICAL_SECTION g_lock;
bool g_lockInit = false;
bool g_loaded   = false;
DynamicCampaignStore g_store{};

bool       g_havePendingLosses = false;
BattleLoss g_pendingBlueLoss{};
BattleLoss g_pendingRedLoss{};

bool validPtr(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }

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

void processTickLocked(DynamicCampaignSlot& s, int32_t tickIndex) {
    auto sum = tickFormations(s.formations, s.theater.fuelDegradedTurns, s.theater.artyDisruptedTurns);
    LogPrintf("[DYNAMIC] Strategic tick %d (key=%08X, hour=%d, day=%d): reinforced=%d returned=%d merged=%d\n",
              tickIndex, s.campaignKey, tickIndex * StrategicClock::kTickHours,
              (tickIndex * StrategicClock::kTickHours) / 24 + 1,
              sum.reinforced, sum.returned, sum.merged);
}

void drawFormationTable(const char* id, const char* heading, const Formation oob[kMaxFormations],
                        Side side, uint8_t lastEngaged) {
    static const char* const kFronts[5] = {"RED", "GRN", "YEL", "BLU", "RES"};
    ImGui::TextColored(side == Side::Blue ? ImVec4(0.55f, 0.80f, 1.0f, 1.0f) : ImVec4(1.0f, 0.55f, 0.50f, 1.0f),
                       "%s", heading);
    if (!ImGui::BeginTable(id, 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                  ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    for (auto col : {"Formation", "Sec", "Posture", "Str", "Rdy/Sup", "Qual"}) ImGui::TableSetupColumn(col);
    ImGui::TableHeadersRow();
    for (int i = 0; i < kMaxFormations; ++i) {
        const auto& f = oob[i];
        if (!f.valid || f.side != static_cast<uint8_t>(side)) continue;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (i == lastEngaged) ImGui::Text("* %s", f.name);
        else ImGui::TextUnformatted(f.name);
        if (ImGui::IsItemHovered()) {
            char tip[256]{};
            int n = std::snprintf(tip, sizeof tip, "%s (%s, %s)\n", f.name, postureName(f.posture), qualityName(f.quality));
            for (int p = 0; p < f.poolCount && n < int(sizeof tip) - 24; ++p) {
                n += std::snprintf(tip + n, sizeof tip - n, "  %s: %d/%d\n",
                                   unitShortName(f.pools[p].unitType), f.pools[p].count, f.pools[p].maxCount);
            }
            if (f.battles > 0 || f.lostTotal > 0) {
                std::snprintf(tip + n, sizeof tip - n, "Battles: %d (W:%d)  Lost: %d",
                              f.battles, f.victories, f.lostTotal);
            }
            ImGui::SetTooltip("%s", tip);
        }
        ImGui::TableNextColumn(); ImGui::TextUnformatted(kFronts[std::min<int>(f.front, 4)]);
        ImGui::TableNextColumn();
        if (static_cast<Posture>(f.posture) == Posture::Withdrawn ||
            static_cast<Posture>(f.posture) == Posture::Depleted) {
            ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.35f, 1.0f), "%s", postureName(f.posture));
        } else {
            ImGui::TextUnformatted(postureName(f.posture));
        }
        ImGui::TableNextColumn(); ImGui::Text("%d/%d", f.totalAlive(), f.totalMax());
        ImGui::TableNextColumn(); ImGui::Text("%d/%d", f.readiness, f.supply);
        ImGui::TableNextColumn(); ImGui::TextUnformatted(qualityName(f.quality));
    }
    ImGui::EndTable();
}

} // namespace

void install() {
    ensureLock();
    LogPrintf("[DYNAMIC] Strategic save/clock ready (%s v%u, %dh ticks, %d formations)\n",
              DynamicCampaignStore::kFileName, DynamicCampaignStore::kVersion,
              StrategicClock::kTickHours, kMaxFormations);
}

void captureBattleLosses() {
    if (!CampaignIsActive() || NetLanSessionActive()) return;
    BattleLoss blue{}, red{};
    int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        uint32_t obj = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!validPtr(obj) || mem<int>(obj + 0x38) != 1) continue;
        uint32_t td = mem<uint32_t>(obj + 0x288);
        if (!validPtr(td)) continue;
        if (mem<uint8_t>(td + 0x30) != 0) continue; // still alive
        uint32_t side = mem<uint32_t>(td + 0x30) & 0xC000u;
        int unitType = mem<int>(obj + 0x74);
        if (side == 0x8000u) blue.add(unitType);
        else if (side == 0x4000u) red.add(unitType);
    }
    ensureLock();
    EnterCriticalSection(&g_lock);
    g_pendingBlueLoss = blue;
    g_pendingRedLoss  = red;
    g_havePendingLosses = true;
    LeaveCriticalSection(&g_lock);
    LogPrintf("[DYNAMIC] Battle losses captured: blue=%d red=%d\n", blue.total(), red.total());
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
    BattleLoss blueLoss{}, redLoss{};
    bool hadLosses = g_havePendingLosses;
    if (hadLosses) {
        blueLoss = g_pendingBlueLoss;
        redLoss  = g_pendingRedLoss;
        g_pendingBlueLoss = {};
        g_pendingRedLoss  = {};
        g_havePendingLosses = false;
    }

    DynamicCampaignTick tick{};
    DynamicCampaignSlot* s = g_store.sync(snap, ts, &tick);
    int elapsed = 0;
    if (s) {
        s->ensureOob();
        bool oobChanged = false;
        if (hadLosses) {
            int bi = pickEngagedFormation(s->formations, Side::Blue, s->playerFront);
            int ri = pickEngagedFormation(s->formations, Side::Red, s->playerFront);
            if (bi >= 0) {
                auto& f = s->formations[bi];
                auto ls = applyLosses(f, blueLoss, won && !kia, s->lastBattles);
                s->lastBlueFormation = uint8_t(bi);
                oobChanged = true;
                LogPrintf("[DYNAMIC] BLUE %s: -%d (%d/%d left, rdy=%d sup=%d, %s)%s\n",
                          f.name, ls.removed, f.totalAlive(), f.totalMax(), f.readiness, f.supply,
                          postureName(f.posture), ls.withdrew ? " WITHDREW" : ls.depleted ? " DEPLETED" : "");
            }
            if (ri >= 0) {
                auto& f = s->formations[ri];
                auto ls = applyLosses(f, redLoss, !won || kia, s->lastBattles);
                s->lastRedFormation = uint8_t(ri);
                oobChanged = true;
                LogPrintf("[DYNAMIC] RED %s: -%d (%d/%d left, rdy=%d sup=%d, %s)%s\n",
                          f.name, ls.removed, f.totalAlive(), f.totalMax(), f.readiness, f.supply,
                          postureName(f.posture), ls.withdrew ? " WITHDREW" : ls.depleted ? " DEPLETED" : "");
            }
        }

        elapsed = tick.ticksElapsed;
        for (int32_t t = tick.fromTick + 1; t <= tick.toTick; ++t) {
            processTickLocked(*s, t);
            oobChanged = true;
        }
        if (tick.changed || oobChanged) {
            if (!tick.changed) s->lastUsedSeq = g_store.nextSeq++;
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
    g_havePendingLosses = false;
    g_pendingBlueLoss = {};
    g_pendingRedLoss  = {};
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
    ImGui::TextDisabled("Save key %08X  |  %dW-%dL  |  %s v%u",
                        s.campaignKey, s.lastWins, s.lastLosses,
                        DynamicCampaignStore::kFileName, DynamicCampaignStore::kVersion);
    if (s.oobInitialized && ImGui::CollapsingHeader("Order of Battle (hover formation for vehicles)")) {
        drawFormationTable("##oob_blue", "Friendly Formations", s.formations, Side::Blue, s.lastBlueFormation);
        drawFormationTable("##oob_red",  "OPFOR Formations",    s.formations, Side::Red,  s.lastRedFormation);
    }
}

} // namespace m1::dynamic

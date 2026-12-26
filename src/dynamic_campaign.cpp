#include "dynamic_campaign.h"
#include "campaign_resolution.h"
#include "campaign_hud.h"
#include "campaign_director.h"
#include "deployment.h"
#include "common.h"
#include "net_lan.h"
#include "campaign_coop.h"
#include "overlay_ui.h"
#include "vehicle_damage.h"
#include "imgui.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace m1::dynamic {
namespace {

// Only an explicitly bound lobby host may read or advance strategic state.
bool blockedByLan() { return NetLanSessionActive() && !coop::hosting(); }

CRITICAL_SECTION g_lock;
bool g_lockInit = false;
bool g_loaded   = false;
DynamicCampaignStore g_store{};

bool          g_havePendingLosses = false;
BattleLoss    g_pendingBlueLoss{};
BattleLoss    g_pendingRedLoss{};
BattleLoss    g_pendingBlueRoster{};
BattleLoss    g_pendingRedRoster{};
int           g_pendingAirLosses = 0, g_pendingStrongpoints = 0;
ActiveMission    g_committedMission{};
LastBattleReport g_lastReport{};
bool             g_reportUnshown = false;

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
    int dropped = 0;
    const bool loaded = g_store.load(path.c_str(), &dropped);
    // The next save replaces the file, so keep what could not be read.
    if ((!loaded || dropped) && CopyFileA(path.c_str(), (path + ".old").c_str(), FALSE))
        LogPrintf("[DYNAMIC] Could not read %s (%d campaign(s) damaged). Copy kept as %s.old\n",
                  loaded ? "every campaign" : "the save", dropped, DynamicCampaignStore::kFileName);
    if (loaded) {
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

// The map as it was, so the update screen can show what changed.
struct Before {
    uint8_t control[kMaxSectors]{}, front[kMaxFormations]{}, sector[4]{};
    explicit Before(const DynamicCampaignSlot& s) {
        for (int i = 0; i < kMaxSectors; ++i) control[i] = s.sectors[i].control;
        for (int i = 0; i < kMaxFormations; ++i) front[i] = s.formations[i].front;
        for (int f = 0; f < 4; ++f) sector[f] = uint8_t(std::max(0, activeSectorForFront(s.sectors, f)));
    }
    void write(LastBattleReport& rep) const {
        rep.hasPrevControl = true;
        std::memcpy(rep.prevControl, control, sizeof control);
        std::memcpy(rep.prevFront, front, sizeof front);
        std::memcpy(rep.prevSector, sector, sizeof sector);
    }
};

int runOneTickLocked(DynamicCampaignSlot& s, int32_t tickIndex, Commitments busy = 0) {
    const auto result = advanceStrategicTick(s, tickIndex, busy);
    const auto& ft = result.formations;
    const auto& ai = result.ai;
    int expired = result.expired;
    LogPrintf("[DYNAMIC] Tick %d (key=%08X h=%d d=%d): reinf=%d ret=%d mrg=%d | aiRes=%d off=%d fort=%d exp=%d ev=%d\n",
              tickIndex, s.campaignKey, tickIndex * StrategicClock::kTickHours,
              (tickIndex * StrategicClock::kTickHours) / 24 + 1,
              ft.reinforced, ft.returned, ft.merged,
              ai.reservesCommitted, ai.offscreenBattles, ai.fortified, expired,
              ai.eventTriggered ? 1 : 0);
    return expired;
}

ImU32 ownerColor(uint8_t owner, int alpha = 255) {
    switch (static_cast<SectorOwner>(owner)) {
        case SectorOwner::Blue:      return IM_COL32(72, 165, 255, alpha);
        case SectorOwner::Red:       return IM_COL32(235, 82, 72, alpha);
        case SectorOwner::Contested: return IM_COL32(248, 198, 64, alpha);
        default:                     return IM_COL32(150, 150, 150, alpha);
    }
}

void drawSectorNode(ImDrawList* dl, ImVec2 c, float r, const Sector& sec, bool active, bool selected) {
    ImU32 fill = ownerColor(sec.owner, 225);
    ImU32 rim  = selected ? IM_COL32(255, 255, 255, 255) : IM_COL32(20, 24, 30, 220);
    if (active) {
        float pulse = 0.5f + 0.5f * std::sin(float(GetTickCount()) * 0.006f);
        dl->AddCircle(c, r + 3.0f + pulse * 3.0f, IM_COL32(255, 232, 120, 180), 20, 2.0f);
    }
    auto kind = static_cast<SectorKind>(sec.kind);
    if (kind == SectorKind::Airfield) {
        ImVec2 pts[4] = {{c.x, c.y - r * 1.25f}, {c.x + r * 1.25f, c.y}, {c.x, c.y + r * 1.25f}, {c.x - r * 1.25f, c.y}};
        dl->AddConvexPolyFilled(pts, 4, fill);
        dl->AddPolyline(pts, 4, rim, ImDrawFlags_Closed, 1.5f);
    } else if (kind == SectorKind::Depot || kind == SectorKind::City) {
        float s = (kind == SectorKind::City) ? r * 1.05f : r * 0.9f;
        dl->AddRectFilled({c.x - s, c.y - s}, {c.x + s, c.y + s}, fill, 2.0f);
        dl->AddRect({c.x - s, c.y - s}, {c.x + s, c.y + s}, rim, 2.0f, 0, 1.5f);
    } else {
        dl->AddCircleFilled(c, r, fill, 16);
        dl->AddCircle(c, r, rim, 16, 1.5f);
    }
}

void drawStrategicMapCanvas(const DynamicCampaignSlot& s, float height) {
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float w = std::max(220.0f, ImGui::GetContentRegionAvail().x);
    ImVec2 p1{p0.x + w, p0.y + height};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, IM_COL32(14, 22, 18, 240), 4.0f);
    dl->AddRect(p0, p1, IM_COL32(72, 148, 96, 190), 4.0f);

    const float padX = 42.0f, padY = 20.0f;
    auto nodePos = [&](const Sector& sec) -> ImVec2 {
        float nx = float(sec.depth) / float(kSectorsPerFront - 1);
        float ny = float(sec.front) / 3.0f;
        return {p0.x + padX + nx * (w - 2.0f * padX), p0.y + padY + ny * (height - 2.0f * padY)};
    };

    // Draw corridor links first.
    static const char* const kLabels[4] = {"N", "NC", "SC", "S"};
    for (int f = 0; f < 4; ++f) {
        int i0 = sectorIndex(f, 0);
        if (i0 >= 0 && s.sectors[i0].valid) {
            ImVec2 lp = nodePos(s.sectors[i0]);
            dl->AddText({p0.x + 8.0f, lp.y - 7.0f}, IM_COL32(170, 210, 182, 220), kLabels[f]);
        }
        for (int d = 0; d < kSectorsPerFront - 1; ++d) {
            int ia = sectorIndex(f, d), ib = sectorIndex(f, d + 1);
            if (ia < 0 || ib < 0 || !s.sectors[ia].valid || !s.sectors[ib].valid) continue;
            dl->AddLine(nodePos(s.sectors[ia]), nodePos(s.sectors[ib]), IM_COL32(84, 128, 98, 175), 2.0f);
        }
    }

    int activeIdx = activeSectorForFront(s.sectors, s.playerFront);
    int selSec = (s.selectedMission < kMaxMissions && s.missions[s.selectedMission].valid)
               ? int(s.missions[s.selectedMission].sectorIdx) : -1;
    ImVec2 mouse = ImGui::GetIO().MousePos;
    int hovered = -1;

    for (int i = 0; i < kMaxSectors; ++i) {
        const auto& sec = s.sectors[i];
        if (!sec.valid) continue;
        ImVec2 c = nodePos(sec);
        float r = (sec.value >= 2) ? 7.5f : 6.0f;
        drawSectorNode(dl, c, r, sec, i == activeIdx, i == selSec);
        if (height >= 128.0f) {
            char shortLbl[12];
            std::snprintf(shortLbl, sizeof shortLbl, "%.10s", sec.name);
            ImVec2 ts = ImGui::CalcTextSize(shortLbl);
            dl->AddText({c.x - ts.x * 0.5f, c.y + r + 2.0f}, IM_COL32(204, 226, 210, 210), shortLbl);
        }
        float dx = mouse.x - c.x, dy = mouse.y - c.y;
        if (dx * dx + dy * dy <= (r + 8.0f) * (r + 8.0f)) hovered = i;
    }

    ImGui::Dummy({w, height});
    if (hovered >= 0) {
        const auto& sec = s.sectors[hovered];
        int bi = pickMissionFormation(s.formations, Side::Blue, sec.front);
        int ri = pickMissionFormation(s.formations, Side::Red, sec.front);
        ImGui::BeginTooltip();
        ImGui::Text("%s (%s)", sec.name, sectorKindName(sec.kind));
        ImGui::Text("Control: %s (%d%%)  |  Fort: %d  |  Dmg: %d%%",
                    sectorOwnerName(sec.owner), sec.control, sec.fortified, sec.damage);
        if (bi >= 0) ImGui::TextColored({0.55f, 0.80f, 1.0f, 1.0f}, "NATO: %s (%d/%d)",
                                        s.formations[bi].name, s.formations[bi].totalAlive(), s.formations[bi].totalMax());
        if (ri >= 0) ImGui::TextColored({1.0f, 0.55f, 0.50f, 1.0f}, "OPFOR: %s (%d/%d)",
                                        s.formations[ri].name, s.formations[ri].totalAlive(), s.formations[ri].totalMax());
        ImGui::EndTooltip();
    }
}

void drawFormationTable(const char* id, const char* heading, const Formation oob[kMaxFormations],
                        Side side, uint8_t lastEngaged) {
    static const char* const kFronts[5] = {"North", "N-Ctr", "S-Ctr", "South", "Res"};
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
    LogPrintf("[DYNAMIC] Strategic engine ready (%s v%u, %dh ticks, %d formations, %d sectors)\n",
              DynamicCampaignStore::kFileName, DynamicCampaignStore::kVersion,
              StrategicClock::kTickHours, kMaxFormations, kMaxSectors);
}

bool hasBattleResult() {
    return g_havePendingLosses && g_committedMission.valid;
}

void recordRemoteTankLoss() {
    // Wingmen occupy a roster M1A2 (unit 0). Count each only once, after
    // receiving the owning machine's final report.
    ensureLock();
    EnterCriticalSection(&g_lock);
    g_pendingBlueLoss.add(0);
    g_pendingBlueRoster.add(0);
    LeaveCriticalSection(&g_lock);
}

void captureBattleLosses() {
    if (!CampaignIsActive() || blockedByLan()) return;
    auto battle = CampaignDirectorBattleManifest(deploy::count(deploy::deployed()));
    int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        uint32_t obj = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!validPtr(obj) || mem<int>(obj + 0x38) != 1) continue;
        uint32_t td = mem<uint32_t>(obj + 0x288);
        if (!validPtr(td)) continue;
        if (mem<uint8_t>(td + 0x30) != 0) continue; // still alive
        uint32_t side = mem<uint32_t>(td + 0x30) & 0xC000u;
        int unitType = mem<int>(obj + 0x74);
        // CreatePlatoon (v1.2 0x41D8E7) copies field 9 to each vehicle.
        int slot = mem<int>(obj + 0x17c);
        if (side == 0x8000u && coop::remoteTank(mem<int>(td+0xe8))) continue;
        if (side == 0x8000u) battle.recordDeath(Side::Blue, slot, unitType);
        else if (side == 0x4000u) battle.recordDeath(Side::Red, slot, unitType);
    }
    const int confirmed = CampaignDirectorCaptureAirLosses();
    ensureLock();
    EnterCriticalSection(&g_lock);
    g_pendingAirLosses = confirmed;
    g_pendingStrongpoints = strongpoint::broken();
    g_pendingBlueLoss   = battle.blueTotal;
    g_pendingRedLoss    = battle.redTotal;
    g_pendingBlueRoster = battle.blueRoster;
    g_pendingRedRoster  = battle.redRoster;
    g_havePendingLosses = true;
    LeaveCriticalSection(&g_lock);
    LogPrintf("[DYNAMIC] Battle losses captured: blue=%d red=%d roster/deployed blue=%d/%d red=%d/%d\n",
              battle.blueTotal.total(), battle.redTotal.total(),
              battle.blueRoster.total(), battle.deployed(Side::Blue).total(),
              battle.redRoster.total(), battle.deployed(Side::Red).total());
}

void onCampaignEnter(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts) {
    if (blockedByLan() || !snap.valid || !snap.repairKey) return;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    DynamicCampaignTick tick{};
    DynamicCampaignSlot* s = g_store.sync(snap, ts, &tick);
    if (s && tick.changed) {
        for (int t = tick.fromTick + 1; t <= tick.toTick; ++t) runOneTickLocked(*s, t);
        std::string path = storePath();
        bool saved = g_store.save(path.c_str());
        if (tick.created) logState(saved ? "Created" : "Created(save failed)", *s, tick);
        else if (tick.reset) logState(saved ? "Reset" : "Reset(save failed)", *s, tick);
        else logState(saved ? "Synced" : "Synced(save failed)", *s, tick);
    } else if (s) {
        // A save from before the final battle existed gets it here.
        if (s->war() != War::Fighting && s->repairMissionBoard()) g_store.save(storePath().c_str());
        logState("Entered", *s, tick);
    }
    LeaveCriticalSection(&g_lock);
}

int onPostBattle(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts, bool won, bool kia,
                 bool bonusAdvance) {
    if (blockedByLan() || !snap.valid || !snap.repairKey) return 0;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    const bool hadLosses = g_havePendingLosses;
    const BattleResult battle{won, kia, bonusAdvance, g_pendingBlueLoss.total(), g_pendingRedLoss.total(),
                              g_pendingAirLosses, g_pendingBlueRoster, g_pendingRedRoster,
                              g_pendingStrongpoints, objectives::planned, objectives::now,
                              CampaignDirectorFuelBurned()};
    g_havePendingLosses = false;
    g_pendingBlueLoss = g_pendingRedLoss = {};
    g_pendingBlueRoster = g_pendingRedRoster = {};
    g_pendingAirLosses = g_pendingStrongpoints = 0;

    DynamicCampaignTick tick{};
    DynamicCampaignSlot* s = g_store.sync(snap, ts, &tick);
    int elapsed = 0;
    if (s) {
        s->ensureWorld();
        bool changed = tick.changed;
        const std::string previousIntel = s->economy.lastEventText;
        const Before before(*s);
        Commitments busy = 0;
        if (hadLosses) {
            const ActiveMission committed = g_committedMission;
            const int cpBefore = s->economy.commandPoints, salvageBefore = s->economy.salvage;
            settleMissionSpending(*s, committed);
            const int cpSpent = cpBefore - s->economy.commandPoints;
            const int salvageSpent = salvageBefore - s->economy.salvage;
            g_committedMission = {};
            const auto resolution = resolveOperation(*s, committed, battle);
            busy = resolution.busy;
            g_lastReport = resolution.report;
            g_lastReport.spentCp = int16_t(cpSpent);
            g_lastReport.spentSalvage = int16_t(salvageSpent);
            g_lastReport.ticksFired = int16_t(tick.ticksElapsed);
            before.write(g_lastReport);
            const auto& rep = g_lastReport;
            LogPrintf("[DYNAMIC] BLUE %s: -%d (%d/%d left), battlefield=%d\n", rep.blueName,
                      rep.blueLosses, rep.blueAlive, rep.blueMax, battle.blueTotal);
            LogPrintf("[DYNAMIC] RED %s: -%d (%d/%d left), battlefield=%d\n", rep.redName,
                      rep.redLosses, rep.redAlive, rep.redMax, rep.redBattleLosses);
            LogPrintf("[DYNAMIC] Sector %s (front %d): %s (%d%%)%s\n", rep.sectorName,
                      rep.front, sectorOwnerName(rep.ownerAfter), rep.ctrlAfter, rep.flipped ? " FLIPPED" : "");
            LogPrintf("[DYNAMIC] Strongpoints broken=%d, fortification %d -> %d\n",
                      rep.strongpoints, rep.fortBefore, rep.fortAfter);
            g_reportUnshown = true;
            changed = true;
        }

        elapsed = tick.ticksElapsed;
        for (int32_t t = tick.fromTick + 1; t <= tick.toTick; ++t) {
            runOneTickLocked(*s, t, busy);
            changed = true;
        }
        if (hadLosses && previousIntel != s->economy.lastEventText) {
            std::snprintf(g_lastReport.eventText, sizeof g_lastReport.eventText, "%s", s->economy.lastEventText);
        }
        if (hadLosses && !elapsed) s->repairMissionBoard();
        if (changed) {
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
    clearMissionSpending();
    ensureLock();
    EnterCriticalSection(&g_lock);
    g_havePendingLosses = false;
    g_pendingBlueLoss   = {};
    g_pendingRedLoss    = {};
    g_pendingBlueRoster = g_pendingRedRoster = {};
    g_pendingAirLosses = g_pendingStrongpoints = 0;
    g_committedMission  = {};
    g_lastReport        = {};
    g_reportUnshown     = false;
    LeaveCriticalSection(&g_lock);
}

bool lastReport(LastBattleReport& out) {
    ensureLock();
    EnterCriticalSection(&g_lock);
    out = g_lastReport;
    bool ok = g_lastReport.hasBattle;
    LeaveCriticalSection(&g_lock);
    return ok;
}

bool hasUnshownReport() {
    ensureLock();
    EnterCriticalSection(&g_lock);
    bool ok = g_reportUnshown && g_lastReport.hasBattle;
    LeaveCriticalSection(&g_lock);
    return ok;
}

void markReportShown() {
    ensureLock();
    EnterCriticalSection(&g_lock);
    g_reportUnshown = false;
    LeaveCriticalSection(&g_lock);
}

static bool operationCommitted() {
    ensureLock();
    EnterCriticalSection(&g_lock);
    const bool on = g_committedMission.valid;
    LeaveCriticalSection(&g_lock);
    return on;
}

int restAndRefit(int hours) {
    if (hours <= 0 || g_cfg.campaignMode != CAMPAIGN_DYNAMIC || blockedByLan() || !CampaignIsActive()) return 0;
    if (operationCommitted()) {
        OverlayShowToast("Time does not pass once an operation is committed.", 4500);
        return 0;
    }
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (!snap.valid || !snap.repairKey) return 0;

    damage::advanceRepairs(hours);

    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    DynamicCampaignTick tick{};
    DynamicCampaignSlot* s = g_store.sync(snap, nullptr, &tick);
    int ticks = 0;
    std::string news;
    if (s) {
        s->ensureWorld();
        const Before before(*s);
        int32_t from = tick.fromTick;
        ticks = s->clock.addRest(hours);
        s->economy.restCount = uint16_t(std::min(65535, int(s->economy.restCount) + 1));
        int expired = 0;
        std::vector<Missed> missed;
        for (int32_t t = from + 1; t <= s->clock.lastTick; ++t) {
            collectMissed(missed, s->missions, s->sectors, t);
            expired += runOneTickLocked(*s, t);
        }
        before.write(g_lastReport);
        s->repairMissionBoard();
        news = restNews(hours, missed, expired);
        s->economy.setEvent(EventKind::RestRefit, restNews(hours, missed, expired, sizeof s->economy.lastEventText).c_str());
        s->lastUsedSeq = g_store.nextSeq++;
        std::string path = storePath();
        bool saved = g_store.save(path.c_str());
        LogPrintf("[DYNAMIC] Rest +%dh -> Day %d %02d:00 tick=%d (+%d) saved=%d\n",
                  hours, s->clock.day(), s->clock.hourOfDay(), s->clock.lastTick, ticks, saved ? 1 : 0);
    }
    LeaveCriticalSection(&g_lock);
    if (!news.empty()) OverlayShowToast(news.c_str(), 7000);
    return ticks;
}

static spending::Pending pendingSpending;

void clearMissionSpending() {
    ensureLock();
    EnterCriticalSection(&g_lock);
    pendingSpending = {};
    LeaveCriticalSection(&g_lock);
}

void uncommit() {
    ensureLock();
    EnterCriticalSection(&g_lock);
    g_committedMission = {};
    LeaveCriticalSection(&g_lock);
}

bool stageMissionSpending(const DynamicCampaignSlot& slot, int extraPoints, bool rush, int support) {
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC || blockedByLan() || !CampaignIsActive()) return false;
    ensureLock();
    EnterCriticalSection(&g_lock);
    pendingSpending = {};
    auto* live = g_store.find(slot.campaignKey);
    const auto& m = g_committedMission;
    spending::Pending order{slot.campaignKey, slot.lastBattles, m.missionIdx, m.sectorIdx, extraPoints, rush};
    order.support = support;
    const bool ok = live && m.valid && live->lastBattles == slot.lastBattles &&
                    live->selectedMission == m.missionIdx && order.affordable(live->economy);
    if (ok) pendingSpending = order;
    LeaveCriticalSection(&g_lock);
    return ok;
}

bool buyRecon(int idx) {
    if (idx < 0 || idx >= kMaxMissions || g_cfg.campaignMode != CAMPAIGN_DYNAMIC || blockedByLan() ||
        !CampaignIsActive()) return false;
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (!snap.valid || !snap.repairKey) return false;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    auto* s = g_store.find(snap.repairKey);
    bool ok = false;
    if (s) {
        auto& m = s->missions[idx];
        const int enemy = m.redFormation < kMaxFormations ? s->formations[m.redFormation].totalAlive() : m.estimatedEnemy;
        ok = spending::recon(s->economy, m, enemy);
    }
    if (ok) {
        if (g_committedMission.valid && g_committedMission.missionIdx == idx) g_committedMission = missionAt(*s, idx);
        s->lastUsedSeq = g_store.nextSeq++;
        g_store.save(storePath().c_str());
        LogPrintf("[DYNAMIC] Recon bought for %s, %d CP left\n", s->missions[idx].title, s->economy.commandPoints);
    }
    LeaveCriticalSection(&g_lock);
    return ok;
}

Purchase buyResupply() {
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC || blockedByLan() || !CampaignIsActive()) return Purchase::Unavailable;
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (!snap.valid || !snap.repairKey) return Purchase::Unavailable;
    ensureLock();
    EnterCriticalSection(&g_lock);
    auto result = Purchase::Unavailable;
    const auto& m = g_committedMission;
    if (const auto* live = g_store.find(snap.repairKey); live && m.valid) {
        auto order = pendingSpending;
        // Nothing was bought before the battle, so there is no order to add to yet.
        if (!order.campaign) order = {live->campaignKey, live->lastBattles, m.missionIdx, m.sectorIdx};
        order.support |= spending::Resupply;
        result = order.affordable(live->economy) ? Purchase::Ok : Purchase::TooExpensive;
        if (result == Purchase::Ok) pendingSpending = order;
    }
    LeaveCriticalSection(&g_lock);
    return result;
}

static bool changeWar(const char* what, void (*change)(DynamicCampaignSlot&, const CampaignSnapshot&)) {
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (blockedByLan() || !snap.valid || !snap.repairKey) return false;
    bool changed = false;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    if (auto* s = g_store.find(snap.repairKey); s && s->war() != War::Fighting && s->war() != War::Final) {
        change(*s, snap);
        s->lastUsedSeq = g_store.nextSeq++;
        g_committedMission = {};
        g_lastReport = {};
        g_reportUnshown = false;
        const bool saved = g_store.save(storePath().c_str());
        LogPrintf("[DYNAMIC] %s, saved=%d\n", what, saved ? 1 : 0);
        changed = true;
    }
    LeaveCriticalSection(&g_lock);
    return changed;
}
void continueWar() {
    changeWar("Free play after the war", [](DynamicCampaignSlot& s, const CampaignSnapshot&) {
        s.warEnd = DynamicCampaignSlot::FreePlay;
        s.economy.setEvent(EventKind::None, "");
        s.repairMissionBoard();
    });
}
void restartWar() {
    // SAMs, air wing, cleared sites and other effects belong to the old war as well.
    if (changeWar("New campaign on a fresh map", [](DynamicCampaignSlot& s, const CampaignSnapshot& snap) {
        s.resetForCampaign(snap, s.lastUsedSeq);
    })) CampaignDirectorRestartTheater();
}

void applyMissionRepairs(damage::Repairs& repairs) {
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC || blockedByLan()) return;
    ensureLock();
    EnterCriticalSection(&g_lock);
    if (g_committedMission.valid && g_committedMission.missionIdx == pendingSpending.mission &&
        g_committedMission.sectorIdx == pendingSpending.sector)
        pendingSpending.apply(repairs);
    LeaveCriticalSection(&g_lock);
}

void settleMissionSpending(DynamicCampaignSlot& slot, const ActiveMission& committed) {
    const int cost = pendingSpending.cp();
    if (pendingSpending.settle(slot.economy, slot.campaignKey, slot.lastBattles,
                               committed.valid ? committed.missionIdx : -1, committed.sectorIdx))
        LogPrintf("[DYNAMIC] Paid %d CP for the battle, %d left\n", cost, int(slot.economy.commandPoints));
}

void selectMission(int idx) {
    if (idx < 0 || idx >= kMaxMissions || blockedByLan() || !CampaignIsActive()) return;
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (!snap.valid || !snap.repairKey) return;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    if (auto* s = g_store.find(snap.repairKey)) {
        if (s->missions[idx].valid) {
            s->selectedMission = uint8_t(idx);
            s->lastUsedSeq = g_store.nextSeq++;
            g_store.save(storePath().c_str());
        }
    }
    LeaveCriticalSection(&g_lock);
}

bool commitSelectedMission(ActiveMission* out) {
    if (out) *out = ActiveMission{};
    if (blockedByLan() || !CampaignIsActive()) return false;
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (!snap.valid || !snap.repairKey) return false;
    bool ok = false;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    if (auto* s = g_store.find(snap.repairKey)) {
        s->ensureWorld();
        int idx = -1;
        if (s->selectedMission < kMaxMissions && s->missions[s->selectedMission].valid) {
            idx = s->selectedMission;
        } else {
            for (int i = 0; i < kMaxMissions; ++i)
                if (s->missions[i].valid) { idx = i; break; }
        }
        if (idx >= 0) {
            s->selectedMission = uint8_t(idx);
            g_committedMission = missionAt(*s, idx);
            ok = g_committedMission.valid;
            if (ok && out) *out = g_committedMission;
            if (ok) {
                s->lastUsedSeq = g_store.nextSeq++;
                g_store.save(storePath().c_str());
                LogPrintf("[DYNAMIC] Committed mission: %s (front=%d sector=%s grid=%d,%d red=%s)\n",
                          g_committedMission.title, g_committedMission.front,
                          g_committedMission.sectorName, g_committedMission.gx, g_committedMission.gz,
                          g_committedMission.redName);
            }
        }
    }
    LeaveCriticalSection(&g_lock);
    return ok;
}

bool activeMission(ActiveMission& out) {
    out = ActiveMission{};
    if (blockedByLan() || !CampaignIsActive()) return false;
    ensureLock();
    EnterCriticalSection(&g_lock);
    if (g_committedMission.valid) {
        out = g_committedMission;
        LeaveCriticalSection(&g_lock);
        return true;
    }
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (snap.valid && snap.repairKey) {
        ensureLoadedLocked();
        if (auto* s = g_store.find(snap.repairKey)) {
            s->ensureWorld();
            int idx = (s->selectedMission < kMaxMissions && s->missions[s->selectedMission].valid)
                    ? int(s->selectedMission) : -1;
            if (idx < 0) {
                for (int i = 0; i < kMaxMissions; ++i)
                    if (s->missions[i].valid) { idx = i; break; }
            }
            if (idx >= 0) out = missionAt(*s, idx);
        }
    }
    LeaveCriticalSection(&g_lock);
    return out.valid;
}

bool corridorProgress(int outPct[4]) {
    if (!outPct || blockedByLan() || !CampaignIsActive()) return false;
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (!snap.valid || !snap.repairKey) return false;
    bool ok = false;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    if (auto* s = g_store.find(snap.repairKey)) {
        if (s->worldInitialized) {
            for (int f = 0; f < 4; ++f) outPct[f] = corridorProgressPct(s->sectors, f);
            ok = true;
        }
    }
    LeaveCriticalSection(&g_lock);
    return ok;
}

int planEnemyPlatoons(int front, int maxPlatoons, int* outPids, int* outCounts,
                      char* outFormationName, size_t nameCap, int explicitRedIdx) {
    if (blockedByLan() || !CampaignIsActive() || maxPlatoons <= 0 || !outPids || !outCounts) return 0;
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (!snap.valid || !snap.repairKey) return 0;
    int count = 0;
    ensureLock();
    EnterCriticalSection(&g_lock);
    ensureLoadedLocked();
    if (auto* s = g_store.find(snap.repairKey)) {
        s->ensureWorld();
        int ri = pickMissionFormation(s->formations, Side::Red, front, explicitRedIdx);
        if (ri >= 0) {
            count = planPlatoons(s->formations[ri], maxPlatoons, outPids, outCounts);
            if (outFormationName && nameCap > 0)
                std::snprintf(outFormationName, nameCap, "%s", s->formations[ri].name);
        }
    }
    LeaveCriticalSection(&g_lock);
    return count;
}

bool current(DynamicCampaignSlot& out) {
    out = DynamicCampaignSlot{};
    if (blockedByLan() || !CampaignIsActive()) return false;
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

void drawSidebarSummary() {
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC || !CampaignIsActive() || blockedByLan()) return;
    DynamicCampaignSlot s{};
    if (!current(s) || !s.worldInitialized) return;
    int b = 0, r = 0, c = 0;
    countSectorControl(s.sectors, b, r, c);
    ImGui::Separator();
    ImGui::TextColored({0.55f, 0.94f, 0.68f, 1.0f}, "Dynamic Theater  |  Day %d %02d:00",
                       s.clock.day(), s.clock.hourOfDay());
    ImGui::Text("Sectors: NATO %d / %d contested / OPFOR %d", b, c, r);
    ImGui::Text("CP: %d  |  Intel: %d%%  |  Threat: %d%%",
                s.economy.commandPoints, s.economy.intelAccuracy, s.economy.aiPressure);
    drawStrategicMapCanvas(s, 108.0f);
    if (s.economy.lastEventText[0]) {
        ImGui::TextColored({0.98f, 0.84f, 0.42f, 1.0f}, "%s", s.economy.lastEventText);
    }
}

void draw() {
    if (!CampaignIsActive() || blockedByLan()) return;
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
    ImGui::SeparatorText("Strategic clock & readiness");
    ImGui::Text("Day %d, %02d:00  |  Tick %d  |  Next tick in %dh",
                s.clock.day(), s.clock.hourOfDay(), s.clock.lastTick, s.clock.hoursToNextTick());
    if (s.clock.restHours > 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("(+%dh rest)", s.clock.restHours);
    }
    if (s.worldInitialized) {
        int b = 0, r = 0, c = 0;
        countSectorControl(s.sectors, b, r, c);
        ImGui::Text("CP: %d  |  Salvage: %d  |  Intel: %d%%  |  Threat: %d%%  |  Sectors: %d/%d/%d",
                    s.economy.commandPoints, s.economy.salvage, s.economy.intelAccuracy,
                    s.economy.aiPressure, b, c, r);
        if (!g_stats.inGlide3D && g_cfg.campaignMode == CAMPAIGN_DYNAMIC) {
            const bool committed = operationCommitted();
            ImGui::BeginDisabled(committed);
            if (ImGui::SmallButton("Rest & Refit +12h")) restAndRefit(12);
            ImGui::SameLine();
            if (ImGui::SmallButton("Rest & Refit +24h")) restAndRefit(24);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip(committed ? "Time does not pass once an operation is committed." :
                                  "Repairs tanks, brings new ones closer and resupplies formations. Enemy forces advance and operations can expire.");
        }
        if (s.economy.lastEventText[0]) {
            ImGui::TextColored({0.98f, 0.84f, 0.42f, 1.0f}, "%s", s.economy.lastEventText);
        }
    }
    ImGui::TextDisabled("Save key %08X  |  %dW-%dL  |  %s v%u",
                        s.campaignKey, s.lastWins, s.lastLosses,
                        DynamicCampaignStore::kFileName, DynamicCampaignStore::kVersion);

    if (s.worldInitialized && ImGui::CollapsingHeader("Strategic Map (Theater corridors)")) {
        drawStrategicMapCanvas(s, 175.0f);
    }
    if (s.worldInitialized && ImGui::CollapsingHeader("Dynamic Mission Board")) {
        for (int i = 0; i < kMaxMissions; ++i) {
            const auto& m = s.missions[i];
            if (!m.valid) continue;
            int hoursLeft = isFinale(m) ? 0 : std::max(0, int(m.expiresAtTick) * StrategicClock::kTickHours - s.clock.totalHours());
            char label[128];
            std::snprintf(label, sizeof label, "[%s] %s  (~%d veh, %d%% intel, %dh left)##dm%d",
                          m.priority == 2 ? "CRIT" : m.priority == 1 ? "OPS" : "LOW",
                          m.title, m.estimatedEnemy, m.intelConfidence, hoursLeft, i);
            if (ImGui::Selectable(label, s.selectedMission == i)) selectMission(i);
            ImGui::TextDisabled("   Reward: +%d CP  |  %s", m.rewardCp, m.consequence);
        }
    }
    if (s.oobInitialized && ImGui::CollapsingHeader("Order of Battle (hover formation for vehicles)")) {
        drawFormationTable("##oob_blue", "Friendly Formations", s.formations, Side::Blue, s.lastBlueFormation);
        drawFormationTable("##oob_red",  "OPFOR Formations",    s.formations, Side::Red,  s.lastRedFormation);
    }
}

} // namespace m1::dynamic

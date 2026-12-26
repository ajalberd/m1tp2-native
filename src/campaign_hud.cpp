#include "campaign_history.h"
#include "crew.h"
#include "deployment.h"
#include "dynamic_campaign.h"
#include "net_lan.h"
#include "campaign_coop.h"
#include "campaign_worker.h"
#include "vehicle_damage.h"
#include "campaign_director.h"
#include "overlay_ui.h"
#include "common.h"
#include "patch.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace m1 {

namespace {

constexpr uint32_t kVaSeedRandTime        = 0x41EB00;
constexpr uint32_t kVaRandRange           = 0x41EAD0;
constexpr uint32_t kVaSimulateOtherFronts = 0x42A370;
constexpr uint32_t kVaPushFrontDelta      = 0x42A480;
constexpr uint32_t kVaApplyFrontBranch    = 0x42A610;
constexpr uint32_t kVaCallSimOtherFronts  = 0x429D17; // call 0x42A370 inside CampaignPostBattle
constexpr uint32_t kVaCallApplyBranch     = 0x42A527; // call 0x42A610 inside CheckFrontBranches

constexpr uint32_t kVaCampaignCheckpoint  = 0x429DE0; // battles and hours that end a stock campaign
constexpr uint32_t kVaCallCheckpoint      = 0x429DB7; // call 0x429DE0 inside CampaignPostBattle

static const char* const kFrontNames[4] = { "RED", "GRN", "YEL", "BLU" };

struct FlankEventState {
    bool active     = false;
    bool pending    = false;
    bool isPullback = false;
    int  front      = -1;
    int  battles    = -1;
    char text[128]  = {};
};

History         g_history;
FlankEventState g_flankEvent;
uint8_t* g_activeCampaign = nullptr;
int      g_mapScreenDepth = 0;
int      g_briefingDepth  = 0;
int      g_menuScreenDepth = 0;
int      g_selectServiceDepth = 0;

using SeedRandTimeFn    = void(__cdecl*)();
using RandRangeFn       = int(__cdecl*)(int lo, int hi);
using WinPermilleFn     = int(__cdecl*)(void* campSub);
using SimOtherFrontsFn  = void(__cdecl*)(void* camp);
using PushFrontDeltaFn  = void(__cdecl*)(void* camp, int frontIdx, int delta);
using ApplyBranchFn     = void(__cdecl*)(void* camp, const int32_t* branchRec);
using ShowCampMapFn     = void(__cdecl*)(void* camp);
using ShowBriefingFn    = int(__cdecl*)(void* camp, void* btlData, int flags);
using SelectServiceFn   = int16_t(__cdecl*)(void* platoonSlot);
using CampPreBattleFn   = int(__cdecl*)(void* camp);
using CampPostBattleFn  = int(__cdecl*)(void* camp, void* btlData, void* result);
using CampMainLoopFn    = int(__cdecl*)(void* camp);

static bool IsReadablePtr(const void* p, size_t bytes);

bool dynamicFronts() {
    return g_cfg.campaignMode == CAMPAIGN_DYNAMIC && (!NetLanSessionActive() || coop::hosting());
}

static int ReadFrontMaxNodes(int frontIdx) {
    if (frontIdx < 0 || frontIdx > 3) return 0;
    const uint32_t* frontPtrs = reinterpret_cast<const uint32_t*>(addr::g_FrontDataPtrs);
    const int32_t* dat = reinterpret_cast<const int32_t*>(static_cast<uintptr_t>(frontPtrs[frontIdx]));
    if (!IsReadablePtr(dat, 4)) return 0;
    int n = *dat;
    return (n > 1 && n <= 200) ? n : 0;
}

static int FrontNodeToPct(int node, int maxNodes) {
    if (maxNodes <= 1) return 50;
    int clamped = std::clamp(node, 0, maxNodes - 1);
    return ((maxNodes - 1 - clamped) * 100) / (maxNodes - 1);
}

// Exact 1998 MicroProse AI-Front / 10 Bugfix (0x42A395):
// 0x429F60 returns win rate in permille (0..1000). Checkpoint evaluator 0x429EC0 divides by 10,
// but SimulateOtherFronts (0x42A370) forgot to divide by 10, comparing a 0..100 roll against 0..1000!
int __cdecl Hook_GetWinPctForAiFronts(void* campSub) {
    int permille = reinterpret_cast<WinPermilleFn>(addr::CampaignGetWinPermille)(campSub);
    if (g_cfg.fixCampaignFrontBug) {
        int pct = permille / 10;
        LogPrintf("[CAMPAIGN] AI-Fronts winPct=%d%% (fixed from buggy permille=%d)\n", pct, permille);
        return pct;
    }
    return permille;
}

static void SyncNativeFrontsLocked(uint8_t* camp) {
    if (!camp || !IsReadablePtr(camp, 0x520) || g_cfg.campaignMode != CAMPAIGN_DYNAMIC) return;
    int pcts[4]{};
    if (!dynamic::corridorProgress(pcts)) return;
    char logBuf[256]{};
    int pos = std::snprintf(logBuf, sizeof logBuf, "[CAMPAIGN] Synced native fronts from sectors:");
    for (int i = 0; i < 4; ++i) {
        uint8_t* fr = camp + 0x468 + i * 0x28;
        if (*reinterpret_cast<const int32_t*>(fr + 0x00) == 0) continue;
        int maxNodes = ReadFrontMaxNodes(i);
        if (maxNodes <= 1) continue;
        int32_t cur  = *reinterpret_cast<int32_t*>(fr + 0x04);
        int32_t next = dynamic::corridorNodeFromPct(pcts[i], maxNodes);
        *reinterpret_cast<int32_t*>(fr + 0x04) = next;
        *reinterpret_cast<int32_t*>(fr + 0x10) = next - cur;
        if (pos > 0 && pos < int(sizeof logBuf) - 36)
            pos += std::snprintf(logBuf + pos, sizeof logBuf - pos, " %s=%d%%(n%d/%d)",
                                 kFrontNames[i], pcts[i], next, maxNodes - 1);
    }
    LogPrintf("%s\n", logBuf);
}

// Balanced AI-front simulation replacing stock 0x42A370 when fixCampaignFrontBug is enabled:
// Fixes the 1998 /10 permille bug AND softens stock's Day 1-2 (+50) blitz & (+20/+10) retreat
// snowball so undefeated players don't watch all three allied fronts collapse simultaneously on Day 1-2.
void __cdecl Hook_SimulateOtherFronts(void* camp) {
    if (dynamicFronts() && camp && IsReadablePtr(camp, 0x520)) {
        // In Dynamic mode, the 6-hour strategic AI & sector map are the single source of truth.
        SyncNativeFrontsLocked(static_cast<uint8_t*>(camp));
        return;
    }
    if (!g_cfg.fixCampaignFrontBug || !camp || !IsReadablePtr(camp, 0x520)) {
        reinterpret_cast<SimOtherFrontsFn>(kVaSimulateOtherFronts)(camp);
        return;
    }

    uint8_t* c = reinterpret_cast<uint8_t*>(camp);
    reinterpret_cast<SeedRandTimeFn>(kVaSeedRandTime)();

    int permille = reinterpret_cast<WinPermilleFn>(addr::CampaignGetWinPermille)(c + 0x3F4);
    int winPct   = std::clamp(permille / 10, 0, 100);
    int elapsedDays = *reinterpret_cast<const int32_t*>(c + 0x45C);
    int playerFront = *reinterpret_cast<const int32_t*>(c + 0x460);

    auto randRange = reinterpret_cast<RandRangeFn>(kVaRandRange);
    auto pushDelta = reinterpret_cast<PushFrontDeltaFn>(kVaPushFrontDelta);

    // Day 1-2 opening OPFOR push softened from +50 to +20; retreat momentum from +20/+10 to +8/+5.
    const int blitzBonus = (elapsedDays < 2) ? 20 : 0;
    const int routThresh = std::max(95, winPct + 10);
    const int retThresh  = std::min(90, winPct);

    char summary[256] = {};
    int pos = std::snprintf(summary, sizeof(summary),
                            "[CAMPAIGN] AI-Fronts balanced (winPct=%d%% day=%d blitz=+%d):",
                            winPct, elapsedDays + 1, blitzBonus);

    for (int i = 0; i < 4; ++i) {
        uint8_t* fr = c + 0x468 + i * 0x28;
        if (*reinterpret_cast<const int32_t*>(fr + 0x00) == 0) continue;
        if (i == playerFront) continue;

        int rawRoll   = randRange(0, 100);
        int prevDelta = *reinterpret_cast<const int32_t*>(fr + 0x10);
        int mom       = (prevDelta >= 2) ? 8 : (prevDelta == 1 ? 5 : (prevDelta <= -1 ? -5 : 0));
        int roll      = rawRoll + blitzBonus + mom;

        int delta = 0;
        if (roll > routThresh) {
            delta = 2;
        } else if (roll > retThresh) {
            delta = 1;
        } else if (roll <= (winPct / 2)) {
            delta = -1;
        }

        int32_t curNode = *reinterpret_cast<int32_t*>(fr + 0x04);
        int32_t nextNode = curNode + delta;
        *reinterpret_cast<int32_t*>(fr + 0x04) = nextNode;
        pushDelta(camp, i, delta);

        int maxNodes = ReadFrontMaxNodes(i);
        if (nextNode < 0) nextNode = 0;
        if (maxNodes > 0 && nextNode >= maxNodes) nextNode = maxNodes - 1;
        *reinterpret_cast<int32_t*>(fr + 0x04) = nextNode;

        if (pos > 0 && pos < static_cast<int>(sizeof(summary)) - 32) {
            pos += std::snprintf(summary + pos, sizeof(summary) - pos,
                                 " %s(r=%d->%+d,n=%d)", kFrontNames[i], roll, delta, nextNode);
        }
    }
    LogPrintf("%s\n", summary);
}

// Intercepts stock ApplyFrontBranch (0x42A610) when a neighboring front's retreat/advance triggers
// a forced player-front pullback or redeployment from RED/GREEN/YELLOW/BLUE.DAT branch tables.
void __cdecl Hook_ApplyFrontBranch(void* camp, const int32_t* branchRec) {
    if (camp && branchRec && IsReadablePtr(camp, 0x520) && IsReadablePtr(branchRec, 36)) {
        int triggerFront = branchRec[0];
        int triggerNode  = branchRec[1];
        int newFront     = branchRec[5];
        int newNode      = branchRec[6];
        if (newFront >= 0 && newFront <= 3) {
            const uint8_t* c = reinterpret_cast<const uint8_t*>(camp);
            int oldFront = std::clamp(*reinterpret_cast<const int32_t*>(c + 0x460), 0, 3);
            int oldNode  = *reinterpret_cast<const int32_t*>(c + 0x468 + oldFront * 0x28 + 4);
            int oldMax   = ReadFrontMaxNodes(oldFront);
            int newMax   = ReadFrontMaxNodes(newFront);
            int oldPct   = FrontNodeToPct(oldNode, oldMax);
            int newPct   = FrontNodeToPct(newNode, newMax);
            const char* trigName = (triggerFront >= 0 && triggerFront <= 3) ? kFrontNames[triggerFront] : "FLANK";

            g_flankEvent = FlankEventState{};
            g_flankEvent.active     = true;
            g_flankEvent.pending    = true;
            g_flankEvent.front      = newFront;

            if (newFront != oldFront) {
                g_flankEvent.isPullback = (newPct < oldPct);
                std::snprintf(g_flankEvent.text, sizeof(g_flankEvent.text),
                              "REDEPLOYED: %s flank shift -> moved %s to %s (%d%%)",
                              trigName, kFrontNames[oldFront], kFrontNames[newFront], newPct);
            } else if (newNode > oldNode) {
                g_flankEvent.isPullback = true;
                std::snprintf(g_flankEvent.text, sizeof(g_flankEvent.text),
                              "FLANK COLLAPSE: %s gave way -> %s pulled back (%d%% -> %d%%)",
                              trigName, kFrontNames[newFront], oldPct, newPct);
            } else {
                g_flankEvent.isPullback = false;
                std::snprintf(g_flankEvent.text, sizeof(g_flankEvent.text),
                              "FLANK SHIFT: %s pushed -> %s repositioned (%d%% -> %d%%)",
                              trigName, kFrontNames[newFront], oldPct, newPct);
            }
            LogPrintf("[CAMPAIGN] %s (trigger=%s node=%d, %s node %d -> %s node %d)\n",
                      g_flankEvent.text, trigName, triggerNode,
                      kFrontNames[oldFront], oldNode, kFrontNames[newFront], newNode);
        }
    }
    if (dynamicFronts()) {
        LogPrintf("[CAMPAIGN] Dynamic mode: skipped legacy front-branch override\n");
        return;
    }
    reinterpret_cast<ApplyBranchFn>(kVaApplyFrontBranch)(camp, branchRec);
}

static void SyncDynamicEnter() {
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (!snap.valid) return;
    if (g_cfg.campaignMode == CAMPAIGN_DYNAMIC) {
        DirectorTheaterSummary th{};
        CampaignDirectorGetTheaterSummary(th);
        if (th.valid) {
            auto summary = dynamic::StrategicTheaterSummary::from(th);
            dynamic::onCampaignEnter(snap, &summary);
            return;
        }
    }
    dynamic::onCampaignEnter(snap, nullptr);
}


static void SyncDynamicEnter();
void __cdecl Hook_ShowCampaignMap(void* camp) {
    if (NetLanSessionActive() && !coop::hosting()) {
        reinterpret_cast<ShowCampMapFn>(addr::ShowCampaignMap)(camp);
        return;
    }
    if (camp) g_activeCampaign = reinterpret_cast<uint8_t*>(camp);
    SyncDynamicEnter();
    // Dynamic mode has its own update screen. The stock one describes a front that no longer exists.
    if (dynamicFronts() && CampaignIsActive()) {
        if (dynamic::hasUnshownReport()) OverlayRunCampaignUpdateModal();
        return;
    }
    g_mapScreenDepth++;
    reinterpret_cast<ShowCampMapFn>(addr::ShowCampaignMap)(camp);
    g_mapScreenDepth--;
}

int16_t __cdecl Hook_SelectServiceDialog(void* platoonSlot) {
    g_selectServiceDepth++;
    int16_t res = reinterpret_cast<SelectServiceFn>(addr::SelectServiceDialog)(platoonSlot);
    g_selectServiceDepth--;
    return res;
}

int __cdecl Hook_ShowBriefingScreen(void* camp, void* btlData, int flags) {
    if (camp) g_activeCampaign = reinterpret_cast<uint8_t*>(camp);
    // The map first: the cities held there set the requisition points of the board.
    SyncDynamicEnter();
    CampaignDirectorOnBriefingEnter();
    if (g_cfg.campaignMode == CAMPAIGN_DYNAMIC && !NetLanSessionActive() && dynamic::hasUnshownReport()) {
        OverlayRunCampaignUpdateModal();
    }
    if (g_cfg.campaignMode == CAMPAIGN_DYNAMIC && g_cfg.interactiveOpsBoard) {
        if (!OverlayRunMissionSelectModal()) {
            return 0;
        }
    }
    g_briefingDepth++;
    int res = reinterpret_cast<ShowBriefingFn>(addr::ShowBriefingScreen)(camp, btlData, flags);
    g_briefingDepth--;
    if (campaign_worker::active()) LogPrintf("[AUTOPILOT] Briefing returned %d\n", res);
    // Backed out. Nothing is committed any more, so time can pass and nothing is paid.
    if (!res && dynamicFronts() && !NetLanSessionActive()) {
        dynamic::clearMissionSpending();
        dynamic::uncommit();
    }
    return res;
}

// The 1998 campaign retires a commander at fixed battle counts and hours, or when the front
// reaches either end. The Dynamic campaign ends with its own final battle instead.
int __cdecl Hook_CampaignCheckpoint(void* campSub) {
    if (dynamicFronts()) return 0;
    return reinterpret_cast<int(__cdecl*)(void*)>(kVaCampaignCheckpoint)(campSub);
}

static void KeepFrontInPlay(uint8_t* camp) {
    if (!dynamicFronts() || !camp || !IsReadablePtr(camp, 0x520)) return;
    const int front = std::clamp(*reinterpret_cast<const int32_t*>(camp + 0x460), 0, 3);
    auto& node = *reinterpret_cast<int32_t*>(camp + 0x468 + front * 0x28 + 0x04);
    node = dynamic::nodeInPlay(node, ReadFrontMaxNodes(front));
}

int __cdecl Hook_CampaignPostBattle(void* camp, void* btlData, void* result) {
    if (NetLanSessionActive() && !coop::hosting())
        return reinterpret_cast<CampPostBattleFn>(addr::CampaignPostBattle)(camp,btlData,result);
    if (camp) g_activeCampaign = reinterpret_cast<uint8_t*>(camp);
    g_flankEvent = FlankEventState{};
    bool won = false;
    bool kia = false;
    if (IsReadablePtr(result, 0x24)) {
        won = (*reinterpret_cast<const int32_t*>(result) != 0);
        auto& lost = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(result) + 0x20);
        // The game ends a career when the whole platoon dies. Pressing on after the main
        // objective must never cost the win, so the crews are replaced instead.
        if (won && lost && objectives::banked()) {
            lost = 0;
            objectives::now.platoonLost = true;
            LogPrintf("[OBJECTIVES] Platoon lost after the main objective, the win stands\n");
        }
        kia = lost != 0;
    }
    deploy::beforePostBattle(static_cast<uint8_t*>(camp));
    KeepFrontInPlay(static_cast<uint8_t*>(camp));
    int res = reinterpret_cast<CampPostBattleFn>(addr::CampaignPostBattle)(camp, btlData, result);
    deploy::afterPostBattle(static_cast<uint8_t*>(camp));
    if (camp && IsReadablePtr(camp, 0x24))
        LogPrintf("[CAMPAIGN] Post-battle result %d, platoon status %d\n", res,
                  *reinterpret_cast<const int32_t*>(static_cast<uint8_t*>(camp) + 0x20));
    if (g_flankEvent.pending && camp && IsReadablePtr(camp, 0x520)) {
        const uint8_t* sub = reinterpret_cast<const uint8_t*>(camp) + 0x3F4;
        int w = std::max(0, *reinterpret_cast<const int32_t*>(sub + 0x04));
        int l = std::max(0, *reinterpret_cast<const int32_t*>(sub + 0x08));
        g_flankEvent.battles = w + l;
        g_flankEvent.pending = false;
    }
    crew::finish(static_cast<uint8_t*>(camp),won,kia);
    damage::finish(won,kia);
    campaign_worker::afterPostBattle(static_cast<const uint8_t*>(camp));
    int bonusAdvance = CampaignDirectorOnBattleFinished(won, kia);
    if (bonusAdvance > 0 && won && !kia && res == 0 && camp && IsReadablePtr(camp, 0x520)) {
        uint8_t* c = reinterpret_cast<uint8_t*>(camp);
        int pf = std::clamp(*reinterpret_cast<const int32_t*>(c + 0x460), 0, 3);
        uint8_t* fr = c + 0x468 + pf * 0x28;
        int32_t cur = *reinterpret_cast<int32_t*>(fr + 0x04);
        if (cur > 1) {
            int32_t next = std::max(1, cur - bonusAdvance);
            int32_t applied = cur - next;
            *reinterpret_cast<int32_t*>(fr + 0x04) = next;
            *reinterpret_cast<int32_t*>(fr + 0x10) -= applied;
            LogPrintf("[CAMPAIGN] Breakthrough bonus advance: front %d curNode %d -> %d (-%d)\n",
                      pf, cur, next, applied);
        }
    }
    CampaignSnapshot after{};
    CampaignGetSnapshot(after);
    if (after.valid) {
        if (g_cfg.campaignMode == CAMPAIGN_DYNAMIC) {
            DirectorTheaterSummary th{};
            CampaignDirectorGetTheaterSummary(th);
            if (th.valid) {
                auto summary = dynamic::StrategicTheaterSummary::from(th);
                dynamic::onPostBattle(after, &summary, won, kia, bonusAdvance > 0);
            } else {
                dynamic::onPostBattle(after, nullptr, won, kia, bonusAdvance > 0);
            }
        } else {
            dynamic::onPostBattle(after, nullptr, won, kia, bonusAdvance > 0);
        }
        if (dynamicFronts()) {
            SyncNativeFrontsLocked(static_cast<uint8_t*>(camp));
        }
    }
    return res;
}

int __cdecl Hook_CampaignPreBattle(void* camp) {
    if (camp) g_activeCampaign = reinterpret_cast<uint8_t*>(camp);
    g_menuScreenDepth++;
    int res = reinterpret_cast<CampPreBattleFn>(addr::CampaignPreBattle)(camp);
    g_menuScreenDepth--;
    return res;
}

int __cdecl Hook_CampaignMainLoop(void* camp) {
    g_history = {};
    g_flankEvent = {};
    CampaignDirectorReset();
    if (camp) g_activeCampaign = reinterpret_cast<uint8_t*>(camp);
    int res = reinterpret_cast<CampMainLoopFn>(addr::CampaignMainLoop)(camp);
    if (campaign_worker::active()) LogPrintf("[AUTOPILOT] Campaign loop returned %d\n", res);
    crew::reset();
    deploy::reset();
    dynamic::onCampaignLeave();
    g_activeCampaign = nullptr;
    g_flankEvent = {};
    CampaignDirectorReset();
    return res;
}

static bool IsReadablePtr(const void* p, size_t bytes) {
    if (!p) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    uintptr_t start = reinterpret_cast<uintptr_t>(p);
    uintptr_t end   = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (start + bytes <= end);
}

} // namespace

void CampaignBeginLanHost(void* campaign) {
    g_history = {};
    g_flankEvent = {};
    g_activeCampaign = static_cast<uint8_t*>(campaign);
    SyncDynamicEnter();
    CampaignDirectorOnBriefingEnter();
}

void CampaignEndLanHost() {
    g_activeCampaign = nullptr;
    g_flankEvent = {};
    crew::reset();
    deploy::reset();
    dynamic::onCampaignLeave();
    CampaignDirectorReset();
}

void CampaignInstallHooks() {
    crew::install();
    deploy::install();
    dynamic::install();
    // 1. Fix 1998 AI-front / 10 bug & soften Day 1-2 blitz snowball inside SimulateOtherFronts
    InstallCall(addr::CallAiFrontWinPct, reinterpret_cast<void*>(&Hook_GetWinPctForAiFronts));
    bool okSim    = InstallCallVerified(kVaCallSimOtherFronts, kVaSimulateOtherFronts,
                                        reinterpret_cast<void*>(&Hook_SimulateOtherFronts));
    bool okBranch = InstallCallVerified(kVaCallApplyBranch, kVaApplyFrontBranch,
                                        reinterpret_cast<void*>(&Hook_ApplyFrontBranch));

    if (!InstallCallVerified(kVaCallCheckpoint, kVaCampaignCheckpoint, reinterpret_cast<void*>(&Hook_CampaignCheckpoint)))
        LogPrintf("[CAMPAIGN] Checkpoint hook FAILED, long campaigns end early\n");

    // 2. Track active CampaignState* and Campaign Map / Pre-Battle / Post-Battle lifecycle
    bool okUpd1  = InstallCallVerified(addr::CallShowCampMap1, addr::ShowCampaignMap,
                                       reinterpret_cast<void*>(&Hook_ShowCampaignMap));
    bool okUpd2  = InstallCallVerified(addr::CallShowCampMap2, addr::ShowCampaignMap,
                                       reinterpret_cast<void*>(&Hook_ShowCampaignMap));
    bool okBrief = InstallCallVerified(addr::CallShowBriefing, addr::ShowBriefingScreen,
                                       reinterpret_cast<void*>(&Hook_ShowBriefingScreen));
    bool okSvc   = InstallCallVerified(addr::CallSelectService, addr::SelectServiceDialog,
                                       reinterpret_cast<void*>(&Hook_SelectServiceDialog));
    bool okPost1 = InstallCallVerified(addr::CallCampPostBattle1, addr::CampaignPostBattle,
                                       reinterpret_cast<void*>(&Hook_CampaignPostBattle));
    bool okPost2 = InstallCallVerified(addr::CallCampPostBattle2, addr::CampaignPostBattle,
                                       reinterpret_cast<void*>(&Hook_CampaignPostBattle));
    InstallCall(addr::CallCampPreBattle1,  reinterpret_cast<void*>(&Hook_CampaignPreBattle));
    InstallCall(addr::CallCampPreBattle2,  reinterpret_cast<void*>(&Hook_CampaignPreBattle));
    InstallCall(addr::CallCampPreBattle3,  reinterpret_cast<void*>(&Hook_CampaignPreBattle));
    InstallCall(addr::CallCampMainLoop1,   reinterpret_cast<void*>(&Hook_CampaignMainLoop));
    InstallCall(addr::CallCampMainLoop2,   reinterpret_cast<void*>(&Hook_CampaignMainLoop));
    InstallCall(addr::CallCampMainLoop3,   reinterpret_cast<void*>(&Hook_CampaignMainLoop));

    LogPrintf("[CAMPAIGN] Installed AI-front /10+blitz fix & live Campaign Intel hooks (fix=%d, sim=%s, branch=%s, hud=%d, briefing=%s, svc=%s, upd=%s/%s, post=%s/%s)\n",
              g_cfg.fixCampaignFrontBug ? 1 : 0, okSim ? "OK" : "SKIP", okBranch ? "OK" : "SKIP",
              g_cfg.campaignIntelHud ? 1 : 0,
              okBrief ? "OK" : "SKIP", okSvc ? "OK" : "SKIP",
              okUpd1 ? "OK" : "SKIP", okUpd2 ? "OK" : "SKIP",
              okPost1 ? "OK" : "SKIP", okPost2 ? "OK" : "SKIP");
}

void CampaignGetSnapshot(CampaignSnapshot& out) {
    out = CampaignSnapshot{};
    if (!g_activeCampaign || !IsReadablePtr(g_activeCampaign, 0x520)) return;

    const uint8_t* camp = g_activeCampaign;
    const uint8_t* sub  = camp + 0x3F4;

    out.valid            = true;
    out.onMapScreen      = (g_mapScreenDepth > 0);
    out.inBriefingScreen = (g_briefingDepth > 0);
    out.inCampaignUi     = (g_mapScreenDepth > 0 || g_menuScreenDepth > 0 || g_briefingDepth > 0);

    out.theaterId    = *reinterpret_cast<const int32_t*>(sub + 0x00);
    out.wins         = std::max(0, *reinterpret_cast<const int32_t*>(sub + 0x04));
    out.losses       = std::max(0, *reinterpret_cast<const int32_t*>(sub + 0x08));
    if (out.wins>10000 || out.losses>10000) { out.valid=false; return; }
    out.totalBattles = out.wins + out.losses;
    out.winPct       = (out.totalBattles > 0) ? ((out.wins * 100) / out.totalBattles) : 0;
    out.difficulty   = std::clamp(*reinterpret_cast<const int32_t*>(sub + 0x0C), 0, 2);
    out.elapsedHours = std::max(0, *reinterpret_cast<const int32_t*>(sub + 0x60));
    out.elapsedDays  = std::max(0, *reinterpret_cast<const int32_t*>(sub + 0x68));
    out.playerFront  = std::clamp(*reinterpret_cast<const int32_t*>(camp + 0x460), 0, 3);
    int rawSvc = *reinterpret_cast<const int32_t*>(camp + 0x24);
    out.serviceBranch = (rawSvc >= 1 && rawSvc <= 3) ? rawSvc : 2;

    // Compact profile identity, without writing any names to the repair file.
    uint32_t key=2166136261u;
    for (int i=0;i<32 && camp[i];++i) key=(key^camp[i])*16777619u;
    for (int field : {out.theaterId,out.difficulty,out.serviceBranch})
        key=(key^uint32_t(field))*16777619u;
    out.repairKey=key;

    // Determine next unfired campaign checkpoint (matches 0x429DE0 & 0x429EC0 tables at 0x4866A8..0x486707)
    static const int kCpBattles[4] = { 10, 14, 21, 30 };
    static const int kCpHours[4]   = { 100, 175, 240, 480 };
    static const int kWinThresh[3][4] = {
        { 80, 80, 70, 70 }, // difficulty 0 (Hard)
        { 70, 70, 60, 60 }, // difficulty 1 (Medium)
        { 60, 60, 50, 50 }, // difficulty 2 (Easy)
    };
    static const int kLoseThresh[4] = { 30, 40, 40, 40 };

    int cp = 3;
    for (int i = 0; i < 3; ++i) {
        int fired = *reinterpret_cast<const int32_t*>(sub + 0x1C + i * 4);
        if (fired == 0) { cp = i; break; }
    }
    out.nextCpIdx     = cp;
    out.nextCpBattles = kCpBattles[cp];
    out.nextCpHours   = kCpHours[cp];
    out.winThreshold  = kWinThresh[out.difficulty][cp];
    out.loseThreshold = kLoseThresh[cp];

    // Read all 4 front-line tracks (camp + 0x468 + i*0x28) and node counts from g_FrontDataPtrs (0x873830)
    const uint32_t* frontPtrs = reinterpret_cast<const uint32_t*>(addr::g_FrontDataPtrs);
    for (int i = 0; i < 4; ++i) {
        const uint8_t* fr = camp + 0x468 + i * 0x28;
        out.fronts[i].active    = (*reinterpret_cast<const int32_t*>(fr + 0x00) != 0);
        out.fronts[i].curNode   = *reinterpret_cast<const int32_t*>(fr + 0x04);
        out.fronts[i].lastDelta = *reinterpret_cast<const int32_t*>(fr + 0x10);

        int maxNodes = 0;
        const int32_t* dat = reinterpret_cast<const int32_t*>(static_cast<uintptr_t>(frontPtrs[i]));
        if (IsReadablePtr(dat, 4)) {
            int n = *dat;
            if (n > 1 && n <= 200) maxNodes = n;
        }
        out.fronts[i].maxNodes = maxNodes;
        if (maxNodes > 1) {
            int clamped = std::clamp(out.fronts[i].curNode, 0, maxNodes - 1);
            // Node 0 = Enemy HQ (100% friendly advance), Node N-1 = Friendly HQ (0%)
            out.fronts[i].progressPct = ((maxNodes - 1 - clamped) * 100) / (maxNodes - 1);
        } else {
            out.fronts[i].progressPct = 50;
        }
    }
    if (g_flankEvent.active && g_flankEvent.battles == out.totalBattles) {
        out.flankEventActive     = true;
        out.flankEventIsPullback = g_flankEvent.isPullback;
        out.flankEventFront      = g_flankEvent.front;
        std::snprintf(out.flankEventText, sizeof(out.flankEventText), "%s", g_flankEvent.text);
    }
    if (g_history.observe(out)) {
        const std::string save=damage::gameFile(reportName), temp=save+".tmp";
        if (FILE* f=std::fopen(temp.c_str(),"wb")) {
            bool written=std::fwrite(&g_history,sizeof g_history,1,f)==1;
            if (std::fclose(f) || !written || !MoveFileExA(temp.c_str(),save.c_str(),MOVEFILE_REPLACE_EXISTING))
                DeleteFileA(temp.c_str());
        }
    }
    if (g_history.count>1) {
        auto& prev=g_history.rows[g_history.count-2];
        out.previousBattles=prev.battles();
        out.previousWins=prev.wins;
    }
}

const uint8_t* CampaignRoster() {
    return IsReadablePtr(g_activeCampaign,0x3f4) ? g_activeCampaign : nullptr;
}

bool CampaignIsActive() {
    return g_activeCampaign != nullptr;
}

bool CampaignSetPlayerFront(int front) {
    if (front < 0 || front > 3 || !g_activeCampaign || !IsReadablePtr(g_activeCampaign, 0x520))
        return false;
    uint8_t* fr = g_activeCampaign + 0x468 + front * 0x28;
    if (*reinterpret_cast<const int32_t*>(fr + 0x00) == 0) {
        LogPrintf("[CAMPAIGN] Cannot relocate to inactive native front %s\n", kFrontNames[front]);
        return false;
    }
    int32_t* pf = reinterpret_cast<int32_t*>(g_activeCampaign + 0x460);
    int32_t prev = std::clamp(*pf, 0, 3);
    if (prev != front) {
        *pf = front;
        LogPrintf("[CAMPAIGN] Relocated player front: %s -> %s\n", kFrontNames[prev], kFrontNames[front]);
    }
    return true;
}

void CampaignSyncNativeFronts() {
    if (g_activeCampaign) SyncNativeFrontsLocked(g_activeCampaign);
}

bool CampaignInSelectServiceDialog() {
    return g_selectServiceDepth > 0;
}

} // namespace m1

#pragma once

#include "campaign_air.h"
#include "campaign_manifest.h"
#include "strongpoint.h"
#include "objectives.h"
#include <cstdint>
#include <string>

namespace m1 {

enum OpDifficulty : int {
    OP_DIFF_EASY   = 0,
    OP_DIFF_MEDIUM = 1,
    OP_DIFF_HARD   = 2,
};

enum AirSupportPolicy : int {
    AIR_POLICY_STOCK     = 0, // Easy/Medium: retain NATO flights when weather permits
    AIR_POLICY_DENIED    = 1, // Hard + IADS Active: strip all friendly air support
    AIR_POLICY_HELI_ONLY = 2, // Hard + IADS Degraded: attack helos allowed, fixed-wing CAS locked
    AIR_POLICY_FULL      = 3, // Hard + IADS Suppressed: full fixed-wing A-10 CAS + attack helos
};

// The battle that ends the war gets everything NATO can send. Active SAMs still keep jets away.
inline int finalBattleAir(int policy, bool storm) {
    return policy == AIR_POLICY_DENIED && !storm ? AIR_POLICY_HELI_ONLY : policy;
}
inline const char* finalBattleSupport(int policy, bool storm) {
    return storm || policy == AIR_POLICY_DENIED ? "Artillery. Storm grounds all aircraft"
         : policy == AIR_POLICY_HELI_ONLY       ? "Attack helicopters and artillery. Jets can't fly"
                                                : "Jets, attack helicopters and artillery";
}

struct DirectorOpOffer {
    int  opKind = 0;      // 0=Maneuver, 1=SEAD, 2=DeepStrike, 3=Airfield, 4=Strongpoint, 5=Coalition, 6=FortDefense, 7=FuelRaid, 8=ReconAmbush, 9=DelayScreen
    int  difficulty = OP_DIFF_MEDIUM;
    int  airPolicy = AIR_POLICY_STOCK;
    bool bonusFrontAdvance = false;

    char posture[24] = {};
    char title[64] = {};
    char landmark[64] = {};
    char hvts[96] = {};
    char allies[64] = {};
    char supportNote[96] = {};
    char rewardNote[96] = {};
    char summary[192] = {};

    int  shiftX = 0;
    int  shiftZ = 0;
    int  objGridX = 0;
    int  objGridZ = 0;
    int  landmarkGx = 0;
    int  landmarkGz = 0;
    int  landmarkType = 0;
    bool needsLiveSite = false;
    int  liveSiteType = 0;
    bool useGermanCoalition = false;
};

struct DirectorTheaterSummary {
    bool valid = false;
    int  iadsStatus = 0;         // 0=Active, 1=Degraded(Heli-Only), 2=Suppressed(Full Air)
    int  iadsTurns = 0;
    int  artyDisruptedTurns = 0;
    int  fuelDegradedTurns = 0;
    int  airbaseControlTurns = 0;
    int  reconIntelTurns = 0;
    int  lastDefenseBattle = 0;
    char lastAfterAction[160] = {};
};

struct RequisitionUnit {
    int pid = 0;
    int cost = 2;
    const char* label = "";
    const char* role = "";
};

struct DirectorBoardState {
    bool ready = false;
    bool isDefense = false;
    char postureReason[48] = {};
    int  serviceBranch = 2; // 1=USMC, 2=US Army, 3=Army/Future
    char world[32] = {};
    int  offerCount = 0;
    int  selectedIdx = 0;
    DirectorOpOffer offers[4]{};
    DirectorTheaterSummary theater{};
    AirSituation air{};
    int  support = 0;       // dynamic::spending::Support bought for this battle
    bool stockHelos = false, stockJets = false, stockRockets = false, stockMortars = false; // NATO support in the original mission

    // The free fire support where the rest is for sale.
    const char* basicSupport(const DirectorOpOffer& o) const {
        const bool jets = o.difficulty >= OP_DIFF_HARD && o.airPolicy == AIR_POLICY_FULL;
        return stockMortars ? jets ? "Jets, mortars and howitzers" : "Mortars and howitzers" : jets ? "Jets and howitzers" : "Howitzers";
    }

    // Aircraft that air cover would add to the battle: 0 none, 1 helicopters, 2 jets.
    // On Hard, active SAMs keep the helicopters away, so cover only stops the enemy there.
    int coverAdds(const DirectorOpOffer& o, bool sold) const {
        if (air.weather == FlightWeather::Storm || (o.difficulty >= OP_DIFF_HARD && (!sold || o.airPolicy == AIR_POLICY_DENIED))) return 0;
        if (sold) return 1;
        if (!stockHelos) return 1;
        return !stockJets && air.weather == FlightWeather::Normal ? 2 : 0;
    }

    // Weighted Task Force Requisition (replaces stock M1TP2's random Blue platoon rolls)
    bool useStockAllies = false;
    int  reqPresetIdx = 0;  // 0=Balanced, 1=Armor, 2=AA/AT, 3=Random (stock roll outside Dynamic), -1=Custom
    int  reqBudget = 5;     // 3=Easy, 5=Medium, 7=Hard, 8=Coalition Hard
    int  reqSpent = 0;
    int  reqCount = 0;
    int  reqPids[3] = {};
    int  reqMax = 3;        // platoons, 2 on a hold from Medium up
};

struct DirectorOpInfo {
    bool active = false;
    int  opKind = 0;
    int  difficulty = OP_DIFF_MEDIUM;
    int  airPolicy = AIR_POLICY_STOCK;
    char posture[24] = {};
    char title[64] = {};
    char landmark[64] = {};
    char hvts[96] = {};
    char allies[64] = {};
    char supportNote[96] = {};
    char rewardNote[96] = {};
    char summary[192] = {};
    char world[32] = {};
    int  objGridX = 0;
    int  objGridZ = 0;
};

struct DirectorHvtStatus {
    bool active = false;
    char label[48] = {};
    int  total = 0;
    int  alive = 0;
    int  destroyed = 0;
    bool thresholdMet = false;
    bool justMetThreshold = false;
    char bannerText[128] = {};
};

// Install native hooks into AddTown (0x40C5EB -> 0x445BE0) and PostObjectsLoad (0x40C612 -> 0x445EE0)
// to render custom military/industrial landmark types TOWN 6..10 natively in 3D.
void CampaignDirectorInstallHooks();

// Called by Hook_CrtFopen whenever M1TP2 opens game\battle.txt for writing.
void CampaignDirectorOnBattleWrite();

// Called by Hook_ShowBriefingScreen right after stock game\battle.txt is written,
// before the Pre-Battle Briefing screen renders. Prepares the 3-4 selectable Mission Offers.
void CampaignDirectorOnBriefingEnter();

// Called by Hook_CrtFopen when M1TP2 opens game\battle.txt for reading.
// Returns a redirected path (e.g. "<gameRoot>\Game\m1tp2_director_battle.txt") if an enhanced
// campaign mission was generated for this battle, or empty string to read stock game\battle.txt.
std::string CampaignDirectorMaybeRedirectRead(const std::string& origPath, const std::string& gameRoot);

// Called by Hook_CampaignPostBattle right after M1TP2 updates wins/losses & front lines.
// Updates persistent TheaterState and returns any bonus front-line advance nodes (0 or 1).
int CampaignDirectorOnBattleFinished(bool won, bool playerKia);

// Called during 3D battles (from OverlayRender) to track live HVT unit destruction.
void CampaignDirectorTick3D();
int CampaignDirectorCaptureAirLosses();
dynamic::BattleManifest CampaignDirectorBattleManifest(int playerTanks);

struct BattleLayoutPreview {
    bool valid = false;
    bool defending = false;
    bool spoiling = false;
    int  effectiveOpKind = 0;
    int  shiftX = 0, shiftZ = 0;
    int  bfGridX = 0, bfGridZ = 0;   // exact 10 km battle-box center (1 grid = 100 m)
    int  objGridX = 0, objGridZ = 0; // exact objective center (1 km radius circle)
    int  blueGridX = 0, blueGridZ = 0;
    int  blueHdgDeg = 0;
    int  redGridX = 0, redGridZ = 0;
    int  attackHdgDeg = 0;
    int  siteType = 0;               // 0=none, 6=SAM, 7=depot, 8=fuel, 9=oasis, 10=berms
    char sectorName[32] = {};
    char enemyFormation[32] = {};
    int  estEnemyVehicles = 0;
    int  intelConfidencePct = 0;
    char world[32] = {};
    int  landmarkTier = 0;           // 0=none, 1=Landmark, 2=Key Hub, 3=Major City
    float landmarkDistKm = 0.0f;
    char landmarkName[48] = {};
    char landmarkBonus[112] = {};
    strongpoint::Plan line{};        // prepared enemy positions on the approach
    objectives::Plan goals{};        // numbered objectives
    int intel() const { return intelConfidencePct > 0 ? intelConfidencePct : 75; }
};

// Query / select on the interactive Pre-Battle Ops Tasking Board.
void CampaignDirectorGetBoard(DirectorBoardState& out);
void CampaignDirectorSelectOffer(int idx);
// Returns the exact locked battle-box, spawn, and objective that GenerateEnhancedBattleLocked() writes.
bool CampaignDirectorGetBattlePreview(BattleLayoutPreview& out);
// Rebuild the synthesized battle.txt immediately after committing a Dynamic operation.
bool CampaignDirectorRebuildForSelectedMission();
// A new war under the same commander: SAMs, air wing, cleared sites and timers start over.
void CampaignDirectorRestartTheater();
int  CampaignDirectorGetRequisitionCatalog(int serviceBranch, const char* world, bool isCoalition,
                                           RequisitionUnit* out, int maxOut);
void CampaignDirectorApplyRequisitionPreset(int presetIdx);
void CampaignDirectorAdjustRequisitionUnit(int pid, int delta);
// Buy or drop support for the next battle (dynamic::spending::Support bits).
void CampaignDirectorSetSupport(int support);
// The current battle is in Iraq, Egypt, Libya or the NTC.
bool CampaignDirectorDesertWorld();
// Enemy fuel burned by a raid in the battle just finished, in the units of dynamic::fuel. Reads once.
int  CampaignDirectorFuelBurned();
void CampaignDirectorGetTheaterSummary(DirectorTheaterSummary& out);

// Query the currently active director operation & live 3D HVT progress.
void CampaignDirectorGetOp(DirectorOpInfo& out);
void CampaignDirectorGetHvtStatus(DirectorHvtStatus& out, bool consumeJustMet = false);

// Builds custom PLATOON OPS ORDERS briefing text matching the selected operation & Theater State.
const char* CampaignDirectorBuildOpsOrdersText(const char* stockText);

// Reset volatile state when entering/leaving a campaign (persistent TheaterState stays on disk).
void CampaignDirectorReset();

} // namespace m1

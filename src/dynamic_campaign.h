#pragma once
// Runtime glue for the Dynamic Campaign strategic layer:
// save/clock (Phase 1), persistent formations (Phase 2), Poland sector map (Phase 3),
// dynamic mission board (Phase 4), rest & refit (Phase 5), enemy strategic AI & events (Phase 6).
#include "dynamic_campaign_state.h"
#include "campaign_spending.h"

namespace m1::dynamic {

// Snapshot of the mission committed to the current/next battle so relocation,
// force generation, and post-battle resolution all target the same sector & units.
struct ActiveMission {
    bool    valid         = false;
    uint8_t missionIdx    = 0;
    uint8_t sectorIdx     = kNoSector;
    uint8_t sectorKind    = 0;
    uint8_t front         = 0;
    uint8_t redFormation  = kNoFormation;
    uint8_t blueFormation = kNoFormation;
    uint8_t opKind        = 0;
    int16_t rewardCp      = 2;
    int16_t gx            = 0;
    int16_t gz            = 0;
    int16_t axisX         = 0; // from the sector towards the attacker's side
    int16_t axisZ         = 0;
    uint8_t fortified     = 0;
    uint8_t owner         = 2; // SectorOwner
    uint8_t control       = 50;
    uint8_t damage        = 0;
    uint8_t intel         = 0;
    bool    finale        = false; // winning it ends the war
    char    title[36]{};
    char    sectorName[16]{};
    char    redName[24]{};
    char    blueName[24]{};
};

// In-memory after-action summary for the Dynamic Campaign Update screen
// (replaces the stock 1998 M1TP2 update splash in Dynamic mode).
struct LastBattleReport {
    bool    hasBattle   = false;
    bool    won         = false;
    bool    kia         = false;
    uint8_t front       = 0;
    uint8_t sectorIdx   = kNoSector;
    uint8_t opKind      = 0;
    int16_t ctrlBefore  = 0;
    int16_t ctrlAfter   = 0;
    uint8_t ownerBefore = 0;
    uint8_t ownerAfter  = 0;
    bool    flipped     = false;
    int16_t rewardCp    = 0;
    int16_t salvage     = 0;
    int16_t spentCp = 0, spentSalvage = 0;
    int16_t blueBattleLosses = 0;
    int16_t blueLosses  = 0;
    int16_t redLosses   = 0; // deducted from the assigned formation
    int16_t redAirLosses = 0;
    int16_t redBattleLosses = 0; // all tactical losses, including additional units
    int16_t blueAlive   = 0;
    int16_t blueMax     = 0;
    int16_t redAlive    = 0;
    int16_t redMax      = 0;
    int16_t ticksFired  = 0;
    uint8_t strongpoints = 0; // enemy positions broken in this battle
    uint8_t fortBefore = 0, fortAfter = 0;
    bool    hasPrevControl = false;
    uint8_t prevControl[kMaxSectors]{};
    uint8_t prevFront[kMaxFormations]{}; // where every unit stood before the battle
    uint8_t prevSector[4]{};             // and the sector each front was fighting over
    char    title[36]{};
    char    sectorName[16]{};
    char    blueName[24]{};
    char    redName[24]{};
    char    eventText[96]{};
    // Numbered objectives of the battle, zero when it had only one.
    uint8_t goalCount = 0, goalMain = 0;
    bool    goalDone[3]{};
    uint8_t goalKind[3]{}, goalType[3]{}; // objectives::Kind and objectives::Site
    char    goalName[3][40]{};
    int16_t goalCp = 0;
    bool    goalHold = false;     // a hold: the other goal is the enemy garrison ahead of the line
    uint8_t guards = 0, guardsHit = 0, guardGround = 0; // its vehicles, those destroyed, and what that adds to a win
    uint8_t goalShare[3]{};       // percentage of the ground each one was worth
    bool    platoonLost = false;  // the win stands, but nobody was left to hold the sector
    bool    finale = false;
    int16_t fuelBurned = 0;       // percent of the enemy's stock
};

// A unit the player can see change place on the map. Sector indices, or kNoSector for the reserve.
struct UnitMove { int unit = -1; uint8_t from = kNoSector, to = kNoSector; };
inline int unitMoves(const LastBattleReport& rep, const DynamicCampaignSlot& s, UnitMove out[kMaxFormations]) {
    int n = 0;
    if (!rep.hasPrevControl) return 0;
    for (int i = 0; i < kMaxFormations; ++i) {
        const auto& f = s.formations[i];
        if (!f.valid || !f.totalAlive()) continue;
        const int was = rep.prevFront[i], now = f.front;
        const int to = now < 4 ? activeSectorForFront(s.sectors, now) : kNoSector;
        const int from = was < 4 ? rep.prevSector[was] : kNoSector;
        if (from == to || to < 0) continue;
        // Only one unit a side is drawn on each front.
        if (was < 4 && now < 4 && pickMissionFormation(s.formations, static_cast<Side>(f.side), now) != i) continue;
        out[n++] = {i, uint8_t(from), uint8_t(to)};
    }
    return n;
}

void install();
void onCampaignEnter(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts = nullptr);
int  onPostBattle(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts, bool won, bool kia,
                  bool bonusAdvance = false);
void onCampaignLeave();
void captureBattleLosses();
void recordRemoteTankLoss();
bool hasBattleResult();
bool current(DynamicCampaignSlot& out);
bool lastReport(LastBattleReport& out);
bool hasUnshownReport();
void markReportShown();
// After the war. Free play carries on with this map, a new campaign starts the map over.
void continueWar();
void restartWar();
// Pay for the ammunition truck during a battle. Settled with the rest of the order.
enum class Purchase { Ok, TooExpensive, Unavailable };
Purchase buyResupply();
// Player Rest & Refit action (+12h / +24h): repairs tanks, ticks formations/AI, expires overdue missions.
int  restAndRefit(int hours);
// One order per interactive briefing. Settle inside the post-battle lock before rewards.
void clearMissionSpending();
void uncommit(); // the player is back at the mission board, where time can pass again
bool stageMissionSpending(const DynamicCampaignSlot& slot, int extraPoints, bool rush, int support = 0);
// Pay for recon of a mission on the board. Its intel is exact from then on, and a UAV joins the battle.
bool buyRecon(int idx);
void applyMissionRepairs(damage::Repairs& repairs);
void settleMissionSpending(DynamicCampaignSlot& slot, const ActiveMission& committed);
// Select a mission offer on the dynamic mission board (0..kMaxMissions-1).
void selectMission(int idx);
// Commit the currently selected mission for the upcoming tactical battle.
bool commitSelectedMission(ActiveMission* out = nullptr);
// Return the committed mission (or currently selected mission if not yet committed).
bool activeMission(ActiveMission& out);
// Return each corridor's NATO control percentage (0..100) for syncing native front nodes.
bool corridorProgress(int outPct[4]);
// Plan enemy combat platoons drawn from the engaged RED formation on `front` (or `explicitRedIdx`).
// Returns platoon count (0 if unavailable).
int  planEnemyPlatoons(int front, int maxPlatoons, int* outPids, int* outCounts,
                       char* outFormationName = nullptr, size_t nameCap = 0,
                       int explicitRedIdx = -1);
// Full ImGui panel for F12 -> Campaign.
void draw();
// Compact read-only strategic summary & mini-map for the campaign map sidebar.
void drawSidebarSummary();

} // namespace m1::dynamic

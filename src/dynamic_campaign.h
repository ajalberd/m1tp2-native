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
    bool    hasPrevControl = false;
    uint8_t prevControl[kMaxSectors]{};
    char    title[36]{};
    char    sectorName[16]{};
    char    blueName[24]{};
    char    redName[24]{};
    char    eventText[96]{};
};

void install();
void onCampaignEnter(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts = nullptr);
int  onPostBattle(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts, bool won, bool kia,
                  bool bonusAdvance = false);
void onCampaignLeave();
void captureBattleLosses();
bool current(DynamicCampaignSlot& out);
bool lastReport(LastBattleReport& out);
bool hasUnshownReport();
void markReportShown();
// Player Rest & Refit action (+12h / +24h): repairs tanks, ticks formations/AI, expires overdue missions.
int  restAndRefit(int hours);
// One order per interactive briefing. Settle inside the post-battle lock before rewards.
void clearMissionSpending();
bool stageMissionSpending(const DynamicCampaignSlot& slot, int extraPoints, bool rush);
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
// Full ImGui panel for F12 -> Crew.
void draw();
// Compact read-only strategic summary & mini-map for the campaign map sidebar.
void drawSidebarSummary();

} // namespace m1::dynamic

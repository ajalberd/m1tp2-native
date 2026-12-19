#pragma once
// Runtime glue for the Dynamic Campaign strategic layer:
// save/clock (Phase 1), persistent formations (Phase 2), Poland sector map (Phase 3),
// dynamic mission board (Phase 4), rest & refit (Phase 5), enemy strategic AI & events (Phase 6).
#include "dynamic_campaign_state.h"

namespace m1::dynamic {

void install();
void onCampaignEnter(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts = nullptr);
int  onPostBattle(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts, bool won, bool kia);
void onCampaignLeave();
void captureBattleLosses();
bool current(DynamicCampaignSlot& out);
// Player Rest & Refit action (+12h / +24h): repairs tanks, ticks formations/AI, expires overdue missions.
int  restAndRefit(int hours);
// Select a mission offer on the dynamic mission board (0..kMaxMissions-1).
void selectMission(int idx);
// Plan enemy combat platoons drawn from the engaged RED formation on `front`.
// Returns platoon count (0 if unavailable).
int  planEnemyPlatoons(int front, int maxPlatoons, int* outPids, int* outCounts,
                       char* outFormationName = nullptr, size_t nameCap = 0);
// Full ImGui panel for F12 -> Crew.
void draw();
// Compact read-only strategic summary & mini-map for the campaign map sidebar.
void drawSidebarSummary();
// Renders the Dynamic Campaign Command Screen (map, readiness, Rest & Refit, mission board)
// inside the pre-battle selection modal. Returns true if rendered.
bool drawCommandModal(int offerCount, int& outSelectedOffer, bool& outLaunch);

} // namespace m1::dynamic

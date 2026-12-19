#pragma once
// Runtime glue for the Dynamic Campaign strategic save and 6-hour clock.
// See docs/DYNAMIC_CAMPAIGN.md section 5.1.
#include "dynamic_campaign_state.h"

namespace m1::dynamic {

void install();
// Sync (and create/save if needed) when entering a campaign.
void onCampaignEnter(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts = nullptr);
// Sync after a campaign battle resolves, run any crossed 6-hour strategic ticks, and save.
// Returns the number of strategic ticks processed.
int  onPostBattle(const CampaignSnapshot& snap, const StrategicTheaterSummary* ts, bool won, bool kia);
// Clear transient runtime state when exiting the campaign loop (disk save persists).
void onCampaignLeave();
// Snapshot destroyed vehicles by unit type from g_ObjectSlots at debrief (before world teardown).
void captureBattleLosses();
// Copy the active campaign's strategic slot, lazily loading/syncing if needed.
bool current(DynamicCampaignSlot& out);
// Compact ImGui status line for the active campaign.
void draw();

} // namespace m1::dynamic

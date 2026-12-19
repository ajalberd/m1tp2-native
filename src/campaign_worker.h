#pragma once
#include <cstdint>
// Test-only campaign autopilot. Active only in a scratch game copy that
// contains ".campaign-worker" and sets M1TP2_CAMPAIGN_SCRIPT (see
// tools/run_campaign.py). Never touches a normal installation.
namespace m1::campaign_worker {
void install();
bool active();
void frame();
void afterPostBattle(const uint8_t* campaign);
} // namespace m1::campaign_worker

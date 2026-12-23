#pragma once
#include <cstdint>
// Test-only campaign autopilot. Active only in a scratch game copy that
// contains ".campaign-worker" and sets M1TP2_CAMPAIGN_SCRIPT (see
// tools/run_campaign.py). Never touches a normal installation.
namespace m1::campaign_worker {
bool wanted(); // before install()
void install();
bool active();
int attack(int from); // LAN field and support checks: next mission on the list, -1 for the usual choice
int support(); // what the LAN support check buys
bool orders(); // LAN check of loads, extra points, rush repairs, reserves and the ammo truck
void frame();
void afterPractice();
void afterPostBattle(const uint8_t* campaign);
} // namespace m1::campaign_worker

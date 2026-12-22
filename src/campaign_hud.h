#pragma once
#include <cstdint>

namespace m1 {

struct CampaignFrontInfo {
    bool active    = false;
    int  curNode   = 0;
    int  maxNodes  = 0;
    int  lastDelta = 0; // <0 advancing toward enemy, 0 holding, >0 retreating
    int  progressPct = 50; // 0% = Friendly HQ, 100% = Enemy HQ
};

struct CampaignSnapshot {
    bool valid         = false;
    bool onMapScreen   = false;
    bool inBriefingScreen = false;
    bool inCampaignUi  = false;
    uint32_t repairKey = 0;
    int  theaterId     = 0;
    int  wins          = 0;
    int  losses        = 0;
    int  totalBattles  = 0;
    int  winPct        = 0;
    int  difficulty    = 1; // 0=Hard, 1=Medium, 2=Easy
    int  elapsedHours  = 0;
    int  elapsedDays   = 0;
    int  nextCpIdx     = 0; // 0..3
    int  nextCpBattles = 10;
    int  nextCpHours   = 100;
    int  winThreshold  = 70;
    int  loseThreshold = 30;
    int  previousBattles = -1;
    int  previousWins = 0;
    int  playerFront   = 0;
    int  serviceBranch = 2; // 1=USMC, 2=US Army Armor, 3=US Army Cavalry
    CampaignFrontInfo fronts[4];
    bool flankEventActive     = false;
    bool flankEventIsPullback = false;
    int  flankEventFront      = -1;
    char flankEventText[128]  = {};
};

void CampaignInstallHooks();
void CampaignBeginLanHost(void* campaign);
void CampaignEndLanHost();
void CampaignGetSnapshot(CampaignSnapshot& out);
bool CampaignIsActive();
// Relocates the player's native front assignment (camp+0x460) if front 0..3 is active.
bool CampaignSetPlayerFront(int front);
// Mirrors strategic sector progress onto the native front nodes (camp+0x468+i*0x28).
void CampaignSyncNativeFronts();
const uint8_t* CampaignRoster();
bool CampaignInSelectServiceDialog();

} // namespace m1

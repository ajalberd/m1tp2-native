#pragma once

#include <string>

namespace m1 {

struct DirectorOpInfo {
    bool active = false;
    int  opKind = 0; // 0=Maneuver, 1=SEAD SAM, 2=SRBM/MLRS Raid, 3=Airfield Assault, 4=Town Strongpoint, 5=Coalition Armor, 6=Fortified Defense
    char posture[24] = {};   // e.g. "SEAD STRIKE", "DEEP STRIKE", "ASSAULT", "DEFENSE", "COALITION"
    char title[64] = {};
    char landmark[64] = {};  // e.g. "Fortified SA-3 SAM Site", "Forward Airbase"
    char hvts[96] = {};      // High-value targets summary
    char allies[64] = {};    // Attached coalition / off-map support
    char summary[192] = {};
    char world[32] = {};
    int  objGridX = 0;
    int  objGridZ = 0;
};

// Install native hooks into AddTown (0x40C5EB -> 0x445BE0) and PostObjectsLoad (0x40C612 -> 0x445EE0)
// to render custom military/industrial landmark types TOWN 6..10 natively in 3D.
void CampaignDirectorInstallHooks();

// Called by Hook_CrtFopen whenever M1TP2 opens game\battle.txt for writing.
void CampaignDirectorOnBattleWrite();

// Called by Hook_CrtFopen when M1TP2 opens game\battle.txt for reading.
// Returns a redirected path (e.g. "<gameRoot>\Game\m1tp2_director_battle.txt") if an enhanced
// campaign mission was generated for this battle, or empty string to read stock game\battle.txt.
std::string CampaignDirectorMaybeRedirectRead(const std::string& origPath, const std::string& gameRoot);

// Query the currently active director operation (for Campaign Intel HUD / F12 overlay).
void CampaignDirectorGetOp(DirectorOpInfo& out);

// Reset state when leaving a campaign.
void CampaignDirectorReset();

} // namespace m1

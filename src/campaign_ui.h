#pragma once
#include "campaign_director.h"
#include "campaign_styles.h"
#include "dynamic_campaign.h"
#include "dynamic_campaign_state.h"
#include "loadout.h"

namespace m1::campaign_ui {
// Call before the first ImGui frame, and before destroying the GL context.
void init();
void shutdown();
void reset();
int selectedMission(const dynamic::DynamicCampaignSlot& slot);

// Human-readable posture matching DynamicMission::opKind.
inline const char* missionPostureLabel(uint8_t opKind) {
    switch (opKind) {
        case 2:  return "DEFENSE";
        case 1:  return "RAID";
        case 3:  return "SEIZE";
        default: return "ASSAULT";
    }
}

// Match a Dynamic mission to a compatible Director tactical template instead of
// blindly indexing by slot number (which paired Hold missions with Convoy Ambush).
inline int matchDirectorOffer(const DirectorBoardState& board, const dynamic::DynamicMission& m) {
    if (board.offerCount <= 0) return -1;
    auto findKind = [&](std::initializer_list<int> kinds) -> int {
        for (int k : kinds)
            for (int i = 0; i < board.offerCount; ++i)
                if (board.offers[i].opKind == k) return i;
        return -1;
    };
    int idx = -1;
    if (m.opKind == 2)      idx = findKind({6, 9});          // Hold -> Defense / Delay (never Deep Strike opKind 2!)
    else if (m.opKind == 1) {
        // Once SAMs are down, use the other raid available on this board.
        const bool suppressed = board.theater.iadsStatus == 2 && board.theater.iadsTurns > 0;
        idx = suppressed ? findKind({7, 2, 1, 8}) : findKind({1, 2, 7, 8});
    }
    else if (m.opKind == 3) idx = findKind({3, 4, 5, 2});    // Seize -> Airfield / Strongpoint / Coalition
    else                    idx = findKind({4, 3, 5, 8, 1}); // Push -> Assault / Strongpoint / Recon
    return idx >= 0 ? idx : (board.selectedIdx >= 0 && board.selectedIdx < board.offerCount ? board.selectedIdx : 0);
}

struct CoopSeatView {
    uint8_t occupied = 0;    // 0=open, 1=host, 2=guest
    uint8_t status = 0;      // 0=OK, 1=DAMAGED, 2=REPAIR, 3=DOWN, 4=RESERVE
    uint8_t crewAlive = 4;
    uint8_t repairHours = 0;
    int     pingMs = -1;
    char    occupant[16]{};
};

struct Input {
    const DirectorBoardState& board;
    const dynamic::DynamicCampaignSlot* strategic; // required
    const char* worldDir;
    const RequisitionUnit* catalog;
    int units;
    unsigned crews;
    int hull[4]{0, 1, 2, 3};
    int repairHours[4]{};
    int waitHours[4]{}; // the crew has no tank until its replacement arrives
    bool damaged = false, rushRepairs = false;
    const BattleLayoutPreview* preview = nullptr; // exact locked battle-box preview for the Task force page
    const dynamic::LastBattleReport* lastReport = nullptr; // optional round-over-round delta for map shading
    loadout::Load load;         // main gun rounds of each own tank
    bool showMoves = false; // arrows for units that changed place in that report
    std::string (*resolveWorldFile)(const char* dir, const char* world, const char* name) = nullptr;
    bool coopLan = false;   // host planning in LAN co-op, coopSeats says who is in which tank
    bool coopAllowDamaged = false;
    CoopSeatView coopSeats[4]{};
};

enum class WarChoice { None, FreePlay, NewCampaign };
struct Action {
    int mission = -1, preset = -1, pid = -1, delta = 0, rest = 0;
    unsigned crews = 0;
    bool accept = false, cancel = false, toggleRepairs = false, recon = false;
    bool toggleAllowDamaged = false;
    WarChoice war = WarChoice::None; // after the war is over
    int support = 0; // dynamic::spending::Support to buy or drop
    bool reload = false;        // `load` was changed
    loadout::Load load;
};

Action draw(const Input& in, int& style, int& zoom);

// Full-window post-battle Campaign Update screen replacing the stock 1998 update
// splash in Dynamic mode. Returns true when the player dismisses it (Continue / Enter / Esc).
struct UpdateInput {
    const dynamic::DynamicCampaignSlot& strategic;
    const dynamic::LastBattleReport* report; // null on resume before first battle
    const char* world;
    const char* worldDir;
    std::string (*resolveWorldFile)(const char* dir, const char* world, const char* name) = nullptr;
};
bool drawUpdate(const UpdateInput& in, int& style, int& zoom);
} // namespace m1::campaign_ui

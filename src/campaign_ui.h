#pragma once
#include "campaign_director.h"
#include "campaign_styles.h"
#include "dynamic_campaign_state.h"

namespace m1::campaign_ui {
// Call before the first ImGui frame, and before destroying the GL context.
void init();
void shutdown();
void reset();
int selectedMission(const dynamic::DynamicCampaignSlot& slot);

struct Input {
    const DirectorBoardState& board;
    const dynamic::DynamicCampaignSlot* strategic; // null on the Enhanced board
    const char* worldDir;
    const RequisitionUnit* catalog;
    int units;
    unsigned crews;
    int hull[4]{0, 1, 2, 3};
    int repairHours[4]{};
    std::string (*resolveWorldFile)(const char* dir, const char* world, const char* name) = nullptr;
};

struct Action {
    int mission = -1, preset = -1, pid = -1, delta = 0, rest = 0;
    unsigned crews = 0;
    bool accept = false, cancel = false;
};

Action draw(const Input& in, int& style, int& zoom);
} // namespace m1::campaign_ui

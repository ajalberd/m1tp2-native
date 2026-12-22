#pragma once
#include "campaign_ui.h"
#include <imgui.h>
#include <algorithm>

namespace m1::campaign_ui::map {
struct View {
    ImVec2 center{96, 96}; // game world coordinates in kilometres
    float zoom = 1;
    bool units = true, roads = true, legend = false;
    bool measuring = false;
    ImVec2 origin{};
    void fit() {
        zoom = 1;
        center = {96, 96};
        measuring = false;
    }
    void magnify(float factor, ImVec2 anchor = {0, 0}) {
        float next = std::clamp(zoom * factor, 1.f, 6.f);
        center.x += anchor.x * (1 - zoom / next);
        center.y += anchor.y * (1 - zoom / next);
        zoom = next;
    }
};
// Ground that changed hands. Not blue or red, so it can't be taken for water or for a side.
inline constexpr ImU32 gainColor = IM_COL32(0x9c, 0xec, 0x5a, 255), lossColor = IM_COL32(0xff, 0x8a, 0x3c, 255);
void shutdown();
// NATO fortification sign: a toothed arc on the side facing the coalition, one tooth per level.
void fortMark(ImDrawList* dl, ImVec2 at, float radius, int level, float em, ImU32 color, ImU32 backing);
// The world is a square. Distance, scale and symbols share the same transform.
int draw(const Input& in, int theme, View& view, ImVec2 pos, ImVec2 size, float em);
// Exact 1:50,000-style NATO tactical battle-box preview (10 km x 10 km + 1 km margin),
// locked 1:1 to the coordinates GenerateEnhancedBattleLocked() writes for the F3 map.
// Fitted, `view` shows the whole battle area. It returns to that for every new battle.
void drawTactical(const Input& in, const BattleLayoutPreview& layout, int theme, View& view,
                  ImVec2 pos, ImVec2 size, float em);
} // namespace m1::campaign_ui::map

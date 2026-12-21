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
void shutdown();
// The world is a square. Distance, scale and symbols share the same transform.
int draw(const Input& in, int theme, View& view, ImVec2 pos, ImVec2 size, float em);
// Exact 1:50,000-style NATO tactical battle-box preview (10 km x 10 km + 1 km margin),
// locked 1:1 to the coordinates GenerateEnhancedBattleLocked() writes for the F3 map.
void drawTactical(const Input& in, const BattleLayoutPreview& layout, int theme,
                  ImVec2 pos, ImVec2 size, float em);
} // namespace m1::campaign_ui::map

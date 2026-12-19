#pragma once
#include "proving_grounds.h"
#include <imgui.h>

namespace m1::range {
inline void controls(Setup& s) {
    auto choice = [](const char* label, int& index, const auto& items, int n) {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * .59f);
        if (ImGui::BeginCombo(label, items[index].name)) {
            for (int i = 0; i < n; ++i) {
                if (ImGui::Selectable(items[i].name, index == i)) index = i;
                if (index == i) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    };
    choice("Terrain", s.site, sites, IM_ARRAYSIZE(sites));
    if (s.site != 0 && s.sky == 6) s.sky = 0;
    choice("Time and weather", s.sky, skies, IM_ARRAYSIZE(skies) - (s.site != 0));
    choice("Enemy vehicle", s.enemy, enemies, IM_ARRAYSIZE(enemies));
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * .59f);
    ImGui::SliderInt("Vehicles", &s.count, 1, 4, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderInt("Distance", &s.distance, 1, 60, "%d00 m", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderInt("Bearing", &s.bearing, 0, 359, "%03d deg", ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopItemWidth();
    ImGui::TextDisabled("0 = ahead, 90 = right. Placement rounds to a 100 m grid.");
    if (s.enemy==0 || (s.enemy>=4 && s.enemy<=6)) {
        ImGui::Checkbox("Maneuver drill",&s.maneuver);
        ImGui::TextDisabled(s.enemy==0 ? "Carriers unload infantry and pull back to the sides." :
                            "A lone tank holds. Groups split into support and moving tanks.");
    }
    ImGui::SeparatorText("Live controls");
    ImGui::Checkbox("Invincible player", &s.protect);
    ImGui::SameLine();
    ImGui::Checkbox("Invincible targets", &s.targets);
    ImGui::Checkbox("Unlimited player ammo", &s.unlimited);
    ImGui::SameLine();
    ImGui::Checkbox("Enemy fire", &s.returnFire);
}
} // namespace m1::range

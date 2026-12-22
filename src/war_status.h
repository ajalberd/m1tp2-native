#pragma once
// The Dynamic campaign on the launcher's front page and in Campaign Report. Reads the save, never writes it.
#include "dynamic_campaign_state.h"
#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <string>

namespace launcher {
namespace dyn = m1::dynamic;

struct WarStatus {
    dyn::DynamicCampaignSlot war{};
    bool ready = false;

    void load(const std::string& dir) {
        ready = false;
        static dyn::DynamicCampaignStore store; // too big for the stack
        store = {};
        if (!store.load((dir + "\\" + dyn::DynamicCampaignStore::kFileName).c_str())) return;
        for (const auto& s : store.slots)
            if (s.valid && s.worldInitialized && (!ready || s.lastUsedSeq > war.lastUsedSeq)) { war = s; ready = true; }
    }
    int held(dyn::SectorOwner who) const {
        return int(std::count_if(war.sectors, war.sectors + dyn::kMaxSectors,
                                 [&](auto& s) { return s.valid && s.owner == uint8_t(who); }));
    }
    const char* theater() const { return war.theaterId == 1 ? "Poland" : war.theaterId == 4 ? "Iraq" : "Campaign"; }
    std::string headline() const {
        char t[96];
        switch (war.war()) {
            case dyn::War::Won:   return "The war is won";
            case dyn::War::Lost:  return "The war is lost";
            case dyn::War::Final:
                std::snprintf(t, sizeof t, "Final battle: %s", war.sectors[dyn::capitalSector(war.theaterId)].name);
                return t;
            default: break;
        }
        std::snprintf(t, sizeof t, "NATO holds %d of %d sectors", held(dyn::SectorOwner::Blue), dyn::kMaxSectors);
        return t;
    }
    std::string when() const {
        char t[96];
        std::snprintf(t, sizeof t, "%s, day %d, %02d:00", theater(), war.clock.day(), war.clock.hourOfDay());
        return t;
    }

    // Sectors in their true places, joined along the four corridors. North is up.
    void map(ImDrawList* d, ImVec2 a, ImVec2 b, float s, bool names) const {
        float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (const auto& c : war.sectors) if (c.valid) {
            x0 = std::min(x0, float(c.gx)); x1 = std::max(x1, float(c.gx));
            z0 = std::min(z0, float(c.gz)); z1 = std::max(z1, float(c.gz));
        }
        if (x1 <= x0 || z1 <= z0) return;
        const float k = std::min((b.x - a.x) / (x1 - x0), (b.y - a.y) / (z1 - z0));
        const ImVec2 o{(a.x + b.x - k * (x0 + x1)) * .5f, (a.y + b.y - k * (z0 + z1)) * .5f};
        auto at = [&](const dyn::Sector& c) { return ImVec2(o.x + k * c.gx, o.y + k * c.gz); };
        auto color = [](const dyn::Sector& c) {
            return c.owner == uint8_t(dyn::SectorOwner::Blue) ? IM_COL32(105, 180, 240, 255)
                 : c.owner == uint8_t(dyn::SectorOwner::Red)  ? IM_COL32(232, 100, 82, 255) : IM_COL32(242, 206, 130, 255);
        };
        for (int f = 0; f < 4; ++f)
            for (int i = 1; i < dyn::kSectorsPerFront; ++i) {
                const auto &p = war.sectors[f * dyn::kSectorsPerFront + i - 1], &q = war.sectors[f * dyn::kSectorsPerFront + i];
                if (p.valid && q.valid) d->AddLine(at(p), at(q), IM_COL32(150, 165, 150, 110), 1.5f * s);
            }
        for (const auto& c : war.sectors) {
            if (!c.valid) continue;
            const float r = (c.value > 1 ? 5.5f : 4.5f) * s;
            d->AddCircleFilled(at(c), r + 1.5f * s, IM_COL32(12, 18, 15, 255));
            d->AddCircleFilled(at(c), r, color(c));
            if (!names) continue;
            const ImVec2 w = ImGui::CalcTextSize(c.name), p = at(c);
            const float x = std::clamp(p.x - w.x * .5f, a.x - 40 * s, b.x + 40 * s - w.x);
            d->AddText({x + 1, p.y + 8 * s + 1}, IM_COL32(8, 12, 10, 255), c.name);
            d->AddText({x, p.y + 8 * s}, IM_COL32(214, 222, 208, 255), c.name);
        }
    }

    void report(float s, ImVec4 head) const {
        ImGui::SetWindowFontScale(1.35f);
        ImGui::TextColored(head, "%s", headline().c_str());
        ImGui::SetWindowFontScale(1);
        const char* level[] = {"Hard", "Medium", "Easy"};
        ImGui::Text("%s     /     %s     /     %d won, %d lost", when().c_str(), level[war.difficulty], war.lastWins, war.lastLosses);
        ImGui::Spacing();
        const ImVec2 room = ImGui::GetContentRegionAvail();
        const float left = room.x * .60f;
        ImGui::BeginChild("##warMap", {left, room.y - 6 * s}, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const ImVec2 p = ImGui::GetWindowPos(), z = ImGui::GetWindowSize();
        map(ImGui::GetWindowDrawList(), {p.x + 60 * s, p.y + 24 * s}, {p.x + z.x - 60 * s, p.y + z.y - 40 * s}, s, true);
        ImGui::EndChild();
        ImGui::SameLine(0, 12 * s);
        ImGui::BeginChild("##warSide", {0, room.y - 6 * s}, ImGuiChildFlags_Borders);
        ImGui::TextColored(head, "SECTORS");
        ImGui::TextColored({.48f, .77f, 1, 1}, "NATO %d", held(dyn::SectorOwner::Blue));
        ImGui::SameLine(0, 16 * s);
        ImGui::TextColored({.95f, .81f, .51f, 1}, "Contested %d", held(dyn::SectorOwner::Contested));
        ImGui::SameLine(0, 16 * s);
        ImGui::TextColored({.96f, .50f, .42f, 1}, "OPFOR %d", held(dyn::SectorOwner::Red));
        const auto& l = war.ledger;
        if (l.count > 1) {
            float n[dyn::WarLedger::kSamples];
            for (int i = 0; i < l.count; ++i) n[i] = l.samples[i].sectors[0];
            ImGui::PlotLines("##held", n, l.count, 0, "NATO sectors since day 1", 0, float(dyn::kMaxSectors), {-1, 70 * s});
        }
        ImGui::Spacing();
        ImGui::TextColored(head, "STOCKS");
        ImGui::Text("Command points %d", war.economy.commandPoints);
        if (l.ready) ImGui::Text("Fuel %d%%%s", l.percent(dyn::Side::Blue), l.isShort(dyn::Side::Blue) ? "  (short)" : "");
        ImGui::Spacing();
        ImGui::TextColored(head, "YOUR BATTALIONS");
        if (ImGui::BeginTable("##bns", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Unit", 0, 2.4f);
            ImGui::TableSetupColumn("Vehicles", 0, 1);
            ImGui::TableSetupColumn("Ready", 0, .8f);
            ImGui::TableHeadersRow();
            for (const auto& f : war.formations) {
                if (!f.valid || f.side != uint8_t(dyn::Side::Blue)) continue;
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextUnformatted(f.name);
                ImGui::TableNextColumn(); ImGui::Text("%d/%d", f.totalAlive(), f.totalMax());
                ImGui::TableNextColumn(); ImGui::Text("%d%%", f.readiness);
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
    }
};
} // namespace launcher

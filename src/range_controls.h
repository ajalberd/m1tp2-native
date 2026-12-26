#pragma once
#include "proving_grounds.h"
#include <imgui.h>

namespace m1::range {
namespace ui {
inline ImVec4 tint(int enemy) { return isFriendly(enemy) ? ImVec4(.56f,.84f,1,1) : ImVec4(1,.76f,.53f,1); }

// Overhead placement map, straight ahead at the top. Numbers match the force list.
inline void map(Setup& s,int& selected,float size) {
    static int dragging = -1, point = -1; // point: a waypoint of the force, or its own marker
    static float reach = 20;
    if (dragging >= s.forces()) dragging = -1;
    if (dragging < 0) {
        int furthest = 1;
        for (int i=0;i<s.forces();++i) {
            furthest = std::max(furthest,s.force(i).distance);
            for (auto w : s.force(i).ways) furthest = std::max(furthest,int(std::hypot(w.x,w.z)+.5));
        }
        reach = furthest<=14 ? 15.f : furthest<=28 ? 30.f : 60.f;
    }
    const auto at = ImGui::GetCursorScreenPos();
    const float em = ImGui::GetFontSize(), radius = size*.5f-em*.75f;
    const ImVec2 mid(at.x+size*.5f,at.y+size*.5f);
    auto spot = [&](const Group& g) {
        float a = g.bearing*.01745329252f, r = radius*std::min(1.f,g.distance/reach);
        return ImVec2(mid.x+std::sin(a)*r,mid.y-std::cos(a)*r);
    };
    auto wayAt = [&](Way w) {
        const float d = std::max(1.f,std::hypot(float(w.x),float(w.z))/reach);
        return ImVec2(mid.x+w.x/reach/d*radius,mid.y-w.z/reach/d*radius);
    };
    ImGui::InvisibleButton("##map",{size,size});
    const auto mouse = ImGui::GetIO().MousePos;
    if (ImGui::IsItemActivated()) {
        float best = em*1.1f;
        for (int i=0;i<s.forces();++i) {
            auto p = spot(s.force(i));
            float d = std::hypot(p.x-mouse.x,p.y-mouse.y)-(i==selected ? em*.3f : 0);
            if (d<best) { best = d; dragging = i; }
        }
        point = -1;
        auto& ways = s.force(selected).ways;
        for (int i=0;i<int(ways.size());++i) {
            auto p = wayAt(ways[i]);
            if (float d = std::hypot(p.x-mouse.x,p.y-mouse.y); d<std::min(best,em*.8f)) { best = d; dragging = selected; point = i; }
        }
        if (dragging>=0) selected = dragging;
    }
    // The right button sets waypoints for the selected force, or takes one away.
    if (auto& g = s.force(selected); ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && canRoute(g.enemy)) {
        const Way to{int(std::lround((mouse.x-mid.x)/radius*reach)),int(std::lround((mid.y-mouse.y)/radius*reach))};
        int hit = -1;
        for (int i=0;i<int(g.ways.size());++i) {
            auto p = wayAt(g.ways[i]);
            if (std::hypot(p.x-mouse.x,p.y-mouse.y)<em*.7f) hit = i;
        }
        const Group before = g;
        dragging = point = -1; // the numbers of the waypoints change
        if (hit>=0) g.ways.erase(g.ways.begin()+hit);
        else if (g.ways.size()<maxWays && std::hypot(to.x,to.z)<=reach) { g.ways.push_back(to); g.move = Route; g.cover = 0; }
        if (!s.valid()) g = before; // no room left in the setup
    }
    if (dragging>=0 && point>=int(s.force(dragging).ways.size())) dragging = point = -1;
    if (dragging>=0 && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left,2)) {
        auto& g = s.force(dragging);
        float dx = mouse.x-mid.x,dy = mid.y-mouse.y;
        if (point>=0) {
            const float shrink = std::max(1.f,std::hypot(dx,dy)/radius);
            const Way before = std::exchange(g.ways[point],Way{int(std::lround(dx/shrink/radius*reach)),int(std::lround(dy/shrink/radius*reach))});
            if (!s.valid()) g.ways[point] = before;
        } else {
        g.distance = std::clamp(int(std::lround(std::hypot(dx,dy)/radius*reach)),1,int(reach));
        g.bearing = (int(std::lround(std::atan2(dx,dy)*57.2957795f/5))*5+360)%360;
        }
    }
    if (!ImGui::IsItemActive()) dragging = -1;
    if (ImGui::IsItemHovered() && !ImGui::IsItemActive())
        ImGui::SetTooltip("Drag a marker to move that force. Straight ahead is up.\nRight-click to add a waypoint for the selected force, or on a waypoint to remove it.");

    auto* draw = ImGui::GetWindowDrawList();
    const auto line = ImGui::GetColorU32(ImGuiCol_TextDisabled,.35f);
    draw->AddRectFilled(at,{at.x+size,at.y+size},ImGui::GetColorU32(ImGuiCol_FrameBg,.6f),4);
    for (int i=1;i<=3;++i) {
        draw->AddCircle(mid,radius*i/3,line,48);
        char text[16];
        std::snprintf(text,sizeof text,"%g km",reach*i/30);
        draw->AddText(nullptr,em*.72f,{mid.x+3,mid.y+radius*i/3-em*.75f},ImGui::GetColorU32(ImGuiCol_TextDisabled),text);
    }
    draw->AddLine({mid.x,mid.y-radius},{mid.x,mid.y+radius},line);
    draw->AddLine({mid.x-radius,mid.y},{mid.x+radius,mid.y},line);
    const float u = em*.42f;
    draw->AddTriangleFilled({mid.x,mid.y-u*1.2f},{mid.x+u*.8f,mid.y+u},{mid.x-u*.8f,mid.y+u},ImGui::GetColorU32(tint(firstFriendly)));
    for (int i=0;i<s.forces();++i) {
        auto& g = s.force(i);
        auto shade = tint(g.enemy);
        shade.w = i==selected ? .9f : .4f;
        const auto color = ImGui::GetColorU32(shade);
        ImVec2 last = spot(g);
        for (auto w : g.ways) {
            auto p = wayAt(w);
            draw->AddLine(last,p,color,1.5f);
            draw->AddCircleFilled(p,em*(i==selected ? .28f : .2f),color);
            last = p;
        }
    }
    for (int pass=0;pass<2;++pass) for (int i=0;i<s.forces();++i) {
        if ((i==selected) != (pass==1)) continue;
        auto& g = s.force(i);
        auto p = spot(g);
        const auto color = ImGui::GetColorU32(tint(g.enemy));
        const float r = em*.62f;
        // Diamonds fly, squares are emplaced, circles drive or walk.
        const int sides = isFlying(g.enemy) || isStatic(g.enemy) ? 4 : 20;
        const float turn = isStatic(g.enemy) ? .785398f : 0, reachOut = sides==4 ? r*1.2f : r;
        ImVec2 shape[20];
        for (int k=0;k<sides;++k) {
            float a = turn+6.2831853f*k/sides;
            shape[k] = {p.x+std::cos(a)*reachOut,p.y+std::sin(a)*reachOut};
        }
        draw->AddConvexPolyFilled(shape,sides,color);
        draw->AddPolyline(shape,sides,i==selected ? IM_COL32_WHITE : IM_COL32(10,14,16,255),ImDrawFlags_Closed,i==selected ? 2.5f : 1.f);
        char text[4];
        std::snprintf(text,sizeof text,"%d",i+1);
        auto extent = ImGui::CalcTextSize(text);
        draw->AddText({p.x-extent.x*.5f,p.y-extent.y*.5f},IM_COL32(10,14,16,255),text);
    }
}

inline const char* movement(const Setup& s,int i) {
    auto& g = s.force(i);
    return isFlying(g.enemy) ? "In flight" : isStatic(g.enemy) ? "Emplaced" : g.enemy==1 || g.move==Patrol ? "Patrol" :
           g.move==Attack ? "Attack" : g.move==Defend ? "Defend" : g.move==Route ? "Waypoints" :
           s.drill(i) ? "Maneuver drill" : "Hold position";
}

inline bool typeCombo(int& type,bool friendly) {
    if (!ImGui::BeginCombo("##type",enemies[type].name,ImGuiComboFlags_HeightLarge)) return false;
    const int before = type;
    for (auto& c : categories) {
        if (isFriendly(c.types[0]) && !friendly) continue;
        ImGui::SeparatorText(c.name);
        for (int i : c.types) {
            ImGui::PushStyleColor(ImGuiCol_Text,isFriendly(i) ? tint(i) : ImGui::GetStyleColorVec4(ImGuiCol_Text));
            if (ImGui::Selectable(enemies[i].name,before==i)) type = i;
            ImGui::PopStyleColor();
            if (before==i && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
        }
    }
    ImGui::EndCombo();
    return type != before;
}

// Put a new force on a free bearing next to the main target.
inline int add(Setup& s,Group g) {
    const int start = g.bearing;
    for (int n=0;n<18;++n) {
        g.bearing = (start+(n%2 ? 20 : -20)*((n+1)/2)+360)%360;
        bool used = false;
        for (int i=0;i<s.forces();++i) {
            auto& o = s.force(i);
            int apart = std::abs(o.bearing-g.bearing);
            used |= std::min(apart,360-apart)<15 && std::abs(o.distance-g.distance)<4;
        }
        if (!used) break;
    }
    s.groups.push_back(g);
    return s.forces()-1;
}
} // namespace ui

inline void edit(Setup& s,int& selected) {
    const float em = ImGui::GetFontSize(), gap = ImGui::GetStyle().ItemSpacing.x;
    const float left = ImGui::GetCursorPosX(), width = ImGui::GetContentRegionAvail().x;
    const float half = (width-gap*2)*.5f, label = em*5.4f;
    const bool hadBunker = s.any(isBunker);
    // Two columns of "label [control]".
    auto field = [&](const char* text,int column) {
        const float x = left+column*(half+gap*2);
        if (column) ImGui::SameLine(x);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(text);
        ImGui::SameLine(x+label);
        ImGui::SetNextItemWidth(half-label);
    };
    auto choice = [](const char* id,int& index,const auto& items,int n) {
        const int before = index;
        if (ImGui::BeginCombo(id,items[index].name)) {
            for (int i=0;i<n;++i) if (ImGui::Selectable(items[i].name,index==i)) index = i;
            ImGui::EndCombo();
        }
        return index != before;
    };
    field("Terrain",0);
    choice("##site",s.site,sites,IM_ARRAYSIZE(sites));
    if (s.site != 0 && s.sky == 6) s.sky = 0;
    field("Weather",1);
    choice("##sky",s.sky,skies,IM_ARRAYSIZE(skies)-(s.site != 0));

    ImGui::SeparatorText("Forces");
    selected = std::clamp(selected,0,s.forces()-1);
    const float size = std::min(em*15,width*.4f);
    ui::map(s,selected,size);
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##preset","Load a ready-made force...",ImGuiComboFlags_HeightLarge)) {
        for (auto& p : presets) if (ImGui::Selectable(p.name)) { apply(p,s); selected = 0; }
        ImGui::EndCombo();
    }
    int remove = -1;
    const float buttons = ImGui::GetFrameHeightWithSpacing()*2;
    const float listed = std::max(em*6,size-ImGui::GetFrameHeightWithSpacing()-buttons);
    if (ImGui::BeginTable("##forces",4,ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersOuter,{0,listed})) {
        ImGui::TableSetupColumn("n",ImGuiTableColumnFlags_WidthFixed,em*1.1f);
        ImGui::TableSetupColumn("force",ImGuiTableColumnFlags_WidthStretch,1.25f);
        ImGui::TableSetupColumn("where",ImGuiTableColumnFlags_WidthStretch,1);
        ImGui::TableSetupColumn("x",ImGuiTableColumnFlags_WidthFixed,em*1.4f);
        for (int i=0;i<s.forces();++i) {
            auto& g = s.force(i);
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            char text[8];
            std::snprintf(text,sizeof text,"%d",i+1);
            if (ImGui::Selectable(text,selected==i,ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) selected = i;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%d x %s, %d m at %03d deg\n%s%s%s%s",g.count,enemies[g.enemy].name,g.distance*100,g.bearing,
                ui::movement(s,i),g.cover ? ", " : "",g.cover ? covers[g.cover].name : "",i ? "" : "\nMain target: friendly aircraft head here.");
            ImGui::TableNextColumn();
            ImGui::TextColored(ui::tint(g.enemy),"%d x %s",g.count,enemies[g.enemy].name);
            ImGui::TableNextColumn();
            constexpr const char* cover[] = {"","net","trench","revetment","revet + net"};
            ImGui::TextDisabled("%d m %03d  %s",g.distance*100,g.bearing,cover[g.cover]);
            ImGui::TableNextColumn();
            if (s.removable(i) && ImGui::SmallButton("x")) remove = i;
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::BeginDisabled(s.groups.size()>=maxGroups);
    const float each = (ImGui::GetContentRegionAvail().x-gap)*.5f;
    if (ImGui::Button("+ Vehicles",{each,0})) selected = ui::add(s,{4,2,s.distance,s.bearing,Attack});
    ImGui::SameLine();
    if (ImGui::Button("+ Bunker",{each,0})) selected = ui::add(s,{14,1,std::min(s.distance,bunkerReach(14)),s.bearing});
    if (ImGui::Button("+ Enemy air",{each,0})) selected = ui::add(s,{firstAircraft,2,std::min(60,s.distance+15),s.bearing});
    ImGui::SameLine();
    // Friendly flights come in over the player's shoulder.
    if (ImGui::Button("+ Friendly air",{each,0})) selected = ui::add(s,{38,2,20,(s.bearing+180)%360});
    ImGui::EndDisabled();
    ImGui::EndGroup();
    if (remove>=0) { s.remove(remove); selected = std::clamp(selected-(remove<=selected),0,s.forces()-1); }

    auto& g = s.force(selected);
    char title[80];
    std::snprintf(title,sizeof title,"Force %d%s###edit",selected+1,selected ? "" : " (main target)");
    ImGui::SeparatorText(title);
    ImGui::PushID("edit");
    field("Type",0);
    if (const bool fought = canFight(g.enemy); ui::typeCombo(g.enemy,selected != 0)) {
        g.count = std::min(g.count,maxCount(g.enemy));
        if (g.cover >= coverCount(g.enemy)) g.cover = 0;
        if (!canRoute(g.enemy) || (!canFight(g.enemy) && (g.move==Attack || g.move==Defend))) { g.move = Hold; g.ways.clear(); }
        else if (!fought && !g.move && !g.cover && canFight(g.enemy)) g.move = Attack;
        if (isBunker(g.enemy)) g.distance = std::min(g.distance,bunkerReach(g.enemy));
    }
    field("Count",1);
    ImGui::BeginDisabled(maxCount(g.enemy)==1);
    ImGui::SliderInt("##count",&g.count,1,maxCount(g.enemy),"%d",ImGuiSliderFlags_AlwaysClamp);
    ImGui::EndDisabled();
    field("Distance",0);
    ImGui::SliderInt("##distance",&g.distance,1,60,"%d00 m",ImGuiSliderFlags_AlwaysClamp);
    field("Bearing",1);
    ImGui::SliderInt("##bearing",&g.bearing,0,359,"%03d deg",ImGuiSliderFlags_AlwaysClamp);
    field("Cover",0);
    ImGui::BeginDisabled(coverCount(g.enemy)==1);
    if (choice("##cover",g.cover,covers,coverCount(g.enemy)) && g.cover) {
        // Units ordered to move would drive straight out of it.
        g.move = Hold;
        g.ways.clear();
    }
    ImGui::EndDisabled();
    field("Movement",1);
    ImGui::BeginDisabled(!canRoute(g.enemy));
    if (ImGui::BeginCombo("##move",ui::movement(s,selected))) {
        auto pick = [&](const char* name,int move) {
            if (!ImGui::Selectable(name,!std::strcmp(name,ui::movement(s,selected)))) return;
            g.move = move;
            if (move != Hold) g.cover = 0;
            if (move != Route) g.ways.clear();
        };
        if (canFight(g.enemy)) { pick("Attack",Attack); pick("Defend",Defend); }
        pick("Waypoints",Route);
        ImGui::Separator();
        if (s.drillable(selected)) pick("Maneuver drill",Drill);
        pick("Patrol",Patrol);
        pick("Hold position",Hold);
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    ImGui::PopID();
    if (isBunker(g.enemy) && g.distance>bunkerReach(g.enemy))
        ImGui::TextColored(ui::tint(g.enemy),"Too far to fire at you. This crew reaches about %d00 m.",bunkerReach(g.enemy));
    else if (g.enemy==14) ImGui::TextDisabled("PKM, 6 x 100 rounds. One HEAT/MPAT hit destroys it.");
    else if (g.enemy==15) ImGui::TextDisabled("AT4 team in concrete. Two HEAT/MPAT hits destroy it.");
    else if (g.enemy==17) ImGui::TextDisabled("SA-3 launchers only engage aircraft.");
    else if (isFlying(g.enemy)) ImGui::TextDisabled("Starts in flight and picks its own targets.");
    else if (g.move==Attack) ImGui::TextDisabled("As in a campaign: comes at you in stages, flanks, takes turns to stop and fire.");
    else if (g.move==Defend) ImGui::TextDisabled("As in a campaign: digs in on the best ground within 500 m, wings spread out.");
    else if (g.move==Route) ImGui::TextDisabled(g.ways.empty() ? "Right-click the map to set up to four waypoints." :
                                                "Follows its waypoints with campaign tactics. Right-click one to remove it.");
    else if (s.drill(selected)) ImGui::TextDisabled(g.enemy==0 ? "Carriers unload infantry and pull back to the sides." :
                                                                    s.covering(selected) ? "This tank holds and covers while the others move." :
                                               g.count==1 ? "Moves while another tank covers." : "Splits into support and moving tanks.");
    else if (g.cover==1) ImGui::TextDisabled("Nets hide it from AI past 800 m until it fires.");
    else if (g.cover==4) ImGui::TextDisabled("Hidden from AI past 800 m. Banks stop HEAT and MPAT, not sabot.");
    else if (g.cover) ImGui::TextDisabled("Banks stop HEAT, MPAT and coax. Sabot goes through.");
    else ImGui::TextDisabled("Bearing 0 is ahead, 90 is right. Placement uses a 100 m grid.");
    if (isBunker(g.enemy) && ImGui::IsItemHovered())
        ImGui::SetTooltip("Bunkers fire 40 deg either side of the slit, so flank them for a safe shot.\nSabot only suppresses for 8 s. Extra bunkers line up 100 m apart.");
    // Protected bunkers can never be destroyed, which looks like a bug.
    if (!hadBunker && s.any(isBunker)) s.targets = false;

    ImGui::SeparatorText("Rules");
    const float column = left+half+gap*2;
    ImGui::Checkbox("Invincible player",&s.protect);
    ImGui::SameLine(column);
    ImGui::Checkbox("Invincible targets",&s.targets);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Protects every unit except your tank, friendly aircraft included.");
    ImGui::Checkbox("Unlimited player ammo",&s.unlimited);
    ImGui::SameLine(column);
    ImGui::Checkbox("Enemy fire",&s.returnFire);
}
// A setup that no longer fits the saved line and the co-op message could not start. The last edit is taken back.
inline void controls(Setup& s) {
    static int selected = 0;
    static double full = -10;
    const Setup before = s;
    edit(s,selected);
    if (!s.fits() && before.fits()) {
        s = before;
        selected = std::clamp(selected,0,s.forces()-1);
        full = ImGui::GetTime();
    }
    if (ImGui::GetTime()-full<5)
        ImGui::TextColored({1,.76f,.53f,1},"No room for that. Remove a force or some waypoints first.");
}
} // namespace m1::range

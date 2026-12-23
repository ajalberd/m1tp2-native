#include "crew.h"
#include "patch.h"
#include "common.h"
#include "campaign_hud.h"
#include "coop_field.h"
#include "net_lan.h"
#include "proving_grounds.h"
#include "overlay_ui.h"
#include "imgui.h"
#include <windows.h>
#include <cmath>
#include <cstdio>

namespace m1::crew {
namespace {
struct Tank {
    unsigned id{}, living=15, observed[3]{}, nextSample{}, reloadEnd{};
    int x{},z{},previous=-1,weapon=-1;
    bool tracking{}, fired{};
    Member roster[4]{};
    Skills skill{};
    Performance activity{}, away{}; // away: done on a wingman's PC
    int earned[4]{};
};
Tank tanks[4];
CampaignSnapshot before;
bool active,finished,trial;
Performance last; // sent to the host
const char* roles[]={"Commander","Gunner","Driver","Loader"};
const char* grades[]={"Poor","Good","Professional","Excellent"};
bool valid(unsigned p) { return p>=0x10000 && p<0x80000000; }
Tank* find(unsigned id) {
    if (!active || !id) return nullptr;
    for (auto& t:tanks) if (t.id==id) return &t;
    return nullptr;
}
bool read(const uint8_t* camp,int index,Member* row) {
    if (!camp) return false;
    for (int i=0;i<4;i++) {
        std::memcpy(&row[i],camp+offset(index,i),sizeof(Member));
        if (!row[i].valid(index,i)) return false;
    }
    return true;
}
void living(Tank& t,unsigned td) {
    unsigned mask=0;
    for(int i=0;i<4;i++) if (mem<int>(td+seat(i))!=-1) mask|=8u>>i;
    if (mask==t.living) return;
    t.living=mask;
    t.skill=effective(t.roster,mask);
}
void sample(Tank& t,unsigned p,unsigned td,unsigned now) {
    living(t,td);
    auto& reload=mem<unsigned>(p+0x144);
    int selected=mem<int>(td+0x80);
    bool main=selected>=22 && selected<=25;
    bool swap=main && t.previous>=0 && t.previous!=selected;
    // Native selection changes the deadline immediately (0x415ab9).
    // Scale it at selection, never after firing the newly loaded round.
    if (t.fired || swap) {
        int left=int(reload-now);
        if (left>=100 && left<=2500 && t.skill.loader>=0) {
            int pct=t.skill.loadPercent((now^t.id)*2654435761u,swap);
            reload=now+unsigned(left*pct/100);
            t.reloadEnd=reload;
            if (t.fired) t.previous=t.weapon;
            LogPrintf("[CREW] tank=%u loader=%d ammo=%d change=%d reload=%d%% remaining=%u\n",
                      t.id,t.skill.loader,swap?selected:t.weapon,swap,pct,reload-now);
        }
        t.fired=false;
    }
    if (main) t.previous=selected;
    if (t.reloadEnd) {
        if (int(reload-now)>0) t.reloadEnd=reload;
        else if (int(now-t.reloadEnd)>=0) {
            if (t.skill.loader>=0) ++t.activity.reloads;
            t.reloadEnd=0;
        }
    }
    if (t.tracking && int(now-t.nextSample)<0) return;
    t.nextSample=now+20;
    int x=mem<int>(p+0x40),z=mem<int>(p+0x48);
    if (t.tracking && t.skill.driver>=0) {
        float moved=std::hypot(float(x-t.x),float(z-t.z))/256.f;
        if (moved<30.f) t.activity.distance+=moved;
    }
    t.x=x; t.z=z; t.tracking=true;
    auto target=mem<unsigned>(p+0x88);
    if (!target || target==UINT32_MAX || t.skill.commander<0 || t.activity.contacts>=3) return;
    for(auto known:t.observed) if (known==target) return;
    auto other=reinterpret_cast<unsigned(__cdecl*)(unsigned)>(addr::FindObjectById)(target);
    if (!valid(other) || mem<int>(other+0x38)!=1) return;
    auto enemy=mem<unsigned>(other+0x288);
    if (valid(enemy) && (mem<unsigned>(enemy+0x30)&0xc000)==0x4000 && mem<uint8_t>(enemy+0x30))
        t.observed[t.activity.contacts++]=target;
}
// Only the four casualty replacement sites in Platoon Control. Leave
// initial roster generation and non-campaign platoons unchanged.
void __cdecl replace(uint8_t* dest,unsigned slot,unsigned role,unsigned source) {
    reinterpret_cast<decltype(&replace)>(0x4538d0)(dest,slot,role,source);
    if (slot>=4 || role>=4 || !g_cfg.individualCrew) return;
    auto camp=CampaignRoster();
    if (!camp || dest!=camp+offset(slot,role)) return;
    Member m;
    std::memcpy(&m,dest,sizeof m);
    if (!m.valid(slot,role)) return;
    m.replacement();
    dest[0x31]=m.practice;
    dest[0x33]=m.rating;
    LogPrintf("[CREW] New replacement tank %u %s, rating %d\n",slot+1,roles[role],m.rating);
}
} // namespace

void install() {
    int count=0;
    for (auto site:{0x44c99bu,0x44c9eeu,0x44ca45u,0x44caa1u})
        count+=InstallCallVerified(site,0x4538d0,reinterpret_cast<void*>(&replace));
    LogPrintf("[CREW] Replacement hooks %d/4\n",count);
}
void reset() {
    for(auto& t:tanks) t=Tank{};
    active=finished=trial=false;
    before={};
    last={};
}
void start() {
    reset();
    if (NetLanSessionActive() && !NetLanIsHost()) return; // the host sends the crews
    if (range::automated() && range::active()) {
        // Optional isolated practice fixture. Never read or write the campaign.
        char text[12]{};
        if (GetEnvironmentVariableA("M1TP2_RANGE_CREW",text,sizeof text)!=1 ||
            text[0]<'0' || text[0]>'3') return;
        for (auto& m:tanks[0].roster) m.rating=10+20*(text[0]-'0');
        trial=active=true;
        return;
    }
    if (!g_cfg.individualCrew || !CampaignIsActive()) return;
    CampaignGetSnapshot(before);
    if (!before.valid) return;
    auto camp=CampaignRoster();
    for (int i=0;i<4;i++) if (!read(camp,i,tanks[i].roster)) {
        LogPrintf("[CREW] Unexpected roster in slot %d, using native skills\n",i+1);
        return;
    }
    active=true;
}
// A wingman's PC has no campaign. Its crews come from the host.
void enlist() {
    const auto* sent=coop::platoon();
    if (active || !sent || !sent->crews || !g_cfg.individualCrew) return;
    for (int i=0;i<4;i++) std::memcpy(tanks[i].roster,sent->roster[i],sizeof tanks[i].roster);
    active=true;
}
void report(unsigned now) {
    static unsigned next;
    if (int(next-now)>0 && next-now<=100) return;
    next=now+100;
    const unsigned slot=(mem<unsigned>(addr::g_LocalMachineId)&0xff)-1;
    if (slot>=4 || !tanks[slot].id || !std::memcmp(&last,&tanks[slot].activity,sizeof last)) return;
    last=tanks[slot].activity;
    coop::shareCrew(slot,last);
}
void frame() {
    const bool coopBattle=NetLanSessionActive();
    if (coopBattle && !NetLanIsHost() && g_stats.inGlide3D) enlist();
    if (!active || !g_stats.inGlide3D ||
        !mem<int>(0x4810c0) || mem<int>(0x4810f8) || mem<int>(addr::g_GamePaused)) return;
    auto now=mem<unsigned>(addr::g_GameTicks);
    int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        auto p=mem<unsigned>(addr::g_ObjectSlots+4*i);
        if (!valid(p) || mem<int>(p+0x38)!=1 || mem<int>(p+0x74)!=0) continue;
        auto td=mem<unsigned>(p+0x288);
        if (!valid(td) || (mem<unsigned>(td+0x30)&0xc000)!=0x8000) continue;
        unsigned id=mem<unsigned>(p);
        // Use exactly the slot stock debrief reads at 0x40f01c.
        unsigned slot=mem<unsigned>(td+0xe8)-1;
        if (trial) {
            if (id!=mem<unsigned>(addr::g_PlayerVehicleId)) continue;
            slot=0;
        }
        if (slot>=4 || !id) continue;
        auto& t=tanks[slot];
        const bool alive=mem<uint8_t>(td+0x30);
        if (t.id && t.id!=id) {
            if (!coopBattle || !alive) continue;
            // Its player has taken over, or the AI has.
            LogPrintf("[CREW] Tank %u is now %08X, was %08X\n",slot+1,id,t.id);
            t.id=id;
            t.tracking=t.fired=false;
            t.previous=-1;
            t.reloadEnd=0;
        }
        if (!t.id) {
            t.id=id;
            t.skill=effective(t.roster);
            LogPrintf("[CREW] slot=%u id=%u commander=%d gunner=%d driver=%d loader=%d morale=%d\n",
                      slot+1,id,t.skill.commander,t.skill.gunner,t.skill.driver,t.skill.loader,t.skill.morale);
        }
        // The PC that owns a tank keeps its crew's record.
        if (alive && (!coopBattle || id>>24==(mem<unsigned>(addr::g_LocalMachineId)&0xff))) sample(t,p,td,now);
        else if (alive) living(t,td);
        // A lost vehicle can still have surviving crew. Debrief checks the native status.
    }
    if (coopBattle && !NetLanIsHost()) report(now);
}
const Skills* skills(unsigned id) {
    auto t=find(id);
    return t && t->living ? &t->skill : nullptr;
}
void shot(unsigned id,int weapon) {
    if (weapon<22 || weapon>25) return;
    if (auto t=find(id)) {t->weapon=weapon; t->fired=true;}
}
void hit(unsigned shooter,unsigned target,int weapon) {
    if (weapon<22 || weapon>25 || !valid(target)) return;
    auto td=mem<unsigned>(target+0x288);
    if (!valid(td) || (mem<unsigned>(td+0x30)&0xc000)!=0x4000) return;
    if (auto t=find(shooter)) ++t->activity.hits;
}
void fireOut(unsigned id) { if(auto t=find(id)) ++t->activity.saves; }

bool rosters(Member out[4][4]) {
    if (!active) return false;
    for (int i=0;i<4;i++) std::memcpy(out[i],tanks[i].roster,sizeof tanks[i].roster);
    return true;
}
void handOver(unsigned slot) {
    if (!active || slot>=4) return;
    tanks[slot].activity=tanks[slot].activity.plus(tanks[slot].away);
    tanks[slot].away={};
}
void hear(unsigned slot,const Performance& p) { if (active && slot<4 && p.valid()) tanks[slot].away=p; }

void finish(uint8_t* camp,bool won,bool kia) {
    if (!active || trial) return;
    active=false;
    CampaignSnapshot after;
    CampaignGetSnapshot(after);
    if (!camp || kia || camp!=CampaignRoster() || !after.valid ||
        after.repairKey!=before.repairKey || after.totalBattles!=before.totalBattles+1) return;
    int total=0;
    for (int i=0;i<4;i++) {
        Tank& t=tanks[i];
        Member row[4];
        if (!t.id || !read(camp,i,row)) continue;
        t.activity=t.activity.plus(t.away);
        for(int j=0;j<4;j++) {
            if (!(t.living&(8u>>j))) continue;
            auto gain=reward(camp+offset(i,j),t.roster[j],i,j,t.activity.bonus(j,won));
            t.earned[j]=gain;
            total+=gain;
        }
        LogPrintf("[CREW] slot=%d acquired=%d hits=%d travel=%.0fm reloads=%d fires_out=%d bonus=%d/%d/%d/%d\n",
                  i+1,t.activity.contacts,t.activity.hits,double(t.activity.distance),t.activity.reloads,
                  t.activity.saves,t.earned[0],t.earned[1],t.earned[2],t.earned[3]);
    }
    finished=true;
    if (total) {
        char message[96];
        std::snprintf(message,sizeof message,"Crew earned %d extra practice points%s",total,
                      NetLanSessionActive() ? "" : "   /   F12 > Campaign");
        OverlayShowToast(message,5500);
    }
}

void draw(const uint8_t* camp) {
    if (!camp || NetLanSessionActive()) {
        ImGui::TextWrapped("Open a single-player campaign to view its tank crews.");
        return;
    }
    if (!g_cfg.individualCrew && !active)
        ImGui::TextWrapped("Crew effects are off.");
    ImGui::TextWrapped("Skill includes native experience, promotions and awards. Stars contribute to composure even when the native award bonus is full.");
    if (!ImGui::BeginTabBar("##platoon")) return;
    for(int i=0;i<4;i++) {
        auto& t=tanks[i];
        Member row[4];
        if (!read(camp,i,row)) continue;
        char title[24];
        std::snprintf(title,sizeof title,"Crew %d",i+1);
        if (!ImGui::BeginTabItem(title)) continue;
        bool inAction=active && t.id && g_stats.inGlide3D;
        Skills s=inAction?t.skill:effective(row);
        if (ImGui::BeginTable("##crew",6,ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_SizingStretchProp)) {
            for(auto label:{"Station","Name","Skill","Practice","Stars","Bonus"}) ImGui::TableSetupColumn(label);
            ImGui::TableHeadersRow();
            for (int j=0;j<4;j++) {
                auto& m=row[j];
                bool absent=m.status==1 || (inAction && !(t.living&(8u>>j)));
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextUnformatted(roles[j]);
                ImGui::TableNextColumn(); ImGui::TextUnformatted(m.name);
                ImGui::TableNextColumn();
                if (absent) ImGui::TextDisabled("Out");
                else ImGui::Text("%s %d",grades[m.level()],m.rating);
                ImGui::TableNextColumn(); ImGui::Text("%d / 50",m.practice);
                ImGui::TableNextColumn(); ImGui::Text("%d / 6",m.honors());
                ImGui::TableNextColumn();
                if (finished && t.earned[j] && m.same(t.roster[j])) ImGui::TextColored({.55f,.9f,.56f,1},"+%d",t.earned[j]);
                else ImGui::TextDisabled("-");
            }
            ImGui::EndTable();
        }
        ImGui::SeparatorText("Crew effects");
        ImGui::Text("Leadership %d/6     Composure %d/6     Fire response %d/3",s.lead,s.morale,s.firefighting());
        ImGui::Text("Base AI reaction %.2f s     Base reload %d%%     Ammo switch %d%%",
                    s.reaction()*.01,s.loadPercent(4,false),s.loadPercent(4,true));
        ImGui::TextWrapped("Higher ratings help the commander acquire contacts, the gunner aim and range, the driver keep formation and the loader switch rounds and fight fires.");
        if (t.id && (active || finished)) {
            ImGui::SeparatorText(finished?"Last action":"Current action");
            ImGui::TextWrapped("%d distinct targets (up to 3), %d main gun hits, %.0f m driven, %d reloads, %d fires put out.",
                         t.activity.contacts,t.activity.hits,double(t.activity.distance),t.activity.reloads,t.activity.saves);
        }
        ImGui::TextWrapped("Survivors can earn up to 3 bonus practice points per mission. New replacements start at most Good on their first deployment.");
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}
} // namespace m1::crew

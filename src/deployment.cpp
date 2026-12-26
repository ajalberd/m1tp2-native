#include "deployment.h"
#include "dynamic_campaign.h"
#include "crew.h"
#include "vehicle_damage.h"
#include "patch.h"
#include "common.h"
#include "campaign_hud.h"
#include "net_lan.h"
#include "campaign_coop.h"
#include "proving_grounds.h"
#include "strongpoint.h"
#include "objectives.h"
#include "resupply.h"
#include "loadout.h"
#include "imgui.h"
#include <windows.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <vector>

namespace m1::deploy {
namespace {
// v1.2 addresses.
constexpr uint32_t kCallCreatePlatoon = 0x40C7CE; // battle file PLATOON: loader
constexpr uint32_t kCreatePlatoon     = 0x41D630;
// Debrief copies the first four friendly vehicles (object order) into the
// slot table at 0x40EFAB, then rebuilds it by slot only when 0x4891D0 is set,
// which single player never does. Take over right after the copy.
constexpr uint32_t kSlotLoop          = 0x40EFCD; // mov eax,[0x486E50]; ends 0x40F0CA
constexpr uint32_t kSlotLoopEnd       = 0x40F0CA;
constexpr uint32_t kPlatoonTable      = 0x4847E0; // 52-byte rows, five units at +8
constexpr uint32_t kResults           = 0x87A590; // CampaignPostBattle result argument
constexpr uint32_t kSlotResults       = 0x87AA14;
constexpr uint32_t kCopyCrewStatus    = 0x429C20; // (campaign, result)
constexpr uint32_t kAddPractice       = 0x429FD0; // (campaign)

unsigned want=15;      // tanks requested for the next battle
unsigned initial=15;   // what a campaign starts with, set by tests
unsigned active=15;    // tanks deployed in the current battle
bool hooked;           // battle file spawns pass through createPlatoon
bool spawned;          // player platoon created this battle
int spawnSlot[4]={0,1,2,3};
int hulls[4]={0,1,2,3}; // tank each crew took into this battle
Keep keep;
bool kept;

bool valid(uint32_t p) { return p>=0x10000 && p<0x80000000; }
uint32_t find(uint32_t id) {
    return id && id!=UINT32_MAX ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id) : 0;
}
bool blueVehicle(uint32_t p,uint32_t& td) {
    if (!valid(p) || mem<int>(p+0x38)!=1) return false;
    td=mem<uint32_t>(p+0x288);
    return valid(td) && (mem<uint32_t>(td+0x30)&0xc000)==0x8000;
}
// Stock debrief takes the first vehicle in object order with each slot.
bool slotTaken() {
    int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        uint32_t td;
        if (blueVehicle(mem<uint32_t>(addr::g_ObjectSlots+4*i),td) && mem<int>(td+0xe8)) return true;
    }
    return false;
}
// Swap the stock racks of the platoon that just spawned for the load picked on the Task force page.
void loadAmmo(int platoon) {
    if (!CampaignIsActive() || (NetLanSessionActive() && !coop::hosting()) || range::active()) return;
    loadout::Load load;
    std::copy_n(g_cfg.ammoLoad, 4, load.n);
    auto group=find(platoon);
    if (!load.valid() || !valid(group) || mem<int>(group+0x38)!=8 || !valid(mem<uint32_t>(group+0x288))) return;
    auto ids=reinterpret_cast<const uint32_t*>(mem<uint32_t>(group+0x288)+0x7c);
    int tanks=0;
    for (int k=0;k<4;k++) {
        uint32_t p=find(ids[k]),td;
        if (!blueVehicle(p,td)) break;
        int racks[loadout::Rounds]={-1,-1,-1,-1};
        for (int i=0;i<6;i++) {
            int kind=mem<int>(td+0x34+4*i)-loadout::firstWeapon;
            if (kind>=0 && kind<loadout::Rounds) racks[kind]=i;
        }
        if (std::count(racks,racks+loadout::Rounds,-1)) continue; // not our Abrams
        for (int r=0;r<loadout::Rounds;r++) mem<int>(td+0x4c+4*racks[r])=load.n[r];
        ++tanks;
    }
    LogPrintf("[LOADOUT] %d tank(s): %d sabot, %d HEAT, %d MPAT, %d STAFF\n",tanks,load.n[0],load.n[1],load.n[2],load.n[3]);
}
bool eligible() {
    return (!NetLanSessionActive() || coop::hosting()) && (CampaignIsActive() || range::automated() || range::lan());
}

using CreateFn=int(__cdecl*)(int,int,int,int,int,int,int,int,int,int,int);
int __cdecl createPlatoon(int pid,int a,int b,int c,int d,int e,int f,int g,int h,int i,int j) {
    if (range::beginSpawn(pid)) {
        int id=reinterpret_cast<CreateFn>(kCreatePlatoon)(pid,a,b,c,d,e,f,g,h,i,j);
        range::endSpawn(id);
        return id;
    }
    bool first=pid==0 && !slotTaken();
    if (first) { // a new battle's player platoon
        reset();
        strongpoint::newBattle();
        objectives::newBattle();
        resupply::newBattle();
    }
    if (pid==resupply::platoon && objectives::planned.sites() && CampaignIsActive() &&
        (!NetLanSessionActive() || coop::hosting())) {
        resupply::beginSpawn();
        int id=reinterpret_cast<CreateFn>(kCreatePlatoon)(pid,a,b,c,d,e,f,g,h,i,j);
        resupply::endSpawn(id);
        return id;
    }
    if (strongpoint::beginSpawn(pid,a,b,f,g)) {
        int id=reinterpret_cast<CreateFn>(kCreatePlatoon)(pid,a,b,c,d,e,f,g,h,i,j);
        strongpoint::endSpawn(id);
        return id;
    }
    // In co-op the lobby has already left the missing tanks out, and every player keeps his.
    const unsigned send=first && CampaignIsActive() && !NetLanSessionActive() && !range::active() ? limit(want,damage::missingTanks()) : want;
    bool mine=first && send!=15 && validMask(send) && eligible();
    if (!mine) {
        int id=reinterpret_cast<CreateFn>(kCreatePlatoon)(pid,a,b,c,d,e,f,g,h,i,j);
        strongpoint::spawned(a,b,id);
        if (first) loadAmmo(id);
        return id;
    }
    int n=order(send,spawnSlot);
    int* units=&mem<int>(kPlatoonTable+52*79+8);
    int third=units[2];
    if (n==3) units[2]=units[0];
    int id=reinterpret_cast<CreateFn>(kCreatePlatoon)(platoonFor(n),a,b,c,d,e,f,g,h,i,j);
    units[2]=third;
    active=send;
    spawned=true;
    auto group=find(id);
    int remapped=0;
    if (valid(group) && mem<int>(group+0x38)==8 && valid(mem<uint32_t>(group+0x288))) {
        auto ids=reinterpret_cast<const uint32_t*>(mem<uint32_t>(group+0x288)+0x7c);
        for (int k=0;k<n;k++) {
            uint32_t td;
            if (!blueVehicle(find(ids[k]),td) || mem<int>(td+0xe8)!=k+1) break;
            mem<int>(td+0xe8)=spawnSlot[k]+1;
            ++remapped;
        }
    }
    LogPrintf("[DEPLOY] Platoon %d: %d of 4 tanks (%s%s%s%s), %d slot(s) mapped\n",platoonFor(n),n,
              send&1?"1":"",send&2?"2":"",send&4?"3":"",send&8?"4":"",remapped);
    if (remapped!=n) LogPrintf("[DEPLOY] Unexpected platoon layout, crew results may be misfiled\n");
    loadAmmo(id);
    return id;
}

void fill(SlotResult* out) {
    // The player's side (0x486E50), as the stock tables use it.
    uint32_t side=mem<uint32_t>(0x486e50)&0xc000;
    if (side!=0x8000 && side!=0x4000) return;
    int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int k=0;k<4;k++) {
        uint32_t p=0,td=0;
        for (int i=0;i<n;i++) {
            uint32_t q=mem<uint32_t>(addr::g_ObjectSlots+4*i);
            if (!valid(q) || mem<int>(q+0x38)!=1) continue;
            uint32_t d=mem<uint32_t>(q+0x288);
            if (valid(d) && (mem<uint32_t>(d+0x30)&0xc000)==side && mem<int>(d+0xe8)==k+1) { p=q; td=d; break; }
        }
        auto& r=out[k];
        if (!p) {
            // Keep the default copied at 0x40EFAB unless this tank stayed behind.
            if (!(active&(1u<<k))) r=absent(k);
            continue;
        }
        r.unit=mem<int>(p+0x74);
        r.callsign=(mem<int>(td+0xc0)&0x3f)*10+mem<int>(td+0x90)+1;
        r.status=(mem<int>(td+0xb4)&0x7f) ? 2 : 1;
        if (!mem<uint8_t>(td+0x30)) r.status=3;
        for (int role=0;role<4;role++) r.dead[role]=mem<int>(td+crew::seat(role))==-1;
        if (int(mem<uint32_t>(p)>>24)==k+1) coop::recordTank(k+1,r.status,r.dead);
    }
}
extern "C" void __cdecl Impl_DeploySlotResults() {
    fill(reinterpret_cast<SlotResult*>(kSlotResults));
    dynamic::captureBattleLosses();
    if (spawned && active!=15) LogPrintf("[DEPLOY] Debrief recorded %d deployed tank(s)\n",count(active));
}
__attribute__((naked)) void Thunk_DeploySlotResults() {
    asm volatile(
        "pushal\n\t"
        "call _Impl_DeploySlotResults\n\t"
        "popal\n\t"
        "pushl $0x40F0CA\n\t"
        "ret\n\t"
        ::: "memory");
}
} // namespace

void install() {
    static_assert(kSlotLoopEnd==0x40F0CA);
    // mov eax,[0x486E50] starting the stock debrief slot check.
    static const uint8_t loop[]={0xa1,0x50,0x6e,0x48,0x00};
    bool okLoop=!std::memcmp(reinterpret_cast<const void*>(kSlotLoop),loop,sizeof loop) &&
                InstallJump(kSlotLoop,reinterpret_cast<void*>(&Thunk_DeploySlotResults));
    bool okSpawn=InstallCallVerified(kCallCreatePlatoon,kCreatePlatoon,reinterpret_cast<void*>(&createPlatoon));
    hooked=okSpawn;
    char text[8]{};
    if (GetEnvironmentVariableA("M1TP2_DEPLOY",text,sizeof text) && validMask(parse(text))) want=initial=parse(text);
    LogPrintf("[DEPLOY] Debrief slots %s, platoon spawn %s, next deployment %u tank(s)\n",
              okLoop?"hooked":"FAILED",okSpawn?"hooked":"FAILED",count(want));
}
bool spawnHooked() { return hooked; }
void request(unsigned mask) { if (validMask(mask)) want=mask; }
unsigned requested() { return want; }
unsigned deployed() { return active; }
void hullsAssigned(const int hull[4]) { std::copy_n(hull,4,hulls); }
int slotOf(int index) {
    if (index<0 || index>=count(active)) return -1;
    return spawnSlot[index];
}
void reset() {
    active=15;
    spawned=kept=false;
    for (int s=0;s<4;s++) spawnSlot[s]=hulls[s]=s;
}
void leave() {
    reset();
    want=initial; // the crews of a battle that never came don't carry over to another campaign
}
void beforePostBattle(uint8_t* campaign) {
    kept=false;
    if (!campaign || !spawned || active==15) return;
    keep.save(campaign,active);
    kept=true;
}
void afterPostBattle(uint8_t* campaign) {
    if (kept && campaign) {
        int n=keep.restore(campaign);
        LogPrintf("[DEPLOY] %d tank(s) stayed behind, records unchanged\n",n);
    }
    kept=false;
    reset();
    // Each deployment is a decision for one battle.
    want=15;
}

void fixture() {
    if (!range::automated() || !spawned || active==15) return;
    char text[8]{};
    std::vector<int> deadSlot;
    if (GetEnvironmentVariableA("M1TP2_DEPLOY_CASUALTY",text,sizeof text) && parse(text)) {
        unsigned hurt=parse(text);
        int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
        for (int i=0;i<n;i++) {
            uint32_t td;
            if (!blueVehicle(mem<uint32_t>(addr::g_ObjectSlots+4*i),td)) continue;
            int s=mem<int>(td+0xe8)-1;
            if (s>=0 && s<4 && (hurt&(1u<<s))) {
                mem<int>(td+crew::seat(crew::Gunner))=-1;
                deadSlot.push_back(s);
            }
        }
    }
    SlotResult table[4];
    std::memset(table,0x55,sizeof table);
    fill(table);
    bool ok=true;
    for (int s=0;s<4;s++) {
        bool in=active&(1u<<s);
        auto& r=table[s];
        auto none=absent(s);
        bool clean=!std::memcmp(&r,&none,sizeof r);
        bool gunnerDown=std::find(deadSlot.begin(),deadSlot.end(),s)!=deadSlot.end();
        bool good=in ? (r.status>=1 && r.status<=3 && r.dead[crew::Gunner]==int(gunnerDown)) : clean;
        LogPrintf("[DEPLOY] Fixture slot %d %s status=%d dead=%d%d%d%d %s\n",s+1,in?"deployed":"behind",
                  r.status,r.dead[0],r.dead[1],r.dead[2],r.dead[3],good?"ok":"WRONG");
        ok=ok && good;
    }
    // Run the native post-battle crew steps on copies of every saved roster.
    SlotResult realTable[4];
    std::memcpy(realTable,reinterpret_cast<void*>(kSlotResults),sizeof realTable);
    std::memcpy(reinterpret_cast<void*>(kSlotResults),table,sizeof table);
    // Battles run from a different working directory. Use the game folder.
    char path[MAX_PATH]{};
    DWORD len=GetModuleFileNameA(nullptr,path,MAX_PATH);
    while (len && path[len-1]!='\\' && path[len-1]!='/') --len;
    std::snprintf(path+len,MAX_PATH-len,"pltrcd.dat");
    FILE* f=std::fopen(path,"rb");
    if (!f) LogPrintf("[DEPLOY] Fixture cannot open %s (errno %d)\n",path,errno);
    int records=0;
    static uint8_t original[0x600], copy[0x600];
    while (f && std::fread(original,0x508,1,f)==1) {
        if (!original[0]) continue;
        std::memcpy(copy,original,sizeof copy);
        Keep k;
        k.save(copy,active);
        reinterpret_cast<void(__cdecl*)(uint8_t*,uint32_t)>(kCopyCrewStatus)(copy,kResults);
        reinterpret_cast<void(__cdecl*)(uint8_t*)>(kAddPractice)(copy);
        k.restore(copy);
        for (int s=0;s<4;s++) {
            if (!(active&(1u<<s))) {
                if (std::memcmp(copy+tankRecord(s),original+tankRecord(s),tankBytes)) {
                    LogPrintf("[DEPLOY] Fixture record %d tank %d changed while behind\n",records+1,s+1);
                    ok=false;
                }
                continue;
            }
            for (int role=0;role<4;role++) {
                int status=copy[crew::offset(s,role)+0x35];
                if (status!=table[s].dead[role]) {
                    LogPrintf("[DEPLOY] Fixture record %d tank %d role %d status %d, expected %d\n",
                              records+1,s+1,role,status,table[s].dead[role]);
                    ok=false;
                }
            }
        }
        ++records;
    }
    if (f) std::fclose(f);
    std::memcpy(reinterpret_cast<void*>(kSlotResults),realTable,sizeof realTable);
    LogPrintf("[DEPLOY] Fixture %s: %d tank(s) deployed, %zu casualty slot(s), %d roster copies\n",
              ok && records ? "PASSED" : "FAILED",count(active),deadSlot.size(),records);
}

void draw() {
    if (!CampaignIsActive() || NetLanSessionActive()) return;
    ImGui::SeparatorText("Next battle deployment");
    if (g_stats.inGlide3D) {
        ImGui::TextDisabled("%d of 4 crews deployed in this battle.",count(active));
        for (int c=0;c<4;c++) if (hulls[c]!=c)
            ImGui::TextDisabled("Crew %d is in tank %d.",c+1,hulls[c]+1);
        return;
    }
    // Preview the tank each crew will take, from the saved repair record.
    damage::Repairs r;
    const bool known=damage::campaignRepairs(r);
    const unsigned missing=known ? damage::missingTanks(r) : 0;
    unsigned mask=limit(want,missing);
    for (int s=0;s<4;s++) {
        bool on=mask&(1u<<s);
        char label[16];
        std::snprintf(label,sizeof label,"Crew %d",s+1);
        if (s) ImGui::SameLine();
        ImGui::BeginDisabled(s==0);
        bool changed=ImGui::Checkbox(label,&on);
        ImGui::EndDisabled();
        if (s==0 && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Your crew always deploys. If your tank needs repairs, you take the best ready tank.");
        if (changed) {
            unsigned next=on ? mask|(1u<<s) : mask&~(1u<<s);
            if (validMask(next)) mask=next;
        }
    }
    want=mask;
    if (missing) ImGui::TextWrapped("%d tank(s) still on the way. To send a crew without one, leave another behind.",count(missing));
    ImGui::TextWrapped(want==15 ? "The whole platoon deploys." :
        "Crews left behind keep their practice and records unchanged. Applies to the next battle only.");
    if (!known) return;
    int worn[4],hull[4];
    for (int s=0;s<4;s++) worn[s]=missing&(1u<<s) ? damage::noTank : damage::hullDamage(r.tank[s]);
    assignHulls(worn,limit(want,missing),hull);
    for (int c=0;c<4;c++) {
        const auto& w=r.tank[hull[c]];
        int steps=std::max({int(w.heat[0]),int(w.heat[1]),int(w.heat[2])});
        char state[48];
        if (steps) std::snprintf(state,sizeof state,"needs repairs, about %d h",steps*12-r.rest[hull[c]]);
        else std::snprintf(state,sizeof state,"ready");
        bool out=want&(1u<<c);
        if (missing&(1u<<hull[c])) { ImGui::TextDisabled("Crew %d: stays, new tank in about %d h",c+1,r.wait[hull[c]]); continue; }
        if (hull[c]!=c) ImGui::Text("Crew %d: %s in tank %d (%s)",c+1,out?"goes out":"stays",hull[c]+1,state);
        else ImGui::TextDisabled("Crew %d: %s in own tank (%s)",c+1,out?"goes out":"stays",state);
    }
}
} // namespace m1::deploy

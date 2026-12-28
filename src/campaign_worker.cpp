#include "threat.h"
#include "campaign_worker.h"
#include "campaign_coop.h"
#include "coop_field.h"
#include "campaign_director.h"
#include "campaign_ui.h"
#include "dynamic_campaign.h"
#include "crew.h"
#include "deployment.h"
#include "proving_grounds.h"
#include "vehicle_damage.h"
#include "campaign_hud.h"
#include "common.h"
#include "net_lan.h"
#include "patch.h"
#include "realistic_sight.h"
#include "resupply.h"
#include <windows.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace m1::campaign_worker {
namespace {
constexpr uint32_t kDialog=0x418430, kConfirm=0x4543e0;
constexpr uint32_t simStarted=0x4810c0, endDeadline=0x4810ec, planner=0x4810f8;
// All v1.2 call sites of the dialog runner and of the yes/no confirm box.
constexpr uint32_t dialogSites[]={0x401344,0x40363c,0x40a134,0x413c9f,0x414576,0x414eb4,0x4154d8,0x4158a2,
    0x41e796,0x421ffc,0x427918,0x42a9b1,0x44a1b1,0x44ae69,0x44cda1,0x44cf67,0x44d33f,0x452151,0x4526e5,
    0x452dbb,0x4531ca,0x453569,0x45455a,0x4571a0};
constexpr uint32_t confirmSites[]={0x44a1fc,0x44a2e0};

struct Step { uint32_t site; int value; };
std::vector<Step> script;
size_t next;
bool on;
bool lan, host, combatSeen;
int debriefs, launches;
char session[9];
HANDLE ready[3][3], done;
int players=2, tank=1;
bool casualty, field, hurts;       // field: play an attack, let Tank 2 break a bunker and take the objective
int fieldStep, damageStep, supportStep;
bool supports, ordered, rejoin, comeback, drives;
bool guns; // practice against infantry with the commander's gun
int practice, practised, rangeStep; // practice ranges played before the campaign battles
uint32_t savedFiles;
int leaveAfter; // seconds until this wingman leaves, once it has come back
int battle, seconds=20;
std::vector<std::string> deploys, casualties, wear, losses, rests, killRed, pickFront;
bool drillRun; // order halted wingmen to move
int dugRun; // the player's platoon in revetments. 1: he drives off, then calls the others. 2: a tank on their flank. 3: Auto Drive
int holdRun; // 1: only shoot up the garrison ahead of a hold, 2: win and take it
int bailAt, bailView=-1; bool bailDead; unsigned bailNext; // presses the real Ctrl+B, optionally with the crew dead
bool started, ending;
unsigned startTick;
volatile LONG progress;    // GetTickCount of the last answer or battle frame
HANDLE mainThread;

// Reports where the game is waiting when the script stops advancing.
DWORD WINAPI watchdog(void*) {
    for (;;) {
        Sleep(1000);
        if (GetTickCount()-DWORD(progress)<25000) continue;
        SuspendThread(mainThread);
        CONTEXT c{};
        c.ContextFlags=CONTEXT_CONTROL|CONTEXT_INTEGER;
        GetThreadContext(mainThread,&c);
        LogPrintf("[AUTOPILOT] Stalled at eip=%08lX esp=%08lX\n",c.Eip,c.Esp);
        char line[512];
        int n=std::snprintf(line,sizeof line,"[AUTOPILOT] Stack code addresses:");
        auto sp=reinterpret_cast<const uint32_t*>(uintptr_t(c.Esp));
        for (int i=0,found=0;i<2048 && found<24;i++) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (!VirtualQuery(sp+i,&mbi,sizeof mbi) || mbi.State!=MEM_COMMIT) break;
            uint32_t v=sp[i];
            if (v>=0x401000 && v<0x467800 && mem<uint8_t>(v-5)==0xe8) {
                n+=std::snprintf(line+n,sizeof line-n," %06X",v-5);
                ++found;
            }
        }
        LogPrintf("%s\n",line);
        ExitProcess(4);
    }
}

std::vector<std::string> list(const char* name) {
    char text[512]{};
    std::vector<std::string> out;
    if (!GetEnvironmentVariableA(name,text,sizeof text)) return out;
    std::string s=text;
    size_t at=0;
    while (at<=s.size()) {
        size_t comma=s.find(',',at);
        out.push_back(s.substr(at,comma==std::string::npos ? std::string::npos : comma-at));
        if (comma==std::string::npos) break;
        at=comma+1;
    }
    return out;
}
std::string pick(const std::vector<std::string>& v) {
    return battle<int(v.size()) ? v[battle] : std::string();
}
[[noreturn]] void fail(const char* why,uint32_t site) {
    LogPrintf("[AUTOPILOT] %s at 0x%06X after %zu step(s), stopping\n",why,site,next);
    ExitProcess(3);
}
void selectDynamicFrontIfRequested();
// Only timing is coordinated outside the game. All assignments and battle
// data go through the stock Waiting Room and the native LAN transport.
// The saved platoon and campaign files. A practice range must leave them alone.
uint32_t saves() {
    uint32_t h=2166136261u;
    for (const char* name:{"pltrcd.dat","m1tp2_dynamic_campaign.bin","m1tp2_theater_state.bin","m1tp2_repairs.bin"}) {
        FILE* f=std::fopen(damage::gameFile(name).c_str(),"rb");
        h=(h^(f?1u:2u))*16777619u;
        if (!f) continue;
        for (int c;(c=std::fgetc(f))!=EOF;) h=(h^unsigned(c))*16777619u;
        std::fclose(f);
    }
    return h;
}
int waitingRoom() {
    constexpr uint32_t site=0x40a134;
    Sleep(5);
    static bool entered;
    if (!entered) {
        entered=true;
        progress=LONG(GetTickCount());
        LogPrintf("[AUTOPILOT] Waiting Room %s\n",session);
    }
    NetLanStatus s;
    NetLanGetStatus(s);
    if (!s.active || s.isHost!=host || s.numPlayers>players) fail("Unexpected LAN session",site);
    // The dialog also runs between briefing and combat, before the stock
    // loop consumes its launch flags. Never press Start on that iteration.
    if (mem<int>(0x46e590) || mem<int>(0x46e594) || debriefs!=launches) return 0;
    if (s.numPlayers!=players) return 0;
    auto owner=reinterpret_cast<uint32_t(__cdecl*)(int,uint32_t)>(0x40b580);
    const uint32_t roster=0x88d1b0;
    const auto leader=s.players[0].dpid;
    if (!s.players[0].isHost || s.players[0].isLocal!=host) fail("Unexpected crew",site);
    if (owner(10,roster)!=leader) return 0;
    for (int i=1;i<players;++i) {
        const auto& p=s.players[i];
        const int k=p.name[4]-'0';
        if (std::strncmp(p.name,"WING",4) || k<2 || k>players) fail("Unexpected wingman",site);
        if (owner(9+k,roster)==p.dpid) continue;
        if (host && reinterpret_cast<int(__cdecl*)(uint32_t,uint32_t)>(0x40b550)(p.dpid,roster)>=0) {
            reinterpret_cast<void(__cdecl*)(uint32_t,int)>(0x40b6f0)(p.dpid,9+k);
            mem<int>(0x46e588)=1;
            reinterpret_cast<void(__cdecl*)()>(0x40b1f0)();
            LogPrintf("[AUTOPILOT] Assigned Tank %d to %08X\n",k,p.dpid);
        }
        return 0;
    }
    if (!host) {
        if (comeback && debriefs==1) {
            progress=LONG(GetTickCount());
            if (!netproto::CanJoinBattle(NetLanGetAdvert())) return 0;
            LogPrintf("[AUTOPILOT] Tank %d asks to come back to the battle\n",tank);
            NetLanRequestSeat(tank);
            comeback=combatSeen=false;
            battle=debriefs=0; // the same battle once more, to the end this time
            leaveAfter=std::exchange(seconds,100000);
            return 0;
        }
        if (WaitForSingleObject(ready[debriefs][tank-2],0)!=WAIT_OBJECT_0) {
            LogPrintf("[AUTOPILOT] Client ready after %d debriefs\n",debriefs);
            SetEvent(ready[debriefs][tank-2]);
            if (debriefs==2) {
                // Stay connected until the host has finished its report.
                while (WaitForSingleObject(done,10)==WAIT_TIMEOUT) { NetLanPump(); progress=LONG(GetTickCount()); }
                LogPrintf("[AUTOPILOT] LAN complete (2 debriefs)\n");
                ExitProcess(0);
            }
        } else progress=LONG(GetTickCount()); // the others may still be fighting
        return 0;
    }
    if (WaitForMultipleObjects(players-1,ready[debriefs],TRUE,0)!=WAIT_OBJECT_0) return 0;
    if (battle!=debriefs) fail("Missing host post-battle",site);
    if (debriefs==2) {
        dynamic::DynamicCampaignStore reloaded{};
        if (practised<2) if (!reloaded.load(damage::gameFile(dynamic::DynamicCampaignStore::kFileName).c_str()) ||
            !reloaded.slots[0].valid || reloaded.slots[0].lastBattles!=2-practised) fail("Strategic reload failed",site);
        LogPrintf("[AUTOPILOT] Reloaded host campaign after two battles, tick=%d\n",reloaded.slots[0].clock.lastTick);
        LogPrintf("[AUTOPILOT] LAN complete (2 debriefs)\n");
        SetEvent(done);
        ExitProcess(0);
    }
    LogPrintf("[AUTOPILOT] Start operation %d, %d players\n",debriefs+1,players);
    ++launches;
    if (practice>practised) savedFiles=saves();
    return 2;
}
int answer(uint32_t site,const char* kind) {
    if (lan && site==0x40a134) return waitingRoom();
    progress=LONG(GetTickCount());
    if (lan) {
        if (site==0x414eb4) {
            std::strcpy(reinterpret_cast<char*>(0x872b94),session);
            std::snprintf(reinterpret_cast<char*>(0x872b9d),9,host?"LEAD":"WING%d",tank);
        }
        if (site==0x4154d8 && !host) {
            auto names=mem<char**>(0x87a558);
            for (int i=0;i<mem<int>(0x87a554) && i<8;++i)
                if (std::strncmp(names[i],session,std::strlen(session))==0) return 10+i;
            return 3; // refresh until this run's host is advertised
        }
        if (site==0x427918) {
            if (!host) ++launches;
            if (launches!=debriefs+1 || launches>2) fail("Unexpected briefing",site);
            started=ending=combatSeen=false;
        } else if (site==0x40363c) {
            if (!combatSeen || launches!=debriefs+1) fail("Debrief without combat",site);
            ++debriefs;
            if (!host) battle=debriefs;
            if (leaveAfter) seconds=std::exchange(leaveAfter,0);
        } else if (site==0x401344 || site==0x42a9b1 || site==0x44ae69 || site==0x44a1fc) {
            return site==0x44ae69 ? 22 : 1;
        }
    } else if (site==0x427918u) selectDynamicFrontIfRequested();
    static const bool map=GetEnvironmentVariableA("M1TP2_CAMPAIGN_MAP",nullptr,0)!=0; // the 1998 map after every battle
    if (map && site==0x40363c) for (uint32_t at : {0x4292D6u,0x4293F0u}) {
        const uint8_t always[]={0xB8,1,0,0,0};
        if (mem<uint8_t>(at)==0xA1) WriteBytes(at,always,sizeof always);
    }
    if (map && site==0x401344 && (next>=script.size() || script[next].site!=site)) return 1;
    if (next<script.size() && script[next].site==site) {
        int v=script[next++].value;
        LogPrintf("[AUTOPILOT] %s 0x%06X -> %d\n",kind,site,v);
        return v;
    }
    fail(next<script.size() ? "Unexpected screen" : "Script finished",site);
}
int __cdecl dialog(void*) {
    return answer(uint32_t(reinterpret_cast<uintptr_t>(__builtin_return_address(0)))-5,"dialog");
}
int __cdecl confirm(int,int,const char* text) {
    LogPrintf("[AUTOPILOT] confirm \"%s\"\n",text?text:"");
    return answer(uint32_t(reinterpret_cast<uintptr_t>(__builtin_return_address(0)))-5,"confirm");
}
void __cdecl skipMovie(const char*,int,int,int) {}
// Text box 0x413310 waits for keys until Enter. Answer with a fixed name.
int __cdecl textEntry(char* text,int,int,int,int,int limit,int,int) {
    progress=LONG(GetTickCount());
    if (text) std::snprintf(text,std::clamp(limit,2,32),"AUTOPILOT");
    LogPrintf("[AUTOPILOT] text 0x%06X -> \"%s\"\n",
              uint32_t(reinterpret_cast<uintptr_t>(__builtin_return_address(0)))-5,text?text:"");
    return 13;
}
void requestDeployment() {
    auto mask=deploy::parse(pick(deploys).c_str());
    deploy::request(deploy::validMask(mask) ? mask : 15);
    LogPrintf("[AUTOPILOT] Battle %d deployment request %u\n",battle+1,deploy::requested());
}
void selectDynamicFrontIfRequested() {
    if (g_cfg.campaignMode!=CAMPAIGN_DYNAMIC) return;
    const int rest=std::atoi(pick(rests).c_str());
    if (rest>0) {
        const int ticks=dynamic::restAndRefit(rest);
        LogPrintf("[AUTOPILOT] Rested %d h, %d tick(s), missing tanks %u\n",rest,ticks,damage::missingTanks());
    }
    auto spec=pick(pickFront);
    if (spec.empty()) return;
    int target=std::atoi(spec.c_str());
    dynamic::DynamicCampaignSlot s{};
    if (!dynamic::current(s) || !s.worldInitialized) return;
    int idx=-1;
    for (int i=0;i<dynamic::kMaxMissions;++i) {
        if (s.missions[i].valid && int(s.missions[i].front)==target) { idx=i; break; }
    }
    if (idx<0) { LogPrintf("[AUTOPILOT] No mission for front %d\n",target); return; }
    DirectorBoardState board{};
    CampaignDirectorGetBoard(board);
    int offer = campaign_ui::matchDirectorOffer(board, s.missions[idx]);
    if (offer >= 0) CampaignDirectorSelectOffer(offer);
    dynamic::selectMission(idx);
    dynamic::ActiveMission am{};
    if (dynamic::commitSelectedMission(&am)) {
        bool ok=CampaignSetPlayerFront(am.front);
        CampaignSyncNativeFronts();
        bool built=CampaignDirectorRebuildForSelectedMission();
        LogPrintf("[AUTOPILOT] Picked front %d mission \"%s\" (relocate=%d rebuild=%d)\n",
                  am.front,am.title,ok?1:0,built?1:0);
        if (rest>0) LogPrintf("[AUTOPILOT] Rest after the commitment: %d tick(s), expected 0\n",dynamic::restAndRefit(12));
    }
}
void roster(const uint8_t* camp,const char* when) {
    if (!camp) return;
    for (int t=0;t<4;t++) {
        char line[256];
        int n=std::snprintf(line,sizeof line,"[AUTOPILOT] %s tank %d:",when,t+1);
        for (int r=0;r<4;r++) {
            crew::Member m;
            std::memcpy(&m,camp+crew::offset(t,r),sizeof m);
            n+=std::snprintf(line+n,sizeof line-n," %.10s(st%d pr%d rt%d)",m.name,m.status,m.practice,m.rating);
        }
        LogPrintf("%s\n",line);
    }
}
template<class F> void blueSlots(F f) {
    int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (p<0x10000 || p>=0x80000000 || mem<int>(p+0x38)!=1) continue;
        auto td=mem<uint32_t>(p+0x288);
        if (td<0x10000 || td>=0x80000000 || (mem<uint32_t>(td+0x30)&0xc000)!=0x8000) continue;
        int slot=mem<int>(td+0xe8);
        if (slot>=1 && slot<=4) f(p,td,slot-1);
    }
}
// One line per vehicle every five seconds, for tools/battle_pace.py.
bool pace;
void checkPace(unsigned t) {
    static unsigned next;
    if (t<100) next=0;
    if (t<next) return;
    next=t+500;
    const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;++i) {
        const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (p<0x10000 || p>=0x80000000 || mem<int>(p+0x38)!=1) continue;
        const auto td=mem<uint32_t>(p+0x288);
        if (td<0x10000 || td>=0x80000000) continue;
        const auto flags=mem<uint32_t>(td+0x30), side=flags&0xc000;
        if (side!=0x8000 && side!=0x4000) continue;
        const bool alive=(flags&0xff)!=0;
        const double x=mem<int>(p+0x40)/256., z=mem<int>(p+0x48)/256.;
        LogPrintf("[PACE] v %u %u %d %d %d %d %.0f %.0f\n",t/100,mem<unsigned>(p),side==0x8000,mem<int>(p+0x17c),
                  mem<int>(p+0x74),alive,x,z);
    }
    LogPrintf("[PACE] t %u objects=%d won=%d\n",t/100,n,mem<int>(0x87aa90));
}
bool hit(const std::string& spec,int slot) { return spec.find(char('1'+slot))!=std::string::npos; }
} // namespace

bool active() { return on; }
bool orders() { return ordered; }
int attack(int from) {
    dynamic::DynamicCampaignSlot s{};
    if ((!field && !supports) || !dynamic::current(s)) return -1;
    // The support check plays an attack, then a hold for the enemy's guns.
    const bool hold=supports && battle==1;
    for (int i=from;i<dynamic::kMaxMissions;++i) if (s.missions[i].valid && (s.missions[i].opKind==2)==hold) return i;
    return -1;
}
int support() {
    if (!supports) return 0;
    dynamic::DynamicCampaignSlot s{};
    if (!dynamic::current(s)) return 0;
    using namespace dynamic::spending;
    return s.economy.commandPoints>=kBarrageCp+kAirCoverCp ? Barrage|AirCover : s.economy.commandPoints>=kBarrageCp ? Barrage : 0;
}
// Artillery and air support across PCs. Every PC lists the batteries and flights it knows and each change of
// their state. In the first battle Tank 2 calls all of them onto an enemy vehicle.
void checkSupport(unsigned ticks) {
    static std::map<uint32_t,int> known;
    static bool aircraft;
    if (ticks<50) { known.clear(); aircraft=false; return; }
    uint32_t target=0;
    std::vector<uint32_t> ready;
    const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (p<0x10000 || p>=0x80000000) continue;
        const int type=mem<int>(p+0x38);
        const auto d=mem<uint32_t>(p+0x288);
        if (d<0x10000 || d>=0x80000000) continue;
        if (type==1 && !target && (mem<uint32_t>(d+0x30)&0xc000)==0x4000 && mem<uint8_t>(d+0x30)) target=p;
        if ((type==9 || type==14) && (mem<uint32_t>(d+0x30)&0xc000)==0x8000 && !std::exchange(aircraft,true))
            LogPrintf("[AUTOPILOT] t=%u Tank %d sees a friendly aircraft\n",ticks,tank);
        if (type!=10 || !(mem<uint32_t>(d+0xc)&0x8000)) continue;
        const int state=mem<int>(d+0x58), kind=mem<int>(d+0x28);
        const auto [it,fresh]=known.try_emplace(mem<uint32_t>(p),state);
        if (fresh || it->second!=state)
            LogPrintf("[AUTOPILOT] t=%u Tank %d knows %s %08X, state %d\n",ticks,tank,kind==1?"battery":"flight",mem<uint32_t>(p),state);
        it->second=state;
        if (state==1) ready.push_back(p);
    }
    if (tank!=2 || battle || supportStep || ticks<600 || !target || ready.empty()) return;
    supportStep=1;
    using Post=void(__cdecl*)(uint32_t,int,int,int,int,int,int,int);
    for (auto p:ready) {
        LogPrintf("[AUTOPILOT] t=%u Tank 2 calls %08X\n",ticks,mem<uint32_t>(p));
        reinterpret_cast<Post>(0x457740)(mem<uint32_t>(p),0x39,1,mem<int>(target+0x40),mem<int>(target+0x48),0,0,0);
    }
}
// Fires, wear and hits across PCs. Tank 2 is worn and on fire, a red vehicle on the host burns until
// its crew leaves, and each side puts one round into a vehicle the other owns. In the second battle the
// last wingman's crew abandons its tank.
void checkDamage(unsigned ticks) {
    if (damageStep>=2 || !combatSeen) return;
    if (battle==1) { // the last wingman loses its tank
        if (tank!=players || ticks<200) return;
        damageStep=2;
        blueSlots([](uint32_t p,uint32_t,int slot) { if (slot==tank-1) damage::testFire(p,damage::Fire::Evacuate); });
        return;
    }
    auto red=[](int skip) {
        const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
        for (int i=0;i<n;i++) {
            const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
            if (p<0x10000 || p>=0x80000000 || mem<int>(p+0x38)!=1 || mem<uint32_t>(p)>>24!=1) continue;
            const auto td=mem<uint32_t>(p+0x288);
            if (td<0x10000 || td>=0x80000000 || (mem<uint32_t>(td+0x30)&0xc000)!=0x4000 || !mem<uint8_t>(td+0x30)) continue;
            if (skip--<=0) return p;
        }
        return 0u;
    };
    auto shoot=[](uint32_t p,int weapon) {
        using Apply=void(__cdecl*)(uint32_t,uint32_t,int,int,int,int,int,int);
        LogPrintf("[AUTOPILOT] Tank %d hits %08X\n",tank,mem<uint32_t>(p));
        reinterpret_cast<Apply>(0x408fc0)(mem<uint32_t>(p),0,weapon,300,200,40,800*256,7);
    };
    bool all=false; // the last wingman has taken over
    blueSlots([&](uint32_t p,uint32_t,int slot) { all|=slot==players-1 && int(mem<uint32_t>(p)>>24)==players; });
    if (!all) return;
    if (damageStep==0 && ticks>=300) {
        damageStep=1;
        if (host) { if (auto p=red(0)) damage::testFire(p,damage::Fire::Evacuate); }
        else if (tank==2) blueSlots([](uint32_t p,uint32_t,int slot) {
            if (slot!=1) return;
            damage::testWear(p,2);
            damage::testWear(p,2);
            damage::testFire(p,damage::Fire::Contained);
        });
    } else if (damageStep==1 && ticks>=400) {
        damageStep=2;
        if (host) blueSlots([&](uint32_t p,uint32_t,int slot) { if (slot==players-1) shoot(p,43); });
        else if (tank==2) for (int i=1;i<6;++i) if (auto p=red(i)) shoot(p,22);
    }
}
// W three times, S once, then N to halt. The tank must leave its waypoints, move off and stop again.
void checkDrive(unsigned ticks) {
    static int step;
    static int x,z;
    if (ticks<50) { step=0; return; }
    const auto p=reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(mem<uint32_t>(addr::g_PlayerVehicleId));
    if (!p || (lan && !combatSeen) || step>=8) return;
    auto press=[](SDL_Scancode code,SDL_Keycode sym) {
        SDL_Event key{};
        key.type=SDL_EVENT_KEY_DOWN;
        key.key.scancode=code; key.key.key=sym; key.key.down=true;
        SDL_PushEvent(&key);
        key.type=SDL_EVENT_KEY_UP; key.key.down=false;
        SDL_PushEvent(&key);
    };
    auto moved=[&] { return std::hypot(float(mem<int>(p+0x40)-x),float(mem<int>(p+0x48)-z))/256; };
    auto throttle=[&] { return mem<int>(mem<uint32_t>(p+0x288)+0x14); }; // 0 stop, 1 to 3 forward, 4 reverse
    auto mark=[&] { x=mem<int>(p+0x40); z=mem<int>(p+0x48); };
    if (step<3 && ticks>=300u+40*step) {
        if (!step) { mark(); reinterpret_cast<void(__cdecl*)(int)>(0x437f30)(0); } // from the map to the tank
        ++step;
        press(SDL_SCANCODE_W,SDLK_W);
    }
    else if (step==3 && ticks>=1300) {
        LogPrintf("[AUTOPILOT] Tank %d drove %.0f m, state %02X, throttle %d\n",tank,moved(),mem<int>(p+0x294),throttle());
        ++step;
    } else if (step>=4 && step<7 && ticks>=1300u+40*(step-3)) {
        if (step==4) press(SDL_SCANCODE_S,SDLK_S);
        if (step==6) {
            LogPrintf("[AUTOPILOT] Tank %d slowed to throttle %d\n",tank,throttle());
            press(SDL_SCANCODE_N,SDLK_N);
        }
        ++step;
    }
    else if (step==7) {
        if (ticks<2650) { mark(); return; } // full speed needs 11 s to brake
        if (ticks<2750) return;
        LogPrintf("[AUTOPILOT] Tank %d stopped, %.1f m in 1 s, throttle %d\n",tank,moved(),throttle());
        ++step;
    }
}
// The ammunition truck across PCs. Tank 2 has fired everything and calls it once the main objective is taken.
// The truck starts close by, so that it arrives within the test.
int mainGun(uint32_t td) {
    int sum=0;
    for (int i=0;i<6;++i) if (const int kind=mem<int>(td+0x34+4*i); kind>=22 && kind<=25) sum+=std::max(0,mem<int>(td+0x4c+4*i));
    return sum;
}
void checkOrders(unsigned ticks) {
    static int step,shown;
    if (ticks<50) { step=shown=0; return; }
    if (!combatSeen) return;
    if (!step && ticks>=100) {
        step=1;
        blueSlots([](uint32_t p,uint32_t td,int slot) {
            int n[4]{};
            for (int i=0;i<6;++i) if (const int kind=mem<int>(td+0x34+4*i)-22; kind>=0 && kind<4) n[kind]=mem<int>(td+0x4c+4*i);
            LogPrintf("[AUTOPILOT] Tank %d knows tank %d with %d %d %d %d\n",tank,slot+1,n[0],n[1],n[2],n[3]);
            if (tank==2 && slot==1) for (int i=0;i<6;++i)
                if (const int kind=mem<int>(td+0x34+4*i); kind>=22 && kind<=25) mem<int>(td+0x4c+4*i)=0;
        });
    }
    const auto truck=resupply::status();
    if (tank==2 && step==1 && ticks>=300 && objectives::now.banked && truck.state==1) {
        step=2;
        LogPrintf("[AUTOPILOT] Tank 2 calls the ammo truck\n");
        resupply::request();
    }
    if (host && step==1 && truck.state==2) {
        step=2;
        const auto p=reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(truck.truck);
        blueSlots([&](uint32_t q,uint32_t,int slot) {
            if (slot!=1 || !p) return;
            for (int k:{0x40,0x48}) {
                const int gap=mem<int>(p+k)-mem<int>(q+k);
                mem<int>(p+k)=mem<int>(p+k+0x4c)=mem<int>(q+k)+gap/10;
            }
        });
    }
    blueSlots([&](uint32_t,uint32_t td,int slot) {
        if (slot!=1 || step<2) return;
        const int n=mainGun(td);
        if (n!=std::exchange(shown,n)) LogPrintf("[AUTOPILOT] t=%u Tank %d sees Tank 2 with %d rounds\n",ticks,tank,n);
    });
}
// The practice range: hits while the targets are protected, then live ones, from the host and from Tank 2.
// Clicks into the gunner's sight for the turret and out of it again. The mouse lock must follow.
void checkMouse(unsigned ticks) {
    static int step;
    if (ticks<50) { step=0; return; }
    if (step>=6 || ticks<760u+20*step) return; // left down, left up, look, right down, right up, look
    int w=0,h=0;
    SDL_Window* win=nullptr;
    if (auto** all=SDL_GetWindows(nullptr)) { win=all[0]; SDL_free(all); }
    if (!win) return;
    SDL_GetWindowSize(win,&w,&h);
    if (!step) mem<uint32_t>(addr::g_AppActive)=1; // the test window is hidden and never has the focus
    if (step%3<2) {
        const bool down=step%3==0;
        SDL_Event e{};
        e.type=down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        e.button.windowID=SDL_GetWindowID(win); e.button.button=step>=3 ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
        e.button.down=down; e.button.x=w/2.f; e.button.y=h/2.f;
        SDL_PushEvent(&e);
    }
    else LogPrintf("[AUTOPILOT] Mouse step %d, turret control %d, locked %d, view %d, active %d\n",step/3+1,mem<int>(addr::g_GunnerMouseActive),
                   (SDL_GetWindowFlags(win)&SDL_WINDOW_MOUSE_GRABBED)!=0,mem<int>(addr::g_CurrentView),mem<int>(addr::g_AppActive));
    ++step;
}
// Infantry and scouts in the open. The players stay in the gunner's sight and their commanders have to deal with them.
void checkGun(unsigned ticks) {
    if (ticks<50) { rangeStep=0; return; }
    if (!combatSeen || ticks<unsigned(400+800*rangeStep) || rangeStep>=6) return;
    reinterpret_cast<void(__cdecl*)(int)>(0x437f30)(3);
    if (tank==2 && rangeStep<3) { // its commander stays up, then goes down, then decides for himself
        SDL_Event key{};
        key.type=SDL_EVENT_KEY_DOWN;
        key.key.scancode=SDL_SCANCODE_J; key.key.key=SDLK_J; key.key.down=true;
        SDL_PushEvent(&key);
    }
    int foot=0,cars=0;
    const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (p<0x10000 || p>=0x80000000 || (mem<int>(p+0x38)!=1 && mem<int>(p+0x38)!=13)) continue;
        const auto td=mem<uint32_t>(p+0x288);
        if (td>=0x10000 && td<0x80000000 && (mem<uint32_t>(td+0x30)&0xc000)==0x4000 && mem<uint8_t>(td+0x30))
            ++(mem<int>(p+0x38)==13 ? foot : cars);
    }
    blueSlots([&](uint32_t,uint32_t td,int slot) {
        if (!slot) LogPrintf("[AUTOPILOT] Gun check %d, on Tank %d: %d man/men, %d scout(s), Tank 1 has %d rounds\n",rangeStep+1,tank,foot,cars,mem<int>(td+0x130));
    });
    ++rangeStep;
}
void checkRange(unsigned ticks) {
    if (!range::lan()) return;
    if (guns) { checkGun(ticks); return; }
    if (ticks<50) { rangeStep=0; checkMouse(ticks); return; }
    if (combatSeen && tank==1) checkMouse(ticks);
    if (!combatSeen) return;
    auto reds=[](auto visit) {
        const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
        for (int i=0;i<n;i++) {
            const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
            if (p<0x10000 || p>=0x80000000 || mem<int>(p+0x38)!=1) continue;
            const auto td=mem<uint32_t>(p+0x288);
            if (td>=0x10000 && td<0x80000000 && (mem<uint32_t>(td+0x30)&0xc000)==0x4000 && mem<uint8_t>(td+0x30)) visit(p);
        }
    };
    auto shoot=[&](int rounds) {
        using Apply=void(__cdecl*)(uint32_t,uint32_t,int,int,int,int,int,int);
        std::vector<uint32_t> ids;
        reds([&](uint32_t p) { ids.push_back(mem<uint32_t>(p)); });
        if (ids.size()) { reinterpret_cast<void(__cdecl*)(int)>(0x437f30)(3); for (auto id:ids) TcSpotterWatch(int(id)); } // from the gunner's sight
        for (auto id:ids) for (int i=0;i<rounds;++i) reinterpret_cast<Apply>(0x408fc0)(id,uint32_t(tank)<<24|0xffff,22,300,200,40,800*256,7);
        for (const auto& s:bunker::sites) if (!s.friendly && !s.destroyed() && !host) coop::reportHit(s.id,23);
        LogPrintf("[AUTOPILOT] Tank %d hits %d target(s)\n",tank,int(ids.size()));
    };
    if (rangeStep==0 && ticks>=700) {
        rangeStep=1;
        int count=0;
        reds([&](uint32_t) { ++count; });
        LogPrintf("[AUTOPILOT] Tank %d sees %d target(s), %d bunker(s), %d work(s)\n",tank,count,int(bunker::sites.size()),
                  int(fieldworks::active.size()-std::min(fieldworks::fromMap,fieldworks::active.size())));
        if (tank<=2) shoot(1);
    } else if (rangeStep==1 && ticks>=900) {
        rangeStep=2;
        if (host) { // a hit on a wingman's tank, which is protected
            using Apply=void(__cdecl*)(uint32_t,uint32_t,int,int,int,int,int,int);
            blueSlots([&](uint32_t p,uint32_t,int slot) {
                if (slot==players-1) reinterpret_cast<Apply>(0x408fc0)(mem<uint32_t>(p),0,43,300,200,40,800*256,7);
            });
            range::testLive();
        }
    } else if (rangeStep==2 && ticks>=1200) {
        rangeStep=3;
        if (tank==2) shoot(4);
    } else if (rangeStep==3 && ticks>=1500) {
        rangeStep=4;
        int count=0,alive=0;
        reds([&](uint32_t) { ++count; });
        for (const auto& s:bunker::sites) alive+=!s.destroyed();
        blueSlots([&](uint32_t,uint32_t td,int) { alive+=100*!!mem<uint8_t>(td+0x30); });
        LogPrintf("[AUTOPILOT] Tank %d sees %d target(s) left, %d bunker(s), %d tank(s) of ours\n",tank,count,alive%100,alive/100);
    }
}
void checkField(unsigned ticks) {
    if (!host && tank==2 && fieldStep<8 && ticks>=300u+100*fieldStep) {
        ++fieldStep;
        for (const auto& s:bunker::sites) if (!s.friendly) {
            if (s.destroyed()) { LogPrintf("[AUTOPILOT] Tank 2 broke bunker %08X\n",s.id); fieldStep=8; }
            else coop::reportHit(s.id,23);
            break;
        }
    }
    if (host && !fieldStep && ticks>=900) {
        fieldStep=1;
        int gone=0;
        const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
        for (int i=0;i<n;i++) {
            const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
            if (p<0x10000 || p>=0x80000000 || mem<int>(p+0x38)!=1) continue;
            const auto td=mem<uint32_t>(p+0x288);
            const int slot=mem<int>(p+0x17c);
            if (td<0x10000 || td>=0x80000000 || (mem<uint32_t>(td+0x30)&0xc000)!=0x4000 || slot>=objectives::callsign) continue;
            mem<uint8_t>(td+0x30)=0;
            ++gone;
        }
        LogPrintf("[AUTOPILOT] Removed the main force, %d vehicle(s)\n",gone);
    }
    static bool told;
    if (!objectives::now.banked) told=false;
    else if (!std::exchange(told,true)) LogPrintf("[AUTOPILOT] Tank %d sees the main objective taken\n",tank);
}

// A hold with a garrison ahead of it. Half of the garrison dies first, and that has to count.
// The full run then breaks the attack, finishes the garrison and puts a tank on the site.
void checkHold(unsigned ticks) {
    static int step;
    if (ticks<300) step=0;
    if (!holdRun || !objectives::planned.hold || step>=(holdRun==1 ? 1 : 4) || ticks<600u+500u*step) return;
    const auto& site=objectives::planned.goals[1];
    int hit=0;
    bool spared=false;
    const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (p<0x10000 || p>=0x80000000 || mem<int>(p+0x38)!=1) continue;
        const auto td=mem<uint32_t>(p+0x288);
        if (td<0x10000 || td>=0x80000000 || !(mem<uint32_t>(td+0x30)&0xff)) continue;
        const bool blue=(mem<uint32_t>(td+0x30)&0xc000)==0x8000, guard=!blue && mem<int>(p+0x17c)>=objectives::callsign;
        if (step==3) {
            if (!blue || hit || mem<unsigned>(p)==mem<unsigned>(addr::g_PlayerVehicleId)) continue;
            mem<int>(p+0x40)=site.gx*25600; mem<int>(p+0x48)=site.gz*25600;
            ++hit;
            continue;
        }
        if (blue || guard!=(step!=1) || (step==0 && hit*2>=objectives::now.garrison)) continue;
        // One attacker stays alive far from the line, so that the battle does not end by itself.
        const auto& line=objectives::planned.goals[0];
        if (step==1 && !spared && std::hypot(mem<int>(p+0x40)/25600.-line.gx,mem<int>(p+0x48)/25600.-line.gz)>15) { spared=true; continue; }
        mem<uint8_t>(td+0x30)=0;
        ++hit;
    }
    LogPrintf("[AUTOPILOT] Hold step %d: %d vehicle(s), garrison %d/%d, banked %d, done %d%d\n",step,hit,objectives::now.hit,
              objectives::now.garrison,objectives::now.banked,objectives::now.done[0],objectives::now.done[1]);
    ++step;
}

void checkDug(unsigned ticks) {
    static unsigned next;
    static int step, x[4], z[4];
    static uint32_t raider;
    if (ticks<300) { step=0; next=300; raider=0; return; }
    const auto me=reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(mem<uint32_t>(addr::g_PlayerVehicleId));
    if (!me) return;
    const auto press=[&](SDL_Scancode code,SDL_Keycode sym,SDL_Keymod mod=SDL_KMOD_NONE) {
        SDL_Event key{};
        key.type=SDL_EVENT_KEY_DOWN; key.key.scancode=code; key.key.key=sym; key.key.mod=mod; key.key.down=true;
        SDL_PushEvent(&key);
        key.type=SDL_EVENT_KEY_UP; key.key.down=false;
        SDL_PushEvent(&key);
    };
    if (ticks>=next) {
        blueSlots([&](uint32_t p,uint32_t,int slot) {
            if (slot<0 || slot>3) return;
            if (next==300) { x[slot]=mem<int>(p+0x40); z[slot]=mem<int>(p+0x48); }
            LogPrintf("[DUG] %u s tank %d moved %.0f m heading %.0f %s\n",ticks/100,slot+1,
                      std::hypot(double(mem<int>(p+0x40)-x[slot]),double(mem<int>(p+0x48)-z[slot]))/256,
                      mem<uint32_t>(p+0x4c)*360./4294967296.,strongpoint::dugIn(mem<uint32_t>(p)) ? "dug in" : strongpoint::held(mem<uint32_t>(p)) ? "backed out" : "free");
        });
        next+=400;
    }
    if (step==0) { reinterpret_cast<void(__cdecl*)(int)>(0x437f30)(0); ++step; } // from the map to the tank
    if (step==1 && ticks>=500) {
        if (dugRun==1) press(SDL_SCANCODE_W,SDLK_W);
        if (dugRun>=3) press(SDL_SCANCODE_A,SDLK_A);
        ++step;
    }
    if (step==2 && ticks>=2500) {
        if (dugRun==1) reinterpret_cast<void(__cdecl*)(uint32_t,int,int,int)>(0x4195a0)(mem<uint32_t>(me),0x36,mem<int>(me+0x40),mem<int>(me+0x48)+500*256);
        ++step;
    }
    // Rounds at the player from 1500 m: mode 3 a miss from the front, then a hit. Mode 4 a miss from the side.
    static unsigned round;
    if (ticks<1200) round=0;
    if ((dugRun==3 && round<2 && ticks>=1200+1300*round) || (dugRun==4 && !round && ticks>=1200)) {
        const double a=mem<uint32_t>(me+0x4c)*6.28318530718/4294967296.;
        const float fx=float(-std::sin(a)),fz=float(-std::cos(a)),x0=mem<int>(me+0x40)/256.f,z0=mem<int>(me+0x48)/256.f;
        const bool side=dugRun==4;
        threat::hear(mem<uint32_t>(me),0,0,x0+1500*(side ? -fz : fx),z0+1500*(side ? fx : fz),round==1);
        LogPrintf("[DUG] %u s %s\n",ticks/100,side ? "a miss from the side" : round ? "a hit from the front" : "a miss from the front");
        ++round;
    }
    // Keeps an enemy tank 300 m to the side of the platoon.
    if (dugRun==2 && ticks>=1200) {
        if (!raider) {
            const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
            for (int i=0;i<n && !raider;i++) {
                const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
                if (p<0x10000 || p>=0x80000000 || mem<int>(p+0x38)!=1 || mem<int>(p+0x74)<27 || mem<int>(p+0x74)>35) continue;
                const auto td=mem<uint32_t>(p+0x288);
                if ((mem<uint32_t>(td+0x30)&0xc000)==0x4000 && mem<uint8_t>(td+0x30)) raider=mem<uint32_t>(p);
            }
            LogPrintf("[DUG] raider %08X\n",raider);
        }
        if (const auto p=reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(raider); p && ticks<4500) {
            const double a=mem<uint32_t>(me+0x4c)*6.28318530718/4294967296.;
            static int rx,rz;
            if (ticks<1220 || !rx) { rx=mem<int>(me+0x40)+int(std::cos(a)*300*256); rz=mem<int>(me+0x48)-int(std::sin(a)*300*256); }
            mem<int>(p+0x40)=rx; mem<int>(p+0x48)=rz;
        }
    }
}

// Halt the wingmen as a player does, then give each a battle drill 300 m away.
void checkDrill(unsigned ticks) {
    static int step;
    static int fromX[4],fromZ[4];
    if (ticks<300) step=0;
    if (!drillRun || step>3 || ticks<400u+(step==3 ? 3400u : step==2 ? 420u : 400u*step)) return;
    using Order=void(__cdecl*)(unsigned,int,int,unsigned,int,int,int,int);
    blueSlots([&](uint32_t p,uint32_t,int slot) {
        if (slot<0 || slot>3 || mem<unsigned>(p)==mem<unsigned>(addr::g_PlayerVehicleId)) return;
        const auto id=mem<unsigned>(p);
        const int px=mem<int>(p+0x40), pz=mem<int>(p+0x48);
        if (step==0) {
            reinterpret_cast<Order>(0x457740)(id,0x4b,0,mem<unsigned>(p+0x4c),0,0,0,0);
            reinterpret_cast<void(__cdecl*)(unsigned,int,int,int)>(0x419630)(id,3,px,pz); // S
        }
        if (step==1) {
            fromX[slot]=px; fromZ[slot]=pz;
            LogPrintf("[AUTOPILOT] Drill for tank %d, speed order %d\n",slot+1,mem<int>(p+0x3d0));
            reinterpret_cast<void(__cdecl*)(unsigned,int,int,int)>(0x4195a0)(id,0x36,px,pz+300*256);
        }
        if (step==2 && slot==3) mem<int>(p+0x3d0)=3; // as the stock game leaves it, to compare
        if (step==3) LogPrintf("[AUTOPILOT] Tank %d moved %.0f m on the drill, speed order %d\n",slot+1,
                               std::hypot(double(px-fromX[slot]),double(pz-fromZ[slot]))/256,mem<int>(p+0x3d0));
    });
    ++step;
}

bool wanted() {
    return GetFileAttributesA(".campaign-worker")!=INVALID_FILE_ATTRIBUTES &&
           GetEnvironmentVariableA("M1TP2_CAMPAIGN_SCRIPT",nullptr,0);
}

void install() {
    char text[1024]{};
    if (!wanted() || !GetEnvironmentVariableA("M1TP2_CAMPAIGN_SCRIPT",text,sizeof text)) return;
    for (const char* c=text;*c;) {
        char* end;
        uint32_t site=std::strtoul(c,&end,16);
        if (*end!=':') ExitProcess(2);
        int value=std::strtol(end+1,&end,10);
        script.push_back({site,value});
        c=*end==',' ? end+1 : end;
        if (*end && *end!=',') ExitProcess(2);
    }
    bool ok=true;
    for (auto s:dialogSites) ok&=InstallCallVerified(s,kDialog,reinterpret_cast<void*>(&dialog));
    for (auto s:confirmSites) ok&=InstallCallVerified(s,kConfirm,reinterpret_cast<void*>(&confirm));
    for (uint32_t s:{0x40399fu,0x40b289u,0x42b1b7u,0x44bd4bu,0x44be2fu,0x453093u})
        ok&=InstallCallVerified(s,0x413310,reinterpret_cast<void*>(&textEntry));
    // Every v1.2 call to the Smacker player.
    int movies=0;
    for (uint32_t a:{0x40351fu,0x40370au,0x413da4u,0x4277e4u,0x427978u,0x42a7a2u,0x4344fbu,0x43450eu,
                     0x434521u,0x452751u,0x452e22u})
        movies+=InstallCallVerified(a,addr::PlaySmacker,reinterpret_cast<void*>(&skipMovie));
    if (!ok) { LogPrintf("[AUTOPILOT] Incompatible menu sites\n"); ExitProcess(2); }
    deploys=list("M1TP2_CAMPAIGN_DEPLOY");
    casualties=list("M1TP2_CAMPAIGN_CASUALTY");
    wear=list("M1TP2_CAMPAIGN_WEAR");
    rests=list("M1TP2_CAMPAIGN_REST");
    losses=list("M1TP2_CAMPAIGN_LOSE");
    killRed=list("M1TP2_CAMPAIGN_KILL_RED");
    pickFront=list("M1TP2_CAMPAIGN_PICK_FRONT");
    drives=GetEnvironmentVariableA("M1TP2_CAMPAIGN_DRIVE",text,sizeof text)!=0;
    if (GetEnvironmentVariableA("M1TP2_CAMPAIGN_LAN",text,sizeof text)) {
        lan=true;
        host=std::strcmp(text,"host")==0;
        if (!host && std::strcmp(text,"client")) ExitProcess(2);
        if (!GetEnvironmentVariableA("M1TP2_CAMPAIGN_PORT",text,sizeof text)) ExitProcess(2);
        int port=std::atoi(text);
        if (port<1024 || port>65535) ExitProcess(2);
        g_cfg.lanMultiplayer=true;
        g_cfg.netPort=port;
        g_cfg.netJoinAddress[0]=0;
        std::snprintf(session,sizeof session,"RC%d",port);
        if (GetEnvironmentVariableA("M1TP2_LAN_PLAYERS",text,sizeof text)) players=std::atoi(text);
        if (GetEnvironmentVariableA("M1TP2_LAN_TANK",text,sizeof text)) tank=std::atoi(text);
        if (players<2 || players>4 || tank<1 || tank>players || host!=(tank==1)) ExitProcess(2);
        casualty=GetEnvironmentVariableA("M1TP2_LAN_CASUALTY",text,sizeof text)!=0;
        hurts=GetEnvironmentVariableA("M1TP2_LAN_DAMAGE",text,sizeof text)!=0;
        field=GetEnvironmentVariableA("M1TP2_LAN_FIELD",text,sizeof text)!=0;
        comeback=GetEnvironmentVariableA("M1TP2_LAN_COMEBACK",text,sizeof text)!=0;
        rejoin=GetEnvironmentVariableA("M1TP2_LAN_REJOIN",text,sizeof text)!=0;
        ordered=GetEnvironmentVariableA("M1TP2_LAN_ORDERS",text,sizeof text)!=0;
        practice=GetEnvironmentVariableA("M1TP2_LAN_RANGE",text,sizeof text) ? std::atoi(text) : 0;
        field|=ordered;
        guns=GetEnvironmentVariableA("M1TP2_LAN_GUNS",text,sizeof text)!=0;
        supports=GetEnvironmentVariableA("M1TP2_LAN_SUPPORT",text,sizeof text)!=0;
        for (int i=0;i<3;++i) for (int k=0;k<players-1;++k) {
            std::snprintf(text,sizeof text,"Local\\M1TP2-%s-%d-%d",session,i,k);
            ready[i][k]=CreateEventA(nullptr,TRUE,FALSE,text);
            if (!ready[i][k]) ExitProcess(2);
        }
        std::snprintf(text,sizeof text,"Local\\M1TP2-%s-done",session);
        done=CreateEventA(nullptr,TRUE,FALSE,text);
        if (!done) ExitProcess(2);
    }
    if (GetEnvironmentVariableA("M1TP2_CAMPAIGN_SECONDS",text,sizeof text)) seconds=std::clamp(std::atoi(text),5,1500);
    pace=GetEnvironmentVariableA("M1TP2_CAMPAIGN_PACE",text,sizeof text)!=0;
    drillRun=GetEnvironmentVariableA("M1TP2_CAMPAIGN_DRILL",text,sizeof text)!=0;
    if (GetEnvironmentVariableA("M1TP2_CAMPAIGN_DUG",text,sizeof text)) dugRun=std::atoi(text);
    if (GetEnvironmentVariableA("M1TP2_CAMPAIGN_HOLD",text,sizeof text)) holdRun=std::atoi(text);
    if (GetEnvironmentVariableA("M1TP2_CAMPAIGN_BAIL",text,sizeof text)) {
        bailAt=std::max(1,std::atoi(text));
        bailDead=std::strchr(text,'d')!=nullptr;
        if (const char* v=std::strchr(text,'v')) bailView=std::atoi(v+1); // from this view
    }
    g_cfg.fullscreen=g_cfg.vsync=false;
    g_cfg.skipIntro=g_cfg.disableJoystick=true;
    g_cfg.windowWidth=1280; g_cfg.windowHeight=720; g_cfg.msaaSamples=0;
    g_cfg.interactiveOpsBoard=GetEnvironmentVariableA("M1TP2_CAPTURE_BOARD",text,sizeof text) && text[0]=='1';
    if (GetEnvironmentVariableA("M1TP2_CAMPAIGN_DYNAMIC",text,sizeof text) && text[0]=='1')
        g_cfg.campaignMode=CAMPAIGN_DYNAMIC;
    on=true;
    progress=LONG(GetTickCount());
    DuplicateHandle(GetCurrentProcess(),GetCurrentThread(),GetCurrentProcess(),&mainThread,0,FALSE,DUPLICATE_SAME_ACCESS);
    CreateThread(nullptr,0,watchdog,nullptr,0,nullptr);
    requestDeployment();
    LogPrintf("[AUTOPILOT] %zu scripted answers, %d movie sites skipped, %d s battles\n",script.size(),movies,seconds);
}

void frame() {
    if (!on) return;
    if (!g_stats.inGlide3D || !mem<int>(simStarted)) { started=ending=false; return; }
    progress=LONG(GetTickCount());
    if (ending) return;
    auto& plan=mem<int>(planner);
    if (plan) {
        if (plan==1 && mem<unsigned>(addr::g_PlayerVehicleId)) {
            reinterpret_cast<void(__cdecl*)()>(0x431140)(); // release planner buttons
            mem<int>(0x46ee34)=plan=0;
            reinterpret_cast<void(__cdecl*)(int)>(0x437f30)(8);
        }
        return;
    }
    unsigned now=mem<unsigned>(addr::g_GameTicks);
    if (!started) {
        started=true;
        startTick=now;
        if (rejoin && !launches) launches=1; // straight into the battle, no briefing
        fieldStep=damageStep=supportStep=0;
        roster(CampaignRoster(),"Start");
        blueSlots([](uint32_t p,uint32_t,int slot) {
            LogPrintf("[AUTOPILOT] Battle %d spawned tank slot %d id=%u\n",battle+1,slot+1,mem<unsigned>(p));
        });
    }
    if (lan && !combatSeen) {
        const unsigned player=mem<unsigned>(addr::g_PlayerVehicleId);
        blueSlots([&](uint32_t p,uint32_t,int slot) {
            if (!player || mem<unsigned>(p)!=player) return;
            LogPrintf("[AUTOPILOT] Operation %d controlling Tank %d id=%u machine=%u after %u ticks\n",
                      launches,slot+1,player,mem<unsigned>(addr::g_LocalMachineId),now-startTick);
            if (slot!=tank-1 || int(player>>24)!=tank) fail("Wrong player tank",0x40fe20);
            combatSeen=true;
            if (casualty && tank==2 && launches==1) {
                auto td=mem<uint32_t>(p+0x288);
                mem<int>(td+crew::seat(crew::Gunner))=-1;
                mem<int>(p+0x14c)=0;
                LogPrintf("[AUTOPILOT] Tank 2 client gunner casualty injected\n");
            }
        });
    }
    checkHold(now-startTick);
    checkDrill(now-startTick);
    if (bailAt && now-startTick>=unsigned(bailAt)*100 && now>=bailNext) {
        static int press;
        const unsigned player=mem<unsigned>(addr::g_PlayerVehicleId);
        blueSlots([&](uint32_t p,uint32_t td,int slot) {
            if (mem<unsigned>(p)!=player) return;
            if (bailDead && press%3==0) for (int j=0;j<4;++j) mem<int>(td+0x20+4*j)=-1;
            LogPrintf("[AUTOPILOT] Bail step %d in tank %d alive=%d view=%d\n",press+1,slot+1,mem<uint8_t>(td+0x30),
                      mem<int>(addr::g_CurrentView));
        });
        // Press twice, then take over the next tank through the stock routine.
        const int step=press++%3;
        if (step==0 && bailView>=0) reinterpret_cast<void(__cdecl*)(int)>(0x437F30)(bailView);
        if (step==2) reinterpret_cast<void(__cdecl*)(int)>(0x40ff70)(press/3%4);
        else {
            SDL_Event key{};
            key.type=SDL_EVENT_KEY_DOWN;
            key.key.scancode=SDL_SCANCODE_B;
            key.key.key=SDLK_B;
            key.key.mod=SDL_KMOD_LCTRL;
            key.key.down=true;
            SDL_PushEvent(&key);
        }
        bailNext=now+(step==0 ? 100 : 300);
    }
    if (practice) checkRange(now-startTick);
    if (field) checkField(now-startTick);
    if (ordered) checkOrders(now-startTick);
    if (supports) checkSupport(now-startTick);
    if (hurts) checkDamage(now-startTick);
    if (drives) checkDrive(now-startTick);
    if (dugRun) checkDug(now-startTick);
    if (pace) checkPace(now-startTick);
    if (now-startTick<unsigned(seconds)*100) return;
    if (range::lan() && seconds>=20) {
        if (!host) return; // the host ends it for everyone
        ending=true;
        LogPrintf("[AUTOPILOT] Ending practice %d for everyone\n",battle+1);
        range::finish();
        return;
    }
    ending=true;
    auto hurt=pick(casualties), worn=pick(wear), lost=pick(losses);
    int redToKill=std::atoi(pick(killRed).c_str());
    if (redToKill>0) {
        int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512), killed=0;
        for (int i=0;i<n && killed<redToKill;i++) {
            auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
            if (p<0x10000 || p>=0x80000000 || mem<int>(p+0x38)!=1) continue;
            auto td=mem<uint32_t>(p+0x288);
            if (td<0x10000 || td>=0x80000000 || (mem<uint32_t>(td+0x30)&0xc000)!=0x4000) continue;
            if (!mem<uint8_t>(td+0x30)) continue;
            uint32_t id=mem<unsigned>(p);
            uint32_t beforeFlags=mem<uint32_t>(td+0x30);
            damage::testKill(p);
            if (!mem<uint8_t>(td+0x30)) {
                ++killed;
                LogPrintf("[AUTOPILOT] Destroyed RED unit=%d id=%u flags 0x%08X -> 0x%08X\n",
                          mem<int>(p+0x74),id,beforeFlags,mem<uint32_t>(td+0x30));
            }
        }
    }
    blueSlots([&](uint32_t p,uint32_t td,int slot) {
        if (hit(hurt,slot)) {
            mem<int>(td+crew::seat(crew::Gunner))=-1;
            LogPrintf("[AUTOPILOT] Gunner of tank %d killed\n",slot+1);
        }
        if (hit(worn,slot)) {
            damage::testWear(p,5); // engine bay
            damage::testWear(p,5);
            LogPrintf("[AUTOPILOT] Tank %d damaged\n",slot+1);
        }
        if (hit(lost,slot)) {
            damage::testKill(p);
            LogPrintf("[AUTOPILOT] Tank %d lost\n",slot+1);
        }
    });
    LogPrintf("[AUTOPILOT] Ending battle %d\n",battle+1);
    reinterpret_cast<void(__cdecl*)()>(0x40f230)();
    if (!lan) mem<int>(endDeadline)=-1; // allow MP end messages to propagate
}

void afterPractice() {
    if (!on) return;
    LogPrintf("[AUTOPILOT] Practice left the save files %s\n",saves()==savedFiles ? "alone" : "CHANGED");
    ++battle;
    ++practised;
    if (practised>=practice) coop::setPractice(false); // then a campaign battle
    requestDeployment();
}
void afterPostBattle(const uint8_t* campaign) {
    if (!on) return;
    if (lan && host && casualty && battle==0) {
        const auto& slot=mem<deploy::SlotResult>(0x87aa14+sizeof(deploy::SlotResult));
        if (!slot.dead[crew::Gunner]) fail("Host missed Tank 2 gunner casualty",0x87aa14);
        LogPrintf("[AUTOPILOT] Host confirmed remote gunner casualty\n");
    }
    roster(campaign,"After");
    ++battle;
    requestDeployment();
}
} // namespace m1::campaign_worker

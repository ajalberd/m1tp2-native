#include "campaign_worker.h"
#include "coop_field.h"
#include "campaign_director.h"
#include "campaign_ui.h"
#include "dynamic_campaign.h"
#include "crew.h"
#include "deployment.h"
#include "vehicle_damage.h"
#include "campaign_hud.h"
#include "common.h"
#include "net_lan.h"
#include "patch.h"
#include <windows.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
int fieldStep, damageStep;
int battle, seconds=20;
std::vector<std::string> deploys, casualties, wear, killRed, pickFront;
int bailAt; bool bailDead; unsigned bailNext; // presses the real Ctrl+B, optionally with the crew dead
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
        if (WaitForSingleObject(ready[debriefs][tank-2],0)!=WAIT_OBJECT_0) {
            LogPrintf("[AUTOPILOT] Client ready after %d debriefs\n",debriefs);
            SetEvent(ready[debriefs][tank-2]);
            if (debriefs==2) {
                // Stay connected until the host has finished its report.
                while (WaitForSingleObject(done,10)==WAIT_TIMEOUT) NetLanPump();
                LogPrintf("[AUTOPILOT] LAN complete (2 debriefs)\n");
                ExitProcess(0);
            }
        }
        return 0;
    }
    if (WaitForMultipleObjects(players-1,ready[debriefs],TRUE,0)!=WAIT_OBJECT_0) return 0;
    if (battle!=debriefs) fail("Missing host post-battle",site);
    if (debriefs==2) {
        dynamic::DynamicCampaignStore reloaded{};
        if (!reloaded.load(damage::gameFile(dynamic::DynamicCampaignStore::kFileName).c_str()) ||
            !reloaded.slots[0].valid || reloaded.slots[0].lastBattles!=2) fail("Strategic reload failed",site);
        LogPrintf("[AUTOPILOT] Reloaded host campaign after two battles, tick=%d\n",reloaded.slots[0].clock.lastTick);
        LogPrintf("[AUTOPILOT] LAN complete (2 debriefs)\n");
        SetEvent(done);
        ExitProcess(0);
    }
    LogPrintf("[AUTOPILOT] Start operation %d, %d players\n",debriefs+1,players);
    ++launches;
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
        } else if (site==0x401344 || site==0x42a9b1 || site==0x44ae69 || site==0x44a1fc) {
            return site==0x44ae69 ? 22 : 1;
        }
    } else if (site==0x427918u) selectDynamicFrontIfRequested();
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
bool hit(const std::string& spec,int slot) { return spec.find(char('1'+slot))!=std::string::npos; }
} // namespace

bool active() { return on; }
int attack(int from) {
    dynamic::DynamicCampaignSlot s{};
    if (!field || !dynamic::current(s)) return -1;
    for (int i=from;i<dynamic::kMaxMissions;++i) if (s.missions[i].valid && s.missions[i].opKind!=2) return i;
    return -1;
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

void install() {
    char text[1024]{};
    if (GetFileAttributesA(".campaign-worker")==INVALID_FILE_ATTRIBUTES ||
        !GetEnvironmentVariableA("M1TP2_CAMPAIGN_SCRIPT",text,sizeof text)) return;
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
    killRed=list("M1TP2_CAMPAIGN_KILL_RED");
    pickFront=list("M1TP2_CAMPAIGN_PICK_FRONT");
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
        for (int i=0;i<3;++i) for (int k=0;k<players-1;++k) {
            std::snprintf(text,sizeof text,"Local\\M1TP2-%s-%d-%d",session,i,k);
            ready[i][k]=CreateEventA(nullptr,TRUE,FALSE,text);
            if (!ready[i][k]) ExitProcess(2);
        }
        std::snprintf(text,sizeof text,"Local\\M1TP2-%s-done",session);
        done=CreateEventA(nullptr,TRUE,FALSE,text);
        if (!done) ExitProcess(2);
    }
    if (GetEnvironmentVariableA("M1TP2_CAMPAIGN_SECONDS",text,sizeof text)) seconds=std::clamp(std::atoi(text),5,300);
    if (GetEnvironmentVariableA("M1TP2_CAMPAIGN_BAIL",text,sizeof text)) {
        bailAt=std::max(1,std::atoi(text));
        bailDead=std::strchr(text,'d')!=nullptr;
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
        fieldStep=damageStep=0;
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
    if (field) checkField(now-startTick);
    if (hurts) checkDamage(now-startTick);
    if (now-startTick<unsigned(seconds)*100) return;
    ending=true;
    auto hurt=pick(casualties), worn=pick(wear);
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
    });
    LogPrintf("[AUTOPILOT] Ending battle %d\n",battle+1);
    reinterpret_cast<void(__cdecl*)()>(0x40f230)();
    if (!lan) mem<int>(endDeadline)=-1; // allow MP end messages to propagate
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

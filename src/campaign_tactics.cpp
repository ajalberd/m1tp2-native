#include "campaign_tactics.h"
#include "combat_ai.h"
#include "campaign_hud.h"
#include "campaign_worker.h"
#include "common.h"
#include "evasion.h"
#include "net_lan.h"
#include "patch.h"
#include "proving_grounds.h"
#include "resupply.h"
#include "strongpoint.h"
#include <windows.h>
#include <algorithm>
#include <cmath>

namespace m1::tactics {
namespace {
bool installed, active, worker;
int nextScan;
struct Plan {
    unsigned id, group;
    int x, z, until, retry, lastContact;
    bool unloaded, holding, settled, defending;
    int anchorX, anchorZ;
};
Plan plans[512];
int count;
constexpr int metre = 256;

unsigned find(unsigned id) {
    if (!id || id==~0u) return 0;
    return reinterpret_cast<unsigned(__cdecl*)(unsigned)>(addr::FindObjectById)(id);
}
unsigned data(unsigned p) { return mem<unsigned>(p+0x288); }
int x(unsigned p) { return mem<int>(p+0x40); }
int z(unsigned p) { return mem<int>(p+0x48); }

bool liveVehicle(unsigned p,unsigned side) {
    return p && mem<int>(p+0x38)==1 && data(p) && mem<unsigned char>(data(p)+0x30) &&
           (mem<unsigned>(data(p)+0x30)&0xc000)==side;
}
bool mobile(unsigned td,int now) {
    int mode=mem<int>(td+0x14);
    return !(mode&128) && (mode&127)<=3 && mem<int>(td+0x18)!=5 &&
           mem<int>(td+0x24)>=0 && !(mem<unsigned>(td+0xb4)&3) && mem<int>(td+0xe4)<=now;
}
bool tank(int model) { return model>=27 && model<=30; }
Plan* lookup(unsigned id) {
    for (int i=0;i<count;++i) if (plans[i].id==id) return &plans[i];
    return nullptr;
}

bool open(int ax,int az,int bx,int bz) {
    if (bx<mem<int>(addr::g_BattleMinX)+20*metre || bx>mem<int>(addr::g_BattleMaxX)-20*metre ||
        bz<mem<int>(addr::g_BattleMinZ)+20*metre || bz>mem<int>(addr::g_BattleMaxZ)-20*metre) return false;
    auto blocked=reinterpret_cast<int(__cdecl*)(int,int)>(0x43f3c0);
    for (int k=1;k<=24;++k)
        if (blocked(ax+(bx-ax)*k/24,az+(bz-az)*k/24)) return false;
    return true;
}

// Firing on the move at 2 km mostly misses. In an attack on the player's line each
// tank stops to shoot while its neighbour drives, then they swap. Close in they press on.
bool bounding(unsigned p,int now) {
    constexpr int bound=1500; // ticks, a tank needs a few seconds to stop and lay the gun
    if (!(strongpoint::planned.assault || range::attacks(p)) || !tank(mem<int>(p+0x74))) return false;
    if (((now/bound+int(mem<unsigned>(p)&0xffff))&1)==0) return false;
    const auto target=find(mem<unsigned>(p+0x88));
    if (!liveVehicle(target,0x8000)) return false;
    const double distance=std::hypot(double(x(target)-x(p)),double(z(target)-z(p)));
    static const int press=[] {
        char text[16];
        return campaign_worker::active() && GetEnvironmentVariableA("M1TP2_CAMPAIGN_PRESS",text,sizeof text) ? std::atoi(text) : 900;
    }();
    // Without a thermal sight nobody hits anything from far off in the dark, so they drive on (evasion.cpp).
    const float thermal=combat_ai::ThermalReachM(mem<int>(p+0x74));
    if (CombatAIDark() && thermal<=0) return false;
    return distance>press*metre && distance<(CombatAIDark() ? thermal : 2900.f)*metre;
}

// A halted platoon turns its hulls to the heading in its orders, in eighths of a circle. The game derives the first one
// from the battle file half a circle off, so each battle began with platoons on both sides turning their rear to the enemy.
void keepFront(unsigned p) {
    if (mem<int>(addr::g_GameTicks)>=200 || !(liveVehicle(p,0x8000) || liveVehicle(p,0x4000)) || mem<int>(p+0x38)!=1) return;
    if (mem<unsigned>(p)==mem<unsigned>(addr::g_PlayerVehicleId) && mem<int>(p+0x294)==0x22) return;
    const int front=12+int(((mem<unsigned>(p+0x4c)+0x10000000u)>>29)&7u);
    for (unsigned order : {0x2a0u,0x3a8u}) { // the first route point, and the place to halt
        auto& heading=mem<int>(p+order+0xc);
        if (heading==front || std::hypot(double(mem<int>(p+order)-x(p)),double(mem<int>(p+order+4)-z(p)))>300*metre) continue;
        heading=front;
        mem<unsigned>(p+0x98)=mem<unsigned>(p+0x4c); // it may have begun to turn
    }
}

// Only the movement calculation sees a local goal. The platoon, formations,
// mission waypoints, fire orders and contact selection remain native.
void __cdecl move(unsigned p) {
    auto stock=reinterpret_cast<decltype(&move)>(0x41be90);
    keepFront(p);
    if (resupply::drive(p)) {
        stock(p);
        return resupply::endDrive(p);
    }
    if (evasion::begin(p)) {
        stock(p);
        return evasion::end(p);
    }
    if (!active || !liveVehicle(p,0x4000) || !range::tactical(p)) return stock(p);
    int now=mem<int>(addr::g_GameTicks);
    auto td=data(p);
    if (mem<int>(td+0x18)==5 || mem<int>(td+0x24)<0 || (mem<unsigned>(td+0xb4)&3)) return stock(p);
    bool canMove=mobile(td,now);
    auto& gx=mem<int>(p+0x8c);
    auto& gz=mem<int>(p+0x94);
    auto& mode=mem<int>(td+0x14);
    auto& facing=mem<unsigned>(p+0x98);
    int ox=gx, oz=gz, om=mode;
    auto of=facing;
    auto* plan=lookup(mem<unsigned>(p));
    const bool local=plan && plan->until>now && now-plan->lastContact<350 && (plan->settled || canMove);
    if (local) {
        if (!plan->settled && std::hypot(double(x(p)-plan->x),double(z(p)-plan->z))<10*metre)
            plan->settled=true;
        gx=plan->settled ? x(p) : plan->x;
        gz=plan->settled ? z(p) : plan->z;
        mode=(mode&~127)|(plan->settled?0:2);
    }
    const bool halt=!local && bounding(p,now);
    if (halt) {
        gx=x(p); gz=z(p);
        mode&=~127;
    }
    // Native short firing pauses can leave a nonzero formation goal.
    if ((!canMove || (x(p)==gx && z(p)==gz)) && !mem<int>(p+0x70) && tank(mem<int>(p+0x74))) {
        auto target=find(mem<unsigned>(p+0x88));
        // A halted vehicle otherwise turns to the default heading (north).
        if (liveVehicle(target,0x8000))
            facing=unsigned(int64_t(std::atan2(double(x(p)-x(target)),double(z(p)-z(target)))*(4294967296./6.28318530718)));
        else if (!facing || local) facing=mem<unsigned>(p+0x4c);
    } else if (!local && !halt) return stock(p);
    stock(p);
    if (local || halt) { gx=ox; gz=oz; mode=om; }
    facing=of;
}

void scanGroup(unsigned group,int now) {
    unsigned members[12]{}, target=0;
    int n=0, tanks=0;
    for (int i=0;i<12;++i) {
        auto p=find(mem<unsigned>(data(group)+0x7c+4*i));
        if (!liveVehicle(p,0x4000) || !range::tactical(p)) continue;
        int model=mem<int>(p+0x74);
        if (!tank(model) && model!=34 && model!=41) continue;
        members[n++]=p;
        if (tank(model)) ++tanks;
        if (!target) {
            auto t=find(mem<unsigned>(p+0x88));
            if (liveVehicle(t,0x8000)) target=t;
        }
    }
    if (!target) return;
    auto lead=members[0];
    int lx=mem<int>(lead+0x8c), lz=mem<int>(lead+0x94);
    bool stationary=std::hypot(double(lx-x(lead)),double(lz-z(lead)))<2*metre;
    int rank=0;
    for (int i=0;i<n;++i) {
        auto p=members[i], td=data(p), id=mem<unsigned>(p);
        int model=mem<int>(p+0x74);
        auto* plan=lookup(id);
        if (!plan) {
            if (count>=512) return;
            plan=&plans[count++];
            *plan={id,mem<unsigned>(group)};
        }
        if (plan->group!=mem<unsigned>(group)) continue;
        // Keep at least half on the main axis. On an advance they continue
        // their native orders. At a halt prevent a formation swap across the leader.
        bool support=tank(model) && ++rank<=(tanks+1)/2;
        if ((support && (i==0 || !stationary)) || mem<int>(td+0x18)==5 ||
            (mem<int>(td+0x14)&127)==4 || (mem<unsigned>(td+0xb4)&3) || mem<int>(td+0x24)<0) {
            plan->until=0;
            continue;
        }
        double dx=double(x(target)-x(p)), dz=double(z(target)-z(p));
        double distance=std::hypot(dx,dz);
        if (distance<100*metre || distance>(model==34?1800:2600)*metre) continue;
        dx/=distance; dz/=distance;
        int gx=mem<int>(p+0x8c)-x(p), gz=mem<int>(p+0x94)-z(p);
        // Don't interrupt a withdrawal or a long cross-country transit.
        if (gx*dx+gz*dz < -120*metre || std::hypot(double(gx),double(gz))>800*metre ||
            (plan->defending && plan->until>now && !stationary)) {
            plan->until=0;
            continue;
        }
        if (now-plan->lastContact>=350 || (plan->until>now &&
            std::hypot(double(lx-plan->anchorX),double(lz-plan->anchorZ))>110*metre)) {
            plan->until=0;
        }
        if (support) {
            plan->defending=false;
            plan->holding=plan->settled=true;
            plan->lastContact=now;
            plan->until=now+100;
            plan->anchorX=lx; plan->anchorZ=lz;
            continue;
        }
        if (plan->holding) {
            plan->holding=false;
            plan->until=0;
        }
        plan->lastContact=now;
        // A deployed wing holds its new sector while the leader remains
        // halted and the group still has contact. Avoid repeated crossings.
        if (plan->defending && plan->settled && plan->until>now) {
            plan->until=now+350;
            plan->retry=now+1500;
            continue;
        }
        if (now<plan->retry || !mobile(td,now)) continue;
        if (model==34 && !plan->unloaded) {
            using Order=void(__cdecl*)(unsigned,int,int,int,int,int,int,int);
            reinterpret_cast<Order>(0x457740)(id,0x3e,0,0,0,0,0,0);
            plan->unloaded=true;
            plan->retry=now+200;
            LogPrintf("[TACTICS] group=%u carrier=%u dismount\n",plan->group,id);
            continue;
        }
        bool advancing=!stationary && gx*dx+gz*dz>100*metre;
        if (model==41 && advancing) continue;
        // Move outwards from the formation. Avoid crossing a supporting tank.
        double side=(x(p)-x(members[0]))*dz-(z(p)-z(members[0]))*dx;
        int sign=side==0 ? (i%2?1:-1) : (side>0?1:-1);
        int lateral=model==34 ? 125 : model==41 ? 70 : advancing ? 155 : 90;
        int forward=model==34 ? -85 : advancing ? 105 : 0;
        int skill=std::clamp(mem<int>(td+0x1c),0,3);
        plan->retry=now+500;
        for (int scale : {100,60}) {
            int bx=x(p)+int((dx*forward+sign*dz*lateral)*metre*scale/100.);
            int bz=z(p)+int((dz*forward-sign*dx*lateral)*metre*scale/100.);
            if (!open(x(p),z(p),bx,bz)) continue;
            plan->defending=stationary && tank(model);
            plan->settled=false;
            plan->anchorX=lx; plan->anchorZ=lz;
            plan->x=bx; plan->z=bz;
            plan->until=now+(advancing?1900:3600);
            plan->retry=now+8500-skill*1000;
            LogPrintf("[TACTICS] group=%u move=%u model=%d offset=%d,%dm until=%d\n",
                      plan->group,id,model,(bx-x(p))/metre,(bz-z(p))/metre,plan->until);
            break;
        }
    }
}
}

void install() {
    installed=InstallCallVerified(0x41d43a,0x41be90,reinterpret_cast<void*>(&move));
}
void enableWorker() { worker=true; }
void start() {
    count=nextScan=0;
    // One PC gives the platoon orders. In co-op that is the host, which owns every AI vehicle.
    active=installed && (!NetLanSessionActive() || NetLanIsHost()) &&
           (worker || (g_cfg.realisticCombatAI && (range::active() ? range::tactics() :
                         g_cfg.campaignMode == CAMPAIGN_DYNAMIC && CampaignIsActive())));
    if (active) LogPrintf("[TACTICS] Local platoon maneuvers enabled\n");
}
void end() { active=false; }
void frame() {
    if (!active || mem<int>(0x4810f8) || !mem<int>(0x4810c0)) return;
    int now=mem<int>(addr::g_GameTicks);
    if (now<nextScan) return;
    nextScan=now+50;
    int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;++i) {
        auto p=mem<unsigned>(addr::g_ObjectSlots+4*i);
        if (p>=0x10000 && p<0x80000000u && mem<int>(p+0x38)==8 && data(p)) scanGroup(p,now);
    }
}
}

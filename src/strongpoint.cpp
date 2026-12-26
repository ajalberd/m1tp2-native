#include "strongpoint.h"
#include "evasion.h"
#include "bunker.h"
#include "fieldworks.h"
#include "campaign_hud.h"
#include "common.h"
#include "coop_field.h"
#include "net_lan.h"
#include "objectives.h"
#include "overlay_ui.h"
#include "proving_grounds.h"
#include "spatial_audio.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace m1::strongpoint {
namespace {
constexpr uint32_t platoonTable = 0x4847E0; // 52-byte rows, five units at +8
constexpr int mgUnit = 72, atUnit = 73;           // PKM, AT-4
constexpr int friendlyMg = 77, friendlyAt = 78;    // SAW, Javelin
struct Element { Crew crew; int post; uint32_t id = 0, group = 0; };
std::vector<Element> elements; // in PLATOON line order
uint32_t dugGroups[maxDug];
// Everyone in prepared cover keeps this place and faces this way.
// A flanked enemy platoon backs out of its bays, turns to the threat and stands again behind them.
enum class Stand { Dug, Backing, Open };
struct Home {
    uint32_t id; int x, z; unsigned facing; bool own;
    int group = -1;           // index of a dug-in enemy platoon
    Stand stand = Stand::Dug;
    uint32_t threat = 0;
    unsigned since = 0;       // when the flank was turned, then when it started to back out
};
constexpr unsigned flankTicks=400, ownFlankTicks=800, backingTicks=3500; // our gunners first get a chance to end it
constexpr float bayLength=16, fallBack=90;      // metres in reverse: straight out, then in all
constexpr float closeRange=400;                 // metres at which the crew notices anyone
constexpr int backingSpeed=1100;                // 4.3 m/s
std::vector<Home> homes;
int leaderRoute=-1; // waypoints and goal the formation logic gave the leader
int leaderGoal[2];
uint32_t leader; // of the player's platoon while it waits in its revetments
constexpr float leaderShuffle=60; // metres its goal may still drift before it counts as a new waypoint
size_t next;
int stockUnits[5];
int shelled, screened;  // fire missions already sent
unsigned scatter;
int prepped;            // our own missions
unsigned prepNext;      // tick of the next look for a target
struct Seen { uint32_t id; plants::Vec at; };
std::vector<Seen> seen; // enemy vehicles at the previous look
std::vector<uint32_t> prepList;
std::vector<uint32_t> hitList; // platoons already shelled this round
bool built;
bool flankTold; // the player knows that his own bay is turned
bool garrisonFires; // the garrison ahead of a hold has opened fire

bool valid(uint32_t p) { return p>=0x10000 && p<0x80000000; }
uint32_t object(uint32_t id) {
    return id && id!=UINT32_MAX ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id) : 0;
}
plants::Vec position(uint32_t p,float lift) {
    return {mem<int>(p+0x40)/256.f,mem<int>(p+0x44)/256.f+lift,mem<int>(p+0x48)/256.f};
}
int row(const Element& e) {
    const bool friendly=e.crew==Crew::Trench ? planned.trenches[e.post].friendly : planned.friendly;
    return friendly ? friendlyRifles : riflePlatoon;
}
template<class Visit>
void members(uint32_t group,int kind,Visit visit) {
    auto g=object(group);
    if (!g || mem<int>(g+0x38)!=8 || !valid(mem<uint32_t>(g+0x288))) return;
    for (int i=0;i<5;i++)
        if (auto p=object(mem<unsigned>(mem<uint32_t>(g+0x288)+0x7c+4*i)); p && mem<int>(p+0x38)==kind) visit(p,i);
}
unsigned heading(double dx,double dz) {
    return unsigned(int64_t(std::atan2(-dx,-dz)*(4294967296./6.28318530718)));
}
void settle(uint32_t p,float x,float z,float fx,float fz,bool own=false,int group=-1) {
    const auto facing=heading(fx,fz);
    homes.push_back({mem<unsigned>(p),int(x*256),int(z*256),facing,own,group});
}
// Local u, and so the vehicle, points at the opponent.
void bay(uint32_t p,float fx,float fz,bool net) {
    const auto at=position(p,0);
    fieldworks::active.push_back({fieldworks::Kind::Revetment,at.x,at.z,fx,fz,18});
    if (net) fieldworks::active.push_back({fieldworks::Kind::Net,at.x,at.z,fx,fz,12});
}
void buildBays() {
    int bays=0;
    for (int i=0;i<planned.dugCount;i++) {
        const auto& d=planned.dug[i];
        members(dugGroups[i],1,[&](uint32_t p,int k) { 
            if (k>=d.bays) return;
            const auto at=position(p,0);
            bay(p,d.fx,d.fz,k<d.nets);
            settle(p,at.x,at.z,d.fx,d.fz,false,i);
            ++bays;
        });
    }
    if (bays) LogPrintf("[STRONGPOINT] Dug in %d enemy vehicle(s)\n",bays);
    if (!planned.ownBays() || !planned.count) return;
    const auto& post=planned.posts[0];
    bays=0;
    const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (!valid(p) || mem<int>(p+0x38)!=1) continue;
        auto td=mem<uint32_t>(p+0x288);
        // Crew slots 1 to 4 are the player's platoon.
        if (!valid(td) || (mem<uint32_t>(td+0x30)&0xc000)!=0x8000 || !mem<int>(td+0xe8)) continue;
        const auto at=position(p,0);
        bay(p,post.fx,post.fz,planned.ownNets());
        settle(p,at.x,at.z,post.fx,post.fz,true);
        if (!leader || mem<int>(td+0xe8)==1) leader=mem<unsigned>(p);
        ++bays;
    }
    LogPrintf("[STRONGPOINT] Dug in %d tank(s) of the player's platoon\n",bays);
}
void build() {
    using fieldworks::Kind;
    int trenches=0,manned=0;
    buildBays();
    for (auto& e:elements) {
        if (e.crew==Crew::Trench) {
            // The trench is already there. Move the squad onto its floor.
            const auto& t=planned.trenches[e.post];
            members(e.group,13,[&](uint32_t p,int k) {
                settle(p,t.men[k].first,t.men[k].second,t.fx,t.fz);
                ++manned;
            });
            continue;
        }
        const auto& post=planned.posts[e.post];
        members(e.group,13,[&](uint32_t p,int k) {
            const auto at=e.crew==Crew::Rifles ? post.point((k-2)*8.f,0) : std::pair<float,float>{position(p,0).x,position(p,0).z};
            settle(p,at.first,at.second,post.fx,post.fz);
        });
        if (e.crew==Crew::Rifles) {
            fieldworks::active.push_back({Kind::Trench,post.x,post.z,post.fz,-post.fx,trenchLength});
            if (post.net) fieldworks::active.push_back({Kind::Net,post.x,post.z,post.fz,-post.fx,12});
            ++trenches;
            continue;
        }
        auto p=object(e.id);
        if (!p || mem<int>(p+0x38)!=13) continue;
        bunker::Site s;
        s.id=e.id;
        s.base=position(p,0);
        s.fx=post.fx; s.fz=post.fz;
        s.reinforced=e.crew==Crew::At;
        s.friendly=planned.friendly;
        bunker::sites.push_back(s);
    }
    LogPrintf("[STRONGPOINT] Built %d %s trench(es) and %u bunker(s), %d men in map trenches\n",trenches,
              planned.friendly ? "friendly" : "enemy",unsigned(bunker::sites.size()),manned);
}
float jitter(float metres) {
    scatter=scatter*1664525u+1013904223u;
    return (float(scatter>>16)/32767.5f-1)*metres;
}
// Shells land 30 to 35 seconds after the call, within 125 m of the aim point.
void fireMission(float x,float z,int weapon,int rounds,uint32_t caller) {
    constexpr int edge=192000*256-1;
    const int gx=std::clamp(int(x*256),0,edge),gz=std::clamp(int(z*256),0,edge);
    reinterpret_cast<void(__cdecl*)(int,int,int,int,int,int,uint32_t)>(0x42DF10)(gx,0,gz,weapon,rounds,
        mem<int>(caller+0x17c),mem<uint32_t>(caller));
}
// The guns walk between our platoons and aim at where a vehicle is now. A tank
// that moves after firing is gone before the shells arrive.
void shell(unsigned now) {
    constexpr int he=52, smoke=68;
    const auto& g=planned.guns;
    if (!g.missions || now<200) return;
    const int due=g.first+shelled*g.gap, screen=190+screened*80; // when the attack comes into range
    const bool fire=shelled<g.missions && int(now/100)>=due, cover=g.smoke && screened<2 && int(now/100)>=screen;
    if (!fire && !cover) return;
    uint32_t caller=0;
    int attackers=0;
    std::vector<uint32_t> ours;
    for (int i=0;i<std::min(mem<int>(addr::g_ObjectCount),512);i++) {
        const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (!valid(p) || mem<int>(p+0x38)!=1) continue;
        const auto td=mem<uint32_t>(p+0x288);
        if (!valid(td) || !mem<uint8_t>(td+0x30)) continue;
        const auto side=mem<uint32_t>(td+0x30)&0xc000;
        if (side==0x4000) { attackers++; if (!caller) caller=p; }
        else if (side==0x8000 && mem<int>(p+0x74)<70) ours.push_back(p); // vehicles, not squads
    }
    // Nothing left to support.
    if (attackers<3 || !caller || ours.empty()) { shelled=g.missions; screened=2; return; }
    if (cover) {
        const float ahead=screened ? 1000.f : 1500.f;
        for (int side : {-1,0,1})
            fireMission(g.x+g.fx*ahead+g.fz*side*320,g.z+g.fz*ahead-g.fx*side*320,smoke,3,caller);
        LogPrintf("[GUNS] t=%u smoke %d at %.0f m\n",now,++screened,ahead);
    }
    if (fire) {
        // One platoon each time, and every platoon once before any is shelled again.
        auto fresh=[&](uint32_t p) { return std::find(hitList.begin(),hitList.end(),mem<uint32_t>(p+0x17c))==hitList.end(); };
        if (std::none_of(ours.begin(),ours.end(),fresh)) hitList.clear();
        std::erase_if(ours,[&](uint32_t p) { return !fresh(p); });
        const auto p=ours[size_t(std::abs(jitter(1))*float(ours.size()-1)+.5f)];
        hitList.push_back(mem<uint32_t>(p+0x17c));
        const float miss=shelled ? 60.f : 140.f; // the first one is fired off the map
        const auto v=position(p,0);
        fireMission(v.x+jitter(miss),v.z+jitter(miss),he,g.rounds,caller);
        LogPrintf("[GUNS] t=%u mission %d of %d, %d rounds at (%.0f,%.0f)\n",now,++shelled,g.missions,g.rounds,v.x,v.z);
    }
}
// The stock game sends an enemy flight to a point 2 km ahead of its own start. On a hold the helicopters
// then hovered 8 km from our line all battle. Its target can still change until it takes off.
void sendFlight() {
    const auto& g=planned.guns;
    if (!g.x) return; // not a hold
    for (int i=0;i<std::min(mem<int>(addr::g_ObjectCount),512);i++) {
        const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (!valid(p)) continue;
        const auto d=mem<uint32_t>(p+0x288);
        if (!valid(d)) continue;
        if (mem<int>(p+0x38)==9) {
            // The stock crew hops 1 km at a time and often stops for good just short of a hop's end.
            // Fly straight to the station. From there, or with a target, the crew is on its own.
            const int unit=mem<int>(p+0x74);
            if (unit<66 || unit>68 || (mem<uint32_t>(d+0x30)&0xc000)!=0x4000 || !mem<uint8_t>(d+0x30)) continue;
            if (mem<int>(d+0x18)!=0 || mem<uint32_t>(p+0x88)) continue;
            const float aside=float(mem<int>(d+0x90)-1)*150;
            const float x=g.x+g.fx*flightStation+g.fz*aside, z=g.z+g.fz*flightStation-g.fx*aside;
            const auto at=position(p,0);
            if (std::hypot(at.x-x,at.z-z)<300) continue;
            mem<int>(p+0x8c)=int(x*256);
            mem<int>(p+0x94)=int(z*256);
            mem<int>(d+0xd4)=0;
            continue;
        }
        if (mem<int>(p+0x38)!=10 || !(mem<uint32_t>(d+0xc)&0x4000) || !mem<int>(d+0x2c)) continue; // called, not yet in the air
        const int kind=mem<int>(d+0x28);
        if (kind!=0 && kind!=2 && kind!=3) continue; // batteries
        const float ahead=kind==0 ? flightStation : 0; // jets fly over the line
        const int x=int((g.x+g.fx*ahead)*256), z=int((g.z+g.fz*ahead)*256);
        if (mem<int>(d+0x74)==x && mem<int>(d+0x78)==z) continue;
        LogPrintf("[STRONGPOINT] Enemy %s sent to (%d,%d), %.0f m ahead of our line\n",kind==0 ? "helicopters" : "jets",x/256,z/256,ahead);
        mem<int>(d+0x74)=x;
        mem<int>(d+0x78)=z;
    }
}
// Our own guns. They lead a moving target by the flight time and never fire near our troops.
void prepare(unsigned now) {
    constexpr int he=52;
    constexpr unsigned look=200;          // ticks between looks
    constexpr float flight=32, clear=450; // seconds in the air, metres to the nearest friend
    const auto& g=planned.prep;
    if (prepped>=g.missions || now<prepNext || now<300) return;
    prepNext=now+look;
    uint32_t caller=0;
    std::vector<uint32_t> enemy;
    std::vector<plants::Vec> ours;
    for (int i=0;i<std::min(mem<int>(addr::g_ObjectCount),512);i++) {
        const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (!valid(p) || mem<int>(p+0x38)!=1) continue;
        const auto td=mem<uint32_t>(p+0x288);
        if (!valid(td) || !mem<uint8_t>(td+0x30)) continue;
        const auto side=mem<uint32_t>(td+0x30)&0xc000;
        if (side==0x4000 && mem<int>(p+0x74)<70) enemy.push_back(p);
        else if (side==0x8000) {
            ours.push_back(position(p,0));
            if (!caller || mem<uint32_t>(caller)==mem<uint32_t>(addr::g_PlayerVehicleId)) caller=p;
        }
    }
    std::vector<Seen> current;
    for (auto p:enemy) current.push_back({mem<uint32_t>(p),position(p,0)});
    const auto before=std::exchange(seen,current);
    if (!caller || enemy.empty() || before.empty() || int(now/100)<g.first+prepped*g.gap) return;
    uint32_t best=0;
    plants::Vec aim{};
    int most=0;
    for (auto p:enemy) {
        if (std::find(prepList.begin(),prepList.end(),mem<uint32_t>(p+0x17c))!=prepList.end()) continue;
        const auto old=std::find_if(before.begin(),before.end(),[&](const Seen& s) { return s.id==mem<uint32_t>(p); });
        if (old==before.end()) continue;
        auto at=position(p,0);
        const float lead=flight*100/float(look);
        at.x+=(at.x-old->at.x)*lead; at.z+=(at.z-old->at.z)*lead;
        if (std::any_of(ours.begin(),ours.end(),[&](const auto& o) { return std::hypot(o.x-at.x,o.z-at.z)<clear; })) continue;
        int around=0;
        for (const auto& s:current) around+=std::hypot(s.at.x-position(p,0).x,s.at.z-position(p,0).z)<150;
        if (around>most) { most=around; best=p; aim=at; }
    }
    if (!best) { prepList.clear(); return; } // every platoon had its turn, or none is safe to hit yet
    prepList.push_back(mem<uint32_t>(best+0x17c));
    fireMission(aim.x+jitter(40),aim.z+jitter(40),he,g.rounds,caller);
    if (!prepped) {
        OverlayShowToast("NATO artillery is firing on the enemy.",4500);
        coop::shareGuns();
    }
    LogPrintf("[GUNS] t=%u NATO mission %d of %d, %d rounds at (%.0f,%.0f), %d vehicles there\n",now,++prepped,g.missions,
              g.rounds,aim.x,aim.z,most);
}
} // namespace

void newBattle() {
    elements.clear();
    homes.clear();
    leader=0;
    leaderRoute=-1;
    next=0;
    shelled=screened=prepped=0;
    prepNext=0;
    seen.clear();
    prepList.clear();
    scatter=unsigned(planned.guns.x)*31u+unsigned(planned.guns.z)*17u+SDL_GetTicks();
    hitList.clear();
    built=garrisonFires=flankTold=false;
    std::fill_n(dugGroups,maxDug,0u);
    if (!CampaignIsActive()) return;
    for (int i=0;i<planned.count;i++) {
        elements.push_back({Crew::Rifles,i});
        elements.push_back({Crew::Mg,i});
        if (planned.posts[i].at) elements.push_back({Crew::At,i});
    }
    for (int i=0;i<planned.trenchCount;i++) elements.push_back({Crew::Trench,i});
}

bool beginSpawn(int platoon,int& x,int& z,int& tx,int& tz) {
    if (next>=elements.size()) return false;
    const auto& e=elements[next];
    if (platoon!=row(e)) return false;
    if (e.crew==Crew::Trench) {
        const auto& t=planned.trenches[e.post];
        if (x!=cell(t.x)*25600 || z!=cell(t.z)*25600) return false;
        x=tx=int(t.x*256);
        z=tz=int(t.z*256);
        std::memcpy(stockUnits,&mem<int>(platoonTable+52*platoon+8),sizeof stockUnits);
        return true;
    }
    const auto& post=planned.posts[e.post];
    if (x!=cell(post.x)*25600 || z!=cell(post.z)*25600) return false;
    const auto at=post.point(e.crew==Crew::Mg ? bunkerOffset : e.crew==Crew::At ? -bunkerOffset : 0,0);
    x=tx=int(at.first*256);
    z=tz=int(at.second*256);
    int* units=&mem<int>(platoonTable+52*platoon+8);
    std::memcpy(stockUnits,units,sizeof stockUnits);
    if (e.crew!=Crew::Rifles) {
        std::fill_n(units,5,-1);
        units[0]=e.crew==Crew::Mg ? (planned.friendly ? friendlyMg : mgUnit) : planned.friendly ? friendlyAt : atUnit;
    }
    return true;
}
void endSpawn(uint32_t group) {
    auto& e=elements[next++];
    std::memcpy(&mem<int>(platoonTable+52*row(e)+8),stockUnits,sizeof stockUnits);
    auto g=object(group);
    if (!g || mem<int>(g+0x38)!=8 || !valid(mem<uint32_t>(g+0x288))) return;
    e.group=group;
    e.id=mem<uint32_t>(mem<uint32_t>(g+0x288)+0x7c);
}

void spawned(int x,int z,uint32_t group) {
    if (!CampaignIsActive() || range::active()) return;
    for (int i=0;i<planned.dugCount;i++) {
        const auto& d=planned.dug[i];
        if (dugGroups[i] || !d.vehicles || x!=cell(d.x)*25600 || z!=cell(d.z)*25600) continue;
        dugGroups[i]=group;
        return;
    }
}

static bool vehicleOf(uint32_t p,uint32_t side) {
    if (!valid(p) || mem<int>(p+0x38)!=1) return false;
    const auto td=mem<uint32_t>(p+0x288);
    return valid(td) && mem<uint8_t>(td+0x30) && (mem<uint32_t>(td+0x30)&0xc000)==side;
}
static bool blueVehicle(uint32_t p) { return vehicleOf(p,0x8000); }
static bool foe(const Home& h,uint32_t p) { return vehicleOf(p,h.own ? 0x4000 : 0x8000); }
// Which way the open end of the bay does not point.
static bool pastFlank(const Home& h,float dx,float dz) {
    const float a=h.facing*float(6.28318530718/4294967296.);
    return flanked(-std::sin(a),-std::cos(a),dx,dz);
}
// The armor of the garrison ahead of a hold. The site's own vehicles keep their stock behaviour:
// a SAM battery must not wait for tanks.
static bool garrison(uint32_t p) {
    if (!valid(p) || mem<int>(p+0x38)!=1) return false;
    const auto td=mem<uint32_t>(p+0x288);
    const int slot=mem<int>(p+0x17c);
    return valid(td) && mem<uint8_t>(td+0x30) && (mem<uint32_t>(td+0x30)&0xc000)==0x4000 &&
           (slot==objectives::callsign || slot==objectives::callsign+3);
}
static bool quiet() { return objectives::planned.hold && !garrisonFires && CampaignIsActive() && !range::active(); }
static void openFire(const char* why,float metres) {
    garrisonFires=true;
    LogPrintf("[STRONGPOINT] t=%u The garrison ahead opens fire: %s, %.0f m\n",mem<unsigned>(addr::g_GameTicks),why,metres);
}
template<class F> static bool anyGarrison(F test) {
    const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++)
        if (const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i); garrison(p) && test(position(p,0))) return true;
    return false;
}
bool holdsFire(uint32_t p) {
    if (!quiet() || !garrison(p)) return false;
    const auto target=object(mem<unsigned>(p+0x88));
    return !target || mem<int>(target+0x38)==1 || mem<int>(target+0x38)==13; // aircraft are fair game
}
void firedOn(float x,float z) {
    if (!quiet()) return;
    float at=0;
    if (anyGarrison([&](plants::Vec g) { return (at=std::hypot(g.x-x,g.z-z))<=noticeFire; })) openFire("shot at",at);
}
static void watchGarrison(unsigned now) {
    static unsigned last;
    if (now-last<50 || !quiet()) return;
    last=now;
    const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (!blueVehicle(p)) continue;
        const auto v=position(p,0);
        float at=0;
        if (anyGarrison([&](plants::Vec g) { return (at=std::hypot(g.x-v.x,g.z-v.z))<=openFireRange; }))
            return openFire("a vehicle came close",at);
    }
}
// The vehicle that has turned this one's flank. Its crew must be aiming at it, or have it close by.
static uint32_t flankThreat(uint32_t p,const Home& h) {
    const auto at=position(p,0);
    auto turned=[&](uint32_t t) { const auto v=position(t,0); return pastFlank(h,v.x-at.x,v.z-at.z); };
    if (auto t=object(mem<unsigned>(p+0x88)); foe(h,t) && turned(t)) return mem<unsigned>(t);
    const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        const auto t=mem<uint32_t>(addr::g_ObjectSlots+4*i);
        if (!foe(h,t)) continue;
        const auto v=position(t,0);
        if (std::hypot(v.x-at.x,v.z-at.z)<closeRange && turned(t)) return mem<unsigned>(t);
    }
    return 0;
}
static void watchFlanks(unsigned now) {
    static unsigned last;
    if (now-last<25) return;
    last=now;
    for (auto& h:homes) {
        if ((h.group<0 && !h.own) || h.stand!=Stand::Dug) continue;
        const auto p=object(h.id);
        const auto td=p ? mem<uint32_t>(p+0x288) : 0;
        if (!valid(td) || !mem<uint8_t>(td+0x30)) continue;
        // Not without a driver or tracks, and never another player's tank.
        if (h.own && (mem<int>(td+0x24)==-1 || (mem<uint32_t>(td+0xb4)&3) || h.id>>24!=(mem<uint32_t>(addr::g_LocalMachineId)&0xff))) continue;
        const auto threat=flankThreat(p,h);
        if (!threat) { h.since=0; continue; }
        if (!h.since) h.since=now;
        if (now-h.since<(h.own ? ownFlankTicks : flankTicks)) continue;
        if (h.own) {
            if (h.id==mem<unsigned>(addr::g_PlayerVehicleId)) { // he decides for himself
                if (!flankTold) OverlayShowToast("They're on our flank! The revetment doesn't cover us there.",4000);
                flankTold=true;
                continue;
            }
            h.stand=Stand::Backing;
            h.threat=threat;
            h.since=now;
            LogPrintf("[STRONGPOINT] t=%u Our tank %d is flanked and backs out\n",now,mem<int>(td+0xe8));
            char text[64];
            std::snprintf(text,sizeof text,"Tank %d: flanked, backing out!",mem<int>(td+0xe8));
            OverlayShowToast(text);
            continue;
        }
        int n=0;
        const int group=h.group;
        for (auto& m:homes) if (m.group==group && m.stand==Stand::Dug) {
            m.stand=Stand::Backing;
            m.threat=threat;
            m.since=now;
            const auto q=object(m.id);
            const auto data=q ? mem<uint32_t>(q+0x288) : 0;
            n+=valid(data) && mem<uint8_t>(data+0x30);
        }
        LogPrintf("[STRONGPOINT] t=%u Platoon %d flanked, %d vehicle(s) fall back\n",now,group,n);
        const char* text=n>1 ? "Flanked, dug-in vehicles are falling back" : "Flanked, a dug-in vehicle is falling back";
        OverlayShowToast(text);
        coop::shareWord(text);
        return;
    }
}
// Turn the hull at 20 degrees a second.
static void turnHull(uint32_t p,unsigned want,int dt) {
    const int most=dt*2386093;
    auto& hull=mem<unsigned>(p+0x4c);
    hull+=std::clamp(int(want-hull),-most,most);
    mem<unsigned>(p+0x98)=hull;
}
static unsigned toward(const Home& h,uint32_t p,uint32_t target,unsigned otherwise) {
    const auto t=object(target);
    return foe(h,t) ? heading(double(mem<int>(t+0x40))-mem<int>(p+0x40),double(mem<int>(t+0x48))-mem<int>(p+0x48)) : otherwise;
}
static bool blockedBehind(uint32_t p) {
    const float a=mem<unsigned>(p+0x4c)*float(6.28318530718/4294967296.);
    const int x=mem<int>(p+0x40)+int(std::sin(a)*9*256),z=mem<int>(p+0x48)+int(std::cos(a)*9*256);
    return x<mem<int>(addr::g_BattleMinX) || x>mem<int>(addr::g_BattleMaxX) || z<mem<int>(addr::g_BattleMinZ) ||
           z>mem<int>(addr::g_BattleMaxZ) || reinterpret_cast<int(__cdecl*)(int,int)>(0x43f3c0)(x,z);
}
static void fallBackStep(uint32_t p,Home& h) {
    const int dt=std::clamp(mem<int>(0x4810cc),1,20);
    const float gone=std::hypot(float(mem<int>(p+0x40)-h.x),float(mem<int>(p+0x48)-h.z))/256;
    if (gone>bayLength) turnHull(p,toward(h,p,h.threat,mem<unsigned>(p+0x4c)),dt);
    else mem<unsigned>(p+0x98)=mem<unsigned>(p+0x4c);
    if (!h.own) { // ours keep the goal of their orders
        mem<int>(p+0x8c)=mem<int>(p+0x40);
        mem<int>(p+0x94)=mem<int>(p+0x48);
    }
    mem<int>(p+0x70)=-backingSpeed;
    if (gone<fallBack && mem<unsigned>(addr::g_GameTicks)-h.since<backingTicks && (gone<bayLength || !blockedBehind(p))) return;
    mem<int>(p+0x70)=0;
    h.x=mem<int>(p+0x40);
    h.z=mem<int>(p+0x48);
    h.facing=mem<unsigned>(p+0x4c);
    h.stand=Stand::Open;
    LogPrintf("[STRONGPOINT] t=%u Vehicle stands %.0f m behind its bay\n",mem<unsigned>(addr::g_GameTicks),gone);
}

static void release() {
    if (!leader) return;
    leader=0;
    leaderRoute=-1;
    homes.erase(std::remove_if(homes.begin(),homes.end(),[](const Home& h) { return h.own; }),homes.end());
    LogPrintf("[STRONGPOINT] t=%u The player's platoon leaves its positions\n",mem<unsigned>(addr::g_GameTicks));
}

bool ownControls;
void ordered(uint32_t vehicle,unsigned order) {
    if (!movesOut(order) || ownControls) return;
    // He may have driven off alone before he calls the others.
    if (vehicle==leader || vehicle==mem<unsigned>(addr::g_PlayerVehicleId) ||
        std::any_of(homes.begin(),homes.end(),[&](const Home& h) { return h.own && h.id==vehicle; })) release();
}

static const Home* ownHome(uint32_t id) {
    for (const auto& h:homes) if (h.own && h.id==id) return &h;
    return nullptr;
}
void leave(uint32_t id) {
    if (!leader || !ownHome(id)) return;
    homes.erase(std::remove_if(homes.begin(),homes.end(),[&](const Home& h) { return h.own && h.id==id; }),homes.end());
    const auto stay=std::count_if(homes.begin(),homes.end(),[](const Home& h) {
        const auto p=h.own ? object(h.id) : 0;
        return p && vehicleOf(p,0x8000);
    });
    LogPrintf("[STRONGPOINT] t=%u %08X leaves its revetment, %d stay\n",mem<unsigned>(addr::g_GameTicks),id,int(stay));
    if (stay && id==mem<unsigned>(addr::g_PlayerVehicleId))
        OverlayShowToast("The others stay dug in. Give the platoon an order to bring them along.",4500);
}
void sentTo(uint32_t id) {
    if (!leader || mem<unsigned>(addr::g_GameTicks)<200) return; // the game settles its formation first
    if (id==leader) release();
    else leave(id);
}
bool dugIn(uint32_t id) {
    const auto* h=ownHome(id);
    return h && h->stand==Stand::Dug;
}
bool flankedFrom(uint32_t id,float x,float z) {
    const auto* h=ownHome(id);
    return h && h->stand==Stand::Dug && pastFlank(*h,x-h->x/256.f,z-h->z/256.f);
}

bool held(uint32_t id) {
    return std::any_of(homes.begin(),homes.end(),[&](const Home& h) { return h.id==id; });
}

// Runs just before the stock movement update. Its orders would otherwise walk a squad out of
// the trench and drive the tanks from their bays. Arrived at its goal, a unit stays halted.
bool hold(uint32_t p) {
    if (homes.empty()) return false;
    const auto id=mem<unsigned>(p);
    for (const Home h:homes) if (h.id==id) { // a copy, release() edits the list
        const auto td=mem<uint32_t>(p+0x288);
        if (!valid(td) || !mem<uint8_t>(td+0x30)) return false;
        if (h.own) {
            // Our tanks wait until the player gives an order or sets a waypoint. If he drives off, he goes alone.
            // The formation logic settles its own first goal in the opening moments.
            const int gx=mem<int>(p+0x8c),gz=mem<int>(p+0x94);
            if (id==mem<unsigned>(addr::g_PlayerVehicleId) && mem<int>(p+0x294)==0x22 && !evasion::autoDriving(id)) { leave(id); return false; }
            if (id==leader && mem<unsigned>(addr::g_GameTicks)>=200) {
                const int route=mem<int>(p+0x28c);
                if (leaderRoute<0) { leaderRoute=route; leaderGoal[0]=gx; leaderGoal[1]=gz; }
                if (route>leaderRoute || std::hypot((gx-leaderGoal[0])/256.f,(gz-leaderGoal[1])/256.f)>leaderShuffle) release();
            }
            if (!leader) return false;
            // The stock pause timer leaves the goal alone, so a new order is never lost.
            mem<unsigned>(td+0xe4)=mem<unsigned>(addr::g_GameTicks)+20;
            if (h.stand==Stand::Backing) {
                for (auto& live:homes) if (live.id==id) fallBackStep(p,live);
                return true;
            }
            mem<int>(p+0x70)=0;
            if (h.stand==Stand::Open)
                turnHull(p,toward(h,p,mem<unsigned>(p+0x88),mem<unsigned>(p+0x4c)),std::clamp(mem<int>(0x4810cc),1,20));
            else mem<unsigned>(p+0x98)=h.facing;
            return true;
        }
        if (h.stand==Stand::Backing) {
            for (auto& live:homes) if (live.id==id) fallBackStep(p,live);
            return true;
        }
        mem<int>(p+0x40)=mem<int>(p+0x8c)=h.x;
        mem<int>(p+0x48)=mem<int>(p+0x94)=h.z;
        mem<int>(p+0x70)=0;
        // Riflemen turn to fire. A hull keeps its front to the berm and uses the turret.
        // In the open it turns its front armor to the target.
        if (h.stand==Stand::Open)
            turnHull(p,toward(h,p,mem<unsigned>(p+0x88),mem<unsigned>(p+0x4c)),std::clamp(mem<int>(0x4810cc),1,20));
        else if (mem<int>(p+0x38)==1) mem<unsigned>(p+0x98)=h.facing;
        else if (!object(mem<unsigned>(p+0x88))) mem<unsigned>(p+0x4c)=mem<unsigned>(p+0x98)=h.facing;
        return true;
    }
    return false;
}

// The guns follow what the crews aim at. Every PC in a co-op battle draws this for itself.
static void traverse(unsigned now) {
    for (auto& s:bunker::sites) {
        if (s.destroyed()) continue;
        if (s.stunned && !s.suppressed(now)) s.stunned=false;
        auto p=object(s.id);
        auto target=p ? object(mem<unsigned>(p+0x88)) : 0;
        if (target) s.track(position(target,1.2f),now);
    }
}

void frame() {
    if (NetLanSessionActive() && !NetLanIsHost()) {
        if (g_stats.inGlide3D && !bunker::sites.empty()) traverse(mem<unsigned>(addr::g_GameTicks));
        return;
    }
    if (!range::active() && g_stats.inGlide3D && CampaignIsActive() &&
        object(mem<unsigned>(addr::g_PlayerVehicleId))) {
        shell(mem<unsigned>(addr::g_GameTicks));
        sendFlight();
        prepare(mem<unsigned>(addr::g_GameTicks));
        watchGarrison(mem<unsigned>(addr::g_GameTicks));
    }
    if ((elements.empty() && !dugGroups[0] && !dugGroups[1] && !dugGroups[2]) || range::active()) return;
    if (!g_stats.inGlide3D || !CampaignIsActive()) return;
    if (!built) {
        // A refused spawn leaves the count short. Build what did arrive after a moment.
        if ((!elements.empty() && !next) || !object(mem<unsigned>(addr::g_PlayerVehicleId))) return;
        if (next!=elements.size() && mem<unsigned>(addr::g_GameTicks)<200) return;
        built=true;
        build();
    }
    const auto now=mem<unsigned>(addr::g_GameTicks);
    watchFlanks(now);
    traverse(now);
}

void bunkerStruck(uint32_t shelter,bool light) {
    const auto* s=bunker::find(shelter);
    if (!s) return;
    const char* name=s->reinforced ? "AT" : "MG";
    LogPrintf("[STRONGPOINT] t=%u %s bunker %s\n",mem<unsigned>(addr::g_GameTicks),name,
              s->destroyed() ? "destroyed" : s->breaches && !light ? "damaged" : "suppressed");
    char text[64];
    if (s->friendly) {
        if (!s->destroyed() && !s->breaches) return;
        std::snprintf(text,sizeof text,s->destroyed() ? "We lost the %s bunker" : "Our %s bunker is damaged",name);
        OverlayShowToast(text);
        return;
    }
    std::snprintf(text,sizeof text,s->destroyed() ? "%s bunker destroyed" : s->breaches && !light ?
                  "%s bunker damaged. One more HEAT or MPAT." :
                  light ? "%s bunker suppressed. Keep firing." : "%s bunker suppressed for 8 seconds",name);
    OverlayShowToast(text);
}

int broken() {
    if (!built || planned.friendly) return 0;
    int n=0;
    for (int i=0;i<planned.count;i++) {
        int forts=0,lost=0;
        for (const auto& e:elements) if (e.post==i && e.crew!=Crew::Rifles)
            if (const auto* s=bunker::find(e.id)) { ++forts; lost+=s->destroyed(); }
        n+=forts && forts==lost;
    }
    return n;
}

bool cleared() {
    if (!built || planned.friendly || !planned.count) return false;
    int forts=0;
    for (const auto& e:elements) if (e.crew==Crew::Mg || e.crew==Crew::At)
        if (const auto* s=bunker::find(e.id)) { if (!s->destroyed()) return false; ++forts; }
    return forts>0;
}
} // namespace m1::strongpoint
